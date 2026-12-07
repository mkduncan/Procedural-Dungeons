#include "islwe/text/text_shaper.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace islwe::text {

namespace {

// Complete 64-entry Unicode Latin-1 Supplement (U+00C0..U+00FF) decomposition table (§14.5)
inline constexpr std::array<LatinDecomposition, 64> kLatin1Table = {{
    {'A', LatinAccentKind::Grave},      {'A', LatinAccentKind::Acute},      {'A', LatinAccentKind::Circumflex}, {'A', LatinAccentKind::Tilde},      // U+00C0..U+00C3
    {'A', LatinAccentKind::Diaeresis},  {'A', LatinAccentKind::Ring},       {'A', LatinAccentKind::None},       {'C', LatinAccentKind::Cedilla},    // U+00C4..U+00C7 (C6=Æ)
    {'E', LatinAccentKind::Grave},      {'E', LatinAccentKind::Acute},      {'E', LatinAccentKind::Circumflex}, {'E', LatinAccentKind::Diaeresis},  // U+00C8..U+00CB
    {'I', LatinAccentKind::Grave},      {'I', LatinAccentKind::Acute},      {'I', LatinAccentKind::Circumflex}, {'I', LatinAccentKind::Diaeresis},  // U+00CC..U+00CF
    {'D', LatinAccentKind::Stroke},     {'N', LatinAccentKind::Tilde},      {'O', LatinAccentKind::Grave},      {'O', LatinAccentKind::Acute},      // U+00D0..U+00D3 (D0=Ð)
    {'O', LatinAccentKind::Circumflex}, {'O', LatinAccentKind::Tilde},      {'O', LatinAccentKind::Diaeresis},  {'X', LatinAccentKind::None},       // U+00D4..U+00D7 (D7=×)
    {'O', LatinAccentKind::Slash},      {'U', LatinAccentKind::Grave},      {'U', LatinAccentKind::Acute},      {'U', LatinAccentKind::Circumflex}, // U+00D8..U+00DB (D8=Ø)
    {'U', LatinAccentKind::Diaeresis},  {'Y', LatinAccentKind::Acute},      {'P', LatinAccentKind::None},       {'S', LatinAccentKind::None},       // U+00DC..U+00DF (DE=Þ, DF=ß)
    {'A', LatinAccentKind::Grave},      {'A', LatinAccentKind::Acute},      {'A', LatinAccentKind::Circumflex}, {'A', LatinAccentKind::Tilde},      // U+00E0..U+00E3
    {'A', LatinAccentKind::Diaeresis},  {'A', LatinAccentKind::Ring},       {'A', LatinAccentKind::None},       {'C', LatinAccentKind::Cedilla},    // U+00E4..U+00E7 (E6=æ)
    {'E', LatinAccentKind::Grave},      {'E', LatinAccentKind::Acute},      {'E', LatinAccentKind::Circumflex}, {'E', LatinAccentKind::Diaeresis},  // U+00E8..U+00EB
    {'I', LatinAccentKind::Grave},      {'I', LatinAccentKind::Acute},      {'I', LatinAccentKind::Circumflex}, {'I', LatinAccentKind::Diaeresis},  // U+00EC..U+00EF
    {'D', LatinAccentKind::Stroke},     {'N', LatinAccentKind::Tilde},      {'O', LatinAccentKind::Grave},      {'O', LatinAccentKind::Acute},      // U+00F0..U+00F3 (F0=ð)
    {'O', LatinAccentKind::Circumflex}, {'O', LatinAccentKind::Tilde},      {'O', LatinAccentKind::Diaeresis},  {'/', LatinAccentKind::None},       // U+00F4..U+00F7 (F7=÷)
    {'O', LatinAccentKind::Slash},      {'U', LatinAccentKind::Grave},      {'U', LatinAccentKind::Acute},      {'U', LatinAccentKind::Circumflex}, // U+00F8..U+00FB (F8=ø)
    {'U', LatinAccentKind::Diaeresis},  {'Y', LatinAccentKind::Acute},      {'P', LatinAccentKind::None},       {'Y', LatinAccentKind::Diaeresis},  // U+00FC..U+00FF (FE=þ, FF=ÿ)
}};

// Complete 128-entry Unicode Latin Extended-A (U+0100..U+017F) explicit table (zero hash fallback, §14.5)
inline constexpr std::array<LatinDecomposition, 128> kLatinExtATable = {{
    {'A', LatinAccentKind::Macron},      {'A', LatinAccentKind::Macron},      {'A', LatinAccentKind::Breve},       {'A', LatinAccentKind::Breve},       // U+0100..U+0103
    {'A', LatinAccentKind::Ogonek},      {'A', LatinAccentKind::Ogonek},      {'C', LatinAccentKind::Acute},       {'C', LatinAccentKind::Acute},       // U+0104..U+0107
    {'C', LatinAccentKind::Circumflex},  {'C', LatinAccentKind::Circumflex},  {'C', LatinAccentKind::DotAbove},    {'C', LatinAccentKind::DotAbove},    // U+0108..U+010B
    {'C', LatinAccentKind::Caron},       {'C', LatinAccentKind::Caron},       {'D', LatinAccentKind::Caron},       {'D', LatinAccentKind::Caron},       // U+010C..U+010F
    {'D', LatinAccentKind::Stroke},      {'D', LatinAccentKind::Stroke},      {'E', LatinAccentKind::Macron},      {'E', LatinAccentKind::Macron},      // U+0110..U+0113
    {'E', LatinAccentKind::Breve},       {'E', LatinAccentKind::Breve},       {'E', LatinAccentKind::DotAbove},    {'E', LatinAccentKind::DotAbove},    // U+0114..U+0117
    {'E', LatinAccentKind::Ogonek},      {'E', LatinAccentKind::Ogonek},      {'E', LatinAccentKind::Caron},       {'E', LatinAccentKind::Caron},       // U+0118..U+011B
    {'G', LatinAccentKind::Circumflex},  {'G', LatinAccentKind::Circumflex},  {'G', LatinAccentKind::Breve},       {'G', LatinAccentKind::Breve},       // U+011C..U+011F
    {'G', LatinAccentKind::DotAbove},    {'G', LatinAccentKind::DotAbove},    {'G', LatinAccentKind::Cedilla},     {'G', LatinAccentKind::Cedilla},     // U+0120..U+0123
    {'H', LatinAccentKind::Circumflex},  {'H', LatinAccentKind::Circumflex},  {'H', LatinAccentKind::Stroke},      {'H', LatinAccentKind::Stroke},      // U+0124..U+0127
    {'I', LatinAccentKind::Tilde},       {'I', LatinAccentKind::Tilde},       {'I', LatinAccentKind::Macron},      {'I', LatinAccentKind::Macron},      // U+0128..U+012B
    {'I', LatinAccentKind::Breve},       {'I', LatinAccentKind::Breve},       {'I', LatinAccentKind::Ogonek},      {'I', LatinAccentKind::Ogonek},      // U+012C..U+012F
    {'I', LatinAccentKind::DotAbove},    {'I', LatinAccentKind::None},        {'I', LatinAccentKind::None},        {'I', LatinAccentKind::None},        // U+0130..U+0133
    {'J', LatinAccentKind::Circumflex},  {'J', LatinAccentKind::Circumflex},  {'K', LatinAccentKind::Cedilla},     {'K', LatinAccentKind::Cedilla},     // U+0134..U+0137
    {'K', LatinAccentKind::None},        {'L', LatinAccentKind::Acute},       {'L', LatinAccentKind::Acute},       {'L', LatinAccentKind::Cedilla},     // U+0138..U+013B
    {'L', LatinAccentKind::Cedilla},     {'L', LatinAccentKind::Caron},       {'L', LatinAccentKind::Caron},       {'L', LatinAccentKind::DotAbove},    // U+013C..U+013F
    {'L', LatinAccentKind::DotAbove},    {'L', LatinAccentKind::Stroke},      {'L', LatinAccentKind::Stroke},      {'N', LatinAccentKind::Acute},       // U+0140..U+0143
    {'N', LatinAccentKind::Acute},       {'N', LatinAccentKind::Cedilla},     {'N', LatinAccentKind::Cedilla},     {'N', LatinAccentKind::Caron},       // U+0144..U+0147
    {'N', LatinAccentKind::Caron},       {'N', LatinAccentKind::Acute},       {'N', LatinAccentKind::None},        {'N', LatinAccentKind::None},        // U+0148..U+014B
    {'O', LatinAccentKind::Macron},      {'O', LatinAccentKind::Macron},      {'O', LatinAccentKind::Breve},       {'O', LatinAccentKind::Breve},       // U+014C..U+014F
    {'O', LatinAccentKind::DoubleAcute}, {'O', LatinAccentKind::DoubleAcute}, {'O', LatinAccentKind::None},        {'O', LatinAccentKind::None},        // U+0150..U+0153
    {'R', LatinAccentKind::Acute},       {'R', LatinAccentKind::Acute},       {'R', LatinAccentKind::Cedilla},     {'R', LatinAccentKind::Cedilla},     // U+0154..U+0157
    {'R', LatinAccentKind::Caron},       {'R', LatinAccentKind::Caron},       {'S', LatinAccentKind::Acute},       {'S', LatinAccentKind::Acute},       // U+0158..U+015B
    {'S', LatinAccentKind::Circumflex},  {'S', LatinAccentKind::Circumflex},  {'S', LatinAccentKind::Cedilla},     {'S', LatinAccentKind::Cedilla},     // U+015C..U+015F
    {'S', LatinAccentKind::Caron},       {'S', LatinAccentKind::Caron},       {'T', LatinAccentKind::Cedilla},     {'T', LatinAccentKind::Cedilla},     // U+0160..U+0163
    {'T', LatinAccentKind::Caron},       {'T', LatinAccentKind::Caron},       {'T', LatinAccentKind::Stroke},      {'T', LatinAccentKind::Stroke},      // U+0164..U+0167
    {'U', LatinAccentKind::Tilde},       {'U', LatinAccentKind::Tilde},       {'U', LatinAccentKind::Macron},      {'U', LatinAccentKind::Macron},      // U+0168..U+016B
    {'U', LatinAccentKind::Breve},       {'U', LatinAccentKind::Breve},       {'U', LatinAccentKind::Ring},        {'U', LatinAccentKind::Ring},        // U+016C..U+016F
    {'U', LatinAccentKind::DoubleAcute}, {'U', LatinAccentKind::DoubleAcute}, {'U', LatinAccentKind::Ogonek},      {'U', LatinAccentKind::Ogonek},      // U+0170..U+0173
    {'W', LatinAccentKind::Circumflex},  {'W', LatinAccentKind::Circumflex},  {'Y', LatinAccentKind::Circumflex},  {'Y', LatinAccentKind::Circumflex},  // U+0174..U+0177
    {'Y', LatinAccentKind::Diaeresis},   {'Z', LatinAccentKind::Acute},       {'Z', LatinAccentKind::Acute},       {'Z', LatinAccentKind::DotAbove},    // U+0178..U+017B
    {'Z', LatinAccentKind::DotAbove},    {'Z', LatinAccentKind::Caron},       {'Z', LatinAccentKind::Caron},       {'S', LatinAccentKind::None},        // U+017C..U+017F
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
    default:
        return false;
    }
}

bool is_close_bracket(char32_t cp) noexcept {
    return cp == U')' || cp == U']' || cp == U'}';
}

bool is_ni(BidiClass c) noexcept {
    return c == BidiClass::B || c == BidiClass::S || c == BidiClass::WS || c == BidiClass::ON;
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
    if (cp == U'\n' || cp == U'\r' || cp == 0x0085u || cp == 0x2029u) return BidiClass::B;
    if (cp == U'\t') return BidiClass::S;
    if (cp == U' ' || cp == 0x000Cu || cp == 0x2000u) return BidiClass::WS;
    if (cp >= U'0' && cp <= U'9') return BidiClass::EN;
    if (cp == U'+' || cp == U'-') return BidiClass::ES;
    if (cp == U'%' || cp == U'$' || cp == U'#' || cp == 0x00A3u || cp == 0x00A5u || cp == 0x20ACu) return BidiClass::ET;
    if (cp == U',' || cp == U'.' || cp == U':' || cp == U'/') return BidiClass::CS;
    if ((cp >= 0x0660u && cp <= 0x0669u) || (cp >= 0x06F0u && cp <= 0x06F9u)) return BidiClass::AN;
    if ((cp >= 0x064Bu && cp <= 0x065Fu) || cp == 0x0670u || (cp >= 0x0300u && cp <= 0x036Fu)) return BidiClass::NSM;
    if ((cp >= 0x0600u && cp <= 0x06FFu) || (cp >= 0x0750u && cp <= 0x077Fu) || (cp >= 0xFB50u && cp <= 0xFDFFu) ||
        (cp >= 0xFE70u && cp <= 0xFEFFu)) {
        return BidiClass::AL;
    }
    if (cp >= 0x0590u && cp <= 0x05FFu) return BidiClass::R;
    if ((cp >= U'A' && cp <= U'Z') || (cp >= U'a' && cp <= U'z') ||
        (cp >= 0x00C0u && cp <= 0x024Fu && cp != 0x00D7u && cp != 0x00F7u) || (cp >= 0x1E00u && cp <= 0x1EFFu)) {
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
    default:
        return cp;
    }
}

std::vector<BidiResolvedUnit> resolve_bidi(const std::vector<char32_t>& codepoints, int paragraph_level) {
    const std::size_t n = codepoints.size();
    std::vector<BidiResolvedUnit> out(n);
    if (n == 0u) return out;

    std::vector<BidiClass> orig_cls(n);
    std::vector<BidiClass> cls(n);
    for (std::size_t i = 0; i < n; ++i) {
        orig_cls[i] = classify_bidi(codepoints[i]);
        cls[i] = orig_cls[i];
    }

    // P2 / P3: Determine paragraph embedding level (0=LTR, 1=RTL)
    std::uint8_t base_level = 0u;
    if (paragraph_level == 0 || paragraph_level == 1) {
        base_level = static_cast<std::uint8_t>(paragraph_level);
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            if (cls[i] == BidiClass::L) {
                base_level = 0u;
                break;
            }
            if (cls[i] == BidiClass::R || cls[i] == BidiClass::AL) {
                base_level = 1u;
                break;
            }
        }
    }
    const BidiClass sos = (base_level & 1u) ? BidiClass::R : BidiClass::L;
    const BidiClass eos = sos;

