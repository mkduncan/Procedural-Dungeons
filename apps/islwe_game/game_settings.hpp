#pragma once

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::game {

struct UserSettings {
    float master_vol{0.90f};
    float music_vol{0.55f};
    float ambience_vol{0.65f};
    float sfx_vol{0.90f};
    float voice_vol{0.95f};
    float fov_deg{66.0f};
    bool fullscreen{false};
    bool vsync{true};
    config::QualityTier quality_tier{config::QualityTier::High};
    bool quality_tier_explicit{false};
    std::uint16_t ui_scale_q8{256u};
    std::string locale{"en"};
    std::uint16_t flicker_cap_u16{5243u}; // <= 8%
    config::InputBindings bindings{};
};

struct PauseMenuState {
    bool open{false};
    int page{0};         // 0=Main, 1=Settings, 2=Controls
    int cursor{0};       // Keyboard highlight index on active page
    int rebind_slot{-1}; // >= 0 while awaiting a new key press for that action
    bool quit_requested{false};
    bool trigger_quicksave{false};
    bool trigger_quickload{false};
    bool renderer_dirty{false};
    bool bindings_dirty{false};
    std::string status_banner;
};

struct FrameTimeSummary {
    std::uint64_t frames{0};
    double p50_ms{0.0};
    double p99_ms{0.0};
    double sim_p50_ms{0.0};
    double render_p50_ms{0.0};
    double gpu_shadow_p50_ms{0.0};
    double gpu_main_p50_ms{0.0};
    double gpu_hud_p50_ms{0.0};
    std::string slowest_pass{"none"};
};

[[nodiscard]] std::uint64_t nearest_rank_percentile_u64(std::vector<std::uint64_t> samples, double pct);
[[nodiscard]] FrameTimeSummary
summarize_frame_times(const std::vector<std::uint64_t>& frame_us, const std::vector<std::uint64_t>& sim_us,
                      const std::vector<std::uint64_t>& render_us, const std::vector<std::uint64_t>& gpu_shadow_us,
                      const std::vector<std::uint64_t>& gpu_main_us, const std::vector<std::uint64_t>& gpu_hud_us);

[[nodiscard]] bool load_user_settings(const std::filesystem::path& path, UserSettings& out);
[[nodiscard]] bool save_user_settings(const std::filesystem::path& path, const UserSettings& settings);
void apply_user_settings_to_rules(const UserSettings& settings, config::RuleStack& rules);
void apply_user_settings_to_mixer(const UserSettings& settings, audio::Mixer& mixer) noexcept;
[[nodiscard]] platform::GamepadButtonMap make_gamepad_button_map(const config::InputBindings& b) noexcept;
[[nodiscard]] std::string format_vk_label(std::uint8_t vk);
[[nodiscard]] std::string format_mouse_btn_label(std::uint8_t btn);
[[nodiscard]] bool is_mouse_button_down(const platform::InputState& in, std::uint8_t btn) noexcept;
[[nodiscard]] bool is_mouse_button_pressed(const platform::InputState& in, std::uint8_t btn) noexcept;
[[nodiscard]] std::string format_fatal_startup_dialog_message(std::string_view phase, std::string_view detail,
                                                              render::VulkanInitFailureKind vk_failure,
                                                              std::uint32_t detected_api_version,
                                                              std::string_view log_path);

// Pure HudCanvas Pause & Settings & Key-Rebinding overlay (NEVER links ImmediateDeck, §2.2 #7, Part A §10)
void step_and_draw_pause_menu(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, float ui_sc,
                              const platform::InputState& in, UserSettings& settings, PauseMenuState& menu,
                              const std::filesystem::path& settings_path);

} // namespace islwe::game
