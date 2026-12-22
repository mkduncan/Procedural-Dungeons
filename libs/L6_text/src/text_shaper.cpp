#include "islwe/text/text_shaper.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace islwe::text {

namespace {

// Complete 64-entry Unicode Latin-1 Supplement (U+00C0..U+00FF) decomposition table (§15.5)
inline constexpr std::array<LatinDecomposition, 64> kLatin1Table = {{
    {'A', LatinAccentKind::Grave},      {'A', LatinAccentKind::Acute},
    {'A', LatinAccentKind::Circumflex}, {'A', LatinAccentKind::Tilde}, // U+00C0..U+00C3
    {'A', LatinAccentKind::Diaeresis},  {'A', LatinAccentKind::Ring},
    {'A', LatinAccentKind::None},       {'C', LatinAccentKind::Cedilla}, // U+00C4..U+00C7 (C6=Æ)
    {'E', LatinAccentKind::Grave},      {'E', LatinAccentKind::Acute},
    {'E', LatinAccentKind::Circumflex}, {'E', LatinAccentKind::Diaeresis}, // U+00C8..U+00CB
    {'I', LatinAccentKind::Grave},      {'I', LatinAccentKind::Acute},
    {'I', LatinAccentKind::Circumflex}, {'I', LatinAccentKind::Diaeresis}, // U+00CC..U+00CF
    {'D', LatinAccentKind::Stroke},     {'N', LatinAccentKind::Tilde},
    {'O', LatinAccentKind::Grave},      {'O', LatinAccentKind::Acute}, // U+00D0..U+00D3 (D0=Ð)
    {'O', LatinAccentKind::Circumflex}, {'O', LatinAccentKind::Tilde},
    {'O', LatinAccentKind::Diaeresis},  {'X', LatinAccentKind::None}, // U+00D4..U+00D7 (D7=×)
    {'O', LatinAccentKind::Slash},      {'U', LatinAccentKind::Grave},
    {'U', LatinAccentKind::Acute},      {'U', LatinAccentKind::Circumflex}, // U+00D8..U+00DB (D8=Ø)
    {'U', LatinAccentKind::Diaeresis},  {'Y', LatinAccentKind::Acute},
    {'P', LatinAccentKind::None},       {'S', LatinAccentKind::None}, // U+00DC..U+00DF (DE=Þ, DF=ß)
    {'A', LatinAccentKind::Grave},      {'A', LatinAccentKind::Acute},
    {'A', LatinAccentKind::Circumflex}, {'A', LatinAccentKind::Tilde}, // U+00E0..U+00E3
    {'A', LatinAccentKind::Diaeresis},  {'A', LatinAccentKind::Ring},
    {'A', LatinAccentKind::None},       {'C', LatinAccentKind::Cedilla}, // U+00E4..U+00E7 (E6=æ)
    {'E', LatinAccentKind::Grave},      {'E', LatinAccentKind::Acute},
    {'E', LatinAccentKind::Circumflex}, {'E', LatinAccentKind::Diaeresis}, // U+00E8..U+00EB
    {'I', LatinAccentKind::Grave},      {'I', LatinAccentKind::Acute},
    {'I', LatinAccentKind::Circumflex}, {'I', LatinAccentKind::Diaeresis}, // U+00EC..U+00EF
    {'D', LatinAccentKind::Stroke},     {'N', LatinAccentKind::Tilde},
    {'O', LatinAccentKind::Grave},      {'O', LatinAccentKind::Acute}, // U+00F0..U+00F3 (F0=ð)
    {'O', LatinAccentKind::Circumflex}, {'O', LatinAccentKind::Tilde},
    {'O', LatinAccentKind::Diaeresis},  {'/', LatinAccentKind::None}, // U+00F4..U+00F7 (F7=÷)
    {'O', LatinAccentKind::Slash},      {'U', LatinAccentKind::Grave},
    {'U', LatinAccentKind::Acute},      {'U', LatinAccentKind::Circumflex}, // U+00F8..U+00FB (F8=ø)
    {'U', LatinAccentKind::Diaeresis},  {'Y', LatinAccentKind::Acute},
    {'P', LatinAccentKind::None},       {'Y', LatinAccentKind::Diaeresis}, // U+00FC..U+00FF (FE=þ, FF=ÿ)
}};

// Complete 128-entry Unicode Latin Extended-A (U+0100..U+017F) explicit table (zero hash fallback, §15.5)
inline constexpr std::array<LatinDecomposition, 128> kLatinExtATable = {{
    {'A', LatinAccentKind::Macron},      {'A', LatinAccentKind::Macron},
    {'A', LatinAccentKind::Breve},       {'A', LatinAccentKind::Breve}, // U+0100..U+0103
    {'A', LatinAccentKind::Ogonek},      {'A', LatinAccentKind::Ogonek},
    {'C', LatinAccentKind::Acute},       {'C', LatinAccentKind::Acute}, // U+0104..U+0107
    {'C', LatinAccentKind::Circumflex},  {'C', LatinAccentKind::Circumflex},
    {'C', LatinAccentKind::DotAbove},    {'C', LatinAccentKind::DotAbove}, // U+0108..U+010B
    {'C', LatinAccentKind::Caron},       {'C', LatinAccentKind::Caron},
    {'D', LatinAccentKind::Caron},       {'D', LatinAccentKind::Caron}, // U+010C..U+010F
    {'D', LatinAccentKind::Stroke},      {'D', LatinAccentKind::Stroke},
    {'E', LatinAccentKind::Macron},      {'E', LatinAccentKind::Macron}, // U+0110..U+0113
    {'E', LatinAccentKind::Breve},       {'E', LatinAccentKind::Breve},
    {'E', LatinAccentKind::DotAbove},    {'E', LatinAccentKind::DotAbove}, // U+0114..U+0117
    {'E', LatinAccentKind::Ogonek},      {'E', LatinAccentKind::Ogonek},
    {'E', LatinAccentKind::Caron},       {'E', LatinAccentKind::Caron}, // U+0118..U+011B
    {'G', LatinAccentKind::Circumflex},  {'G', LatinAccentKind::Circumflex},
    {'G', LatinAccentKind::Breve},       {'G', LatinAccentKind::Breve}, // U+011C..U+011F
    {'G', LatinAccentKind::DotAbove},    {'G', LatinAccentKind::DotAbove},
    {'G', LatinAccentKind::Cedilla},     {'G', LatinAccentKind::Cedilla}, // U+0120..U+0123
    {'H', LatinAccentKind::Circumflex},  {'H', LatinAccentKind::Circumflex},
    {'H', LatinAccentKind::Stroke},      {'H', LatinAccentKind::Stroke}, // U+0124..U+0127
    {'I', LatinAccentKind::Tilde},       {'I', LatinAccentKind::Tilde},
    {'I', LatinAccentKind::Macron},      {'I', LatinAccentKind::Macron}, // U+0128..U+012B
    {'I', LatinAccentKind::Breve},       {'I', LatinAccentKind::Breve},
    {'I', LatinAccentKind::Ogonek},      {'I', LatinAccentKind::Ogonek}, // U+012C..U+012F
    {'I', LatinAccentKind::DotAbove},    {'I', LatinAccentKind::None},
    {'I', LatinAccentKind::None},        {'I', LatinAccentKind::None}, // U+0130..U+0133
    {'J', LatinAccentKind::Circumflex},  {'J', LatinAccentKind::Circumflex},
    {'K', LatinAccentKind::Cedilla},     {'K', LatinAccentKind::Cedilla}, // U+0134..U+0137
    {'K', LatinAccentKind::None},        {'L', LatinAccentKind::Acute},
    {'L', LatinAccentKind::Acute},       {'L', LatinAccentKind::Cedilla}, // U+0138..U+013B
    {'L', LatinAccentKind::Cedilla},     {'L', LatinAccentKind::Caron},
    {'L', LatinAccentKind::Caron},       {'L', LatinAccentKind::DotAbove}, // U+013C..U+013F
    {'L', LatinAccentKind::DotAbove},    {'L', LatinAccentKind::Stroke},
    {'L', LatinAccentKind::Stroke},      {'N', LatinAccentKind::Acute}, // U+0140..U+0143
    {'N', LatinAccentKind::Acute},       {'N', LatinAccentKind::Cedilla},
    {'N', LatinAccentKind::Cedilla},     {'N', LatinAccentKind::Caron}, // U+0144..U+0147
    {'N', LatinAccentKind::Caron},       {'N', LatinAccentKind::Acute},
    {'N', LatinAccentKind::None},        {'N', LatinAccentKind::None}, // U+0148..U+014B
    {'O', LatinAccentKind::Macron},      {'O', LatinAccentKind::Macron},
    {'O', LatinAccentKind::Breve},       {'O', LatinAccentKind::Breve}, // U+014C..U+014F
    {'O', LatinAccentKind::DoubleAcute}, {'O', LatinAccentKind::DoubleAcute},
    {'O', LatinAccentKind::None},        {'O', LatinAccentKind::None}, // U+0150..U+0153
    {'R', LatinAccentKind::Acute},       {'R', LatinAccentKind::Acute},
    {'R', LatinAccentKind::Cedilla},     {'R', LatinAccentKind::Cedilla}, // U+0154..U+0157
    {'R', LatinAccentKind::Caron},       {'R', LatinAccentKind::Caron},
    {'S', LatinAccentKind::Acute},       {'S', LatinAccentKind::Acute}, // U+0158..U+015B
    {'S', LatinAccentKind::Circumflex},  {'S', LatinAccentKind::Circumflex},
    {'S', LatinAccentKind::Cedilla},     {'S', LatinAccentKind::Cedilla}, // U+015C..U+015F
    {'S', LatinAccentKind::Caron},       {'S', LatinAccentKind::Caron},
    {'T', LatinAccentKind::Cedilla},     {'T', LatinAccentKind::Cedilla}, // U+0160..U+0163
    {'T', LatinAccentKind::Caron},       {'T', LatinAccentKind::Caron},
    {'T', LatinAccentKind::Stroke},      {'T', LatinAccentKind::Stroke}, // U+0164..U+0167
    {'U', LatinAccentKind::Tilde},       {'U', LatinAccentKind::Tilde},
    {'U', LatinAccentKind::Macron},      {'U', LatinAccentKind::Macron}, // U+0168..U+016B
    {'U', LatinAccentKind::Breve},       {'U', LatinAccentKind::Breve},
    {'U', LatinAccentKind::Ring},        {'U', LatinAccentKind::Ring}, // U+016C..U+016F
    {'U', LatinAccentKind::DoubleAcute}, {'U', LatinAccentKind::DoubleAcute},
    {'U', LatinAccentKind::Ogonek},      {'U', LatinAccentKind::Ogonek}, // U+0170..U+0173
    {'W', LatinAccentKind::Circumflex},  {'W', LatinAccentKind::Circumflex},
    {'Y', LatinAccentKind::Circumflex},  {'Y', LatinAccentKind::Circumflex}, // U+0174..U+0177
    {'Y', LatinAccentKind::Diaeresis},   {'Z', LatinAccentKind::Acute},
    {'Z', LatinAccentKind::Acute},       {'Z', LatinAccentKind::DotAbove}, // U+0178..U+017B
    {'Z', LatinAccentKind::DotAbove},    {'Z', LatinAccentKind::Caron},
    {'Z', LatinAccentKind::Caron},       {'S', LatinAccentKind::None}, // U+017C..U+017F
}};

enum class JoinClass : std::uint8_t {
    NonJoining = 0,
    RightJoining = 1,
    DualJoining = 2,
};

bool is_arabic_letter(char32_t cp) noexcept {
    return (cp >= 0x0621u && cp <= 0x064Au) || cp == 0x0640u;
}

bool is_alef_ligature_second(char32_t cp) noexcept {
    return cp == 0x0622u || cp == 0x0623u || cp == 0x0625u || cp == 0x0627u;
}

JoinClass arabic_join_class(char32_t cp) noexcept {
    if (cp == 0x0621u) return JoinClass::NonJoining;
    if ((cp >= 0x0622u && cp <= 0x0625u) || cp == 0x0627u || cp == 0x0629u || (cp >= 0x062Fu && cp <= 0x0632u) ||
        cp == 0x0648u || cp == 0x0649u) {
        return JoinClass::RightJoining;
    }
    if (cp == 0x0626u || cp == 0x0628u || (cp >= 0x062Au && cp <= 0x062Eu) || (cp >= 0x0633u && cp <= 0x063Au) ||
        (cp >= 0x0641u && cp <= 0x0647u) || cp == 0x064Au || cp == 0x0640u) {
        return JoinClass::DualJoining;
    }
    return JoinClass::NonJoining;
}

bool is_open_bracket(char32_t cp, char32_t& close_out) noexcept {
    switch (cp) {
    case U'(':
        close_out = U')';
        return true;
    case U'[':
        close_out = U']';
        return true;
    case U'{':
        close_out = U'}';
        return true;
    case 0x2329u:
    case 0x3008u:
        close_out = 0x3009u;
        return true;
    case 0x27E8u:
        close_out = 0x27E9u;
        return true;
    case 0x300Au:
        close_out = 0x300Bu;
        return true;
    case 0x300Cu:
        close_out = 0x300Du;
        return true;
    case 0x300Eu:
        close_out = 0x300Fu;
        return true;
    case 0x3010u:
        close_out = 0x3011u;
        return true;
    case 0x3014u:
        close_out = 0x3015u;
        return true;
    case 0x3016u:
        close_out = 0x3017u;
        return true;
    case 0x3018u:
        close_out = 0x3019u;
        return true;
    case 0x301Au:
        close_out = 0x301Bu;
        return true;
    case 0xFD3Eu:
        close_out = 0xFD3Fu;
        return true;
    default:
        return false;
    }
}

char32_t canonical_close_bracket(char32_t cp) noexcept {
    if (cp == 0x232Au) return 0x3009u; // Canonical equivalence U+232A == U+3009 (UAX #9 BD16)
    return cp;
}

bool is_close_bracket(char32_t cp) noexcept {
    switch (cp) {
    case U')':
    case U']':
    case U'}':
    case 0x232Au:
    case 0x27E9u:
    case 0x3009u:
    case 0x300Bu:
    case 0x300Du:
    case 0x300Fu:
    case 0x3011u:
    case 0x3015u:
    case 0x3017u:
    case 0x3019u:
    case 0x301Bu:
    case 0xFD3Fu:
        return true;
    default:
        return false;
    }
}

bool is_isolate_initiator(BidiClass c) noexcept {
    return c == BidiClass::LRI || c == BidiClass::RLI || c == BidiClass::FSI;
}

bool is_x9_removed(BidiClass c) noexcept {
    return c == BidiClass::RLE || c == BidiClass::LRE || c == BidiClass::RLO || c == BidiClass::LRO ||
           c == BidiClass::PDF || c == BidiClass::BN;
}

bool is_ni(BidiClass c) noexcept {
    return c == BidiClass::B || c == BidiClass::S || c == BidiClass::WS || c == BidiClass::ON || c == BidiClass::FSI ||
           c == BidiClass::LRI || c == BidiClass::RLI || c == BidiClass::PDI;
}

bool is_l1_resettable(BidiClass c) noexcept {
    return c == BidiClass::WS || c == BidiClass::FSI || c == BidiClass::LRI || c == BidiClass::RLI ||
           c == BidiClass::PDI || is_x9_removed(c);
}

bool is_invisible_bidi_control(char32_t cp) noexcept {
    if (cp == 0x200Eu || cp == 0x200Fu || cp == 0x061Cu) return true;
    if ((cp >= 0x202Au && cp <= 0x202Eu) || (cp >= 0x2066u && cp <= 0x2069u)) return true;
    const BidiClass c = classify_bidi(cp);
    return is_x9_removed(c);
}

std::uint8_t determine_first_strong_level(const std::vector<BidiClass>& orig_cls, std::size_t start, std::size_t end,
                                          bool stop_at_unmatched_pdi) noexcept {
    std::size_t isolate_depth = 0u;
    for (std::size_t i = start; i < end; ++i) {
        const BidiClass c = orig_cls[i];
        if (is_isolate_initiator(c)) {
            ++isolate_depth;
        } else if (c == BidiClass::PDI) {
            if (isolate_depth > 0u) {
                --isolate_depth;
            } else if (stop_at_unmatched_pdi) {
                break;
            }
        } else if (isolate_depth == 0u) {
            if (c == BidiClass::L) return 0u;
            if (c == BidiClass::R || c == BidiClass::AL) return 1u;
        }
    }
    return 0u;
}

} // namespace

