#include "islwe/text/text_shaper.hpp"
#include "islwe/core/utf8_json.hpp"

#include <algorithm>
#include <array>

namespace islwe::text {

namespace {

enum class AccentKind : std::uint8_t {
    None = 0,
    Acute = 1,
    Grave = 2,
    Circumflex = 3,
    Diaeresis = 4,
    Tilde = 5,
    Ring = 6,
    Cedilla = 7,
};

struct AccentMapping {
    char base;
    AccentKind accent;
};

AccentMapping decompose_latin_accent(char32_t cp) noexcept {
    switch (cp) {
    case 0x00C0:
    case 0x00E0:
        return {'A', AccentKind::Grave};
    case 0x00C1:
    case 0x00E1:
        return {'A', AccentKind::Acute};
    case 0x00C2:
    case 0x00E2:
        return {'A', AccentKind::Circumflex};
    case 0x00C3:
    case 0x00E3:
        return {'A', AccentKind::Tilde};
    case 0x00C4:
    case 0x00E4:
        return {'A', AccentKind::Diaeresis};
    case 0x00C5:
    case 0x00E5:
        return {'A', AccentKind::Ring};
    case 0x00C7:
    case 0x00E7:
        return {'C', AccentKind::Cedilla};
    case 0x00C8:
    case 0x00E8:
        return {'E', AccentKind::Grave};
    case 0x00C9:
    case 0x00E9:
        return {'E', AccentKind::Acute};
    case 0x00CA:
    case 0x00EA:
        return {'E', AccentKind::Circumflex};
    case 0x00CB:
    case 0x00EB:
        return {'E', AccentKind::Diaeresis};
    case 0x00CC:
    case 0x00EC:
        return {'I', AccentKind::Grave};
    case 0x00CD:
    case 0x00ED:
        return {'I', AccentKind::Acute};
    case 0x00CE:
    case 0x00EE:
        return {'I', AccentKind::Circumflex};
    case 0x00CF:
    case 0x00EF:
        return {'I', AccentKind::Diaeresis};
    case 0x00D1:
    case 0x00F1:
        return {'N', AccentKind::Tilde};
    case 0x00D2:
    case 0x00F2:
        return {'O', AccentKind::Grave};
    case 0x00D3:
    case 0x00F3:
        return {'O', AccentKind::Acute};
    case 0x00D4:
    case 0x00F4:
        return {'O', AccentKind::Circumflex};
    case 0x00D5:
    case 0x00F5:
        return {'O', AccentKind::Tilde};
    case 0x00D6:
    case 0x00F6:
        return {'O', AccentKind::Diaeresis};
    case 0x00D8:
    case 0x00F8:
        return {'O', AccentKind::Acute};
    case 0x00D9:
    case 0x00F9:
        return {'U', AccentKind::Grave};
    case 0x00DA:
    case 0x00FA:
        return {'U', AccentKind::Acute};
    case 0x00DB:
    case 0x00FB:
        return {'U', AccentKind::Circumflex};
    case 0x00DC:
    case 0x00FC:
        return {'U', AccentKind::Diaeresis};
    case 0x00DD:
    case 0x00FD:
    case 0x00FF:
        return {'Y', AccentKind::Acute};
    case 0x0136:
    case 0x0137:
        return {'K', AccentKind::Cedilla}; // Ķ (used in en-XA "[!! ÓĶ !!]")
    case 0x0139:
    case 0x013A:
        return {'L', AccentKind::Acute};
    case 0x0154:
    case 0x0155:
        return {'R', AccentKind::Acute};
    case 0x015A:
    case 0x015B:
        return {'S', AccentKind::Acute};
    case 0x0174:
    case 0x0175:
        return {'W', AccentKind::Circumflex};
    case 0x00DE:
    case 0x00FE:
        return {'P', AccentKind::None};
    default:
        if (cp >= 0x0100 && cp <= 0x017F) {
            return {static_cast<char>('A' + (cp % 26u)), AccentKind::Acute};
        }
        return {'?', AccentKind::None};
    }
}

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

} // namespace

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
    // Pre-cache standard printable ASCII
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
        // Atlas full fallback to '?'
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

    // 1. ASCII [0x20.0x7E]: blit 5x7 base glyph into rows 4.10, cols 1.5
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

