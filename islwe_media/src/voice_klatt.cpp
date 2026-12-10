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

// Zero standard-library floating-point math in this translation unit. Pure Q16.16 fixed-point Klatt & Klatt (1990)
// expressive human speech synthesizer with:
//   - Per-clause ToBI / Fujisaki intonation phrases (L-H% comma continuation rise + F0 reset,
//     !H* downstepped nuclear accents, L-L% declarative cadence, L* H-H% yes/no questions,
//     WH-question focus peak, and H*! emphatic exclamations)
//   - 744-word ARPAbet stress lexicon (0=unstressed/reduced, 1=primary, 2=secondary; provenance unconfirmed)
//   - Connected-speech allophony: intervocalic alveolar tap [ɾ] ("water", "steady"),
//     post-/s/ stop de-aspiration ("stone", "stalker"), unreleased/soft coda stops ("rock", "deep")
//   - Nasal pole-zero anti-resonator notch (FNZ/FNP) with anticipatory vowel nasalization
//   - Dynamic Fant-LF open quotient (OQ) + covarying spectral tilt & microprosodic F0 (§15.4.1).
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
    AlveolarFlap = 9,
    Pause = 10,
};

enum class BoundaryKind : std::uint8_t {
    None = 0,
    CommaContinuation = 1,
    DeclarativeStop = 2,
    YesNoQuestion = 3,
    WhQuestion = 4,
    Exclamation = 5,
};

struct PhTarget {
    PhClass cls{PhClass::Vowel};
    std::int32_t f1{500}, b1{85};
    std::int32_t f2{1500}, b2{110};
    std::int32_t f3{2500}, b3{145};
    std::int32_t fric_hz{0}, fric_bw{550};
    std::int32_t dur_ms{80};
    std::int32_t av_q16{65536}; // Voicing amplitude [0.65536]
    std::int32_t af_q16{0};     // Frication amplitude [0.65536]
    std::int32_t ah_q16{2200};  // Aspiration breathiness [0.65536]
    std::uint8_t stress{0};     // 0=unstressed, 1=primary pitch accent, 2=secondary
    bool word_initial{false};
    bool word_final{false};
    bool post_sibilant{false};
    bool phrase_final{false};
    BoundaryKind boundary{BoundaryKind::None};
    std::uint16_t clause_idx{0};
    std::uint8_t accent_ord{0}; // 0, 1, 2... within clause for natural !H* downstep
};

// Natural warm-bandwidth Klatt (1980 / 1990) phoneme inventory
inline constexpr PhTarget P_AA{PhClass::Vowel, 720, 92, 1090, 105, 2440, 145, 0, 0, 106, 65536, 0, 2200};
inline constexpr PhTarget P_AE{PhClass::Vowel, 655, 88, 1720, 112, 2410, 145, 0, 0, 100, 65536, 0, 2200};
inline constexpr PhTarget P_AH{PhClass::Vowel, 590, 88, 1220, 108, 2390, 145, 0, 0, 86, 62500, 0, 2100};
inline constexpr PhTarget P_AX{PhClass::Vowel, 495, 94,  1440, 118, 2440, 150, 0, 0, 56,
                               53000,          0,   2300}; // True reduced schwa [ə]
inline constexpr PhTarget P_AO{PhClass::Vowel, 565, 88, 845, 95, 2410, 145, 0, 0, 104, 65536, 0, 2100};
inline constexpr PhTarget P_EH{PhClass::Vowel, 530, 84, 1840, 114, 2480, 145, 0, 0, 88, 64000, 0, 2200};
inline constexpr PhTarget P_ER{PhClass::Vowel, 480, 88, 1345, 108, 1685, 132, 0, 0, 96, 64000, 0, 2100};
inline constexpr PhTarget P_IH{PhClass::Vowel, 395, 80, 1985, 114, 2555, 150, 0, 0, 72, 61500, 0, 2100};
inline constexpr PhTarget P_IY{PhClass::Vowel, 285, 74, 2295, 114, 3010, 158, 0, 0, 96, 64500, 0, 2100};
inline constexpr PhTarget P_UH{PhClass::Vowel, 440, 84, 1030, 100, 2240, 140, 0, 0, 72, 61500, 0, 2000};
inline constexpr PhTarget P_UW{PhClass::Vowel, 315, 78, 870, 94, 2240, 135, 0, 0, 96, 64500, 0, 2000};

// Glides, Liquids & Intervocalic Alveolar Flap [ɾ]
inline constexpr PhTarget P_L{PhClass::Glide, 365, 88, 1060, 115, 2660, 155, 0, 0, 60, 55000, 0, 1800};
inline constexpr PhTarget P_R{PhClass::Glide, 415, 88, 1280, 115, 1625, 138, 0, 0, 60, 55000, 0, 1800};
inline constexpr PhTarget P_W{PhClass::Glide, 305, 84, 740, 98, 2220, 140, 0, 0, 56, 55000, 0, 1700};
inline constexpr PhTarget P_Y{PhClass::Glide, 280, 78, 2220, 118, 2950, 158, 0, 0, 54, 55000, 0, 1700};
inline constexpr PhTarget P_DX{PhClass::AlveolarFlap, 325, 95, 1690, 130, 2600, 165, 3200, 950, 28, 43000, 6500, 1600};

// Nasals (coupled with FNZ/FNP pole-zero branch)
inline constexpr PhTarget P_M{PhClass::Nasal, 260, 110, 980, 150, 2250, 175, 0, 0, 64, 50000, 0, 1300};
inline constexpr PhTarget P_N{PhClass::Nasal, 270, 110, 1680, 155, 2530, 180, 0, 0, 60, 50000, 0, 1300};
inline constexpr PhTarget P_NG{PhClass::Nasal, 275, 115, 2120, 165, 2740, 190, 0, 0, 66, 50000, 0, 1300};

// Fricatives & Soft Glottal Aspiration (all fricatives within 2200-5800 Hz band, §15.4.1)
inline constexpr PhTarget P_HH{PhClass::Aspiration, 490, 155, 1540, 205, 2500, 255, 2350, 720, 48, 16000, 18000, 22000};
inline constexpr PhTarget P_F{PhClass::VoicelessFric, 380, 145, 1150, 205, 2400, 265, 2750, 1150, 68, 0, 30000, 1200};
inline constexpr PhTarget P_TH{PhClass::VoicelessFric, 400, 145, 1550, 205, 2600, 265, 3300, 1250, 64, 0, 30000, 1000};
inline constexpr PhTarget P_S{PhClass::VoicelessFric, 380, 145, 1780, 195, 2750, 255, 5150, 1050, 78, 0, 39000, 3000};
inline constexpr PhTarget P_SH{PhClass::VoicelessFric, 380, 145, 1980, 195, 2550, 245, 3050, 820, 82, 0, 38000, 3000};
inline constexpr PhTarget P_V{PhClass::VoicedFric, 320, 115, 1100, 165, 2350, 225, 2650, 1050, 58, 44000, 15500, 2800};
inline constexpr PhTarget P_DH{PhClass::VoicedFric, 340, 115, 1580, 165, 2550, 225, 3100, 1150, 44, 46000, 11000, 2600};
inline constexpr PhTarget P_Z{PhClass::VoicedFric, 330, 115, 1780, 170, 2720, 225, 4950, 1050, 66, 42000, 28500, 2800};
inline constexpr PhTarget P_ZH{PhClass::VoicedFric, 335, 115, 1960, 170, 2560, 225, 3000, 840, 68, 42000, 27000, 2800};

// Stops & Affricates (place-accurate Delattre F2/F3 locus + natural VOT burst)
inline constexpr PhTarget P_P{PhClass::VoicelessStop, 340, 135, 880, 165, 2250, 215, 1400, 950, 64, 0, 25000, 26000};
inline constexpr PhTarget P_T{PhClass::VoicelessStop, 360, 135, 1780, 165, 2680, 215, 3850, 1000, 60, 0, 32000, 25000};
inline constexpr PhTarget P_K{PhClass::VoicelessStop, 360, 135, 2100, 175, 2450, 215, 2300, 900, 64, 0, 29000, 26000};
inline constexpr PhTarget P_B{PhClass::VoicedStop, 235, 100, 880, 145, 2250, 195, 1300, 900, 52, 31000, 14000, 4200};
inline constexpr PhTarget P_D{PhClass::VoicedStop, 245, 100, 1760, 145, 2650, 195, 3500, 950, 50, 31000, 17500, 4200};
inline constexpr PhTarget P_G{PhClass::VoicedStop, 245, 100, 2080, 155, 2420, 195, 2150, 850, 54, 31000, 16000, 4200};
inline constexpr PhTarget P_CH{PhClass::Affricate, 360, 135, 1980, 175, 2580, 225, 3250, 800, 80, 0, 38000, 15000};
inline constexpr PhTarget P_JH{PhClass::Affricate, 275, 110, 1980, 165, 2580, 215, 3150, 800, 72, 37000, 29000, 6000};

// Breath-group punctuation pauses ONLY (words within a clause flow continuously with zero robotic gaps)
inline constexpr PhTarget P_COMMA_GAP{PhClass::Pause, 500, 130, 1500, 150, 2500, 170, 0, 0, 150, 0, 0, 0};
inline constexpr PhTarget P_STOP_GAP{PhClass::Pause, 500, 130, 1500, 150, 2500, 170, 0, 0, 240, 0, 0, 0};

// Klatt (1980) Unity-DC Nasal Anti-Resonator (Zero Pair at FNZ/BNZ)
struct AntiResonatorQ16 {
    std::int64_t inv_a_q16{65536};
    std::int64_t b1_norm_q16{0};
    std::int64_t r2_norm_q16{0};
    std::int64_t x1{0};
    std::int64_t x2{0};

    void configure(std::int64_t fnz_hz, std::int64_t bnz_hz) noexcept {
        const std::int64_t f_c = std::clamp<std::int64_t>(fnz_hz, 200LL, 3000LL);
        const std::int64_t bw_c = std::clamp<std::int64_t>(bnz_hz, 80LL, 1200LL);
        const std::int64_t r_q16 = math::exp_q16(floor_div(-205887LL * bw_c, 48000LL));
        const std::int64_t w_q16 = floor_div(411775LL * f_c, 48000LL);
        const std::int64_t r2 = math::mul_q16(r_q16, r_q16);
        const std::int64_t b1 = 2LL * math::mul_q16(r_q16, math::cos_q16(w_q16));
        const std::int64_t denom = std::max<std::int64_t>(4096LL, 65536LL - b1 + r2);
        inv_a_q16 = floor_div(65536LL * 65536LL, denom);
        b1_norm_q16 = floor_div(-b1 * 65536LL, denom);
        r2_norm_q16 = floor_div(r2 * 65536LL, denom);
    }

    std::int64_t step(std::int64_t x_q16) noexcept {
        const std::int64_t y =
            math::mul_q16(inv_a_q16, x_q16) + math::mul_q16(b1_norm_q16, x1) + math::mul_q16(r2_norm_q16, x2);
        x2 = x1;
        x1 = x_q16;
        return std::clamp<std::int64_t>(y, -(1LL << 40), (1LL << 40));
    }
};

inline void push_diphthong(std::vector<PhTarget>& out, PhTarget nuc, PhTarget glide, std::uint8_t stress = 0) {
    nuc.dur_ms = (stress == 1) ? 86 : ((stress == 2) ? 66 : 46);
    nuc.stress = stress;
    if (stress == 1) {
        nuc.av_q16 = std::min<std::int32_t>(65535, (nuc.av_q16 * 108) / 100);
    } else if (stress == 0) {
        nuc.av_q16 = (nuc.av_q16 * 74) / 100;
    }
    glide.dur_ms = (stress == 1) ? 58 : ((stress == 2) ? 46 : 34);
    glide.stress = (stress == 1) ? 2u : 0u;
    if (stress == 1) {
        glide.av_q16 = std::min<std::int32_t>(65535, (glide.av_q16 * 102) / 100);
    } else if (stress == 0) {
        glide.av_q16 = (glide.av_q16 * 74) / 100;
    }
    out.push_back(nuc);
    out.push_back(glide);
}

inline void push_ph(std::vector<PhTarget>& out, PhTarget p, std::uint8_t stress = 0, std::int32_t dur_override = 0) {
    if (dur_override > 0) {
        p.dur_ms = dur_override;
    } else if (p.cls == PhClass::Vowel) {
        if (stress == 1) {
            p.dur_ms = (p.dur_ms * 124) / 100;
            p.av_q16 = std::min<std::int32_t>(65535, (p.av_q16 * 108) / 100);
        } else if (stress == 2) {
            p.dur_ms = (p.dur_ms * 105) / 100;
        } else {
            p.dur_ms = std::max<std::int32_t>(40, (p.dur_ms * 74) / 100);
            p.av_q16 = (p.av_q16 * 74) / 100;
        }
    }
    p.stress = stress;
    out.push_back(p);
}

inline bool is_function_word(std::string_view w) noexcept {
    static constexpr std::string_view kFunc[] = {
        "a",    "an",   "and", "are",   "as",   "at",   "be",    "been",  "but",  "by",   "can",  "do",
        "for",  "from", "had", "has",   "have", "he",   "her",   "his",   "if",   "in",   "into", "is",
        "it",   "its",  "may", "me",    "my",   "nor",  "of",    "on",    "or",   "our",  "she",  "so",
        "than", "that", "the", "their", "them", "then", "there", "these", "they", "this", "to",   "up",
        "us",   "was",  "we",  "were",  "will", "with", "would", "you",   "your"};
    for (auto fw : kFunc) {
        if (fw == w) return true;
    }
    return false;
}

