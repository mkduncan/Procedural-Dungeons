#pragma once

#include "first_session_guide.hpp"
#include "frame_time_overlay.hpp"
#include "game_saves.hpp"
#include "game_settings.hpp"
#include "infinite_world.hpp"

#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/world/channels.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace islwe::game {

struct CaptionEntry {
    std::string text;
    float age_s{0.0f};
    float ttl_s{8.0f};
};

struct PlayState {
    float lx{16.384f}, ly{12.32f}, lz{16.384f};
    float prev_lx{16.384f}, prev_ly{12.32f}, prev_lz{16.384f};
    float yaw{0.0f}, pitch{-0.05f};
    runtime::FpsControllerState fps_ctrl{};
    runtime::LocalEnvironmentSample last_env{};
    bool paused{false};
    bool prefer_natural_voice{false}; // Default built-in Q16.16 Klatt; Shift+V / --natural-voice opts into OS SAPI5
    bool expanded_radar{false};
    bool crouch_latched{false};
    bool crawl_latched{false};
    bool sprint_latched{false};
    bool climb_latched{false};
    bool qa_stance_override{false};
    bool qa_crouch{false};
    bool qa_crawl{false};
    int shade_mode{0}; // 0=Lit, 1=Normals, 2=Albedo, 3=Depth, 4=LOD (F6 cycle, AP7-D17)
    std::int64_t radar_slice_dy{0};
    float hoist_sfx_cd{0.0f};
    float gate_sfx_cd{0.0f};
    float surge_sfx_cd{0.0f};
    std::filesystem::path saves_dir;
    std::filesystem::path expedition_dir; // Empty until a new expedition is saved for the first time
    std::filesystem::path save_file_path; // F5 and F9
    bool save_file_is_world_file{false};  // Started with --world: quitting saves to that file as well
    std::filesystem::path settings_file_path;
    std::string continue_message;
    std::string gpu_message;
    std::uint64_t autosave_count{0u};
    double autosave_timer_s{0.0};
    double autosave_interval_s{static_cast<double>(kDefaultAutosaveIntervalSeconds)};
    UserSettings user_settings{};
    ControlsHintState controls_hint{};
    FirstSessionGuideState first_session_guide{};
    bool hammer_hit_rock_this_frame{false};
    PauseMenuState pause_menu{};
    FrameTimeOverlayTracker frametime_overlay{};
    bool world_loaded_this_frame{false};
    OperatingProfile operating_profile{OperatingProfile::ULive};
    std::vector<std::string> mounted_mod_ids;
    std::string caption{"WASD Move | E Interact | H/R Hammer/Mine | K/X Breadcrumb/Beacon | 1-4 Craft/Shore | V Voice "
                        "| F5/F9 Save/Load | ESC Menu"};
    std::vector<CaptionEntry> caption_queue;
    ChunkCoord3D prev_acoustics_chunk{999999, 999999, 999999};
    ChunkWorldSyncQueue chunk_sync_queue{};
    std::uint32_t step_cycle{0u};
    std::uint32_t music_section{0u};
    float music_timer_s{0.0f};
    float drip_timer_s{1.8f};
    float geology_timer_s{7.5f};
    float waterfall_timer_s{0.2f};
    float env_ambience_timer_s{1.2f};
    std::uint8_t env_ambience_cursor{0u};
    float piezo_flash{0.0f};
    std::uint32_t nhpp_rng{0x9E3779B9u};
    std::uint64_t frame_num{0};
    float max_look_delta_rad{0.0f};

    float next_nhpp_u01() noexcept {
        nhpp_rng ^= nhpp_rng << 13;
        nhpp_rng ^= nhpp_rng >> 17;
        nhpp_rng ^= nhpp_rng << 5;
        return static_cast<float>(nhpp_rng & 0xFFFFu) / 65535.0f;
    }

    void push_caption(std::string_view msg, float ttl_s = 8.0f) {
        if (msg.empty()) return;
        caption = std::string(msg);
        if (!caption_queue.empty() && caption_queue.back().text == caption) {
            caption_queue.back().age_s = 0.0f;
            caption_queue.back().ttl_s = ttl_s;
            return;
        }
        caption_queue.push_back(CaptionEntry{caption, 0.0f, ttl_s});
        while (caption_queue.size() > 4u) {
            caption_queue.erase(caption_queue.begin());
        }
    }

    void tick_captions(float dt_s) noexcept {
        for (auto& c : caption_queue)
            c.age_s += dt_s;
        while (caption_queue.size() > 1u && caption_queue.front().age_s >= caption_queue.front().ttl_s) {
            caption_queue.erase(caption_queue.begin());
        }
    }
};

[[nodiscard]] inline Vec3Mm player_mm(const runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    const ChunkCoord3D c = streamer.origin_chunk();
    return Vec3Mm{c.x * kChunkExtentMm + std::llround(static_cast<double>(st.lx) * 1000.0),
                  c.y * kChunkExtentMm + std::llround(static_cast<double>(st.ly) * 1000.0),
                  c.z * kChunkExtentMm + std::llround(static_cast<double>(st.lz) * 1000.0)};
}

void build_play_hud(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, const world::World& w,
                    runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                    const runtime::LocalEnvironmentSample& env, const simulation::SafetyLampReading& lamp,
                    PlayState& st, const platform::InputState& in, float look_dx, float look_dy, float look_dz);

} // namespace islwe::game
