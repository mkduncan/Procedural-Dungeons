#pragma once

#include "islwe/render/render_types.hpp"
#include "islwe/text/text_shaper.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace islwe::render {

// Pure-CPU 2D HUD Canvas builder (shared by L7_render_vk, islwe_game, and dev-only L7_tools_common ImmediateDeck)
class HudCanvas {
public:
    HudCanvas(std::uint32_t width, std::uint32_t height, text::GlyphAtlas512* atlas)
        : w_(static_cast<float>(width > 0 ? width : 1u)), h_(static_cast<float>(height > 0 ? height : 1u)),
          atlas_(atlas) {}

    void clear() { vertices_.clear(); }
    void add_rect(float x, float y, float w, float h, float r, float g, float b, float a);
    void add_rect_outline(float x, float y, float w, float h, float thick, float r, float g, float b, float a);
    void add_line(float x0, float y0, float x1, float y1, float thick, float r, float g, float b, float a);
    // Draws UTF-8 text (Latin, en-XA accented, and shaped RTL Arabic) via uGlyphAtlas; smaller where it would be wider
    // than its room
    void add_text(float x, float y, float scale, std::string_view utf8_text, float r, float g, float b, float a = 1.0f,
                  float room = 1.0e9f);

    [[nodiscard]] const std::vector<HudVertex>& vertices() const noexcept { return vertices_; }
    [[nodiscard]] float width() const noexcept { return w_; }
    [[nodiscard]] float height() const noexcept { return h_; }

private:
    [[nodiscard]] float to_ndc_x(float px) const noexcept { return (px / w_) * 2.0f - 1.0f; }
    [[nodiscard]] float to_ndc_y(float py) const noexcept { return (py / h_) * 2.0f - 1.0f; }

    float w_{1440.0f};
    float h_{900.0f};
    text::GlyphAtlas512* atlas_{nullptr};
    std::vector<HudVertex> vertices_;
};

} // namespace islwe::render