    // 2. Accented Latin (U+00C0.U+017F) (§14.5)
    if (!key.lam_alef && key.cp >= 0x00C0u && key.cp <= 0x017Fu) {
        const auto m = decompose_latin_accent(key.cp);
        const auto cols = hud_glyph_cols(m.base);
        for (int cx = 0; cx < 5; ++cx) {
            for (int ry = 0; ry < 7; ++ry) {
                if ((cols[static_cast<std::size_t>(cx)] >> ry) & 1u) {
                    plot(1 + cx, 4 + ry);
                }
            }
        }
        // Diacritic 2-row bitmap (§14.5)
        std::array<std::uint8_t, 2> dia{0, 0};
        int row_start = 1;
        switch (m.accent) {
        case AccentKind::Acute:
            dia = {0x04, 0x02};
            break;
        case AccentKind::Grave:
            dia = {0x02, 0x04};
            break;
        case AccentKind::Circumflex:
            dia = {0x04, 0x0A};
            break;
        case AccentKind::Diaeresis:
            dia = {0x0A, 0x00};
            break;
        case AccentKind::Tilde:
            dia = {0x05, 0x0A};
            break;
        case AccentKind::Ring:
            dia = {0x04, 0x0A};
            break;
        case AccentKind::Cedilla:
            dia = {0x04, 0x0C};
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

    // 3. Arabic Lam-Alef Mandatory Ligature & Contextual 8x12 Stroke-Grid Rasterizer (§14.5)
    const bool joins_prev = (key.form == 1u || key.form == 3u);
    const bool joins_next = (key.form == 2u || key.form == 3u);

    if (key.lam_alef) {
        // Crossed diagonal Lam-Alef glyph (لا)
        for (int y = 2; y <= 8; ++y) {
            plot(5 - (y - 2) / 2, y);
            plot(2 + (y - 2) / 2, y);
        }
        for (int x = 2; x <= 6; ++x)
            plot(x, 8);
        if (joins_prev) {
            plot(6, 8);
            plot(7, 8);
        }
        return;
    }

    if (is_arabic_letter(key.cp)) {
        // Draw base shape per §14.5 stroke-grid definitions
        auto draw_dots = [&](int pattern) {
            // 1=1_above, 2=2_above, 3=3_above, -1=1_below, -2=2_below
            if (pattern == 1) {
                plot(3, 3);
            }
            if (pattern == 2) {
                plot(2, 3);
                plot(4, 3);
            }
            if (pattern == 3) {
                plot(2, 3);
                plot(4, 3);
                plot(3, 2);
            }
            if (pattern == -1) {
                plot(3, 10);
            }
            if (pattern == -2) {
                plot(2, 10);
                plot(4, 10);
            }
        };

        switch (key.cp) {
        case 0x0622:
        case 0x0623:
        case 0x0625:
        case 0x0627: // Alef forms
            for (int y = 1; y <= 8; ++y)
                plot(4, y);
            if (key.cp == 0x0623 || key.cp == 0x0622) {
                plot(3, 0);
                plot(4, 0);
            }
            if (key.cp == 0x0625) {
                plot(3, 10);
                plot(4, 10);
            }
            break;
        case 0x0628:
        case 0x062A:
        case 0x062B:
        case 0x0646:
        case 0x064A:
        case 0x0626: // Beh/Teh/Theh/Noon/Yeh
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
            break;
        case 0x062C:
        case 0x062D:
        case 0x062E: // Jeem/Hah/Khah
            for (int x = 2; x <= 5; ++x)
                plot(x, 5);
            plot(4, 6);
            plot(3, 7);
            plot(2, 8);
            if (!joins_next) {
                plot(2, 9);
                plot(3, 10);
                plot(4, 10);
            }
            if (key.cp == 0x062C)
                draw_dots(-1);
            else if (key.cp == 0x062E)
                draw_dots(1);
            break;
        case 0x062F:
        case 0x0630:
        case 0x0631:
        case 0x0632: // Dal/Thal/Reh/Zain
            plot(5, 5);
            plot(5, 6);
            plot(4, 7);
            plot(3, 8);
            plot(2, 9);
            if (key.cp == 0x0630 || key.cp == 0x0632) draw_dots(1);
            break;
        case 0x0633:
        case 0x0634: // Seen/Sheen 3-tooth comb
            for (int x = 1; x <= 6; ++x)
                plot(x, 8);
            plot(6, 6);
            plot(6, 7);
            plot(4, 6);
            plot(4, 7);
            plot(2, 6);
            plot(2, 7);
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
        case 0x0624: // Waw
            plot(4, 5);
            plot(5, 5);
            plot(4, 6);
            plot(5, 6);
            plot(5, 7);
            plot(4, 8);
            plot(3, 9);
            plot(2, 10);
            break;
        case 0x0640: // Tatweel baseline connector
            for (int x = 0; x < 8; ++x)
                plot(x, 8);
            break;
        default: // Hamza / Alef Maksura
            plot(3, 5);
            plot(4, 5);
            plot(2, 6);
            plot(3, 7);
            plot(4, 7);
            break;
        }

        // Baseline connectors on row 8 (§14.5)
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

std::vector<ShapedGlyph> GlyphAtlas512::shape_and_layout_utf8(std::string_view utf8_text) {
    // 1. Decode UTF-8 into codepoints
    std::vector<char32_t> cps;
    std::size_t idx = 0;
    char32_t cp = 0;
    while (idx < utf8_text.size()) {
        if (!utf8_decode_next(utf8_text, idx, cp)) {
            cp = 0x3Fu; // '?'
            ++idx;
        }
        cps.push_back(cp);
    }

    // 2. Apply mandatory Arabic Lam + Alef ligature and contextual joining forms (§14.5)
    struct LogicalUnit {
        char32_t cp{};
        ArabicJoinForm form{ArabicJoinForm::Isolated};
        bool is_lam_alef{false};
        int level{0}; // 0=LTR, 1=RTL, 2=LTR-number-inside-RTL
    };

    bool has_rtl = false;
    for (char32_t c : cps) {
        if (is_arabic_letter(c)) {
            has_rtl = true;
            break;
        }
    }

    std::vector<LogicalUnit> units;
    units.reserve(cps.size());
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const char32_t cur = cps[i];
        if (cur == 0x0644u && i + 1 < cps.size() && is_alef_ligature_second(cps[i + 1])) {
            LogicalUnit u{};
            u.cp = 0x0644u;
            u.is_lam_alef = true;
            u.level = 1;
            const bool jp = (!units.empty() && arabic_join_class(units.back().cp) == JoinClass::DualJoining &&
                             !units.back().is_lam_alef);
            u.form = jp ? ArabicJoinForm::Final : ArabicJoinForm::Isolated;
            units.push_back(u);
            ++i; // Consume Alef
            continue;
        }
        LogicalUnit u{};
        u.cp = cur;
        if (is_arabic_letter(cur)) {
            u.level = 1;
        } else if (cur >= '0' && cur <= '9') {
            u.level = has_rtl ? 2 : 0; // Keep multi-digit numbers LTR even inside RTL runs. (§14.5)
        } else if (cur == ' ' && has_rtl) {
            u.level = 1;
        } else {
            u.level = 0;
        }
        units.push_back(u);
    }

    // Compute contextual forms for non-ligature Arabic letters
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

    // 3. Bidi Visual Reordering (UAX #9 L2-style reversal of maximal runs >= level)
    // Reverse maximal runs of level >= 1, then re-reverse maximal runs of level >= 2 (digits stay LTR)
    auto reverse_runs = [&](int min_level) {
        std::size_t i = 0;
        while (i < units.size()) {
            if (units[i].level >= min_level) {
                std::size_t j = i;
                while (j < units.size() && units[j].level >= min_level)
                    ++j;
                std::reverse(units.begin() + static_cast<std::ptrdiff_t>(i),
                             units.begin() + static_cast<std::ptrdiff_t>(j));
                i = j;
            } else {
                ++i;
            }
        }
    };
    if (has_rtl) {
        reverse_runs(1);
        reverse_runs(2);
    }

    // 4. Pack glyphs into 512x512 R8_UNORM atlas and emit ShapedGlyphs
    std::vector<ShapedGlyph> out;
    out.reserve(units.size());
    for (const auto& u : units) {
        const auto rect = ensure_glyph_cached(GlyphKey{u.cp, static_cast<std::uint8_t>(u.form), u.is_lam_alef});
        ShapedGlyph sg{};
        sg.codepoint = u.cp;
        sg.arabic_form = u.form;
        sg.is_lam_alef = u.is_lam_alef;
        sg.rtl = (u.level == 1);
        sg.u0 = rect.u0;
        sg.v0 = rect.v0;
        sg.u1 = rect.u1;
        sg.v1 = rect.v1;
        sg.advance_px = (u.cp == ' ') ? 6 : 8;
        out.push_back(sg);
    }
    return out;
}

} // namespace islwe::text
