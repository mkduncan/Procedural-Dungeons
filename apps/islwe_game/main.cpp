#include "game_cli_modes.hpp"
#include "game_hud.hpp"
#include "game_saves.hpp"
#include "game_settings.hpp"
#include "hit_marks.hpp"
#include "infinite_world.hpp"
#include "loopback_server.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/tools/tools_common.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// NOTE: islwe_game MUST NEVER include or link islwe/ui/immediate_deck.hpp (§1.1 #7, §14.1 #3).

namespace {

using namespace islwe;
using game::PlayState;

volatile std::sig_atomic_t g_play_quit_signal = 0;

// Non-authoritative background music phrase synthesizer so live 20 Hz ticks never stall ~28 ms
// composing procedural cultural music on the main thread (v3.3.1 PR 1, Fix E2).
class AsyncMusicComposer {
public:
    AsyncMusicComposer() = default;
    ~AsyncMusicComposer() { jobs_.wait_idle(); }

    AsyncMusicComposer(const AsyncMusicComposer&) = delete;
    AsyncMusicComposer& operator=(const AsyncMusicComposer&) = delete;

    [[nodiscard]] bool busy_or_ready() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return in_flight_ || ready_;
    }

    void request(const WorldKey& wk, media::audio::MusicCulture cult, WorldTime now, std::uint32_t section,
                 std::int32_t energy, std::int32_t danger, float next_timer_s) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (in_flight_ || ready_) return;
            in_flight_ = true;
        }
        jobs_.enqueue([this, wk, cult, now, section, energy, danger, next_timer_s]() {
            auto phr = media::audio::compose_cultural_music(wk, cult, now, section, energy, danger, 7600u);
            std::lock_guard<std::mutex> lk(mtx_);
            pcm_stereo_ = std::move(phr.pcm_stereo);
            next_timer_s_ = next_timer_s;
            ready_ = true;
            in_flight_ = false;
        });
    }

    [[nodiscard]] bool take_ready(std::vector<float>& out_pcm, float& out_next_timer_s) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!ready_) return false;
        out_pcm = std::move(pcm_stereo_);
        pcm_stereo_.clear();
        out_next_timer_s = next_timer_s_;
        ready_ = false;
        return true;
    }

private:
    JobSystem jobs_{2u, true};
    mutable std::mutex mtx_;
    bool in_flight_{false};
    bool ready_{false};
    std::vector<float> pcm_stereo_;
    float next_timer_s_{7.0f};
};

void handle_play_quit_signal(int /*sig*/) noexcept {
    g_play_quit_signal = 1;
}

std::string get_env_string(const char* name) {
#ifdef _WIN32
    char* val = nullptr;
    std::size_t len = 0;
    std::string out;
    if (_dupenv_s(&val, &len, name) == 0 && val != nullptr) {
        out.assign(val);
    }
    std::free(val);
    return out;
#else
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string{};
#endif
}

std::string sanitize_log_line(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\r' || ch == '\n') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string sanitize_log_detail(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\r' || ch == '\n') {
            out.push_back(' ');
        } else if (ch == '"') {
            out.push_back('\'');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

class StartupLogger {
public:
    explicit StartupLogger(const tools::CliArgs& args) : t0_us_(platform::Platform::monotonic_time_us()) {
        if (args.has("startup-log")) {
            path_ = args.get("startup-log", "");
        } else {
            const std::string env_path = get_env_string("ISLWE_STARTUP_LOG");
            if (!env_path.empty()) {
                path_ = env_path;
            } else {
                path_ = tools::default_user_data_dir() / "startup.log";
            }
        }
        std::error_code ec;
        if (path_.has_parent_path()) {
            std::filesystem::create_directories(path_.parent_path(), ec);
        }
        ofs_.open(path_, std::ios::binary | std::ios::trunc);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

    void log_phase(std::string_view phase, std::string_view status, std::string_view detail = {}) {
        if (!ofs_) return;
        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const std::uint64_t ms = (now_us >= t0_us_) ? ((now_us - t0_us_) / 1000u) : 0u;
        ofs_ << "[+" << ms << "ms] phase=" << phase << " status=" << status;
        if (!detail.empty()) {
            ofs_ << " " << sanitize_log_line(detail);
        }
        ofs_ << "\n";
        ofs_.flush();
    }

    void finalize(int exit_code, std::uint64_t frames_rendered, std::string_view reason = {},
                  const platform::RawMouseTelemetry* raw_mouse = nullptr, float max_look_delta_rad = 0.0f,
                  const game::FrameTimeSummary* frame_stats = nullptr) {
        if (finalized_) return;
        finalized_ = true;
        const std::uint64_t abs_pkts = raw_mouse ? raw_mouse->abs_packets : 0u;
        const std::uint64_t rel_pkts = raw_mouse ? raw_mouse->rel_packets : 0u;
        const std::string handles = raw_mouse ? raw_mouse->format_device_handles() : std::string("none");
        char look_buf[32];
        std::snprintf(look_buf, sizeof(look_buf), "%.4f", static_cast<double>(max_look_delta_rad));
        char timing_buf[1024];
        std::snprintf(
            timing_buf, sizeof(timing_buf),
            "frame_time_p50_ms=%.3f frame_time_p99_ms=%.3f frame_time_max_ms=%.3f frames_over_100ms=%llu "
            "chunk_border_crossings=%llu chunk_cross_max_ms=%.3f worst_frame_index=%llu worst_frame_pass=\"%s\" "
            "sim_p50_ms=%.3f render_p50_ms=%.3f "
            "gpu_shadow_p50_ms=%.3f gpu_main_p50_ms=%.3f gpu_hud_p50_ms=%.3f "
            "sim_steps_20hz=%llu sim_input_p50_ms=%.3f sim_movement_p50_ms=%.3f "
            "sim_creatures_p50_ms=%.3f sim_world_p50_ms=%.3f sim_audio_p50_ms=%.3f "
            "render_record_p50_ms=%.3f render_submit_p50_ms=%.3f render_wait_display_p50_ms=%.3f",
            frame_stats ? frame_stats->p50_ms : 0.0, frame_stats ? frame_stats->p99_ms : 0.0,
            frame_stats ? frame_stats->max_ms : 0.0,
            static_cast<unsigned long long>(frame_stats ? frame_stats->frames_over_100ms : 0u),
            static_cast<unsigned long long>(frame_stats ? frame_stats->chunk_border_crossings : 0u),
            frame_stats ? frame_stats->chunk_cross_max_ms : 0.0,
            static_cast<unsigned long long>(frame_stats ? frame_stats->worst_frame_index : 0u),
            (frame_stats ? sanitize_log_detail(frame_stats->worst_frame_pass) : std::string("none")).c_str(),
            frame_stats ? frame_stats->sim_p50_ms : 0.0, frame_stats ? frame_stats->render_p50_ms : 0.0,
            frame_stats ? frame_stats->gpu_shadow_p50_ms : 0.0, frame_stats ? frame_stats->gpu_main_p50_ms : 0.0,
            frame_stats ? frame_stats->gpu_hud_p50_ms : 0.0,
            static_cast<unsigned long long>(frame_stats ? frame_stats->sim_steps_20hz : 0u),
            frame_stats ? frame_stats->sim_input_p50_ms : 0.0, frame_stats ? frame_stats->sim_movement_p50_ms : 0.0,
            frame_stats ? frame_stats->sim_creatures_p50_ms : 0.0, frame_stats ? frame_stats->sim_world_p50_ms : 0.0,
            frame_stats ? frame_stats->sim_audio_p50_ms : 0.0, frame_stats ? frame_stats->render_record_p50_ms : 0.0,
            frame_stats ? frame_stats->render_submit_p50_ms : 0.0,
            frame_stats ? frame_stats->render_wait_display_p50_ms : 0.0);
        const std::string slowest_pass = frame_stats ? sanitize_log_detail(frame_stats->slowest_pass) : "none";
        std::string detail = "exit_code=" + std::to_string(exit_code);
        detail += " frames_rendered=" + std::to_string(frames_rendered);
        detail += " " + std::string(timing_buf);
        detail += " slowest_pass=\"" + slowest_pass + "\"";
        detail += " raw_abs_packets=" + std::to_string(abs_pkts);
        detail += " raw_rel_packets=" + std::to_string(rel_pkts);
        detail += " raw_device_handles=\"" + sanitize_log_detail(handles) + "\"";
        detail += " max_look_delta_rad=" + std::string(look_buf);
        if (!reason.empty()) {
            detail += " reason=\"" + sanitize_log_detail(reason) + "\"";
        }
        log_phase("exit", exit_code == 0 ? "ok" : "error", detail);
    }

    static void vulkan_phase_cb(void* user_data, const char* phase, bool ok, const char* detail) {
        if (!user_data || !phase) return;
        static_cast<StartupLogger*>(user_data)->log_phase(phase, ok ? "ok" : "error", detail ? detail : "");
    }

private:
    std::uint64_t t0_us_{0};
    std::filesystem::path path_;
    std::ofstream ofs_;
    bool finalized_{false};
};

int report_fatal_startup_error(StartupLogger& log, std::string_view phase, std::string_view message,
                               bool suppress_dialog, std::uint64_t frames_rendered = 0u, int exit_code = 1,
                               render::VulkanInitFailureKind vk_failure = render::VulkanInitFailureKind::None,
                               std::uint32_t detected_api_version = 0u) {
    const std::string clean_msg = sanitize_log_detail(message);
    const std::string log_path_s = log.path().string();
    const std::string dialog_body =
        game::format_fatal_startup_dialog_message(phase, clean_msg, vk_failure, detected_api_version, log_path_s);
    const std::string clean_dialog = sanitize_log_detail(dialog_body);
    log.log_phase(phase, "error", "error=\"" + clean_msg + "\" dialog_message=\"" + clean_dialog + "\"");
    log.finalize(exit_code, frames_rendered, clean_msg);
    std::cerr << "[islwe_game] Fatal startup error (" << phase << "): " << dialog_body << "\n";
    (void)platform::show_fatal_error_dialog("Procedural Dungeons — Startup Error", dialog_body, suppress_dialog);
    return exit_code;
}

void render_loading_screen_frame(render::VulkanRenderer& vk, const render::RendererInitOptions& ropts,
                                 text::GlyphAtlas512& atlas, std::string_view subtitle, float progress_01) {
    if (!vk.initialized()) return;
    const float w = static_cast<float>(ropts.width);
    const float h = static_cast<float>(ropts.height);
    const float box_w = std::min(620.0f, std::max(280.0f, w - 48.0f));
    const float box_h = 152.0f;
    const float x0 = (w - box_w) * 0.5f;
    const float y0 = (h - box_h) * 0.5f;

    render::HudCanvas hud(ropts.width, ropts.height, &atlas);
    hud.add_rect(0.0f, 0.0f, w, h, 0.02f, 0.03f, 0.05f, 1.0f);
    hud.add_rect(x0, y0, box_w, box_h, 0.05f, 0.07f, 0.11f, 0.96f);
    hud.add_rect_outline(x0, y0, box_w, box_h, 2.0f, 0.72f, 0.62f, 0.36f, 0.95f);
    hud.add_text(x0 + 28.0f, y0 + 26.0f, 1.55f, "PROCEDURAL DUNGEONS", 0.96f, 0.92f, 0.80f, 1.0f);
    hud.add_text(x0 + 28.0f, y0 + 68.0f, 1.05f, subtitle, 0.80f, 0.88f, 0.96f, 1.0f);

    const float bar_x = x0 + 28.0f;
    const float bar_y = y0 + 108.0f;
    const float bar_w = box_w - 56.0f;
    const float bar_h = 16.0f;
    hud.add_rect(bar_x, bar_y, bar_w, bar_h, 0.10f, 0.12f, 0.17f, 1.0f);
    const float fill = std::clamp(progress_01, 0.0f, 1.0f);
    if (fill > 0.0f) {
        hud.add_rect(bar_x + 2.0f, bar_y + 2.0f, (bar_w - 4.0f) * fill, bar_h - 4.0f, 0.36f, 0.76f, 0.68f, 1.0f);
    }
    hud.add_rect_outline(bar_x, bar_y, bar_w, bar_h, 1.0f, 0.45f, 0.62f, 0.74f, 0.90f);

    (void)vk.upload_glyph_atlas(atlas);
    render::RenderFrameDesc frame{};
    frame.hud_vertices = hud.vertices();
    frame.render_shadows = false;
    (void)vk.render_frame(frame);
}

struct PlaySfxBank {
    std::array<std::vector<float>, 4> step_stone;
    std::array<std::vector<float>, 4> drips;
    std::vector<float> step_wood;
    std::vector<float> step_iron;
    std::vector<float> step_mycelium;
    std::vector<float> wade_slosh;
    std::vector<float> plunge;
    std::vector<float> hard_impact;
    std::vector<float> rock_pop;
    std::vector<float> crystal_chime;
    std::vector<float> iron_gate;
    std::vector<float> piton;
    std::vector<float> cart_roll;
    std::vector<float> flare_hiss;
    std::vector<float> blast;
    std::vector<float> shaft_moan;
    std::vector<float> stalker_roar;
    std::vector<float> cricket;
    std::vector<float> bat_sonar;
    std::array<std::vector<float>, 7> nhpp_ambiences; // All 7 AmbienceFamily NHPP clips (§15.1, AP6-D31)
};

// Deterministic Q16.16 trig/exp2 helpers (zero <cmath> transcendentals in apps/islwe_game/main.cpp)
inline float game_det_sin_f(float rad) noexcept {
    const auto q = static_cast<std::int64_t>(std::floor(static_cast<double>(rad) * 65536.0 + 0.5));
    return static_cast<float>(math::sin_q16(q)) * (1.0f / 65536.0f);
}
inline float game_det_cos_f(float rad) noexcept {
    const auto q = static_cast<std::int64_t>(std::floor(static_cast<double>(rad) * 65536.0 + 0.5));
    return static_cast<float>(math::cos_q16(q)) * (1.0f / 65536.0f);
}
inline float game_det_hypot_f(float a, float b) noexcept {
    return std::sqrt(a * a + b * b);
}
inline float game_det_db_to_linear(std::int32_t delta_db) noexcept {
    // 10^(delta_db / 20) = 2^(delta_db * log2(10) / 20), log2(10) * 65536 = 217706
    const std::int64_t exp2_arg_q16 = floor_div(static_cast<std::int64_t>(delta_db) * 217706LL, 20LL);
    return static_cast<float>(math::exp2_q16(exp2_arg_q16)) * (1.0f / 65536.0f);
}

// Synthesizes 12 Coupled PBR Material Classes + mat.glacial_ice into a 4x4 GPU texture atlas (§5.2, §13.2, AP6-D28)
void upload_game_pbr_atlas_13(render::VulkanRenderer& vk, const WorldKey& wk, std::uint32_t req_tile_size,
                              JobSystem* jobs = nullptr) {
    const std::uint32_t tile = (req_tile_size >= 256u) ? 256u : ((req_tile_size >= 128u) ? 128u : 64u);
    const std::uint32_t atlas_w = tile * 4u;
    const std::uint32_t atlas_h = tile * 4u;
    std::vector<std::uint8_t> albedo_ao(static_cast<std::size_t>(atlas_w) * atlas_h * 4u, 255u);
    std::vector<std::uint8_t> nrm_rm(static_cast<std::size_t>(atlas_w) * atlas_h * 4u, 128u);

    auto copy_tile = [&](std::uint8_t slot, const media::materials::PbrMaps& pbr) {
        const std::uint32_t ox = (static_cast<std::uint32_t>(slot) % 4u) * tile;
        const std::uint32_t oy = (static_cast<std::uint32_t>(slot) / 4u) * tile;
        for (std::uint32_t y = 0; y < tile; ++y) {
            const std::size_t src_row = static_cast<std::size_t>(y) * tile * 4u;
            const std::size_t dst_row = (static_cast<std::size_t>(oy + y) * atlas_w + ox) * 4u;
            std::copy_n(pbr.albedo_ao_rgba8.data() + src_row, static_cast<std::size_t>(tile) * 4u,
                        albedo_ao.data() + dst_row);
            std::copy_n(pbr.normal_rough_metal_rgba8.data() + src_row, static_cast<std::size_t>(tile) * 4u,
                        nrm_rm.data() + dst_row);
        }
    };

    std::array<media::materials::PbrMaps, 13> tiles{};
    auto build_tile = [&](std::size_t idx) {
        if (idx < 12u) {
            tiles[idx] = media::materials::synthesize_pbr_material(
                wk, static_cast<media::materials::MaterialClass>(idx), tile, 0u);
        } else {
            tiles[12] = media::materials::synthesize_glacial_ice_material(wk, tile, 0u);
        }
    };
    if (jobs != nullptr && jobs->worker_count() > 1u) {
        jobs->parallel_for_deterministic(13u, build_tile);
    } else {
        for (std::size_t idx = 0u; idx < 13u; ++idx) {
            build_tile(idx);
        }
    }
    for (std::uint8_t c = 0; c < 12u; ++c) {
        copy_tile(c, tiles[c]);
    }
    for (std::uint8_t c = 12u; c < 16u; ++c) {
        copy_tile(c, tiles[12]);
    }
    (void)vk.upload_pbr_textures(atlas_w, atlas_h, albedo_ao.data(), nrm_rm.data());
}

PlaySfxBank build_play_sfx_bank(const WorldKey& wk, JobSystem* jobs = nullptr, bool include_ambiences = false,
                                std::vector<float>* out_air_bed = nullptr) {
    PlaySfxBank b{};
    const bool build_air_bed = include_ambiences && (out_air_bed != nullptr);
    const std::size_t task_count = 25u + (include_ambiences ? (7u + (build_air_bed ? 1u : 0u)) : 0u);
    auto run_task = [&](std::size_t idx) {
        switch (idx) {
        case 0u:
            b.step_stone[0] =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.5f, 130u, 11u).pcm_mono;
            break;
        case 1u:
            b.step_stone[1] =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.8f, 135u, 12u).pcm_mono;
            break;
        case 2u:
            b.step_stone[2] =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.2f, 125u, 13u).pcm_mono;
            break;
        case 3u:
            b.step_stone[3] =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 4.0f, 140u, 14u).pcm_mono;
            break;
        case 4u:
            b.drips[0] = media::audio::synthesize_water(wk, 1.2f, 220u, 21u);
            break;
        case 5u:
            b.drips[1] = media::audio::synthesize_water(wk, 2.0f, 240u, 22u);
            break;
        case 6u:
            b.drips[2] = media::audio::synthesize_water(wk, 3.1f, 260u, 23u);
            break;
        case 7u:
            b.drips[3] = media::audio::synthesize_water(wk, 4.4f, 280u, 24u);
            break;
        case 8u:
            b.step_wood =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 1.1f, 120u, 2u)
                    .pcm_mono;
            break;
        case 9u:
            b.step_iron =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.5f, 140u, 3u).pcm_mono;
            break;
        case 10u:
            b.step_mycelium = media::audio::synthesize_organic(wk, 3u, 240u, 30u);
            break;
        case 11u:
            b.wade_slosh = media::audio::synthesize_water(wk, 3.1f, 220u, 4u);
            break;
        case 12u:
            b.plunge = media::audio::synthesize_water(wk, 1.4f, 540u, 5u);
            break;
        case 13u:
            b.hard_impact =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 1.4f, 340u, 6u)
                    .pcm_mono;
            break;
        case 14u:
            b.rock_pop =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 2.8f, 280u, 31u)
                    .pcm_mono;
            break;
        case 15u:
            b.crystal_chime =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::CrystalChime, 4.0f, 480u, 32u).pcm_mono;
            break;
        case 16u:
            b.iron_gate =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.0f, 380u, 7u).pcm_mono;
            break;
        case 17u:
            b.piton =
                media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 3.4f, 220u, 33u).pcm_mono;
            break;
        case 18u:
            b.cart_roll = media::audio::synthesize_scrape(wk, 3.6f, 480u, 8u);
            break;
        case 19u:
            b.flare_hiss = media::audio::synthesize_fire(wk, 1.4f, 520u, 34u);
            break;
        case 20u:
            b.blast = media::audio::synthesize_waveguide(wk, 8.5f, 680u, 35u);
            break;
        case 21u:
            b.shaft_moan = media::audio::synthesize_waveguide(wk, 21.0f, 950u, 36u);
            break;
        case 22u:
            b.stalker_roar = media::audio::synthesize_organic(wk, 11u, 620u, 37u);
            break;
        case 23u:
            b.cricket = media::audio::synthesize_organic(wk, 5u, 320u, 38u);
            break;
        case 24u:
            b.bat_sonar = media::audio::synthesize_organic(wk, 10u, 300u, 39u);
            break;
        case 25u:
        case 26u:
        case 27u:
        case 28u:
        case 29u:
        case 30u:
        case 31u: {
            const std::size_t fam_i = idx - 25u;
            b.nhpp_ambiences[fam_i] =
                media::audio::synthesize_nhpp_ambience(wk, static_cast<media::audio::AmbienceFamily>(fam_i), 2800u,
                                                       90u + static_cast<std::uint32_t>(fam_i) * 11u);
            break;
        }
        case 32u:
            *out_air_bed =
                media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 9500u, 90u);
            break;
        default:
            break;
        }
    };
    if (jobs != nullptr && jobs->worker_count() > 1u) {
        jobs->parallel_for_deterministic(task_count, run_task);
    } else {
        for (std::size_t idx = 0u; idx < task_count; ++idx) {
            run_task(idx);
        }
    }
    return b;
}

void populate_play_ambience_bank(PlaySfxBank& b, const WorldKey& wk) {
    for (std::size_t i = 0; i < 7u; ++i) {
        b.nhpp_ambiences[i] = media::audio::synthesize_nhpp_ambience(wk, static_cast<media::audio::AmbienceFamily>(i),
                                                                     2800u, 90u + static_cast<std::uint32_t>(i) * 11u);
    }
}

void play_diffracted_positional(runtime::InfiniteWorldStreamer& streamer, audio::Mixer& mixer, const PlayState& st,
                                audio::BusId bus, audio::VoicePriority prio, std::vector<float> pcm, float base_gain,
                                float source_db, Vec3Mm source_pos_mm, float diving_cap_hz) {
    const auto path = streamer.estimate_portal_acoustic_path(st.lx, st.ly, st.lz, st.yaw, source_pos_mm);
    const auto diff =
        audio::compute_portal_diffraction(source_db, path.path_distance_m, path.portal_bends, path.closed_doors);
    const float gain = std::clamp(base_gain * diff.linear_gain, 0.04f, 1.0f);
    const float cutoff = std::min(diff.lowpass_cutoff_hz, diving_cap_hz);
    mixer.play_mono(bus, prio, std::move(pcm), gain, path.azimuth_rad, cutoff);
}

bool apply_cli_presentation_overrides(const tools::CliArgs& args, config::RuleStack& rules,
                                      game::UserSettings& settings) {
    if (args.has("rules-toml")) {
        std::ifstream tifs(args.get("rules-toml"), std::ios::binary);
        if (!tifs) {
            (void)game::emit_game_cli_error("failed to open rules-toml file: " + args.get("rules-toml"));
            return false;
        }
        std::string ttxt((std::istreambuf_iterator<char>(tifs)), std::istreambuf_iterator<char>());
        auto tr = config::apply_rule_overrides_toml(rules, ttxt);
        if (!tr) {
            (void)game::emit_game_cli_error(tr.error().message);
            return false;
        }
        settings.quality_tier = rules.presentation.quality_tier;
        settings.quality_tier_explicit = true;
        settings.locale = rules.presentation.locale;
        settings.ui_scale_q8 = rules.presentation.ui_scale_q8;
        settings.flicker_cap_u16 = rules.presentation.flicker_cap_u16;
    }
    if (args.has("hardware-tier")) {
        const auto ht = config::parse_hardware_tier(args.get("hardware-tier"));
        if (!ht) {
            (void)game::emit_game_cli_error(ht.error().message);
            return false;
        }
        config::apply_hardware_tier(rules, *ht);
        settings.quality_tier = rules.presentation.quality_tier;
        settings.quality_tier_explicit = true;
    }
    if (args.has("quality")) {
        const auto qr = config::parse_quality_tier(args.get("quality"));
        if (!qr) {
            (void)game::emit_game_cli_error(qr.error().message);
            return false;
        }
        settings.quality_tier = *qr;
        settings.quality_tier_explicit = true;
        config::apply_quality_tier(rules, *qr);
    }
    if (args.has("tier")) {
        const auto qr = config::parse_quality_tier(args.get("tier"));
        if (!qr) {
            (void)game::emit_game_cli_error(qr.error().message);
            return false;
        }
        settings.quality_tier = *qr;
        settings.quality_tier_explicit = true;
        config::apply_quality_tier(rules, *qr);
    }
    if (args.has("bindings")) {
        std::ifstream bifs(args.get("bindings"), std::ios::binary);
        if (!bifs) {
            (void)game::emit_game_cli_error("failed to open bindings file: " + args.get("bindings"));
            return false;
        }
        std::string btxt((std::istreambuf_iterator<char>(bifs)), std::istreambuf_iterator<char>());
        auto b_res = config::parse_input_bindings_json(btxt);
        if (!b_res) {
            (void)game::emit_game_cli_error(b_res.error().message);
            return false;
        }
        rules.presentation.bindings = *b_res;
        settings.bindings = *b_res;
    }
    if (args.has("toggle-crouch")) rules.presentation.bindings.toggle_crouch = true;
    if (args.has("toggle-crawl")) rules.presentation.bindings.toggle_crawl = true;
    if (args.has("toggle-sprint")) rules.presentation.bindings.toggle_sprint = true;
    if (args.has("toggle-climb")) rules.presentation.bindings.toggle_climb = true;
    if (args.has("locale")) {
        const std::string loc = args.get("locale", "en");
        if (!config::is_supported_locale(loc)) {
            (void)game::emit_game_cli_error("unsupported locale (expected en, ar, or en-XA): " + loc);
            return false;
        }
        rules.presentation.locale = loc;
        settings.locale = loc;
    }
    if (args.has("ui-scale")) {
        const auto sc_res = args.try_get_f64("ui-scale", 1.0);
        if (!sc_res) {
            (void)game::emit_game_cli_error(sc_res.error().message);
            return false;
        }
        const double sc_d = std::clamp(*sc_res, 1.0, 1.75);
        rules.presentation.ui_scale_q8 = static_cast<std::uint16_t>(std::llround(sc_d * 256.0));
        settings.ui_scale_q8 = rules.presentation.ui_scale_q8;
    }
    if (args.has("flicker-cap")) {
        const auto fc_res = args.try_get_f64("flicker-cap", 8.0);
        if (!fc_res) {
            (void)game::emit_game_cli_error(fc_res.error().message);
            return false;
        }
        const double fc_pct = std::clamp(*fc_res, 0.0, 8.0);
        rules.presentation.flicker_cap_u16 = static_cast<std::uint16_t>(std::llround((fc_pct / 100.0) * 65535.0));
        settings.flicker_cap_u16 = rules.presentation.flicker_cap_u16;
    }
    // The tier flags set the tier's own scale; a scale that the user saved still counts.
    if (!args.has("rules-toml") && settings.render_scale_pct >= 50u && settings.render_scale_pct <= 100u) {
        rules.presentation.render_scale_q8 =
            game::render_scale_pct_to_q8(settings.render_scale_pct, settings.quality_tier);
    }
    settings.bindings = rules.presentation.bindings;
    rules.presentation_hash = config::compute_presentation_hash(rules);
    return true;
}