LatinDecomposition decompose_latin_codepoint(char32_t cp) noexcept {
    if (cp >= 0x00C0u && cp <= 0x00FFu) {
        return kLatin1Table[static_cast<std::size_t>(cp - 0x00C0u)];
    }
    if (cp >= 0x0100u && cp <= 0x017Fu) {
        return kLatinExtATable[static_cast<std::size_t>(cp - 0x0100u)];
    }
    if (cp == 0x1E7Cu || cp == 0x1E7Du) {
        return {'V', LatinAccentKind::Tilde}; // Ṽ / ṽ (used in en-XA catalog)
    }
    return {'?', LatinAccentKind::None};
}

BidiClass classify_bidi(char32_t cp) noexcept {
    // Explicit directional formatting controls (UAX #9 / DerivedBidiClass.txt, D9)
    switch (cp) {
    case 0x202Au:
        return BidiClass::LRE;
    case 0x202Bu:
        return BidiClass::RLE;
    case 0x202Cu:
        return BidiClass::PDF;
    case 0x202Du:
        return BidiClass::LRO;
    case 0x202Eu:
        return BidiClass::RLO;
    case 0x2066u:
        return BidiClass::LRI;
    case 0x2067u:
        return BidiClass::RLI;
    case 0x2068u:
        return BidiClass::FSI;
    case 0x2069u:
        return BidiClass::PDI;
    case 0x200Eu: // LEFT-TO-RIGHT MARK (LRM)
        return BidiClass::L;
    case 0x200Fu: // RIGHT-TO-LEFT MARK (RLM)
        return BidiClass::R;
    case 0x061Cu: // ARABIC LETTER MARK (ALM)
        return BidiClass::AL;
    default:
        break;
    }

    // Paragraph separators (B)
    if (cp == 0x000Au || cp == 0x000Du || (cp >= 0x001Cu && cp <= 0x001Eu) || cp == 0x0085u || cp == 0x2029u) {
        return BidiClass::B;
    }
    // Segment separators (S)
    if (cp == 0x0009u || cp == 0x000Bu || cp == 0x001Fu) return BidiClass::S;
    // Whitespace (WS)
    if (cp == 0x000Cu || cp == 0x0020u || cp == 0x1680u || (cp >= 0x2000u && cp <= 0x200Au) || cp == 0x2028u ||
        cp == 0x205Fu || cp == 0x3000u) {
        return BidiClass::WS;
    }
    // Boundary Neutral (BN): C0/C1 controls, soft hyphen, zero-width controls, BOM
    if (cp <= 0x0008u || (cp >= 0x000Eu && cp <= 0x001Bu) || (cp >= 0x007Fu && cp <= 0x0084u) ||
        (cp >= 0x0086u && cp <= 0x009Fu) || cp == 0x00ADu || (cp >= 0x200Bu && cp <= 0x200Du) ||
        (cp >= 0x2060u && cp <= 0x2064u) || cp == 0xFEFFu) {
        return BidiClass::BN;
    }

    // European Numbers (EN): ASCII digits, superscript 1/2/3, Extended Arabic-Indic digits U+06F0..U+06F9
    if ((cp >= U'0' && cp <= U'9') || cp == 0x00B2u || cp == 0x00B3u || cp == 0x00B9u ||
        (cp >= 0x06F0u && cp <= 0x06F9u)) {
        return BidiClass::EN;
    }
    // European Separators (ES): '+', '-', U+2212 MINUS SIGN, Hebrew plus, small/fullwidth +-
    if (cp == U'+' || cp == U'-' || cp == 0x2212u || cp == 0xFB29u || cp == 0xFE62u || cp == 0xFE63u || cp == 0xFF0Bu ||
        cp == 0xFF0Du) {
        return BidiClass::ES;
    }
    // European Terminators (ET): '#', '$', '%', currency signs, U+00B0 DEGREE, U+00B1 PLUS-MINUS, U+066A ARABIC PERCENT
    if (cp == U'#' || cp == U'$' || cp == U'%' || (cp >= 0x00A2u && cp <= 0x00A5u) || cp == 0x00B0u || cp == 0x00B1u ||
        cp == 0x0609u || cp == 0x060Au || cp == 0x066Au || (cp >= 0x2030u && cp <= 0x2034u) ||
        (cp >= 0x20A0u && cp <= 0x20CFu) || cp == 0x212Eu || cp == 0x2213u) {
        return BidiClass::ET;
    }
    // Common Separators (CS): ',', '.', '/', ':', U+00A0 NBSP, U+060C ARABIC COMMA, narrow NBSP, fraction slash
    if (cp == U',' || cp == U'.' || cp == U'/' || cp == U':' || cp == 0x00A0u || cp == 0x060Cu || cp == 0x202Fu ||
        cp == 0x2044u || cp == 0xFE50u || cp == 0xFE52u || cp == 0xFE55u || cp == 0xFF0Cu || cp == 0xFF0Eu ||
        cp == 0xFF0Fu || cp == 0xFF1Au) {
        return BidiClass::CS;
    }
    // Arabic Numbers (AN): U+0600..U+0605 number signs, U+0660..U+0669 digits, U+066B/U+066C decimal/thousands, U+06DD
    if ((cp >= 0x0600u && cp <= 0x0605u) || (cp >= 0x0660u && cp <= 0x0669u) || cp == 0x066Bu || cp == 0x066Cu ||
        cp == 0x06DDu) {
        return BidiClass::AN;
    }
    // Nonspacing Marks (NSM): combining diacritics, Hebrew cantillation/points, Arabic tashkeel & Koranic marks (D9)
    if ((cp >= 0x0300u && cp <= 0x036Fu) || (cp >= 0x0483u && cp <= 0x0489u) || (cp >= 0x0591u && cp <= 0x05BDu) ||
        cp == 0x05BFu || cp == 0x05C1u || cp == 0x05C2u || cp == 0x05C4u || cp == 0x05C5u || cp == 0x05C7u ||
        (cp >= 0x0610u && cp <= 0x061Au) || (cp >= 0x064Bu && cp <= 0x065Fu) || cp == 0x0670u ||
        (cp >= 0x06D6u && cp <= 0x06DCu) || (cp >= 0x06DFu && cp <= 0x06E4u) || cp == 0x06E7u || cp == 0x06E8u ||
        (cp >= 0x06EAu && cp <= 0x06EDu) || cp == 0xFB1Eu) {
        return BidiClass::NSM;
    }
    // Arabic block ON symbols (explicitly excluded from AL per DerivedBidiClass.txt)
    if (cp == 0x0606u || cp == 0x0607u || cp == 0x060Eu || cp == 0x060Fu || cp == 0x06DEu || cp == 0x06E9u ||
        cp == 0xFD3Eu || cp == 0xFD3Fu) {
        return BidiClass::ON;
    }
    // Arabic Letters (AL)
    if ((cp >= 0x0608u && cp <= 0x06FFu) || (cp >= 0x0750u && cp <= 0x077Fu) || (cp >= 0x08A0u && cp <= 0x08FFu) ||
        (cp >= 0xFB50u && cp <= 0xFDFFu) || (cp >= 0xFE70u && cp <= 0xFEFCu)) {
        return BidiClass::AL;
    }
    // Right-to-Left (R): Hebrew letters & presentation forms
    if ((cp >= 0x0590u && cp <= 0x05FFu) || (cp >= 0xFB1Du && cp <= 0xFB4Fu)) {
        return BidiClass::R;
    }
    // Left-to-Right (L): ASCII, Latin-1/Ext-A/Ext-B/Ext-Additional, Greek, Cyrillic
    if ((cp >= U'A' && cp <= U'Z') || (cp >= U'a' && cp <= U'z') || cp == 0x00AAu || cp == 0x00B5u || cp == 0x00BAu ||
        (cp >= 0x00C0u && cp <= 0x024Fu && cp != 0x00D7u && cp != 0x00F7u) ||
        (cp >= 0x0370u && cp <= 0x058Fu && cp != 0x037Eu && cp != 0x0387u) || (cp >= 0x1E00u && cp <= 0x1EFFu)) {
        return BidiClass::L;
    }
    return BidiClass::ON;
}

