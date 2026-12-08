#pragma once

#include "islwe/core/types.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::text {

// Verbatim 5x7 Base Glyph Table (§16.4) — Zero-I/O Boot Fallback and Base Latin Raster Seed
[[nodiscard]] constexpr std::array<std::uint8_t, 5> hud_glyph_cols(char ch) noexcept {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    switch (ch) {
    case 'A':
        return {0x7E, 0x11, 0x11, 0x11, 0x7E};
    case 'B':
        return {0x7F, 0x49, 0x49, 0x49, 0x36};
    case 'C':
        return {0x3E, 0x41, 0x41, 0x41, 0x22};
    case 'D':
        return {0x7F, 0x41, 0x41, 0x22, 0x1C};
    case 'E':
        return {0x7F, 0x49, 0x49, 0x49, 0x41};
    case 'F':
        return {0x7F, 0x09, 0x09, 0x09, 0x01};
    case 'G':
        return {0x3E, 0x41, 0x49, 0x49, 0x7A};
    case 'H':
        return {0x7F, 0x08, 0x08, 0x08, 0x7F};
    case 'I':
        return {0x00, 0x41, 0x7F, 0x41, 0x00};
    case 'J':
        return {0x20, 0x40, 0x41, 0x3F, 0x01};
    case 'K':
        return {0x7F, 0x08, 0x14, 0x22, 0x41};
    case 'L':
        return {0x7F, 0x40, 0x40, 0x40, 0x40};
    case 'M':
        return {0x7F, 0x02, 0x0C, 0x02, 0x7F};
    case 'N':
        return {0x7F, 0x04, 0x08, 0x10, 0x7F};
    case 'O':
        return {0x3E, 0x41, 0x41, 0x41, 0x3E};
    case 'P':
        return {0x7F, 0x09, 0x09, 0x09, 0x06};
    case 'Q':
        return {0x3E, 0x41, 0x51, 0x21, 0x5E};
    case 'R':
        return {0x7F, 0x09, 0x19, 0x29, 0x46};
    case 'S':
        return {0x46, 0x49, 0x49, 0x49, 0x31};
    case 'T':
        return {0x01, 0x01, 0x7F, 0x01, 0x01};
    case 'U':
        return {0x3F, 0x40, 0x40, 0x40, 0x3F};
    case 'V':
        return {0x1F, 0x20, 0x40, 0x20, 0x1F};
    case 'W':
        return {0x3F, 0x40, 0x38, 0x40, 0x3F};
    case 'X':
        return {0x63, 0x14, 0x08, 0x14, 0x63};
    case 'Y':
        return {0x07, 0x08, 0x70, 0x08, 0x07};
    case 'Z':
        return {0x61, 0x51, 0x49, 0x45, 0x43};
    case '0':
        return {0x3E, 0x51, 0x49, 0x45, 0x3E};
    case '1':
        return {0x00, 0x42, 0x7F, 0x40, 0x00};
    case '2':
        return {0x42, 0x61, 0x51, 0x49, 0x46};
    case '3':
        return {0x21, 0x41, 0x45, 0x4B, 0x31};
    case '4':
        return {0x18, 0x14, 0x12, 0x7F, 0x10};
    case '5':
        return {0x27, 0x45, 0x45, 0x45, 0x39};
    case '6':
        return {0x3C, 0x4A, 0x49, 0x49, 0x30};
    case '7':
        return {0x01, 0x71, 0x09, 0x05, 0x03};
    case '8':
        return {0x36, 0x49, 0x49, 0x49, 0x36};
    case '9':
        return {0x06, 0x49, 0x49, 0x29, 0x1E};
    case ':':
        return {0x00, 0x36, 0x36, 0x00, 0x00};
    case '.':
        return {0x00, 0x60, 0x60, 0x00, 0x00};
    case ',':
        return {0x00, 0x50, 0x30, 0x00, 0x00};
    case '-':
        return {0x08, 0x08, 0x08, 0x08, 0x08};
    case '+':
        return {0x08, 0x08, 0x3E, 0x08, 0x08};
    case '/':
        return {0x20, 0x10, 0x08, 0x04, 0x02};
    case '|':
        return {0x00, 0x00, 0x7F, 0x00, 0x00};
    case '=':
        return {0x14, 0x14, 0x14, 0x14, 0x14};
    case '[':
        return {0x00, 0x7F, 0x41, 0x41, 0x00};
    case ']':
        return {0x00, 0x41, 0x41, 0x7F, 0x00};
    case '(':
        return {0x00, 0x1C, 0x22, 0x41, 0x00};
    case ')':
        return {0x00, 0x41, 0x22, 0x1C, 0x00};
    case '!':
        return {0x00, 0x00, 0x5F, 0x00, 0x00};
    case '?':
        return {0x02, 0x01, 0x51, 0x09, 0x06};
    case '_':
        return {0x40, 0x40, 0x40, 0x40, 0x40};
    case '%':
        return {0x23, 0x13, 0x08, 0x64, 0x62};
    case '&':
        return {0x36, 0x49, 0x55, 0x22, 0x50};
    case '*':
        return {0x14, 0x08, 0x3E, 0x08, 0x14};
    case '^':
        return {0x04, 0x02, 0x01, 0x02, 0x04};
    case '#':
        return {0x14, 0x7F, 0x14, 0x7F, 0x14};
    case '$':
        return {0x24, 0x2A, 0x7F, 0x2A, 0x12};
    case '@':
        return {0x32, 0x49, 0x79, 0x41, 0x3E};
    case ';':
        return {0x00, 0x56, 0x36, 0x00, 0x00};
    case '\'':
        return {0x00, 0x05, 0x03, 0x00, 0x00};
    case '"':
        return {0x00, 0x07, 0x00, 0x07, 0x00};
    case '<':
        return {0x08, 0x14, 0x22, 0x41, 0x00};
    case '>':
        return {0x00, 0x41, 0x22, 0x14, 0x08};
    case '\\':
        return {0x02, 0x04, 0x08, 0x10, 0x20};
    case '~':
        return {0x08, 0x04, 0x08, 0x10, 0x08};
    case '{':
        return {0x00, 0x08, 0x36, 0x41, 0x00};
    case '}':
        return {0x00, 0x41, 0x36, 0x08, 0x00};
    default:
        return {0x00, 0x00, 0x00, 0x00, 0x00};
    }
}

