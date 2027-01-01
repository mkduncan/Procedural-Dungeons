#include "main_menu.hpp"

#include "islwe/render/hud_canvas.hpp"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

namespace islwe::game {
namespace {

// Changes on the page of settings are seen at once, as in play.
void apply_settings(const MainMenuHost& host, PauseMenuState& menu) {
    if (!menu.bindings_dirty && !menu.renderer_dirty) return;
    apply_user_settings_to_rules(host.settings, host.rules);
    const auto& pres = host.rules.presentation;
    if (menu.bindings_dirty) host.platform.set_gamepad_button_map(make_gamepad_button_map(pres.bindings));
    if (menu.renderer_dirty) {
        if (!save_user_settings(host.settings_file, host.settings))
            menu.status_banner = "Could not write settings.json; the change lasts until you quit";
        host.platform.set_fullscreen(host.settings.fullscreen);
        for (const Status& done :
             {host.renderer.reconfigure_shadow_cubemap(pres.shadow_cubemap_size),
              host.renderer.set_render_scale(pres.render_scale_q8), host.renderer.set_vsync(host.settings.vsync)})
            if (!done.ok()) menu.status_banner = done.message ? done.message : "The graphics device refused the change";
    }
    menu.bindings_dirty = menu.renderer_dirty = false;
}

} // namespace

std::uint64_t run_main_menu(const MainMenuHost& host, PauseMenuState& menu, std::uint64_t first_frame) {
    menu.open = menu.main_menu = true;
    menu.page = menu.cursor = 0;
    menu.mouse_pos_initialized = false;
    menu.trigger_continue = menu.trigger_new_expedition = false;
    std::uint64_t frame = first_frame;
    for (; menu.open && !menu.quit_requested; ++frame) {
        const auto due = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
        host.platform.poll_events();
        if (host.platform.input().quit_requested || !host.each_frame(frame)) {
            menu.quit_requested = true;
            break;
        }
        auto tel = host.renderer.telemetry();
        if (host.platform.width() >= 64u && host.platform.height() >= 64u &&
            (host.platform.width() != tel.width || host.platform.height() != tel.height)) {
            (void)host.renderer.resize(host.platform.width(), host.platform.height());
            tel = host.renderer.telemetry();
        }
        if (tel.width >= 64u && tel.height >= 64u) {
            host.size.width = tel.width;
            host.size.height = tel.height;
        }
        const auto& in = host.platform.input();
        if (in.keys_pressed[host.rules.presentation.bindings.key_pause] && menu.rebind_slot < 0) {
            menu.cursor = menu.page == 0 ? 1'000 : 0; // To "Leave", the last row
            menu.page = 0;
        }

        render::HudCanvas hud(host.size.width, host.size.height, &host.atlas);
        hud.add_rect(0.0f, 0.0f, static_cast<float>(host.size.width), static_cast<float>(host.size.height), 0.02f,
                     0.03f, 0.05f, 1.0f);
        step_and_draw_pause_menu(
            hud, host.size.width, host.size.height,
            std::clamp(static_cast<float>(host.rules.presentation.ui_scale_q8) / 256.0f, 1.0f, 1.75f), in,
            host.settings, menu, host.settings_file);
        apply_settings(host, menu);
        (void)host.renderer.upload_glyph_atlas(host.atlas);
        render::RenderFrameDesc picture{};
        picture.hud_vertices = hud.vertices();
        picture.render_shadows = false;
        picture.capture_screenshot_bmp_path.swap(host.picture_file);
        (void)host.renderer.render_frame(picture);
        std::this_thread::sleep_until(due); // Without vertical sync a menu would draw thousands of frames a second
    }
    menu.main_menu = menu.open = false;
    return frame;
}

} // namespace islwe::game