persistence::PlayerStateSnapshot build_player_state_snapshot(const world::World& w,
                                                             const runtime::InfiniteWorldStreamer& streamer,
                                                             const PlayState& st) {
    persistence::PlayerStateSnapshot ps{};
    const auto& ab = streamer.authoritative_character_body();
    const ChunkCoord3D oc = streamer.origin_chunk();
    ps.auth_body_pos = ab.pos;
    ps.auth_body_vel_mm_s = ab.vel_mm_s;
    ps.auth_eye_offset_mm = ab.eye_offset_mm;
    ps.auth_grounded = ab.grounded;
    // Keep legacy eye position field aligned with authoritative integer body pos + eye_offset_mm (1.4)
    ps.pos = QuantizedWorldPoint{ab.pos.x_mm, ab.pos.y_mm + ab.eye_offset_mm, ab.pos.z_mm};
    if (ab.pos.x_mm == 0 && ab.pos.y_mm == 0 && ab.pos.z_mm == 0 && (st.lx != 0.0f || st.ly != 0.0f || st.lz != 0.0f)) {
        ps.pos = QuantizedWorldPoint{oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0)),
                                     oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0)),
                                     oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0))};
        ps.auth_body_pos = QuantizedWorldPoint{ps.pos.x_mm, ps.pos.y_mm - ab.eye_offset_mm, ps.pos.z_mm};
    }
    ps.macro_shift = streamer.macro_shift();
    ps.yaw_mdeg = static_cast<std::int32_t>(std::llround(static_cast<double>(st.yaw) * (180000.0 / 3.141592653589793)));
    ps.pitch_mdeg =
        static_cast<std::int32_t>(std::llround(static_cast<double>(st.pitch) * (180000.0 / 3.141592653589793)));
    ps.posture = static_cast<std::uint8_t>(ab.mode);
    ps.health_hp = static_cast<std::int32_t>(std::llround(st.fps_ctrl.health_hp));
    ps.stamina_ticks = ab.stamina_ticks;
    ps.pulmonary_o2_ticks = ab.pulmonary_o2_ticks;
    ps.body_temp_mK = st.fps_ctrl.body_temp_mK;
    ps.wetness_u16 = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.wetness * 655.35f), 0LL, 65535LL));
    ps.lamp_oil_mL = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.lamp_oil * 10.0f), 0LL, 1000LL));
    ps.lantern_lit = st.fps_ctrl.lantern_lit;
    ps.safety_lamp_intact = st.fps_ctrl.safety_lamp_intact;
    ps.free_fly = st.fps_ctrl.free_fly;
    ps.flares = static_cast<std::int32_t>(st.fps_ctrl.flare_count);
    ps.pitons = static_cast<std::int32_t>(st.fps_ctrl.piton_count);
    ps.chalk_charges = static_cast<std::int32_t>(st.fps_ctrl.chalk_charges);
    ps.shoring_timbers = static_cast<std::int32_t>(st.fps_ctrl.shoring_timbers);
    ps.ore_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_ore);
    ps.flora_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_flora);
    ps.artifacts_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_artifacts);
    ps.maps_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_maps);
    ps.defeated_predators = st.fps_ctrl.defeated_predators;
    ps.death_count = st.fps_ctrl.death_count;
    ps.has_breadcrumb = streamer.get_breadcrumb(ps.breadcrumb_chunk, ps.breadcrumb_mm);
    for (const auto& ent : w.E.entities) {
        if (ent.kind == world::EntityKind::Player) {
            ps.inventory_units = ent.inventory_units;
            break;
        }
    }
    ps.visited_chunks = streamer.snapshot_visited_chunks();
    return ps;
}

void restore_player_state_snapshot(const persistence::PlayerStateSnapshot& ps, const world::World& w,
                                   runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                                   bool immediate_neighbors_only = false) {
    streamer.set_macro_shift_for_load(ps.macro_shift);
    const std::int64_t tcx = floor_div(ps.auth_body_pos.x_mm, kChunkExtentMm);
    const std::int64_t tcy = floor_div(ps.auth_body_pos.y_mm, kChunkExtentMm);
    const std::int64_t tcz = floor_div(ps.auth_body_pos.z_mm, kChunkExtentMm);
    streamer.teleport_to_chunk(tcx, tcy, tcz, st.lx, st.ly, st.lz, true, immediate_neighbors_only);
    streamer.restore_authoritative_character_body(ps.auth_body_pos, ps.auth_body_vel_mm_s, ps.posture, ps.stamina_ticks,
                                                  ps.pulmonary_o2_ticks, ps.auth_eye_offset_mm, ps.auth_grounded);
    st.lx = static_cast<float>(ps.auth_body_pos.x_mm - tcx * kChunkExtentMm) * 0.001f;
    st.ly = static_cast<float>((ps.auth_body_pos.y_mm + ps.auth_eye_offset_mm) - tcy * kChunkExtentMm) * 0.001f;
    st.lz = static_cast<float>(ps.auth_body_pos.z_mm - tcz * kChunkExtentMm) * 0.001f;
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    st.yaw = static_cast<float>(static_cast<double>(ps.yaw_mdeg) * (3.141592653589793 / 180000.0));
    st.pitch = std::clamp(static_cast<float>(static_cast<double>(ps.pitch_mdeg) * (3.141592653589793 / 180000.0)),
                          -1.42f, 1.42f);
    st.fps_ctrl.health_hp = std::clamp<float>(static_cast<float>(ps.health_hp), 1.0f, st.fps_ctrl.max_health_hp);
    st.fps_ctrl.stamina = std::clamp<float>(static_cast<float>(ps.stamina_ticks) / 12000.0f, 0.0f, 100.0f);
    st.fps_ctrl.breath_o2_s = std::clamp<float>(static_cast<float>(ps.pulmonary_o2_ticks) / 120000.0f, 0.0f, 45.0f);
    st.fps_ctrl.body_temp_mK = std::clamp<std::int32_t>(ps.body_temp_mK, 304'650, 310'550);
    st.fps_ctrl.body_temp_rem_uK = 0;
    st.fps_ctrl.body_temp_c = static_cast<float>(st.fps_ctrl.body_temp_mK - 273'150) * 0.001f;
    st.fps_ctrl.wetness = std::clamp<float>(static_cast<float>(ps.wetness_u16) / 655.35f, 0.0f, 100.0f);
    st.fps_ctrl.lamp_oil = std::clamp<float>(static_cast<float>(ps.lamp_oil_mL) * 0.1f, 0.0f, 100.0f);
    st.fps_ctrl.hit_marks = {};
    st.fps_ctrl.lantern_lit = ps.lantern_lit;
    st.fps_ctrl.safety_lamp_intact = ps.safety_lamp_intact;
    st.fps_ctrl.free_fly = ps.free_fly;
    st.fps_ctrl.flare_count = static_cast<std::uint32_t>(std::max(0, ps.flares));
    st.fps_ctrl.piton_count = static_cast<std::uint32_t>(std::max(0, ps.pitons));
    st.fps_ctrl.chalk_charges = static_cast<std::uint32_t>(std::max(0, ps.chalk_charges));
    st.fps_ctrl.shoring_timbers = static_cast<std::uint32_t>(std::max(0, ps.shoring_timbers));
    st.fps_ctrl.collected_ore = static_cast<std::uint32_t>(std::max(0, ps.ore_collected));
    st.fps_ctrl.collected_flora = static_cast<std::uint32_t>(std::max(0, ps.flora_collected));
    st.fps_ctrl.collected_artifacts = static_cast<std::uint32_t>(std::max(0, ps.artifacts_collected));
    st.fps_ctrl.collected_maps = static_cast<std::uint32_t>(std::max(0, ps.maps_collected));
    st.fps_ctrl.defeated_predators = ps.defeated_predators;
    st.fps_ctrl.death_count = ps.death_count;
    st.fps_ctrl.crouching = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Crouch));
    st.fps_ctrl.crawling = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Crawl));
    st.fps_ctrl.climbing = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Climb));
    st.fps_ctrl.swimming = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Swim));
    st.fps_ctrl.diving = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::SubmergedDive));
    st.fps_ctrl.grounded = ps.auth_grounded;
    st.fps_ctrl.is_dead = false;
    st.fps_ctrl.vx = static_cast<float>(ps.auth_body_vel_mm_s.x) * 0.001f;
    st.fps_ctrl.vy = static_cast<float>(ps.auth_body_vel_mm_s.y) * 0.001f;
    st.fps_ctrl.vz = static_cast<float>(ps.auth_body_vel_mm_s.z) * 0.001f;
    streamer.restore_breadcrumb(ps.has_breadcrumb, ps.breadcrumb_chunk, ps.breadcrumb_mm);
    streamer.sync_world_edits_from_dcal(w, true);
    streamer.restore_visited_chunks(ps.visited_chunks);
}

// A world from before 3.0 was converted again: names the file that keeps what was saved in the earlier copy.
void report_kept_copy(StartupLogger& startup_log, const std::filesystem::path& kept_copy) {
    const std::string name = kept_copy.filename().string();
    startup_log.log_phase("world_convert", "ok", "earlier_copy_kept_as=\"" + sanitize_log_detail(name) + "\"");
    std::cerr << "[islwe_game] This world from before 3.0 was converted again. Its earlier converted copy, with "
                 "everything saved in it, was kept as \""
              << name << "\".\n";
}

bool load_or_create_play_world(const tools::CliArgs& args, const config::RuleStack& rules, const Seed128& seed,
                               OperatingProfile profile, world::World& w,
                               std::filesystem::path& resolved_world_path_out, bool& loaded_existing_out,
                               bool& has_player_state_out, persistence::PlayerStateSnapshot& player_state_out,
                               std::filesystem::path& kept_copy_out, std::string& open_error_out) {
    const std::string world_path = args.get("world", "");
    const bool create_new = args.has("new");
    resolved_world_path_out = world_path.empty() ? std::filesystem::path{} : std::filesystem::path(world_path);
    loaded_existing_out = false;
    has_player_state_out = false;
    w = world::World::create(seed, rules);

    if (!world_path.empty()) {
        if (create_new && std::filesystem::exists(world_path)) {
            (void)game::emit_game_cli_error("world file already exists (omit --new to open existing): " + world_path);
            return false;
        }
        if (std::filesystem::exists(world_path)) {
            std::filesystem::path migrated_path;
            auto sc = persistence::open_or_migrate_world_container(world_path, ParserLimits{}, nullptr, &migrated_path,
                                                                   &kept_copy_out);
            if (!sc) {
                open_error_out = "failed to open world: " + sc.error().message;
                (void)game::emit_game_cli_error("failed to open world: " + sc.error().message);
                return false;
            }
            if (!migrated_path.empty()) {
                resolved_world_path_out = migrated_path;
            }
            auto loaded = sc->load_world_snapshot();
            if (!loaded) {
                (void)game::emit_game_cli_error("failed to load world snapshot: " + loaded.error().message);
                return false;
            }
            w = std::move(*loaded);
            loaded_existing_out = true;
            auto ps = sc->load_player_state();
            if (ps) {
                player_state_out = std::move(*ps);
                has_player_state_out = true;
            }
        } else if (create_new) {
            if (profile == OperatingProfile::ULab) {
                (void)game::emit_game_cli_error("U-LAB operating profile cannot create/write U-LIVE saves (§1.3)");
                return false;
            }
            if (const auto parent = std::filesystem::path(world_path).parent_path(); !parent.empty()) {
                std::error_code ec;
                std::filesystem::create_directories(parent, ec);
            }
            simulation::run_world_genesis(w, rules.identity.history_years);
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, w.Omega.master_seed);
            if (!sc || !sc->save_world_snapshot(w, true, nullptr, profile)) {
                (void)game::emit_game_cli_error("failed to save new world snapshot: " + world_path);
                return false;
            }
        } else {
            (void)game::emit_game_cli_error("world file does not exist (pass --new to create): " + world_path);
            return false;
        }
    } else {
        simulation::run_world_genesis(w, rules.identity.history_years);
    }
    return true;
}

// From here on, autosaves and quicksaves go to this expedition's folder.
void save_settings_or_say_so(PlayState& st) {
    if (!game::save_user_settings(st.settings_file_path, st.user_settings)) {
        st.push_caption("[SETTINGS] Could not write settings.json; the change lasts until you quit");
    }
}

void enter_expedition_dir(PlayState& st, game::AsyncAutosaver& autosaver, const std::filesystem::path& dir) {
    st.expedition_dir = dir;
    st.save_file_is_world_file = false;
    if (dir.empty()) {
        st.save_file_path.clear();
        return;
    }
    st.save_file_path = game::quicksave_path(dir);
    autosaver.set_target(dir, game::choose_next_autosave_slot(dir));
}

// A new expedition gets its folder when it is saved for the first time.
Result<void> claim_expedition_dir(PlayState& st, game::AsyncAutosaver& autosaver) {
    if (!st.expedition_dir.empty()) return {};
    const auto dir = game::create_expedition_dir(st.saves_dir);
    if (!dir) return std::unexpected(dir.error());
    const std::filesystem::path world_file = st.save_file_path;
    enter_expedition_dir(st, autosaver, *dir);
    if (!world_file.empty()) { // --world: F5 and quitting keep writing to that file
        st.save_file_path = world_file;
        st.save_file_is_world_file = true;
    }
    return {};
}

std::string autosave_log_detail(const game::AutosaveCompletion& res) {
    char buf[288];
    std::snprintf(buf, sizeof(buf), "file=\"%s\" expedition=\"%s\" count=%llu snap_ms=%.3f write_ms=%.3f",
                  sanitize_log_detail(res.path.filename().string()).c_str(),
                  sanitize_log_detail(game::expedition_label(res.path.parent_path())).c_str(),
                  static_cast<unsigned long long>(res.completed_count), static_cast<double>(res.snap_us) * 0.001,
                  static_cast<double>(res.write_us) * 0.001);
    return res.ok ? std::string(buf) : std::string(buf) + " error=\"" + sanitize_log_detail(res.error) + "\"";
}

struct SaveFileWrite {
    std::uint64_t generation{0};
    std::string compaction_error; // The save is written, but the file was not made smaller
};

// Adds a save to st.save_file_path.
Result<SaveFileWrite> write_save_file(world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayState& st) {
    const ChunkCoord3D oc = streamer.origin_chunk();
    world::EntityRecord* p_ent = nullptr;
    for (auto& ent : w.E.entities) {
        if (ent.kind == world::EntityKind::Player) {
            p_ent = &ent;
            break;
        }
    }
    if (!p_ent) {
        world::EntityRecord p_rec{StableId{1, 1}, world::EntityKind::Player, "player"};
        if (w.E.spawn(std::move(p_rec)).has_value()) {
            p_ent = w.E.find_mut(StableId{1, 1});
        }
    }
    p_ent->pos = QuantizedWorldPoint{oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0)),
                                     oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0)),
                                     oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0))};
    p_ent->health_hp = static_cast<std::int32_t>(std::llround(st.fps_ctrl.health_hp));
    p_ent->lantern_lit = st.fps_ctrl.lantern_lit;
    w.E.sync_from_entities();

    if (const auto parent = st.save_file_path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
    }

    const bool file_exists = std::filesystem::exists(st.save_file_path);
    auto sc = file_exists
                  ? persistence::SaveContainer::open_existing(st.save_file_path)
                  : persistence::SaveContainer::create_new(st.save_file_path, w.Omega.world_id, w.Omega.master_seed);
    if (!sc) return std::unexpected(sc.error());
    if (file_exists) {
        StableId file_world_id{};
        file_world_id.hi = decode_u64_le(sc->header().world_id);
        file_world_id.lo = decode_u64_le(sc->header().world_id + 8);
        if (file_world_id != w.Omega.world_id) {
            return std::unexpected(Error{FailureKind::InputValidation, "write_save_file",
                                         "Refused to overwrite " + st.save_file_path.filename().string() +
                                             " (belongs to a different world_id)!"});
        }
    }
    (void)streamer.compact_overflowing_dcal_chunks(w);
    const auto ps = build_player_state_snapshot(w, streamer, st);
    auto sb = sc->save_world_snapshot(w, true, &ps, st.operating_profile);
    if (!sb) return std::unexpected(sb.error());
    SaveFileWrite out{sb->generation, {}};
    std::error_code sz_ec;
    const auto file_sz = std::filesystem::file_size(st.save_file_path, sz_ec);
    if ((!sz_ec && file_sz > 4u * 1024u * 1024u) || (sb->generation > 0u && (sb->generation % 8u) == 0u)) {
        if (auto comp = sc->compact(); !comp) out.compaction_error = comp.error().message;
    }
    return out;
}

void execute_quicksave(world::World& w, runtime::InfiniteWorldStreamer& streamer, game::AsyncAutosaver& autosaver,
                       audio::Mixer& mixer, const PlaySfxBank& sfx, PlayState& st, float lp_cut) {
    if (st.operating_profile == OperatingProfile::ULab) {
        st.push_caption("[QUICKSAVE DENIED] U-LAB operating profile cannot write U-LIVE saves (§1.3)");
        return;
    }
    if (st.save_file_path.empty()) {
        if (const auto claimed = claim_expedition_dir(st, autosaver); !claimed) {
            st.push_caption("[QUICKSAVE FAILED] " + claimed.error().message);
            return;
        }
    }
    const auto written = write_save_file(w, streamer, st);
    if (!written) {
        st.push_caption("[QUICKSAVE FAILED] " + written.error().message);
        return;
    }
    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx.crystal_chime, 0.82f, 0.0f, lp_cut);
    if (!written->compaction_error.empty()) {
        st.push_caption("[QUICKSAVE WARNING] Saved (gen " + std::to_string(written->generation) +
                        "), but compaction failed: " + written->compaction_error);
        return;
    }
    st.push_caption("[QUICKSAVE F5] Transactional V3 snapshot + PlayerState saved to " +
                    st.save_file_path.filename().string() + " (gen " + std::to_string(written->generation) + ")!");
}

void apply_loaded_world_and_player(world::World&& loaded_world, bool has_player_state,
                                   const persistence::PlayerStateSnapshot& ps,
                                   std::unique_ptr<runtime::InfiniteWorldStreamer>& streamer_ptr,
                                   std::uint32_t sim_threads, bool recording_replay,
                                   simulation::ReplaySession& replay_rec, render::VulkanRenderer& vk, bool no_gpu,
                                   std::uint32_t last_pbr_size, world::World& w, PlayState& st) {
    const auto saved_pres = w.Omega.rules.presentation;
    const Blake3Hash saved_pres_hash = w.Omega.rules.presentation_hash;
    const bool seed_changed = (loaded_world.Omega.master_seed != w.Omega.master_seed);
    const bool world_key_changed = (loaded_world.Omega.world_key != w.Omega.world_key);

    w = std::move(loaded_world);
    w.Omega.rules.presentation = saved_pres;
    w.Omega.rules.presentation_hash = saved_pres_hash;

    if (seed_changed || !streamer_ptr) {
        const std::size_t mesh_cap = std::max<std::size_t>(32u, w.Omega.rules.presentation.max_cached_chunk_meshes);
        const std::size_t plan_cap = std::max<std::size_t>(w.Omega.rules.presentation.max_cached_chunk_plans, mesh_cap);
        streamer_ptr.reset();
        streamer_ptr =
            std::make_unique<runtime::InfiniteWorldStreamer>(w.Omega.master_seed, sim_threads, mesh_cap, plan_cap);
        streamer_ptr->set_walk_tiles(true);
        streamer_ptr->set_attached_world(&w);
        if (recording_replay) {
            streamer_ptr->set_world_command_sink(
                [&](const simulation::RecordedCommand& cmd) { replay_rec.commands.push_back(cmd); });
        }
        if (!no_gpu && vk.initialized()) {
            vk.clear_chunk_meshes();
        }
    } else {
        streamer_ptr->set_attached_world(&w);
    }

    if (world_key_changed && !no_gpu && vk.initialized()) {
        upload_game_pbr_atlas_13(vk, w.Omega.world_key, last_pbr_size);
    }

    if (has_player_state) {
        restore_player_state_snapshot(ps, w, *streamer_ptr, st);
    } else {
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                const std::int64_t tcx = floor_div(ent.pos.x_mm, kChunkExtentMm);
                const std::int64_t tcy = floor_div(ent.pos.y_mm, kChunkExtentMm);
                const std::int64_t tcz = floor_div(ent.pos.z_mm, kChunkExtentMm);
                streamer_ptr->teleport_to_chunk(tcx, tcy, tcz, st.lx, st.ly, st.lz, true);
                st.lx = static_cast<float>(floor_mod(ent.pos.x_mm, kChunkExtentMm)) * 0.001f;
                st.ly = static_cast<float>(floor_mod(ent.pos.y_mm, kChunkExtentMm)) * 0.001f;
                st.lz = static_cast<float>(floor_mod(ent.pos.z_mm, kChunkExtentMm)) * 0.001f;
                st.prev_lx = st.lx;
                st.prev_ly = st.ly;
                st.prev_lz = st.lz;
                st.fps_ctrl.health_hp = std::clamp<float>(static_cast<float>(ent.health_hp), 1.0f, 100.0f);
                st.fps_ctrl.lantern_lit = ent.lantern_lit;
                break;
            }
        }
        st.fps_ctrl.is_dead = false;
        st.fps_ctrl.vx = st.fps_ctrl.vy = st.fps_ctrl.vz = 0.0f;
        streamer_ptr->sync_world_edits_from_dcal(w, true);
    }
    streamer_ptr->sync_chunk_to_world(w, streamer_ptr->origin_chunk());
    streamer_ptr->sync_world_edits_from_dcal(w, false);
    {
        const ChunkCoord3D oc0 = streamer_ptr->origin_chunk();
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (std::llabs(dx) + std::llabs(dy) + std::llabs(dz) <= 1) {
                        streamer_ptr->warm_terrain_accel_async(ChunkCoord3D{oc0.x + dx, oc0.y + dy, oc0.z + dz});
                    }
                }
            }
        }
    }
    st.prev_acoustics_chunk = ChunkCoord3D{999999, 999999, 999999};
    st.chunk_sync_queue.clear();
    st.autosave_timer_s = 0.0;
}

void log_continue_resolution(StartupLogger& startup_log, const game::ContinueSaveResolution& cres) {
    std::string skipped_files;
    for (std::size_t i = 0; i < cres.skipped_corrupt.size(); ++i) {
        if (i > 0u) skipped_files += ",";
        skipped_files += cres.skipped_corrupt[i].filename;
    }
    std::string detail = "chosen=\"" +
                         sanitize_log_detail(cres.found_valid ? cres.chosen_path.filename().string() : "none") +
                         "\" skipped_corrupt=" + std::to_string(cres.skipped_corrupt.size());
    if (!skipped_files.empty()) {
        detail += " skipped_files=\"" + sanitize_log_detail(skipped_files) + "\"";
    }
    detail += " message=\"" + sanitize_log_detail(cres.user_message) + "\"";
    startup_log.log_phase("continue_save", cres.found_valid ? "ok" : "warn", detail);
    for (const auto& kept_copy : cres.kept_copies)
        report_kept_copy(startup_log, kept_copy);
}

void execute_continue(StartupLogger& startup_log, world::World& w,
                      std::unique_ptr<runtime::InfiniteWorldStreamer>& streamer_ptr, std::uint32_t sim_threads,
                      bool recording_replay, simulation::ReplaySession& replay_rec, render::VulkanRenderer& vk,
                      bool no_gpu, std::uint32_t last_pbr_size, game::AsyncAutosaver& autosaver, audio::Mixer& mixer,
                      const PlaySfxBank& sfx, PlayState& st, float lp_cut) {
    game::ContinueSaveResolution cres = st.pause_menu.continue_dir.empty()
                                            ? game::resolve_continue_latest(st.saves_dir)
                                            : game::resolve_continue_save(st.pause_menu.continue_dir);
    log_continue_resolution(startup_log, cres);
    st.continue_message = cres.user_message;
    st.pause_menu.status_banner = cres.user_message;
    st.push_caption(cres.user_message, 12.0f);
    if (!cres.skipped_corrupt.empty()) {
        std::cerr << "[Procedural Dungeons] " << cres.user_message << "\n";
    }
    if (!cres.found_valid) {
        return;
    }
    apply_loaded_world_and_player(std::move(cres.world), cres.has_player_state, cres.player_state, streamer_ptr,
                                  sim_threads, recording_replay, replay_rec, vk, no_gpu, last_pbr_size, w, st);
    enter_expedition_dir(st, autosaver, game::expedition_dir_of_save(cres.chosen_path));
    st.world_loaded_this_frame = true;
    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.88f, 0.0f, lp_cut);
}

