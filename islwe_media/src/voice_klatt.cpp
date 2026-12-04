#include "islwe/media/voice_klatt.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace islwe::media::voice {

namespace {

// ZERO <cmath> in this translation unit! Pure Q16.16 fixed-point Klatt & Klatt (1990)
// natural human speech synthesizer with Rosenberg-LF smooth glottal flow, spectral tilt,
// cycle-synchronous jitter/shimmer, connected cross-word coarticulation, and Pierrehumbert prosody (§14.4).
enum class PhClass : std::uint8_t {
    Vowel = 0,
    Glide = 1,
    Nasal = 2,
    VoicelessFric = 3,
    VoicedFric = 4,
    VoicelessStop = 5,
    VoicedStop = 6,
    Affricate = 7,
    Aspiration = 8,
    Pause = 9,
};

struct PhTarget {
    PhClass cls{PhClass::Vowel};
    std::int32_t f1{500}, b1{85};
    std::int32_t f2{1500}, b2{110};
    std::int32_t f3{2500}, b3{145};
    std::int32_t fric_hz{0}, fric_bw{550};
    std::int32_t dur_ms{80};
    std::int32_t av_q16{65536};   // Voicing amplitude [0..65536]
    std::int32_t af_q16{0};       // Frication amplitude [0..65536]
    std::int32_t ah_q16{2400};    // Aspiration breathiness [0..65536]
    bool stressed{false};
    bool phrase_final{false};
};

// Natural warm-bandwidth Klatt (1980 / 1990) phoneme inventory
// Biological formant bandwidths prevent metallic high-Q ringing!
inline constexpr PhTarget P_AA {PhClass::Vowel,  720, 95, 1090,105, 2440,145,    0,  0, 108, 65536,     0,  2600, false, false};
inline constexpr PhTarget P_AE {PhClass::Vowel,  650, 90, 1710,115, 2410,145,    0,  0, 102, 65536,     0,  2600, false, false};
inline constexpr PhTarget P_AH {PhClass::Vowel,  515, 90, 1210,110, 2390,145,    0,  0,  74, 58000,     0,  2400, false, false};
inline constexpr PhTarget P_AO {PhClass::Vowel,  560, 90,  840, 95, 2410,145,    0,  0, 106, 65536,     0,  2400, false, false};
inline constexpr PhTarget P_EH {PhClass::Vowel,  525, 85, 1830,115, 2480,145,    0,  0,  90, 64000,     0,  2500, false, false};
inline constexpr PhTarget P_ER {PhClass::Vowel,  485, 90, 1340,110, 1690,135,    0,  0, 100, 64000,     0,  2500, false, false};
inline constexpr PhTarget P_IH {PhClass::Vowel,  395, 80, 1980,115, 2550,150,    0,  0,  76, 62000,     0,  2400, false, false};
inline constexpr PhTarget P_IY {PhClass::Vowel,  285, 75, 2290,115, 3010,160,    0,  0,  98, 64000,     0,  2400, false, false};
inline constexpr PhTarget P_UH {PhClass::Vowel,  440, 85, 1030,100, 2240,140,    0,  0,  76, 62000,     0,  2300, false, false};
inline constexpr PhTarget P_UW {PhClass::Vowel,  315, 80,  870, 95, 2240,135,    0,  0,  98, 64000,     0,  2300, false, false};

// Glides & Liquids
inline constexpr PhTarget P_L  {PhClass::Glide,  370, 90, 1080,115, 2650,155,    0,  0,  62, 54000,     0,  2000, false, false};
inline constexpr PhTarget P_R  {PhClass::Glide,  415, 90, 1280,115, 1630,140,    0,  0,  62, 54000,     0,  2000, false, false};
inline constexpr PhTarget P_W  {PhClass::Glide,  310, 85,  750,100, 2220,140,    0,  0,  58, 54000,     0,  1900, false, false};
inline constexpr PhTarget P_Y  {PhClass::Glide,  285, 80, 2210,120, 2940,160,    0,  0,  56, 54000,     0,  1900, false, false};

// Nasals (warm murmur + place-specific F2 locus)
inline constexpr PhTarget P_M  {PhClass::Nasal,  265,115,  960,155, 2250,180,    0,  0,  66, 48000,     0,  1500, false, false};
inline constexpr PhTarget P_N  {PhClass::Nasal,  275,115, 1670,160, 2520,185,    0,  0,  62, 48000,     0,  1500, false, false};
inline constexpr PhTarget P_NG {PhClass::Nasal,  280,120, 2120,170, 2740,195,    0,  0,  68, 48000,     0,  1500, false, false};

// Fricatives & Soft Glottal Aspiration
inline constexpr PhTarget P_HH {PhClass::Aspiration,    490,160, 1540,210, 2500,260, 1750, 950,  52, 14000,  8000, 36000, false, false};
inline constexpr PhTarget P_F  {PhClass::VoicelessFric, 380,150, 1150,210, 2400,270, 2750,1150,  72,     0, 30000,  6500, false, false};
inline constexpr PhTarget P_TH {PhClass::VoicelessFric, 400,150, 1550,210, 2600,270, 3300,1250,  68,     0, 25000,  6500, false, false};
inline constexpr PhTarget P_S  {PhClass::VoicelessFric, 380,150, 1780,200, 2750,260, 5100,1050,  82,     0, 44000,  3500, false, false};
inline constexpr PhTarget P_SH {PhClass::VoicelessFric, 380,150, 1980,200, 2550,250, 3050, 820,  86,     0, 42000,  3500, false, false};
inline constexpr PhTarget P_V  {PhClass::VoicedFric,    320,120, 1100,170, 2350,230, 2650,1050,  62, 42000, 18000,  3200, false, false};
inline constexpr PhTarget P_DH {PhClass::VoicedFric,    340,120, 1580,170, 2550,230, 3100,1150,  48, 44000, 13000,  3000, false, false};
inline constexpr PhTarget P_Z  {PhClass::VoicedFric,    330,120, 1780,175, 2720,230, 4900,1050,  70, 40000, 32000,  3200, false, false};

// Stops & Affricates (place-accurate F2/F3 locus + natural VOT burst)
inline constexpr PhTarget P_P  {PhClass::VoicelessStop, 340,140,  880,170, 2250,220, 1400, 950,  68,     0, 28000, 30000, false, false};
inline constexpr PhTarget P_T  {PhClass::VoicelessStop, 360,140, 1780,170, 2680,220, 3850,1000,  66,     0, 36000, 28000, false, false};
inline constexpr PhTarget P_K  {PhClass::VoicelessStop, 360,140, 2100,180, 2450,220, 2300, 900,  70,     0, 33000, 30000, false, false};
inline constexpr PhTarget P_B  {PhClass::VoicedStop,    240,105,  880,150, 2250,200, 1300, 900,  56, 28000, 16000,  5000, false, false};
inline constexpr PhTarget P_D  {PhClass::VoicedStop,    250,105, 1760,150, 2650,200, 3500, 950,  54, 28000, 20000,  5000, false, false};
inline constexpr PhTarget P_G  {PhClass::VoicedStop,    250,105, 2080,160, 2420,200, 2150, 850,  58, 28000, 18000,  5000, false, false};
inline constexpr PhTarget P_CH {PhClass::Affricate,     360,140, 1980,180, 2580,230, 3250, 800,  86,     0, 42000, 17000, false, false};
inline constexpr PhTarget P_JH {PhClass::Affricate,     280,115, 1980,170, 2580,220, 3150, 800,  76, 35000, 32000,  7000, false, false};

// Breath-group punctuation pauses ONLY (words within a clause flow continuously with zero robotic gaps!)
inline constexpr PhTarget P_COMMA_GAP {PhClass::Pause, 500,130, 1500,150, 2500,170, 0, 0, 165, 0, 0, 0, false, false};
inline constexpr PhTarget P_STOP_GAP  {PhClass::Pause, 500,130, 1500,150, 2500,170, 0, 0, 255, 0, 0, 0, false, false};

struct CascadeResonatorQ16 {
    std::int64_t a_q16{65536};
    std::int64_t b1_q16{0};
    std::int64_t r2_q16{0};
    std::int64_t y1{0};
    std::int64_t y2{0};

