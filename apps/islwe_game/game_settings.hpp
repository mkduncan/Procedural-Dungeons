#pragma once

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::game {

// What the player had set where the command line gave another value for this start. settings.json keeps these values
// until the player changes the setting in the game.
struct OwnSettings {
    struct Quality {
        config::QualityTier tier{config::QualityTier::High};
        bool is_explicit{false};
    };
    std::optional<Quality> quality;
    std::optional<std::uint16_t> ui_scale_q8;
    std::optional<std::string> locale;
    std::optional<std::uint16_t> flicker_cap_u16;
    std::optional<config::InputBindings> bindings;
};

struct UserSettings {
    float master_vol{0.90f};
    float music_vol{0.55f};
    float ambience_vol{0.65f};
    float sfx_vol{0.90f};
    float voice_vol{0.95f};
    float fov_deg{66.0f};
    bool fullscreen{false};
    bool vsync{true};
    bool controls_hint_seen{false};
    std::uint8_t first_session_guide_step{0u}; // GuideStep; 3 = finished or switched off
    bool show_frame_times{false};
    config::QualityTier quality_tier{config::QualityTier::High};
    bool quality_tier_explicit{false};
    std::uint8_t render_scale_pct{0u}; // 0 = tier default (Auto), else 50..100 explicit percent
    std::string preferred_gpu;         // Empty = Auto (best available Vulkan 1.2+ device)
    std::uint16_t ui_scale_q8{256u};
    std::string locale{"en"};
    std::uint16_t flicker_cap_u16{5243u}; // <= 8%
    config::InputBindings bindings{};
    OwnSettings own;

    // Changes a binding now and, where the command line gave its own key map, in the player's saved one too.
    template <typename Edit> void edit_bindings(Edit&& edit) {
        edit(bindings);
        if (own.bindings) edit(*own.bindings);
    }
};

// Remembers the player's own value of every setting that differs from `before`, the settings without the command line.
void keep_own_settings(const UserSettings& before, UserSettings& settings);

// One row of the start screen's list of expeditions.
struct ExpeditionChoice {
    std::filesystem::path dir;
    std::string label;
    std::string age;
};

struct PauseMenuState {
    static constexpr std::size_t kMaxExpeditionRows = 10u;
    static constexpr int kNewExpeditionPage = 4;
    bool open{false};
    bool startup_prompt{false};
    std::vector<ExpeditionChoice> expeditions; // Last played first
    std::filesystem::path continue_dir;        // The chosen expedition; empty for the last played
    int page{0};                               // 0=Main, 1=Settings, 2=Controls, 3=Expeditions, 4=New expedition?
    int cursor{0};                             // Keyboard highlight index on active page
    int rebind_slot{-1};                       // >= 0 while awaiting a new key press for that action
    bool quit_requested{false};
    bool trigger_continue{false};
    bool trigger_quicksave{false};
    bool trigger_quickload{false};
    bool renderer_dirty{false};
    bool bindings_dirty{false};
    bool gpu_restart_required{false};
    bool mouse_pos_initialized{false};
    float last_mouse_x{0.0f};
    float last_mouse_y{0.0f};
    std::vector<std::string> available_gpus;
    std::string status_banner;
};

struct ControlsHintConfig {
    static constexpr std::uint64_t kMinVisibleFrames = 60u;
    static constexpr std::uint64_t kMaxVisibleFrames = 480u;
    static constexpr float kMinVisibleSeconds = 10.0f;
};

struct ControlsHintState {
    bool active{false};
    std::uint64_t shown_frames{0};
    float shown_seconds{0.0f};
};

[[nodiscard]] bool advance_controls_hint(ControlsHintState& state, float frame_dt_s, bool paused) noexcept;

struct MouseCapturePauseInput {
    bool pause_key_pressed{false};
    bool capture_toggle_key_pressed{false};
    bool lmb_pressed{false};
    bool offscreen{false};
    bool mouse_captured{false};
    bool pause_menu_open{false};
    int pause_menu_page{0};
    int pause_menu_rebind_slot{-1};
    bool startup_prompt{false};
};

struct MouseCapturePauseAction {
    bool set_capture{false};
    bool capture_value{false};
    bool suppress_click_actions{false};
    bool open_pause_menu{false};
    bool close_pause_menu{false};
    bool return_to_pause_main_page{false};
    bool ask_new_expedition{false};
    bool released_by_escape{false};
};

[[nodiscard]] MouseCapturePauseAction evaluate_mouse_capture_and_pause(const MouseCapturePauseInput& in) noexcept;

struct FrameTimeSummary {
    std::uint64_t frames{0};
    std::uint64_t sim_steps_20hz{0};
    double p50_ms{0.0};
    double p99_ms{0.0};
    double max_ms{0.0};
    std::uint64_t frames_over_100ms{0};
    std::uint64_t chunk_border_crossings{0};
    double chunk_cross_max_ms{0.0};
    std::uint64_t worst_frame_index{0};
    std::string worst_frame_pass{"none"};
    double sim_p50_ms{0.0};
    double sim_input_p50_ms{0.0};
    double sim_movement_p50_ms{0.0};
    double sim_creatures_p50_ms{0.0};
    double sim_world_p50_ms{0.0};
    double sim_audio_p50_ms{0.0};
    double render_p50_ms{0.0};
    double render_record_p50_ms{0.0};
    double render_submit_p50_ms{0.0};
    double render_wait_display_p50_ms{0.0};
    double gpu_shadow_p50_ms{0.0};
    double gpu_main_p50_ms{0.0};
    double gpu_hud_p50_ms{0.0};
    std::string slowest_pass{"none"};
};

struct FrameTimeSamples {
    std::uint64_t sim_steps_20hz{0};
    std::uint64_t chunk_border_crossings{0};
    std::uint64_t chunk_cross_max_us{0};
    std::vector<std::uint64_t> frame_us;
    std::vector<std::uint64_t> sim_us;
    std::vector<std::uint64_t> render_us;
    std::vector<std::uint64_t> sim_input_us;
    std::vector<std::uint64_t> sim_movement_us;
    std::vector<std::uint64_t> sim_creatures_us;
    std::vector<std::uint64_t> sim_world_us;
    std::vector<std::uint64_t> sim_audio_us;
    std::vector<std::uint64_t> render_record_us;
    std::vector<std::uint64_t> render_submit_us;
    std::vector<std::uint64_t> render_wait_display_us;
    std::vector<std::uint64_t> gpu_shadow_us;
    std::vector<std::uint64_t> gpu_main_us;
    std::vector<std::uint64_t> gpu_hud_us;
};

struct ChunkTierTask {
    ChunkCoord3D chunk{};
    world::RealizationTier tier{world::RealizationTier::R0};
};

struct ChunkSyncTask {
    ChunkCoord3D chunk{};
    std::uint64_t due_tick{0};
};

// Deterministic simulation-tick chunk-crossing queue so live 20 Hz ticks join neighbor chunks
// on fixed simulation ticks regardless of background worker completion timing.
class ChunkWorldSyncQueue {
public:
    static constexpr std::uint64_t kDefaultSyncLeadTicks = 20u;
    static constexpr std::uint64_t kDefaultSyncSpacingTicks = 2u;

    void clear() noexcept {
        tier_tasks_.clear();
        sync_chunks_.clear();
        sync_tasks_.clear();
    }

    void enqueue_crossing(ChunkCoord3D prev_c, ChunkCoord3D cur_c, std::uint64_t current_tick = 0u);

    [[nodiscard]] std::vector<ChunkTierTask> pop_tier_batch(std::size_t max_count);

    // Pops only front entries whose due_tick <= current_tick (never skips an unready front entry).
    [[nodiscard]] std::vector<ChunkCoord3D> pop_due_sync_chunks(std::uint64_t current_tick, std::size_t max_count = 1u);

    // Pops all queued sync chunks in deterministic (due_tick ASC, chunk ASC) order.
    [[nodiscard]] std::vector<ChunkCoord3D> pop_all_sync_chunks();

    template <typename ReadyPred>
    [[nodiscard]] std::vector<ChunkCoord3D> pop_ready_sync_chunks(std::size_t max_count, ReadyPred&& is_ready) {
        std::vector<ChunkCoord3D> out;
        if (sync_tasks_.empty()) return out;
        const std::size_t limit = (max_count == 0u) ? sync_tasks_.size() : max_count;
        auto it = sync_tasks_.begin();
        while (it != sync_tasks_.end() && out.size() < limit) {
            if (is_ready(it->chunk)) {
                out.push_back(it->chunk);
                it = sync_tasks_.erase(it);
            } else {
                ++it;
            }
        }
        rebuild_sync_chunks();
        return out;
    }

    [[nodiscard]] const std::vector<ChunkCoord3D>& pending_sync_chunks() const noexcept { return sync_chunks_; }
    [[nodiscard]] const std::vector<ChunkSyncTask>& pending_sync_tasks() const noexcept { return sync_tasks_; }
    [[nodiscard]] std::size_t pending_tier_count() const noexcept { return tier_tasks_.size(); }
    [[nodiscard]] std::size_t pending_sync_count() const noexcept { return sync_tasks_.size(); }
    [[nodiscard]] bool empty() const noexcept { return tier_tasks_.empty() && sync_tasks_.empty(); }

private:
    void rebuild_sync_chunks() {
        sync_chunks_.clear();
        sync_chunks_.reserve(sync_tasks_.size());
        for (const auto& t : sync_tasks_) {
            sync_chunks_.push_back(t.chunk);
        }
    }

    std::vector<ChunkTierTask> tier_tasks_;
    std::vector<ChunkCoord3D> sync_chunks_;
    std::vector<ChunkSyncTask> sync_tasks_;
};

[[nodiscard]] std::uint64_t nearest_rank_percentile_u64(std::vector<std::uint64_t> samples, double pct);
[[nodiscard]] FrameTimeSummary
summarize_frame_times(const std::vector<std::uint64_t>& frame_us, const std::vector<std::uint64_t>& sim_us,
                      const std::vector<std::uint64_t>& render_us, const std::vector<std::uint64_t>& gpu_shadow_us,
                      const std::vector<std::uint64_t>& gpu_main_us, const std::vector<std::uint64_t>& gpu_hud_us);
[[nodiscard]] FrameTimeSummary summarize_frame_times(const FrameTimeSamples& samples);

[[nodiscard]] std::uint8_t clamp_render_scale_pct(std::int64_t raw_pct) noexcept;
[[nodiscard]] std::uint16_t render_scale_pct_to_q8(std::uint8_t pct, config::QualityTier fallback_tier) noexcept;
[[nodiscard]] std::uint8_t step_render_scale_pct(std::uint8_t current_pct, int delta) noexcept;
[[nodiscard]] std::string format_gpu_choice_label(std::string_view preferred_gpu,
                                                  const std::vector<std::string>& available_gpus);
[[nodiscard]] std::string cycle_preferred_gpu(std::string_view current, const std::vector<std::string>& available_gpus,
                                              int delta);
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