char32_t bidi_mirror_bracket(char32_t cp) noexcept {
    switch (cp) {
    case U'(':
        return U')';
    case U')':
        return U'(';
    case U'[':
        return U']';
    case U']':
        return U'[';
    case U'{':
        return U'}';
    case U'}':
        return U'{';
    case U'<':
        return U'>';
    case U'>':
        return U'<';
    case 0x00ABu:
        return 0x00BBu;
    case 0x00BBu:
        return 0x00ABu;
    case 0x2039u:
        return 0x203Au;
    case 0x203Au:
        return 0x2039u;
    case 0x2329u:
        return 0x232Au;
    case 0x232Au:
        return 0x2329u;
    case 0x27E8u:
        return 0x27E9u;
    case 0x27E9u:
        return 0x27E8u;
    case 0x3008u:
        return 0x3009u;
    case 0x3009u:
        return 0x3008u;
    case 0x300Au:
        return 0x300Bu;
    case 0x300Bu:
        return 0x300Au;
    case 0x300Cu:
        return 0x300Du;
    case 0x300Du:
        return 0x300Cu;
    case 0x300Eu:
        return 0x300Fu;
    case 0x300Fu:
        return 0x300Eu;
    case 0x3010u:
        return 0x3011u;
    case 0x3011u:
        return 0x3010u;
    case 0x3014u:
        return 0x3015u;
    case 0x3015u:
        return 0x3014u;
    case 0x3016u:
        return 0x3017u;
    case 0x3017u:
        return 0x3016u;
    case 0x3018u:
        return 0x3019u;
    case 0x3019u:
        return 0x3018u;
    case 0x301Au:
        return 0x301Bu;
    case 0x301Bu:
        return 0x301Au;
    case 0xFD3Eu:
        return 0xFD3Fu;
    case 0xFD3Fu:
        return 0xFD3Eu;
    default:
        return cp;
    }
}