inline bool is_wh_word(std::string_view w) noexcept {
    return w == "who" || w == "what" || w == "where" || w == "when" || w == "why" || w == "how" || w == "which" ||
           w == "whose";
}

// Parses CMU ARPAbet tokens with optional explicit syllable stress digits (0, 1, 2)
void append_arpabet_string(std::vector<PhTarget>& out, std::string_view arpa, bool allow_stress) {
    std::size_t i = 0;
    bool has_explicit_stress = false;
    for (char ch : arpa) {
        if (ch == '0' || ch == '1' || ch == '2') {
            has_explicit_stress = true;
            break;
        }
    }
    bool fallback_first_vowel = allow_stress && !has_explicit_stress;

    while (i < arpa.size()) {
        while (i < arpa.size() && arpa[i] == ' ')
            ++i;
        if (i >= arpa.size()) break;
        std::size_t j = i;
        while (j < arpa.size() && arpa[j] != ' ')
            ++j;
        std::string_view tok = arpa.substr(i, j - i);
        i = j;

        std::uint8_t st = 0;
        if (!tok.empty() && (tok.back() == '0' || tok.back() == '1' || tok.back() == '2')) {
            const char d = tok.back();
            tok.remove_suffix(1);
            if (allow_stress) {
                st = (d == '1') ? 1u : ((d == '2') ? 2u : 0u);
            }
        } else if (fallback_first_vowel) {
            st = 1u;
        }

        auto consume_fb = [&]() { fallback_first_vowel = false; };

        if (tok == "AA") {
            push_ph(out, P_AA, st);
            consume_fb();
        } else if (tok == "AE") {
            push_ph(out, P_AE, st);
            consume_fb();
        } else if (tok == "AH") {
            push_ph(out, (st == 0) ? P_AX : P_AH, st);
            if (st > 0) consume_fb();
        } else if (tok == "AX") {
            push_ph(out, P_AX, 0);
        } else if (tok == "AO") {
            push_ph(out, P_AO, st);
            consume_fb();
        } else if (tok == "EH") {
            push_ph(out, P_EH, st);
            consume_fb();
        } else if (tok == "ER") {
            push_ph(out, P_ER, st);
            consume_fb();
        } else if (tok == "IH") {
            push_ph(out, P_IH, st);
            consume_fb();
        } else if (tok == "IY") {
            push_ph(out, P_IY, st);
            consume_fb();
        } else if (tok == "UH") {
            push_ph(out, P_UH, st);
            consume_fb();
        } else if (tok == "UW") {
            push_ph(out, P_UW, st);
            consume_fb();
        } else if (tok == "EY") {
            push_diphthong(out, P_EH, P_IY, st);
            consume_fb();
        } else if (tok == "AY") {
            push_diphthong(out, P_AA, P_IY, st);
            consume_fb();
        } else if (tok == "OW") {
            push_diphthong(out, P_AO, P_UW, st);
            consume_fb();
        } else if (tok == "AW") {
            push_diphthong(out, P_AA, P_UW, st);
            consume_fb();
        } else if (tok == "OY") {
            push_diphthong(out, P_AO, P_IY, st);
            consume_fb();
        } else if (tok == "L")
            push_ph(out, P_L);
        else if (tok == "R")
            push_ph(out, P_R);
        else if (tok == "W")
            push_ph(out, P_W);
        else if (tok == "Y")
            push_ph(out, P_Y);
        else if (tok == "DX")
            push_ph(out, P_DX);
        else if (tok == "M")
            push_ph(out, P_M);
        else if (tok == "N")
            push_ph(out, P_N);
        else if (tok == "NG")
            push_ph(out, P_NG);
        else if (tok == "HH")
            push_ph(out, P_HH);
        else if (tok == "F")
            push_ph(out, P_F);
        else if (tok == "TH")
            push_ph(out, P_TH);
        else if (tok == "S")
            push_ph(out, P_S);
        else if (tok == "SH")
            push_ph(out, P_SH);
        else if (tok == "V")
            push_ph(out, P_V);
        else if (tok == "DH")
            push_ph(out, P_DH);
        else if (tok == "Z")
            push_ph(out, P_Z);
        else if (tok == "ZH")
            push_ph(out, P_ZH);
        else if (tok == "P")
            push_ph(out, P_P);
        else if (tok == "T")
            push_ph(out, P_T);
        else if (tok == "K")
            push_ph(out, P_K);
        else if (tok == "B")
            push_ph(out, P_B);
        else if (tok == "D")
            push_ph(out, P_D);
        else if (tok == "G")
            push_ph(out, P_G);
        else if (tok == "CH")
            push_ph(out, P_CH);
        else if (tok == "JH")
            push_ph(out, P_JH);
    }
}

struct LexEntry {
    std::string_view word;
    std::string_view arpa;
};