    // W1: Nonspacing marks inherit previous character type (or sos)
    for (std::size_t i = 0; i < n; ++i) {
        if (cls[i] == BidiClass::NSM) {
            cls[i] = (i == 0u) ? sos : cls[i - 1u];
        }
    }

    // W2: EN becomes AN if preceding strong type (L, R, AL) is AL
    {
        BidiClass last_strong = sos;
        for (std::size_t i = 0; i < n; ++i) {
            if (cls[i] == BidiClass::L || cls[i] == BidiClass::R || cls[i] == BidiClass::AL) {
                last_strong = cls[i];
            } else if (cls[i] == BidiClass::EN && last_strong == BidiClass::AL) {
                cls[i] = BidiClass::AN;
            }
        }
    }

    // W3: Change all AL to R
    for (std::size_t i = 0; i < n; ++i) {
        if (cls[i] == BidiClass::AL) cls[i] = BidiClass::R;
    }

    // W4: Single ES between EN and EN -> EN; single CS between two of same number type (EN/AN) -> that type
    for (std::size_t i = 1; i + 1u < n; ++i) {
        if (cls[i] == BidiClass::ES && cls[i - 1u] == BidiClass::EN && cls[i + 1u] == BidiClass::EN) {
            cls[i] = BidiClass::EN;
        } else if (cls[i] == BidiClass::CS) {
            if (cls[i - 1u] == BidiClass::EN && cls[i + 1u] == BidiClass::EN) {
                cls[i] = BidiClass::EN;
            } else if (cls[i - 1u] == BidiClass::AN && cls[i + 1u] == BidiClass::AN) {
                cls[i] = BidiClass::AN;
            }
        }
    }