enum class LatinAccentKind : std::uint8_t {
    None = 0,
    Acute = 1,
    Grave = 2,
    Circumflex = 3,
    Diaeresis = 4,
    Tilde = 5,
    Ring = 6,
    Cedilla = 7,
    Slash = 8,
    Macron = 9,
    Breve = 10,
    DotAbove = 11,
    Caron = 12,
    Ogonek = 13,
    DoubleAcute = 14,
    Stroke = 15,
};

struct LatinDecomposition {
    char base{'?'};
    LatinAccentKind accent{LatinAccentKind::None};
    friend constexpr bool operator==(LatinDecomposition, LatinDecomposition) noexcept = default;
};

[[nodiscard]] LatinDecomposition decompose_latin_codepoint(char32_t cp) noexcept;

enum class BidiClass : std::uint8_t {
    L = 0,    // Left-to-Right (Latin, LRM, etc.)
    R = 1,    // Right-to-Left (Hebrew, RLM, etc.)
    AL = 2,   // Arabic Letter (Arabic, ALM)
    EN = 3,   // European Number ('0'..'9', U+06F0..U+06F9)
    ES = 4,   // European Separator ('+', '-', U+2212)
    ET = 5,   // European Terminator ('%', '$', '#', U+00B0, U+00B1, U+066A)
    AN = 6,   // Arabic Number (U+0600..U+0605, U+0660..U+0669, U+066B, U+066C)
    CS = 7,   // Common Separator (',', '.', ':', '/', U+00A0, U+060C)
    NSM = 8,  // Nonspacing Mark (combining marks, Arabic/Hebrew diacritics)
    BN = 9,   // Boundary Neutral (C0/C1 controls, ZWSP/ZWNJ/ZWJ, BOM)
    B = 10,   // Paragraph Separator ('\n', '\r', U+0085, U+2029)
    S = 11,   // Segment Separator ('\t', U+000B, U+001F)
    WS = 12,  // Whitespace (' ', U+2000..U+200A, U+3000)
    ON = 13,  // Other Neutral (punctuation, symbols, brackets)
    LRE = 14, // U+202A Left-to-Right Embedding
    LRO = 15, // U+202D Left-to-Right Override
    RLE = 16, // U+202B Right-to-Left Embedding
    RLO = 17, // U+202E Right-to-Left Override
    PDF = 18, // U+202C Pop Directional Format
    LRI = 19, // U+2066 Left-to-Right Isolate
    RLI = 20, // U+2067 Right-to-Left Isolate
    FSI = 21, // U+2068 First Strong Isolate
    PDI = 22, // U+2069 Pop Directional Isolate
};