void execute_quickload(StartupLogger& startup_log, world::World& w,
                       std::unique_ptr<runtime::InfiniteWorldStreamer>& streamer_ptr, std::uint32_t sim_threads,
                       bool recording_replay, simulation::ReplaySession& replay_rec, render::VulkanRenderer& vk,
                       bool no_gpu, std::uint32_t last_pbr_size, audio::Mixer& mixer, const PlaySfxBank& sfx,
                       PlayState& st, float lp_cut) {
    if (st.save_file_path.empty() || !std::filesystem::exists(st.save_file_path)) {
        st.push_caption("[QUICKLOAD FAILED] This expedition has no quick-save yet.");
        return;
    }
    std::filesystem::path migrated_path, kept_copy;
    auto sc = persistence::open_or_migrate_world_container(st.save_file_path, ParserLimits{}, nullptr, &migrated_path,
                                                           &kept_copy);
    if (!sc) {
        st.push_caption("[QUICKLOAD FAILED] " + sc.error().message);
        return;
    }
    if (!kept_copy.empty()) report_kept_copy(startup_log, kept_copy);
    if (!migrated_path.empty()) {
        st.save_file_path = migrated_path;
    }
    auto loaded = sc->load_world_snapshot();
    if (!loaded) {
        st.push_caption("[QUICKLOAD FAILED] " + loaded.error().message);
        return;
    }
    auto ps = sc->load_player_state();
    const persistence::PlayerStateSnapshot empty_ps{};
    apply_loaded_world_and_player(std::move(*loaded), ps.has_value(), ps.has_value() ? *ps : empty_ps, streamer_ptr,
                                  sim_threads, recording_replay, replay_rec, vk, no_gpu, last_pbr_size, w, st);
    st.world_loaded_this_frame = true;
    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.88f, 0.0f, lp_cut);
    st.push_caption("[QUICKLOAD F9] Restored verified V3 snapshot + PlayerState from " +
                    st.save_file_path.filename().string() + "!");
}

struct MovementWish {
    float wish_x{0.0f};
    float wish_z{0.0f};
    float fly_y{0.0f};
    bool sprint{false};
    bool jump{false};
    bool crouch{false};
    bool crawl{false};
};

MovementWish process_play_frame_input_and_actions(const platform::InputState& in, world::World& w,
                                                  runtime::InfiniteWorldStreamer& streamer, audio::Mixer& mixer,
                                                  const PlaySfxBank& sfx, PlayState& st, float frame_dt_s,
                                                  float& look_dx, float& look_dy, float& look_dz, float lp_cut,
                                                  bool suppress_capture_click = false) {
    const auto& wk = w.Omega.world_key;
    const auto& bind = w.Omega.rules.presentation.bindings;

    const float dz_norm = std::clamp(static_cast<float>(bind.gamepad_deadzone_u16) / 65535.0f, 0.0f, 0.55f);
    float dyaw_frame = 0.0f, dpitch_frame = 0.0f;
    const float look_y_sign = bind.invert_look_y ? -1.0f : 1.0f;
    const float mouse_sens = 0.0020f * (static_cast<float>(bind.mouse_sensitivity_q8) / 256.0f);
    const float pad_sens = 2.25f * (static_cast<float>(bind.gamepad_look_sensitivity_q8) / 256.0f);
    if (in.keys[0x25]) dyaw_frame -= 1.8f * frame_dt_s;
    if (in.keys[0x27]) dyaw_frame += 1.8f * frame_dt_s;
    if (in.keys[0x26]) dpitch_frame += 1.4f * frame_dt_s * look_y_sign;
    if (in.keys[0x28]) dpitch_frame -= 1.4f * frame_dt_s * look_y_sign;
    const bool look_btn_rising = !in.mouse_captured && game::is_mouse_button_pressed(in, bind.mouse_btn_look);
    if (!suppress_capture_click && st.frame_num > 0u && !look_btn_rising &&
        (game::is_mouse_button_down(in, bind.mouse_btn_look) || in.mouse_captured)) {
        dyaw_frame += in.raw_mouse_dx * mouse_sens;
        dpitch_frame -= in.raw_mouse_dy * mouse_sens * look_y_sign;
    }
    if (in.pad_connected) {
        const float rs_mag = game_det_hypot_f(in.pad_rx, in.pad_ry);
        if (rs_mag > dz_norm) {
            const float rs_scale = (rs_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
            dyaw_frame += (in.pad_rx / rs_mag) * rs_scale * pad_sens * frame_dt_s;
            dpitch_frame += (in.pad_ry / rs_mag) * rs_scale * pad_sens * frame_dt_s * look_y_sign;
        }
    }
    const float look_delta_rad = game_det_hypot_f(dyaw_frame, dpitch_frame);
    if (look_delta_rad > st.max_look_delta_rad) {
        st.max_look_delta_rad = look_delta_rad;
    }
    st.yaw += dyaw_frame;
    st.pitch = std::clamp(st.pitch + dpitch_frame, -1.42f, 1.42f);
    st.fps_ctrl.view_sway_x += (-std::clamp(dyaw_frame * 0.35f, -0.045f, 0.045f) - st.fps_ctrl.view_sway_x) *
                               std::min(1.0f, frame_dt_s * 12.0f);
    st.fps_ctrl.view_sway_y += (-std::clamp(dpitch_frame * 0.35f, -0.040f, 0.040f) - st.fps_ctrl.view_sway_y) *
                               std::min(1.0f, frame_dt_s * 12.0f);

    look_dx = game_det_sin_f(st.yaw) * game_det_cos_f(st.pitch);
    look_dy = game_det_sin_f(st.pitch);
    look_dz = -game_det_cos_f(st.yaw) * game_det_cos_f(st.pitch);

    const float fx = game_det_sin_f(st.yaw), fz = -game_det_cos_f(st.yaw);
    const float rx = game_det_cos_f(st.yaw), rz = game_det_sin_f(st.yaw);
    MovementWish mv{};
    if (in.keys[bind.key_forward]) {
        mv.wish_x += fx;
        mv.wish_z += fz;
    }
    if (in.keys[bind.key_back]) {
        mv.wish_x -= fx;
        mv.wish_z -= fz;
    }
    if (in.keys[bind.key_right]) {
        mv.wish_x += rx;
        mv.wish_z += rz;
    }
    if (in.keys[bind.key_left]) {
        mv.wish_x -= rx;
        mv.wish_z -= rz;
    }
    if (in.keys[bind.key_descend]) mv.fly_y -= 1.0f;
    if (st.fps_ctrl.free_fly && in.keys[bind.key_interact]) mv.fly_y += 1.0f;

    if (in.pad_connected) {
        const float ls_mag = game_det_hypot_f(in.pad_lx, in.pad_ly);
        if (ls_mag > dz_norm) {
            const float ls_scale = (ls_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
            const float nx = (in.pad_lx / ls_mag) * ls_scale;
            const float ny = (in.pad_ly / ls_mag) * ls_scale;
            mv.wish_x += fx * ny + rx * nx;
            mv.wish_z += fz * ny + rz * nx;
        }
    }

    if (in.keys_pressed[bind.key_radar_zoom]) st.expanded_radar = !st.expanded_radar;
    if (in.keys_pressed[bind.key_slice_down]) st.radar_slice_dy = std::max<std::int64_t>(-2, st.radar_slice_dy - 1);
    if (in.keys_pressed[bind.key_slice_up]) st.radar_slice_dy = std::min<std::int64_t>(2, st.radar_slice_dy + 1);

    const bool mouse_interact = !suppress_capture_click && game::is_mouse_button_pressed(in, bind.mouse_btn_interact);
    if ((in.keys_pressed[bind.key_interact] || mouse_interact) && !st.fps_ctrl.free_fly) {
        const auto ir = streamer.try_interact(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, &st.fps_ctrl);
        if (ir.triggered) {
            st.push_caption(ir.prompt_or_status);
            if (!ir.klatt_speech_text.empty()) {
                auto tts =
                    audio::synthesize_speech_48k(wk, ir.klatt_speech_text, ir.voice_pitch_hz,
                                                 static_cast<std::uint32_t>(st.frame_num), st.prefer_natural_voice);
                if (ir.has_source_pos) {
                    play_diffracted_positional(streamer, mixer, st, audio::BusId::Dialogue,
                                               audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k), 0.96f,
                                               74.0f, ir.source_pos_mm, lp_cut);
                } else {
                    mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k),
                                    0.94f, 0.0f, lp_cut);
                }
                st.push_caption("[VOICE] " + tts.subtitle_text);
            } else if (ir.gate_toggled || ir.item_collected) {
                if (ir.has_source_pos) {
                    play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx,
                                               sfx.iron_gate, 0.88f, 76.0f, ir.source_pos_mm, lp_cut);
                } else {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.iron_gate, 0.85f, 0.0f, lp_cut);
                }
            } else if (ir.water_changed) {
                if (ir.has_source_pos) {
                    play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx,
                                               sfx.plunge, 0.88f, 76.0f, ir.source_pos_mm, lp_cut);
                } else {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.plunge, 0.85f, 0.0f, lp_cut);
                }
            } else if (ir.minecart_pushed) {
                if (ir.has_source_pos) {
                    play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx,
                                               sfx.cart_roll, 0.88f, 74.0f, ir.source_pos_mm, lp_cut);
                } else {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.cart_roll, 0.85f, 0.0f, lp_cut);
                }
            }
        }
    }

    const bool mouse_hammer = !suppress_capture_click && game::is_mouse_button_pressed(in, bind.mouse_btn_hammer);
    if (in.keys_pressed[bind.key_hammer] || mouse_hammer || in.keys_pressed[bind.key_excavate]) {
        const bool excavate = in.keys_pressed[bind.key_excavate];
        const auto hr =
            streamer.strike_survey_hammer(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, excavate, st.fps_ctrl);
        st.hammer_hit_rock_this_frame = hr.hit_rock;
        st.push_caption(hr.report);
        if (hr.triggered_collapse) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.blast, 0.95f, 0.0f, 3800.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.92f, 0.0f, lp_cut);
        } else if (hr.pending_windup) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_wood, 0.36f, 0.0f, lp_cut);
        } else if (hr.hit_enemy) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.90f, 0.0f, lp_cut);
            if (hr.defeated_enemy)
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar, 0.72f, 0.0f, lp_cut);
        } else if (hr.hit_prop) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.iron_gate, 0.78f, 0.0f, lp_cut);
        } else if (hr.hit_crystal) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.85f, 0.0f, lp_cut);
        } else {
            auto tap = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap,
                                                      hr.hollow_behind ? hr.wall_thickness_m : 3.6f, 260u,
                                                      static_cast<std::uint32_t>(st.frame_num & 63u));
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.88f, 0.0f, lp_cut);
            mixer.trigger_echolocation_reflection(hr.echo_distance_m);
        }
    }

    if (in.keys_pressed[bind.key_flare]) {
        if (st.fps_ctrl.flare_count > 0u || st.fps_ctrl.free_fly) {
            if (!st.fps_ctrl.free_fly) --st.fps_ctrl.flare_count;
            streamer.throw_flare_or_stone(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, true);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.flare_hiss, 0.72f, 0.0f, lp_cut);
            st.push_caption("[ECHO] Threw magnesium flare — illuminates shafts & dazzles rock-lurkers!");
        } else {
            streamer.throw_flare_or_stone(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, false);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_stone[0], 0.55f, 0.0f, lp_cut);
            st.push_caption("[ECHO] Out of flares (Press 3 to forge from Ore) — threw acoustic echo stone!");
        }
    }

    if (in.keys_pressed[bind.key_blaze]) {
        if (in.keys[bind.key_sprint]) {
            st.fps_ctrl.selected_blaze_symbol =
                static_cast<std::uint8_t>((st.fps_ctrl.selected_blaze_symbol + 1u) % 7u);
            st.push_caption(std::string("[SURVEY] Selected chalk blaze symbol: ") +
                            runtime::InfiniteWorldStreamer::chalk_blaze_symbol_name(st.fps_ctrl.selected_blaze_symbol));
        } else if (streamer.place_chalk_blaze(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz,
                                              st.fps_ctrl.selected_blaze_symbol)) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_stone[0], 0.45f, 0.0f, lp_cut);
            st.push_caption(std::string("[SURVEY] Marked rock wall with chalk blaze [") +
                            runtime::InfiniteWorldStreamer::chalk_blaze_symbol_name(st.fps_ctrl.selected_blaze_symbol) +
                            "] (Shift+B cycles symbol).");
        }
    }

    if (in.keys_pressed[bind.key_piton]) {
        if (st.fps_ctrl.piton_count > 0u || st.fps_ctrl.free_fly) {
            std::string g_msg;
            std::int32_t* rope_ptr = st.fps_ctrl.free_fly ? nullptr : &st.fps_ctrl.rope_remaining_mm;
            if (streamer.anchor_guideline_piton(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, rope_ptr, &g_msg)) {
                if (!st.fps_ctrl.free_fly) --st.fps_ctrl.piton_count;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.78f, 0.0f, lp_cut);
                st.push_caption(g_msg.empty() ? "[GUIDELINE] Anchored steel piton & paid out taut 3D guideline cord!"
                                              : g_msg);
            } else if (!g_msg.empty()) {
                st.push_caption(g_msg);
            }
        } else {
            st.push_caption("[PITON] No steel pitons remaining — press [3] to field-forge from mined Sulfide Ore!");
        }
    }

    auto can_run_recipe = [&](std::uint8_t recipe_id) -> bool {
        if (w.Xi.holds.empty()) return false;
        const auto& r = simulation::recipes_catalog()[recipe_id];
        const auto& h = w.Xi.holds[0];
        for (std::uint8_t i = 0; i < r.input_count; ++i) {
            if (h.goods_units[r.inputs[i].good_id] < r.inputs[i].count) return false;
        }
        return true;
    };
    if (in.keys_pressed[bind.key_craft_1] && !st.fps_ctrl.is_dead) {
        if (st.fps_ctrl.health_hp >= st.fps_ctrl.max_health_hp) {
            st.push_caption("[CRAFT 1] Health is already at 100%.");
        } else if (can_run_recipe(10u)) {
            streamer.dispatch_world_command(
                w, simulation::RecordedCommand{{}, "craft", 0, 10, 0, 0, streamer.origin_chunk(), {}});
            if (st.fps_ctrl.collected_flora > 0u) --st.fps_ctrl.collected_flora;
            st.fps_ctrl.health_hp = std::min(st.fps_ctrl.max_health_hp, st.fps_ctrl.health_hp + 35.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_mycelium, 0.70f, 0.0f, lp_cut);
            st.push_caption("[CRAFT 1] Brewed gram-conserved Antiseptic Medicine (recipe #10: +35 HP)!");
        } else {
            st.push_caption(
                "[CRAFT 1] Need rations + sulfur salt + crystal shard in hold stock (harvest Bioluminescent Flora)!");
        }
    }
    if (in.keys_pressed[bind.key_craft_2] && !st.fps_ctrl.is_dead) {
        if (can_run_recipe(8u)) {
            streamer.dispatch_world_command(
                w, simulation::RecordedCommand{{}, "craft", 0, 8, 0, 0, streamer.origin_chunk(), {}});
            if (st.fps_ctrl.collected_flora > 0u) --st.fps_ctrl.collected_flora;
            st.fps_ctrl.lamp_oil = std::min(100.0f, st.fps_ctrl.lamp_oil + 55.0f);
            st.fps_ctrl.lantern_lit = true;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.flare_hiss, 0.55f, 0.0f, lp_cut);
            st.push_caption("[CRAFT 2] Pressed gram-conserved Lamp Oil (recipe #8: +55% Oil, Davy Lamp relit)!");
        } else {
            st.push_caption("[CRAFT 2] Need 2 fungal rations in hold stock (Press E on Bioluminescent Flora)!");
        }
    }
    if (in.keys_pressed[bind.key_craft_3] && !st.fps_ctrl.is_dead) {
        const bool forged_pitons = can_run_recipe(6u);
        const bool extracted_sulf = can_run_recipe(9u);
        if (forged_pitons || extracted_sulf) {
            if (forged_pitons) {
                streamer.dispatch_world_command(
                    w, simulation::RecordedCommand{{}, "craft", 0, 6, 0, 0, streamer.origin_chunk(), {}});
                st.fps_ctrl.piton_count += 4u;
            }
            if (extracted_sulf) {
                streamer.dispatch_world_command(
                    w, simulation::RecordedCommand{{}, "craft", 0, 9, 0, 0, streamer.origin_chunk(), {}});
                st.fps_ctrl.flare_count += 2u;
                if (st.fps_ctrl.collected_ore > 0u) --st.fps_ctrl.collected_ore;
            }
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.82f, 0.0f, lp_cut);
            st.push_caption("[CRAFT 3] Executed gram-conserved forge/sulfur recipes (#6/#9) for Pitons & Flares!");
        } else {
            st.push_caption(
                "[CRAFT 3] Need steel ingot or mined Sulfide Ore in hold stock (Press R on ore veins / E on cobbles)!");
        }
    }
    if (in.keys_pressed[bind.key_craft_4] && !st.fps_ctrl.is_dead) {
        const bool has_timber = !w.Xi.holds.empty() && w.Xi.holds[0].goods_units[3] > 0;
        if (st.fps_ctrl.piton_count > 0u || has_timber || st.fps_ctrl.free_fly) {
            std::string sh_msg;
            if (streamer.erect_timber_shoring(st.lx, st.ly, st.lz, look_dx, look_dz, &sh_msg)) {
                if (!st.fps_ctrl.free_fly && st.fps_ctrl.piton_count > 0u) --st.fps_ctrl.piton_count;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_wood, 0.88f, 0.0f, lp_cut);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.65f, 0.0f, lp_cut);
            }
            st.push_caption(sh_msg);
        } else {
            st.push_caption("[CRAFT 4] Need 1 Iron Piton/Pin (Press 3 to forge) to brace a Timber Shoring Post!");
        }
    }

    if (in.keys_pressed[bind.key_quicksave]) st.pause_menu.trigger_quicksave = true;
    if (in.keys_pressed[bind.key_quickload]) st.pause_menu.trigger_quickload = true;

    if (in.keys_pressed[bind.key_transit]) {
        st.push_caption(streamer.inspect_survey_transit(st.lx, st.ly, st.lz, st.yaw, st.pitch));
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.35f, 0.0f, lp_cut);
    }
    if (in.keys_pressed[bind.key_parchment_map]) {
        ObjectId pid{1ull, 1ull};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                pid = ent.id;
                break;
            }
        }
        const world::ParchmentMapItem* shown = nullptr;
        if (auto it = w.Kappa.agent_knowledge.find(pid);
            it != w.Kappa.agent_knowledge.end() && !it->second.maps.empty()) {
            shown = &it->second.maps.back();
        } else {
            for (const auto& [aid, ak] : w.Kappa.agent_knowledge) {
                if (!ak.maps.empty()) {
                    shown = &ak.maps.back();
                    break;
                }
            }
        }
        if (shown != nullptr) {
            std::string note =
                shown->annotations.empty() ? std::string("Surveyed passages") : shown->annotations.front();
            st.push_caption("[PARCHMENT MAP] " + std::to_string(shown->known_chunks.size()) + " surveyed sectors" +
                            (shown->contains_outdated_drift ? " (OUTDATED DRIFT)" : "") + " | " + note);
        } else {
            st.push_caption("[PARCHMENT MAP] No parchment survey maps acquired yet (collect maps with [E]).");
        }
    }
    if (in.keys_pressed[bind.key_breadcrumb] && !st.fps_ctrl.is_dead) {
        const auto bc = streamer.place_checkpoint_breadcrumb(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
        st.push_caption(bc.message);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.78f, 0.0f, lp_cut);
    }
    if (in.keys_pressed[bind.key_beacon] && !st.fps_ctrl.is_dead) {
        const auto bs = streamer.toggle_breadcrumb_beacon(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
        st.push_caption(bs.message);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.85f, 0.0f, lp_cut);
    }
    if (in.keys_pressed[bind.key_voice]) {
        if (in.keys[bind.key_sprint]) st.prefer_natural_voice = !st.prefer_natural_voice;
        const char* msg =
            st.prefer_natural_voice
                ? "Safety lamp is steady, and the cavern air is clear and breathable."
                : "Klatt formant synthesizer active. Safety lamp is steady, and the cavern air is breathable.";
        auto tts = audio::synthesize_speech_48k(wk, msg, 120, static_cast<std::uint32_t>(st.frame_num),
                                                st.prefer_natural_voice);
        mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k), 0.94f,
                        0.0f, lp_cut);
        st.push_caption(std::string("[VOICE] [") + tts.backend_tag + "] " + tts.subtitle_text);
    }
    if (st.fps_ctrl.is_dead && in.keys_pressed[bind.key_jump]) {
        streamer.respawn_player(st.lx, st.ly, st.lz, st.fps_ctrl, true);
        st.prev_lx = st.lx;
        st.prev_ly = st.ly;
        st.prev_lz = st.lz;
    }

    if (bind.toggle_crouch && in.keys_pressed[bind.key_crouch]) {
        st.qa_stance_override = false;
        st.crouch_latched = !st.crouch_latched;
    }
    if (bind.toggle_crawl && in.keys_pressed[bind.key_crawl]) {
        st.qa_stance_override = false;
        st.crawl_latched = !st.crawl_latched;
    }
    if (bind.toggle_sprint && in.keys_pressed[bind.key_sprint]) st.sprint_latched = !st.sprint_latched;
    if (bind.toggle_climb && in.keys_pressed[bind.key_jump]) st.climb_latched = !st.climb_latched;
    if (in.keys_pressed[bind.key_crouch] || in.keys_pressed[bind.key_crawl]) st.qa_stance_override = false;

    mv.sprint = bind.toggle_sprint ? st.sprint_latched : in.keys[bind.key_sprint];
    mv.crouch =
        st.qa_stance_override ? st.qa_crouch : (bind.toggle_crouch ? st.crouch_latched : in.keys[bind.key_crouch]);
    mv.crawl = st.qa_stance_override ? st.qa_crawl : (bind.toggle_crawl ? st.crawl_latched : in.keys[bind.key_crawl]);
    mv.jump = in.keys[bind.key_jump] || (bind.toggle_climb && st.climb_latched);
    return mv;
}

void step_play_fixed_movement(const MovementWish& mv, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                              PlayState& st, float fixed_dt_s) {
    ScopedDeterministicFp fp_guard;
    Vec3Mm surge_drag_mN{};
    if (auto it = w.Hcal.surge_grids.find(streamer.origin_chunk()); it != w.Hcal.surge_grids.end()) {
        const int gx = std::clamp(static_cast<int>(st.lx / 1.024f), 0, 31);
        const int gz = std::clamp(static_cast<int>(st.lz / 1.024f), 0, 31);
        const Vec3Mm pvel{static_cast<std::int64_t>(std::llround(st.fps_ctrl.vx * 1000.0)),
                          static_cast<std::int64_t>(std::llround(st.fps_ctrl.vy * 1000.0)),
                          static_cast<std::int64_t>(std::llround(st.fps_ctrl.vz * 1000.0))};
        surge_drag_mN = simulation::compute_surge_drag_force_mN(it->second, gx, gz, pvel, 4500);
    }

    streamer.step_fps_controller(st.lx, st.ly, st.lz, st.fps_ctrl, mv.wish_x, mv.wish_z, mv.fly_y, mv.sprint, mv.jump,
                                 mv.crouch, mv.crawl, fixed_dt_s, st.pitch, st.yaw, surge_drag_mN);
}

void ensure_current_chunk_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D cur_c) {
    const auto plan = streamer.ensure_plan(cur_c.x, cur_c.y, cur_c.z);
    if (!plan) return;
    const bool need_gas = (w.Hcal.gas_grids.find(cur_c) == w.Hcal.gas_grids.end());
    const bool need_surge = (plan->has_water && w.Hcal.surge_grids.find(cur_c) == w.Hcal.surge_grids.end());
    if (need_gas || need_surge) {
        std::uint32_t parent_ch = 0u;
        for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
            if (w.Hcal.chambers[ci].chunk == cur_c) {
                parent_ch = ci;
                break;
            }
        }
        simulation::RecordedCommand gcmd{};
        gcmd.command_type = "enable_grids";
        gcmd.chunk = cur_c;
        gcmd.arg0 = static_cast<std::int64_t>(parent_ch);
        gcmd.arg1 = static_cast<std::int64_t>(std::llround(plan->wind_vx * 1000.0));
        gcmd.arg2 = static_cast<std::int64_t>(std::llround(plan->wind_vz * 1000.0));
        gcmd.arg3 = plan->has_water ? 1LL : 0LL;
        streamer.dispatch_world_command(w, std::move(gcmd));
    }
}

struct StepWorldTiming {
    std::uint64_t creatures_us{0};
    std::uint64_t audio_us{0};
    std::uint64_t dcal_us{0};
    std::uint64_t env_us{0};
    std::uint64_t ps_cmd_us{0};
    std::uint64_t update_player_us{0};
    std::uint64_t cur_sync_us{0};
    std::uint64_t drain_tiers_us{0};
    std::uint64_t drain_warm_us{0};
    std::uint64_t drain_sync_us{0};
};

void drain_play_chunk_sync_queue(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                                 bool drain_all, std::uint64_t sim_step_index, StepWorldTiming* timing_out = nullptr) {
    if (st.chunk_sync_queue.empty()) return;
    auto add_elapsed = [](std::uint64_t& dst, std::uint64_t t0) noexcept {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        dst += (t1 >= t0) ? (t1 - t0) : 0u;
    };
    const std::uint64_t tr_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    const auto tiers = st.chunk_sync_queue.pop_tier_batch(drain_all ? 0u : 6u);
    for (const auto& t : tiers) {
        const auto it = w.Rcal.regions.find(t.chunk);
        if (it != w.Rcal.regions.end() && it->second.tier == t.tier) continue;
        simulation::RecordedCommand tcmd{};
        tcmd.command_type = "set_tier";
        tcmd.chunk = t.chunk;
        tcmd.arg0 = static_cast<std::int64_t>(t.tier);
        streamer.dispatch_world_command(w, std::move(tcmd));
    }
    if (timing_out) add_elapsed(timing_out->drain_tiers_us, tr_t0);
    if (drain_all) {
        const std::uint64_t ds_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
        const auto all_sync = st.chunk_sync_queue.pop_all_sync_chunks();
        for (const auto& c : all_sync) {
            streamer.sync_chunk_to_world(w, c);
        }
        if (timing_out) add_elapsed(timing_out->drain_sync_us, ds_t0);
        return;
    }
    auto is_chunk_synced = [&](ChunkCoord3D c) -> bool {
        if (!w.Gcal.chunk_cache.count(c)) return false;
        for (const auto& ch : w.Hcal.chambers) {
            if (ch.chunk == c) return true;
        }
        return false;
    };
    // Pure performance hint: warm upcoming plans first so heavy 27-neighbor terrain accel jobs
    // never starve plan generation ahead of due_tick.
    // Never read worker readiness to decide which chunk joins the world or when.
    const std::uint64_t wm_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    std::size_t plans_warmed = 0u;
    for (const auto& c : st.chunk_sync_queue.pending_sync_chunks()) {
        if (plans_warmed >= 12u) break;
        if (is_chunk_synced(c)) continue;
        if (!streamer.has_cached_plan(c, true)) {
            streamer.warm_plan_async(c);
            ++plans_warmed;
        }
    }
    std::size_t accels_warmed = 0u;
    for (const auto& c : st.chunk_sync_queue.pending_sync_chunks()) {
        if (accels_warmed >= 2u) break;
        if (is_chunk_synced(c)) continue;
        if (streamer.has_cached_plan(c, true)) {
            streamer.warm_terrain_accel_async(c);
            ++accels_warmed;
        }
    }
    if (timing_out) add_elapsed(timing_out->drain_warm_us, wm_t0);
    const std::uint64_t ds_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    const auto due = st.chunk_sync_queue.pop_due_sync_chunks(sim_step_index, 1u);
    for (const auto& c : due) {
        if (!is_chunk_synced(c)) {
            // If the background plan is late on due_tick, this tick waits synchronously for it.
            streamer.sync_chunk_to_world(w, c);
        }
    }
    if (timing_out) add_elapsed(timing_out->drain_sync_us, ds_t0);
}

