#include "islwe/render/hud_canvas.hpp"

#include <cmath>

namespace islwe::render {

void HudCanvas::add_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
    const float x0 = to_ndc_x(x), y0 = to_ndc_y(y);
    const float x1 = to_ndc_x(x + w), y1 = to_ndc_y(y + h);
    const HudVertex v0{x0, y0, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v1{x1, y0, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v2{x1, y1, -1.0f, -1.0f, r, g, b, a};
    const HudVertex v3{x0, y1, -1.0f, -1.0f, r, g, b, a};
    vertices_.push_back(v0);
    vertices_.push_back(v1);
    vertices_.push_back(v2);
    vertices_.push_back(v0);
    vertices_.push_back(v2);
    vertices_.push_back(v3);
}

void HudCanvas::add_rect_outline(float x, float y, float w, float h, float thick, float r, float g, float b, float a) {
    add_rect(x, y, w, thick, r, g, b, a);
    add_rect(x, y + h - thick, w, thick, r, g, b, a);
    add_rect(x, y, thick, h, r, g, b, a);
    add_rect(x + w - thick, y, thick, h, r, g, b, a);
}

void HudCanvas::add_line(float x0, float y0, float x1, float y1, float thick, float r, float g, float b, float a) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.25f) return;
    const float nx = (-dy / len) * (thick * 0.5f);
    const float ny = (dx / len) * (thick * 0.5f);
    const HudVertex v0{to_ndc_x(x0 + nx), to_ndc_y(y0 + ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v1{to_ndc_x(x1 + nx), to_ndc_y(y1 + ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v2{to_ndc_x(x1 - nx), to_ndc_y(y1 - ny), -1.0f, -1.0f, r, g, b, a};
    const HudVertex v3{to_ndc_x(x0 - nx), to_ndc_y(y0 - ny), -1.0f, -1.0f, r, g, b, a};
    vertices_.push_back(v0);
    vertices_.push_back(v1);
    vertices_.push_back(v2);
    vertices_.push_back(v0);
    vertices_.push_back(v2);
    vertices_.push_back(v3);
}

void HudCanvas::add_text(float x, float y, float scale, std::string_view utf8_text, float r, float g, float b, float a,
                         float room) {
    if (!atlas_ || utf8_text.empty()) return;
    const auto glyphs = atlas_->shape_and_layout_utf8(utf8_text);
    float wide = 0.0f;
    for (const auto& gl : glyphs)
        wide += static_cast<float>(gl.advance_px);
    if (wide * scale > room) {
        y += 0.5f * static_cast<float>(text::GlyphAtlas512::kCellH) * (scale - room / wide);
        scale = room / wide;
    }
    const float cw = static_cast<float>(text::GlyphAtlas512::kCellW) * scale;
    const float ch = static_cast<float>(text::GlyphAtlas512::kCellH) * scale;
    float pen_x = x;
    for (const auto& gl : glyphs) {
        const float x0 = to_ndc_x(pen_x), y0 = to_ndc_y(y);
        const float x1 = to_ndc_x(pen_x + cw), y1 = to_ndc_y(y + ch);
        const HudVertex v0{x0, y0, gl.u0, gl.v0, r, g, b, a};
        const HudVertex v1{x1, y0, gl.u1, gl.v0, r, g, b, a};
        const HudVertex v2{x1, y1, gl.u1, gl.v1, r, g, b, a};
        const HudVertex v3{x0, y1, gl.u0, gl.v1, r, g, b, a};
        vertices_.push_back(v0);
        vertices_.push_back(v1);
        vertices_.push_back(v2);
        vertices_.push_back(v0);
        vertices_.push_back(v2);
        vertices_.push_back(v3);
        pen_x += static_cast<float>(gl.advance_px) * scale;
    }
}

} // namespace islwe::render