    // Exact verbatim fixed-point unity-DC cascade equations (§14.4):
    // A_q16 + b1_q16 - r2_q16 == 65536 identically!
    void configure(std::int64_t f_hz, std::int64_t bw_hz) noexcept {
        const std::int64_t f_clamped = std::clamp<std::int64_t>(f_hz, 120LL, 10000LL);
        const std::int64_t bw_clamped = std::clamp<std::int64_t>(bw_hz, 50LL, 4000LL);
        const std::int64_t r_q16 = math::exp_q16(floor_div(-205887LL * bw_clamped, 48000LL));
        const std::int64_t w_q16 = floor_div(411775LL * f_clamped, 48000LL);
        r2_q16 = math::mul_q16(r_q16, r_q16);
        b1_q16 = 2LL * math::mul_q16(r_q16, math::cos_q16(w_q16));
        a_q16  = 65536LL - b1_q16 + r2_q16;
    }

    std::int64_t step(std::int64_t x_q16) noexcept {
        const std::int64_t y = math::mul_q16(a_q16, x_q16) +
                               math::mul_q16(b1_q16, y1) -
                               math::mul_q16(r2_q16, y2);
        y2 = y1;
        y1 = std::clamp<std::int64_t>(y, -(1LL << 40), (1LL << 40));
        return y1;
    }
};

inline void push_diphthong(std::vector<PhTarget>& out, PhTarget nuc, PhTarget glide, bool stress = false) {
    nuc.dur_ms = stress ? 74 : 56;
    nuc.stressed = stress;
    glide.dur_ms = stress ? 56 : 42;
    out.push_back(nuc);
    out.push_back(glide);
}

inline void push_ph(std::vector<PhTarget>& out, PhTarget p, bool stress = false, std::int32_t dur_override = 0) {
    if (dur_override > 0) p.dur_ms = dur_override;
    else if (stress && p.cls == PhClass::Vowel) p.dur_ms = (p.dur_ms * 116) / 100;
    p.stressed = stress;
    out.push_back(p);
}

inline bool is_function_word(std::string_view w) noexcept {
    static constexpr std::string_view kFunc[] = {
        "a", "an", "and", "are", "as", "at", "be", "by", "for", "from",
        "in", "into", "is", "it", "my", "of", "on", "or", "that", "the",
        "this", "to", "up", "was", "with", "you", "your"
    };
    for (auto fw : kFunc) {
        if (fw == w) return true;
    }
    return false;
}

void append_arpabet_string(std::vector<PhTarget>& out, std::string_view arpa, bool allow_stress) {
    std::size_t i = 0;
    bool first_vowel = allow_stress;
    while (i < arpa.size()) {
        while (i < arpa.size() && arpa[i] == ' ') ++i;
        if (i >= arpa.size()) break;
        std::size_t j = i;
        while (j < arpa.size() && arpa[j] != ' ') ++j;
        const std::string_view tok = arpa.substr(i, j - i);
        i = j;
        const bool st = first_vowel;
        if      (tok == "AA") { push_ph(out, P_AA, st); first_vowel = false; }
        else if (tok == "AE") { push_ph(out, P_AE, st); first_vowel = false; }
        else if (tok == "AH") { push_ph(out, P_AH, false); }
        else if (tok == "AO") { push_ph(out, P_AO, st); first_vowel = false; }
        else if (tok == "EH") { push_ph(out, P_EH, st); first_vowel = false; }
        else if (tok == "ER") { push_ph(out, P_ER, st); first_vowel = false; }
        else if (tok == "IH") { push_ph(out, P_IH, st); first_vowel = false; }
        else if (tok == "IY") { push_ph(out, P_IY, st); first_vowel = false; }
        else if (tok == "UH") { push_ph(out, P_UH, st); first_vowel = false; }
        else if (tok == "UW") { push_ph(out, P_UW, st); first_vowel = false; }
        else if (tok == "EY") { push_diphthong(out, P_EH, P_IY, st); first_vowel = false; }
        else if (tok == "AY") { push_diphthong(out, P_AA, P_IY, st); first_vowel = false; }
        else if (tok == "OW") { push_diphthong(out, P_AO, P_UW, st); first_vowel = false; }
        else if (tok == "AW") { push_diphthong(out, P_AA, P_UW, st); first_vowel = false; }
        else if (tok == "OY") { push_diphthong(out, P_AO, P_IY, st); first_vowel = false; }
        else if (tok == "L")  push_ph(out, P_L);
        else if (tok == "R")  push_ph(out, P_R);
        else if (tok == "W")  push_ph(out, P_W);
        else if (tok == "Y")  push_ph(out, P_Y);
        else if (tok == "M")  push_ph(out, P_M);
        else if (tok == "N")  push_ph(out, P_N);
        else if (tok == "NG") push_ph(out, P_NG);
        else if (tok == "HH") push_ph(out, P_HH);
        else if (tok == "F")  push_ph(out, P_F);
        else if (tok == "TH") push_ph(out, P_TH);
        else if (tok == "S")  push_ph(out, P_S);
        else if (tok == "SH") push_ph(out, P_SH);
        else if (tok == "V")  push_ph(out, P_V);
        else if (tok == "DH") push_ph(out, P_DH);
        else if (tok == "Z")  push_ph(out, P_Z);
        else if (tok == "P")  push_ph(out, P_P);
        else if (tok == "T")  push_ph(out, P_T);
        else if (tok == "K")  push_ph(out, P_K);
        else if (tok == "B")  push_ph(out, P_B);
        else if (tok == "D")  push_ph(out, P_D);
        else if (tok == "G")  push_ph(out, P_G);
        else if (tok == "CH") push_ph(out, P_CH);
        else if (tok == "JH") push_ph(out, P_JH);
    }
}

bool lookup_lexicon_word(std::string_view w, std::vector<PhTarget>& out, bool allow_stress) {
    struct LexEntry { std::string_view word; std::string_view arpa; };
    static constexpr LexEntry kLex[] = {
        {"a", "AH"}, {"activated", "AE K T IH V EY T IH D"}, {"ahead", "AH HH EH D"}, {"air", "EH R"},
        {"alive", "AH L AY V"}, {"all", "AO L"}, {"ambush", "AE M B UH SH"}, {"an", "AH N"},
        {"ancient", "EY N SH AH N T"}, {"anchor", "AE NG K ER"}, {"anchored", "AE NG K ER D"}, {"and", "AH N D"},
        {"arch", "AA R CH"}, {"are", "AA R"}, {"area", "EH R IY AH"}, {"areas", "EH R IY AH Z"},
        {"as", "AH Z"}, {"at", "AH T"}, {"away", "AH W EY"}, {"back", "B AE K"},
        {"bat", "B AE T"}, {"bats", "B AE T S"}, {"be", "B IH"}, {"beacon", "B IY K AH N"},
        {"below", "B IH L OW"}, {"beware", "B IH W EH R"}, {"beyond", "B IY AA N D"}, {"blind", "B L AY N D"},
        {"breach", "B R IY CH"}, {"breadcrumb", "B R EH D K R AH M"}, {"breath", "B R EH TH"}, {"breathable", "B R IY DH AH B AH L"},
        {"by", "B AY"}, {"careful", "K EH R F UH L"}, {"cave", "K EY V"}, {"cavefish", "K EY V F IH SH"},
        {"cavern", "K AE V ER N"}, {"chamber", "CH EY M B ER"}, {"chasm", "K AE Z AH M"}, {"checkpoint", "CH EH K P OY N T"},
        {"clean", "K L IY N"}, {"clear", "K L IH R"}, {"climb", "K L AY M"}, {"closed", "K L OW Z D"},
        {"coal", "K OW L"}, {"cold", "K OW L D"}, {"crouch", "K R AW CH"}, {"crystal", "K R IH S T AH L"},
        {"current", "K ER AH N T"}, {"danger", "D EY N JH ER"}, {"dark", "D AA R K"}, {"darkness", "D AA R K N AH S"},
        {"dead", "D EH D"}, {"death", "D EH TH"}, {"deep", "D IY P"}, {"deepfolk", "D IY P F OW K"},
        {"defeated", "D IH F IY T IH D"}, {"delver", "D EH L V ER"}, {"depth", "D EH P TH"}, {"direction", "D ER EH K SH AH N"},
        {"dive", "D AY V"}, {"do", "D UW"}, {"down", "D AW N"}, {"doused", "D AW S T"},
        {"dropped", "D R AA P T"}, {"east", "IY S T"}, {"echo", "EH K OW"}, {"explored", "IH K S P L AO R D"},
        {"eyes", "AY Z"}, {"fall", "F AO L"}, {"fallen", "F AO L AH N"}, {"far", "F AA R"},
        {"fire", "F AY ER"}, {"firedamp", "F AY ER D AE M P"}, {"flame", "F L EY M"}, {"flooded", "F L AH D IH D"},
        {"floor", "F L AO R"}, {"follow", "F AA L OW"}, {"for", "F ER"}, {"found", "F AW N D"},
        {"from", "F R AH M"}, {"fungus", "F AH NG G AH S"}, {"gas", "G AE S"}, {"gate", "G EY T"},
        {"gather", "G AE DH ER"}, {"glow", "G L OW"}, {"glowing", "G L OW IH NG"}, {"go", "G OW"},
        {"ground", "G R AW N D"}, {"guard", "G AA R D"}, {"guide", "G AY D"}, {"halt", "HH AO L T"},
        {"hammer", "HH AE M ER"}, {"health", "HH EH L TH"}, {"hear", "HH IH R"}, {"help", "HH EH L P"},
        {"here", "HH IH R"}, {"high", "HH AY"}, {"hold", "HH OW L D"}, {"hollow", "HH AA L OW"},
        {"hunts", "HH AH N T S"}, {"hurt", "HH ER T"}, {"in", "IH N"}, {"into", "IH N T AH"},
        {"iron", "AY ER N"}, {"is", "IH Z"}, {"it", "IH T"}, {"keep", "K IY P"},
        {"lamp", "L AE M P"}, {"lantern", "L AE N T ER N"}, {"leave", "L IY V"}, {"left", "L EH F T"},
        {"lies", "L AY Z"}, {"light", "L AY T"}, {"listen", "L IH S AH N"}, {"location", "L OW K EY SH AH N"},
        {"lost", "L AO S T"}, {"low", "L OW"}, {"lower", "L OW ER"}, {"map", "M AE P"},
        {"mark", "M AA R K"}, {"marked", "M AA R K T"}, {"methane", "M EH TH EY N"}, {"mine", "M AY N"},
        {"minecart", "M AY N K AA R T"}, {"movement", "M UW V M AH N T"}, {"my", "M AY"}, {"near", "N IH R"},
        {"no", "N OW"}, {"north", "N AO R TH"}, {"not", "N AA T"}, {"observed", "AH B Z ER V D"},
        {"of", "AH V"}, {"oil", "OY L"}, {"on", "AA N"}, {"open", "OW P AH N"},
        {"or", "AO R"}, {"ore", "AO R"}, {"out", "AW T"}, {"over", "OW V ER"},
        {"oxygen", "AA K S IH JH AH N"}, {"passage", "P AE S IH JH"}, {"path", "P AE TH"}, {"placed", "P L EY S T"},
        {"player", "P L EY ER"}, {"point", "P OY N T"}, {"predator", "P R EH D AH T ER"}, {"pulse", "P AH L S"},
        {"quiet", "K W AY AH T"}, {"ready", "R EH D IY"}, {"recovery", "R IH K AH V ER IY"}, {"respawn", "R IY S P AO N"},
        {"respawned", "R IY S P AO N D"}, {"restored", "R IH S T AO R D"}, {"retrace", "R IY T R EY S"}, {"return", "R IH T ER N"},
        {"returning", "R IH T ER N IH NG"}, {"rich", "R IH CH"}, {"rock", "R AA K"}, {"route", "R UW T"},
        {"safe", "S EY F"}, {"safety", "S EY F T IY"}, {"sanctum", "S AE NG K T AH M"}, {"saved", "S EY V D"},
        {"saw", "S AO"}, {"seam", "S IY M"}, {"secret", "S IY K R IH T"}, {"see", "S IY"},
        {"set", "S EH T"}, {"shaft", "SH AE F T"}, {"showing", "SH OW IH NG"}, {"silent", "S AY L AH N T"},
        {"sluice", "S L UW S"}, {"sound", "S AW N D"}, {"south", "S AW TH"}, {"springs", "S P R IH NG Z"},
        {"stable", "S T EY B AH L"}, {"stalker", "S T AO K ER"}, {"steady", "S T EH D IY"}, {"steps", "S T EH P S"},
        {"stepwell", "S T EH P W EH L"}, {"stone", "S T OW N"}, {"strata", "S T R AE T AH"}, {"subterranean", "S AH B T ER EY N IY AH N"},
        {"sulfide", "S AH L F AY D"}, {"surveyor", "S ER V EY ER"}, {"tap", "T AE P"}, {"test", "T EH S T"},
        {"that", "DH AH T"}, {"the", "DH AH"}, {"there", "DH EH R"}, {"these", "DH IY Z"},
        {"this", "DH IH S"}, {"to", "T AH"}, {"trail", "T R EY L"}, {"trimmed", "T R IH M D"},
        {"tunnel", "T AH N AH L"}, {"turn", "T ER N"}, {"up", "AH P"}, {"vault", "V AO L T"},
        {"vaults", "V AO L T S"}, {"verified", "V EH R IH F AY D"}, {"voice", "V OY S"}, {"wall", "W AO L"},
        {"walls", "W AO L Z"}, {"warden", "W AO R D AH N"}, {"watch", "W AA CH"}, {"water", "W AO T ER"},
        {"way", "W EY"}, {"waypoint", "W EY P OY N T"}, {"waystone", "W EY S T OW N"}, {"well", "W EH L"},
        {"west", "W EH S T"}, {"where", "W EH R"}, {"wind", "W IH N D"}, {"with", "W IH DH"},
        {"wounded", "W UW N D IH D"}, {"you", "Y UW"}, {"your", "Y ER"}
    };
    for (const auto& e : kLex) {
        if (e.word == w) {
            append_arpabet_string(out, e.arpa, allow_stress);
            return true;
        }
    }
    return false;
}

inline bool is_vowel_ch(char c) noexcept {
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
}

void g2p_word_rules(std::string_view w, std::vector<PhTarget>& out) {
    const bool func_w = is_function_word(w);
    const std::size_t start_idx = out.size();

    if (!lookup_lexicon_word(w, out, !func_w)) {
        const std::size_t n = w.size();
        const bool magic_e = (n >= 4 && w[n - 1] == 'e' && !is_vowel_ch(w[n - 2]) && is_vowel_ch(w[n - 3]));
        bool stressed_assigned = func_w;

        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char raw = static_cast<unsigned char>(w[i]);
            if (raw >= 0x80u) {
                static constexpr std::array<PhTarget, 4> kNonAscii = {P_AA, P_EH, P_IY, P_UW};
                push_ph(out, kNonAscii[raw & 3u], !stressed_assigned);
                stressed_assigned = true;
                continue;
            }
            const char c = w[i];
            const char nx = (i + 1 < n) ? w[i + 1] : '\0';
            const char nx2 = (i + 2 < n) ? w[i + 2] : '\0';
            const char nx3 = (i + 3 < n) ? w[i + 3] : '\0';

            if (i + 1 == n && c == 'e' && n >= 3 && !is_vowel_ch(w[n - 2])) {
                bool earlier_vowel = false;
                for (std::size_t k = 0; k + 1 < n; ++k) if (is_vowel_ch(w[k])) earlier_vowel = true;
                if (earlier_vowel) continue;
            }

            if (c == 't' && nx == 'i' && nx2 == 'o' && nx3 == 'n') {
                push_ph(out, P_SH); push_ph(out, P_AH); push_ph(out, P_N); i += 3; continue;
            }
            if (c == 'i' && nx == 'g' && nx2 == 'h') {
                push_diphthong(out, P_AA, P_IY, !stressed_assigned); stressed_assigned = true; i += 2; continue;
            }
            if (c == 'i' && nx == 'n' && nx2 == 'g' && i + 3 == n) {
                push_ph(out, P_IH); push_ph(out, P_NG); i += 2; continue;
            }

            if (c == 's' && nx == 'h') { push_ph(out, P_SH); ++i; continue; }
            if (c == 'c' && nx == 'h') { push_ph(out, P_CH); ++i; continue; }
            if (c == 't' && nx == 'h') { push_ph(out, (i == 0 && n <= 4) ? P_DH : P_TH); ++i; continue; }
            if (c == 'p' && nx == 'h') { push_ph(out, P_F);  ++i; continue; }
            if (c == 'w' && nx == 'h') { push_ph(out, P_W);  ++i; continue; }
            if (c == 'n' && nx == 'g') { push_ph(out, P_NG); ++i; continue; }
            if (c == 'c' && nx == 'k') { push_ph(out, P_K);  ++i; continue; }
            if (c == 'q' && nx == 'u') { push_ph(out, P_K); push_ph(out, P_W); ++i; continue; }
            if (c == 'd' && nx == 'g') { push_ph(out, P_JH); ++i; continue; }

            const bool st = !stressed_assigned;
            if (c == 'e' && (nx == 'e' || nx == 'a')) { push_ph(out, P_IY, st); stressed_assigned = true; ++i; continue; }
            if (c == 'o' && nx == 'o') { push_ph(out, P_UW, st); stressed_assigned = true; ++i; continue; }
            if (c == 'o' && (nx == 'u' || nx == 'w')) { push_diphthong(out, P_AA, P_UW, st); stressed_assigned = true; ++i; continue; }
            if (c == 'o' && nx == 'a') { push_diphthong(out, P_AO, P_UW, st); stressed_assigned = true; ++i; continue; }
            if (c == 'o' && (nx == 'i' || nx == 'y')) { push_diphthong(out, P_AO, P_IY, st); stressed_assigned = true; ++i; continue; }
            if (c == 'a' && (nx == 'i' || nx == 'y')) { push_diphthong(out, P_EH, P_IY, st); stressed_assigned = true; ++i; continue; }
            if (c == 'a' && (nx == 'u' || nx == 'w')) { push_ph(out, P_AO, st); stressed_assigned = true; ++i; continue; }
            if (c == 'a' && nx == 'r') { push_ph(out, P_AA, st); push_ph(out, P_R); stressed_assigned = true; ++i; continue; }
            if (c == 'o' && nx == 'r') { push_ph(out, P_AO, st); push_ph(out, P_R); stressed_assigned = true; ++i; continue; }
            if ((c == 'e' || c == 'i' || c == 'u') && nx == 'r') { push_ph(out, P_ER, st); stressed_assigned = true; ++i; continue; }

            const bool long_pos = (magic_e && i + 3 == n);
            switch (c) {
            case 'a':
                if (long_pos) push_diphthong(out, P_EH, P_IY, st);
                else push_ph(out, (i + 1 == n) ? P_AH : P_AE, st);
                stressed_assigned = true;
                break;
            case 'e':
                if (long_pos || n <= 2) push_ph(out, P_IY, st);
                else push_ph(out, P_EH, st);
                stressed_assigned = true;
                break;
            case 'i':
                if (long_pos) push_diphthong(out, P_AA, P_IY, st);
                else push_ph(out, P_IH, st);
                stressed_assigned = true;
                break;
            case 'o':
                if (long_pos || i + 1 == n) push_diphthong(out, P_AO, P_UW, st);
                else push_ph(out, P_AA, st);
                stressed_assigned = true;
                break;
            case 'u':
                if (long_pos) push_ph(out, P_UW, st);
                else push_ph(out, P_AH, st);
                stressed_assigned = true;
                break;
            case 'y':
                if (i == 0) push_ph(out, P_Y);
                else { push_ph(out, (n <= 3) ? P_AA : P_IY, st); if (n <= 3) push_ph(out, P_IY); stressed_assigned = true; }
                break;
            case 'b': if (nx != 'b') push_ph(out, P_B); break;
            case 'c': push_ph(out, (nx == 'e' || nx == 'i' || nx == 'y') ? P_S : P_K); break;
            case 'd': if (nx != 'd') push_ph(out, P_D); break;
            case 'f': if (nx != 'f') push_ph(out, P_F); break;
            case 'g': if (nx != 'g') push_ph(out, (nx == 'e' || nx == 'i' || nx == 'y') ? P_JH : P_G); break;
            case 'h': push_ph(out, P_HH); break;
            case 'j': push_ph(out, P_JH); break;
            case 'k': if (i == 0 && nx == 'n') break; else push_ph(out, P_K); break;
            case 'l': if (nx != 'l') push_ph(out, P_L); break;
            case 'm': if (nx != 'm') push_ph(out, P_M); break;
            case 'n': if (nx != 'n') push_ph(out, P_N); break;
            case 'p': if (nx != 'p') push_ph(out, P_P); break;
            case 'q': push_ph(out, P_K); break;
            case 'r': if (nx != 'r') push_ph(out, P_R); break;
            case 's': if (nx != 's') push_ph(out, (i > 0 && i + 1 == n && is_vowel_ch(w[i - 1])) ? P_Z : P_S); break;
            case 't': if (nx != 't') push_ph(out, P_T); break;
            case 'v': push_ph(out, P_V); break;
            case 'w': if (i == 0 && nx == 'r') break; else push_ph(out, P_W); break;
            case 'x': push_ph(out, P_K); push_ph(out, P_S); break;
            case 'z': if (nx != 'z') push_ph(out, P_Z); break;
            default: break;
            }
        }
    }