void sync_play_tiers_and_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                               ChunkCoord3D prev_c, ChunkCoord3D cur_c, bool drain_all, std::uint64_t sim_step_index,
                               StepWorldTiming* timing_out = nullptr) {
    const std::uint64_t cs_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    ensure_current_chunk_grids(w, streamer, cur_c);
    if (timing_out) {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        timing_out->cur_sync_us += (t1 >= cs_t0) ? (t1 - cs_t0) : 0u;
    }
    st.chunk_sync_queue.enqueue_crossing(prev_c, cur_c, sim_step_index);
    drain_play_chunk_sync_queue(w, streamer, st, drain_all, sim_step_index, timing_out);
}

runtime::LocalEnvironmentSample
step_play_world_and_audio(world::World& w, runtime::InfiniteWorldStreamer& streamer, audio::Mixer& mixer,
                          const PlaySfxBank& sfx, PlayState& st, bool offscreen, bool recording_replay,
                          simulation::ReplaySession& replay_rec, std::uint64_t sim_step_index, float fixed_dt_s,
                          float lp_cut, StepWorldTiming* timing_out = nullptr, bool allow_async_chunk_sync = true,
                          AsyncMusicComposer* music_composer = nullptr) {
    const auto& wk = w.Omega.world_key;
    const auto& pres = w.Omega.rules.presentation;
    auto add_elapsed = [](std::uint64_t& dst, std::uint64_t t0) noexcept {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        dst += (t1 >= t0) ? (t1 - t0) : 0u;
    };

    const std::uint64_t dcal_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.sync_world_edits_from_dcal(w, false, sim_step_index, !offscreen);
    if (timing_out) add_elapsed(timing_out->dcal_us, dcal_t0);

    const std::uint64_t aud0_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    if (st.fps_ctrl.has_completed_melee_result) {
        st.fps_ctrl.has_completed_melee_result = false;
        if (!st.fps_ctrl.completed_melee_report.empty()) {
            st.push_caption(st.fps_ctrl.completed_melee_report);
        }
        if (st.fps_ctrl.completed_melee_hit_enemy) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.90f, 0.0f, lp_cut);
            if (st.fps_ctrl.completed_melee_defeated_enemy) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar, 0.72f, 0.0f, lp_cut);
            }
        }
    }
    if (timing_out) add_elapsed(timing_out->audio_us, aud0_t0);

    float proj_imp = 0.0f;
    bool proj_splash = false;
    runtime::LivingWorldAudioEvents ev{};
    const std::uint64_t cr_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.step_living_entities(st.lx, st.ly, st.lz, st.fps_ctrl, fixed_dt_s, &proj_imp, &proj_splash, &ev, st.yaw);
    if (timing_out) add_elapsed(timing_out->creatures_us, cr_t0);
    const std::uint64_t env_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    const auto env = streamer.sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
    if (timing_out) add_elapsed(timing_out->env_us, env_t0);

    if (env.o2_pct < 10.0f) {
        streamer.apply_player_damage(st.fps_ctrl, 8.5f * fixed_dt_s, "Chokedamp CO2 asphyxiation (<10% O2)");
    }
    const std::uint64_t aud1_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    if (st.fps_ctrl.just_died_this_frame) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.95f, 0.0f, 950.0f);
        st.push_caption("[FALLEN!] " + st.fps_ctrl.last_death_cause + " — Respawning at Checkpoint!");
    } else if (st.fps_ctrl.just_respawned_this_frame) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.88f, 0.0f, lp_cut);
        st.push_caption(streamer.has_checkpoint_breadcrumb()
                            ? "[RESPAWNED] Restored to 100% Health at your Checkpoint Breadcrumb!"
                            : "[RESPAWNED] Restored to 100% Health at Sanctum Checkpoint (0,0,0)!");
    }

    const float flicker_cap = std::clamp(static_cast<float>(pres.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
    if (env.lamp_choked && st.fps_ctrl.lantern_lit) {
        st.fps_ctrl.lantern_lit = false;
        st.push_caption("[GAS] CHOKEDAMP! O2 below 12.5% in floor sump — Davy Safety Lamp extinguished!");
    }
    if (ev.firedamp_deflagration) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.blast, 1.0f, 0.0f, 6500.0f);
        const std::string side =
            game::new_hit_side(st.fps_ctrl, runtime::HitKind::Blast, game::player_mm(streamer, st), st.yaw);
        st.push_caption("[GAS] FIREDAMP DEFLAGRATION! Open flare ignited ceiling CH4 pocket!" +
                        (side.empty() ? side : " Caught by the blast, " + side + "!"));
    }
    const ChunkCoord3D cur_c = streamer.origin_chunk();
    const bool piezo_triggered = streamer.should_trigger_piezo_flash(w, cur_c);
    if (auto pit = w.Psi.chunks.find(cur_c); pit != w.Psi.chunks.end()) {
        if (pit->second.rockburst_this_tick) {
            pit->second.rockburst_this_tick = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.blast, 0.88f, 0.0f, lp_cut);
            st.push_caption("[ROCK-STRESS] ROCKBURST! High-stress brittle rock spalled violently from the crown!");
        } else if (pit->second.precursor_pop_this_tick) {
            pit->second.precursor_pop_this_tick = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.rock_pop, 0.72f, 0.0f, lp_cut);
            st.push_caption(
                "[ROCK-STRESS] Sharp rock precursor pop overhead (Hoek-Brown SF 1.00..1.25) — shore with [4]!");
        }
    }
    if (piezo_triggered) {
        st.piezo_flash = flicker_cap;
        if (auto pit = w.Psi.chunks.find(cur_c); pit != w.Psi.chunks.end() && pit->second.last_tremor_active) {
            pit->second.last_tremor_active = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.78f, 0.0f, 360.0f);
            st.push_caption("[ROCK-STRESS] Micro-tremor shear slip triggered quartz piezoelectric glow!");
        }
    } else {
        st.piezo_flash = std::min(flicker_cap, std::max(0.0f, st.piezo_flash - fixed_dt_s * 1.8f));
    }

    if (ev.player_attacked) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar,
                                   0.95f, 84.0f, ev.predator_pos_mm, lp_cut);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact,
                                   0.85f, 82.0f, ev.predator_pos_mm, lp_cut);
        const std::string side =
            game::new_hit_side(st.fps_ctrl, runtime::HitKind::Bite, game::player_mm(streamer, st), st.yaw);
        char abuf[128];
        std::snprintf(abuf, sizeof(abuf), "[AMBUSH!] Bitten%s%s (-%.0f HP)! Swing Hammer (H/LMB)!",
                      side.empty() ? "" : ", ", side.c_str(), ev.attack_damage);
        st.push_caption(abuf);
    } else if (ev.predator_shriek) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar,
                                   0.82f, 82.0f, ev.predator_pos_mm, lp_cut);
        st.push_caption("[PREDATOR!] Blind Echo Stalker heard your noise — crouch (C) or ready hammer!");
    } else if (!ev.predator_mimic_speech.empty() && !offscreen) {
        auto mimic = audio::synthesize_speech_48k(wk, ev.predator_mimic_speech, 94,
                                                  static_cast<std::uint32_t>(st.frame_num), st.prefer_natural_voice);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Ambience, audio::VoicePriority::Sfx,
                                   std::move(mimic.pcm_mono_48k), 0.56f, 74.0f, ev.predator_pos_mm,
                                   std::min(lp_cut, 2600.0f));
        st.push_caption("[VOICE/MIMIC] Distant distorted echo: \"" + mimic.subtitle_text + "\"");
    }

    if (ev.trap_triggered) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.92f,
                                   80.0f, ev.trap_pos_mm, lp_cut);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact,
                                   0.78f, 78.0f, ev.trap_pos_mm, lp_cut);
        const std::string side =
            game::new_hit_side(st.fps_ctrl, runtime::HitKind::Dart, game::player_mm(streamer, st), st.yaw);
        st.push_caption("[TRAP!] Hit by a dart" + (side.empty() ? side : ", " + side) +
                        " (-20 HP)! Crouch (C) past the trap or [E] to wedge it!");
    }
    st.hoist_sfx_cd = std::max(0.0f, st.hoist_sfx_cd - fixed_dt_s);
    if (ev.hoist_moving && st.hoist_sfx_cd <= 0.0f) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx.cart_roll,
                                   0.42f, 74.0f, ev.hoist_pos_mm, lp_cut);
        st.push_caption("[ECHO] Iron counterweight hoist chains clanking in shaft.");
        st.hoist_sfx_cd = 0.55f;
    }
    st.gate_sfx_cd = std::max(0.0f, st.gate_sfx_cd - fixed_dt_s);
    if (ev.gate_moving && st.gate_sfx_cd <= 0.0f) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.iron_gate,
                                   0.55f, 74.0f, ev.gate_pos_mm, lp_cut);
        st.gate_sfx_cd = 0.22f;
    }
    if (ev.gate_came_to_rest) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact,
                                   0.80f, 78.0f, ev.gate_pos_mm, lp_cut);
    }
    st.surge_sfx_cd = std::max(0.0f, st.surge_sfx_cd - fixed_dt_s);
    if (ev.water_surge_active && st.surge_sfx_cd <= 0.0f) {
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.wade_slosh, 0.40f, 0.0f, lp_cut);
        st.push_caption("[SURGE] Rushing flash-flood water surging through the gallery.");
        st.surge_sfx_cd = 0.45f;
    }
    if (ev.fauna_call && !offscreen) {
        const auto& fclip = (ev.fauna_species_idx == 10u) ? sfx.bat_sonar : sfx.cricket;
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Ambience, audio::VoicePriority::Ambient, fclip,
                                   0.34f, 68.0f, ev.fauna_pos_mm, lp_cut);
        st.push_caption(ev.fauna_species_idx == 10u ? "[ECHO] Cave bat sonar clicks echoing down the vault."
                                                    : "[ECHO] Troglomorphic cave cricket stridulation nearby.");
    }
    if (ev.stepped_mycelium) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_mycelium, 0.55f, 0.0f, lp_cut);
        st.push_caption("[ROCK-STRESS] Stepped on conductive rhizomorph web — seismic pulse sent 20 m!");
    }
    if (ev.talus_baked_this_frame) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.72f, 0.0f, lp_cut);
        st.push_caption("[COLLAPSE] Settled Voronoi rubble baked into permanent Dcal talus bed!");
    }
    if (ev.prop_impact_mps > 2.2f) {
        const float g_pr = std::clamp(ev.prop_impact_mps * 0.11f, 0.22f, 0.85f);
        const auto& pclip = (ev.prop_impact_mat == 3u)
                                ? sfx.iron_gate
                                : ((ev.prop_impact_mat == 2u) ? sfx.step_wood : sfx.step_stone[st.step_cycle++ & 3u]);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, pclip, g_pr,
                                   74.0f, ev.prop_pos_mm, lp_cut);
        st.push_caption("[ECHO] Loose cavern debris clattered across the stone floor.");
    }

    if (proj_splash) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.wade_slosh, 0.65f, 0.0f, lp_cut);
        st.push_caption("[SURGE] Thrown projectile splashed into subterranean water.");
    } else if (proj_imp > 1.8f) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_stone[st.step_cycle++ & 3u],
                        std::clamp(proj_imp * 0.06f, 0.2f, 0.75f), 0.15f, lp_cut);
    }

    if (st.fps_ctrl.entered_water_this_frame) {
        const float g = std::clamp(st.fps_ctrl.water_entry_speed_mps * 0.07f, 0.35f, 1.0f);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.plunge, g, 0.0f, 1800.0f);
        char wbuf[128];
        std::snprintf(wbuf, sizeof(wbuf), "[SURGE] Entered water at %.1f m/s — quadratic drag cushioning!",
                      st.fps_ctrl.water_entry_speed_mps);
        st.push_caption(wbuf);
    }
    if (st.fps_ctrl.landed_this_frame && st.fps_ctrl.impact_speed_mps > 3.2f) {
        const float gain = std::clamp(st.fps_ctrl.impact_speed_mps * 0.075f, 0.28f, 1.0f);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx,
                        (st.fps_ctrl.impact_speed_mps > 8.5f) ? sfx.hard_impact : sfx.step_stone[st.step_cycle++ & 3u],
                        gain, 0.0f, lp_cut);
        if (st.fps_ctrl.impact_speed_mps > 8.5f) {
            char ibuf[128];
            std::snprintf(ibuf, sizeof(ibuf), "[IMPACT] %.1f m/s (%.0f J) hard landing! HP: %.0f%%",
                          st.fps_ctrl.impact_speed_mps, st.fps_ctrl.impact_energy_joules, st.fps_ctrl.health_hp);
            st.push_caption(ibuf);
        }
    } else if (st.fps_ctrl.footstep_this_frame) {
        if (st.fps_ctrl.footstep_wading) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx.wade_slosh, 0.42f, 0.0f, lp_cut);
        } else {
            const auto& clip =
                (st.fps_ctrl.footstep_mat_id == 2u)
                    ? sfx.step_wood
                    : ((st.fps_ctrl.footstep_mat_id == 3u)
                           ? sfx.step_iron
                           : ((st.fps_ctrl.footstep_mat_id == 6u) ? sfx.step_mycelium
                                                                  : sfx.step_stone[st.step_cycle++ & 3u]));
            const float step_db_gain = 0.34f * game_det_db_to_linear(st.fps_ctrl.footstep_db - 44);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, clip,
                            std::clamp(step_db_gain, 0.04f, 0.72f), 0.0f, lp_cut);
        }
    }

    if (!offscreen) {
        st.env_ambience_timer_s -= fixed_dt_s;
        if (st.env_ambience_timer_s <= 0.0f) {
            const auto cur_p = streamer.ensure_plan(cur_c.x, cur_c.y, cur_c.z);
            if (cur_p) {
                const std::uint8_t fam_mask = runtime::select_active_ambience_mask(*cur_p, env);
                for (std::uint8_t k = 0; k < 7u; ++k) {
                    const std::uint8_t fam = static_cast<std::uint8_t>((st.env_ambience_cursor + k) % 7u);
                    if (fam != 1u && (fam_mask & (1u << fam)) != 0u && !sfx.nhpp_ambiences[fam].empty()) {
                        const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.6f;
                        const float g = (fam == 0u || fam == 5u) ? 0.19f : 0.15f;
                        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.nhpp_ambiences[fam],
                                        g, az, std::min(lp_cut, 8500.0f));
                        st.env_ambience_cursor = static_cast<std::uint8_t>((fam + 1u) % 7u);
                        break;
                    }
                }
            }
            st.env_ambience_timer_s = 2.6f + st.next_nhpp_u01() * 1.4f;
        }
        st.drip_timer_s -= fixed_dt_s;
        if (st.drip_timer_s <= 0.0f) {
            const auto drip_plan = streamer.ensure_plan(cur_c.x, cur_c.y, cur_c.z);
            const float drip_u = st.next_nhpp_u01();
            const auto drip = runtime::compute_stalactite_drip_audio(w, cur_c, drip_plan.get(), st.nhpp_rng, drip_u,
                                                                     streamer.chunk_stalactite_drip_tips(cur_c));
            if (drip.active) {
                if (drip.has_tip_pos) {
                    play_diffracted_positional(streamer, mixer, st, audio::BusId::Ambience,
                                               audio::VoicePriority::Ambient, sfx.drips[drip.bubble_clip_index],
                                               drip.gain, 66.0f, drip.tip_pos_mm, lp_cut);
                } else {
                    const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.8f;
                    mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                                    sfx.drips[drip.bubble_clip_index], drip.gain, az, lp_cut);
                }
                st.drip_timer_s = drip.next_interval_s;
            } else if (env.near_waterfall || (drip_plan && drip_plan->has_water)) {
                const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.8f;
                const std::size_t di = static_cast<std::size_t>(st.nhpp_rng & 3u);
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.drips[di], 0.14f, az,
                                lp_cut);
                st.drip_timer_s = 2.6f + st.next_nhpp_u01() * 4.0f;
            } else {
                st.drip_timer_s = 1.5f;
            }
        }
        st.geology_timer_s -= fixed_dt_s;
        if (st.geology_timer_s <= 0.0f) {
            const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.9f;
            float whistle_gain = 0.0f;
            float whistle_hz = 0.0f;
            if (auto pit = w.Psi.chunks.find(cur_c);
                pit != w.Psi.chunks.end() && pit->second.wind_whistle_gain > 0.05f) {
                whistle_gain = pit->second.wind_whistle_gain;
                whistle_hz = pit->second.wind_whistle_hz;
            }
            if (whistle_gain > 0.05f) {
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.shaft_moan,
                                0.12f + 0.25f * whistle_gain, az, std::clamp(whistle_hz * 4.0f, 900.0f, 4800.0f));
                st.push_caption("[WIND] Helmholtz draft whistling through narrow cave throat.");
                st.geology_timer_s = 3.2f + st.next_nhpp_u01() * 3.5f;
            } else {
                const bool shaft_event = (st.next_nhpp_u01() > 0.55f);
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                                shaft_event ? sfx.shaft_moan : sfx.rock_pop, 0.16f, az, 4800.0f);
                if (!shaft_event && env.safety_factor < 1.35f) {
                    st.push_caption("[ROCK-STRESS] Subtle overhead rock creak in low-SF span.");
                }
                st.geology_timer_s = (env.safety_factor < 1.35f ? 3.5f : 8.5f) + st.next_nhpp_u01() * 9.0f;
            }
            simulation::SafetyLampReading cur_lamp{};
            if (auto git = w.Hcal.gas_grids.find(cur_c); git != w.Hcal.gas_grids.end()) {
                cur_lamp =
                    simulation::sample_spatial_gas_lamp(git->second, st.lx, streamer.last_breathing_gas_zone(), st.lz);
            } else if (!w.Hcal.chambers.empty()) {
                cur_lamp = simulation::evaluate_safety_lamp(w.Hcal.chambers[0], streamer.last_breathing_gas_zone());
            }
            if (cur_lamp.audible_hiss && st.fps_ctrl.lantern_lit) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.flare_hiss, 0.42f, 0.0f,
                                std::min(lp_cut, 6200.0f));
                st.push_caption("[DAVY LAMP] Gauze blue flame hiss - FIREDAMP >= 5.0% CH4!");
            }
        }
        if (env.near_waterfall) {
            st.waterfall_timer_s -= fixed_dt_s;
            if (st.waterfall_timer_s <= 0.0f) {
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.plunge, 0.24f,
                                env.waterfall_az_rad, 5500.0f);
                st.waterfall_timer_s = 0.48f;
            }
        }
        st.music_timer_s -= fixed_dt_s;
        if (music_composer != nullptr) {
            if (st.music_timer_s <= 1.2f && !music_composer->busy_or_ready()) {
                const ChunkCoord3D music_c = streamer.origin_chunk();
                const auto sit = w.S.chunks.find(music_c);
                const auto s_cult = (sit != w.S.chunks.end()) ? sit->second.culture : world::CultureId::Deepfolk;
                const auto& cprof = world::culture_profile(s_cult);
                const auto cult = (cprof.musical_mode == 2u)
                                      ? media::audio::MusicCulture::PluckedChamber
                                      : ((cprof.musical_mode == 0u) ? media::audio::MusicCulture::Delver
                                                                    : media::audio::MusicCulture::Deepfolk);
                const auto danger_i = static_cast<std::int32_t>(env.nearest_danger_q16);
                const float next_t = std::clamp(
                    640.0f / static_cast<float>(std::max<std::uint16_t>(60u, cprof.base_tempo_bpm)), 6.2f, 8.6f);
                music_composer->request(wk, cult, w.Omega.now, st.music_section++, 24000 + danger_i / 2, danger_i,
                                        next_t);
            }
            if (st.music_timer_s <= 0.0f) {
                std::vector<float> pcm;
                float next_t = 7.0f;
                if (music_composer->take_ready(pcm, next_t)) {
                    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, std::move(pcm), 0.34f, false);
                    st.music_timer_s = next_t;
                } else {
                    st.music_timer_s = 0.0f;
                }
            }
        } else if (st.music_timer_s <= 0.0f) {
            const ChunkCoord3D music_c = streamer.origin_chunk();
            if (!w.S.chunks.count(music_c)) streamer.sync_chunk_to_world(w, music_c);
            const auto s_cult = w.S.chunks.count(music_c) ? w.S.chunks.at(music_c).culture : world::CultureId::Deepfolk;
            const auto& cprof = world::culture_profile(s_cult);
            const auto cult = (cprof.musical_mode == 2u)
                                  ? media::audio::MusicCulture::PluckedChamber
                                  : ((cprof.musical_mode == 0u) ? media::audio::MusicCulture::Delver
                                                                : media::audio::MusicCulture::Deepfolk);
            const auto danger_i = static_cast<std::int32_t>(env.nearest_danger_q16);
            auto phr = media::audio::compose_cultural_music(wk, cult, w.Omega.now, st.music_section++,
                                                            24000 + danger_i / 2, danger_i, 7600u);
            mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, std::move(phr.pcm_stereo), 0.34f,
                              false);
            st.music_timer_s =
                std::clamp(640.0f / static_cast<float>(std::max<std::uint16_t>(60u, cprof.base_tempo_bpm)), 6.2f, 8.6f);
        }
    }
    if (timing_out) add_elapsed(timing_out->audio_us, aud1_t0);

    {
        const ChunkCoord3D oc = streamer.origin_chunk();
        simulation::RecordedCommand ps_cmd{};
        ps_cmd.command_type = "player_state";
        ps_cmd.chunk = oc;
        ps_cmd.arg0 = oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0));
        ps_cmd.arg1 = oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0));
        ps_cmd.arg2 = oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0));
        const std::int64_t hp_i =
            std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(st.fps_ctrl.health_hp)), 0LL, 100LL);
        const std::int64_t posture_i = static_cast<std::int64_t>(streamer.authoritative_character_body().mode) & 0xFFLL;
        ps_cmd.arg3 = posture_i | (st.fps_ctrl.lantern_lit ? (1LL << 8) : 0LL) | (hp_i << 16);
        const std::uint64_t ps_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
        streamer.dispatch_world_command(w, std::move(ps_cmd));
        if (timing_out) add_elapsed(timing_out->ps_cmd_us, ps_t0);
    }

    const ChunkCoord3D pre_oc = streamer.origin_chunk();
    const std::uint64_t up_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.update_player(st.lx, st.ly, st.lz, st.fps_ctrl.vx, st.fps_ctrl.vy, st.fps_ctrl.vz, offscreen);
    if (timing_out) add_elapsed(timing_out->update_player_us, up_t0);
    const ChunkCoord3D post_oc = streamer.origin_chunk();
    if (post_oc != pre_oc) {
        st.prev_lx -= static_cast<float>(post_oc.x - pre_oc.x) * 32.768f;
        st.prev_ly -= static_cast<float>(post_oc.y - pre_oc.y) * 32.768f;
        st.prev_lz -= static_cast<float>(post_oc.z - pre_oc.z) * 32.768f;
    }
    if (post_oc != st.prev_acoustics_chunk) {
        const ChunkCoord3D prev_c = st.prev_acoustics_chunk;
        st.prev_acoustics_chunk = post_oc;
        if (!w.Gcal.chunk_cache.count(post_oc)) {
            const std::uint64_t cs_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
            streamer.sync_chunk_to_world(w, post_oc);
            if (timing_out) add_elapsed(timing_out->cur_sync_us, cs_t0);
        }
        if (auto pit = w.Psi.chunks.find(post_oc); pit != w.Psi.chunks.end()) {
            const std::uint64_t ac_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
            mixer.configure_cavern_acoustics(pit->second.volume_m3, pit->second.surface_area_m2,
                                             pit->second.mean_absorption);
            if (timing_out) add_elapsed(timing_out->audio_us, ac_t0);
        }
        sync_play_tiers_and_grids(w, streamer, st, prev_c, st.prev_acoustics_chunk, offscreen || recording_replay,
                                  sim_step_index, timing_out);
    } else if (!offscreen && !recording_replay && allow_async_chunk_sync) {
        drain_play_chunk_sync_queue(w, streamer, st, false, sim_step_index, timing_out);
    }
    if (recording_replay && sim_step_index > 0u && (sim_step_index % 2u) == 0u) {
        replay_rec.checkpoints.push_back(simulation::ReplayCheckpoint{
            w.Omega.now, w.compute_authoritative_hash(world::World::HashScope::WithoutPopulation)});
    }
    streamer.register_spawn_window();
    return env;
}

class NoopStaticGpuMeshSink final : public render::StaticGpuMeshSink {
public:
    [[nodiscard]] bool initialized() const noexcept override { return true; }

    Status upload_chunk_mesh(render::RenderChunkMeshKey key, std::uint64_t generation,
                             const std::vector<render::GpuPresentationVertex>& /*vertices*/,
                             const std::vector<std::uint32_t>& /*indices*/) override {
        const auto it = uploaded_.find(key);
        if (it == uploaded_.end() || it->second != generation) {
            uploaded_[key] = generation;
            ++upload_count_;
        }
        return kStatusOk;
    }

    void evict_chunk_mesh(render::RenderChunkMeshKey key) override { uploaded_.erase(key); }
    [[nodiscard]] bool has_chunk_mesh(render::RenderChunkMeshKey key,
                                      std::uint64_t generation = 0u) const noexcept override {
        const auto it = uploaded_.find(key);
        if (it == uploaded_.end()) return false;
        return (generation == 0u) || (it->second == generation);
    }

    void clear_chunk_meshes() override { uploaded_.clear(); }

