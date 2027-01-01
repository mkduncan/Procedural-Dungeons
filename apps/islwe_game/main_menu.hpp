#pragma once

#include "game_settings.hpp"
#include "islwe/config/config.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/text/text_shaper.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>

namespace islwe::game {

// What the main menu works with. It comes before the world, so that the world can be the one that the player chooses.
struct MainMenuHost {
    platform::Platform& platform;
    render::VulkanRenderer& renderer;
    render::RendererInitOptions& size; // The window of the player can change it
    text::GlyphAtlas512& atlas;
    config::RuleStack& rules;
    UserSettings& settings;
    const std::filesystem::path& settings_file;
    std::filesystem::path& picture_file;                 // Unless it is empty, the next frame is written to it
    std::function<bool(std::uint64_t frame)> each_frame; // Before a frame; false ends the menu
};

// Shows the main menu until the player has chosen, and returns how many frames it took. The choice is in `menu`:
// `trigger_continue` with `continue_dir`, `trigger_new_expedition` with `new_seed`, or `quit_requested`.
std::uint64_t run_main_menu(const MainMenuHost& host, PauseMenuState& menu, std::uint64_t first_frame);

} // namespace islwe::game