    // Natural English prosodic timing: function-word reduction & polysyllabic shortening!
    int vowel_count = 0;
    for (std::size_t k = start_idx; k < out.size(); ++k) {
        if (out[k].cls == PhClass::Vowel) ++vowel_count;
    }
    for (std::size_t k = start_idx; k < out.size(); ++k) {
        if (func_w) {
            out[k].dur_ms = std::max<std::int32_t>(38, (out[k].dur_ms * 76) / 100);
            out[k].av_q16 = (out[k].av_q16 * 86) / 100;
            out[k].stressed = false;
        } else if (vowel_count >= 3) {
            out[k].dur_ms = std::max<std::int32_t>(44, (out[k].dur_ms * 90) / 100);
        } else {
            out[k].dur_ms = (out[k].dur_ms * 108) / 100;
        }
    }
}

void pronounce_digits(char d, std::vector<PhTarget>& out) {
    static constexpr std::array<std::string_view, 10> kDig = {
        "Z IH R OW", "W AH N", "T UW", "TH R IY", "F AO R",
        "F AY V", "S IH K S", "S EH V AH N", "EY T", "N AY N"
    };
    append_arpabet_string(out, kDig[static_cast<std::size_t>(d - '0')], true);
}

void mark_pre_boundary_lengthening(std::vector<PhTarget>& seq) {
    if (seq.empty()) return;
    int modified = 0;
    for (std::size_t k = seq.size(); k > 0 && modified < 2; --k) {
        auto& p = seq[k - 1];
        if (p.cls == PhClass::Pause) break;
        p.dur_ms = (p.dur_ms * 128) / 100;
        p.phrase_final = true;
        ++modified;
    }
}