    [[nodiscard]] std::uint64_t upload_count() const noexcept { return upload_count_; }

private:
    std::map<render::RenderChunkMeshKey, std::uint64_t> uploaded_;
    std::uint64_t upload_count_{0};
};

void prepare_play_render_frame(std::uint32_t width, std::uint32_t height, const world::World& w,
                               runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                               const runtime::LocalEnvironmentSample& env, PlayState& st,
                               const platform::InputState& in, text::GlyphAtlas512& atlas, float time_s,
                               float interp_alpha, float look_dx, float look_dy, float look_dz,
                               const std::filesystem::path& capture_screenshot_bmp_path,
                               render::StaticGpuMeshSink* gpu_sink, render::RenderFrameDesc& frame,
                               std::uint32_t max_static_gpu_uploads_per_frame = 0u) {
    const float a = std::clamp(interp_alpha, 0.0f, 1.0f);
    const float r_lx = st.prev_lx + (st.lx - st.prev_lx) * a;
    const float r_ly = st.prev_ly + (st.ly - st.prev_ly) * a;
    const float r_lz = st.prev_lz + (st.lz - st.prev_lz) * a;

    render::HudCanvas hud(width, height, &atlas);
    simulation::SafetyLampReading lamp{};
    if (auto git = w.Hcal.gas_grids.find(streamer.origin_chunk()); git != w.Hcal.gas_grids.end()) {
        lamp = simulation::sample_spatial_gas_lamp(git->second, r_lx, streamer.last_breathing_gas_zone(), r_lz);
    } else if (!w.Hcal.chambers.empty()) {
        lamp = simulation::evaluate_safety_lamp(w.Hcal.chambers[0], streamer.last_breathing_gas_zone());
    }
    game::build_play_hud(hud, width, height, w, streamer, cur_plan, env, lamp, st, in, look_dx, look_dy, look_dz);

    const float horiz_spd = std::sqrt(st.fps_ctrl.vx * st.fps_ctrl.vx + st.fps_ctrl.vz * st.fps_ctrl.vz);
    const float bob_y = (st.fps_ctrl.grounded && !st.fps_ctrl.free_fly)
                            ? game_det_sin_f(st.fps_ctrl.walk_bob_phase) * std::min(0.038f, horiz_spd * 0.008f)
                            : 0.0f;
    const float cam_y = r_ly - st.fps_ctrl.camera_dip_m + bob_y;
    const float fov_rad = std::clamp(st.user_settings.fov_deg, 55.0f, 105.0f) * (3.14159265f / 180.0f);
    const auto proj = render::make_vulkan_perspective(fov_rad, static_cast<float>(width) / static_cast<float>(height));
    const auto view = render::make_look_at(r_lx, cam_y, r_lz, r_lx + look_dx, cam_y + look_dy, r_lz + look_dz,
                                           game_det_sin_f(st.fps_ctrl.camera_roll_rad),
                                           game_det_cos_f(st.fps_ctrl.camera_roll_rad), 0.0f);
    const auto mvp = render::mul_mat4(proj, view);

    const auto& pres = w.Omega.rules.presentation;
    const float flicker_cap = std::clamp(static_cast<float>(pres.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
    runtime::ScenePresentationOptions sopts{};
    sopts.max_point_lights = pres.max_point_lights;
    sopts.volumetric_dust_enabled = pres.volumetric_dust_enabled;
    sopts.flicker_cap_frac = flicker_cap;
    sopts.max_static_gpu_uploads_per_frame = max_static_gpu_uploads_per_frame;
    sopts.static_gpu_renderer = gpu_sink;
    sopts.static_chunk_draws_out = &frame.static_chunk_draws;
    sopts.static_shadow_chunk_draws_out = &frame.static_shadow_chunk_draws;

    const float ch4_halo = std::max(static_cast<float>(lamp.methane_halo_q16) / 65536.0f, env.ch4_halo);
    const float total_silt = std::clamp(st.fps_ctrl.dynamic_silt_turbidity, 0.0f, 1.0f);
    streamer.build_render_scene(time_s, r_lx, cam_y, r_lz, ch4_halo, st.piezo_flash, total_silt,
                                static_cast<float>(st.shade_mode), frame.world_vertices, frame.world_indices,
                                frame.lights, &frame.shadow_index_count, &mvp,
                                st.fps_ctrl.free_fly ? nullptr : &st.fps_ctrl, st.yaw, st.pitch, &sopts);

    frame.push.mvp = mvp;
    frame.push.camera_pos_mode = {r_lx, cam_y, r_lz, 1.0f};
    const float lamp_r = st.fps_ctrl.lantern_lit ? (st.fps_ctrl.diving ? 13.5f : 18.5f) : 2.8f;
    frame.push.light_pos_radius = {r_lx + 0.28f * game_det_cos_f(st.yaw), cam_y - 0.18f,
                                   r_lz + 0.28f * game_det_sin_f(st.yaw), lamp_r};
    if (st.fps_ctrl.diving) {
        const std::int32_t silt_q16 = static_cast<std::int32_t>(std::lround(total_silt * 121242.0f));
        const float fog_d = physics::silt_turbidity_to_underwater_fog_density(silt_q16);
        frame.push.fog_color_density = {0.015f, 0.085f, 0.095f, fog_d};
        frame.push.key_color_shade = {0.58f, 0.92f, 0.88f, static_cast<float>(st.shade_mode)};
    } else {
        frame.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.028f};
        frame.push.key_color_shade = {st.fps_ctrl.lantern_lit ? 1.0f : 0.24f, st.fps_ctrl.lantern_lit ? 0.78f : 0.28f,
                                      st.fps_ctrl.lantern_lit ? 0.48f : 0.36f, static_cast<float>(st.shade_mode)};
    }
    frame.hud_vertices = hud.vertices();
    frame.render_shadows = pres.shadows_enabled && st.fps_ctrl.lantern_lit;
    frame.max_flicker_frac = flicker_cap;
    frame.capture_screenshot_bmp_path = capture_screenshot_bmp_path;
}

Status render_play_frame(render::VulkanRenderer& vk, const render::RendererInitOptions& ropts, const world::World& w,
                         runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                         const runtime::LocalEnvironmentSample& env, PlayState& st, const platform::InputState& in,
                         text::GlyphAtlas512& atlas, float time_s, float interp_alpha, float look_dx, float look_dy,
                         float look_dz, const std::filesystem::path& capture_screenshot_bmp_path,
                         std::uint64_t* prep_us_out = nullptr) {
    const std::uint64_t prep_t0 = prep_us_out ? platform::Platform::monotonic_time_us() : 0u;
    render::RenderFrameDesc frame{};
    prepare_play_render_frame(ropts.width, ropts.height, w, streamer, cur_plan, env, st, in, atlas, time_s,
                              interp_alpha, look_dx, look_dy, look_dz, capture_screenshot_bmp_path, &vk, frame,
                              ropts.offscreen ? 0u : 2u);
    vk.upload_glyph_atlas(atlas);
    if (prep_us_out) {
        const std::uint64_t prep_t1 = platform::Platform::monotonic_time_us();
        *prep_us_out = (prep_t1 >= prep_t0) ? (prep_t1 - prep_t0) : 0u;
    }
    const Status rf_st = vk.render_frame(frame);
    if (!rf_st.ok() && st.frame_num == 0u) {
        std::cerr << "[islwe_game] Initial render_frame failed: " << (rf_st.message ? rf_st.message : "unknown error")
                  << "\n";
    }
    return rf_st;
}

// The scripted player of `--play-loop-bench --script fight`: hunts the nearest creature, digs, and then leaves the
// chunk through its middle and an open passage. On the way it digs where it is stuck and strikes what comes close. It
// steers by the state of the world, so a world that came out differently also leads it elsewhere. It decides on every
// third step, so that one and three steps per frame get the same input.
constexpr std::int64_t kFightDecisionSteps = 3;
constexpr std::int64_t kFightHuntSteps = 240;
constexpr std::int64_t kFightDigSteps = 60;        // Digs for at most this long before it leaves
constexpr std::int64_t kFightGiveUpDecisions = 40; // Without progress; then the next open portal
constexpr std::int64_t kFightDigs = 2;

struct ScriptedFight {
    Vec3Mm last_eye_mm{};
    ChunkCoord3D route_chunk{};
    std::int64_t digs{0};
    int exit_side{-1}; // East, south, west, north
    bool on_route{false};
    bool passed_middle{false};
    std::int64_t nearest_mm{std::numeric_limits<std::int64_t>::max()}; // To the next waypoint
    std::int64_t without_progress{0};                                  // Decisions

    Vec3Mm next_waypoint(runtime::InfiniteWorldStreamer& streamer, Vec3Mm eye) {
        constexpr std::array<ChunkCoord3D, 4> kSides{{{1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}}};
        const ChunkCoord3D c{floor_div(eye.x, kChunkExtentMm), floor_div(eye.y, kChunkExtentMm),
                             floor_div(eye.z, kChunkExtentMm)};
        const auto plan = streamer.ensure_plan(c.x, c.y, c.z);
        const std::array<bool, 4> open{plan->portal_e, plan->portal_s, plan->portal_w, plan->portal_n};
        const bool new_chunk = !on_route || c != route_chunk;
        if (new_chunk || without_progress >= kFightGiveUpDecisions) {
            const ChunkCoord3D back{route_chunk.x - c.x, 0, route_chunk.z - c.z};
            const int before = new_chunk ? -1 : exit_side;
            exit_side = -1;
            for (int n = 1; n <= 4 && exit_side < 0; ++n) {
                const int s = (before + n) % 4;
                const auto i = static_cast<std::size_t>(s);
                if (open[i] && !(new_chunk && on_route && kSides[i] == back)) exit_side = s;
            }
            route_chunk = c;
            on_route = true;
            passed_middle = false;
            nearest_mm = std::numeric_limits<std::int64_t>::max();
            without_progress = 0;
        }
        const auto at = [&c](float lx, float lz, std::int64_t y) {
            return Vec3Mm{c.x * kChunkExtentMm + std::llround(static_cast<double>(lx) * 1000.0), y,
                          c.z * kChunkExtentMm + std::llround(static_cast<double>(lz) * 1000.0)};
        };
        const Vec3Mm middle = at(plan->hub_lx, plan->hub_lz, eye.y);
        if (!passed_middle && std::llabs(middle.x - eye.x) + std::llabs(middle.z - eye.z) < 3'000LL) {
            passed_middle = true;
            nearest_mm = std::numeric_limits<std::int64_t>::max();
        }
        if (!passed_middle) return middle;
        constexpr float kOutside = 34.0f; // The next chunk begins at 32.768 m
        switch (exit_side) {
        case 0:
            return at(kOutside, plan->portal_e_u, eye.y);
        case 1:
            return at(plan->portal_s_u, kOutside, eye.y);
        case 2:
            return at(32.768f - kOutside, plan->portal_w_u, eye.y);
        case 3:
            return at(plan->portal_n_u, 32.768f - kOutside, eye.y);
        default:
            return Vec3Mm{eye.x + 10'000LL, eye.y, eye.z};
        }
    }

    void decide(std::int64_t step, const world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayState& st,
                platform::InputState& in) {
        const auto& bind = w.Omega.rules.presentation.bindings;
        const ChunkCoord3D oc = streamer.origin_chunk();
        const Vec3Mm eye{oc.x * kChunkExtentMm + std::llround(static_cast<double>(st.lx) * 1000.0),
                         oc.y * kChunkExtentMm + std::llround(static_cast<double>(st.ly) * 1000.0),
                         oc.z * kChunkExtentMm + std::llround(static_cast<double>(st.lz) * 1000.0)};
        auto dist2 = [](Vec3Mm a, Vec3Mm b) noexcept -> std::int64_t {
            const Vec3Mm d{a.x - b.x, a.y - b.y, a.z - b.z};
            return d.x * d.x + d.y * d.y + d.z * d.z;
        };
        const std::int64_t decision = step / kFightDecisionSteps;
        const bool hunting = step < kFightHuntSteps;
        const bool stuck = dist2(eye, last_eye_mm) < 150LL * 150LL;
        last_eye_mm = eye;

        if (!hunting && digs < kFightDigs && step < kFightHuntSteps + kFightDigSteps) {
            st.pitch = -0.9f;
            in.keys_pressed[bind.key_excavate] = true;
            return;
        }

        // The nearest creature; on the way out only one within reach, and only at every other decision
        const std::int64_t max_d2 = hunting ? std::numeric_limits<std::int64_t>::max() : 3'000LL * 3'000LL;
        Vec3Mm target{};
        std::int64_t target_d2 = -1;
        StableId target_id{};
        if (hunting || decision % 2 == 0) {
            for (const auto& e : streamer.snapshot_entities()) {
                const bool is_creature = e.kind == runtime::InteractiveKind::FaunaCreature ||
                                         e.kind == runtime::InteractiveKind::HostilePredator;
                if (!e.active || !is_creature) continue;
                const Vec3Mm middle{e.pos_mm.x, e.pos_mm.y + e.half_h_mm, e.pos_mm.z};
                const std::int64_t d2 = dist2(middle, eye);
                if (d2 > max_d2) continue;
                if (target_d2 < 0 || d2 < target_d2 || (d2 == target_d2 && e.id < target_id)) {
                    target = middle;
                    target_d2 = d2;
                    target_id = e.id;
                }
            }
        }
        const bool in_reach = target_d2 >= 0 && target_d2 <= 3'200LL * 3'200LL;
        const bool on_the_way = target_d2 < 0;
        if (on_the_way) target = next_waypoint(streamer, eye);

        const std::int64_t dx = target.x - eye.x, dy = target.y - eye.y, dz = target.z - eye.z;
        const std::int64_t horiz = isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz));
        st.yaw = static_cast<float>(math::atan2_q16(dx, -dz)) * (1.0f / 65536.0f);
        st.pitch = std::clamp(static_cast<float>(math::atan2_q16(dy, horiz)) * (1.0f / 65536.0f), -1.2f, 1.2f);
        if (on_the_way) {
            if (horiz + 300LL < nearest_mm) {
                nearest_mm = horiz;
                without_progress = 0;
            } else {
                ++without_progress;
            }
            // Around the obstacle, or a wider hole through it
            constexpr std::array<float, 5> kAside{0.0f, 0.7f, -0.7f, 1.4f, -1.4f};
            st.yaw += kAside[static_cast<std::size_t>(without_progress / 4 % 5)];
        }
        if (horiz > 1'200LL) in.keys[bind.key_forward] = true;
        if (!hunting) in.keys[bind.key_sprint] = true;
        if (in_reach) {
            in.keys_pressed[bind.key_hammer] = true;
        } else if (stuck) {
            // Head, middle and feet in turn, so that the hole fits a walking player
            constexpr std::array<float, 3> kDigPitch{0.15f, -0.35f, -0.8f};
            st.pitch = kDigPitch[static_cast<std::size_t>(decision % 3)];
            in.keys_pressed[bind.key_excavate] = true;
        }
    }
};

std::size_t count_sdf_edits(const world::World& w) {
    std::size_t n = 0u;
    for (const auto& [c, edits] : w.Dcal.sdf_edits)
        n += edits.size();
    return n;
}

// The state after one world step of the scripted fight: world, player, creatures, props and rock edits
std::string live_step_hashes(const world::World& w, const runtime::InfiniteWorldStreamer& streamer,
                             const PlayState& st) {
    const ChunkCoord3D oc = streamer.origin_chunk();
    std::vector<std::uint8_t> player;
    for (const std::int64_t v : {oc.x, oc.y, oc.z, static_cast<std::int64_t>(std::llround(st.lx * 1000.0f)),
                                 static_cast<std::int64_t>(std::llround(st.ly * 1000.0f)),
                                 static_cast<std::int64_t>(std::llround(st.lz * 1000.0f)),
                                 static_cast<std::int64_t>(std::llround(st.yaw * 1000.0f)),
                                 static_cast<std::int64_t>(std::llround(st.pitch * 1000.0f)),
                                 static_cast<std::int64_t>(std::llround(st.fps_ctrl.health_hp * 1000.0f))}) {
        append_i64_le(player, v);
    }
    const runtime::LiveStateHashes live = streamer.live_state_hashes();
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.8s-%.8s-%08x-%08x-%08x", hex_encode(w.compute_authoritative_hash()).c_str(),
                  hex_encode(blake3_hash(player)).c_str(), live.creatures, live.props, live.edits);
    return buf;
}

// Creatures plan routes only through chunks that have joined the world, never through one that is merely prepared.
// Where they find no route they walk straight to their goal; that is a single waypoint and does not count.
std::int64_t routes_outside_world(const world::World& w, const runtime::InfiniteWorldStreamer& streamer) {
    constexpr std::int64_t kSearchHeightMm = 720LL; // Above the feet, which the waypoints name
    const auto outside = [&w](Vec3Mm p) {
        return !w.Gcal.chunk_cache.contains(ChunkCoord3D{floor_div(p.x, kChunkExtentMm),
                                                         floor_div(p.y + kSearchHeightMm, kChunkExtentMm),
                                                         floor_div(p.z, kChunkExtentMm)});
    };
    std::int64_t n = 0;
    for (const auto& e : streamer.snapshot_entities()) {
        const auto& route = e.nav_waypoints_mm;
        if (route.size() >= 2u && std::any_of(route.begin(), route.end(), outside)) ++n;
    }
    return n;
}