namespace {

void resolve_bidi_paragraph(const std::vector<char32_t>& codepoints, const std::vector<BidiClass>& all_orig_cls,
                            std::size_t p_start, std::size_t p_end, int paragraph_level,
                            std::vector<std::int16_t>* resolved_levels_out, std::vector<BidiResolvedUnit>& visual_out) {
    const std::size_t m = p_end - p_start;
    if (m == 0u) return;

    std::vector<BidiClass> orig_cls(m);
    std::vector<BidiClass> cls(m);
    for (std::size_t i = 0; i < m; ++i) {
        orig_cls[i] = all_orig_cls[p_start + i];
        cls[i] = orig_cls[i];
    }

    // P2 / P3: Determine paragraph embedding level (0=LTR, 1=RTL), skipping isolate interiors
    std::uint8_t base_level = 0u;
    if (paragraph_level == 0 || paragraph_level == 1) {
        base_level = static_cast<std::uint8_t>(paragraph_level);
    } else {
        base_level = determine_first_strong_level(orig_cls, 0u, m, false);
    }

    // X1-X8: Explicit Levels and Directions (max_depth = 125)
    enum class DirOverride : std::uint8_t { Neutral = 0, L = 1, R = 2 };
    struct StatusEntry {
        std::uint8_t level{0};
        DirOverride override_status{DirOverride::Neutral};
        bool isolate_status{false};
    };
    constexpr std::uint8_t kMaxDepth = 125u;
    auto next_odd = [](std::uint8_t lvl) noexcept -> std::uint8_t {
        return static_cast<std::uint8_t>((lvl + 1u) | 1u);
    };
    auto next_even = [](std::uint8_t lvl) noexcept -> std::uint8_t {
        return static_cast<std::uint8_t>((lvl + 2u) & ~1u);
    };

    std::vector<StatusEntry> status_stack;
    status_stack.reserve(128u);
    status_stack.push_back(StatusEntry{base_level, DirOverride::Neutral, false});
    std::uint32_t overflow_isolate_count = 0u;
    std::uint32_t overflow_embedding_count = 0u;
    std::uint32_t valid_isolate_count = 0u;

    std::vector<std::uint8_t> levels(m, base_level);
    std::vector<bool> removed(m, false);

    for (std::size_t i = 0; i < m; ++i) {
        const BidiClass c = orig_cls[i];
        const StatusEntry top = status_stack.back();

        if (c == BidiClass::RLE || c == BidiClass::LRE || c == BidiClass::RLO || c == BidiClass::LRO) {
            const bool is_rtl_fmt = (c == BidiClass::RLE || c == BidiClass::RLO);
            const std::uint8_t nl = is_rtl_fmt ? next_odd(top.level) : next_even(top.level);
            const DirOverride ov = (c == BidiClass::RLO)
                                       ? DirOverride::R
                                       : ((c == BidiClass::LRO) ? DirOverride::L : DirOverride::Neutral);
            if (nl <= kMaxDepth && overflow_isolate_count == 0u && overflow_embedding_count == 0u) {
                status_stack.push_back(StatusEntry{nl, ov, false});
            } else if (overflow_isolate_count == 0u) {
                ++overflow_embedding_count;
            }
            removed[i] = true;
        } else if (c == BidiClass::RLI || c == BidiClass::LRI || c == BidiClass::FSI) {
            levels[i] = top.level;
            if (top.override_status == DirOverride::L)
                cls[i] = BidiClass::L;
            else if (top.override_status == DirOverride::R)
                cls[i] = BidiClass::R;

            bool is_rtl_iso = (c == BidiClass::RLI);
            if (c == BidiClass::FSI) {
                is_rtl_iso = (determine_first_strong_level(orig_cls, i + 1u, m, true) == 1u);
            }
            const std::uint8_t nl = is_rtl_iso ? next_odd(top.level) : next_even(top.level);
            if (nl <= kMaxDepth && overflow_isolate_count == 0u && overflow_embedding_count == 0u) {
                ++valid_isolate_count;
                status_stack.push_back(StatusEntry{nl, DirOverride::Neutral, true});
            } else {
                ++overflow_isolate_count;
            }
        } else if (c == BidiClass::PDI) {
            if (overflow_isolate_count > 0u) {
                --overflow_isolate_count;
            } else if (valid_isolate_count > 0u) {
                overflow_embedding_count = 0u;
                while (status_stack.size() > 1u && !status_stack.back().isolate_status) {
                    status_stack.pop_back();
                }
                if (status_stack.size() > 1u) status_stack.pop_back();
                --valid_isolate_count;
            }
            const StatusEntry after = status_stack.back();
            levels[i] = after.level;
            if (after.override_status == DirOverride::L)
                cls[i] = BidiClass::L;
            else if (after.override_status == DirOverride::R)
                cls[i] = BidiClass::R;
        } else if (c == BidiClass::PDF) {
            if (overflow_isolate_count > 0u) {
                // X7: PDF inside overflowed isolate is ignored
            } else if (overflow_embedding_count > 0u) {
                --overflow_embedding_count;
            } else if (!top.isolate_status && status_stack.size() >= 2u) {
                status_stack.pop_back();
            }
            removed[i] = true;
        } else if (c == BidiClass::BN) {
            removed[i] = true;
        } else if (c == BidiClass::B) {
            levels[i] = base_level;
        } else {
            // X6: All other characters
            levels[i] = top.level;
            if (top.override_status == DirOverride::L)
                cls[i] = BidiClass::L;
            else if (top.override_status == DirOverride::R)
                cls[i] = BidiClass::R;
        }
    }

    // X10: Build maximal level runs (BD7) and chain isolate initiator -> matching PDI into Isolating Run Sequences
    // (BD13)
    struct LevelRun {
        std::vector<std::size_t> indices;
        std::uint8_t level{0};
    };
    std::vector<LevelRun> runs;
    std::vector<std::size_t> run_of(m, SIZE_MAX);
    std::vector<std::size_t> active_indices;
    active_indices.reserve(m);
    for (std::size_t i = 0; i < m; ++i) {
        if (removed[i]) continue;
        active_indices.push_back(i);
        if (runs.empty() || runs.back().level != levels[i]) {
            runs.push_back(LevelRun{{i}, levels[i]});
        } else {
            runs.back().indices.push_back(i);
        }
        run_of[i] = runs.size() - 1u;
    }

    // Match isolate initiators to their closing PDI in logical order
    std::vector<std::size_t> match_pdi(m, SIZE_MAX);
    std::vector<std::size_t> match_init(m, SIZE_MAX);
    {
        std::vector<std::size_t> iso_stack;
        for (std::size_t idx : active_indices) {
            if (is_isolate_initiator(orig_cls[idx])) {
                iso_stack.push_back(idx);
            } else if (orig_cls[idx] == BidiClass::PDI && !iso_stack.empty()) {
                const std::size_t init = iso_stack.back();
                iso_stack.pop_back();
                if (levels[init] == levels[idx]) {
                    match_pdi[init] = idx;
                    match_init[idx] = init;
                }
            }
        }
    }

    // Precompute previous/next active index in paragraph for sos/eos computation
    std::vector<std::size_t> prev_active(m, SIZE_MAX);
    std::vector<std::size_t> next_active(m, SIZE_MAX);
    for (std::size_t ai = 0; ai < active_indices.size(); ++ai) {
        if (ai > 0u) prev_active[active_indices[ai]] = active_indices[ai - 1u];
        if (ai + 1u < active_indices.size()) next_active[active_indices[ai]] = active_indices[ai + 1u];
    }

    struct IsolatingRunSeq {
        std::vector<std::size_t> indices;
        std::uint8_t level{0};
        BidiClass sos{BidiClass::L};
        BidiClass eos{BidiClass::L};
    };
    std::vector<IsolatingRunSeq> seqs;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        const std::size_t first_in_run = runs[r].indices.front();
        // Skip runs whose first character is a matched PDI (they are chained onto their initiator's sequence)
        if (orig_cls[first_in_run] == BidiClass::PDI && match_init[first_in_run] != SIZE_MAX) continue;

        IsolatingRunSeq seq{};
        seq.level = runs[r].level;
        std::size_t cur_r = r;
        while (cur_r != SIZE_MAX) {
            const auto& rv = runs[cur_r].indices;
            seq.indices.insert(seq.indices.end(), rv.begin(), rv.end());
            const std::size_t last = rv.back();
            if (is_isolate_initiator(orig_cls[last]) && match_pdi[last] != SIZE_MAX) {
                const std::size_t nr = run_of[match_pdi[last]];
                if (nr != SIZE_MAX && nr != cur_r && runs[nr].level == seq.level) {
                    cur_r = nr;
                    continue;
                }
            }
            break;
        }
        const std::size_t first_idx = seq.indices.front();
        const std::size_t last_idx = seq.indices.back();
        const std::uint8_t pred_lvl =
            (prev_active[first_idx] != SIZE_MAX) ? levels[prev_active[first_idx]] : base_level;
        const bool unmatched_iso_end = is_isolate_initiator(orig_cls[last_idx]) && match_pdi[last_idx] == SIZE_MAX;
        const std::uint8_t succ_lvl =
            (!unmatched_iso_end && next_active[last_idx] != SIZE_MAX) ? levels[next_active[last_idx]] : base_level;
        seq.sos = (std::max(pred_lvl, seq.level) & 1u) ? BidiClass::R : BidiClass::L;
        seq.eos = (std::max(succ_lvl, seq.level) & 1u) ? BidiClass::R : BidiClass::L;
        seqs.push_back(std::move(seq));
    }

