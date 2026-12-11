#pragma once

#include "islwe/render/hud_canvas.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::ui {

// Self-Contained Immediate-Mode Debug Deck hosted in L7_tools_common (for islwe_showcase & islwe_editor ONLY;
// pure-CPU HudCanvas + text, ZERO ISLWE::render_vk/vulkan.h; NEVER linked by islwe_game or islwe_headless)
// (§2.2, §15.5.1)
class ImmediateDeck {
public:
    void begin_frame(render::HudCanvas* canvas, float mouse_x, float mouse_y, bool lmb_down, bool lmb_pressed);

    void begin_panel(std::string_view title, float x, float y, float w, float h);
    void end_panel();

    int tab_bar(const std::vector<std::string_view>& tabs, int active_tab);
    bool button(std::string_view label, float w = 132.0f, float h = 24.0f);
    void same_line(float spacing = 8.0f);
    bool checkbox(std::string_view label, bool& value);
    bool slider_float(std::string_view label, float& value, float min_v, float max_v, float width = 200.0f);
    bool slider_int(std::string_view label, int& value, int min_v, int max_v, float width = 200.0f);
    bool combo_cycle(std::string_view label, int& index, const std::vector<std::string_view>& items);
    void text_line(std::string_view text, float r = 0.90f, float g = 0.92f, float b = 0.95f);
    void plot_lines(std::string_view label, const std::vector<float>& samples, float w, float h, float r = 0.28f,
                    float g = 0.88f, float b = 0.64f);

private:
    bool point_in_rect(float x, float y, float w, float h) const noexcept;

    render::HudCanvas* canvas_{nullptr};
    float mx_{0.0f}, my_{0.0f};
    bool lmb_down_{false};
    bool lmb_pressed_{false};
    std::uint32_t active_id_{0};
    std::uint32_t next_id_{1};

    float panel_x_{0.0f}, panel_y_{0.0f}, panel_w_{300.0f}, panel_h_{400.0f};
    float cur_x_{0.0f}, cur_y_{0.0f};
    float last_x_{0.0f}, last_y_{0.0f}, last_w_{0.0f}, last_h_{0.0f};
    bool same_line_next_{false};
    float same_line_spacing_{8.0f};
};

} // namespace islwe::ui