    // W5: Sequence of ET adjacent to EN changes to EN
    for (std::size_t i = 0; i < n;) {
        if (cls[i] != BidiClass::ET) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < n && cls[j] == BidiClass::ET)
            ++j;
        const bool adj_en = (i > 0u && cls[i - 1u] == BidiClass::EN) || (j < n && cls[j] == BidiClass::EN);
        if (adj_en) {
            for (std::size_t k = i; k < j; ++k)
                cls[k] = BidiClass::EN;
        }
        i = j;
    }

    // W6: Remaining ES, ET, CS become ON
    for (std::size_t i = 0; i < n; ++i) {
        if (cls[i] == BidiClass::ES || cls[i] == BidiClass::ET || cls[i] == BidiClass::CS) {
            cls[i] = BidiClass::ON;
        }
    }

    // W7: EN changes to L if preceding strong type (L or R) is L (or sos == L)
    {
        BidiClass last_strong = sos;
        for (std::size_t i = 0; i < n; ++i) {
            if (cls[i] == BidiClass::L || cls[i] == BidiClass::R) {
                last_strong = cls[i];
            } else if (cls[i] == BidiClass::EN && last_strong == BidiClass::L) {
                cls[i] = BidiClass::L;
            }
        }
    }

    // N0: Paired Bracket Resolution (BD16 + N0)
    {
        struct StackEntry {
            std::size_t idx;
            char32_t expected_close;
        };
        std::vector<StackEntry> stack;
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        for (std::size_t i = 0; i < n; ++i) {
            if (cls[i] != BidiClass::ON) continue;
            char32_t close_cp = 0;
            if (is_open_bracket(codepoints[i], close_cp)) {
                if (stack.size() < 63u) stack.push_back({i, close_cp});
            } else if (is_close_bracket(codepoints[i])) {
                for (std::size_t s = stack.size(); s > 0u; --s) {
                    if (stack[s - 1u].expected_close == codepoints[i]) {
                        pairs.push_back({stack[s - 1u].idx, i});
                        stack.resize(s - 1u);
                        break;
                    }
                }
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](auto a, auto b) { return a.first < b.first; });
        const BidiClass embed_dir = sos;
        const BidiClass opp_dir = (embed_dir == BidiClass::L) ? BidiClass::R : BidiClass::L;
        for (const auto& [o, c] : pairs) {
            bool found_embed = false;
            bool found_opp = false;
            for (std::size_t k = o + 1u; k < c; ++k) {
                const BidiClass st =
                    (cls[k] == BidiClass::EN || cls[k] == BidiClass::AN) ? BidiClass::R : cls[k];
                if (st == embed_dir) {
                    found_embed = true;
                    break;
                }
                if (st == opp_dir) found_opp = true;
            }
            if (found_embed) {
                cls[o] = embed_dir;
                cls[c] = embed_dir;
            } else if (found_opp) {
                BidiClass ctx = sos;
                for (std::size_t k = o; k > 0u; --k) {
                    const BidiClass st = (cls[k - 1u] == BidiClass::EN || cls[k - 1u] == BidiClass::AN) ? BidiClass::R
                                                                                                       : cls[k - 1u];
                    if (st == BidiClass::L || st == BidiClass::R) {
                        ctx = st;
                        break;
                    }
                }
                const BidiClass chosen = (ctx == opp_dir) ? opp_dir : embed_dir;
                cls[o] = chosen;
                cls[c] = chosen;
            }
        }
    }

    // N1 & N2: Neutral and Isolate formatting resolution
    for (std::size_t i = 0; i < n;) {
        if (!is_ni(cls[i])) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < n && is_ni(cls[j]))
            ++j;
        auto strong_of = [&](BidiClass b) noexcept -> BidiClass {
            return (b == BidiClass::EN || b == BidiClass::AN) ? BidiClass::R : b;
        };
        const BidiClass left_s = (i == 0u) ? sos : strong_of(cls[i - 1u]);
        const BidiClass right_s = (j >= n) ? eos : strong_of(cls[j]);
        const BidiClass resolved = (left_s == right_s && (left_s == BidiClass::L || left_s == BidiClass::R)) ? left_s : sos;
        for (std::size_t k = i; k < j; ++k)
            cls[k] = resolved;
        i = j;
    }

    // I1 & I2: Implicit levels
    std::vector<std::uint8_t> levels(n, base_level);
    for (std::size_t i = 0; i < n; ++i) {
        if ((base_level & 1u) == 0u) {
            if (cls[i] == BidiClass::R)
                levels[i] = static_cast<std::uint8_t>(base_level + 1u);
            else if (cls[i] == BidiClass::AN || cls[i] == BidiClass::EN)
                levels[i] = static_cast<std::uint8_t>(base_level + 2u);
        } else {
            if (cls[i] == BidiClass::L || cls[i] == BidiClass::EN || cls[i] == BidiClass::AN)
                levels[i] = static_cast<std::uint8_t>(base_level + 1u);
        }
    }

    // L1: Reset trailing whitespace / segment/paragraph separators at end of line to paragraph level
    for (std::size_t i = n; i > 0u; --i) {
        const BidiClass oc = orig_cls[i - 1u];
        if (oc == BidiClass::WS || oc == BidiClass::S || oc == BidiClass::B) {
            levels[i - 1u] = base_level;
        } else {
            break;
        }
    }

    std::uint8_t max_level = base_level;
    for (std::size_t i = 0; i < n; ++i) {
        out[i].logical_index = i;
        out[i].level = levels[i];
        out[i].mirrored = ((levels[i] & 1u) != 0u) && (bidi_mirror_bracket(codepoints[i]) != codepoints[i]);
        max_level = std::max(max_level, levels[i]);
    }

    // L2: Reverse contiguous runs at each level from max_level down to 1
    for (int lvl = static_cast<int>(max_level); lvl >= 1; --lvl) {
        std::size_t i = 0;
        while (i < n) {
            if (static_cast<int>(out[i].level) >= lvl) {
                std::size_t j = i;
                while (j < n && static_cast<int>(out[j].level) >= lvl)
                    ++j;
                std::reverse(out.begin() + static_cast<std::ptrdiff_t>(i),
                             out.begin() + static_cast<std::ptrdiff_t>(j));
                i = j;
            } else {
                ++i;
            }
        }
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

    // 1b. Em dash / En dash (U+2013, U+2014) used in game HUD captions (§14.5)
    if (!key.lam_alef && (key.cp == 0x2013u || key.cp == 0x2014u)) {
        const int x0 = (key.cp == 0x2014u) ? 0 : 1;
        const int x1 = (key.cp == 0x2014u) ? 7 : 6;
        for (int x = x0; x <= x1; ++x)
            plot(x, 7);
        return;
    }

    // 1c. Bespoke Latin-1 symbols & ligatures: Æ/æ, ß, ×, ÷, Œ/œ (§14.5)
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

    // 2. Accented Latin (U+00C0..U+017F, U+1E7C..U+1E7D) (§14.5)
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

    // 3. Arabic Lam-Alef Mandatory Ligatures (لا / لأ / لإ / لآ) & Contextual Stroke-Grid Rasterizer (§14.5)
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

    // 2. Apply mandatory Arabic Lam + Alef ligature and contextual joining in logical order (§14.5)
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

    // 4. Pack glyphs into 512x512 R8_UNORM atlas and emit ShapedGlyphs in visual order
    std::vector<ShapedGlyph> out;
    out.reserve(resolved.size());
    for (const auto& ru : resolved) {
        const auto& u = units[ru.logical_index];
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