    // Apply W1-W7, N0 (BD16), N1-N2, and I1-I2 per Isolating Run Sequence
    for (const auto& seq : seqs) {
        const std::size_t sn = seq.indices.size();
        if (sn == 0u) continue;
        const BidiClass embed_dir = (seq.level & 1u) ? BidiClass::R : BidiClass::L;
        const BidiClass opp_dir = (embed_dir == BidiClass::L) ? BidiClass::R : BidiClass::L;

        // W1: Nonspacing marks inherit preceding type (or ON after isolate initiator/PDI, or sos at sequence start)
        for (std::size_t k = 0; k < sn; ++k) {
            const std::size_t idx = seq.indices[k];
            if (cls[idx] == BidiClass::NSM) {
                if (k == 0u) {
                    cls[idx] = seq.sos;
                } else {
                    const BidiClass prev_orig = orig_cls[seq.indices[k - 1u]];
                    if (is_isolate_initiator(prev_orig) || prev_orig == BidiClass::PDI) {
                        cls[idx] = BidiClass::ON;
                    } else {
                        cls[idx] = cls[seq.indices[k - 1u]];
                    }
                }
            }
        }

        // W2: EN becomes AN if preceding strong type (L, R, AL) is AL
        {
            BidiClass last_strong = seq.sos;
            for (std::size_t k = 0; k < sn; ++k) {
                const std::size_t idx = seq.indices[k];
                if (cls[idx] == BidiClass::L || cls[idx] == BidiClass::R || cls[idx] == BidiClass::AL) {
                    last_strong = cls[idx];
                } else if (cls[idx] == BidiClass::EN && last_strong == BidiClass::AL) {
                    cls[idx] = BidiClass::AN;
                }
            }
        }

        // W3: Change all AL to R
        for (std::size_t k = 0; k < sn; ++k) {
            if (cls[seq.indices[k]] == BidiClass::AL) cls[seq.indices[k]] = BidiClass::R;
        }

        // W4: Single ES between EN and EN -> EN; single CS between two EN or two AN -> that type
        for (std::size_t k = 1; k + 1u < sn; ++k) {
            const std::size_t cur = seq.indices[k];
            const BidiClass prev = cls[seq.indices[k - 1u]];
            const BidiClass next = cls[seq.indices[k + 1u]];
            if (cls[cur] == BidiClass::ES && prev == BidiClass::EN && next == BidiClass::EN) {
                cls[cur] = BidiClass::EN;
            } else if (cls[cur] == BidiClass::CS) {
                if (prev == BidiClass::EN && next == BidiClass::EN) {
                    cls[cur] = BidiClass::EN;
                } else if (prev == BidiClass::AN && next == BidiClass::AN) {
                    cls[cur] = BidiClass::AN;
                }
            }
        }

        // W5: Sequence of ET adjacent to EN changes to EN
        for (std::size_t k = 0; k < sn;) {
            if (cls[seq.indices[k]] != BidiClass::ET) {
                ++k;
                continue;
            }
            std::size_t j = k;
            while (j < sn && cls[seq.indices[j]] == BidiClass::ET)
                ++j;
            const bool adj_en = (k > 0u && cls[seq.indices[k - 1u]] == BidiClass::EN) ||
                                (j < sn && cls[seq.indices[j]] == BidiClass::EN);
            if (adj_en) {
                for (std::size_t q = k; q < j; ++q)
                    cls[seq.indices[q]] = BidiClass::EN;
            }
            k = j;
        }

        // W6: Remaining ES, ET, CS become ON
        for (std::size_t k = 0; k < sn; ++k) {
            BidiClass& c = cls[seq.indices[k]];
            if (c == BidiClass::ES || c == BidiClass::ET || c == BidiClass::CS) c = BidiClass::ON;
        }

        // W7: EN changes to L if preceding strong type (L or R) is L (or sos == L)
        {
            BidiClass last_strong = seq.sos;
            for (std::size_t k = 0; k < sn; ++k) {
                const std::size_t idx = seq.indices[k];
                if (cls[idx] == BidiClass::L || cls[idx] == BidiClass::R) {
                    last_strong = cls[idx];
                } else if (cls[idx] == BidiClass::EN && last_strong == BidiClass::L) {
                    cls[idx] = BidiClass::L;
                }
            }
        }

        // N0: Paired Bracket Resolution (BD16 with 63-opener limit + trailing NSM update)
        {
            struct BracketEntry {
                std::size_t seq_pos;
                char32_t expected_close;
            };
            std::vector<BracketEntry> stack;
            std::vector<std::pair<std::size_t, std::size_t>> pairs;
            for (std::size_t k = 0; k < sn; ++k) {
                const std::size_t idx = seq.indices[k];
                if (cls[idx] != BidiClass::ON) continue;
                const char32_t cp = codepoints[p_start + idx];
                char32_t close_cp = 0;
                if (is_open_bracket(cp, close_cp)) {
                    if (stack.size() >= 63u) break; // BD16: stop on stack overflow
                    stack.push_back(BracketEntry{k, close_cp});
                } else if (is_close_bracket(cp)) {
                    const char32_t canon_close = canonical_close_bracket(cp);
                    for (std::size_t s = stack.size(); s > 0u; --s) {
                        if (stack[s - 1u].expected_close == canon_close) {
                            pairs.emplace_back(stack[s - 1u].seq_pos, k);
                            stack.resize(s - 1u);
                            break;
                        }
                    }
                }
            }
            std::sort(pairs.begin(), pairs.end(), [](auto a, auto b) { return a.first < b.first; });
            auto strong_n0 = [](BidiClass b) noexcept -> BidiClass {
                return (b == BidiClass::EN || b == BidiClass::AN) ? BidiClass::R : b;
            };
            for (const auto& [o, c] : pairs) {
                bool found_embed = false;
                bool found_opp = false;
                for (std::size_t k = o + 1u; k < c; ++k) {
                    const BidiClass st = strong_n0(cls[seq.indices[k]]);
                    if (st == embed_dir) {
                        found_embed = true;
                        break;
                    }
                    if (st == opp_dir) found_opp = true;
                }
                BidiClass chosen = BidiClass::ON;
                if (found_embed) {
                    chosen = embed_dir;
                } else if (found_opp) {
                    BidiClass ctx = seq.sos;
                    for (std::size_t k = o; k > 0u; --k) {
                        const BidiClass st = strong_n0(cls[seq.indices[k - 1u]]);
                        if (st == BidiClass::L || st == BidiClass::R) {
                            ctx = st;
                            break;
                        }
                    }
                    chosen = (ctx == opp_dir) ? opp_dir : embed_dir;
                }
                if (chosen != BidiClass::ON) {
                    auto apply_with_nsm = [&](std::size_t pos) {
                        cls[seq.indices[pos]] = chosen;
                        for (std::size_t t = pos + 1u; t < sn; ++t) {
                            if (orig_cls[seq.indices[t]] == BidiClass::NSM) {
                                cls[seq.indices[t]] = chosen;
                            } else {
                                break;
                            }
                        }
                    };
                    apply_with_nsm(o);
                    apply_with_nsm(c);
                }
            }
        }

        // N1 & N2: Neutral and Isolate formatting resolution
        auto strong_of = [](BidiClass b) noexcept -> BidiClass {
            return (b == BidiClass::EN || b == BidiClass::AN) ? BidiClass::R : b;
        };
        for (std::size_t k = 0; k < sn;) {
            if (!is_ni(cls[seq.indices[k]])) {
                ++k;
                continue;
            }
            std::size_t j = k;
            while (j < sn && is_ni(cls[seq.indices[j]]))
                ++j;
            const BidiClass left_s = (k == 0u) ? seq.sos : strong_of(cls[seq.indices[k - 1u]]);
            const BidiClass right_s = (j >= sn) ? seq.eos : strong_of(cls[seq.indices[j]]);
            const BidiClass resolved =
                (left_s == right_s && (left_s == BidiClass::L || left_s == BidiClass::R)) ? left_s : embed_dir;
            for (std::size_t q = k; q < j; ++q)
                cls[seq.indices[q]] = resolved;
            k = j;
        }

        // I1 & I2: Implicit levels
        for (std::size_t k = 0; k < sn; ++k) {
            const std::size_t idx = seq.indices[k];
            if ((seq.level & 1u) == 0u) {
                if (cls[idx] == BidiClass::R)
                    levels[idx] = static_cast<std::uint8_t>(seq.level + 1u);
                else if (cls[idx] == BidiClass::AN || cls[idx] == BidiClass::EN)
                    levels[idx] = static_cast<std::uint8_t>(seq.level + 2u);
            } else {
                if (cls[idx] == BidiClass::L || cls[idx] == BidiClass::EN || cls[idx] == BidiClass::AN)
                    levels[idx] = static_cast<std::uint8_t>(seq.level + 1u);
            }
        }
    }

    // L1: Reset segment separators (S), paragraph separators (B), and any sequence of whitespace/isolates
    // preceding S, B, or end-of-line to paragraph embedding level (skipping X9-removed formatting chars).
    for (std::size_t i = 0; i < m; ++i) {
        if (orig_cls[i] == BidiClass::S || orig_cls[i] == BidiClass::B) {
            levels[i] = base_level;
            for (std::size_t k = i; k > 0u; --k) {
                if (is_l1_resettable(orig_cls[k - 1u])) {
                    if (!removed[k - 1u]) levels[k - 1u] = base_level;
                } else {
                    break;
                }
            }
        }
    }
    for (std::size_t k = m; k > 0u; --k) {
        if (is_l1_resettable(orig_cls[k - 1u])) {
            if (!removed[k - 1u]) levels[k - 1u] = base_level;
        } else {
            break;
        }
    }

    // Record logical-order resolved levels (-1 for X9-removed characters) if requested
    if (resolved_levels_out != nullptr) {
        for (std::size_t i = 0; i < m; ++i) {
            (*resolved_levels_out)[p_start + i] =
                removed[i] ? static_cast<std::int16_t>(-1) : static_cast<std::int16_t>(levels[i]);
        }
    }

    // Collect non-X9-removed units in paragraph and apply L2 reordering + L4 mirroring
    std::vector<BidiResolvedUnit> p_vis;
    p_vis.reserve(active_indices.size());
    std::uint8_t max_level = 0u;
    std::uint8_t lowest_odd = 255u;
    for (std::size_t idx : active_indices) {
        const std::size_t g_idx = p_start + idx;
        const std::uint8_t lvl = levels[idx];
        BidiResolvedUnit u{};
        u.logical_index = g_idx;
        u.level = lvl;
        u.mirrored = ((lvl & 1u) != 0u) && (bidi_mirror_bracket(codepoints[g_idx]) != codepoints[g_idx]);
        p_vis.push_back(u);
        max_level = std::max(max_level, lvl);
        if ((lvl & 1u) != 0u) lowest_odd = std::min(lowest_odd, lvl);
    }