std::vector<PhTarget> g2p_sentence(std::string_view text, bool& out_is_question) {
    out_is_question = false;
    std::vector<PhTarget> seq;
    seq.reserve(text.size() * 2u + 4u);

    std::string word_buf;
    word_buf.reserve(32);

    // Words within a breath group connect seamlessly with ZERO artificial robot pauses!
    auto flush_word = [&]() {
        if (word_buf.empty()) return;
        const std::size_t pre_sz = seq.size();
        g2p_word_rules(word_buf, seq);
        if (pre_sz > 0 && seq.size() > pre_sz) {
            const auto& prev_p = seq[pre_sz - 1];
            const auto& next_p = seq[pre_sz];
            if (prev_p.cls == next_p.cls && prev_p.f2 == next_p.f2 && prev_p.cls != PhClass::Vowel) {
                seq[pre_sz - 1].dur_ms = (prev_p.dur_ms * 65) / 100;
            }
        }
        word_buf.clear();
    };

    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char raw = static_cast<unsigned char>(text[i]);
        if ((raw >= 'A' && raw <= 'Z') || (raw >= 'a' && raw <= 'z') || raw >= 0x80u) {
            const char lower = (raw >= 'A' && raw <= 'Z') ? static_cast<char>(raw - 'A' + 'a') : static_cast<char>(raw);
            word_buf.push_back(lower);
        } else if (raw >= '0' && raw <= '9') {
            flush_word();
            pronounce_digits(static_cast<char>(raw), seq);
        } else if (raw == ',' || raw == ';' || raw == ':' || raw == '-') {
            flush_word();
            if (!seq.empty() && seq.back().cls != PhClass::Pause) {
                mark_pre_boundary_lengthening(seq);
                seq.push_back(P_COMMA_GAP);
            }
        } else if (raw == '.' || raw == '!' || raw == '?') {
            if (raw == '?') out_is_question = true;
            flush_word();
            if (!seq.empty() && seq.back().cls != PhClass::Pause) {
                mark_pre_boundary_lengthening(seq);
                seq.push_back(P_STOP_GAP);
            }
        } else if (raw == '\'') {
            continue;
        } else {
            flush_word();
        }
    }
    flush_word();
    mark_pre_boundary_lengthening(seq);
    if (seq.empty()) seq.push_back(P_AA);
    return seq;
}

} // namespace