// 744-word ARPAbet lexicon (provenance unconfirmed; AP6-F47) with primary (1), secondary (2),
// unstressed schwa (AH0), and alveolar tap (DX) transcriptions.
inline constexpr LexEntry kKlattLexicon[] = {{"a", "AH0"},
                                             {"above", "AH0 B AH1 V"},
                                             {"abyss", "AH0 B IH1 S"},
                                             {"abyssal", "AH0 B IH1 S AH0 L"},
                                             {"acoustic", "AH0 K UW1 S T IH0 K"},
                                             {"across", "AH0 K R AO1 S"},
                                             {"active", "AE1 K T IH0 V"},
                                             {"activated", "AE1 K T IH0 V EY2 DX IH0 D"},
                                             {"after", "AE1 F T ER0"},
                                             {"again", "AH0 G EH1 N"},
                                             {"against", "AH0 G EH1 N S T"},
                                             {"ahead", "AH0 HH EH1 D"},
                                             {"air", "EH1 R"},
                                             {"airflow", "EH1 R F L OW2"},
                                             {"alert", "AH0 L ER1 T"},
                                             {"alive", "AH0 L AY1 V"},
                                             {"all", "AO1 L"},
                                             {"along", "AH0 L AO1 NG"},
                                             {"already", "AO0 L R EH1 DX IY0"},
                                             {"also", "AO1 L S OW0"},
                                             {"always", "AO1 L W EY2 Z"},
                                             {"ambush", "AE1 M B UH2 SH"},
                                             {"among", "AH0 M AH1 NG"},
                                             {"amulet", "AE1 M Y AH0 L AH0 T"},
                                             {"an", "AH0 N"},
                                             {"ancient", "EY1 N SH AH0 N T"},
                                             {"anchor", "AE1 NG K ER0"},
                                             {"anchored", "AE1 NG K ER0 D"},
                                             {"and", "AH0 N D"},
                                             {"another", "AH0 N AH1 DH ER0"},
                                             {"antiseptic", "AE2 N T IH0 S EH1 P T IH0 K"},
                                             {"any", "EH1 N IY0"},
                                             {"aquifer", "AE1 K W AH0 F ER0"},
                                             {"arch", "AA1 R CH"},
                                             {"arched", "AA1 R CH T"},
                                             {"archway", "AA1 R CH W EY2"},
                                             {"are", "AA0 R"},
                                             {"area", "EH1 R IY0 AH0"},
                                             {"areas", "EH1 R IY0 AH0 Z"},
                                             {"around", "AH0 R AW1 N D"},
                                             {"artifact", "AA1 R DX AH0 F AE2 K T"},
                                             {"as", "AE0 Z"},
                                             {"ashlar", "AE1 SH L ER0"},
                                             {"at", "AE0 T"},
                                             {"aureole", "AO1 R IY0 OW2 L"},
                                             {"away", "AH0 W EY1"},
                                             {"back", "B AE1 K"},
                                             {"balance", "B AE1 L AH0 N S"},
                                             {"basalt", "B AH0 S AO1 L T"},
                                             {"bastion", "B AE1 S CH AH0 N"},
                                             {"bat", "B AE1 T"},
                                             {"bats", "B AE1 T S"},
                                             {"be", "B IY0"},
                                             {"beacon", "B IY1 K AH0 N"},
                                             {"beam", "B IY1 M"},
                                             {"beams", "B IY1 M Z"},
                                             {"because", "B IH0 K AO1 Z"},
                                             {"bed", "B EH1 D"},
                                             {"beds", "B EH1 D Z"},
                                             {"been", "B IH0 N"},
                                             {"before", "B IH0 F AO1 R"},
                                             {"behind", "B IH0 HH AY1 N D"},
                                             {"below", "B IH0 L OW1"},
                                             {"beneath", "B IH0 N IY1 TH"},
                                             {"better", "B EH1 DX ER0"},
                                             {"between", "B IH0 T W IY1 N"},
                                             {"beware", "B IH0 W EH1 R"},
                                             {"beyond", "B IY0 AA1 N D"},
                                             {"bioluminescent", "B AY2 OW0 L UW2 M AH0 N EH1 S AH0 N T"},
                                             {"black", "B L AE1 K"},
                                             {"blast", "B L AE1 S T"},
                                             {"blaze", "B L EY1 Z"},
                                             {"blind", "B L AY1 N D"},
                                             {"blood", "B L AH1 D"},
                                             {"blue", "B L UW1"},
                                             {"body", "B AA1 DX IY0"},
                                             {"bone", "B OW1 N"},
                                             {"bore", "B AO1 R"},
                                             {"both", "B OW1 TH"},
                                             {"bottom", "B AA1 DX AH0 M"},
                                             {"boulder", "B OW1 L D ER0"},
                                             {"boulders", "B OW1 L D ER0 Z"},
                                             {"braced", "B R EY1 S T"},
                                             {"brazier", "B R EY1 ZH ER0"},
                                             {"breach", "B R IY1 CH"},
                                             {"breadcrumb", "B R EH1 D K R AH2 M"},
                                             {"breath", "B R EH1 TH"},
                                             {"breathable", "B R IY1 DH AH0 B AH0 L"},
                                             {"breathe", "B R IY1 DH"},
                                             {"brenna", "B R EH1 N AH0"},
                                             {"bridge", "B R IH1 JH"},
                                             {"bright", "B R AY1 T"},
                                             {"broken", "B R OW1 K AH0 N"},
                                             {"bronze", "B R AA1 N Z"},
                                             {"built", "B IH1 L T"},
                                             {"burn", "B ER1 N"},
                                             {"burning", "B ER1 N IH0 NG"},
                                             {"but", "B AH0 T"},
                                             {"by", "B AY0"},
                                             {"cable", "K EY1 B AH0 L"},
                                             {"cage", "K EY1 JH"},
                                             {"calcite", "K AE1 L S AY2 T"},
                                             {"call", "K AO1 L"},
                                             {"calm", "K AA1 M"},
                                             {"came", "K EY1 M"},
                                             {"can", "K AH0 N"},
                                             {"cannot", "K AE1 N AA2 T"},
                                             {"canyon", "K AE1 N Y AH0 N"},
                                             {"careful", "K EH1 R F UH0 L"},
                                             {"cartographer", "K AA0 R T AA1 G R AH0 F ER0"},
                                             {"carved", "K AA1 R V D"},
                                             {"cave", "K EY1 V"},
                                             {"cavefish", "K EY1 V F IH2 SH"},
                                             {"cavern", "K AE1 V ER0 N"},
                                             {"caverns", "K AE1 V ER0 N Z"},
                                             {"ceiling", "S IY1 L IH0 NG"},
                                             {"center", "S EH1 N T ER0"},
                                             {"chain", "CH EY1 N"},
                                             {"chamber", "CH EY1 M B ER0"},
                                             {"chambers", "CH EY1 M B ER0 Z"},
                                             {"channel", "CH AE1 N AH0 L"},
                                             {"channels", "CH AE1 N AH0 L Z"},
                                             {"chasm", "K AE1 Z AH0 M"},
                                             {"check", "CH EH1 K"},
                                             {"checkpoint", "CH EH1 K P OY2 N T"},
                                             {"chill", "CH IH1 L"},
                                             {"chitin", "K AY1 T IH0 N"},
                                             {"chokedamp", "CH OW1 K D AE2 M P"},
                                             {"cistern", "S IH1 S T ER0 N"},
                                             {"city", "S IH1 DX IY0"},
                                             {"clean", "K L IY1 N"},
                                             {"clear", "K L IH1 R"},
                                             {"climb", "K L AY1 M"},
                                             {"climbing", "K L AY1 M IH0 NG"},
                                             {"close", "K L OW1 S"},
                                             {"closed", "K L OW1 Z D"},
                                             {"coal", "K OW1 L"},
                                             {"cobble", "K AA1 B AH0 L"},
                                             {"cold", "K OW1 L D"},
                                             {"collapse", "K AH0 L AE1 P S"},
                                             {"collapsed", "K AH0 L AE1 P S T"},
                                             {"collar", "K AA1 L ER0"},
                                             {"column", "K AA1 L AH0 M"},
                                             {"columns", "K AA1 L AH0 M Z"},
                                             {"come", "K AH1 M"},
                                             {"commons", "K AA1 M AH0 N Z"},
                                             {"compass", "K AH1 M P AH0 S"},
                                             {"conduit", "K AA1 N D UW0 IH0 T"},
                                             {"connected", "K AH0 N EH1 K T IH0 D"},
                                             {"cool", "K UW1 L"},
                                             {"copper", "K AA1 P ER0"},
                                             {"cord", "K AO1 R D"},
                                             {"corridor", "K AO1 R AH0 D ER0"},
                                             {"counterweight", "K AW1 N T ER0 W EY2 T"},
                                             {"craft", "K R AE1 F T"},
                                             {"crate", "K R EY1 T"},
                                             {"crates", "K R EY1 T S"},
                                             {"crawl", "K R AO1 L"},
                                             {"cricket", "K R IH1 K IH0 T"},
                                             {"crickets", "K R IH1 K IH0 T S"},
                                             {"cross", "K R AO1 S"},
                                             {"crouch", "K R AW1 CH"},
                                             {"crust", "K R AH1 S T"},
                                             {"crypt", "K R IH1 P T"},
                                             {"crystal", "K R IH1 S T AH0 L"},
                                             {"crystals", "K R IH1 S T AH0 L Z"},
                                             {"current", "K ER1 AH0 N T"},
                                             {"currents", "K ER1 AH0 N T S"},
                                             {"damp", "D AE1 M P"},
                                             {"danger", "D EY1 N JH ER0"},
                                             {"dangerous", "D EY1 N JH ER0 AH0 S"},
                                             {"dark", "D AA1 R K"},
                                             {"darkness", "D AA1 R K N AH0 S"},
                                             {"davy", "D EY1 V IY0"},
                                             {"dead", "D EH1 D"},
                                             {"death", "D EH1 TH"},
                                             {"debris", "D AH0 B R IY1"},
                                             {"deep", "D IY1 P"},
                                             {"deeper", "D IY1 P ER0"},
                                             {"deepfolk", "D IY1 P F OW2 K"},
                                             {"defeated", "D IH0 F IY1 DX IH0 D"},
                                             {"delver", "D EH1 L V ER0"},
                                             {"delvers", "D EH1 L V ER0 Z"},
                                             {"depth", "D EH1 P TH"},
                                             {"depths", "D EH1 P TH S"},
                                             {"descend", "D IH0 S EH1 N D"},
                                             {"detected", "D IH0 T EH1 K T IH0 D"},
                                             {"diagnostic", "D AY2 AH0 G N AA1 S T IH0 K"},
                                             {"direction", "D ER0 EH1 K SH AH0 N"},
                                             {"distant", "D IH1 S T AH0 N T"},
                                             {"district", "D IH1 S T R IH0 K T"},
                                             {"dive", "D AY1 V"},
                                             {"diving", "D AY1 V IH0 NG"},
                                             {"do", "D UW0"},
                                             {"dome", "D OW1 M"},
                                             {"door", "D AO1 R"},
                                             {"doused", "D AW1 S T"},
                                             {"down", "D AW1 N"},
                                             {"draft", "D R AE1 F T"},
                                             {"drainage", "D R EY1 N IH0 JH"},
                                             {"drift", "D R IH1 F T"},
                                             {"drifts", "D R IH1 F T S"},
                                             {"drip", "D R IH1 P"},
                                             {"dripping", "D R IH1 P IH0 NG"},
                                             {"drives", "D R AY1 V Z"},
                                             {"drop", "D R AA1 P"},
                                             {"dropped", "D R AA1 P T"},
                                             {"dry", "D R AY1"},
                                             {"dungeon", "D AH1 N JH AH0 N"},
                                             {"dungeons", "D AH1 N JH AH0 N Z"},
                                             {"dust", "D AH1 S T"},
                                             {"each", "IY1 CH"},
                                             {"earth", "ER1 TH"},
                                             {"east", "IY1 S T"},
                                             {"echo", "EH1 K OW0"},
                                             {"echoes", "EH1 K OW0 Z"},
                                             {"edge", "EH1 JH"},
                                             {"empty", "EH1 M P T IY0"},
                                             {"enough", "IH0 N AH1 F"},
                                             {"enter", "EH1 N T ER0"},
                                             {"escape", "IH0 S K EY1 P"},
                                             {"even", "IY1 V IH0 N"},
                                             {"every", "EH1 V R IY0"},
                                             {"excavate", "EH1 K S K AH0 V EY2 T"},
                                             {"explored", "IH0 K S P L AO1 R D"},
                                             {"eyes", "AY1 Z"},
                                             {"face", "F EY1 S"},
                                             {"fall", "F AO1 L"},
                                             {"fallen", "F AO1 L AH0 N"},
                                             {"falling", "F AO1 L IH0 NG"},
                                             {"far", "F AA1 R"},
                                             {"fast", "F AE1 S T"},
                                             {"fault", "F AO1 L T"},
                                             {"feel", "F IY1 L"},
                                             {"feet", "F IY1 T"},
                                             {"fill", "F IH1 L"},
                                             {"fills", "F IH1 L Z"},
                                             {"find", "F AY1 N D"},
                                             {"fine", "F AY1 N"},
                                             {"fire", "F AY1 ER0"},
                                             {"firedamp", "F AY1 ER0 D AE2 M P"},
                                             {"first", "F ER1 S T"},
                                             {"fish", "F IH1 SH"},
                                             {"fissure", "F IH1 SH ER0"},
                                             {"flame", "F L EY1 M"},
                                             {"flare", "F L EH1 R"},
                                             {"flares", "F L EH1 R Z"},
                                             {"flood", "F L AH1 D"},
                                             {"flooded", "F L AH1 DX IH0 D"},
                                             {"floor", "F L AO1 R"},
                                             {"flora", "F L AO1 R AH0"},
                                             {"flow", "F L OW1"},
                                             {"flowing", "F L OW1 IH0 NG"},
                                             {"flowstone", "F L OW1 S T OW2 N"},
                                             {"follow", "F AA1 L OW0"},
                                             {"footsteps", "F UH1 T S T EH2 P S"},
                                             {"for", "F ER0"},
                                             {"forge", "F AO1 R JH"},
                                             {"forged", "F AO1 R JH D"},
                                             {"formant", "F AO1 R M AH0 N T"},
                                             {"found", "F AW1 N D"},
                                             {"free", "F R IY1"},
                                             {"fresh", "F R EH1 SH"},
                                             {"from", "F R AH0 M"},
                                             {"fungi", "F AH1 NG G AY2"},
                                             {"fungus", "F AH1 NG G AH0 S"},
                                             {"gallery", "G AE1 L ER0 IY0"},
                                             {"gas", "G AE1 S"},
                                             {"gases", "G AE1 S IH0 Z"},
                                             {"gate", "G EY1 T"},
                                             {"gather", "G AE1 DH ER0"},
                                             {"geode", "JH IY1 OW2 D"},
                                             {"giant", "JH AY1 AH0 N T"},
                                             {"give", "G IH1 V"},
                                             {"glow", "G L OW1"},
                                             {"glowing", "G L OW1 IH0 NG"},
                                             {"glowworm", "G L OW1 W ER2 M"},
                                             {"go", "G OW1"},
                                             {"gold", "G OW1 L D"},
                                             {"good", "G UH1 D"},
                                             {"granite", "G R AE1 N IH0 T"},
                                             {"gravel", "G R AE1 V AH0 L"},
                                             {"great", "G R EY1 T"},
                                             {"grotto", "G R AA1 DX OW0"},
                                             {"ground", "G R AW1 N D"},
                                             {"grove", "G R OW1 V"},
                                             {"guard", "G AA1 R D"},
                                             {"guide", "G AY1 D"},
                                             {"guideline", "G AY1 D L AY2 N"},
                                             {"hall", "HH AO1 L"},
                                             {"halt", "HH AO1 L T"},
                                             {"hammer", "HH AE1 M ER0"},
                                             {"hand", "HH AE1 N D"},
                                             {"hanging", "HH AE1 NG IH0 NG"},
                                             {"hard", "HH AA1 R D"},
                                             {"has", "HH AE0 Z"},
                                             {"haulage", "HH AO1 L IH0 JH"},
                                             {"have", "HH AE0 V"},
                                             {"hazard", "HH AE1 Z ER0 D"},
                                             {"head", "HH EH1 D"},
                                             {"health", "HH EH1 L TH"},
                                             {"hear", "HH IH1 R"},
                                             {"heard", "HH ER1 D"},
                                             {"hearth", "HH AA1 R TH"},
                                             {"heat", "HH IY1 T"},
                                             {"heavy", "HH EH1 V IY0"},
                                             {"help", "HH EH1 L P"},
                                             {"here", "HH IH1 R"},
                                             {"hidden", "HH IH1 D AH0 N"},
                                             {"hide", "HH AY1 D"},
                                             {"hides", "HH AY1 D Z"},
                                             {"high", "HH AY1"},
                                             {"higher", "HH AY1 ER0"},
                                             {"hoist", "HH OY1 S T"},
                                             {"hold", "HH OW1 L D"},
                                             {"hole", "HH OW1 L"},
                                             {"hollow", "HH AA1 L OW0"},
                                             {"home", "HH OW1 M"},
                                             {"how", "HH AW1"},
                                             {"hunt", "HH AH1 N T"},
                                             {"hunts", "HH AH1 N T S"},
                                             {"hurt", "HH ER1 T"},
                                             {"hydraulic", "HH AY0 D R AO1 L IH0 K"},
                                             {"hypothermia", "HH AY2 P AH0 TH ER1 M IY0 AH0"},
                                             {"ice", "AY1 S"},
                                             {"if", "IH0 F"},
                                             {"in", "IH0 N"},
                                             {"inside", "IH0 N S AY1 D"},
                                             {"intact", "IH0 N T AE1 K T"},
                                             {"into", "IH0 N T AH0"},
                                             {"iron", "AY1 ER0 N"},
                                             {"ironwatch", "AY1 ER0 N W AA2 CH"},
                                             {"is", "IH0 Z"},
                                             {"isopod", "AY1 S AH0 P AA2 D"},
                                             {"isopods", "AY1 S AH0 P AA2 D Z"},
                                             {"it", "IH0 T"},
                                             {"its", "IH0 T S"},
                                             {"just", "JH AH1 S T"},
                                             {"karst", "K AA1 R S T"},
                                             {"keep", "K IY1 P"},
                                             {"key", "K IY1"},
                                             {"khar", "K AA1 R"},
                                             {"klatt", "K L AE1 T"},
                                             {"know", "N OW1"},
                                             {"known", "N OW1 N"},
                                             {"ladder", "L AE1 DX ER0"},
                                             {"lake", "L EY1 K"},
                                             {"lamp", "L AE1 M P"},
                                             {"lantern", "L AE1 N T ER0 N"},
                                             {"lanterns", "L AE1 N T ER0 N Z"},
                                             {"large", "L AA1 R JH"},
                                             {"last", "L AE1 S T"},
                                             {"lava", "L AA1 V AH0"},
                                             {"lead", "L IY1 D"},
                                             {"leads", "L IY1 D Z"},
                                             {"leave", "L IY1 V"},
                                             {"ledge", "L EH1 JH"},
                                             {"left", "L EH1 F T"},
                                             {"level", "L EH1 V AH0 L"},
                                             {"lever", "L EH1 V ER0"},
                                             {"lie", "L AY1"},
                                             {"lies", "L AY1 Z"},
                                             {"life", "L AY1 F"},
                                             {"lift", "L IH1 F T"},
                                             {"light", "L AY1 T"},
                                             {"limestone", "L AY1 M S T OW2 N"},
                                             {"line", "L AY1 N"},
                                             {"listen", "L IH1 S AH0 N"},
                                             {"lit", "L IH1 T"},
                                             {"little", "L IH1 DX AH0 L"},
                                             {"live", "L IH1 V"},
                                             {"living", "L IH1 V IH0 NG"},
                                             {"location", "L OW0 K EY1 SH AH0 N"},
                                             {"long", "L AO1 NG"},
                                             {"look", "L UH1 K"},
                                             {"lost", "L AO1 S T"},
                                             {"low", "L OW1"},
                                             {"lower", "L OW1 ER0"},
                                             {"lurker", "L ER1 K ER0"},
                                             {"lurkers", "L ER1 K ER0 Z"},
                                             {"magnesium", "M AE0 G N IY1 Z IY0 AH0 M"},
                                             {"make", "M EY1 K"},
                                             {"many", "M EH1 N IY0"},
                                             {"map", "M AE1 P"},
                                             {"maps", "M AE1 P S"},
                                             {"mark", "M AA1 R K"},
                                             {"marked", "M AA1 R K T"},
                                             {"masonry", "M EY1 S AH0 N R IY0"},
                                             {"master", "M AE1 S T ER0"},
                                             {"matter", "M AE1 DX ER0"},
                                             {"may", "M EY0"},
                                             {"me", "M IY0"},
                                             {"metal", "M EH1 DX AH0 L"},
                                             {"methane", "M EH1 TH EY2 N"},
                                             {"mill", "M IH1 L"},
                                             {"mine", "M AY1 N"},
                                             {"minecart", "M AY1 N K AA2 R T"},
                                             {"miner", "M AY1 N ER0"},
                                             {"miners", "M AY1 N ER0 Z"},
                                             {"mines", "M AY1 N Z"},
                                             {"mist", "M IH1 S T"},
                                             {"more", "M AO1 R"},
                                             {"move", "M UW1 V"},
                                             {"movement", "M UW1 V M AH0 N T"},
                                             {"moving", "M UW1 V IH0 NG"},
                                             {"much", "M AH1 CH"},
                                             {"mushroom", "M AH1 SH R UW2 M"},
                                             {"mushrooms", "M AH1 SH R UW2 M Z"},
                                             {"must", "M AH1 S T"},
                                             {"my", "M AY0"},
                                             {"mycelium", "M AY0 S IY1 L IY0 AH0 M"},
                                             {"narrow", "N AE1 R OW0"},
                                             {"natural", "N AE1 CH ER0 AH0 L"},
                                             {"near", "N IH1 R"},
                                             {"nearby", "N IH1 R B AY1"},
                                             {"need", "N IY1 D"},
                                             {"never", "N EH1 V ER0"},
                                             {"new", "N UW1"},
                                             {"next", "N EH1 K S T"},
                                             {"night", "N AY1 T"},
                                             {"no", "N OW1"},
                                             {"noise", "N OY1 Z"},
                                             {"north", "N AO1 R TH"},
                                             {"not", "N AA1 T"},
                                             {"now", "N AW1"},
                                             {"observatory", "AH0 B Z ER1 V AH0 T AO2 R IY0"},
                                             {"observed", "AH0 B Z ER1 V D"},
                                             {"of", "AH0 V"},
                                             {"off", "AO1 F"},
                                             {"oil", "OY1 L"},
                                             {"old", "OW1 L D"},
                                             {"on", "AA0 N"},
                                             {"once", "W AH1 N S"},
                                             {"one", "W AH1 N"},
                                             {"only", "OW1 N L IY0"},
                                             {"open", "OW1 P AH0 N"},
                                             {"or", "AO0 R"},
                                             {"ore", "AO1 R"},
                                             {"other", "AH1 DH ER0"},
                                             {"our", "AW0 ER0"},
                                             {"out", "AW1 T"},
                                             {"over", "OW1 V ER0"},
                                             {"overburden", "OW1 V ER0 B ER2 D AH0 N"},
                                             {"oxygen", "AA1 K S IH0 JH AH0 N"},
                                             {"parabolic", "P AE2 R AH0 B AA1 L IH0 K"},
                                             {"parchment", "P AA1 R CH M AH0 N T"},
                                             {"passage", "P AE1 S IH0 JH"},
                                             {"passages", "P AE1 S IH0 JH IH0 Z"},
                                             {"past", "P AE1 S T"},
                                             {"path", "P AE1 TH"},
                                             {"paths", "P AE1 DH Z"},
                                             {"pillar", "P IH1 L ER0"},
                                             {"pipe", "P AY1 P"},
                                             {"pit", "P IH1 T"},
                                             {"piton", "P IY1 T AA2 N"},
                                             {"pitons", "P IY1 T AA2 N Z"},
                                             {"place", "P L EY1 S"},
                                             {"placed", "P L EY1 S T"},
                                             {"plate", "P L EY1 T"},
                                             {"player", "P L EY1 ER0"},
                                             {"plaza", "P L AA1 Z AH0"},
                                             {"plunge", "P L AH1 N JH"},
                                             {"pocket", "P AA1 K IH0 T"},
                                             {"point", "P OY1 N T"},
                                             {"pool", "P UW1 L"},
                                             {"portal", "P AO1 R DX AH0 L"},
                                             {"portcullis", "P AO2 R T K AH1 L IH0 S"},
                                             {"poultice", "P OW1 L T IH0 S"},
                                             {"predator", "P R EH1 DX AH0 T ER0"},
                                             {"predators", "P R EH1 DX AH0 T ER0 Z"},
                                             {"press", "P R EH1 S"},
                                             {"pressure", "P R EH1 SH ER0"},
                                             {"propped", "P R AA1 P T"},
                                             {"pulse", "P AH1 L S"},
                                             {"pure", "P Y UH1 R"},
                                             {"push", "P UH1 SH"},
                                             {"pyrite", "P AY1 R AY2 T"},
                                             {"quartz", "K W AO1 R T S"},
                                             {"quick", "K W IH1 K"},
                                             {"quiet", "K W AY1 AH0 T"},
                                             {"quietly", "K W AY1 AH0 T L IY0"},
                                             {"rail", "R EY1 L"},
                                             {"rails", "R EY1 L Z"},
                                             {"raised", "R EY1 Z D"},
                                             {"ramp", "R AE1 M P"},
                                             {"reach", "R IY1 CH"},
                                             {"ready", "R EH1 DX IY0"},
                                             {"real", "R IY1 L"},
                                             {"recovery", "R IH0 K AH1 V ER0 IY0"},
                                             {"red", "R EH1 D"},
                                             {"reel", "R IY1 L"},
                                             {"reflected", "R IH0 F L EH1 K T IH0 D"},
                                             {"reinforce", "R IY2 IH0 N F AO1 R S"},
                                             {"remaining", "R IH0 M EY1 N IH0 NG"},
                                             {"repair", "R IH0 P EH1 R"},
                                             {"respawn", "R IY0 S P AO1 N"},
                                             {"respawned", "R IY0 S P AO1 N D"},
                                             {"rest", "R EH1 S T"},
                                             {"restored", "R IH0 S T AO1 R D"},
                                             {"retrace", "R IY0 T R EY1 S"},
                                             {"return", "R IH0 T ER1 N"},
                                             {"returning", "R IH0 T ER1 N IH0 NG"},
                                             {"rich", "R IH1 CH"},
                                             {"ridge", "R IH1 JH"},
                                             {"rift", "R IH1 F T"},
                                             {"right", "R AY1 T"},
                                             {"rim", "R IH1 M"},
                                             {"rising", "R AY1 Z IH0 NG"},
                                             {"river", "R IH1 V ER0"},
                                             {"rivers", "R IH1 V ER0 Z"},
                                             {"rock", "R AA1 K"},
                                             {"rocks", "R AA1 K S"},
                                             {"roof", "R UW1 F"},
                                             {"room", "R UW1 M"},
                                             {"rope", "R OW1 P"},
                                             {"route", "R UW1 T"},
                                             {"rubble", "R AH1 B AH0 L"},
                                             {"run", "R AH1 N"},
                                             {"safe", "S EY1 F"},
                                             {"safely", "S EY1 F L IY0"},
                                             {"safety", "S EY1 F T IY0"},
                                             {"salamander", "S AE1 L AH0 M AE2 N D ER0"},
                                             {"sanctum", "S AE1 NG K T AH0 M"},
                                             {"save", "S EY1 V"},
                                             {"saved", "S EY1 V D"},
                                             {"saw", "S AO1"},
                                             {"seam", "S IY1 M"},
                                             {"sealed", "S IY1 L D"},
                                             {"secret", "S IY1 K R IH0 T"},
                                             {"see", "S IY1"},
                                             {"seed", "S IY1 D"},
                                             {"seismic", "S AY1 Z M IH0 K"},
                                             {"selenite", "S EH1 L AH0 N AY2 T"},
                                             {"sense", "S EH1 N S"},
                                             {"sentinel", "S EH1 N T IH0 N AH0 L"},
                                             {"set", "S EH1 T"},
                                             {"settlement", "S EH1 DX AH0 L M AH0 N T"},
                                             {"shadow", "SH AE1 DX OW0"},
                                             {"shadows", "SH AE1 DX OW0 Z"},
                                             {"shaft", "SH AE1 F T"},
                                             {"shafts", "SH AE1 F T S"},
                                             {"shallow", "SH AE1 L OW0"},
                                             {"sharp", "SH AA1 R P"},
                                             {"shelter", "SH EH1 L T ER0"},
                                             {"shimmer", "SH IH1 M ER0"},
                                             {"shore", "SH AO1 R"},
                                             {"shoring", "SH AO1 R IH0 NG"},
                                             {"short", "SH AO1 R T"},
                                             {"show", "SH OW1"},
                                             {"showing", "SH OW1 IH0 NG"},
                                             {"side", "S AY1 D"},
                                             {"sight", "S AY1 T"},
                                             {"silence", "S AY1 L AH0 N S"},
                                             {"silent", "S AY1 L AH0 N T"},
                                             {"silt", "S IH1 L T"},
                                             {"siphon", "S AY1 F AH0 N"},
                                             {"slow", "S L OW1"},
                                             {"slowly", "S L OW1 L IY0"},
                                             {"sluice", "S L UW1 S"},
                                             {"small", "S M AO1 L"},
                                             {"smoke", "S M OW1 K"},
                                             {"smooth", "S M UW1 DH"},
                                             {"soft", "S AO1 F T"},
                                             {"solid", "S AA1 L IH0 D"},
                                             {"some", "S AH1 M"},
                                             {"sonar", "S OW1 N AA2 R"},
                                             {"sound", "S AW1 N D"},
                                             {"sounds", "S AW1 N D Z"},
                                             {"south", "S AW1 TH"},
                                             {"space", "S P EY1 S"},
                                             {"spans", "S P AE1 N Z"},
                                             {"spark", "S P AA1 R K"},
                                             {"sparks", "S P AA1 R K S"},
                                             {"speak", "S P IY1 K"},
                                             {"speech", "S P IY1 CH"},
                                             {"spiral", "S P AY1 R AH0 L"},
                                             {"spore", "S P AO1 R"},
                                             {"spores", "S P AO1 R Z"},
                                             {"spring", "S P R IH1 NG"},
                                             {"springs", "S P R IH1 NG Z"},
                                             {"stable", "S T EY1 B AH0 L"},
                                             {"stalker", "S T AO1 K ER0"},
                                             {"stalkers", "S T AO1 K ER0 Z"},
                                             {"stamina", "S T AE1 M AH0 N AH0"},
                                             {"stand", "S T AE1 N D"},
                                             {"standing", "S T AE1 N D IH0 NG"},
                                             {"stay", "S T EY1"},
                                             {"steady", "S T EH1 DX IY0"},
                                             {"steel", "S T IY1 L"},
                                             {"steep", "S T IY1 P"},
                                             {"step", "S T EH1 P"},
                                             {"steps", "S T EH1 P S"},
                                             {"stepwell", "S T EH1 P W EH2 L"},
                                             {"steward", "S T UW1 ER0 D"},
                                             {"still", "S T IH1 L"},
                                             {"stone", "S T OW1 N"},
                                             {"stones", "S T OW1 N Z"},
                                             {"stop", "S T AA1 P"},
                                             {"stope", "S T OW1 P"},
                                             {"stopes", "S T OW1 P S"},
                                             {"strata", "S T R AE1 DX AH0"},
                                             {"stream", "S T R IY1 M"},
                                             {"strength", "S T R EH1 NG K TH"},
                                             {"stress", "S T R EH1 S"},
                                             {"strike", "S T R AY1 K"},
                                             {"strong", "S T R AO1 NG"},
                                             {"submerged", "S AH0 B M ER1 JH D"},
                                             {"subterranean", "S AH2 B T ER0 EY1 N IY0 AH0 N"},
                                             {"sulfide", "S AH1 L F AY2 D"},
                                             {"sulfur", "S AH1 L F ER0"},
                                             {"sump", "S AH1 M P"},
                                             {"support", "S AH0 P AO1 R T"},
                                             {"surface", "S ER1 F AH0 S"},
                                             {"surge", "S ER1 JH"},
                                             {"survey", "S ER1 V EY2"},
                                             {"surveyor", "S ER0 V EY1 ER0"},
                                             {"survive", "S ER0 V AY1 V"},
                                             {"swim", "S W IH1 M"},
                                             {"synthesizer", "S IH1 N TH AH0 S AY2 Z ER0"},
                                             {"take", "T EY1 K"},
                                             {"talus", "T EY1 L AH0 S"},
                                             {"tap", "T AE1 P"},
                                             {"temperature", "T EH1 M P R AH0 CH ER0"},
                                             {"terrace", "T EH1 R AH0 S"},
                                             {"test", "T EH1 S T"},
                                             {"than", "DH AE0 N"},
                                             {"that", "DH AH0 T"},
                                             {"the", "DH AH0"},
                                             {"their", "DH EH0 R"},
                                             {"them", "DH EH0 M"},
                                             {"then", "DH EH0 N"},
                                             {"there", "DH EH0 R"},
                                             {"thermal", "TH ER1 M AH0 L"},
                                             {"these", "DH IY1 Z"},
                                             {"they", "DH EY0"},
                                             {"thick", "TH IH1 K"},
                                             {"thin", "TH IH1 N"},
                                             {"this", "DH IH0 S"},
                                             {"those", "DH OW1 Z"},
                                             {"three", "TH R IY1"},
                                             {"through", "TH R UW1"},
                                             {"throw", "TH R OW1"},
                                             {"timber", "T IH1 M B ER0"},
                                             {"time", "T AY1 M"},
                                             {"to", "T AH0"},
                                             {"together", "T AH0 G EH1 DH ER0"},
                                             {"tool", "T UW1 L"},
                                             {"top", "T AA1 P"},
                                             {"torch", "T AO1 R CH"},
                                             {"torvath", "T AO1 R V AE2 TH"},
                                             {"toward", "T AH0 W AO1 R D"},
                                             {"towards", "T AH0 W AO1 R D Z"},
                                             {"trail", "T R EY1 L"},
                                             {"transit", "T R AE1 N Z IH0 T"},
                                             {"trap", "T R AE1 P"},
                                             {"traps", "T R AE1 P S"},
                                             {"travertine", "T R AE1 V ER0 T IY2 N"},
                                             {"trimmed", "T R IH1 M D"},
                                             {"trip", "T R IH1 P"},
                                             {"true", "T R UW1"},
                                             {"tube", "T UW1 B"},
                                             {"tunnel", "T AH1 N AH0 L"},
                                             {"tunnels", "T AH1 N AH0 L Z"},
                                             {"turn", "T ER1 N"},
                                             {"two", "T UW1"},
                                             {"under", "AH1 N D ER0"},
                                             {"underground", "AH1 N D ER0 G R AW2 N D"},
                                             {"undershot", "AH1 N D ER0 SH AA2 T"},
                                             {"unstable", "AH0 N S T EY1 B AH0 L"},
                                             {"until", "AH0 N T IH1 L"},
                                             {"up", "AH1 P"},
                                             {"upon", "AH0 P AA1 N"},
                                             {"upper", "AH1 P ER0"},
                                             {"us", "AH0 S"},
                                             {"use", "Y UW1 Z"},
                                             {"vael", "V EY1 L"},
                                             {"vault", "V AO1 L T"},
                                             {"vaulted", "V AO1 L T IH0 D"},
                                             {"vaults", "V AO1 L T S"},
                                             {"vein", "V EY1 N"},
                                             {"veins", "V EY1 N Z"},
                                             {"vent", "V EH1 N T"},
                                             {"vents", "V EH1 N T S"},
                                             {"verified", "V EH1 R AH0 F AY2 D"},
                                             {"very", "V EH1 R IY0"},
                                             {"vibration", "V AY0 B R EY1 SH AH0 N"},
                                             {"vibrations", "V AY0 B R EY1 SH AH0 N Z"},
                                             {"voice", "V OY1 S"},
                                             {"void", "V OY1 D"},
                                             {"wade", "W EY1 D"},
                                             {"wait", "W EY1 T"},
                                             {"walk", "W AO1 K"},
                                             {"wall", "W AO1 L"},
                                             {"walls", "W AO1 L Z"},
                                             {"warden", "W AO1 R D AH0 N"},
                                             {"warm", "W AO1 R M"},
                                             {"warmth", "W AO1 R M TH"},
                                             {"warning", "W AO1 R N IH0 NG"},
                                             {"was", "W AH0 Z"},
                                             {"watch", "W AA1 CH"},
                                             {"water", "W AO1 DX ER0"},
                                             {"waterfall", "W AO1 DX ER0 F AO2 L"},
                                             {"waters", "W AO1 DX ER0 Z"},
                                             {"waterwheel", "W AO1 DX ER0 W IY2 L"},
                                             {"way", "W EY1"},
                                             {"waypoint", "W EY1 P OY2 N T"},
                                             {"waystone", "W EY1 S T OW2 N"},
                                             {"we", "W IY0"},
                                             {"web", "W EH1 B"},
                                             {"webs", "W EH1 B Z"},
                                             {"wedge", "W EH1 JH"},
                                             {"wedged", "W EH1 JH D"},
                                             {"weight", "W EY1 T"},
                                             {"weir", "W IH1 R"},
                                             {"welcome", "W EH1 L K AH0 M"},
                                             {"well", "W EH1 L"},
                                             {"were", "W ER0"},
                                             {"west", "W EH1 S T"},
                                             {"wet", "W EH1 T"},
                                             {"what", "W AH1 T"},
                                             {"wheel", "W IY1 L"},
                                             {"when", "W EH1 N"},
                                             {"where", "W EH1 R"},
                                             {"which", "W IH1 CH"},
                                             {"while", "W AY1 L"},
                                             {"whisper", "W IH1 S P ER0"},
                                             {"who", "HH UW1"},
                                             {"why", "W AY1"},
                                             {"wide", "W AY1 D"},
                                             {"will", "W IH0 L"},
                                             {"wind", "W IH1 N D"},
                                             {"with", "W IH0 DH"},
                                             {"within", "W IH0 DH IH1 N"},
                                             {"without", "W IH0 DH AW1 T"},
                                             {"wood", "W UH1 D"},
                                             {"wooden", "W UH1 D AH0 N"},
                                             {"work", "W ER1 K"},
                                             {"world", "W ER1 L D"},
                                             {"wounded", "W UW1 N D IH0 D"},
                                             {"yet", "Y EH1 T"},
                                             {"yields", "Y IY1 L D Z"},
                                             {"you", "Y UW0"},
                                             {"your", "Y ER0"},
                                             {"zone", "Z OW1 N"}};

