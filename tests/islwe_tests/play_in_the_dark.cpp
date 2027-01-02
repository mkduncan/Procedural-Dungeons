#ifndef ISLWE_HEADLESS_ONLY
#include "test_harness.hpp"

#include "game_hud.hpp"
#include "infinite_world.hpp"
#include "lamp_words.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/hud_canvas.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace islwe::tests {
namespace {

using Rgb = std::array<double, 3>;

double luminance(const Rgb& c) {
    const auto linear = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(c[0]) + 0.7152 * linear(c[1]) + 0.0722 * linear(c[2]);
}

// The least contrast of a letter with what lies behind it, over a picture of one colour
double least_contrast(const std::vector<render::HudVertex>& v, const Rgb& picture) {
    double least = 1.0e9;
    for (std::size_t i = 0; i + 6u <= v.size(); i += 6u) {
        if (v[i].u < 0.0f) continue;
        const float x = 0.5f * (v[i].x + v[i + 2u].x), y = 0.5f * (v[i].y + v[i + 2u].y);
        Rgb letter = picture, behind = picture;
        for (std::size_t k = 0; k + 6u <= v.size(); k += 6u) {
            const auto& a = v[k];
            const auto& b = v[k + 2u];
            if (k != i && (a.u >= 0.0f || a.y != v[k + 1u].y || x < std::min(a.x, b.x) || x > std::max(a.x, b.x) ||
                           y < std::min(a.y, b.y) || y > std::max(a.y, b.y)))
                continue;
            const Rgb over{static_cast<double>(a.r), static_cast<double>(a.g), static_cast<double>(a.b)};
            for (std::size_t j = 0; j < 3u; ++j) {
                letter[j] += static_cast<double>(a.a) * (over[j] - letter[j]);
                if (k != i) behind[j] += static_cast<double>(a.a) * (over[j] - behind[j]);
            }
        }
        const double one = luminance(letter), other = luminance(behind);
        least = std::min(least, (std::max(one, other) + 0.05) / (std::min(one, other) + 0.05));
    }
    return least;
}

// The oil lasts, the flame gets smaller, and the game says so in time, each thing once
void the_lamp_burns_down() {
    runtime::InfiniteWorldStreamer st(seed128_from_u64(42ull, 0ull), 0u);
    float x = 16.384f, y = 12.32f, z = 16.384f;
    runtime::FpsControllerState ctrl{};
    for (int i = 0; i < 600; ++i)
        st.step_fps_controller(x, y, z, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 1.0f / 60.0f);
    const double minutes = 100.0 / (6.0 * (100.0 - static_cast<double>(ctrl.lamp_oil)));
    std::cout << "[7.90] a full lamp burns for " << minutes << " minutes\n";
    CHECK(ctrl.lantern_lit && minutes >= 45.0 && minutes < 60.0);
    const auto flame_at = [](float left) { return runtime::lamp_flame(left / runtime::kLampFullMinutes * 100.0f); };
    CHECK(flame_at(50.0f) == 1.0f && flame_at(15.1f) == 1.0f && flame_at(14.5f) < 0.75f && flame_at(2.5f) < 0.45f &&
          flame_at(0.1f) > 0.3f);

    const config::InputBindings keys{};
    game::LampTold told{};
    std::vector<std::string> said;
    for (const float full : {100.0f, 99.0f, 25.0f}) { // The last is what somebody gives who passes by
        for (float oil = full; oil > 0.0f; oil -= 0.05f)
            if (const auto words = game::lamp_in_words(told, oil, false, keys); !words.empty()) said.push_back(words);
        CHECK(told.help_s == 0.0f);
        if (const auto words = game::lamp_in_words(told, 0.0f, false, keys); !words.empty()) said.push_back(words);
        CHECK(game::lamp_in_words(told, 0.0f, false, keys).empty());
        CHECK((told.help_s > 0.0f) == (full == 100.0f)); // What to do in the dark it says once
        told.help_s = 0.0f;
    }
    const std::array words{"15 minutes", "3 minutes", "used up",   "15 minutes",
                           "3 minutes",  "used up",   "3 minutes", "used up"};
    CHECK(said.size() == words.size());
    for (std::size_t i = 0; i < std::min(said.size(), words.size()); ++i)
        CHECK_MSG(said[i].contains(words[i]), said[i]);
}

// Each text of the HUD can be read on black rock and on a fire, also with everything on the screen at once, and as
// large as the settings let it be
void texts_can_be_read() {
    world::World w{};
    runtime::InfiniteWorldStreamer streamer(seed128_from_u64(42ull, 0ull), 0u);
    text::GlyphAtlas512 atlas;
    double least_dark = 1.0e9, least_fire = 1.0e9;
    std::size_t letters = 0u;
    for (const auto& [width, height] : {std::pair{1280u, 720u}, std::pair{1920u, 1080u}}) {
        for (const auto& [hurt, ui_scale_q8] : {std::pair{0.0f, 256u}, {1.0f, 256u}, {0.0f, 448u}, {1.0f, 448u}}) {
            w.Omega.rules.presentation.ui_scale_q8 = static_cast<std::uint16_t>(ui_scale_q8);
            game::PlayState st{};
            st.controls_hint.active = true;
            st.user_settings.show_frame_times = ui_scale_q8 == 256u; // Larger, it lies over the cards beside it.
            st.fps_ctrl.damage_flash_s = hurt;
            st.fps_ctrl.health_hp = 30.0f;
            st.fps_ctrl.lamp_oil = 0.0f;
            st.lamp_told.help_s = 10.0f;
            for (const char* line : {"[LAMP] One", "[GAS] Two", "[ROCK] Three", "[ECHO] Four"})
                st.push_caption(line);
            streamer.teleport_to_chunk(0, 0, 0, st.lx, st.ly, st.lz, true);
            render::HudCanvas hud(width, height, &atlas);
            game::build_play_hud(hud, width, height, w, streamer, *streamer.ensure_plan(0, 0, 0), {}, {}, st, {}, 0.0f,
                                 0.0f, -1.0f);
            letters += static_cast<std::size_t>(
                std::ranges::count_if(hud.vertices(), [](const auto& v) { return v.u >= 0.0f; }) / 6);
            least_dark = std::min(least_dark, least_contrast(hud.vertices(), {0.0, 0.0, 0.0}));
            least_fire = std::min(least_fire, least_contrast(hud.vertices(), {1.0, 0.94, 0.78}));
        }
    }
    std::cout << "[7.91] " << letters << " letters, least contrast " << least_dark << " on black and " << least_fire
              << " on a fire\n";
    CHECK(letters > 1'000u && least_dark >= 4.5 && least_fire >= 4.5);
}

} // namespace

// 7.90 and 7.91 What a player can go by when it is dark
void play_in_the_dark() {
    the_lamp_burns_down();
    texts_can_be_read();
}

} // namespace islwe::tests
#endif