SpeechSynthResult synthesize_klatt_speech(const WorldKey& key,
                                          std::string_view text_utf8,
                                          std::int32_t pitch_hz,
                                          std::uint32_t voice_seed)
{
    SpeechSynthResult res{};
    res.plan.claim = VoiceClaim::DiagnosticParametricFormant;
    res.plan.claim_tag = "VOICE-KLATT-DIAGNOSTIC-v2";
    res.plan.surface_nfc = std::string(text_utf8);
    res.plan.pitch_hz = std::clamp<std::int32_t>(pitch_hz, 75, 280);
    res.subtitle_text = res.plan.surface_nfc; // Strictly derived from plan.surface_nfc (§14.4)

    bool is_question = false;
    const auto phonemes = g2p_sentence(text_utf8, is_question);

    std::uint8_t sc[4];
    encode_u32_le(sc, voice_seed);
    auto st = derive_philox_stream(key, "ISLWE/VOICE/KLATT", sc, voice_seed);
    std::array<std::uint32_t, 4> noise_blk = philox4x32_10(st.counter, st.key);
    int noise_idx = 0;
    auto next_noise_q16 = [&]() noexcept -> std::int64_t {
        if (noise_idx >= 4) {
            increment_philox_counter(st.counter);
            noise_blk = philox4x32_10(st.counter, st.key);
            noise_idx = 0;
        }
        const std::uint32_t w = noise_blk[static_cast<std::size_t>(noise_idx++)];
        return static_cast<std::int64_t>(w >> 15) - 65536LL; // [-65536..+65536]
    };

    // Speaker vocal-tract length scaling: deeper voices naturally have slightly longer vocal tracts!
    const std::int64_t vt_scale_q16 = std::clamp<std::int64_t>(
        65536LL + ((static_cast<std::int64_t>(res.plan.pitch_hz) - 120LL) * 145LL),
        60293LL, 72090LL); // [0.92x .. 1.10x]
    auto scale_vt = [&](std::int64_t hz) noexcept -> std::int64_t {
        return math::mul_q16(hz, vt_scale_q16);
    };

    // 5-formant cascade vocal tract (r1..r5) + parallel articulation & 3-band consonant frication bank
    CascadeResonatorQ16 r1{}, r2{}, r3{}, r4{}, r5{};
    CascadeResonatorQ16 p2{}, p3{};
    CascadeResonatorQ16 fric_lab{}, fric_pal{}, fric_alv{};
    r4.configure(scale_vt(3520), 230);
    r5.configure(scale_vt(4180), 290);
    fric_lab.configure(1350, 950);  // Labial / labiodental burst & frication (/p, b, f, v/)
    fric_pal.configure(2950, 820);  // Postalveolar / velar sibilance & burst (/sh, ch, jh, k, g/)
    fric_alv.configure(5500, 1150); // Crisp alveolar / dental sibilance & burst (/s, z, t, d, th/)

    std::size_t total_samples = 0;
    for (const auto& ph : phonemes) total_samples += static_cast<std::size_t>(ph.dur_ms) * 48u;
    res.pcm_mono_48k.reserve(total_samples + 1024u);

    std::vector<std::int64_t> raw_q16;
    raw_q16.reserve(total_samples + 1024u);

    // Zero-deadband Q16.16 fractional articulatory state (eliminates integer >>7 254 Hz formant freeze!)
    std::int64_t mid_f1_q16 = scale_vt(phonemes[0].f1) << 16, cur_f1_q16 = mid_f1_q16;
    std::int64_t mid_f2_q16 = scale_vt(phonemes[0].f2) << 16, cur_f2_q16 = mid_f2_q16;
    std::int64_t mid_f3_q16 = scale_vt(phonemes[0].f3) << 16, cur_f3_q16 = mid_f3_q16;
    std::int64_t cur_b1_q16 = static_cast<std::int64_t>(phonemes[0].b1) << 16;
    std::int64_t cur_b2_q16 = static_cast<std::int64_t>(phonemes[0].b2) << 16;
    std::int64_t cur_b3_q16 = static_cast<std::int64_t>(phonemes[0].b3) << 16;
    std::int64_t mid_av_q8 = 0, cur_av_q8 = 0;
    std::int64_t cur_af_q8 = 0;
    std::int64_t cur_ah_q8 = 0;
    std::int64_t cur_w_lab_q16 = 0, cur_w_pal_q16 = 0, cur_w_alv_q16 = 0, cur_w_ab_q16 = 0;
    std::int64_t cur_f0_scale_q16 = 64000LL;

    r1.configure(cur_f1_q16 >> 16, cur_b1_q16 >> 16);
    r2.configure(cur_f2_q16 >> 16, cur_b2_q16 >> 16);
    r3.configure(cur_f3_q16 >> 16, cur_b3_q16 >> 16);
    p2.configure(cur_f2_q16 >> 16, (cur_b2_q16 >> 16) + 30);
    p3.configure(cur_f3_q16 >> 16, (cur_b3_q16 >> 16) + 40);

    std::int64_t glottal_phase_q16 = 0;
    std::int64_t glot_tilt_q16 = 0;
    std::int64_t jitter_q16 = 0;
    std::int64_t shimmer_q16 = 65536LL;
    std::int64_t prev_glot_src = 0;
    std::int64_t prev_cascade_out = 0;
    std::int64_t prev_nasal_x = 0;
    std::int64_t prev_noise = 0;
    std::int64_t dc_lp_q16 = 0;
    std::int64_t peak_q16 = 1;

    std::size_t global_samp = 0;
    const std::size_t total_non_zero = std::max<std::size_t>(1u, total_samples);

    for (std::size_t pi = 0; pi < phonemes.size(); ++pi) {
        const PhTarget& ph = phonemes[pi];
        const PhTarget* prev_ph = (pi > 0) ? &phonemes[pi - 1] : nullptr;
        const PhTarget* next_ph = (pi + 1 < phonemes.size()) ? &phonemes[pi + 1] : nullptr;
        const std::size_t n_samp = std::max<std::size_t>(48u, static_cast<std::size_t>(ph.dur_ms) * 48u);

        // Context-sensitive velar locus (/k, g/ adapt F2/F3 to adjacent front vs back vowel — Klatt 1980!)
        std::int32_t base_f1 = ph.f1, base_f2 = ph.f2, base_f3 = ph.f3;
        if ((ph.cls == PhClass::VoicelessStop || ph.cls == PhClass::VoicedStop) && ph.f2 > 1950) {
            const PhTarget* v_ctx = (next_ph && next_ph->cls == PhClass::Vowel) ? next_ph
                                  : ((prev_ph && prev_ph->cls == PhClass::Vowel) ? prev_ph : nullptr);
            if (v_ctx && v_ctx->f2 < 1450) {
                base_f2 = 1220;
                base_f3 = 2160;
            }
        }

        // Compute target 3-band consonant place weights (labial, palatal/velar, alveolar, diffuse AB bypass)
        std::int64_t tgt_w_lab = 0, tgt_w_pal = 0, tgt_w_alv = 0, tgt_w_ab = 0;
        if (ph.fric_hz > 0) {
            if (ph.fric_hz < 1900) {
                tgt_w_lab = 46000LL; tgt_w_ab = 36000LL;
            } else if (ph.fric_hz < 2850) {
                tgt_w_lab = 26000LL; tgt_w_pal = 28000LL; tgt_w_ab = 28000LL; // /f, v, k, g/
            } else if (ph.fric_hz < 3650) {
                tgt_w_pal = 58000LL; tgt_w_alv = 16000LL; // /sh, ch, jh, th/
            } else {
                tgt_w_alv = 64000LL; tgt_w_pal = 12000LL; // /s, z, t, d/
            }
        }

        for (std::size_t i = 0; i < n_samp; ++i, ++global_samp) {
            const std::int64_t u_ph_q16 = static_cast<std::int64_t>((i * 65536ull) / n_samp);

            std::int64_t tgt_av = ph.av_q16;
            std::int64_t tgt_af = ph.af_q16;
            std::int64_t tgt_ah = ph.ah_q16;
            std::int64_t tgt_f1 = scale_vt(base_f1);
            std::int64_t tgt_f2 = scale_vt(base_f2);
            std::int64_t tgt_f3 = scale_vt(base_f3);

            // Bidirectional Delattre locus coarticulation: smooth carryover in first 24% & anticipation in final 28%
            if (prev_ph != nullptr && prev_ph->cls != PhClass::Pause && u_ph_q16 < 15728LL) {
                const std::int64_t w_prev = ((15728LL - u_ph_q16) * 28672LL) / 15728LL;
                tgt_f1 = math::mul_q16(tgt_f1, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f1), w_prev);
                tgt_f2 = math::mul_q16(tgt_f2, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f2), w_prev);
                tgt_f3 = math::mul_q16(tgt_f3, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f3), w_prev);
            }
            if (next_ph != nullptr && next_ph->cls != PhClass::Pause && u_ph_q16 > 47186LL) {
                const std::int64_t w_next = ((u_ph_q16 - 47186LL) * 28672LL) / 18350LL;
                tgt_f1 = math::mul_q16(tgt_f1, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f1), w_next);
                tgt_f2 = math::mul_q16(tgt_f2, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f2), w_next);
                tgt_f3 = math::mul_q16(tgt_f3, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f3), w_next);
            }

            // Natural arched syllabic sonority contour & crisp plosive closure/burst/VOT timing
            if (ph.cls == PhClass::Vowel) {
                const std::int64_t arch_ang = floor_div(u_ph_q16 * math::kPiQ16, 65536LL);
                const std::int64_t arch_q16 = 54000LL + math::mul_q16(math::sin_q16(arch_ang), 11536LL);
                tgt_av = math::mul_q16(tgt_av, arch_q16);
                if (ph.phrase_final && u_ph_q16 > 36000LL) {
                    const std::int64_t fade = 65536LL - ((u_ph_q16 - 36000LL) * 20000LL) / 29536LL;
                    tgt_av = math::mul_q16(tgt_av, fade);
                    tgt_ah += 2200LL;
                }
            } else if (ph.cls == PhClass::VoicelessStop) {
                if (u_ph_q16 < 32000LL) {
                    tgt_av = 0; tgt_af = 0; tgt_ah = 0; // Complete oral occlusion
                } else if (u_ph_q16 < 43500LL) {
                    tgt_av = 0; tgt_af = (ph.af_q16 * 5) / 4; tgt_ah = ph.ah_q16 / 2; // Crisp plosive release burst!
                } else {
                    tgt_av = 0; tgt_af = ph.af_q16 / 5; tgt_ah = ph.ah_q16; // Voiceless VOT aspiration into vowel!
                    if (next_ph != nullptr && next_ph->cls != PhClass::Pause) {
                        tgt_f1 = scale_vt(next_ph->f1);
                        tgt_f2 = scale_vt(next_ph->f2);
                        tgt_f3 = scale_vt(next_ph->f3);
                    }
                }
            } else if (ph.cls == PhClass::VoicedStop) {
                if (u_ph_q16 < 37000LL) {
                    tgt_f1 = 195; tgt_av = 22000; tgt_af = 0; tgt_ah = 0; // Low-frequency pre-voicing murmur
                } else {
                    tgt_av = 45000; tgt_af = ph.af_q16; tgt_ah = ph.ah_q16;
                }
            } else if (ph.cls == PhClass::Affricate) {
                if (u_ph_q16 < 24000LL) {
                    tgt_av = (ph.av_q16 > 0) ? 16000 : 0;
                    tgt_af = 0; tgt_ah = 0;
                }
            } else if (ph.cls == PhClass::Pause) {
                tgt_av = 0; tgt_af = 0;
                tgt_ah = (next_ph != nullptr && u_ph_q16 > 54000LL) ? 3500LL : 0LL;
            }

            // Critically-damped 2-stage Q16.16 formant trajectory smoothing (< 0.004 Hz deadband!)
            if (ph.cls != PhClass::Pause) {
                const std::int64_t tf1_q16 = tgt_f1 << 16;
                const std::int64_t tf2_q16 = tgt_f2 << 16;
                const std::int64_t tf3_q16 = tgt_f3 << 16;
                mid_f1_q16 += (tf1_q16 - mid_f1_q16) >> 7;
                mid_f2_q16 += (tf2_q16 - mid_f2_q16) >> 7;
                mid_f3_q16 += (tf3_q16 - mid_f3_q16) >> 7;
                cur_f1_q16 += (mid_f1_q16 - cur_f1_q16) >> 7;
                cur_f2_q16 += (mid_f2_q16 - cur_f2_q16) >> 7;
                cur_f3_q16 += (mid_f3_q16 - cur_f3_q16) >> 7;
            }

            // Smooth Q8-extended amplitude & consonant place envelopes (zero deadband!)
            mid_av_q8 += ((tgt_av << 8) - mid_av_q8) >> 6;
            cur_av_q8 += (mid_av_q8 - cur_av_q8) >> 6;
            cur_af_q8 += ((tgt_af << 8) - cur_af_q8) >> 5;
            cur_ah_q8 += ((tgt_ah << 8) - cur_ah_q8) >> 5;
            cur_w_lab_q16 += (tgt_w_lab - cur_w_lab_q16) >> 6;
            cur_w_pal_q16 += (tgt_w_pal - cur_w_pal_q16) >> 6;
            cur_w_alv_q16 += (tgt_w_alv - cur_w_alv_q16) >> 6;
            cur_w_ab_q16  += (tgt_w_ab  - cur_w_ab_q16)  >> 6;

            const std::int64_t cur_av = cur_av_q8 >> 8;
            const std::int64_t cur_af = cur_af_q8 >> 8;
            const std::int64_t cur_ah = cur_ah_q8 >> 8;
            const std::int64_t cur_f1 = cur_f1_q16 >> 16;
            const std::int64_t cur_f2 = cur_f2_q16 >> 16;
            const std::int64_t cur_f3 = cur_f3_q16 >> 16;

            if ((i & 15u) == 0u && ph.cls != PhClass::Pause) {
                // Tracheal damping widens B1 during open-glottis aspiration (Klatt 1980 Eq. 12 -> zero pipe ring!)
                const std::int64_t b1_open_boost = (cur_ah * 180LL) >> 16;
                cur_b1_q16 += (((static_cast<std::int64_t>(ph.b1) + b1_open_boost) << 16) - cur_b1_q16) >> 3;
                cur_b2_q16 += ((static_cast<std::int64_t>(ph.b2) << 16) - cur_b2_q16) >> 3;
                cur_b3_q16 += ((static_cast<std::int64_t>(ph.b3) << 16) - cur_b3_q16) >> 3;
                r1.configure(cur_f1, cur_b1_q16 >> 16);
                r2.configure(cur_f2, cur_b2_q16 >> 16);
                r3.configure(cur_f3, cur_b3_q16 >> 16);
                p2.configure(cur_f2, (cur_b2_q16 >> 16) + 35);
                p3.configure(cur_f3, (cur_b3_q16 >> 16) + 45);
            }

            // Pierrehumbert Natural Intonation Contour (NO synthetic sine organ vibrato!):
            const std::int64_t prog_q16 = static_cast<std::int64_t>((global_samp * 65536ull) / total_non_zero);
            std::int64_t tgt_f0_scale = is_question
                ? (62500LL + math::mul_q16(prog_q16, 13500LL))
                : (68500LL - math::mul_q16(prog_q16, 11500LL));
            if (global_samp < 4080u) {
                tgt_f0_scale -= static_cast<std::int64_t>((4080u - global_samp) * 4200ull / 4080ull);
            }
            if (ph.stressed && ph.cls == PhClass::Vowel) {
                const std::int64_t acc_ang = floor_div(u_ph_q16 * math::kPiQ16, 65536LL);
                tgt_f0_scale += math::mul_q16(math::sin_q16(acc_ang), 9800LL);
            }
            if (ph.phrase_final && !is_question && u_ph_q16 > 32768LL) {
                tgt_f0_scale -= ((u_ph_q16 - 32768LL) * 4200LL) / 32768LL;
            }
            cur_f0_scale_q16 += (tgt_f0_scale - cur_f0_scale_q16) >> 8;

            const std::int64_t inst_f0_hz = std::clamp<std::int64_t>(
                math::mul_q16(static_cast<std::int64_t>(res.plan.pitch_hz), cur_f0_scale_q16 + jitter_q16),
                65LL, 340LL);
            const std::int64_t glot_inc_q16 = floor_div(inst_f0_hz * 65536LL, 48000LL);

            // Cycle-synchronous Fant-LF C^1-smooth glottal flow derivative + biological jitter/shimmer
            const std::int64_t prev_phase = glottal_phase_q16;
            glottal_phase_q16 = floor_mod(glottal_phase_q16 + glot_inc_q16, 65536LL);
            if (glottal_phase_q16 < prev_phase) {
                jitter_q16 = (jitter_q16 * 3LL + ((next_noise_q16() * 340LL) >> 16)) / 4LL;
                const std::int64_t sh_delta = (next_noise_q16() * 1350LL) >> 16;
                shimmer_q16 = (shimmer_q16 * 3LL + (65536LL + sh_delta)) / 4LL;
            }

            std::int64_t glot_raw = 0;
            if (glottal_phase_q16 < 38000LL) {
                const std::int64_t open_ang = floor_div(glottal_phase_q16 * 3LL * math::kHalfPiQ16, 38000LL);
                const std::int64_t s = math::sin_q16(open_ang);
                glot_raw = (s >= 0) ? math::mul_q16(s, 46000LL) : math::mul_q16(s, 64000LL);
            } else if (glottal_phase_q16 < 40200LL) {
                const std::int64_t ret_ang = floor_div((glottal_phase_q16 - 38000LL) * math::kHalfPiQ16, 2200LL);
                glot_raw = -math::mul_q16(math::cos_q16(ret_ang), 64000LL);
            }

            const std::int64_t tilt_alpha = ph.stressed ? 38000LL : 31000LL;
            glot_tilt_q16 += math::mul_q16(glot_raw - glot_tilt_q16, tilt_alpha);

            const std::int64_t fund_ang = floor_div(glottal_phase_q16 * 2LL * math::kPiQ16, 65536LL);
            const std::int64_t avs_chest = math::mul_q16(math::sin_q16(fund_ang), 5500LL);
            const std::int64_t glot_voiced = math::mul_q16(glot_tilt_q16 + avs_chest, shimmer_q16);

            const std::int64_t white = next_noise_q16();
            const std::int64_t hp_noise = white - math::mul_q16(prev_noise, 50000LL);
            prev_noise = white;

            // Unchopped smooth aspiration during voiceless intervals (cur_av < 10000) -> ZERO 120 Hz robot buzz!
            const std::int64_t asp_mod = (cur_av < 10000LL)
                ? cur_ah
                : ((glottal_phase_q16 < 38000LL) ? cur_ah : (cur_ah / 2LL));
            std::int64_t tract_in = math::mul_q16(glot_voiced, cur_av) + math::mul_q16(hp_noise, asp_mod);
            const std::int64_t bright_in = math::mul_q16(math::mul_q16(glot_raw, shimmer_q16), cur_av) +
                                           math::mul_q16(hp_noise, asp_mod);

            if (ph.cls == PhClass::Nasal) {
                const std::int64_t notch = (tract_in + prev_nasal_x) / 2;
                prev_nasal_x = tract_in;
                tract_in = notch;
            }

            // 1. 5-Formant Unity-DC Klatt Cascade Vocal Tract + Lip Radiation (1 - 0.94 z^-1, §14.4)
            const std::int64_t y1 = r1.step(tract_in);
            const std::int64_t y2 = r2.step(y1);
            const std::int64_t y3 = r3.step(y2);
            const std::int64_t y4 = r4.step(y3);
            const std::int64_t cascade_out = r5.step(y4);
            const std::int64_t cascade_mix = (cascade_out / 4LL) +
                                             (cascade_out - math::mul_q16(61600LL, prev_cascade_out)) * 3LL;
            prev_cascade_out = cascade_out;

            // 2. Parallel High-Formant Articulation Branch with Continuous Spread-vs-Rounded Lip Radiation
            const std::int64_t diff_src = (bright_in - prev_glot_src) * 4LL;
            prev_glot_src = bright_in;
            const std::int64_t par_f2 = (ph.cls == PhClass::Nasal) ? 0LL : p2.step(diff_src);
            const std::int64_t par_f3 = (ph.cls == PhClass::Nasal) ? 0LL : p3.step(diff_src);

            const std::int64_t f2_unscaled = (cur_f2 * 65536LL) / vt_scale_q16;
            const std::int64_t lip_spread_q16 = std::clamp<std::int64_t>(
                ((f2_unscaled - 950LL) * 65536LL) / 1150LL, 0LL, 65536LL);
            const std::int64_t f2_gain_q16 = 14000LL + math::mul_q16(lip_spread_q16, 175000LL);
            const std::int64_t f3_gain_q16 = 5000LL  + math::mul_q16(lip_spread_q16, 95000LL);

            // 3. Dedicated 3-Band Parallel Consonant Frication + Diffuse Labial Bypass (AB)
            const std::int64_t fric_in = math::mul_q16(hp_noise, cur_af);
            const std::int64_t f_lab = fric_lab.step(fric_in);
            const std::int64_t f_pal = fric_pal.step(fric_in);
            const std::int64_t f_alv = fric_alv.step(fric_in);
            const std::int64_t fric_sum = math::mul_q16(f_lab, cur_w_lab_q16) +
                                          math::mul_q16(f_pal, cur_w_pal_q16) +
                                          math::mul_q16(f_alv, cur_w_alv_q16) +
                                          math::mul_q16(fric_in, cur_w_ab_q16);

            std::int64_t sample_q16 = cascade_mix +
                                      math::mul_q16(par_f2, f2_gain_q16) -
                                      math::mul_q16(par_f3, f3_gain_q16) +
                                      math::mul_q16(fric_sum, 11500LL);

            // Gentle DC blocker (fc ~ 18 Hz)
            dc_lp_q16 += (sample_q16 - dc_lp_q16) >> 9;
            sample_q16 -= dc_lp_q16;

            raw_q16.push_back(sample_q16);
            const std::int64_t ab = (sample_q16 < 0) ? -sample_q16 : sample_q16;
            if (ab > peak_q16) peak_q16 = ab;
        }
    }

    // Gentle warm soft-knee normalization to [-0.88, +0.88] with smooth 8 ms fade-in/out!
    const std::int64_t norm_div = std::max<std::int64_t>(peak_q16, 16384LL);
    const std::size_t n_out = raw_q16.size();
    float max_abs = 0.0f;
    for (std::size_t idx = 0; idx < n_out; ++idx) {
        std::int64_t s = raw_q16[idx];
        if (idx < 384u) s = (s * static_cast<std::int64_t>(idx)) / 384LL;
        if (n_out - idx < 384u) s = (s * static_cast<std::int64_t>(n_out - idx)) / 384LL;

        const std::int64_t lin_q16 = floor_div(s * 72000LL, norm_div);
        const std::int64_t abs_lin = (lin_q16 < 0) ? -lin_q16 : lin_q16;
        const std::int64_t denom_q16 = 65536LL + (abs_lin * 19660LL) / 65536LL;
        const std::int64_t comp_q16 = floor_div(lin_q16 * 57671LL, denom_q16);
        const float f = std::clamp(static_cast<float>(comp_q16) / 65536.0f, -1.0f, 1.0f);
        res.pcm_mono_48k.push_back(f);
        const float af = (f < 0.0f) ? -f : f;
        if (af > max_abs) max_abs = af;
    }
    res.max_abs = max_abs;
    return res;
}

} // namespace islwe::media::voice