static_assert(std::size(kKlattLexicon) == 744u, "Klatt lexicon must contain exactly 744 entries (§15.4.1)");

bool lookup_lexicon_word(std::string_view w, std::vector<PhTarget>& out, bool allow_stress) {
    for (const auto& e : kKlattLexicon) {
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
        // Detect unstressed English iambic prefixes (be-, re-, de-, ex-, in-, un-, a-) on longer words.
        std::size_t defer_stress_until = 0;
        if (!func_w && n >= 6) {
            if ((w.substr(0, 2) == "be" || w.substr(0, 2) == "re" || w.substr(0, 2) == "de" || w.substr(0, 2) == "ex" ||
                 w.substr(0, 2) == "in" || w.substr(0, 2) == "un") &&
                !is_vowel_ch(w[2])) {
                defer_stress_until = 2;
            } else if (w[0] == 'a' && !is_vowel_ch(w[1]) && is_vowel_ch(w[2])) {
                defer_stress_until = 1;
            }
        }
        bool stressed_assigned = func_w;

        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char raw = static_cast<unsigned char>(w[i]);
            if (raw >= 0x80u) {
                static constexpr std::array<PhTarget, 4> kNonAscii = {P_AA, P_EH, P_IY, P_UW};
                push_ph(out, kNonAscii[raw & 3u], stressed_assigned ? 0u : 1u);
                stressed_assigned = true;
                continue;
            }
            const char c = w[i];
            const char nx = (i + 1 < n) ? w[i + 1] : '\0';
            const char nx2 = (i + 2 < n) ? w[i + 2] : '\0';
            const char nx3 = (i + 3 < n) ? w[i + 3] : '\0';

            if (i + 1 == n && c == 'e' && n >= 3 && !is_vowel_ch(w[n - 2])) {
                bool earlier_vowel = false;
                for (std::size_t k = 0; k + 1 < n; ++k)
                    if (is_vowel_ch(w[k])) earlier_vowel = true;
                if (earlier_vowel) continue;
            }

            if (c == 't' && nx == 'i' && nx2 == 'o' && nx3 == 'n') {
                push_ph(out, P_SH);
                push_ph(out, P_AX, 0);
                push_ph(out, P_N);
                i += 3;
                continue;
            }
            if (c == 'i' && nx == 'g' && nx2 == 'h') {
                const std::uint8_t st = (!stressed_assigned && i >= defer_stress_until) ? 1u : 0u;
                push_diphthong(out, P_AA, P_IY, st);
                if (st) stressed_assigned = true;
                i += 2;
                continue;
            }
            if (c == 'i' && nx == 'n' && nx2 == 'g' && i + 3 == n) {
                push_ph(out, P_IH, 0);
                push_ph(out, P_NG);
                i += 2;
                continue;
            }

            if (c == 's' && nx == 'h') {
                push_ph(out, P_SH);
                ++i;
                continue;
            }
            if (c == 'c' && nx == 'h') {
                push_ph(out, P_CH);
                ++i;
                continue;
            }
            if (c == 't' && nx == 'h') {
                push_ph(out, (i == 0 && n >= 3 && n <= 4 && is_vowel_ch(nx2)) ? P_DH : P_TH);
                ++i;
                continue;
            }
            if (c == 'p' && nx == 'h') {
                push_ph(out, P_F);
                ++i;
                continue;
            }
            if (c == 'w' && nx == 'h') {
                push_ph(out, P_W);
                ++i;
                continue;
            }
            if (c == 'n' && nx == 'g') {
                push_ph(out, P_NG);
                ++i;
                continue;
            }
            if (c == 'c' && nx == 'k') {
                push_ph(out, P_K);
                ++i;
                continue;
            }
            if (c == 'q' && nx == 'u') {
                push_ph(out, P_K);
                push_ph(out, P_W);
                ++i;
                continue;
            }
            if (c == 'd' && nx == 'g') {
                push_ph(out, P_JH);
                ++i;
                continue;
            }

            // Intervocalic flapping in rule fallback (e.g. "tt" / "dd" or V + t + "er")
            if ((c == 't' || c == 'd') && stressed_assigned && i > 0 && is_vowel_ch(w[i - 1])) {
                if ((nx == c && i + 2 < n && is_vowel_ch(w[i + 2])) || (nx == 'e' && nx2 == 'r' && i + 3 == n)) {
                    push_ph(out, P_DX);
                    if (nx == c) ++i;
                    continue;
                }
            }

            const std::uint8_t st = (!stressed_assigned && i >= defer_stress_until) ? 1u : 0u;
            if (c == 'e' && (nx == 'e' || nx == 'a')) {
                push_ph(out, P_IY, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'o' && nx == 'o') {
                push_ph(out, P_UW, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'o' && (nx == 'u' || nx == 'w')) {
                push_diphthong(out, P_AA, P_UW, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'o' && nx == 'a') {
                push_diphthong(out, P_AO, P_UW, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'o' && (nx == 'i' || nx == 'y')) {
                push_diphthong(out, P_AO, P_IY, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'a' && (nx == 'i' || nx == 'y')) {
                push_diphthong(out, P_EH, P_IY, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'a' && (nx == 'u' || nx == 'w')) {
                push_ph(out, P_AO, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'a' && nx == 'r') {
                push_ph(out, P_AA, st);
                push_ph(out, P_R);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if (c == 'o' && nx == 'r') {
                push_ph(out, P_AO, st);
                push_ph(out, P_R);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }
            if ((c == 'e' || c == 'i' || c == 'u') && nx == 'r') {
                push_ph(out, P_ER, st);
                if (st) stressed_assigned = true;
                ++i;
                continue;
            }

            const bool long_pos = (magic_e && i + 3 == n);
            switch (c) {
            case 'a':
                if (long_pos)
                    push_diphthong(out, P_EH, P_IY, st);
                else
                    push_ph(out, (st == 0) ? P_AX : P_AE, st);
                if (st) stressed_assigned = true;
                break;
            case 'e':
                if (long_pos || n <= 2)
                    push_ph(out, P_IY, st);
                else
                    push_ph(out, (st == 0 && i < defer_stress_until) ? P_IH : P_EH, st);
                if (st) stressed_assigned = true;
                break;
            case 'i':
                if (long_pos)
                    push_diphthong(out, P_AA, P_IY, st);
                else
                    push_ph(out, P_IH, st);
                if (st) stressed_assigned = true;
                break;
            case 'o':
                if (long_pos || i + 1 == n)
                    push_diphthong(out, P_AO, P_UW, st);
                else
                    push_ph(out, (st == 0) ? P_AX : P_AA, st);
                if (st) stressed_assigned = true;
                break;
            case 'u':
                if (long_pos)
                    push_ph(out, P_UW, st);
                else
                    push_ph(out, (st == 0) ? P_AX : P_AH, st);
                if (st) stressed_assigned = true;
                break;
            case 'y':
                if (i == 0)
                    push_ph(out, P_Y);
                else {
                    push_ph(out, (n <= 3) ? P_AA : P_IY, st);
                    if (n <= 3) push_ph(out, P_IY);
                    if (st) stressed_assigned = true;
                }
                break;
            case 'b':
                if (nx != 'b') push_ph(out, P_B);
                break;
            case 'c':
                push_ph(out, (nx == 'e' || nx == 'i' || nx == 'y') ? P_S : P_K);
                break;
            case 'd':
                if (nx != 'd') push_ph(out, P_D);
                break;
            case 'f':
                if (nx != 'f') push_ph(out, P_F);
                break;
            case 'g':
                if (nx != 'g') push_ph(out, (nx == 'e' || nx == 'i' || nx == 'y') ? P_JH : P_G);
                break;
            case 'h':
                push_ph(out, P_HH);
                break;
            case 'j':
                push_ph(out, P_JH);
                break;
            case 'k':
                if (i == 0 && nx == 'n')
                    break;
                else
                    push_ph(out, P_K);
                break;
            case 'l':
                if (nx != 'l') push_ph(out, P_L);
                break;
            case 'm':
                if (nx != 'm') push_ph(out, P_M);
                break;
            case 'n':
                if (nx != 'n') push_ph(out, P_N);
                break;
            case 'p':
                if (nx != 'p') push_ph(out, P_P);
                break;
            case 'q':
                push_ph(out, P_K);
                break;
            case 'r':
                if (nx != 'r') push_ph(out, P_R);
                break;
            case 's':
                if (nx != 's') push_ph(out, (i > 0 && i + 1 == n && is_vowel_ch(w[i - 1])) ? P_Z : P_S);
                break;
            case 't':
                if (nx != 't') push_ph(out, P_T);
                break;
            case 'v':
                push_ph(out, P_V);
                break;
            case 'w':
                if (i == 0 && nx == 'r')
                    break;
                else
                    push_ph(out, P_W);
                break;
            case 'x':
                push_ph(out, P_K);
                push_ph(out, P_S);
                break;
            case 'z':
                if (nx != 'z') push_ph(out, P_Z);
                break;
            default:
                break;
            }
        }
    }

    if (out.size() > start_idx) {
        out[start_idx].word_initial = true;
        out.back().word_final = true;
    }

    // Post-sibilant stop de-aspiration ("stone", "stalker", "spring", "steps") & polysyllabic timing
    int vowel_count = 0;
    for (std::size_t k = start_idx; k < out.size(); ++k) {
        if (out[k].cls == PhClass::Vowel) ++vowel_count;
        if (k > start_idx && out[k].cls == PhClass::VoicelessStop &&
            (out[k - 1].cls == PhClass::VoicelessFric && out[k - 1].fric_hz > 3000)) {
            out[k].post_sibilant = true;
            out[k].dur_ms = (out[k].dur_ms * 76) / 100;
        }
    }
    for (std::size_t k = start_idx; k < out.size(); ++k) {
        if (func_w) {
            out[k].dur_ms = std::max<std::int32_t>(34, (out[k].dur_ms * 72) / 100);
            out[k].av_q16 = (out[k].av_q16 * 84) / 100;
            out[k].stress = 0;
        } else if (vowel_count >= 3) {
            out[k].dur_ms = std::max<std::int32_t>(40, (out[k].dur_ms * 88) / 100);
        } else if (vowel_count == 1 && out[k].cls == PhClass::Vowel && out[k].stress == 1) {
            out[k].dur_ms = (out[k].dur_ms * 108) / 100;
        }
    }
}

void pronounce_digits(char d, std::vector<PhTarget>& out) {
    static constexpr std::array<std::string_view, 10> kDig = {"Z IH1 R OW0", "W AH1 N", "T UW1",     "TH R IY1",
                                                              "F AO1 R",     "F AY1 V", "S IH1 K S", "S EH1 V AH0 N",
                                                              "EY1 T",       "N AY1 N"};
    const std::size_t s0 = out.size();
    append_arpabet_string(out, kDig[static_cast<std::size_t>(d - '0')], true);
    if (out.size() > s0) {
        out[s0].word_initial = true;
        out.back().word_final = true;
    }
}

struct ClauseSpan {
    std::size_t start_ph{0};
    std::size_t end_ph{0}; // exclusive (excludes pause phoneme)
    std::size_t total_samples{1};
    BoundaryKind boundary{BoundaryKind::DeclarativeStop};
};

void mark_clause_boundary(std::vector<PhTarget>& seq, std::size_t clause_start, BoundaryKind bkind,
                          std::uint16_t clause_idx) {
    if (seq.size() <= clause_start) return;
    std::uint8_t acc = 0;
    for (std::size_t k = clause_start; k < seq.size(); ++k) {
        seq[k].clause_idx = clause_idx;
        seq[k].boundary = bkind;
        if (seq[k].cls == PhClass::Vowel && seq[k].stress == 1) {
            seq[k].accent_ord = acc;
            if (acc < 6u) ++acc;
        }
    }
    // Pre-boundary rhyme lengthening (Wightman et al. 1992: final vowel + coda consonant lengthen smoothly)
    int lengthened = 0;
    for (std::size_t k = seq.size(); k > clause_start && lengthened < 2; --k) {
        auto& p = seq[k - 1];
        if (p.cls == PhClass::Pause) break;
        const std::int32_t mult = (bkind == BoundaryKind::CommaContinuation) ? 122 : 132;
        p.dur_ms = (p.dur_ms * mult) / 100;
        p.phrase_final = true;
        ++lengthened;
    }
}

inline bool is_coordinating_conjunction(std::string_view w) noexcept {
    return w == "and" || w == "but" || w == "or" || w == "yet" || w == "so";
}

std::vector<PhTarget> g2p_sentence(std::string_view text, std::vector<ClauseSpan>& out_clauses) {
    out_clauses.clear();
    std::vector<PhTarget> seq;
    seq.reserve(text.size() * 2u + 8u);

    std::string word_buf;
    word_buf.reserve(32);
    std::size_t clause_start = 0;
    std::uint16_t clause_idx = 0;
    std::size_t clause_word_count = 0;
    bool clause_has_wh_lead = false;
    bool clause_first_word = true;

    auto close_clause_now = [&](BoundaryKind bk, const PhTarget* pause_ph) {
        if (seq.size() > clause_start) {
            mark_clause_boundary(seq, clause_start, bk, clause_idx);
            ClauseSpan cs{};
            cs.start_ph = clause_start;
            cs.end_ph = seq.size();
            cs.boundary = bk;
            out_clauses.push_back(cs);
            ++clause_idx;
            if (pause_ph != nullptr) {
                PhTarget gp = *pause_ph;
                gp.clause_idx = clause_idx;
                seq.push_back(gp);
            }
            clause_start = seq.size();
            clause_word_count = 0;
            clause_first_word = true;
            clause_has_wh_lead = false;
        }
    };

    auto flush_word = [&]() {
        if (word_buf.empty()) return;
        // Split intonation phrase before coordinating conjunctions when preceding clause has >= 2 words (§15.4.1)
        if (clause_word_count >= 2u && is_coordinating_conjunction(word_buf)) {
            close_clause_now(BoundaryKind::CommaContinuation, nullptr);
        }
        if (clause_first_word) {
            clause_has_wh_lead = is_wh_word(word_buf);
            clause_first_word = false;
        }
        ++clause_word_count;
        const std::size_t pre_sz = seq.size();
        g2p_word_rules(word_buf, seq);
        // Connected cross-word sandhi:
        // 1. Geminate consonant degemination ("lamp post", "hold down")
        // 2. Cross-word flapping ("get out", "put on" -> [ɾ])
        if (pre_sz > clause_start && seq.size() > pre_sz) {
            auto& prev_p = seq[pre_sz - 1];
            const auto& next_p = seq[pre_sz];
            if (prev_p.cls == next_p.cls && prev_p.f2 == next_p.f2 && prev_p.cls != PhClass::Vowel) {
                prev_p.dur_ms = (prev_p.dur_ms * 60) / 100;
            } else if ((prev_p.cls == PhClass::VoicelessStop || prev_p.cls == PhClass::VoicedStop) &&
                       prev_p.f2 > 1650 && prev_p.f2 < 1850 && pre_sz >= 2 && seq[pre_sz - 2].cls == PhClass::Vowel &&
                       next_p.cls == PhClass::Vowel && next_p.stress == 0) {
                prev_p = P_DX; // Cross-word alveolar tap ("listen to it", "watch out")
            }
        }
        word_buf.clear();
    };

    auto close_clause = [&](BoundaryKind bk, const PhTarget* pause_ph) {
        flush_word();
        close_clause_now(bk, pause_ph);
    };

    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char raw = static_cast<unsigned char>(text[i]);
        if ((raw >= 'A' && raw <= 'Z') || (raw >= 'a' && raw <= 'z') || raw >= 0x80u) {
            const char lower = (raw >= 'A' && raw <= 'Z') ? static_cast<char>(raw - 'A' + 'a') : static_cast<char>(raw);
            word_buf.push_back(lower);
        } else if (raw >= '0' && raw <= '9') {
            flush_word();
            pronounce_digits(static_cast<char>(raw), seq);
        } else if (raw == ',' || raw == ';' || raw == ':') {
            close_clause(BoundaryKind::CommaContinuation, &P_COMMA_GAP);
        } else if (raw == '-' && i > 0 && i + 1 < text.size() && text[i - 1] == ' ' && text[i + 1] == ' ') {
            close_clause(BoundaryKind::CommaContinuation, &P_COMMA_GAP);
        } else if (raw == '.' || raw == '!' || raw == '?') {
            const BoundaryKind bk =
                (raw == '!')
                    ? BoundaryKind::Exclamation
                    : ((raw == '?') ? (clause_has_wh_lead ? BoundaryKind::WhQuestion : BoundaryKind::YesNoQuestion)
                                    : BoundaryKind::DeclarativeStop);
            const bool more_text_ahead = (i + 1 < text.size());
            close_clause(bk, more_text_ahead ? &P_STOP_GAP : nullptr);
        } else if (raw == '\'') {
            continue;
        } else {
            flush_word();
        }
    }
    close_clause(BoundaryKind::DeclarativeStop, nullptr);

    // Strip any trailing pause at very end of utterance
    while (!seq.empty() && seq.back().cls == PhClass::Pause) {
        seq.pop_back();
    }
    if (seq.empty()) {
        PhTarget p = P_AA;
        p.stress = 1;
        p.phrase_final = true;
        seq.push_back(p);
        out_clauses.push_back(
            ClauseSpan{0, 1, 48u * static_cast<std::size_t>(p.dur_ms), BoundaryKind::DeclarativeStop});
    }
    for (auto& cs : out_clauses) {
        std::size_t s = 0;
        for (std::size_t k = cs.start_ph; k < cs.end_ph && k < seq.size(); ++k) {
            s += std::max<std::size_t>(48u, static_cast<std::size_t>(seq[k].dur_ms) * 48u);
        }
        cs.total_samples = std::max<std::size_t>(1u, s);
    }
    return seq;
}

} // namespace

const std::array<FormantTableRow, 15>& canonical_klatt_formant_table() noexcept {
    static constexpr std::array<FormantTableRow, 15> kTable = {{
        {"AA", P_AA.f1, P_AA.b1, P_AA.f2, P_AA.b2, P_AA.f3, P_AA.b3, false, ""},
        {"AE", P_AE.f1, P_AE.b1, P_AE.f2, P_AE.b2, P_AE.f3, P_AE.b3, false, ""},
        {"AH", P_AH.f1, P_AH.b1, P_AH.f2, P_AH.b2, P_AH.f3, P_AH.b3, false, ""},
        {"AO", P_AO.f1, P_AO.b1, P_AO.f2, P_AO.b2, P_AO.f3, P_AO.b3, false, ""},
        {"EH", P_EH.f1, P_EH.b1, P_EH.f2, P_EH.b2, P_EH.f3, P_EH.b3, false, ""},
        {"ER", P_ER.f1, P_ER.b1, P_ER.f2, P_ER.b2, P_ER.f3, P_ER.b3, false, ""},
        {"EY", P_EH.f1, P_EH.b1, P_EH.f2, P_EH.b2, P_EH.f3, P_EH.b3, true, "EH->IY"},
        {"IH", P_IH.f1, P_IH.b1, P_IH.f2, P_IH.b2, P_IH.f3, P_IH.b3, false, ""},
        {"IY", P_IY.f1, P_IY.b1, P_IY.f2, P_IY.b2, P_IY.f3, P_IY.b3, false, ""},
        {"OW", P_AO.f1, P_AO.b1, P_AO.f2, P_AO.b2, P_AO.f3, P_AO.b3, true, "AO->UW"},
        {"UW", P_UW.f1, P_UW.b1, P_UW.f2, P_UW.b2, P_UW.f3, P_UW.b3, false, ""},
        {"L", P_L.f1, P_L.b1, P_L.f2, P_L.b2, P_L.f3, P_L.b3, false, ""},
        {"R", P_R.f1, P_R.b1, P_R.f2, P_R.b2, P_R.f3, P_R.b3, false, ""},
        {"M", P_M.f1, P_M.b1, P_M.f2, P_M.b2, P_M.f3, P_M.b3, false, ""},
        {"N", P_N.f1, P_N.b1, P_N.f2, P_N.b2, P_N.f3, P_N.b3, false, ""},
    }};
    return kTable;
}

std::size_t klatt_lexicon_size() noexcept {
    return std::size(kKlattLexicon);
}

std::size_t count_klatt_clauses(std::string_view text_utf8) {
    std::vector<ClauseSpan> clauses;
    (void)g2p_sentence(text_utf8, clauses);
    return clauses.size();
}

SpeechSynthResult synthesize_klatt_speech(const WorldKey& key, std::string_view text_utf8, std::int32_t pitch_hz,
                                          std::uint32_t voice_seed) {
    SpeechSynthResult res{};
    res.plan.claim = VoiceClaim::DiagnosticParametricFormant;
    res.plan.claim_tag = "VOICE-KLATT-DIAGNOSTIC-v2";
    res.plan.surface_nfc = std::string(text_utf8);
    res.plan.pitch_hz = std::clamp<std::int32_t>(pitch_hz, 75, 280);
    res.subtitle_text = res.plan.surface_nfc; // Strictly derived from plan.surface_nfc (§15.4.1)

    std::vector<ClauseSpan> clauses;
    const auto phonemes = g2p_sentence(text_utf8, clauses);
    res.plan.clause_count = clauses.size();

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
        return static_cast<std::int64_t>(w >> 15) - 65536LL; // [-65536.+65536]
    };

    // Speaker vocal-tract length scaling: deeper voices naturally have longer vocal tracts.
    const std::int64_t vt_scale_q16 =
        std::clamp<std::int64_t>(65536LL + ((static_cast<std::int64_t>(res.plan.pitch_hz) - 120LL) * 150LL), 59637LL,
                                 72745LL); // [0.91x . 1.11x]
    auto scale_vt = [&](std::int64_t hz) noexcept -> std::int64_t { return math::mul_q16(hz, vt_scale_q16); };

    // 5-formant cascade vocal tract (r1.r5) + nasal pole-zero pair (r_np, z_nz) +
    // subglottal chest resonance (r_chest) + parallel articulation & 3-band consonant bank
    CascadeResonatorQ16 r1{}, r2{}, r3{}, r4{}, r5{};
    CascadeResonatorQ16 r_np{}, r_chest{};
    AntiResonatorQ16 z_nz{};
    CascadeResonatorQ16 p2{}, p3{};
    CascadeResonatorQ16 fric_lab{}, fric_pal{}, fric_alv{};

    r4.configure(scale_vt(3480), 215);
    r5.configure(scale_vt(4150), 280);
    r_np.configure(scale_vt(270), 105); // Nasal murmur pole (FNP)
    z_nz.configure(scale_vt(465), 175); // Nasal anti-resonator zero (FNZ)
    r_chest.configure(165, 130);        // Warm tracheal / chest wall resonance
    fric_lab.configure(2400, 720);      // Labiodental / glottal frication & labial burst (/f, v, hh, p, b/)
    fric_pal.configure(3250, 780); // Postalveolar / dental / velar frication & burst (/sh, zh, th, dh, ch, jh, k, g/)
    fric_alv.configure(5150, 950); // Crisp alveolar sibilance & burst (/s, z, t, d/)

    std::size_t total_samples = 0;
    for (const auto& ph : phonemes)
        total_samples += std::max<std::size_t>(48u, static_cast<std::size_t>(ph.dur_ms) * 48u);
    res.pcm_mono_48k.reserve(total_samples + 1024u);

    std::vector<std::int64_t> raw_q16;
    raw_q16.reserve(total_samples + 1024u);

    std::int64_t mid_f1_q16 = scale_vt(phonemes[0].f1) << 16, cur_f1_q16 = mid_f1_q16;
    std::int64_t mid_f2_q16 = scale_vt(phonemes[0].f2) << 16, cur_f2_q16 = mid_f2_q16;
    std::int64_t mid_f3_q16 = scale_vt(phonemes[0].f3) << 16, cur_f3_q16 = mid_f3_q16;
    std::int64_t cur_b1_q16 = static_cast<std::int64_t>(phonemes[0].b1) << 16;
    std::int64_t cur_b2_q16 = static_cast<std::int64_t>(phonemes[0].b2) << 16;
    std::int64_t cur_b3_q16 = static_cast<std::int64_t>(phonemes[0].b3) << 16;
    std::int64_t mid_av_q8 = 0, cur_av_q8 = 0;
    std::int64_t cur_af_q8 = 0;
    std::int64_t cur_ah_q8 = 0;
    std::int64_t cur_nasal_q16 = 0;
    std::int64_t cur_w_lab_q16 = 0, cur_w_pal_q16 = 0, cur_w_alv_q16 = 0, cur_w_ab_q16 = 0;
    std::int64_t cur_f0_scale_q16 = 65536LL;

    r1.configure(cur_f1_q16 >> 16, cur_b1_q16 >> 16);
    r2.configure(cur_f2_q16 >> 16, cur_b2_q16 >> 16);
    r3.configure(cur_f3_q16 >> 16, cur_b3_q16 >> 16);
    p2.configure(cur_f2_q16 >> 16, (cur_b2_q16 >> 16) + 30);
    p3.configure(cur_f3_q16 >> 16, (cur_b3_q16 >> 16) + 40);

    std::int64_t glottal_phase_q16 = 0;
    std::int64_t glot_tilt_q16 = 0;
    std::int64_t jitter_q16 = 0;
    std::int64_t f0_drift_q16 = 0;
    std::int64_t shimmer_q16 = 65536LL;
    std::int64_t prev_glot_src = 0;
    std::int64_t prev_cascade_out = 0;
    std::int64_t prev_noise = 0;
    std::int64_t dc_lp_q16 = 0;
    std::int64_t peak_q16 = 1;

    std::size_t clause_samp = 0;
    std::uint16_t active_clause_idx = 0xFFFFu;

    for (std::size_t pi = 0; pi < phonemes.size(); ++pi) {
        const PhTarget& ph = phonemes[pi];
        const PhTarget* prev_ph = (pi > 0) ? &phonemes[pi - 1] : nullptr;
        const PhTarget* next_ph = (pi + 1 < phonemes.size()) ? &phonemes[pi + 1] : nullptr;
        const std::size_t n_samp = std::max<std::size_t>(48u, static_cast<std::size_t>(ph.dur_ms) * 48u);

        if (ph.cls != PhClass::Pause && ph.clause_idx != active_clause_idx) {
            active_clause_idx = ph.clause_idx;
            clause_samp = 0;
        }
        const std::size_t clause_total = (ph.clause_idx < clauses.size()) ? clauses[ph.clause_idx].total_samples
                                                                          : std::max<std::size_t>(1u, total_samples);

        // Context-sensitive velar locus (/k, g/ adapt F2/F3 to adjacent front vs back vowel)
        std::int32_t base_f1 = ph.f1, base_f2 = ph.f2, base_f3 = ph.f3;
        if ((ph.cls == PhClass::VoicelessStop || ph.cls == PhClass::VoicedStop) && ph.f2 > 1950) {
            const PhTarget* v_ctx = (next_ph && next_ph->cls == PhClass::Vowel)
                                        ? next_ph
                                        : ((prev_ph && prev_ph->cls == PhClass::Vowel) ? prev_ph : nullptr);
            if (v_ctx && v_ctx->f2 < 1450) {
                base_f2 = 1220;
                base_f3 = 2160;
            }
        }

        // Compute target 3-band consonant place weights (all fricatives within [2200, 5800] Hz, §15.4.1)
        std::int64_t tgt_w_lab = 0, tgt_w_pal = 0, tgt_w_alv = 0, tgt_w_ab = 0;
        const bool is_stop_burst = (ph.cls == PhClass::VoicelessStop || ph.cls == PhClass::VoicedStop);
        if (ph.fric_hz > 0) {
            if (ph.fric_hz < 2500) {
                tgt_w_lab = 58000LL;
                tgt_w_ab = is_stop_burst ? 22000LL : 0LL;
            } else if (ph.fric_hz < 2850) {
                tgt_w_lab = 46000LL;
                tgt_w_pal = 22000LL;
                tgt_w_ab = is_stop_burst ? 16000LL : 0LL;
            } else if (ph.fric_hz < 3650) {
                tgt_w_pal = 60000LL;
                tgt_w_alv = 12000LL;
            } else {
                tgt_w_alv = 64000LL;
                tgt_w_pal = 10000LL;
            }
        }

        const bool coda_reduced_stop =
            (ph.cls == PhClass::VoicelessStop) &&
            (ph.post_sibilant || (ph.word_final && (next_ph == nullptr || next_ph->cls != PhClass::Vowel)));

        for (std::size_t i = 0; i < n_samp; ++i) {
            if (ph.cls != PhClass::Pause) ++clause_samp;
            const std::int64_t u_ph_q16 = static_cast<std::int64_t>((i * 65536ull) / n_samp);

            std::int64_t tgt_av = ph.av_q16;
            std::int64_t tgt_af = ph.af_q16;
            std::int64_t tgt_ah = ph.ah_q16;
            std::int64_t tgt_f1 = scale_vt(base_f1);
            std::int64_t tgt_f2 = scale_vt(base_f2);
            std::int64_t tgt_f3 = scale_vt(base_f3);

            // Anticipatory & carryover velopharyngeal nasal coupling (softly nasalizes pre-nasal vowel tail)
            std::int64_t tgt_nasal = (ph.cls == PhClass::Nasal) ? 58000LL : 0LL;
            if (ph.cls == PhClass::Vowel && next_ph && next_ph->cls == PhClass::Nasal && u_ph_q16 > 44000LL) {
                tgt_nasal = ((u_ph_q16 - 44000LL) * 32000LL) / 21536LL;
            } else if (ph.cls == PhClass::Vowel && prev_ph && prev_ph->cls == PhClass::Nasal && u_ph_q16 < 14000LL) {
                tgt_nasal = ((14000LL - u_ph_q16) * 26000LL) / 14000LL;
            }

            // Bidirectional Delattre locus coarticulation (26% carryover + 30% anticipation)
            if (prev_ph != nullptr && prev_ph->cls != PhClass::Pause && u_ph_q16 < 17039LL) {
                const std::int64_t w_prev = ((17039LL - u_ph_q16) * 30000LL) / 17039LL;
                tgt_f1 = math::mul_q16(tgt_f1, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f1), w_prev);
                tgt_f2 = math::mul_q16(tgt_f2, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f2), w_prev);
                tgt_f3 = math::mul_q16(tgt_f3, 65536LL - w_prev) + math::mul_q16(scale_vt(prev_ph->f3), w_prev);
            }
            if (next_ph != nullptr && next_ph->cls != PhClass::Pause && u_ph_q16 > 45875LL) {
                const std::int64_t w_next = ((u_ph_q16 - 45875LL) * 30000LL) / 19661LL;
                tgt_f1 = math::mul_q16(tgt_f1, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f1), w_next);
                tgt_f2 = math::mul_q16(tgt_f2, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f2), w_next);
                tgt_f3 = math::mul_q16(tgt_f3, 65536LL - w_next) + math::mul_q16(scale_vt(next_ph->f3), w_next);
            }

            // Syllabic sonority contour, alveolar tap dip, & position-sensitive stop release/VOT
            if (ph.cls == PhClass::Vowel) {
                const std::int64_t arch_ang = floor_div(u_ph_q16 * math::kPiQ16, 65536LL);
                const std::int64_t peak_boost = (ph.stress == 1) ? 13500LL : ((ph.stress == 2) ? 9500LL : 6500LL);
                const std::int64_t arch_q16 =
                    (65536LL - peak_boost) + math::mul_q16(math::sin_q16(arch_ang), peak_boost);
                tgt_av = math::mul_q16(tgt_av, arch_q16);
                if (ph.boundary == BoundaryKind::Exclamation && ph.stress == 1) {
                    tgt_av = std::min<std::int64_t>(65536LL, (tgt_av * 108) / 100);
                }
                if (ph.phrase_final && u_ph_q16 > 36000LL) {
                    const std::int64_t fade_amt = (ph.boundary == BoundaryKind::CommaContinuation) ? 11000LL : 22000LL;
                    const std::int64_t fade = 65536LL - ((u_ph_q16 - 36000LL) * fade_amt) / 29536LL;
                    tgt_av = math::mul_q16(tgt_av, fade);
                    tgt_ah += 2800LL;
                }
            } else if (ph.cls == PhClass::AlveolarFlap) {
                // Rapid 28 ms voiced tongue-tip tap [ɾ]: brief mid-tap amplitude & F1 dip without dead silence.
                const std::int64_t tap_ang = floor_div(u_ph_q16 * math::kPiQ16, 65536LL);
                const std::int64_t dip = math::sin_q16(tap_ang);
                tgt_av = ph.av_q16 - math::mul_q16(dip, 16000LL);
                tgt_f1 = tgt_f1 - math::mul_q16(dip, 95LL);
                tgt_af = (u_ph_q16 > 34000LL && u_ph_q16 < 52000LL) ? ph.af_q16 : 0LL;
            } else if (ph.cls == PhClass::VoicelessStop) {
                // Exact 25 ms (1200-sample @ 48 kHz) stop closure followed by burst + VOT (§15.4.1)
                constexpr std::size_t kStopClosureSamples = 1200u;
                constexpr std::size_t kStopBurstEnd = 1680u; // 10 ms release burst
                if (i < kStopClosureSamples) {
                    tgt_av = 0;
                    tgt_af = 0;
                    tgt_ah = 0;
                } else if (i < kStopBurstEnd) {
                    tgt_av = 0;
                    tgt_af = coda_reduced_stop ? (ph.af_q16 / 2) : ((ph.af_q16 * 6) / 5);
                    tgt_ah = coda_reduced_stop ? (ph.ah_q16 / 4) : (ph.ah_q16 / 2);
                } else {
                    tgt_av = ph.post_sibilant ? 18000LL : 0LL;
                    tgt_af = ph.af_q16 / 6;
                    tgt_ah = coda_reduced_stop ? (ph.ah_q16 / 3) : ph.ah_q16;
                    if (next_ph != nullptr && next_ph->cls != PhClass::Pause) {
                        tgt_f1 = scale_vt(next_ph->f1);
                        tgt_f2 = scale_vt(next_ph->f2);
                        tgt_f3 = scale_vt(next_ph->f3);
                    }
                }
            } else if (ph.cls == PhClass::VoicedStop) {
                // Exact 25 ms (1200-sample @ 48 kHz) voiced stop closure voice-bar + release burst (§15.4.1)
                constexpr std::size_t kStopClosureSamples = 1200u;
                if (i < kStopClosureSamples) {
                    tgt_f1 = 195;
                    tgt_av = 18000;
                    tgt_af = 0;
                    tgt_ah = 0;
                } else {
                    tgt_av = 46000;
                    tgt_af = ph.word_final ? (ph.af_q16 / 2) : ph.af_q16;
                    tgt_ah = ph.ah_q16;
                }
            } else if (ph.cls == PhClass::Affricate) {
                if (u_ph_q16 < 24000LL) {
                    tgt_av = (ph.av_q16 > 0) ? 16000 : 0;
                    tgt_af = 0;
                    tgt_ah = 0;
                }
            } else if (ph.cls == PhClass::Pause) {
                tgt_av = 0;
                tgt_af = 0;
                // Soft human pre-phrase inhalation whisper during final 45 ms of a sentence break.
                if (next_ph != nullptr && ph.dur_ms >= 200 && u_ph_q16 > 50000LL) {
                    const std::int64_t br_ang = floor_div((u_ph_q16 - 50000LL) * math::kPiQ16, 15536LL);
                    tgt_ah = math::mul_q16(math::sin_q16(br_ang), 6200LL);
                    tgt_f1 = scale_vt(510);
                    tgt_f2 = scale_vt(1480);
                    tgt_f3 = scale_vt(2480);
                } else {
                    tgt_ah = 0;
                }
            }

            // Critically-damped 2-stage Q16.16 formant trajectory smoothing
            if (ph.cls != PhClass::Pause || tgt_ah > 0) {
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

            const int av_shift = (ph.cls == PhClass::VoicelessStop && i < 1200u) ? 4 : 6;
            mid_av_q8 += ((tgt_av << 8) - mid_av_q8) >> av_shift;
            cur_av_q8 += (mid_av_q8 - cur_av_q8) >> av_shift;
            cur_af_q8 += ((tgt_af << 8) - cur_af_q8) >> 5;
            cur_ah_q8 += ((tgt_ah << 8) - cur_ah_q8) >> 5;
            cur_nasal_q16 += (tgt_nasal - cur_nasal_q16) >> 7;
            cur_w_lab_q16 += (tgt_w_lab - cur_w_lab_q16) >> 6;
            cur_w_pal_q16 += (tgt_w_pal - cur_w_pal_q16) >> 6;
            cur_w_alv_q16 += (tgt_w_alv - cur_w_alv_q16) >> 6;
            cur_w_ab_q16 += (tgt_w_ab - cur_w_ab_q16) >> 6;

            const std::int64_t cur_av = cur_av_q8 >> 8;
            const std::int64_t cur_af = cur_af_q8 >> 8;
            const std::int64_t cur_ah = cur_ah_q8 >> 8;
            const std::int64_t cur_f1 = cur_f1_q16 >> 16;
            const std::int64_t cur_f2 = cur_f2_q16 >> 16;
            const std::int64_t cur_f3 = cur_f3_q16 >> 16;

            if ((i & 15u) == 0u && (ph.cls != PhClass::Pause || cur_ah > 200)) {
                const std::int64_t b1_open_boost = (cur_ah * 175LL) >> 16;
                cur_b1_q16 += (((static_cast<std::int64_t>(ph.b1) + b1_open_boost) << 16) - cur_b1_q16) >> 3;
                cur_b2_q16 += ((static_cast<std::int64_t>(ph.b2) << 16) - cur_b2_q16) >> 3;
                cur_b3_q16 += ((static_cast<std::int64_t>(ph.b3) << 16) - cur_b3_q16) >> 3;
                r1.configure(cur_f1, cur_b1_q16 >> 16);
                r2.configure(cur_f2, cur_b2_q16 >> 16);
                r3.configure(cur_f3, cur_b3_q16 >> 16);
                p2.configure(cur_f2, (cur_b2_q16 >> 16) + 35);
                p3.configure(cur_f3, (cur_b3_q16 >> 16) + 45);
            }

            // =================================================================
            // Expressive Per-Clause ToBI / Fujisaki Intonation & Microprosody.
            // =================================================================
            const std::int64_t c_prog_q16 =
                static_cast<std::int64_t>(std::min<std::size_t>(clause_samp, clause_total) * 65536ull / clause_total);

            std::int64_t tgt_f0_scale = 65536LL;
            switch (ph.boundary) {
            case BoundaryKind::CommaContinuation:
                // Gentle mid-clause declination (+5% -> -3%) then ToBI L-H% continuation rise.
                tgt_f0_scale = 68800LL - math::mul_q16(c_prog_q16, 5400LL);
                if (ph.phrase_final && u_ph_q16 > 24000LL) {
                    tgt_f0_scale += ((u_ph_q16 - 24000LL) * 6200LL) / 41536LL;
                }
                break;
            case BoundaryKind::YesNoQuestion:
                // L* nuclear dip followed by buoyant H-H% interrogative rise (+18%)
                tgt_f0_scale = 63500LL + math::mul_q16(c_prog_q16, 11800LL);
                if (ph.phrase_final) {
                    tgt_f0_scale += (u_ph_q16 * 5600LL) / 65536LL;
                }
                break;
            case BoundaryKind::WhQuestion:
                // High early focus peak (+11%) cascading smoothly downward (-10%)
                tgt_f0_scale = 72500LL - math::mul_q16(c_prog_q16, 13200LL);
                break;
            case BoundaryKind::Exclamation:
                // Expanded dynamic pitch register (+12% -> -8%)
                tgt_f0_scale = 73400LL - math::mul_q16(c_prog_q16, 12800LL);
                break;
            case BoundaryKind::DeclarativeStop:
            case BoundaryKind::None:
            default:
                // Natural breath-group reset (+6% at clause start -> -10% at clause end)
                tgt_f0_scale = 69500LL - math::mul_q16(c_prog_q16, 10800LL);
                if (ph.phrase_final && u_ph_q16 > 28000LL) {
                    tgt_f0_scale -= ((u_ph_q16 - 28000LL) * 4800LL) / 37536LL;
                }
                break;
            }

            // Smooth 55 ms phrase-onset glottal attack settle at the start of every breath group
            if (clause_samp < 2640u) {
                tgt_f0_scale -= static_cast<std::int64_t>((2640u - clause_samp) * 3400ull / 2640ull);
            }

            // Pierrehumbert !H* Downstepped Pitch Accents on Stressed Syllables (delayed peak at ~58% into vowel)
            if (ph.cls == PhClass::Vowel && ph.stress > 0) {
                const std::int64_t shifted_u = std::clamp<std::int64_t>(
                    (u_ph_q16 < 38000LL) ? floor_div(u_ph_q16 * 32768LL, 38000LL)
                                         : (32768LL + floor_div((u_ph_q16 - 38000LL) * 32768LL, 27536LL)),
                    0LL, 65536LL);
                const std::int64_t acc_ang = floor_div(shifted_u * math::kPiQ16, 65536LL);
                const std::int64_t downstep = static_cast<std::int64_t>(ph.accent_ord) * 1350LL;
                const std::int64_t base_hat =
                    (ph.stress == 1) ? ((ph.boundary == BoundaryKind::Exclamation) ? 13200LL : 10400LL) : 4800LL;
                const std::int64_t hat_amp = std::max<std::int64_t>(3800LL, base_hat - downstep);
                tgt_f0_scale += math::mul_q16(math::sin_q16(acc_ang), hat_amp);
            }

            // Segmental microprosody: intrinsic high-vowel F0 lift & post-voiceless onset perturbation (Hombert 1979)
            if (ph.cls == PhClass::Vowel && ph.f1 < 350) {
                tgt_f0_scale += 1400LL; // /iy, uw/ intrinsic F0 boost
            }
            if (ph.cls == PhClass::Vowel && u_ph_q16 < 12000LL && prev_ph &&
                (prev_ph->cls == PhClass::VoicelessStop || prev_ph->cls == PhClass::VoicelessFric)) {
                tgt_f0_scale += ((12000LL - u_ph_q16) * 2400LL) / 12000LL;
            } else if (ph.cls == PhClass::VoicedStop || ph.cls == PhClass::VoicedFric) {
                tgt_f0_scale -= 1800LL; // Voiced obstruent aerodynamic F0 dip
            }

            cur_f0_scale_q16 += (tgt_f0_scale - cur_f0_scale_q16) >> 8;

            const std::int64_t inst_f0_hz =
                std::clamp<std::int64_t>(math::mul_q16(static_cast<std::int64_t>(res.plan.pitch_hz),
                                                       cur_f0_scale_q16 + jitter_q16 + f0_drift_q16),
                                         65LL, 350LL);
            const std::int64_t glot_inc_q16 = floor_div(inst_f0_hz * 65536LL, 48000LL);

            // Cycle-synchronous Fant-LF glottal source with dynamic Open Quotient (OQ) & physiological drift
            const std::int64_t prev_phase = glottal_phase_q16;
            glottal_phase_q16 = floor_mod(glottal_phase_q16 + glot_inc_q16, 65536LL);
            if (glottal_phase_q16 < prev_phase) {
                jitter_q16 = (jitter_q16 * 3LL + ((next_noise_q16() * 290LL) >> 16)) / 4LL;
                f0_drift_q16 = std::clamp<std::int64_t>(
                    (f0_drift_q16 * 15LL + ((next_noise_q16() * 680LL) >> 16)) / 16LL, -1400LL, 1400LL);
                const std::int64_t sh_delta = (next_noise_q16() * 1200LL) >> 16;
                shimmer_q16 = (shimmer_q16 * 3LL + (65536LL + sh_delta)) / 4LL;
            }

            // Stressed vowels have firmer glottal adduction (open_end=35500, ret_dur=1950);
            // unstressed/phrase-final syllables relax vocal folds (open_end=41000, ret_dur=2900) -> silky human
            // trail-off.
            const std::int64_t open_end = (ph.stress == 1) ? 35500LL : (ph.phrase_final ? 41000LL : 38200LL);
            const std::int64_t ret_dur = (ph.stress == 1) ? 1950LL : (ph.phrase_final ? 2900LL : 2300LL);

            std::int64_t glot_raw = 0;
            if (glottal_phase_q16 < open_end) {
                const std::int64_t open_ang = floor_div(glottal_phase_q16 * 3LL * math::kHalfPiQ16, open_end);
                const std::int64_t s = math::sin_q16(open_ang);
                glot_raw = (s >= 0) ? math::mul_q16(s, 46000LL) : math::mul_q16(s, 64000LL);
            } else if (glottal_phase_q16 < open_end + ret_dur) {
                const std::int64_t ret_ang = floor_div((glottal_phase_q16 - open_end) * math::kHalfPiQ16, ret_dur);
                glot_raw = -math::mul_q16(math::cos_q16(ret_ang), 64000LL);
            }

            const std::int64_t tilt_alpha = (ph.stress == 1) ? 40500LL : (ph.phrase_final ? 27500LL : 33000LL);
            glot_tilt_q16 += math::mul_q16(glot_raw - glot_tilt_q16, tilt_alpha);

            const std::int64_t fund_ang = floor_div(glottal_phase_q16 * 2LL * math::kPiQ16, 65536LL);
            const std::int64_t avs_amp = ph.phrase_final ? 7200LL : 5600LL;
            const std::int64_t avs_chest = math::mul_q16(math::sin_q16(fund_ang), avs_amp);
            const std::int64_t glot_voiced = math::mul_q16(glot_tilt_q16 + avs_chest, shimmer_q16);

            const std::int64_t white = next_noise_q16();
            const std::int64_t hp_noise = white - math::mul_q16(prev_noise, 50000LL);
            prev_noise = white;

            const std::int64_t asp_mod =
                (cur_av < 10000LL) ? cur_ah : ((glottal_phase_q16 < open_end) ? cur_ah : (cur_ah / 2LL));
            std::int64_t tract_in = math::mul_q16(glot_voiced, cur_av) + math::mul_q16(hp_noise, asp_mod);
            const std::int64_t bright_in =
                math::mul_q16(math::mul_q16(glot_raw, shimmer_q16), cur_av) + math::mul_q16(hp_noise, asp_mod);

            // Continuous Klatt Nasal Pole-Zero Coupling + Subglottal Chest Warmth
            const std::int64_t chest_res = r_chest.step(tract_in);
            tract_in += math::mul_q16(chest_res, 8500LL);
            if (cur_nasal_q16 > 512LL) {
                const std::int64_t nasal_branch = r_np.step(z_nz.step(tract_in));
                tract_in =
                    math::mul_q16(tract_in, 65536LL - cur_nasal_q16) + math::mul_q16(nasal_branch, cur_nasal_q16);
            }

            // 1. 5-Formant Unity-DC Klatt Cascade Vocal Tract + Exact Lip Radiation (1 - 0.96 z^-1, 62915/65536,
            // §15.4.1)
            const std::int64_t y1 = r1.step(tract_in);
            const std::int64_t y2 = r2.step(y1);
            const std::int64_t y3 = r3.step(y2);
            const std::int64_t y4 = r4.step(y3);
            const std::int64_t cascade_out = r5.step(y4);
            const std::int64_t cascade_mix = klatt_lip_radiation_step(cascade_out, prev_cascade_out) * 5LL;

            // 2. Parallel High-Formant Articulation Branch with Continuous Spread-vs-Rounded Lip Radiation
            const std::int64_t diff_src = (bright_in - prev_glot_src) * 4LL;
            prev_glot_src = bright_in;
            const std::int64_t par_f2 = (ph.cls == PhClass::Nasal) ? 0LL : p2.step(diff_src);
            const std::int64_t par_f3 = (ph.cls == PhClass::Nasal) ? 0LL : p3.step(diff_src);

            const std::int64_t f2_unscaled = floor_div(cur_f2 * 65536LL, vt_scale_q16);
            const std::int64_t lip_spread_q16 =
                std::clamp<std::int64_t>(((f2_unscaled - 950LL) * 65536LL) / 1150LL, 0LL, 65536LL);
            const std::int64_t f2_gain_q16 = 34000LL + math::mul_q16(lip_spread_q16, 130000LL);
            const std::int64_t f3_gain_q16 = 16000LL + math::mul_q16(lip_spread_q16, 72000LL);

            // 3. Dedicated 3-Band Parallel Consonant Frication + Diffuse Labial Bypass (AB)
            const std::int64_t fric_in = math::mul_q16(hp_noise, cur_af);
            const std::int64_t f_lab = fric_lab.step(fric_in);
            const std::int64_t f_pal = fric_pal.step(fric_in);
            const std::int64_t f_alv = fric_alv.step(fric_in);
            const std::int64_t fric_sum = math::mul_q16(f_lab, cur_w_lab_q16) + math::mul_q16(f_pal, cur_w_pal_q16) +
                                          math::mul_q16(f_alv, cur_w_alv_q16) + math::mul_q16(fric_in, cur_w_ab_q16);

            std::int64_t sample_q16 = cascade_mix + math::mul_q16(par_f2, f2_gain_q16) -
                                      math::mul_q16(par_f3, f3_gain_q16) + math::mul_q16(fric_sum, 11000LL);

            // Gentle DC blocker (fc ~ 18 Hz)
            dc_lp_q16 += (sample_q16 - dc_lp_q16) >> 9;
            sample_q16 -= dc_lp_q16;

            raw_q16.push_back(sample_q16);
            const std::int64_t ab = (sample_q16 < 0) ? -sample_q16 : sample_q16;
            if (ab > peak_q16) peak_q16 = ab;
        }
    }

    // Gentle warm soft-knee normalization to [-0.88, +0.88] with smooth 8 ms fade-in/out.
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
