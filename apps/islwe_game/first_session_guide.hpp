#pragma once

#include "islwe/config/config.hpp"
#include "islwe/render/hud_canvas.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace islwe::game {

enum class GuideStep : std::uint8_t { Lamp = 0, Hammer = 1, Beacon = 2, Done = 3 };

struct FirstSessionGuideState {
    bool active{false};
    GuideStep step{GuideStep::Lamp};
    bool lamp_done{false};
    bool hammer_done{false};
    bool breadcrumb_placed{false};
    bool beacon_done{false};
    bool completed{false};
    float completion_toast_remaining_s{0.0f};
};

struct GuideEvents {
    bool lamp_toggled{false};
    bool hammer_struck{false};
    bool has_breadcrumb{false};
    bool beacon_active{false};
};

[[nodiscard]] const char* guide_step_name(GuideStep step) noexcept;
[[nodiscard]] std::uint8_t parse_vk_label(std::string_view label) noexcept;

[[nodiscard]] std::string format_first_session_guide_title(const FirstSessionGuideState& st);
[[nodiscard]] std::string format_first_session_guide_hint(const FirstSessionGuideState& st,
                                                          const config::InputBindings& bind, bool has_breadcrumb);

[[nodiscard]] bool advance_first_session_guide(FirstSessionGuideState& st, const GuideEvents& ev, float frame_dt_s,
                                               bool paused) noexcept;

void draw_first_session_guide(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_scale,
                              float top_y, float max_width, const FirstSessionGuideState& st,
                              const config::InputBindings& bind, bool has_breadcrumb);

} // namespace islwe::game