int run_play_loop_bench(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const std::string preset = args.get("preset", "default");
    if (!config::is_valid_rule_preset(preset)) return game::emit_game_cli_error("invalid preset: " + preset);

    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return game::emit_game_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;

    const auto max_frames_res = args.try_get_i64("frames", 600);
    if (!max_frames_res || *max_frames_res < 1 || *max_frames_res > 10'000) {
        return game::emit_game_cli_error(!max_frames_res ? max_frames_res.error().message
                                                         : "frames must be in 1..10000");
    }
    const std::int64_t max_frames = *max_frames_res;

    const auto w_res = args.try_get_i64("width", 1440);
    const auto h_res = args.try_get_i64("height", 900);
    if (!w_res || !h_res) return game::emit_game_cli_error(!w_res ? w_res.error().message : h_res.error().message);
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*w_res, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*h_res, 240, 2160));

    const auto threads_res = args.try_get_i64("threads", 4);
    if (!threads_res || *threads_res < 0 || *threads_res > 64) {
        return game::emit_game_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
    }
    const std::uint32_t sim_threads = (*threads_res == 0) ? 4u : static_cast<std::uint32_t>(*threads_res);

    const auto worker_delay_ms_res = args.try_get_i64("worker-delay-ms", 0);
    if (!worker_delay_ms_res || *worker_delay_ms_res < 0 || *worker_delay_ms_res > 50) {
        return game::emit_game_cli_error(!worker_delay_ms_res ? worker_delay_ms_res.error().message
                                                              : "worker-delay-ms must be in 0..50");
    }
    const std::uint32_t worker_delay_us = static_cast<std::uint32_t>(*worker_delay_ms_res * 1000LL);
    const bool cold_start = args.has("cold-start");
    const std::string script = args.get("script", "walk");
    if (script != "walk" && script != "fight") {
        return game::emit_game_cli_error("invalid script: " + script + " (walk or fight)");
    }
    const auto steps_per_frame_res = args.try_get_i64("steps-per-frame", 1);
    if (!steps_per_frame_res || *steps_per_frame_res < 1 || *steps_per_frame_res > 5) {
        return game::emit_game_cli_error(!steps_per_frame_res ? steps_per_frame_res.error().message
                                                              : "steps-per-frame must be in 1..5");
    }
    const std::int64_t steps_per_frame = *steps_per_frame_res;
    if (script == "fight" && kFightDecisionSteps % steps_per_frame != 0) {
        return game::emit_game_cli_error("steps-per-frame must be 1 or 3 for a fight, which decides every 3 steps");
    }
    const float frame_dt_s = 0.05f * static_cast<float>(steps_per_frame);

    auto rules_res = config::resolve_rule_stack(preset, seed);
    if (!rules_res) return game::emit_game_cli_error("failed to resolve rule stack");
    config::apply_quality_tier(*rules_res, config::QualityTier::Low);

    PlayState st{};
    st.operating_profile = OperatingProfile::ULive;
    st.controls_hint.active = false;
    if (!apply_cli_presentation_overrides(args, *rules_res, st.user_settings)) {
        return 2;
    }

    world::World w = world::World::create(seed, *rules_res);
    simulation::run_world_genesis(w, rules_res->identity.history_years);
    w.Omega.rules.presentation = rules_res->presentation;
    w.Omega.rules.presentation_hash = rules_res->presentation_hash;

    PlaySfxBank sfx = build_play_sfx_bank(w.Omega.world_key);
    populate_play_ambience_bank(sfx, w.Omega.world_key);

    JobSystem sim_jobs(sim_threads);
    const std::size_t init_mesh_cap = std::max<std::size_t>(32u, w.Omega.rules.presentation.max_cached_chunk_meshes);
    const std::size_t init_plan_cap =
        std::max<std::size_t>(w.Omega.rules.presentation.max_cached_chunk_plans, init_mesh_cap);
    runtime::InfiniteWorldStreamer streamer(w.Omega.master_seed, sim_threads, init_mesh_cap, init_plan_cap);
    streamer.set_walk_tiles(true);
    streamer.set_attached_world(&w);
    streamer.set_async_worker_delay_us(worker_delay_us);
    streamer.sync_chunk_to_world(w, ChunkCoord3D{0, 0, 0});
    streamer.teleport_to_chunk(0, 0, 0, st.lx, st.ly, st.lz, !cold_start);
    if (!cold_start) {
        const ChunkCoord3D oc0 = streamer.origin_chunk();
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (std::llabs(dx) + std::llabs(dy) + std::llabs(dz) <= 1) {
                        streamer.warm_terrain_accel_async(ChunkCoord3D{oc0.x + dx, oc0.y + dy, oc0.z + dz});
                    }
                }
            }
        }
    }
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    st.pitch = -3.0f * (3.14159265f / 180.0f);
    st.last_env = streamer.sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
    if (st.caption_queue.empty()) st.push_caption(st.caption);

    audio::Mixer mixer;
    game::apply_user_settings_to_mixer(st.user_settings, mixer);
    audio::AudioDevice audio_dev;
    audio_dev.start(&mixer, false);
    AsyncMusicComposer music_composer;
    ScopedDeterministicFp fp_post_init;

    text::GlyphAtlas512 atlas;
    NoopStaticGpuMeshSink noop_gpu;
    simulation::ClockSession sim_clock(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
    simulation::ReplaySession dummy_replay{};

    const auto n_reserve = static_cast<std::size_t>(max_frames);
    std::vector<std::uint64_t> step_us_samples;
    std::vector<std::uint64_t> sim_us_samples;
    std::vector<std::uint64_t> sim_input_us_samples;
    std::vector<std::uint64_t> sim_movement_us_samples;
    std::vector<std::uint64_t> sim_creatures_us_samples;
    std::vector<std::uint64_t> awake_creatures_samples;
    std::vector<std::uint64_t> alerted_creatures_samples;
    std::vector<std::uint64_t> sim_world_us_samples;
    std::vector<std::uint64_t> sim_audio_us_samples;
    std::vector<std::uint64_t> render_record_us_samples;
    step_us_samples.reserve(n_reserve);
    sim_us_samples.reserve(n_reserve);
    sim_input_us_samples.reserve(n_reserve);
    sim_movement_us_samples.reserve(n_reserve);
    sim_creatures_us_samples.reserve(n_reserve);
    awake_creatures_samples.reserve(n_reserve);
    alerted_creatures_samples.reserve(n_reserve);
    sim_world_us_samples.reserve(n_reserve);
    sim_audio_us_samples.reserve(n_reserve);
    render_record_us_samples.reserve(n_reserve);

    auto elapsed_since = [](std::uint64_t t0) noexcept -> std::uint64_t {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        return (t1 >= t0) ? (t1 - t0) : 0u;
    };

    std::uint64_t total_world_vertices = 0u;
    std::uint64_t total_world_indices = 0u;
    std::uint64_t total_hud_vertices = 0u;
    std::uint64_t chunk_border_crossings = 0u;
    ScriptedFight fight{};
    platform::InputState fight_input{};
    std::vector<std::string> step_hashes;
    std::int64_t outside_routes = 0;

    for (std::int64_t f = 0; f < max_frames; ++f) {
        const ChunkCoord3D frame_oc_before = streamer.origin_chunk();
        const auto& bind = w.Omega.rules.presentation.bindings;
        platform::InputState in{};
        if (script == "fight") {
            fight_input.keys_pressed = {};
            if ((f * steps_per_frame) % kFightDecisionSteps == 0) {
                fight_input = {};
                fight.decide(f * steps_per_frame, w, streamer, st, fight_input);
            }
            in = fight_input;
            in.mouse_captured = true;
        } else {
            in.mouse_captured = true;
            in.raw_mouse_dx = ((f % 120) < 60) ? 3.0f : -3.0f;
            in.raw_mouse_dy = ((f % 80) < 40) ? 0.5f : -0.5f;
            const std::int64_t seg = f % 100;
            if (seg < 55) {
                in.keys[bind.key_forward] = true;
            } else if (seg < 75) {
                in.keys[bind.key_right] = true;
            } else if (seg < 95) {
                in.keys[bind.key_back] = true;
            }
            if (f >= 200 && f < 260) in.keys[bind.key_crouch] = true;
            if (f >= 360 && f < 420) in.keys[bind.key_sprint] = true;
            if (f == 120 || f == 280 || f == 440) in.keys_pressed[bind.key_hammer] = true;
        }

        float look_dx = game_det_sin_f(st.yaw) * game_det_cos_f(st.pitch);
        float look_dy = game_det_sin_f(st.pitch);
        float look_dz = -game_det_cos_f(st.yaw) * game_det_cos_f(st.pitch);
        const float lp_cut = st.fps_ctrl.diving ? 650.0f : 16500.0f;

        const std::uint64_t frame_t0 = platform::Platform::monotonic_time_us();
        st.tick_captions(frame_dt_s);
        const std::size_t edits_before = count_sdf_edits(w);
        const MovementWish mv = process_play_frame_input_and_actions(in, w, streamer, mixer, sfx, st, frame_dt_s,
                                                                     look_dx, look_dy, look_dz, lp_cut, false);
        if (count_sdf_edits(w) > edits_before) ++fight.digs;
        const std::uint64_t f_sim_input_us = elapsed_since(frame_t0);

        std::uint64_t f_sim_movement_us = 0u;
        std::uint64_t f_sim_creatures_us = 0u;
        std::uint64_t cb_audio_us = 0u;
        const std::uint64_t clk_t0 = platform::Platform::monotonic_time_us();
        (void)sim_clock.advance_real_time_with_callback(
            w, kEnvStepTicks20Hz * steps_per_frame,
            [&](std::int64_t step_ticks) {
                static_assert(kEnvStepTicks20Hz == 3LL * kPhysicsStepTicks60Hz);
                const float fixed_dt_s = static_cast<float>(step_ticks) / static_cast<float>(kWorldTicksPerSecond);
                const int physics_substeps = (step_ticks == kEnvStepTicks20Hz) ? 3 : 1;
                const float phys_dt_s =
                    (step_ticks == kEnvStepTicks20Hz)
                        ? (static_cast<float>(kPhysicsStepTicks60Hz) / static_cast<float>(kWorldTicksPerSecond))
                        : fixed_dt_s;
                st.prev_lx = st.lx;
                st.prev_ly = st.ly;
                st.prev_lz = st.lz;
                const std::uint64_t mv_t0 = platform::Platform::monotonic_time_us();
                for (int sub = 0; sub < physics_substeps; ++sub) {
                    step_play_fixed_movement(mv, w, streamer, st, phys_dt_s);
                }
                f_sim_movement_us += elapsed_since(mv_t0);
                StepWorldTiming swt{};
                st.last_env =
                    step_play_world_and_audio(w, streamer, mixer, sfx, st, false, false, dummy_replay,
                                              sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt, true, &music_composer);
                if (script == "fight") {
                    step_hashes.push_back(live_step_hashes(w, streamer, st));
                    outside_routes += routes_outside_world(w, streamer);
                }
                f_sim_creatures_us += swt.creatures_us;
                cb_audio_us += swt.audio_us;
            },
            &sim_jobs, 5u);
        if (streamer.origin_chunk() != frame_oc_before) ++chunk_border_crossings;
        const std::uint64_t clock_total_us = elapsed_since(clk_t0);
        const std::uint64_t accounted_us = f_sim_movement_us + f_sim_creatures_us + cb_audio_us;
        const std::uint64_t f_sim_world_us = (clock_total_us > accounted_us) ? (clock_total_us - accounted_us) : 0u;

        const std::uint64_t aud_t0 = platform::Platform::monotonic_time_us();
        game::apply_user_settings_to_mixer(st.user_settings, mixer);
        audio_dev.pump(static_cast<std::uint32_t>(50000 * steps_per_frame));
        const std::uint64_t f_sim_audio_us = cb_audio_us + elapsed_since(aud_t0);
        const std::uint64_t sim_end_us = platform::Platform::monotonic_time_us();

        const auto cur_plan =
            streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y, streamer.origin_chunk().z);
        render::RenderFrameDesc frame{};
        prepare_play_render_frame(req_w, req_h, w, streamer, *cur_plan, st.last_env, st, in, atlas,
                                  static_cast<float>(st.frame_num) * frame_dt_s, 1.0f, look_dx, look_dy, look_dz, {},
                                  &noop_gpu, frame);
        const std::uint64_t frame_end_us = platform::Platform::monotonic_time_us();

        total_world_vertices += frame.world_vertices.size();
        total_world_indices += frame.world_indices.size();
        total_hud_vertices += frame.hud_vertices.size();

        const std::uint64_t step_us =
            std::max<std::uint64_t>(1u, (frame_end_us >= frame_t0) ? (frame_end_us - frame_t0) : 0u);
        const std::uint64_t sim_us = (sim_end_us >= frame_t0) ? (sim_end_us - frame_t0) : 0u;
        const std::uint64_t render_record_us = (frame_end_us >= sim_end_us) ? (frame_end_us - sim_end_us) : 0u;

        step_us_samples.push_back(step_us);
        sim_us_samples.push_back(sim_us);
        sim_input_us_samples.push_back(f_sim_input_us);
        sim_movement_us_samples.push_back(f_sim_movement_us);
        sim_creatures_us_samples.push_back(f_sim_creatures_us);
        awake_creatures_samples.push_back(static_cast<std::uint64_t>(streamer.last_perception().awake_creatures));
        alerted_creatures_samples.push_back(static_cast<std::uint64_t>(streamer.last_perception().alerted_creatures));
        sim_world_us_samples.push_back(f_sim_world_us);
        sim_audio_us_samples.push_back(f_sim_audio_us);
        render_record_us_samples.push_back(render_record_us);
        ++st.frame_num;
    }

    audio_dev.stop();

    const ChunkCoord3D final_oc = streamer.origin_chunk();
    const Blake3Hash world_hash = w.compute_authoritative_hash();
    std::string digest_input =
        hex_encode(world_hash) + "|" + std::to_string(final_oc.x) + "," + std::to_string(final_oc.y) + "," +
        std::to_string(final_oc.z) + "|" + std::to_string(sim_clock.total_steps()) + "|" +
        std::to_string(sim_clock.total_steps()) + "|" + std::to_string(std::llround(st.lx * 1000.0f)) + "," +
        std::to_string(std::llround(st.ly * 1000.0f)) + "," + std::to_string(std::llround(st.lz * 1000.0f)) + "|" +
        std::to_string(std::llround(st.yaw * 1000.0f)) + "," + std::to_string(std::llround(st.pitch * 1000.0f));
    for (const auto& h : step_hashes)
        digest_input += "|" + h;
    const Blake3Hash state_digest = blake3_hash(digest_input);

    const std::uint64_t step_p50_us = game::nearest_rank_percentile_u64(step_us_samples, 50.0);
    const std::uint64_t step_p99_us = game::nearest_rank_percentile_u64(step_us_samples, 99.0);
    const std::uint64_t sim_p50_us = game::nearest_rank_percentile_u64(sim_us_samples, 50.0);
    const std::uint64_t sim_input_p50_us = game::nearest_rank_percentile_u64(sim_input_us_samples, 50.0);
    const std::uint64_t sim_movement_p50_us = game::nearest_rank_percentile_u64(sim_movement_us_samples, 50.0);
    const std::uint64_t sim_creatures_p50_us = game::nearest_rank_percentile_u64(sim_creatures_us_samples, 50.0);
    const std::uint64_t awake_creatures_p50 = game::nearest_rank_percentile_u64(awake_creatures_samples, 50.0);
    const std::uint64_t awake_creatures_max =
        awake_creatures_samples.empty()
            ? 0u
            : *std::max_element(awake_creatures_samples.begin(), awake_creatures_samples.end());
    const std::uint64_t alerted_creatures_p50 = game::nearest_rank_percentile_u64(alerted_creatures_samples, 50.0);
    const std::uint64_t sim_world_p50_us = game::nearest_rank_percentile_u64(sim_world_us_samples, 50.0);
    const std::uint64_t sim_audio_p50_us = game::nearest_rank_percentile_u64(sim_audio_us_samples, 50.0);
    const std::uint64_t render_record_p50_us = game::nearest_rank_percentile_u64(render_record_us_samples, 50.0);

    const bool ok = (static_cast<std::int64_t>(st.frame_num) == max_frames &&
                     static_cast<std::int64_t>(sim_clock.total_steps()) == max_frames * steps_per_frame &&
                     total_world_vertices > 0u && total_hud_vertices > 0u);

    JsonValue out = JsonValue::object();
    out["ok"] = ok;
    out["mode"] = "play-loop-bench";
    out["seed_hex"] = hex_encode(seed);
    out["tier"] = std::string(config::quality_tier_lower_name(w.Omega.rules.presentation.quality_tier));
    out["width"] = static_cast<std::int64_t>(req_w);
    out["height"] = static_cast<std::int64_t>(req_h);
    out["threads"] = static_cast<std::int64_t>(sim_threads);
    out["worker_delay_ms"] = *worker_delay_ms_res;
    out["frames"] = max_frames;
    out["script"] = script;
    out["steps_per_frame"] = steps_per_frame;
    out["digs"] = fight.digs;
    out["melee_hits"] = static_cast<std::int64_t>(st.fps_ctrl.melee_hits_total);
    out["chunk_border_crossings"] = static_cast<std::int64_t>(chunk_border_crossings);
    out["sim_steps_20hz"] = static_cast<std::int64_t>(sim_clock.total_steps());
    out["step_p50_us"] = static_cast<std::int64_t>(step_p50_us);
    out["step_p99_us"] = static_cast<std::int64_t>(step_p99_us);
    out["sim_p50_us"] = static_cast<std::int64_t>(sim_p50_us);
    out["sim_input_p50_us"] = static_cast<std::int64_t>(sim_input_p50_us);
    out["sim_movement_p50_us"] = static_cast<std::int64_t>(sim_movement_p50_us);
    out["sim_creatures_p50_us"] = static_cast<std::int64_t>(sim_creatures_p50_us);
    out["awake_creatures_p50"] = static_cast<std::int64_t>(awake_creatures_p50);
    out["awake_creatures_max"] = static_cast<std::int64_t>(awake_creatures_max);
    out["alerted_creatures_p50"] = static_cast<std::int64_t>(alerted_creatures_p50);
    out["sim_world_p50_us"] = static_cast<std::int64_t>(sim_world_p50_us);
    out["sim_audio_p50_us"] = static_cast<std::int64_t>(sim_audio_p50_us);
    out["render_record_p50_us"] = static_cast<std::int64_t>(render_record_p50_us);
    out["total_world_vertices"] = static_cast<std::int64_t>(total_world_vertices);
    out["total_world_indices"] = static_cast<std::int64_t>(total_world_indices);
    out["total_hud_vertices"] = static_cast<std::int64_t>(total_hud_vertices);
    out["static_chunk_uploads"] = static_cast<std::int64_t>(noop_gpu.upload_count());
    out["final_chunk_x"] = final_oc.x;
    out["final_chunk_y"] = final_oc.y;
    out["final_chunk_z"] = final_oc.z;
    out["world_hash"] = hex_encode(world_hash);
    out["state_digest"] = hex_encode(state_digest);
    if (script == "fight") {
        out["routes_outside_world"] = outside_routes;
        out["step_hashes"] = JsonValue::Array(step_hashes.begin(), step_hashes.end());
    }
    std::cout << out.to_canonical_json() << "\n";
    return ok ? 0 : 1;
}