    if (lowest_odd <= max_level) {
        for (int lvl = static_cast<int>(max_level); lvl >= static_cast<int>(lowest_odd); --lvl) {
            std::size_t i = 0;
            while (i < p_vis.size()) {
                if (static_cast<int>(p_vis[i].level) >= lvl) {
                    std::size_t j = i;
                    while (j < p_vis.size() && static_cast<int>(p_vis[j].level) >= lvl)
                        ++j;
                    std::reverse(p_vis.begin() + static_cast<std::ptrdiff_t>(i),
                                 p_vis.begin() + static_cast<std::ptrdiff_t>(j));
                    i = j;
                } else {
                    ++i;
                }
            }
        }
    }

    visual_out.insert(visual_out.end(), p_vis.begin(), p_vis.end());
}

} // namespace

std::vector<BidiResolvedUnit> resolve_bidi(const std::vector<char32_t>& codepoints, int paragraph_level,
                                           std::vector<std::int16_t>* resolved_levels_out) {
    const std::size_t n = codepoints.size();
    std::vector<BidiResolvedUnit> out;
    if (resolved_levels_out != nullptr) resolved_levels_out->assign(n, -1);
    if (n == 0u) return out;
    out.reserve(n);

    std::vector<BidiClass> orig_cls(n);
    for (std::size_t i = 0; i < n; ++i) {
        orig_cls[i] = classify_bidi(codepoints[i]);
    }

    // P1: Split text into paragraphs terminated by B (keeping CRLF pairs together)
    std::size_t p_start = 0u;
    for (std::size_t i = 0; i < n; ++i) {
        if (orig_cls[i] == BidiClass::B) {
            if (codepoints[i] == U'\r' && i + 1u < n && codepoints[i + 1u] == U'\n') {
                ++i;
            }
            resolve_bidi_paragraph(codepoints, orig_cls, p_start, i + 1u, paragraph_level, resolved_levels_out, out);
            p_start = i + 1u;
        }
    }
    if (p_start < n) {
        resolve_bidi_paragraph(codepoints, orig_cls, p_start, n, paragraph_level, resolved_levels_out, out);
    }
    return out;
}

std::string_view localize_string(std::string_view locale, std::string_view key) noexcept {
    if (locale == "ar") {
        if (key == "ui.ok") return "موافق";
        if (key == "ui.new_world") return "عالم جوفي جديد";
        if (key == "ui.pause") return "متوقف مؤقتا";
        if (key == "ui.depth") return "العمق";
        if (key == "archetype.natural_cavern") return "كهف طبيعي";
        if (key == "archetype.ancient_dungeon") return "زنزانة قديمة";
        if (key == "archetype.delver_mine") return "منجم الحفارين";
        if (key == "archetype.crystal_rift") return "صدع بلوري";
        if (key == "archetype.selenite_geode") return "جيود السيلينيت";
        if (key == "archetype.flooded_grotto") return "مغارة مغمورة";
        if (key == "archetype.lava_tube_gallery") return "نفق حمم بركانية";
        if (key == "archetype.abyssal_vent_chamber") return "حجرة فوهة سحيقة";
        if (key == "archetype.subterranean_settlement") return "مستوطنة جوفية";
        return key;
    }
    if (locale == "en-XA") {
        if (key == "ui.ok") return "[!! ÓĶ !!]";
        if (key == "ui.new_world") return "[!! Ñéŵ Śúbtéŕŕáñéáñ Ŵóŕĺd !!]";
        if (key == "ui.pause") return "[!! Þáúśéd !!]";
        if (key == "ui.depth") return "[!! Déþth !!]";
        if (key == "archetype.natural_cavern") return "[!! Ñátúŕáĺ Cáṽéŕñ !!]";
        if (key == "archetype.ancient_dungeon") return "[!! Áñćíéñt Dúñgéóñ !!]";
        if (key == "archetype.delver_mine") return "[!! Déĺṽéŕ Míñé !!]";
        if (key == "archetype.crystal_rift") return "[!! Ćŕýśtáĺ Ŕíft !!]";
        if (key == "archetype.selenite_geode") return "[!! Śéĺéñíté Géódé !!]";
        if (key == "archetype.flooded_grotto") return "[!! Fĺóódéd Gŕóttó !!]";
        if (key == "archetype.lava_tube_gallery") return "[!! Ĺáṽá Túbé Gáĺĺéŕý !!]";
        if (key == "archetype.abyssal_vent_chamber") return "[!! Ábýśśáĺ Véñt Ćhámbéŕ !!]";
        if (key == "archetype.subterranean_settlement") return "[!! Śúbtéŕŕáñéáñ Śéttĺéméñt !!]";
        return key;
    }
    // Default en
    if (key == "ui.ok") return "OK";
    if (key == "ui.new_world") return "New Subterranean World";
    if (key == "ui.pause") return "Paused";
    if (key == "ui.depth") return "Depth";
    if (key == "archetype.natural_cavern") return "Natural Cavern";
    if (key == "archetype.ancient_dungeon") return "Ancient Dungeon";
    if (key == "archetype.delver_mine") return "Delver Mine";
    if (key == "archetype.crystal_rift") return "Crystal Rift";
    if (key == "archetype.selenite_geode") return "Selenite Geode";
    if (key == "archetype.flooded_grotto") return "Flooded Grotto";
    if (key == "archetype.lava_tube_gallery") return "Lava Tube Gallery";
    if (key == "archetype.abyssal_vent_chamber") return "Abyssal Vent Chamber";
    if (key == "archetype.subterranean_settlement") return "Subterranean Settlement";
    return key;
}

GlyphAtlas512::GlyphAtlas512() {
    pixels_.assign(static_cast<std::size_t>(kAtlasSize) * kAtlasSize, 0u);
    for (char32_t c = 32; c <= 126; ++c) {
        (void)ensure_glyph_cached(GlyphKey{c, 0u, false});
    }
}

GlyphAtlas512::AtlasRect GlyphAtlas512::ensure_glyph_cached(GlyphKey key) {
    if (auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }
    const int cols = static_cast<int>(kAtlasSize) / kCellW;
    const int rows = static_cast<int>(kAtlasSize) / kCellH;
    if (next_cell_y_ >= rows) {
        if (auto it = cache_.find(GlyphKey{'?', 0u, false}); it != cache_.end()) return it->second;
        return AtlasRect{};
    }

    const int ox = next_cell_x_ * kCellW;
    const int oy = next_cell_y_ * kCellH;
    rasterize_cell(ox, oy, key);

    ++next_cell_x_;
    if (next_cell_x_ >= cols) {
        next_cell_x_ = 0;
        ++next_cell_y_;
    }

    const float inv = 1.0f / static_cast<float>(kAtlasSize);
    AtlasRect r{static_cast<float>(ox) * inv, static_cast<float>(oy) * inv, static_cast<float>(ox + kCellW) * inv,
                static_cast<float>(oy + kCellH) * inv};
    cache_[key] = r;
    ++dirty_gen_;
    return r;
}

