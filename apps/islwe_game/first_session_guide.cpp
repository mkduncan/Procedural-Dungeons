#include "first_session_guide.hpp"

#include "game_settings.hpp"

#include <algorithm>
#include <cstdio>

namespace islwe::game {

namespace {

[[nodiscard]] char ascii_upper(char ch) noexcept {
    if (ch >= 'a' && ch <= 'z') {
        return static_cast<char>(ch - 'a' + 'A');
    }
    return ch;
}

[[nodiscard]] bool iequals_ascii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < a.size(); ++i) {
        if (ascii_upper(a[i]) != ascii_upper(b[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

const char* guide_step_name(GuideStep step) noexcept {
    switch (step) {
    case GuideStep::Lamp:
        return "lamp";
    case GuideStep::Hammer:
        return "hammer";
    case GuideStep::Beacon:
        return "beacon";
    case GuideStep::Done:
        return "done";
    }
    return "lamp";
}

std::uint8_t parse_vk_label(std::string_view label) noexcept {
    if (label.empty()) {
        return 0u;
    }
    if (label.size() == 1u) {
        const char ch = ascii_upper(label[0]);
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            return static_cast<std::uint8_t>(ch);
        }
        if (ch == '[') return 0xDBu;
        if (ch == ']') return 0xDDu;
        return 0u;
    }
    if (iequals_ascii(label, "SPACE")) return 0x20u;
    if (iequals_ascii(label, "SHIFT")) return 0x10u;
    if (iequals_ascii(label, "CTRL")) return 0x11u;
    if (iequals_ascii(label, "ALT")) return 0x12u;
    if (iequals_ascii(label, "TAB")) return 0x09u;
    if (iequals_ascii(label, "ENTER")) return 0x0Du;
    if (iequals_ascii(label, "ESC")) return 0x1Bu;
    if (iequals_ascii(label, "BKSP")) return 0x08u;
    if (label.size() >= 2u && label.size() <= 3u && ascii_upper(label[0]) == 'F') {
        unsigned num = 0u;
        for (std::size_t i = 1u; i < label.size(); ++i) {
            if (label[i] < '0' || label[i] > '9') {
                return 0u;
            }
            num = num * 10u + static_cast<unsigned>(label[i] - '0');
        }
        if (num >= 1u && num <= 12u) {
            return static_cast<std::uint8_t>(0x6Fu + num);
        }
    }
    return 0u;
}

std::string format_first_session_guide_title(const FirstSessionGuideState& st) {
    if (st.completed || st.step == GuideStep::Done) {
        return "FIRST SESSION GUIDE (COMPLETE)";
    }
    const int idx = (st.step == GuideStep::Lamp) ? 1 : ((st.step == GuideStep::Hammer) ? 2 : 3);
    char buf[96];
    std::snprintf(buf, sizeof(buf), "FIRST SESSION GUIDE (%d/3): %s", idx,
                  (st.step == GuideStep::Lamp) ? "SAFETY LAMP"
                                               : ((st.step == GuideStep::Hammer) ? "SURVEY HAMMER" : "RETURN BEACON"));
    return buf;
}

std::string format_first_session_guide_hint(const FirstSessionGuideState& st, const config::InputBindings& bind,
                                            bool has_breadcrumb) {
    switch (st.step) {
    case GuideStep::Lamp:
        return "Press [" + format_vk_label(bind.key_lantern) + "] to toggle your Davy safety lamp";
    case GuideStep::Hammer:
        return "Press [" + format_vk_label(bind.key_hammer) + "] to strike rock with your survey hammer";
    case GuideStep::Beacon:
        if (!has_breadcrumb) {
            return "Press [" + format_vk_label(bind.key_breadcrumb) + "] to drop a breadcrumb waystone";
        }
        return "Press [" + format_vk_label(bind.key_beacon) + "] to ignite your return beacon";
    case GuideStep::Done:
        return "Lamp, hammer, and return beacon ready - explore the deep!";
    }
    return "Lamp, hammer, and return beacon ready - explore the deep!";
}

bool advance_first_session_guide(FirstSessionGuideState& st, const GuideEvents& ev, float frame_dt_s,
                                 bool paused) noexcept {
    if (!st.active) {
        return false;
    }
    if (st.completed) {
        if (!paused) {
            st.completion_toast_remaining_s -= std::max(0.0f, frame_dt_s);
            if (st.completion_toast_remaining_s <= 0.0f) {
                st.completion_toast_remaining_s = 0.0f;
                st.active = false;
            }
        }
        return false;
    }
    if (paused) {
        return false;
    }
    if (ev.lamp_toggled) {
        st.lamp_done = true;
    }
    if (ev.hammer_struck) {
        st.hammer_done = true;
    }
    st.breadcrumb_placed = ev.has_breadcrumb;
    if (ev.beacon_active) {
        st.beacon_done = true;
    }

    if (!st.lamp_done) {
        st.step = GuideStep::Lamp;
    } else if (!st.hammer_done) {
        st.step = GuideStep::Hammer;
    } else if (!st.beacon_done) {
        st.step = GuideStep::Beacon;
    } else {
        st.step = GuideStep::Done;
        st.completed = true;
        st.completion_toast_remaining_s = 5.0f;
        return true;
    }
    return false;
}

void draw_first_session_guide(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_scale,
                              float top_y, float max_width, const FirstSessionGuideState& st,
                              const config::InputBindings& bind, bool has_breadcrumb) {
    (void)height;
    const float sc = std::clamp(ui_scale, 1.0f, 1.75f);
    const float card_w =
        std::min(std::max(320.0f, static_cast<float>(width) - 24.0f), std::min(max_width, 680.0f * sc));
    const float card_h = 56.0f * sc;
    const float x0 = 12.0f;
    const float y0 = std::max(12.0f, top_y);

    const bool done = st.completed || st.step == GuideStep::Done;
    const float br = done ? 0.30f : 0.96f;
    const float bg = done ? 0.92f : 0.78f;
    const float bb = done ? 0.62f : 0.30f;

    hud.add_rect(x0, y0, card_w, card_h, 0.03f, 0.05f, 0.09f, 0.92f);
    hud.add_rect_outline(x0, y0, card_w, card_h, 2.0f, br, bg, bb, 0.98f);
    hud.add_text(x0 + 12.0f, y0 + 9.0f * sc, 0.98f * sc, format_first_session_guide_title(st), br, bg, bb, 1.0f);
    hud.add_text(x0 + 12.0f, y0 + 31.0f * sc, 0.94f * sc, format_first_session_guide_hint(st, bind, has_breadcrumb),
                 0.94f, 0.96f, 0.99f, 1.0f);
}

} // namespace islwe::game