int run_play(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    g_play_quit_signal = 0;
    const auto prev_sigint = std::signal(SIGINT, handle_play_quit_signal);
    const auto prev_sigterm = std::signal(SIGTERM, handle_play_quit_signal);
    struct SignalRestorer {
        void (*sigint)(int);
        void (*sigterm)(int);
        ~SignalRestorer() {
            std::signal(SIGINT, sigint);
            std::signal(SIGTERM, sigterm);
        }
    } restore_signals{prev_sigint, prev_sigterm};

    release_support::install_crash_handlers("crash_reports");
    const std::string preset = args.get("preset", "default");
    if (!config::is_valid_rule_preset(preset)) return game::emit_game_cli_error("invalid preset: " + preset);

    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return game::emit_game_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;

    const bool no_gpu = args.has("no-gpu");
    const bool offscreen = args.has("offscreen") || no_gpu;
    const bool suppress_dialog = offscreen || args.has("no-messagebox");
    const auto max_frames_res = args.try_get_i64("frames", offscreen ? 4 : 0);
    if (!max_frames_res || *max_frames_res < 0) {
        return game::emit_game_cli_error(!max_frames_res ? max_frames_res.error().message : "frames must be >= 0");
    }
    const std::int64_t max_frames = *max_frames_res;
    const auto w_res = args.try_get_i64("width", offscreen ? 1280 : 1440);
    const auto h_res = args.try_get_i64("height", offscreen ? 720 : 900);
    if (!w_res || !h_res) return game::emit_game_cli_error(!w_res ? w_res.error().message : h_res.error().message);
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*w_res, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*h_res, 240, 2160));
    const bool has_capture_time = args.has("capture-time");
    const auto ct_res = args.try_get_f64("capture-time", 2.5);
    if (!ct_res) return game::emit_game_cli_error(ct_res.error().message);
    const float capture_time_s = has_capture_time ? static_cast<float>(*ct_res) : 0.0f;

    const auto threads_res = args.try_get_i64("threads", 0);
    if (!threads_res || *threads_res < 0 || *threads_res > 64) {
        return game::emit_game_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
    }
    const std::uint32_t sim_threads = static_cast<std::uint32_t>(*threads_res);

    const auto chunk_res = args.try_get_chunk({0, 0, 0});
    if (!chunk_res) return game::emit_game_cli_error(chunk_res.error().message);
    const auto dx_res = args.try_get_f64("dx", 0.0);
    const auto dy_res = args.try_get_f64("dy", 0.0);
    const auto dz_res = args.try_get_f64("dz", 0.0);
    const auto yaw_res = args.try_get_f64("yaw-deg", 0.0);
    const auto pitch_res = args.try_get_f64("pitch-deg", -3.0);
    if (!dx_res) return game::emit_game_cli_error(dx_res.error().message);
    if (!dy_res) return game::emit_game_cli_error(dy_res.error().message);
    if (!dz_res) return game::emit_game_cli_error(dz_res.error().message);
    if (!yaw_res) return game::emit_game_cli_error(yaw_res.error().message);
    if (!pitch_res) return game::emit_game_cli_error(pitch_res.error().message);

    StartupLogger startup_log(args);
    {
        const std::string mode_s = no_gpu ? "no-gpu" : (offscreen ? "offscreen" : "play");
        const std::string detail =
            "version=" + std::string(kEngineVersion) + " mode=" + mode_s + " seed=" + hex_encode(seed);
        startup_log.log_phase("start", "ok", detail);
    }

    auto rules_res = config::resolve_rule_stack(preset, seed);
    if (!rules_res) {
        return report_fatal_startup_error(startup_log, "config", "failed to resolve rule stack", suppress_dialog, 0u,
                                          2);
    }

    OperatingProfile op_profile = OperatingProfile::ULive;
    if (args.has("profile")) {
        const std::string prof = args.get("profile", "live");
        if (prof == "live") {
            op_profile = OperatingProfile::ULive;
        } else if (prof == "bounded") {
            op_profile = OperatingProfile::UBounded;
        } else if (prof == "cine") {
            op_profile = OperatingProfile::UCine;
        } else if (prof == "lab") {
            op_profile = OperatingProfile::ULab;
        } else {
            startup_log.finalize(2, 0u, "invalid --profile");
            return game::emit_game_cli_error("invalid --profile (expected live|bounded|cine|lab): " + prof);
        }
    }

    PlayState st{};
    st.operating_profile = op_profile;
    st.saves_dir = tools::default_user_data_dir() / "saves";
    st.settings_file_path = tools::default_user_data_dir() / "settings.json";
    if (args.has("continue") && args.has("world")) {
        startup_log.finalize(2, 0u, "--continue cannot be combined with --world");
        return game::emit_game_cli_error("--continue cannot be combined with --world");
    }
    if (args.has("autosave-interval-s")) {
        const auto as_res = args.try_get_i64("autosave-interval-s", game::kDefaultAutosaveIntervalSeconds);
        const bool valid_as = as_res.has_value() && (*as_res == 0 || (*as_res >= game::kMinAutosaveIntervalSeconds &&
                                                                      *as_res <= game::kMaxAutosaveIntervalSeconds));
        if (!valid_as) {
            startup_log.finalize(2, 0u, "invalid --autosave-interval-s");
            return game::emit_game_cli_error(
                !as_res ? as_res.error().message : "--autosave-interval-s must be 0 (disabled) or in 5..600 seconds");
        }
        st.autosave_interval_s = static_cast<double>(*as_res);
    }
    if (!offscreen) {
        (void)game::load_user_settings(st.settings_file_path, st.user_settings);
        // Low that the game chose for the last graphics device is not kept: this start may use a faster one.
        // Any other tier is the player's own, also in a file from before 3.3.0, which has no quality_tier_explicit.
        if (!st.user_settings.quality_tier_explicit && st.user_settings.quality_tier == config::QualityTier::Low) {
            st.user_settings.quality_tier = rules_res->presentation.quality_tier;
        }
        game::apply_user_settings_to_rules(st.user_settings, *rules_res);
    }
    st.controls_hint.active = !offscreen && !st.user_settings.controls_hint_seen;
    const bool explicit_tier_cli =
        args.has("tier") || args.has("quality") || args.has("hardware-tier") || args.has("rules-toml");
    const bool has_explicit_tier = explicit_tier_cli || (!offscreen && st.user_settings.quality_tier_explicit);
    const game::UserSettings settings_without_options = st.user_settings;
    if (!apply_cli_presentation_overrides(args, *rules_res, st.user_settings)) {
        startup_log.finalize(2, 0u, "invalid CLI presentation override");
        return 2;
    }
    game::keep_own_settings(settings_without_options, st.user_settings);

    // Discover, verify & mount sandboxed .islwepak mod packages (§16.2, §16.2.2, AP8-A2, AP8-D1)
    {
        const bool explicit_mods = args.has("mods-dir");
        const std::filesystem::path mods_dir =
            explicit_mods ? std::filesystem::path(args.get("mods-dir")) : (tools::default_user_data_dir() / "mods");
        if (explicit_mods || std::filesystem::exists(mods_dir)) {
            auto mounted = tools::mount_mod_packages(mods_dir);
            if (!mounted) {
                startup_log.finalize(2, 0u, "mod package mount failed");
                return game::emit_game_cli_error("mod package mount failed: " + mounted.error().message);
            }
            for (const auto& mp : *mounted) {
                st.mounted_mod_ids.push_back(mp.package_id_utf8);
            }
            if (!st.mounted_mod_ids.empty()) {
                st.push_caption("[MODS] Mounted " + std::to_string(st.mounted_mod_ids.size()) +
                                " verified .islwepak package(s): " + st.mounted_mod_ids.front());
            }
        }
    }

    std::string preferred_gpu;
    bool preferred_gpu_allow_fallback = false;
    if (args.has("gpu")) {
        preferred_gpu = args.get("gpu", "");
        if (preferred_gpu.empty() || preferred_gpu == "true") {
            startup_log.finalize(2, 0u, "invalid --gpu argument");
            return game::emit_game_cli_error("--gpu requires a device index or name");
        }
    } else if (!offscreen && !st.user_settings.preferred_gpu.empty()) {
        preferred_gpu = st.user_settings.preferred_gpu;
        preferred_gpu_allow_fallback = true;
    }

    // Open the native OS window and initialize Vulkan FIRST so users see a live loading screen immediately
    // (< 0.5 s) instead of waiting > 2 s with no window during world genesis and audio synthesis.
    platform::Platform plat;
    {
        platform::WindowConfig wcfg{};
        wcfg.title = "Procedural Dungeons";
        wcfg.width = req_w;
        wcfg.height = req_h;
        wcfg.video = !offscreen;
        wcfg.resizable = !offscreen;
        if (!plat.init(wcfg)) {
            return report_fatal_startup_error(startup_log, "window", "failed to initialize platform/window backend",
                                              suppress_dialog);
        }
        plat.set_gamepad_button_map(game::make_gamepad_button_map(rules_res->presentation.bindings));
        if (!offscreen) {
            if (st.user_settings.fullscreen) plat.set_fullscreen(true);
            std::cerr << "[Procedural Dungeons] platform_backend="
                      << platform::window_backend_name(plat.native_handle().backend)
                      << " dpi_scale=" << plat.dpi_scale() << "\n";
        }
        char win_buf[192];
        std::snprintf(win_buf, sizeof(win_buf), "backend=%s width=%u height=%u dpi_scale=%.2f",
                      offscreen ? "offscreen" : platform::window_backend_name(plat.native_handle().backend),
                      plat.width(), plat.height(), plat.dpi_scale());
        startup_log.log_phase("window", "ok", win_buf);
    }

    render::VulkanRenderer vk;
    render::RendererInitOptions ropts{};
    ropts.width = offscreen ? req_w : plat.width();
    ropts.height = offscreen ? req_h : plat.height();
    ropts.offscreen = offscreen;
    ropts.vsync = st.user_settings.vsync;
    ropts.shadow_cubemap_size = rules_res->presentation.shadow_cubemap_size;
    ropts.render_scale_q8 = rules_res->presentation.render_scale_q8;
    ropts.display_refresh_hz = plat.display_refresh_hz();
    ropts.preferred_gpu = preferred_gpu;
    ropts.preferred_gpu_allow_fallback = preferred_gpu_allow_fallback;
    ropts.window = plat.native_handle();
    ropts.on_startup_phase = StartupLogger::vulkan_phase_cb;
    ropts.on_startup_phase_user = &startup_log;
    if (!no_gpu) {
        Status vk_st = vk.init(ropts);
        bool saved_gpu_failed = false;
        if (!vk_st.ok() && preferred_gpu_allow_fallback) {
            // The saved device is there but does not start. Without this the menu to choose another is out of reach.
            saved_gpu_failed = true;
            const auto failed_tel = vk.telemetry();
            if (!failed_tel.gpu_name.empty()) ropts.failed_gpu_index = failed_tel.gpu_index;
            ropts.preferred_gpu.clear();
            vk_st = vk.init(ropts);
        }
        if (!vk_st.ok()) {
            const auto vtel = vk.telemetry();
            const std::string fail_phase = vtel.failed_phase.empty() ? std::string("vulkan_init") : vtel.failed_phase;
            plat.shutdown();
            return report_fatal_startup_error(startup_log, fail_phase,
                                              vk_st.message ? vk_st.message : "unknown Vulkan error", suppress_dialog,
                                              0u, 1, vtel.failure_kind, vtel.detected_api_version);
        }
        const auto vtel = vk.telemetry();
        st.pause_menu.available_gpus = vtel.available_gpu_names;
        if ((vtel.gpu_fallback_used || saved_gpu_failed) && !preferred_gpu.empty()) {
            st.gpu_message = "[GPU] Saved device \"" + preferred_gpu + "\" unavailable; using " + vtel.gpu_name;
            st.push_caption(st.gpu_message);
        }
        if (vtel.width >= 64u && vtel.height >= 64u) {
            ropts.width = vtel.width;
            ropts.height = vtel.height;
        }
        config::DeviceClass dev_class = config::DeviceClass::Other;
        switch (vtel.device_type) {
        case render::VulkanDeviceType::Other:
            dev_class = config::DeviceClass::Other;
            break;
        case render::VulkanDeviceType::IntegratedGpu:
            dev_class = config::DeviceClass::IntegratedGpu;
            break;
        case render::VulkanDeviceType::DiscreteGpu:
            dev_class = config::DeviceClass::DiscreteGpu;
            break;
        case render::VulkanDeviceType::VirtualGpu:
            dev_class = config::DeviceClass::VirtualGpu;
            break;
        case render::VulkanDeviceType::Cpu:
            dev_class = config::DeviceClass::Cpu;
            break;
        }
        const config::QualityTier configured_tier = rules_res->presentation.quality_tier;
        const config::QualityTier selected_tier = config::select_quality_tier_for_device(
            configured_tier, dev_class, vtel.is_software_rasterizer, has_explicit_tier);
        const char* tier_source = explicit_tier_cli
                                      ? "cli"
                                      : ((!offscreen && st.user_settings.quality_tier_explicit)
                                             ? "settings"
                                             : ((selected_tier != configured_tier) ? "auto_device" : "default"));
        if (selected_tier != configured_tier) {
            config::apply_quality_tier(*rules_res, selected_tier);
            if (!offscreen && st.user_settings.render_scale_pct >= 50u && st.user_settings.render_scale_pct <= 100u) {
                rules_res->presentation.render_scale_q8 =
                    game::render_scale_pct_to_q8(st.user_settings.render_scale_pct, selected_tier);
            }
            st.user_settings.quality_tier = selected_tier;
            ropts.shadow_cubemap_size = rules_res->presentation.shadow_cubemap_size;
            const Status sc_st = vk.reconfigure_shadow_cubemap(ropts.shadow_cubemap_size);
            if (!sc_st.ok()) {
                vk.shutdown();
                plat.shutdown();
                return report_fatal_startup_error(
                    startup_log, "quality_tier", sc_st.message ? sc_st.message : "failed to reconfigure shadow cubemap",
                    suppress_dialog);
            }
            ropts.render_scale_q8 = rules_res->presentation.render_scale_q8;
            const Status rs_st = vk.set_render_scale(ropts.render_scale_q8);
            if (!rs_st.ok()) {
                vk.shutdown();
                plat.shutdown();
                return report_fatal_startup_error(startup_log, "quality_tier",
                                                  rs_st.message ? rs_st.message : "failed to apply render scale",
                                                  suppress_dialog);
            }
        }
        const auto qt_tel = vk.telemetry();
        char qt_buf[320];
        std::snprintf(qt_buf, sizeof(qt_buf),
                      "tier=%s source=%s device_type=%s software=%d render_scale_q8=%u scene_width=%u scene_height=%u "
                      "display_width=%u display_height=%u",
                      config::quality_tier_lower_name(selected_tier), tier_source, config::device_class_name(dev_class),
                      vtel.is_software_rasterizer ? 1 : 0, static_cast<unsigned>(qt_tel.render_scale_q8),
                      qt_tel.scene_width, qt_tel.scene_height, qt_tel.width, qt_tel.height);
        startup_log.log_phase("quality_tier", "ok", qt_buf);
    } else {
        startup_log.log_phase("vulkan_instance", "skipped", "reason=no-gpu");
        startup_log.log_phase("vulkan_device", "skipped", "reason=no-gpu");
        startup_log.log_phase("swapchain", "skipped", "reason=no-gpu");
        const char* tier_source =
            explicit_tier_cli ? "cli"
                              : ((!offscreen && st.user_settings.quality_tier_explicit) ? "settings" : "default");
        const auto qt_sc = render::compute_scaled_scene_extent(req_w, req_h, rules_res->presentation.render_scale_q8);
        char qt_buf[320];
        std::snprintf(qt_buf, sizeof(qt_buf),
                      "tier=%s source=%s device_type=none software=0 render_scale_q8=%u scene_width=%u scene_height=%u "
                      "display_width=%u display_height=%u",
                      config::quality_tier_lower_name(rules_res->presentation.quality_tier), tier_source,
                      static_cast<unsigned>(rules_res->presentation.render_scale_q8), qt_sc.width, qt_sc.height, req_w,
                      req_h);
        startup_log.log_phase("quality_tier", "ok", qt_buf);
    }
    ScopedDeterministicFp fp_post_vk;

    text::GlyphAtlas512 atlas;
    auto emit_loading_progress = [&](std::string_view stage, std::string_view subtitle, int pct) -> bool {
        const int clamped_pct = std::clamp(pct, 0, 100);
        if (!offscreen && !no_gpu) {
            plat.poll_events();
            if (plat.input().quit_requested || g_play_quit_signal != 0) {
                return false;
            }
            char sub_buf[160];
            std::snprintf(sub_buf, sizeof(sub_buf), "%.*s (%d%%)", static_cast<int>(subtitle.size()), subtitle.data(),
                          clamped_pct);
            render_loading_screen_frame(vk, ropts, atlas, sub_buf, static_cast<float>(clamped_pct) * 0.01f);
            plat.poll_events();
        }
        char prog_buf[160];
        std::snprintf(prog_buf, sizeof(prog_buf), "stage=%.*s progress=%d", static_cast<int>(stage.size()),
                      stage.data(), clamped_pct);
        startup_log.log_phase("loading_screen", "ok", prog_buf);
        return !(!offscreen && (plat.input().quit_requested || g_play_quit_signal != 0));
    };
    auto quit_during_loading = [&]() -> int {
        const auto raw_tel = plat.raw_mouse_telemetry();
        if (!no_gpu) vk.shutdown();
        plat.shutdown();
        startup_log.finalize(0, 0u, "quit_during_loading", &raw_tel, st.max_look_delta_rad);
        return 0;
    };
    if (!emit_loading_progress("world_genesis", "Loading world genesis...", 15)) {
        return quit_during_loading();
    }

    world::World w{};
    std::filesystem::path resolved_world_path;
    bool loaded_existing_world = false;
    bool loaded_player_state = false;
    persistence::PlayerStateSnapshot init_player_state{};
    std::string startup_continue_msg;
    if (args.has("continue")) {
        game::ContinueSaveResolution cres = game::resolve_continue_latest(st.saves_dir);
        log_continue_resolution(startup_log, cres);
        startup_continue_msg = cres.user_message;
        st.continue_message = cres.user_message;
        if (!cres.skipped_corrupt.empty()) {
            std::cerr << "[Procedural Dungeons] " << cres.user_message << "\n";
        }
        if (cres.found_valid) {
            w = std::move(cres.world);
            resolved_world_path = cres.chosen_path;
            st.expedition_dir = game::expedition_dir_of_save(cres.chosen_path);
            loaded_existing_world = true;
            if (cres.has_player_state) {
                init_player_state = std::move(cres.player_state);
                loaded_player_state = true;
            }
        }
    }
    std::filesystem::path kept_copy;
    std::string open_error;
    const bool have_world =
        loaded_existing_world ||
        load_or_create_play_world(args, *rules_res, seed, st.operating_profile, w, resolved_world_path,
                                  loaded_existing_world, loaded_player_state, init_player_state, kept_copy, open_error);
    if (!kept_copy.empty()) report_kept_copy(startup_log, kept_copy);
    if (!have_world) {
        if (!no_gpu) vk.shutdown();
        plat.shutdown();
        return report_fatal_startup_error(startup_log, "world_load",
                                          open_error.empty() ? "failed to load or create world" : open_error,
                                          suppress_dialog, 0u, 2);
    }
    // Always preserve session presentation preferences (quality/locale/bindings/UI scale) over loaded snapshots
    w.Omega.rules.presentation = rules_res->presentation;
    w.Omega.rules.presentation_hash = rules_res->presentation_hash;

    if (!emit_loading_progress("audio_banks", "Synthesizing audio banks...", 40)) {
        return quit_during_loading();
    }

    const std::string record_replay_path = args.get("record-replay", "");
    const bool recording_replay = !record_replay_path.empty();

    simulation::ReplaySession replay_rec{};
    if (recording_replay) {
        replay_rec.master_seed = w.Omega.master_seed;
        replay_rec.preset_id = preset;
        replay_rec.history_years = rules_res->identity.history_years;
        replay_rec.fixed_step_ticks = kEnvStepTicks20Hz;
        replay_rec.identity_hash = w.Omega.rules.identity_hash;
        replay_rec.gameplay_hash = w.Omega.rules.gameplay_hash;
    }

    st.prefer_natural_voice = args.has("natural-voice");
    if (args.has("world")) {
        st.save_file_path = resolved_world_path;
        st.save_file_is_world_file = true;
    } else if (!st.expedition_dir.empty()) {
        st.save_file_path = game::quicksave_path(st.expedition_dir);
    }

    JobSystem sim_jobs(sim_threads);
    std::vector<float> prebuilt_air_bed;
    PlaySfxBank sfx = build_play_sfx_bank(w.Omega.world_key, &sim_jobs, !offscreen, &prebuilt_air_bed);

    if (!emit_loading_progress("starting_chunk", "Generating starting cavern chunk...", 65)) {
        return quit_during_loading();
    }

    const bool is_software_gpu = (!no_gpu && vk.telemetry().is_software_rasterizer);
    const bool force_fast_start = args.has("force-fast-start");
    const bool fast_live_startup = runtime::should_use_fast_live_startup(runtime::FastStartPolicyInput{
        offscreen, recording_replay, args.has("screenshot"), is_software_gpu, force_fast_start});
    const std::uint32_t stream_threads =
        runtime::choose_streamer_worker_threads(sim_threads, is_software_gpu, args.has("threads"));
    const std::size_t init_mesh_cap = std::max<std::size_t>(32u, w.Omega.rules.presentation.max_cached_chunk_meshes);
    const std::size_t init_plan_cap =
        std::max<std::size_t>(w.Omega.rules.presentation.max_cached_chunk_plans, init_mesh_cap);
    auto streamer_ptr = std::make_unique<runtime::InfiniteWorldStreamer>(w.Omega.master_seed, stream_threads,
                                                                         init_mesh_cap, init_plan_cap);
    streamer_ptr->set_walk_tiles(true);
    streamer_ptr->set_attached_world(&w);
    if (recording_replay) {
        streamer_ptr->set_world_command_sink(
            [&](const simulation::RecordedCommand& cmd) { replay_rec.commands.push_back(cmd); });
    }

    if (loaded_existing_world && loaded_player_state) {
        restore_player_state_snapshot(init_player_state, w, *streamer_ptr, st, fast_live_startup);
    } else {
        streamer_ptr->sync_chunk_to_world(w, *chunk_res);
        streamer_ptr->sync_world_edits_from_dcal(w, loaded_existing_world);
        streamer_ptr->teleport_to_chunk(chunk_res->x, chunk_res->y, chunk_res->z, st.lx, st.ly, st.lz, true,
                                        fast_live_startup);
    }
    if (args.has("chunk") || args.has("chunk3") || args.has("cx") || args.has("cy") || args.has("cz")) {
        streamer_ptr->sync_chunk_to_world(w, *chunk_res);
        streamer_ptr->teleport_to_chunk(chunk_res->x, chunk_res->y, chunk_res->z, st.lx, st.ly, st.lz, true,
                                        fast_live_startup);
    }
    streamer_ptr->sync_chunk_to_world(w, streamer_ptr->origin_chunk());
    streamer_ptr->sync_world_edits_from_dcal(w, false);
    if (!offscreen) {
        const ChunkCoord3D oc0 = streamer_ptr->origin_chunk();
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (std::llabs(dx) + std::llabs(dy) + std::llabs(dz) <= 1) {
                        streamer_ptr->warm_terrain_accel_async(ChunkCoord3D{oc0.x + dx, oc0.y + dy, oc0.z + dz});
                    }
                }
            }
        }
    }
    if (args.has("dx")) st.lx += static_cast<float>(*dx_res);
    if (args.has("dy")) st.ly += static_cast<float>(*dy_res);
    if (args.has("dz")) st.lz += static_cast<float>(*dz_res);
    if (args.has("dx") || args.has("dy") || args.has("dz")) {
        streamer_ptr->sync_authoritative_body_from_local(st.lx, st.ly, st.lz, st.fps_ctrl);
    }
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    if (args.has("yaw-deg")) st.yaw = static_cast<float>(*yaw_res) * (3.14159265f / 180.0f);
    if (args.has("pitch-deg")) {
        st.pitch = std::clamp(static_cast<float>(*pitch_res) * (3.14159265f / 180.0f), -1.42f, 1.42f);
    }
    st.last_env = streamer_ptr->sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
    if (!startup_continue_msg.empty()) {
        st.push_caption(startup_continue_msg, 12.0f);
    } else if (st.caption_queue.empty()) {
        st.push_caption(st.caption);
    }
    {
        const auto oc = streamer_ptr->origin_chunk();
        const auto first_plan = streamer_ptr->ensure_plan(oc.x, oc.y, oc.z);
        const std::string_view arch =
            first_plan ? runtime::chunk_archetype_display_name(first_plan->archetype, "en") : std::string_view("?");
        char chunk_buf[256];
        std::snprintf(chunk_buf, sizeof(chunk_buf),
                      "chunk=(%lld,%lld,%lld) archetype=\"%.*s\" fast_start=%d forced=%d stream_threads=%u",
                      static_cast<long long>(oc.x), static_cast<long long>(oc.y), static_cast<long long>(oc.z),
                      static_cast<int>(arch.size()), arch.data(), fast_live_startup ? 1 : 0, force_fast_start ? 1 : 0,
                      static_cast<unsigned>(stream_threads));
        startup_log.log_phase("first_chunk", "ok", chunk_buf);
    }
    {
        const auto now = std::filesystem::file_time_type::clock::now();
        for (auto& expedition : game::list_expeditions(st.saves_dir)) {
            const auto age = std::chrono::duration_cast<std::chrono::seconds>(now - expedition.last_saved).count();
            st.pause_menu.expeditions.push_back(game::ExpeditionChoice{
                std::move(expedition.dir), std::move(expedition.label), game::format_save_age(age)});
        }
        game::StartupContinuePromptInput prompt_in{};
        prompt_in.offscreen = offscreen;
        prompt_in.no_gpu = no_gpu;
        prompt_in.has_world_arg = args.has("world");
        prompt_in.has_new_arg = args.has("new");
        prompt_in.has_continue_arg = args.has("continue");
        prompt_in.has_seed_arg = args.has("seed");
        prompt_in.has_frames_arg = args.has("frames");
        prompt_in.has_screenshot_arg = args.has("screenshot");
        prompt_in.has_record_replay_arg = recording_replay;
        prompt_in.has_save_candidate = !st.pause_menu.expeditions.empty();
        if (game::should_open_startup_continue_menu(prompt_in)) {
            st.pause_menu.open = true;
            st.pause_menu.startup_prompt = true;
            st.pause_menu.page = 0;
            st.pause_menu.cursor = 0;
            st.pause_menu.mouse_pos_initialized = false;
            startup_log.log_phase("continue_prompt", "ok",
                                  "expeditions=" + std::to_string(st.pause_menu.expeditions.size()));
        }
    }

    if (!emit_loading_progress("pbr_atlas", "Uploading PBR material atlas...", 85)) {
        return quit_during_loading();
    }
    if (!no_gpu) {
        upload_game_pbr_atlas_13(vk, w.Omega.world_key, w.Omega.rules.presentation.pbr_texture_size, &sim_jobs);
        if (!offscreen) plat.poll_events();
    }
    if (!emit_loading_progress("ready", "Entering cavern...", 100)) {
        return quit_during_loading();
    }

    audio::Mixer mixer;
    game::apply_user_settings_to_mixer(st.user_settings, mixer);
    audio::AudioDevice audio_dev;
    audio_dev.start(&mixer, !offscreen);
    ScopedDeterministicFp fp_post_init;

    AsyncMusicComposer music_composer;
    game::AsyncAutosaver autosaver(st.expedition_dir, game::choose_next_autosave_slot(st.expedition_dir));
    const bool autosave_enabled = !offscreen && !recording_replay && st.operating_profile != OperatingProfile::ULab &&
                                  st.autosave_interval_s > 0.0;
    if (!offscreen) {
        auto air_bed = !prebuilt_air_bed.empty()
                           ? std::move(prebuilt_air_bed)
                           : media::audio::synthesize_nhpp_ambience(w.Omega.world_key,
                                                                    media::audio::AmbienceFamily::Airflow, 9500u, 90u);
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.14f, 0.0f, 9000.0f,
                        true);
        const ChunkCoord3D music_c = streamer_ptr->origin_chunk();
        const auto sit = w.S.chunks.find(music_c);
        const auto s_cult = (sit != w.S.chunks.end()) ? sit->second.culture : world::CultureId::Deepfolk;
        const auto& cprof = world::culture_profile(s_cult);
        const auto cult = (cprof.musical_mode == 2u)
                              ? media::audio::MusicCulture::PluckedChamber
                              : ((cprof.musical_mode == 0u) ? media::audio::MusicCulture::Delver
                                                            : media::audio::MusicCulture::Deepfolk);
        const auto danger_i = static_cast<std::int32_t>(st.last_env.nearest_danger_q16);
        const float next_t =
            std::clamp(640.0f / static_cast<float>(std::max<std::uint16_t>(60u, cprof.base_tempo_bpm)), 6.2f, 8.6f);
        music_composer.request(w.Omega.world_key, cult, w.Omega.now, st.music_section++, 24000 + danger_i / 2, danger_i,
                               next_t);
    }

    runtime::LoopbackQaServer qa_srv;
    if (args.has("input-listen")) {
        const std::string raw_port = args.get("input-listen", "19777");
        std::int64_t port_i64 = 19777;
        if (raw_port != "true") {
            std::from_chars_result pr = std::from_chars(raw_port.data(), raw_port.data() + raw_port.size(), port_i64);
            if (pr.ec != std::errc{} || pr.ptr != raw_port.data() + raw_port.size() || port_i64 < 1 ||
                port_i64 > 65535) {
                std::cerr << "[islwe_game] Invalid --input-listen port (must be 1..65535): " << raw_port << "\n";
                audio_dev.stop();
                qa_srv.stop();
                if (!no_gpu) vk.shutdown();
                plat.shutdown();
                startup_log.finalize(2, 0u, "invalid --input-listen port");
                return 2;
            }
        }
        if (!qa_srv.start(static_cast<std::uint16_t>(port_i64))) {
            std::cerr << "[islwe_game] Failed to start loopback QA server on 127.0.0.1:" << port_i64 << " ("
                      << qa_srv.last_error() << ")\n";
            audio_dev.stop();
            qa_srv.stop();
            if (!no_gpu) vk.shutdown();
            plat.shutdown();
            startup_log.finalize(2, 0u, "failed to start loopback QA server");
            return 2;
        }
    }

    simulation::ClockSession sim_clock(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
    std::uint64_t time_us_rem = 0u;
    const std::uint64_t t0_us = platform::Platform::monotonic_time_us();
    std::uint64_t prev_us = t0_us;
    std::uint32_t last_pbr_size = w.Omega.rules.presentation.pbr_texture_size;

    constexpr std::size_t kMaxFrameSamples = 131'072u;
    game::FrameTimeSamples frame_samples{};
    std::uint64_t gpu_ts_sample_count = 0u;
    int post_cross_frames_rem = 0;
    std::uint64_t trace_slow_us = 0u;
    int trace_emitted = 0;
    if (const char* tr_env = std::getenv("ISLWE_TRACE_SLOW_FRAME_MS"); tr_env && *tr_env) {
        const long long tr_ms = std::atoll(tr_env);
        if (tr_ms > 0) trace_slow_us = static_cast<std::uint64_t>(tr_ms) * 1000u;
    }
    std::filesystem::path pending_qa_screenshot_path;
    std::vector<std::uint8_t> pending_qa_keys;
    auto record_sample = [](std::vector<std::uint64_t>& vec, std::uint64_t total_count, std::uint64_t val) {
        if (vec.size() < kMaxFrameSamples) {
            vec.push_back(val);
        } else {
            vec[static_cast<std::size_t>(total_count % kMaxFrameSamples)] = val;
        }
    };
    auto elapsed_since = [](std::uint64_t t0) noexcept -> std::uint64_t {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        return (t1 >= t0) ? (t1 - t0) : 0u;
    };

    while (!plat.input().quit_requested && !st.pause_menu.quit_requested && g_play_quit_signal == 0) {
        const std::uint64_t frame_start_us = platform::Platform::monotonic_time_us();
        const ChunkCoord3D frame_oc_before = streamer_ptr->origin_chunk();
        std::uint64_t f_sim_input_us = 0u;
        std::uint64_t f_sim_movement_us = 0u;
        std::uint64_t f_sim_creatures_us = 0u;
        std::uint64_t f_sim_world_us = 0u;
        std::uint64_t f_sim_audio_us = 0u;
        std::uint64_t f_world_tick_us = 0u;
        std::uint32_t f_live_steps = 0u;
        StepWorldTiming f_swt{};
        std::uint64_t f_render_record_us = 0u;
        std::uint64_t f_render_submit_us = 0u;
        std::uint64_t f_render_wait_display_us = 0u;
        std::uint64_t inp0_t0 = frame_start_us;
        if (!offscreen) {
            plat.poll_events();
            if (!no_gpu) {
                const auto tel0 = vk.telemetry();
                if (plat.width() >= 64u && plat.height() >= 64u &&
                    (plat.width() != tel0.width || plat.height() != tel0.height)) {
                    (void)vk.resize(plat.width(), plat.height());
                }
                const auto tel_cur = vk.telemetry();
                if (tel_cur.width >= 64u && tel_cur.height >= 64u) {
                    ropts.width = tel_cur.width;
                    ropts.height = tel_cur.height;
                }
            }
        }
        if (!pending_qa_keys.empty()) {
            auto& minp = plat.mutable_input();
            static_assert(std::tuple_size_v<decltype(minp.keys_pressed)> >= 256u);
            for (const std::uint8_t vk_code : pending_qa_keys) {
                minp.keys_pressed[vk_code] = true;
            }
            pending_qa_keys.clear();
        }
        st.hammer_hit_rock_this_frame = false;
        st.world_loaded_this_frame = false;
        bool guide_lamp_toggled = false;
        const auto& in = plat.input();
        auto& pres = w.Omega.rules.presentation;
        auto& bind = pres.bindings;

        // Click-to-capture, Esc release/pause, and M capture toggle (Work Item 11, Part A §10)
        const game::MouseCapturePauseAction input_act = game::evaluate_mouse_capture_and_pause(
            game::MouseCapturePauseInput{in.keys_pressed[bind.key_pause], in.keys_pressed[bind.key_mouse_capture],
                                         in.lmb_pressed, offscreen, in.mouse_captured, st.pause_menu.open,
                                         st.pause_menu.page, st.pause_menu.rebind_slot, st.pause_menu.startup_prompt});
        if (input_act.return_to_pause_main_page) {
            st.pause_menu.page = 0;
            st.pause_menu.cursor = 0;
        } else if (input_act.ask_new_expedition) {
            st.pause_menu.page = game::PauseMenuState::kNewExpeditionPage;
            st.pause_menu.cursor = 1; // Back
        } else if (input_act.close_pause_menu) {
            st.pause_menu.open = false;
        } else if (input_act.open_pause_menu) {
            st.pause_menu.open = true;
            st.pause_menu.page = 0;
            st.pause_menu.cursor = 0;
            st.pause_menu.rebind_slot = -1;
        }
        if (input_act.set_capture) {
            plat.set_mouse_capture(input_act.capture_value);
            if (input_act.released_by_escape) {
                st.push_caption("[MOUSE] Cursor released - click viewport to capture, ESC again for Pause Menu");
            }
        }

        if (!st.pause_menu.open) {
            if (in.keys_pressed[bind.key_free_fly]) {
                st.fps_ctrl.free_fly = !st.fps_ctrl.free_fly;
                st.fps_ctrl.vy = 0.0f;
                st.push_caption(st.fps_ctrl.free_fly ? "[MODE] Free-Fly Spectator (E/Q vertical)"
                                                     : "[MODE] Grounded First-Person Physics");
            }
            if (in.keys_pressed[bind.key_lantern]) {
                st.fps_ctrl.lantern_lit = !st.fps_ctrl.lantern_lit;
                guide_lamp_toggled = true;
                st.push_caption(st.fps_ctrl.lantern_lit
                                    ? "[GAS] Davy Safety Lantern ignited."
                                    : "[GAS] Lantern doused — sighted NPCs lose visual lock in darkness!");
            }
            if (in.keys_pressed[platform::Platform::kKeyF2]) {
                const std::uint16_t next_q8 =
                    (pres.ui_scale_q8 < 320u)
                        ? 320u
                        : ((pres.ui_scale_q8 < 384u) ? 384u : ((pres.ui_scale_q8 < 448u) ? 448u : 256u));
                pres.ui_scale_q8 = next_q8;
                st.user_settings.ui_scale_q8 = next_q8;
                st.user_settings.own.ui_scale_q8.reset();
                w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
                char ubuf[96];
                std::snprintf(ubuf, sizeof(ubuf), "[UI] Accessibility HUD scale set to %.2fx (F2)",
                              static_cast<float>(next_q8) / 256.0f);
                st.push_caption(ubuf);
            }
            if (in.keys_pressed[platform::Platform::kKeyF3]) {
                pres.locale = (pres.locale == "en") ? "ar" : ((pres.locale == "ar") ? "en-XA" : "en");
                st.user_settings.locale = pres.locale;
                st.user_settings.own.locale.reset();
                w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
                st.push_caption("[VOICE] Locale switched to " + pres.locale + " — " +
                                std::string(text::localize_string(pres.locale, "ui.new_world")));
            }
            if (in.keys_pressed[0x73]) { // F4
                bind.toggle_crouch = !bind.toggle_crouch;
                bind.toggle_sprint = bind.toggle_crouch;
                bind.toggle_climb = bind.toggle_crouch;
                st.user_settings.edit_bindings([&bind](auto& b) {
                    b.toggle_crouch = bind.toggle_crouch;
                    b.toggle_sprint = bind.toggle_sprint;
                    b.toggle_climb = bind.toggle_climb;
                });
                st.crouch_latched = st.sprint_latched = st.climb_latched = false;
                w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
                st.push_caption(bind.toggle_crouch
                                    ? "[MODE] Hold-to-Toggle Stance/Sprint/Climb ENABLED (Accessibility §15.5)"
                                    : "[MODE] Standard Hold Stance/Sprint/Climb restored");
            }
            if (in.keys_pressed[0x75]) { // F6: Diagnostic shade mode cycle (AP7-D17)
                st.shade_mode = (st.shade_mode + 1) % 5;
                static constexpr const char* kShadeNames[5] = {"Lit GGX PBR", "World Normals", "Albedo", "Depth",
                                                               "LOD Tiers"};
                st.push_caption(std::string("[SHADE F6] Diagnostic mode: ") + kShadeNames[st.shade_mode]);
            }
            if (in.keys_pressed[bind.key_frame_times]) {
                st.user_settings.show_frame_times = !st.user_settings.show_frame_times;
                st.push_caption(
                    "[" + game::format_vk_label(bind.key_frame_times) +
                    (st.user_settings.show_frame_times ? "] Frame time display on" : "] Frame time display off"));
                if (!offscreen) save_settings_or_say_so(st);
            }
        }

        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const std::uint64_t dt_us = (now_us >= prev_us) ? (now_us - prev_us) : 0u;
        prev_us = now_us;

        const float frame_dt_s =
            (offscreen || has_capture_time) ? 0.05f : std::clamp(static_cast<float>(dt_us) * 1e-6f, 0.0005f, 0.25f);
        st.tick_captions(frame_dt_s);

        std::int64_t elapsed_ticks = 0;
        if (offscreen || has_capture_time) {
            elapsed_ticks = sim_clock.fixed_step_ticks();
        } else {
            const std::uint64_t total_us = dt_us + time_us_rem;
            const std::int32_t elapsed_ms = static_cast<std::int32_t>(std::min<std::uint64_t>(total_us / 1000u, 250u));
            elapsed_ticks = static_cast<std::int64_t>(elapsed_ms) * kTicksPerMillisecond;
            time_us_rem = (total_us >= 250'000u) ? 0u : (total_us % 1000u);
        }

        float look_dx = game_det_sin_f(st.yaw) * game_det_cos_f(st.pitch);
        float look_dy = game_det_sin_f(st.pitch);
        float look_dz = -game_det_cos_f(st.yaw) * game_det_cos_f(st.pitch);
        const float lp_cut = st.fps_ctrl.diving ? 650.0f : 16500.0f;

        if (st.pause_menu.trigger_continue) {
            st.pause_menu.trigger_continue = false;
            execute_continue(startup_log, w, streamer_ptr, stream_threads, recording_replay, replay_rec, vk, no_gpu,
                             last_pbr_size, autosaver, mixer, sfx, st, lp_cut);
            prev_us = platform::Platform::monotonic_time_us();
            time_us_rem = 0u;
        }
        if (st.pause_menu.trigger_quicksave) {
            st.pause_menu.trigger_quicksave = false;
            execute_quicksave(w, *streamer_ptr, autosaver, mixer, sfx, st, lp_cut);
        }
        if (st.pause_menu.trigger_quickload) {
            st.pause_menu.trigger_quickload = false;
            execute_quickload(startup_log, w, streamer_ptr, stream_threads, recording_replay, replay_rec, vk, no_gpu,
                              last_pbr_size, mixer, sfx, st, lp_cut);
            prev_us = platform::Platform::monotonic_time_us();
            time_us_rem = 0u;
        }

        {
            game::AutosaveCompletion ares{};
            if (autosaver.take_completion(ares)) {
                st.autosave_count = ares.completed_count;
                startup_log.log_phase("autosave", ares.ok ? "ok" : "error", autosave_log_detail(ares));
                if (!ares.ok) st.push_caption("[AUTOSAVE FAILED] " + ares.error);
            }
        }

        qa_srv.poll([&](const JsonValue& cmd) -> JsonValue {
            runtime::QaDispatchContext qctx{};
            qctx.world = &w;
            qctx.streamer = streamer_ptr.get();
            qctx.fps_ctrl = &st.fps_ctrl;
            qctx.lx = &st.lx;
            qctx.ly = &st.ly;
            qctx.lz = &st.lz;
            qctx.prev_lx = &st.prev_lx;
            qctx.prev_ly = &st.prev_ly;
            qctx.prev_lz = &st.prev_lz;
            qctx.yaw = &st.yaw;
            qctx.pitch = &st.pitch;
            qctx.look_dx = &look_dx;
            qctx.look_dy = &look_dy;
            qctx.look_dz = &look_dz;
            qctx.paused = &st.paused;
            qctx.menu_open = st.pause_menu.open;
            qctx.startup_continue_prompt = st.pause_menu.startup_prompt;
            qctx.frame_num = st.frame_num;
            qctx.autosave_count = st.autosave_count;
            qctx.mouse_captured = in.mouse_captured;
            qctx.controls_hint_visible = st.controls_hint.active && !st.pause_menu.open;
            qctx.frame_times_visible = st.user_settings.show_frame_times;
            qctx.frame_times_text =
                game::format_frame_time_overlay_text(st.frametime_overlay.displayed(), bind.key_frame_times).line1;
            const game::GuideHintContext guide_ctx{st.fps_ctrl.lantern_lit, streamer_ptr->has_checkpoint_breadcrumb()};
            qctx.guide_visible = st.first_session_guide.visible() && !st.pause_menu.open;
            qctx.guide_step = game::guide_step_name(st.first_session_guide.step);
            qctx.guide_hint_text = game::format_first_session_guide_hint(
                st.first_session_guide, w.Omega.rules.presentation.bindings, guide_ctx);
            qctx.lamp_lit = guide_ctx.lamp_lit;
            qctx.on_press_key = [&](const std::string& label) -> bool {
                const std::uint8_t vk_code = game::parse_vk_label(label);
                if (vk_code == 0u) return false;
                pending_qa_keys.push_back(vk_code);
                return true;
            };
            qctx.last_caption = st.caption;
            qctx.continue_message = st.continue_message;
            qctx.gpu_message = st.gpu_message;
            qctx.scene_width = no_gpu ? 0u : vk.telemetry().scene_width;
            qctx.qa_stance_override = &st.qa_stance_override;
            qctx.qa_crouch = &st.qa_crouch;
            qctx.qa_crawl = &st.qa_crawl;
            qctx.on_caption = [&](const std::string& msg) { st.push_caption(msg); };
            qctx.on_hammer_tap = [&](bool hollow, float wall_m, float echo_m) {
                auto tap = media::audio::synthesize_modal(
                    w.Omega.world_key, media::audio::ModalPreset::HollowWallHammerTap, hollow ? wall_m : 3.6f, 260u);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.85f, 0.0f,
                                lp_cut);
                mixer.trigger_echolocation_reflection(echo_m);
            };
            qctx.on_sluice_toggle = [&]() {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.plunge, 0.82f, 0.0f, lp_cut);
            };
            qctx.on_request_screenshot = [&](const std::string& raw_path) -> bool {
                if (raw_path.empty()) return false;
                std::filesystem::path candidate(raw_path);
                for (const auto& part : candidate) {
                    if (part == "..") return false;
                }
                const std::string ext = candidate.extension().string();
                if (ext.size() != 4u || ext[0] != '.' || (ext[1] != 'b' && ext[1] != 'B') ||
                    (ext[2] != 'm' && ext[2] != 'M') || (ext[3] != 'p' && ext[3] != 'P')) {
                    return false;
                }
                pending_qa_screenshot_path = std::move(candidate);
                return true;
            };
            return runtime::dispatch_qa_command(cmd, qctx);
        });

        const bool sim_paused = st.paused || st.pause_menu.open;
        if (!sim_paused) {
            const MovementWish mv =
                process_play_frame_input_and_actions(in, w, *streamer_ptr, mixer, sfx, st, frame_dt_s, look_dx, look_dy,
                                                     look_dz, lp_cut, input_act.suppress_click_actions);
            f_sim_input_us += elapsed_since(inp0_t0);
            std::uint64_t cb_audio_us = 0u;
            std::uint64_t f_cb_total_us = 0u;
            std::uint32_t live_step_in_frame = 0u;
            const std::uint64_t clk_t0 = platform::Platform::monotonic_time_us();
            (void)sim_clock.advance_real_time_with_callback(
                w, elapsed_ticks,
                [&](std::int64_t step_ticks) {
                    const std::uint64_t cb_t0 = platform::Platform::monotonic_time_us();
                    static_assert(kEnvStepTicks20Hz == 3LL * kPhysicsStepTicks60Hz);
                    const float fixed_dt_s = static_cast<float>(step_ticks) / static_cast<float>(kWorldTicksPerSecond);
                    const int physics_substeps = (step_ticks == kEnvStepTicks20Hz) ? 3 : 1;
                    const float phys_dt_s =
                        (step_ticks == kEnvStepTicks20Hz)
                            ? (static_cast<float>(kPhysicsStepTicks60Hz) / static_cast<float>(kWorldTicksPerSecond))
                            : fixed_dt_s;
                    st.prev_lx = st.lx;
                    st.prev_ly = st.ly;
                    st.prev_lz = st.lz;
                    const std::uint64_t mv_t0 = platform::Platform::monotonic_time_us();
                    for (int sub = 0; sub < physics_substeps; ++sub) {
                        step_play_fixed_movement(mv, w, *streamer_ptr, st, phys_dt_s);
                    }
                    f_sim_movement_us += elapsed_since(mv_t0);
                    StepWorldTiming swt{};
                    ++live_step_in_frame;
                    st.last_env = step_play_world_and_audio(
                        w, *streamer_ptr, mixer, sfx, st, offscreen, recording_replay, replay_rec,
                        sim_clock.total_steps(), fixed_dt_s, lp_cut, &swt, true, offscreen ? nullptr : &music_composer);
                    f_sim_creatures_us += swt.creatures_us;
                    cb_audio_us += swt.audio_us;
                    f_swt.creatures_us += swt.creatures_us;
                    f_swt.audio_us += swt.audio_us;
                    f_swt.dcal_us += swt.dcal_us;
                    f_swt.env_us += swt.env_us;
                    f_swt.ps_cmd_us += swt.ps_cmd_us;
                    f_swt.update_player_us += swt.update_player_us;
                    f_swt.cur_sync_us += swt.cur_sync_us;
                    f_swt.drain_tiers_us += swt.drain_tiers_us;
                    f_swt.drain_warm_us += swt.drain_warm_us;
                    f_swt.drain_sync_us += swt.drain_sync_us;
                    f_cb_total_us += elapsed_since(cb_t0);
                },
                &sim_jobs, 5u);
            const std::uint64_t clock_total_us = elapsed_since(clk_t0);
            f_live_steps = live_step_in_frame;
            f_world_tick_us = (clock_total_us > f_cb_total_us) ? (clock_total_us - f_cb_total_us) : 0u;
            f_sim_audio_us += cb_audio_us;
            const std::uint64_t accounted_us = f_sim_movement_us + f_sim_creatures_us + cb_audio_us;
            f_sim_world_us = (clock_total_us > accounted_us) ? (clock_total_us - accounted_us) : 0u;
            if (autosave_enabled) {
                st.autosave_timer_s += static_cast<double>(frame_dt_s);
                if (st.autosave_timer_s >= st.autosave_interval_s && !autosaver.busy()) {
                    st.autosave_timer_s = 0.0;
                    if (const auto claimed = claim_expedition_dir(st, autosaver); claimed) {
                        const std::uint64_t snap_t0 = platform::Platform::monotonic_time_us();
                        world::World world_snap = game::clone_world_for_async_save(w);
                        persistence::PlayerStateSnapshot ps_snap = build_player_state_snapshot(w, *streamer_ptr, st);
                        const std::uint64_t snap_us = elapsed_since(snap_t0);
                        (void)autosaver.submit(std::move(world_snap), std::move(ps_snap), st.operating_profile,
                                               snap_us);
                    } else {
                        startup_log.log_phase("autosave", "error",
                                              "error=\"" + sanitize_log_detail(claimed.error().message) + "\"");
                        st.push_caption("[AUTOSAVE FAILED] " + claimed.error().message);
                    }
                }
            }
        } else {
            f_sim_input_us += elapsed_since(inp0_t0);
        }

        // Apply any live Settings/Controls changes from the Pause menu without touching identity/gameplay hashes
        const std::uint64_t mix_t0 = platform::Platform::monotonic_time_us();
        game::apply_user_settings_to_mixer(st.user_settings, mixer);
        f_sim_audio_us += elapsed_since(mix_t0);
        const std::uint64_t dir_t0 = platform::Platform::monotonic_time_us();
        if (st.pause_menu.bindings_dirty) {
            st.pause_menu.bindings_dirty = false;
            game::apply_user_settings_to_rules(st.user_settings, w.Omega.rules);
            plat.set_gamepad_button_map(game::make_gamepad_button_map(w.Omega.rules.presentation.bindings));
        }
        if (st.pause_menu.renderer_dirty) {
            st.pause_menu.renderer_dirty = false;
            game::apply_user_settings_to_rules(st.user_settings, w.Omega.rules);
            if (!offscreen) save_settings_or_say_so(st);
            streamer_ptr->set_cache_budgets(w.Omega.rules.presentation.max_cached_chunk_meshes,
                                            w.Omega.rules.presentation.max_cached_chunk_plans);
            if (!offscreen) plat.set_fullscreen(st.user_settings.fullscreen);
            if (!no_gpu && vk.initialized()) {
                const Status sh_st = vk.reconfigure_shadow_cubemap(w.Omega.rules.presentation.shadow_cubemap_size);
                if (!sh_st.ok()) {
                    st.push_caption(std::string("[RENDER] Shadow cubemap reconfigure failed: ") +
                                    (sh_st.message ? sh_st.message : "unknown error"));
                }
                const Status rs_st = vk.set_render_scale(w.Omega.rules.presentation.render_scale_q8);
                if (!rs_st.ok()) {
                    st.push_caption(std::string("[RENDER] Render scale reconfigure failed: ") +
                                    (rs_st.message ? rs_st.message : "unknown error"));
                }
                const Status vs_st = vk.set_vsync(st.user_settings.vsync);
                if (!vs_st.ok()) {
                    st.push_caption(std::string("[RENDER] VSync reconfigure failed: ") +
                                    (vs_st.message ? vs_st.message : "unknown error"));
                }
                if (w.Omega.rules.presentation.pbr_texture_size != last_pbr_size) {
                    last_pbr_size = w.Omega.rules.presentation.pbr_texture_size;
                    upload_game_pbr_atlas_13(vk, w.Omega.world_key, last_pbr_size);
                }
            }
        }
        f_sim_input_us += elapsed_since(dir_t0);

        const std::uint64_t pump_t0 = platform::Platform::monotonic_time_us();
        audio_dev.pump(offscreen ? 50000u : 0u);
        f_sim_audio_us += elapsed_since(pump_t0);
        const std::uint64_t sim_end_us = platform::Platform::monotonic_time_us();

        if (!offscreen) {
            const auto saved_step = static_cast<game::GuideStep>(st.user_settings.first_session_guide_step);
            if (saved_step != st.first_session_guide.step) { // At the start, and when switched in the settings
                st.first_session_guide = game::FirstSessionGuideState{.step = saved_step};
            }
            const game::GuideEvents guide_events{guide_lamp_toggled, st.fps_ctrl.lantern_lit,
                                                 st.hammer_hit_rock_this_frame,
                                                 streamer_ptr->is_breadcrumb_beacon_active()};
            if (game::advance_first_session_guide(st.first_session_guide, guide_events, frame_dt_s, sim_paused)) {
                st.user_settings.first_session_guide_step = static_cast<std::uint8_t>(st.first_session_guide.step);
                save_settings_or_say_so(st);
            }
        }

        if (!no_gpu) {
            const float interp_alpha =
                (offscreen || has_capture_time || sim_paused) ? 1.0f : sim_clock.interpolation_alpha();
            const float time_s = has_capture_time ? capture_time_s
                                                  : (offscreen ? static_cast<float>(st.frame_num) * 0.05f
                                                               : static_cast<float>(now_us - t0_us) * 1e-6f);
            const auto cur_plan = streamer_ptr->ensure_plan(
                streamer_ptr->origin_chunk().x, streamer_ptr->origin_chunk().y, streamer_ptr->origin_chunk().z);
            const bool last_frame = max_frames > 0 && static_cast<std::int64_t>(st.frame_num + 1u) >= max_frames;
            const bool want_capture_now = !pending_qa_screenshot_path.empty() || (last_frame && args.has("screenshot"));
            std::filesystem::path capture_path;
            if (!pending_qa_screenshot_path.empty()) {
                capture_path.swap(pending_qa_screenshot_path);
            } else if (want_capture_now) {
                capture_path = std::filesystem::path(args.get("screenshot"));
            }
            std::uint64_t render_prep_us = 0u;
            const Status rf_st =
                render_play_frame(vk, ropts, w, *streamer_ptr, *cur_plan, st.last_env, st, in, atlas, time_s,
                                  interp_alpha, look_dx, look_dy, look_dz, capture_path, &render_prep_us);
            if (!rf_st.ok() && st.frame_num == 0u) {
                audio_dev.stop();
                qa_srv.stop();
                vk.shutdown();
                plat.shutdown();
                return report_fatal_startup_error(startup_log, "first_frame",
                                                  rf_st.message ? rf_st.message : "unknown render error",
                                                  suppress_dialog, 0u, 1);
            }
            if (st.frame_num == 0u) {
                startup_log.log_phase("first_frame", "ok", "frame=1 frames_rendered=1");
            }
            if (game::advance_controls_hint(st.controls_hint, frame_dt_s, sim_paused)) {
                st.user_settings.controls_hint_seen = true;
                if (!offscreen) {
                    (void)game::save_user_settings(st.settings_file_path, st.user_settings);
                }
            }
            const auto ftel = vk.telemetry();
            const auto round_us = [](double us) noexcept -> std::uint64_t {
                return (us > 0.0) ? static_cast<std::uint64_t>(std::llround(us)) : 0u;
            };
            f_render_record_us = render_prep_us + round_us(ftel.last_cpu_record_us);
            f_render_submit_us = round_us(ftel.last_cpu_submit_us);
            f_render_wait_display_us = round_us(ftel.last_cpu_wait_display_us);
            if (ftel.has_timestamp_queries && ftel.last_gpu_frame_us > 0.0) {
                record_sample(frame_samples.gpu_shadow_us, gpu_ts_sample_count, round_us(ftel.last_gpu_shadow_us));
                record_sample(frame_samples.gpu_main_us, gpu_ts_sample_count, round_us(ftel.last_gpu_main_us));
                record_sample(frame_samples.gpu_hud_us, gpu_ts_sample_count, round_us(ftel.last_gpu_hud_us));
                ++gpu_ts_sample_count;
            }
        } else if (st.frame_num == 0u) {
            startup_log.log_phase("first_frame", "skipped", "mode=no-gpu");
        }
        const std::uint64_t frame_end_us = platform::Platform::monotonic_time_us();
        const std::uint64_t frame_us =
            std::max<std::uint64_t>(1u, (frame_end_us >= frame_start_us) ? (frame_end_us - frame_start_us) : 0u);
        if (streamer_ptr->origin_chunk() != frame_oc_before) {
            ++frame_samples.chunk_border_crossings;
            post_cross_frames_rem = 3;
        }
        if (post_cross_frames_rem > 0) {
            frame_samples.chunk_cross_max_us = std::max(frame_samples.chunk_cross_max_us, frame_us);
            --post_cross_frames_rem;
        }
        const std::uint64_t sim_us = (sim_end_us >= frame_start_us) ? (sim_end_us - frame_start_us) : 0u;
        const std::uint64_t render_us = (frame_end_us >= sim_end_us) ? (frame_end_us - sim_end_us) : 0u;
        if (trace_slow_us > 0u && frame_us >= trace_slow_us && trace_emitted < 25) {
            ++trace_emitted;
            const ChunkCoord3D oc_now = streamer_ptr->origin_chunk();
            std::fprintf(
                stderr,
                "[SLOW_FRAME] f=%llu steps=%u oc=(%lld,%lld,%lld) frame_ms=%.2f sim_world_ms=%.2f tick_ms=%.2f "
                "dcal_ms=%.2f env_ms=%.2f pscmd_ms=%.2f upd_ms=%.2f cur_sync_ms=%.2f tiers_ms=%.2f warm_ms=%.2f "
                "dsync_ms=%.2f cr_ms=%.2f aud_ms=%.2f ren_ms=%.2f\n",
                static_cast<unsigned long long>(st.frame_num), f_live_steps, static_cast<long long>(oc_now.x),
                static_cast<long long>(oc_now.y), static_cast<long long>(oc_now.z),
                static_cast<double>(frame_us) * 0.001, static_cast<double>(f_sim_world_us) * 0.001,
                static_cast<double>(f_world_tick_us) * 0.001, static_cast<double>(f_swt.dcal_us) * 0.001,
                static_cast<double>(f_swt.env_us) * 0.001, static_cast<double>(f_swt.ps_cmd_us) * 0.001,
                static_cast<double>(f_swt.update_player_us) * 0.001, static_cast<double>(f_swt.cur_sync_us) * 0.001,
                static_cast<double>(f_swt.drain_tiers_us) * 0.001, static_cast<double>(f_swt.drain_warm_us) * 0.001,
                static_cast<double>(f_swt.drain_sync_us) * 0.001, static_cast<double>(f_swt.creatures_us) * 0.001,
                static_cast<double>(f_sim_audio_us) * 0.001, static_cast<double>(render_us) * 0.001);
            std::fflush(stderr);
        }
        record_sample(frame_samples.frame_us, st.frame_num, frame_us);
        if (st.world_loaded_this_frame) {
            st.frametime_overlay.reset(); // Loading a world is not a slow frame of the game
        } else {
            st.frametime_overlay.record_frame_us(frame_us);
        }
        record_sample(frame_samples.sim_us, st.frame_num, sim_us);
        record_sample(frame_samples.render_us, st.frame_num, render_us);
        record_sample(frame_samples.sim_input_us, st.frame_num, f_sim_input_us);
        record_sample(frame_samples.sim_movement_us, st.frame_num, f_sim_movement_us);
        record_sample(frame_samples.sim_creatures_us, st.frame_num, f_sim_creatures_us);
        record_sample(frame_samples.sim_world_us, st.frame_num, f_sim_world_us);
        record_sample(frame_samples.sim_audio_us, st.frame_num, f_sim_audio_us);
        record_sample(frame_samples.render_record_us, st.frame_num, f_render_record_us);
        record_sample(frame_samples.render_submit_us, st.frame_num, f_render_submit_us);
        record_sample(frame_samples.render_wait_display_us, st.frame_num, f_render_wait_display_us);
        ++st.frame_num;

        if (max_frames > 0 && static_cast<std::int64_t>(st.frame_num) >= max_frames) {
            break;
        }
    }

    frame_samples.sim_steps_20hz = sim_clock.total_steps();
    const game::FrameTimeSummary frame_summary = game::summarize_frame_times(frame_samples);

    if (recording_replay) {
        replay_rec.end_tick = w.Omega.now;
        replay_rec.expected_final_hash = w.compute_authoritative_hash(world::World::HashScope::WithoutPopulation);
        if (!replay_rec.save_to_file(record_replay_path)) {
            const auto raw_tel = plat.raw_mouse_telemetry();
            audio_dev.stop();
            qa_srv.stop();
            if (!no_gpu) vk.shutdown();
            plat.shutdown();
            startup_log.finalize(2, st.frame_num, "replay_save_failed", &raw_tel, st.max_look_delta_rad,
                                 &frame_summary);
            return 2;
        }
    }

    const auto raw_tel = plat.raw_mouse_telemetry();
    autosaver.wait_idle();
    {
        game::AutosaveCompletion ares{};
        if (autosaver.take_completion(ares)) {
            st.autosave_count = ares.completed_count;
            startup_log.log_phase("autosave", ares.ok ? "ok" : "error", autosave_log_detail(ares));
        }
    }
    const game::QuitSavePolicyInput quit_save_in{
        offscreen,          recording_replay,       st.operating_profile,         st.autosave_interval_s,
        args.has("frames"), args.has("screenshot"), st.pause_menu.startup_prompt, st.frame_num,
    };
    const auto save_to_expedition = [&]() -> std::string {
        const std::uint64_t snap_t0 = platform::Platform::monotonic_time_us();
        world::World world_snap = game::clone_world_for_async_save(w);
        const persistence::PlayerStateSnapshot ps_snap = build_player_state_snapshot(w, *streamer_ptr, st);
        const std::uint64_t snap_us = elapsed_since(snap_t0);
        if (const auto claimed = claim_expedition_dir(st, autosaver); !claimed) {
            startup_log.log_phase("quit_save", "error",
                                  "error=\"" + sanitize_log_detail(claimed.error().message) + "\"");
            return claimed.error().message;
        }
        const game::AutosaveCompletion qres =
            autosaver.save_sync(std::move(world_snap), ps_snap, st.operating_profile, snap_us);
        st.autosave_count = qres.completed_count;
        startup_log.log_phase("quit_save", qres.ok ? "ok" : "error", autosave_log_detail(qres));
        return qres.ok ? std::string{} : qres.error;
    };
    game::QuitSaveOutcome quit_save{};
    if (game::should_save_on_normal_exit(quit_save_in)) {
        quit_save.to_world_file = st.save_file_is_world_file;
        if (quit_save.to_world_file) {
            const std::uint64_t write_t0 = platform::Platform::monotonic_time_us();
            const auto written = write_save_file(w, *streamer_ptr, st);
            std::string detail = "file=\"" + sanitize_log_detail(st.save_file_path.filename().string()) +
                                 "\" world_file=1 write_ms=" + std::to_string(elapsed_since(write_t0) / 1000u);
            if (!written) {
                quit_save.world_file_error = written.error().message;
                detail += " error=\"" + sanitize_log_detail(quit_save.world_file_error) + "\"";
            }
            startup_log.log_phase("quit_save", written ? "ok" : "error", detail);
        }
        // Beside a world file only if there is an expedition: Continue shall not go back to its last autosave
        if (!quit_save.to_world_file || !quit_save.world_file_error.empty() || !st.expedition_dir.empty()) {
            quit_save.expedition_error = save_to_expedition();
            quit_save.expedition = game::expedition_label(st.expedition_dir);
        }
    }
    audio_dev.stop();
    qa_srv.stop();
    if (!no_gpu) vk.shutdown();
    plat.shutdown();
    if (const std::string message = game::quit_save_message(quit_save); !message.empty()) {
        std::cerr << "[islwe_game] " << message << "\n";
        (void)platform::show_fatal_error_dialog("Procedural Dungeons — Not Saved", message,
                                                suppress_dialog || g_play_quit_signal != 0);
    }
    startup_log.finalize(0, st.frame_num, g_play_quit_signal != 0 ? "signal_exit" : "normal_exit", &raw_tel,
                         st.max_look_delta_rad, &frame_summary);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool allow_fatal_dialog = true;
    try {
        const auto args = islwe::tools::CliArgs::parse(argc, argv);
        const bool cli_only = args.has("version") || args.has("help") || args.command == "help" || args.has("smoke") ||
                              args.has("slice") || args.has("determinism-check") || args.has("verify-budgets") ||
                              args.has("play-loop-bench") || args.has("hash-geometry") ||
                              args.has("inspect-presentation") || args.has("replay-file");
        allow_fatal_dialog = !cli_only && !args.has("offscreen") && !args.has("no-gpu") && !args.has("no-messagebox");
        if (args.has("version")) {
            std::cout << "islwe_game " << islwe::kEngineVersion << "\n";
            return 0;
        }
        if (args.has("help") || args.command == "help") {
            std::cout
                << "Procedural Dungeons (islwe_game) " << islwe::kEngineVersion << "\n"
                << "Usage: islwe_game [--play] [--seed <u64|hex128>] [--preset <name>] [--world <file.islwe> [--new]]\n"
                << "                  [--continue] [--autosave-interval-s <0|5..600>] [--force-fast-start]\n"
                << "                  [--profile <live|bounded|cine|lab>]\n"
                << "                  [--tier|--quality <low|medium|high|ultra>] [--hardware-tier <A0|A1|A2|A3|A4>] "
                   "[--rules-toml <file.toml>] [--mods-dir <dir>]\n"
                << "                  [--chunk <x> <z> | --chunk3 <x> <y> <z> | --cx <i64> --cy <i64> --cz <i64>]\n"
                << "                  [--dx <f> --dy <f> --dz <f>] [--yaw-deg <f>] [--pitch-deg <f>]\n"
                << "                  [--width <u32> --height <u32>] [--capture-time <sec>] [--gpu <index|name>]\n"
                << "                  [--threads <n>] [--natural-voice] [--input-listen <port>]\n"
                << "                  [--bindings <keymap.json>] [--ui-scale <1.0..1.75>] [--locale <en|ar|en-XA>]\n"
                << "                  [--toggle-crouch] [--toggle-crawl] [--toggle-sprint] [--toggle-climb] "
                   "[--flicker-cap <0..8>]\n"
                << "                  [--record-replay <out.replay.json> | --replay-file <in.replay.json>]\n"
                << "                  [--smoke | --slice | --determinism-check | --verify-budgets | --play-loop-bench "
                   "| "
                   "--hash-geometry | --inspect-presentation | --version]\n"
                << "                  [--offscreen | --no-gpu] [--frames <n>] [--screenshot <out.bmp>]\n"
                << "                  [--startup-log <path>] [--no-messagebox]\n";
            return 0;
        }
        const auto threads_res = args.try_get_i64("threads", 0);
        if (!threads_res || *threads_res < 0 || *threads_res > 64) {
            return islwe::game::emit_game_cli_error(!threads_res ? threads_res.error().message
                                                                 : "threads must be in 0..64");
        }
        const auto threads = static_cast<std::uint32_t>(*threads_res);
        if (args.has("replay-file")) return islwe::game::run_replay_file(args);
        if (args.has("hash-geometry")) return islwe::game::run_hash_geometry(args);
        if (args.has("play-loop-bench")) return run_play_loop_bench(args);
        if (args.has("verify-budgets")) return islwe::game::run_verify_budgets(args);
        if (args.has("smoke")) return islwe::game::run_smoke(threads);
        if (args.has("slice")) return islwe::game::run_slice(args);
        if (args.has("determinism-check")) return islwe::game::run_determinism_check(args, threads);
        if (args.has("inspect-presentation")) return islwe::game::run_inspect_presentation(args);
        return run_play(args);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fatal: %s\n", e.what());
        if (allow_fatal_dialog) {
            try {
                (void)islwe::platform::show_fatal_error_dialog("Procedural Dungeons — Fatal Error", e.what(), false);
            } catch (...) {
                std::fputs("fatal: failed to display error dialog\n", stderr);
            }
        }
        return 1;
    } catch (...) {
        std::fputs("fatal: unknown exception\n", stderr);
        if (allow_fatal_dialog) {
            try {
                (void)islwe::platform::show_fatal_error_dialog("Procedural Dungeons — Fatal Error",
                                                               "Unknown fatal exception.", false);
            } catch (...) {
                std::fputs("fatal: failed to display error dialog\n", stderr);
            }
        }
        return 1;
    }
}