void GlyphAtlas512::rasterize_cell(int ox, int oy, GlyphKey key) {
    auto plot = [&](int lx, int ly, std::uint8_t val = 255u) {
        if (lx < 0 || lx >= kCellW || ly < 0 || ly >= kCellH) return;
        pixels_[static_cast<std::size_t>(oy + ly) * static_cast<std::size_t>(kAtlasSize) +
                static_cast<std::size_t>(ox + lx)] = val;
    };

    // 1. ASCII [0x20..0x7E]: blit 5x7 base glyph into rows 4..10, cols 1..5
    if (!key.lam_alef && key.cp >= 0x20u && key.cp <= 0x7Eu) {
        const auto cols = hud_glyph_cols(static_cast<char>(key.cp));
        for (int cx = 0; cx < 5; ++cx) {
            for (int ry = 0; ry < 7; ++ry) {
                if ((cols[static_cast<std::size_t>(cx)] >> ry) & 1u) {
                    plot(1 + cx, 4 + ry);
                }
            }
        }
        return;
    }

    // 1b. Em dash / En dash (U+2013, U+2014) used in game HUD captions (§15.5)
    if (!key.lam_alef && (key.cp == 0x2013u || key.cp == 0x2014u)) {
        const int x0 = (key.cp == 0x2014u) ? 0 : 1;
        const int x1 = (key.cp == 0x2014u) ? 7 : 6;
        for (int x = x0; x <= x1; ++x)
            plot(x, 7);
        return;
    }

    // 1c. Bespoke Latin-1 symbols & ligatures: Æ/æ, ß, ×, ÷, Œ/œ (§15.5)
    if (!key.lam_alef && (key.cp == 0x00C6u || key.cp == 0x00E6u)) {
        // Æ ligature
        for (int y = 5; y <= 10; ++y) {
            plot(1, y);
            plot(4, y);
        }
        for (int x = 2; x <= 6; ++x)
            plot(x, 4);
        for (int x = 1; x <= 6; ++x)
            plot(x, 7);
        for (int x = 4; x <= 6; ++x)
            plot(x, 10);
        return;
    }
    if (!key.lam_alef && key.cp == 0x00DFu) {
        // Sharp-s (ß)
        for (int y = 5; y <= 10; ++y)
            plot(2, y);
        plot(3, 4);
        plot(4, 4);
        plot(5, 5);
        plot(4, 6);
        plot(3, 7);
        plot(5, 8);
        plot(5, 9);
        plot(4, 10);
        plot(3, 10);
        return;
    }
    if (!key.lam_alef && key.cp == 0x00D7u) {
        // Multiplication sign (×)
        for (int k = 0; k < 5; ++k) {
            plot(1 + k, 5 + k);
            plot(5 - k, 5 + k);
        }
        return;
    }
    if (!key.lam_alef && key.cp == 0x00F7u) {
        // Division sign (÷)
        for (int x = 1; x <= 5; ++x)
            plot(x, 7);
        plot(3, 5);
        plot(3, 9);
        return;
    }

    // 2. Accented Latin (U+00C0..U+017F, U+1E7C..U+1E7D) (§15.5)
    if (!key.lam_alef && ((key.cp >= 0x00C0u && key.cp <= 0x017Fu) || key.cp == 0x1E7Cu || key.cp == 0x1E7Du)) {
        const auto m = decompose_latin_codepoint(key.cp);
        const auto cols = hud_glyph_cols(m.base);
        for (int cx = 0; cx < 5; ++cx) {
            for (int ry = 0; ry < 7; ++ry) {
                if ((cols[static_cast<std::size_t>(cx)] >> ry) & 1u) {
                    plot(1 + cx, 4 + ry);
                }
            }
        }
        if (m.accent == LatinAccentKind::Slash) {
            for (int k = 0; k < 5; ++k)
                plot(1 + k, 9 - k);
            return;
        }
        if (m.accent == LatinAccentKind::Stroke) {
            for (int x = 0; x <= 5; ++x)
                plot(x, 7);
            return;
        }
        if (m.accent == LatinAccentKind::Ring) {
            // Distinct 3-row hollow ring above base glyph (never collides with Circumflex)
            plot(3, 0);
            plot(2, 1);
            plot(4, 1);
            plot(3, 2);
            return;
        }
        std::array<std::uint8_t, 2> dia{0, 0};
        int row_start = 1;
        switch (m.accent) {
        case LatinAccentKind::Acute:
            dia = {0x04, 0x02};
            break;
        case LatinAccentKind::DoubleAcute:
            dia = {0x14, 0x0A};
            break;
        case LatinAccentKind::Grave:
            dia = {0x02, 0x04};
            break;
        case LatinAccentKind::Circumflex:
            dia = {0x04, 0x0A};
            break;
        case LatinAccentKind::Caron:
        case LatinAccentKind::Breve:
            dia = {0x0A, 0x04};
            break;
        case LatinAccentKind::Diaeresis:
            dia = {0x0A, 0x00};
            break;
        case LatinAccentKind::DotAbove:
            dia = {0x04, 0x00};
            break;
        case LatinAccentKind::Macron:
            dia = {0x0E, 0x00};
            break;
        case LatinAccentKind::Tilde:
            dia = {0x05, 0x0A};
            break;
        case LatinAccentKind::Cedilla:
            dia = {0x04, 0x0C};
            row_start = 11;
            break;
        case LatinAccentKind::Ogonek:
            dia = {0x08, 0x18};
            row_start = 11;
            break;
        default:
            break;
        }
        for (int dr = 0; dr < 2; ++dr) {
            for (int bit = 0; bit < 5; ++bit) {
                if ((dia[static_cast<std::size_t>(dr)] >> bit) & 1u) {
                    plot(1 + bit, row_start + dr);
                }
            }
        }
        return;
    }

    // 2b. Arabic-Indic digits (U+0660..U+0669)
    if (!key.lam_alef && key.cp >= 0x0660u && key.cp <= 0x0669u) {
        const auto cols = hud_glyph_cols(static_cast<char>('0' + (key.cp - 0x0660u)));
        for (int cx = 0; cx < 5; ++cx) {
            for (int ry = 0; ry < 7; ++ry) {
                if ((cols[static_cast<std::size_t>(cx)] >> ry) & 1u) plot(1 + cx, 4 + ry);
            }
        }
        return;
    }

    // 3. Arabic Lam-Alef Mandatory Ligatures (لا / لأ / لإ / لآ) & Contextual Stroke-Grid Rasterizer (§15.5)
    const bool joins_prev = (key.form == 1u || key.form == 3u);
    const bool joins_next = (key.form == 2u || key.form == 3u);

    if (key.lam_alef) {
        // Crossed diagonal Lam-Alef base glyph
        for (int y = 2; y <= 8; ++y) {
            plot(5 - (y - 2) / 2, y);
            plot(2 + (y - 2) / 2, y);
        }
        for (int x = 2; x <= 6; ++x)
            plot(x, 8);
        // Distinct variant diacritics: key.cp carries second codepoint (0x0622/0x0623/0x0625/0x0627)
        if (key.cp == 0x0622u) {
            // Madda above (لآ)
            plot(2, 0);
            plot(3, 0);
            plot(4, 1);
            plot(5, 1);
        } else if (key.cp == 0x0623u) {
            // Hamza above (لأ)
            plot(3, 0);
            plot(4, 0);
            plot(3, 1);
        } else if (key.cp == 0x0625u) {
            // Hamza below (لإ)
            plot(3, 10);
            plot(4, 10);
            plot(3, 11);
        }
        if (joins_prev) {
            plot(6, 8);
            plot(7, 8);
        }
        return;
    }

    if (is_arabic_letter(key.cp)) {
        auto draw_dots = [&](int pattern) {
            if (pattern == 1) {
                plot(3, 3);
            } else if (pattern == 2) {
                plot(2, 3);
                plot(4, 3);
            } else if (pattern == 3) {
                plot(2, 3);
                plot(4, 3);
                plot(3, 2);
            } else if (pattern == -1) {
                plot(3, 10);
            } else if (pattern == -2) {
                plot(2, 10);
                plot(4, 10);
            }
        };
        auto draw_hamza_above = [&]() {
            plot(3, 1);
            plot(4, 1);
            plot(2, 2);
            plot(3, 3);
        };

        switch (key.cp) {
        case 0x0621: // Standalone Hamza (ء)
            plot(3, 5);
            plot(4, 5);
            plot(2, 6);
            plot(3, 7);
            plot(4, 7);
            plot(2, 8);
            break;
        case 0x0622:
        case 0x0623:
        case 0x0625:
        case 0x0627: // Alef forms
            for (int y = 2; y <= 8; ++y)
                plot(4, y);
            if (key.cp == 0x0622) {
                plot(2, 0);
                plot(3, 0);
                plot(4, 1);
                plot(5, 1);
            } else if (key.cp == 0x0623) {
                plot(3, 0);
                plot(4, 0);
                plot(3, 1);
            } else if (key.cp == 0x0625) {
                plot(3, 10);
                plot(4, 10);
                plot(3, 11);
            }
            break;
        case 0x0628:
        case 0x062A:
        case 0x062B:
        case 0x0646:
        case 0x064A:
        case 0x0626: // Beh/Teh/Theh/Noon/Yeh/Yeh-with-Hamza
            for (int x = 2; x <= 5; ++x)
                plot(x, 8);
            plot(5, 6);
            plot(5, 7);
            if (!joins_next) {
                plot(2, 6);
                plot(2, 7);
            }
            if (key.cp == 0x0628)
                draw_dots(-1);
            else if (key.cp == 0x062A)
                draw_dots(2);
            else if (key.cp == 0x062B)
                draw_dots(3);
            else if (key.cp == 0x0646)
                draw_dots(1);
            else if (key.cp == 0x064A)
                draw_dots(-2);
            else if (key.cp == 0x0626)
                draw_hamza_above();
            break;
        case 0x062C:
        case 0x062D:
        case 0x062E: // Jeem/Hah/Khah (dot inside open belly for isolated/final Jeem so Jeem != Hah)
            for (int x = 2; x <= 5; ++x)
                plot(x, 5);
            plot(4, 6);
            plot(3, 7);
            plot(2, 8);
            if (!joins_next) {
                plot(2, 9);
                plot(3, 10);
                plot(4, 10);
                plot(5, 9);
            }
            if (key.cp == 0x062C) {
                if (!joins_next) {
                    plot(4, 8); // Distinct dot nestled inside the Jeem bowl (distinct from Hah)
                } else {
                    draw_dots(-1);
                }
            } else if (key.cp == 0x062E) {
                draw_dots(1);
            }
            break;
        case 0x062F:
        case 0x0630: // Dal/Thal (upright corner sitting on baseline — distinct from Reh/Zain)
            plot(4, 5);
            plot(5, 6);
            plot(5, 7);
            plot(4, 8);
            plot(3, 8);
            plot(2, 8);
            if (key.cp == 0x0630) draw_dots(1);
            break;
        case 0x0631:
        case 0x0632: // Reh/Zain (descending curved tail below baseline — distinct from Dal/Thal)
            plot(5, 6);
            plot(5, 7);
            plot(4, 8);
            plot(3, 9);
            plot(2, 10);
            plot(1, 10);
            if (key.cp == 0x0632) draw_dots(1);
            break;
        case 0x0633:
        case 0x0634: // Seen/Sheen 3-tooth comb + descending tail bowl on isolated/final
            for (int x = 2; x <= 6; ++x)
                plot(x, 8);
            plot(6, 6);
            plot(6, 7);
            plot(4, 6);
            plot(4, 7);
            plot(2, 6);
            plot(2, 7);
            if (!joins_next) {
                plot(1, 8);
                plot(1, 9);
                plot(2, 10);
                plot(3, 10);
                plot(4, 9);
            }
            if (key.cp == 0x0634) draw_dots(3);
            break;
        case 0x0635:
        case 0x0636:
        case 0x0637:
        case 0x0638: // Sad/Dad/Tah/Zah oval loop
            for (int x = 2; x <= 5; ++x) {
                plot(x, 5);
                plot(x, 8);
            }
            plot(2, 6);
            plot(2, 7);
            plot(5, 6);
            plot(5, 7);
            if (key.cp == 0x0637 || key.cp == 0x0638) {
                for (int y = 2; y <= 5; ++y)
                    plot(3, y);
            }
            if (key.cp == 0x0636 || key.cp == 0x0638) draw_dots(1);
            break;
        case 0x0639:
        case 0x063A: // Ain/Ghain
            plot(4, 4);
            plot(3, 4);
            plot(2, 5);
            plot(3, 6);
            plot(4, 7);
            plot(3, 8);
            if (!joins_next) {
                plot(2, 9);
                plot(3, 10);
                plot(4, 10);
            }
            if (key.cp == 0x063A) draw_dots(1);
            break;
        case 0x0641:
        case 0x0642: // Feh/Qaf
            plot(3, 4);
            plot(4, 4);
            plot(3, 5);
            plot(4, 5);
            plot(4, 6);
            plot(4, 7);
            for (int x = 2; x <= 5; ++x)
                plot(x, 8);
            draw_dots(key.cp == 0x0641 ? 1 : 2);
            break;
        case 0x0643: // Kaf
            for (int y = 2; y <= 8; ++y)
                plot(5, y);
            for (int x = 2; x <= 5; ++x)
                plot(x, 8);
            plot(3, 5);
            plot(4, 6);
            break;
        case 0x0644: // Lam
            for (int y = 1; y <= 8; ++y)
                plot(5, y);
            for (int x = 2; x <= 5; ++x)
                plot(x, 8);
            if (!joins_next) {
                plot(2, 7);
            }
            break;
        case 0x0645: // Meem
            plot(3, 6);
            plot(4, 6);
            plot(3, 7);
            plot(5, 7);
            plot(3, 8);
            plot(4, 8);
            if (!joins_next) {
                plot(2, 9);
                plot(2, 10);
            }
            break;
        case 0x0647:
        case 0x0629: // Heh/TehMarbuta
            plot(3, 5);
            plot(4, 5);
            plot(2, 6);
            plot(5, 6);
            plot(2, 7);
            plot(5, 7);
            plot(3, 8);
            plot(4, 8);
            if (key.cp == 0x0629) draw_dots(2);
            break;
        case 0x0648:
        case 0x0624: // Waw / Waw-with-Hamza
            plot(4, 5);
            plot(5, 5);
            plot(4, 6);
            plot(5, 6);
            plot(5, 7);
            plot(4, 8);
            plot(3, 9);
            plot(2, 10);
            if (key.cp == 0x0624) draw_hamza_above();
            break;
        case 0x0649: // Alef Maksura (ى) — dotless sweeping Yeh bowl
            plot(5, 6);
            plot(4, 7);
            plot(3, 8);
            plot(2, 9);
            plot(2, 10);
            plot(3, 10);
            plot(4, 10);
            plot(5, 9);
            break;
        case 0x0640: // Tatweel baseline connector
            for (int x = 0; x < 8; ++x)
                plot(x, 8);
            break;
        default:
            plot(3, 5);
            plot(4, 5);
            plot(2, 6);
            plot(3, 7);
            plot(4, 7);
            break;
        }

        if (joins_prev) {
            plot(5, 8);
            plot(6, 8);
            plot(7, 8);
        }
        if (joins_next) {
            plot(0, 8);
            plot(1, 8);
            plot(2, 8);
        }
        return;
    }

    // Fallback box
    for (int x = 2; x <= 5; ++x) {
        plot(x, 4);
        plot(x, 10);
    }
    for (int y = 4; y <= 10; ++y) {
        plot(2, y);
        plot(5, y);
    }
}