struct BidiResolvedUnit {
    std::size_t logical_index{0};
    std::uint8_t level{0};
    bool mirrored{false};
};

[[nodiscard]] BidiClass classify_bidi(char32_t cp) noexcept;
[[nodiscard]] char32_t bidi_mirror_bracket(char32_t cp) noexcept;

// UAX #9 Bidirectional Algorithm (P1-P3, X1-X10, W1-W7, N0 [BD16, 15 paired brackets], N1-N2, I1-I2, L1-L4)
// over the engine's supported script repertoire (Latin/Greek/Cyrillic/Hebrew/Arabic/common punctuation & controls;
// non-repertoire codepoints default to ON) (§14.5)
// paragraph_level: 0 = explicit LTR, 1 = explicit RTL, -1 = auto via P2/P3 first strong character.
// resolved_levels_out (optional): logical-order resolved embedding level per input codepoint (-1 for X9-removed).
[[nodiscard]] std::vector<BidiResolvedUnit> resolve_bidi(const std::vector<char32_t>& codepoints,
                                                         int paragraph_level = -1,
                                                         std::vector<std::int16_t>* resolved_levels_out = nullptr);

enum class ArabicJoinForm : std::uint8_t {
    Isolated = 0,
    Final = 1,
    Initial = 2,
    Medial = 3,
};

struct ShapedGlyph {
    char32_t codepoint{0};
    ArabicJoinForm arabic_form{ArabicJoinForm::Isolated};
    bool is_lam_alef{false};
    bool rtl{false};
    float u0{0.0f}, v0{0.0f}, u1{0.0f}, v1{0.0f}; // UV rect inside 512x512 R8_UNORM atlas
    int advance_px{8};
};

// Embedded Localization Catalog (en, ar, en-XA) (§14.5)
[[nodiscard]] std::string_view localize_string(std::string_view locale, std::string_view key) noexcept;

// Self-Contained UAX #9 Bidi Resolver & Contextual Arabic Shaper + 512x512 R8_UNORM Glyph Atlas (§14.5)
class GlyphAtlas512 {
public:
    static constexpr std::uint32_t kAtlasSize = 512u;
    static constexpr int kCellW = 8;
    static constexpr int kCellH = 14;

    GlyphAtlas512();

    // Shapes UTF-8 text (Latin, accented en-XA U+00C0..U+017F, U+1E7D, U+2014, contextual Arabic U+0621..U+064A +
    // Lam-Alef variants) and resolves visual order via UAX #9 resolve_bidi.
    [[nodiscard]] std::vector<ShapedGlyph> shape_and_layout_utf8(std::string_view utf8_text, int paragraph_level = -1);

    [[nodiscard]] const std::vector<std::uint8_t>& r8_pixels() const noexcept { return pixels_; }
    [[nodiscard]] std::uint64_t dirty_generation() const noexcept { return dirty_gen_; }
    [[nodiscard]] std::size_t cached_glyph_count() const noexcept { return cache_.size(); }

private:
    struct GlyphKey {
        char32_t cp{};
        std::uint8_t form{};
        bool lam_alef{false};
        friend constexpr bool operator==(GlyphKey, GlyphKey) noexcept = default;
        friend constexpr auto operator<=>(GlyphKey, GlyphKey) noexcept = default;
    };

    struct AtlasRect {
        float u0{}, v0{}, u1{}, v1{};
    };

    AtlasRect ensure_glyph_cached(GlyphKey key);
    void rasterize_cell(int ox, int oy, GlyphKey key);

    std::vector<std::uint8_t> pixels_; // 512 * 512 R8_UNORM
    std::map<GlyphKey, AtlasRect> cache_;
    int next_cell_x_{0};
    int next_cell_y_{0};
    std::uint64_t dirty_gen_{1};
};

} // namespace islwe::text