std::vector<ShapedGlyph> GlyphAtlas512::shape_and_layout_utf8(std::string_view utf8_text, int paragraph_level) {
    // Fast path: printable ASCII in LTR paragraph requires no Arabic shaping or UAX #9 Bidi reordering.
    if (paragraph_level <= 0) {
        bool all_ascii = true;
        for (char ch : utf8_text) {
            const auto b = static_cast<unsigned char>(ch);
            if (b < 0x20u || b > 0x7Eu) {
                all_ascii = false;
                break;
            }
        }
        if (all_ascii) {
            std::vector<ShapedGlyph> out;
            out.reserve(utf8_text.size());
            for (char ch : utf8_text) {
                const auto cp = static_cast<char32_t>(static_cast<unsigned char>(ch));
                const auto rect =
                    ensure_glyph_cached(GlyphKey{cp, static_cast<std::uint8_t>(ArabicJoinForm::Isolated), false});
                ShapedGlyph sg{};
                sg.codepoint = cp;
                sg.arabic_form = ArabicJoinForm::Isolated;
                sg.is_lam_alef = false;
                sg.rtl = false;
                sg.u0 = rect.u0;
                sg.v0 = rect.v0;
                sg.u1 = rect.u1;
                sg.v1 = rect.v1;
                sg.advance_px = (cp == U' ') ? 6 : 8;
                out.push_back(sg);
            }
            return out;
        }
    }

    // 1. Decode UTF-8 into codepoints
    std::vector<char32_t> cps;
    std::size_t idx = 0;
    char32_t cp = 0;
    while (idx < utf8_text.size()) {
        if (!utf8_decode_next(utf8_text, idx, cp)) {
            cp = 0x3Fu;
            ++idx;
        }
        cps.push_back(cp);
    }

    // 2. Apply mandatory Arabic Lam + Alef ligature and contextual joining in logical order (§15.5)
    struct LogicalUnit {
        char32_t cp{};
        char32_t glyph_cp{};
        ArabicJoinForm form{ArabicJoinForm::Isolated};
        bool is_lam_alef{false};
    };

    std::vector<LogicalUnit> units;
    units.reserve(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const char32_t cur = cps[i];
        if (cur == 0x0644u && i + 1 < cps.size() && is_alef_ligature_second(cps[i + 1])) {
            LogicalUnit u{};
            u.cp = 0x0644u;
            u.glyph_cp = cps[i + 1]; // Preserve Alef variant (لا/لأ/لإ/لآ) for rasterization
            u.is_lam_alef = true;
            const bool jp = (!units.empty() && arabic_join_class(units.back().cp) == JoinClass::DualJoining &&
                             !units.back().is_lam_alef);
            u.form = jp ? ArabicJoinForm::Final : ArabicJoinForm::Isolated;
            units.push_back(u);
            ++i;
            continue;
        }
        LogicalUnit u{};
        u.cp = cur;
        u.glyph_cp = cur;
        units.push_back(u);
    }

    for (std::size_t i = 0; i < units.size(); ++i) {
        if (units[i].is_lam_alef || !is_arabic_letter(units[i].cp)) continue;
        const JoinClass self_jc = arabic_join_class(units[i].cp);
        const bool prev_dual =
            (i > 0 && !units[i - 1].is_lam_alef && arabic_join_class(units[i - 1].cp) == JoinClass::DualJoining);
        const bool next_joins =
            (i + 1 < units.size() &&
             (units[i + 1].is_lam_alef || arabic_join_class(units[i + 1].cp) == JoinClass::RightJoining ||
              arabic_join_class(units[i + 1].cp) == JoinClass::DualJoining));

        const bool jp = prev_dual && (self_jc == JoinClass::RightJoining || self_jc == JoinClass::DualJoining);
        const bool jn = (self_jc == JoinClass::DualJoining) && next_joins;
        if (jp && jn)
            units[i].form = ArabicJoinForm::Medial;
        else if (jp && !jn)
            units[i].form = ArabicJoinForm::Final;
        else if (!jp && jn)
            units[i].form = ArabicJoinForm::Initial;
        else
            units[i].form = ArabicJoinForm::Isolated;
    }

    // 3. Resolve visual order via UAX #9 Bidirectional Algorithm (P2/P3, W1-W7, N0-N2, I1-I2, L1, L2, L4)
    std::vector<char32_t> unit_cps;
    unit_cps.reserve(units.size());
    for (const auto& u : units)
        unit_cps.push_back(u.cp);
    const auto resolved = resolve_bidi(unit_cps, paragraph_level);

    // 4. Pack glyphs into 512x512 R8_UNORM atlas and emit ShapedGlyphs in visual order (skipping invisible Bidi
    // controls)
    std::vector<ShapedGlyph> out;
    out.reserve(resolved.size());
    for (const auto& ru : resolved) {
        const auto& u = units[ru.logical_index];
        if (!u.is_lam_alef && is_invisible_bidi_control(u.cp)) continue;
        const char32_t vis_cp = ru.mirrored ? bidi_mirror_bracket(u.cp) : u.cp;
        const char32_t vis_glyph_cp = u.is_lam_alef ? u.glyph_cp : vis_cp;
        const auto rect = ensure_glyph_cached(GlyphKey{vis_glyph_cp, static_cast<std::uint8_t>(u.form), u.is_lam_alef});
        ShapedGlyph sg{};
        sg.codepoint = vis_cp;
        sg.arabic_form = u.form;
        sg.is_lam_alef = u.is_lam_alef;
        sg.rtl = ((ru.level & 1u) != 0u);
        sg.u0 = rect.u0;
        sg.v0 = rect.v0;
        sg.u1 = rect.u1;
        sg.v1 = rect.v1;
        sg.advance_px = (vis_cp == U' ') ? 6 : 8;
        out.push_back(sg);
    }
    return out;
}

} // namespace islwe::text
