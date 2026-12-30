#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/media/geometry_assets.hpp"
#include "islwe/media/materials.hpp"
#include "islwe/media/voice_klatt.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/text/text_shaper.hpp"
#include "islwe/tools/tools_common.hpp"
#include "islwe/ui/immediate_deck.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace islwe;

// §16.2.2 --smoke Canonical JSON Contract (traverses vertical shaft by stepping downward through Y rebasing, AP8-C4)
int run_showcase_smoke(std::uint32_t threads) {
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0x1517E5C0ull, 2026ull);
    runtime::InfiniteWorldStreamer streamer(seed, threads, 28u, 128u);

    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

    // 1. Walk North across (0,0,0) -> (0,0,-1)
    for (int step = 0; step < 36; ++step) {
        lz -= 1.0f;
        streamer.update_player(lx, ly, lz, 0.0f, 0.0f, -4.0f, true);
    }
    const std::int64_t walked_z = streamer.origin_chunk().z;
    const std::uint64_t walk_rebases = streamer.rebase_events();

    // 2. Step downward through vertical shaft (0,0,0) -> (0,-1,0) via update_player Y-axis rebasing (NOT teleport!)
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
    if (const auto cp0 = streamer.ensure_plan(0, 0, 0)) {
        if (cp0->down_shaft_r > 0.1f) {
            lx = cp0->down_shaft_lx;
            lz = cp0->down_shaft_lz;
        }
    }
    const std::uint64_t pre_shaft_rebases = streamer.rebase_events();
    for (int step = 0; step < 34 && streamer.origin_chunk().y > -1; ++step) {
        ly -= 1.0f;
        streamer.update_player(lx, ly, lz, 0.0f, -4.0f, 0.0f, true);
    }
    const std::int64_t shaft_y = streamer.origin_chunk().y;
    const bool shaft_rebased = (streamer.rebase_events() > pre_shaft_rebases);

    // 3. Generate >= 28 chunks and force LRU eviction
    for (std::int64_t dx = 0; dx < 4; ++dx) {
        streamer.teleport_to_chunk(dx * 2, -1, -dx, lx, ly, lz, true);
    }
    const std::uint64_t evicted = streamer.evicted_meshes();
    const std::uint64_t generated = streamer.total_chunks_generated();

    // 4. Shift MacroCoord (+1,073.74 km)
    streamer.shift_macro(1, 0, 0);
    const auto macro_after = streamer.macro_shift();
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

    // 5. Mix 16 stereo blocks at 48 kHz
    audio::Mixer mixer;
    auto phrase = media::audio::compose_cultural_music(streamer.world_key(), media::audio::MusicCulture::Deepfolk,
                                                       WorldTime{0}, 0u, 24000, 12000, 1200u);
    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, phrase.pcm_stereo, 0.6f, true);
    auto tap =
        media::audio::synthesize_modal(streamer.world_key(), media::audio::ModalPreset::HollowWallHammerTap, 0.85f);
    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, tap.pcm_mono, 0.85f);
    mixer.trigger_echolocation_reflection(12.0f);

    bool audio_finite = true;
    std::array<float, audio::kMixerBlockFrames * 2u> blk{};
    for (int b = 0; b < 16; ++b) {
        mixer.render_block(blk);
        for (float s : blk) {
            if (!std::isfinite(s) || s < -1.0f || s > 1.0f) audio_finite = false;
        }
    }

    const bool ok = (walked_z == -1 && walk_rebases >= 1u && shaft_y == -1 && shaft_rebased && generated >= 28u &&
                     evicted >= 1u && macro_after.x == 1 && audio_finite);

    JsonValue j = JsonValue::object();
    j["ok"] = ok;
    j["walked_chunk_z"] = walked_z;
    j["walk_rebase_events"] = static_cast<std::int64_t>(walk_rebases);
    j["vertical_shaft_y"] = shaft_y;
    j["vertical_shaft_stepped_rebase"] = shaft_rebased;
    j["chunks_generated"] = static_cast<std::int64_t>(generated);
    j["deep_chunks_evicted"] = static_cast<std::int64_t>(evicted);
    j["macro_x"] = macro_after.x;
    j["audio_blocks_mixed"] = 16;
    j["audio_finite"] = audio_finite;
    std::cout << j.to_canonical_json() << "\n";
    return ok ? 0 : 1;
}

void build_asset_turntable_mesh(const media::geometry::ProceduralMesh& pm, float angle_rad,
                                std::vector<render::GpuPresentationVertex>& verts,
                                std::vector<std::uint32_t>& indices) {
    verts.clear();
    indices = pm.indices;
    const float c = std::cos(angle_rad), s = std::sin(angle_rad);
    verts.reserve(pm.vertices.size());
    for (const auto& v : pm.vertices) {
        const float px = static_cast<float>(v.p.x) * 0.001f;
        const float py = static_cast<float>(v.p.y) * 0.001f;
        const float pz = static_cast<float>(v.p.z) * 0.001f;
        const float nx = static_cast<float>(v.nx_q16) / 65536.0f;
        const float ny = static_cast<float>(v.ny_q16) / 65536.0f;
        const float nz = static_cast<float>(v.nz_q16) / 65536.0f;
        verts.push_back(render::GpuPresentationVertex{px * c + pz * s, py, -px * s + pz * c, nx * c + nz * s, ny,
                                                      -nx * s + nz * c, static_cast<float>(v.u_q16) / 65536.0f,
                                                      static_cast<float>(v.v_q16) / 65536.0f, v.r * (1.0f + v.emissive),
                                                      v.g * (1.0f + v.emissive), v.b * (1.0f + v.emissive), 0.35f});
    }
}

} // namespace

int main(int argc, char** argv) try {
    ScopedDeterministicFp fp;
    const auto args = islwe::tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_showcase " << islwe::kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout
            << "Procedural Dungeons — Visual & Audio QA Workbench (islwe_showcase) " << islwe::kEngineVersion << "\n"
            << "Usage: islwe_showcase [--seed <u64|hex128>] [--quality <low|medium|high|ultra>]\n"
            << "                      [--chunk <x> <z> | --chunk3 <x> <y> <z> | --cx <i64> --cy <i64> --cz <i64>] "
               "[--dx <f> --dy <f> --dz <f>]\n"
            << "                      [--yaw-deg <f>] [--pitch-deg <f>] [--width <u32> --height <u32>] [--capture-time "
               "<sec>]\n"
            << "                      [--threads <n>] [--tab <0..4>] [--shade <0..4>] [--smoke] [--version] "
               "[--offscreen --frames <n> --screenshot <out.bmp>]\n";
        return 0;
    }
    auto fail_cli = [](const std::string& msg) -> int {
        std::cerr << "[islwe_showcase] invalid CLI argument: " << msg << "\n";
        return 2;
    };
    const auto threads_res = args.try_get_i64("threads", 0);
    if (!threads_res || *threads_res < 0 || *threads_res > 64) {
        return fail_cli(!threads_res ? threads_res.error().message : "threads must be in 0..64");
    }
    const auto threads = static_cast<std::uint32_t>(*threads_res);
    if (args.has("smoke")) return run_showcase_smoke(threads);

    const bool offscreen = args.has("offscreen");
    const auto max_frames_res = args.try_get_i64("frames", offscreen ? 2 : 0);
    if (!max_frames_res || *max_frames_res < 0) {
        return fail_cli(!max_frames_res ? max_frames_res.error().message : "frames must be >= 0");
    }
    const std::int64_t max_frames = *max_frames_res;
    const auto w_res = args.try_get_i64("width", offscreen ? 1280 : 1440);
    const auto h_res = args.try_get_i64("height", offscreen ? 720 : 900);
    if (!w_res || !h_res) return fail_cli(!w_res ? w_res.error().message : h_res.error().message);
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*w_res, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*h_res, 240, 2160));
    const bool has_capture_time = args.has("capture-time");
    const auto ct_res = args.try_get_f64("capture-time", 2.5);
    if (!ct_res) return fail_cli(ct_res.error().message);
    const float capture_time_s = has_capture_time ? static_cast<float>(*ct_res) : 0.0f;

    const auto seed_res = args.try_get_seed128("seed", 0x1517E5C0ull, 42ull);
    if (!seed_res) return fail_cli(seed_res.error().message);
    const Seed128 seed = *seed_res;

    const auto chunk_res = args.try_get_chunk({0, 0, 0});
    if (!chunk_res) return fail_cli(chunk_res.error().message);
    const auto dx_res = args.try_get_f64("dx", 0.0);
    const auto dy_res = args.try_get_f64("dy", 0.0);
    const auto dz_res = args.try_get_f64("dz", 0.0);
    const auto yaw_res = args.try_get_f64("yaw-deg", 0.0);
    const auto pitch_res = args.try_get_f64("pitch-deg", -4.5);
    const auto tab_res = args.try_get_i64("tab", 0);
    const auto shade_res = args.try_get_i64("shade", 0);
    if (!dx_res || !dy_res || !dz_res || !yaw_res || !pitch_res) return fail_cli("invalid camera float option");
    if (!tab_res || *tab_res < 0 || *tab_res > 4) return fail_cli("tab must be in 0..4");
    if (!shade_res || *shade_res < 0 || *shade_res > 6) return fail_cli("shade must be in 0..6");

    auto rules_res = config::resolve_rule_stack("default", seed);
    config::RuleStack rules = *rules_res;
    if (args.has("quality")) {
        const auto qr = config::parse_quality_tier(args.get("quality"));
        if (!qr) return fail_cli(qr.error().message);
        config::apply_quality_tier(rules, *qr);
    }

    platform::Platform plat;
    {
        platform::WindowConfig wcfg{};
        wcfg.title = "Procedural Dungeons — Visual & Audio QA Workbench";
        wcfg.width = req_w;
        wcfg.height = req_h;
        wcfg.video = !offscreen;
        wcfg.resizable = !offscreen;
        if (!plat.init(wcfg)) {
            std::cerr << "[Procedural Dungeons Showcase] ERROR: platform init failed\n";
            return 1;
        }
        if (!offscreen) {
            std::cerr << "[Procedural Dungeons Showcase] platform_backend="
                      << platform::window_backend_name(plat.native_handle().backend) << "\n";
        }
    }

    render::VulkanRenderer vk;
    render::RendererInitOptions ropts{};
    ropts.width = offscreen ? req_w : plat.width();
    ropts.height = offscreen ? req_h : plat.height();
    ropts.offscreen = offscreen;
    ropts.shadow_cubemap_size = rules.presentation.shadow_cubemap_size;
    ropts.window = plat.native_handle();
    const Status vk_init_res = vk.init(ropts);
    if (!vk_init_res.ok()) {
        std::cerr << "[Procedural Dungeons Showcase] ERROR: Vulkan init failed: "
                  << (vk_init_res.message ? vk_init_res.message : "unknown error") << "\n";
        plat.shutdown();
        return 1;
    }

    const WorldKey wk = derive_world_key(seed);
    runtime::InfiniteWorldStreamer streamer(
        seed, threads, rules.presentation.max_cached_chunk_meshes,
        std::max<std::size_t>(512u, rules.presentation.max_cached_chunk_meshes * 5u));
    streamer.set_walk_tiles(true);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.teleport_to_chunk(chunk_res->x, chunk_res->y, chunk_res->z, lx, ly, lz, true);
    if (args.has("dx")) lx += static_cast<float>(*dx_res);
    if (args.has("dy")) ly += static_cast<float>(*dy_res);
    if (args.has("dz")) lz += static_cast<float>(*dz_res);

    audio::Mixer mixer;
    audio::AudioDevice audio_dev;
    audio_dev.start(&mixer, !offscreen);
    ScopedDeterministicFp fp_post_init;

    text::GlyphAtlas512 atlas;
    ui::ImmediateDeck deck;

    int active_tab = static_cast<int>(*tab_res);
    int slice_dy = 0;
    int shade_mode = static_cast<int>(*shade_res);
    int light_rig_idx = 0; // 0=Davy Lantern, 1=Low Oil, 2=Darkness, 3=Survey Flood
    int asset_idx = 0;
    int mat_idx = 0;
    int locale_idx = 0;
    int quality_idx = static_cast<int>(rules.presentation.quality_tier);
    int ambience_idx = 0;
    int utterance_idx = 0;
    float wall_thick_m = 0.85f;
    float echo_dist_m = 10.5f;
    float sabine_vol_m3 = 420.0f;
    float sabine_area_m2 = 280.0f;
    float sabine_abs = 0.14f;
    float ch4_halo = 0.0f;
    float piezo_flash = 0.0f;
    float silt_turb = 0.0f;
    bool show_ui = true;
    bool shadows_on = rules.presentation.shadows_enabled;
    std::string qa_status = "V2 128B Superblock Ready";

    const auto& recipes = media::geometry::canonical_subject_recipes();
    auto upload_active_pbr = [&](int material_index) {
        const std::uint32_t pbr_sz = std::clamp(rules.presentation.pbr_texture_size, 64u, 256u);
        const int idx = material_index % 13;
        auto pbr = (idx == 12) ? media::materials::synthesize_glacial_ice_material(wk, pbr_sz, 0u)
                               : media::materials::synthesize_pbr_material(
                                     wk, static_cast<media::materials::MaterialClass>(idx), pbr_sz);
        (void)vk.upload_pbr_textures(pbr.width, pbr.height, pbr.albedo_ao_rgba8.data(),
                                     pbr.normal_rough_metal_rgba8.data());
    };
    upload_active_pbr(mat_idx);
    auto cur_asset = media::geometry::compile_subject_mesh(wk, recipes[0].family, recipes[0].subject_id);

    const std::array<std::vector<float>, 4> sfx_step_stone = {
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.5f, 130u, 11u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.8f, 135u, 12u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.2f, 125u, 13u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 4.0f, 140u, 14u).pcm_mono,
    };
    const std::array<std::vector<float>, 4> sfx_drips = {
        media::audio::synthesize_water(wk, 1.2f, 220u, 21u),
        media::audio::synthesize_water(wk, 2.0f, 240u, 22u),
        media::audio::synthesize_water(wk, 3.1f, 260u, 23u),
        media::audio::synthesize_water(wk, 4.4f, 280u, 24u),
    };
    const auto sfx_step_wood =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 1.1f, 120u, 2u).pcm_mono;
    const auto sfx_step_iron =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.5f, 140u, 3u).pcm_mono;
    const auto sfx_step_mycelium = media::audio::synthesize_organic(wk, 3u, 240u, 30u);
    const auto sfx_wade_slosh = media::audio::synthesize_water(wk, 3.1f, 220u, 4u);
    const auto sfx_plunge = media::audio::synthesize_water(wk, 1.4f, 540u, 5u);
    const auto sfx_hard_impact =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 1.4f, 340u, 6u).pcm_mono;
    const auto sfx_rock_pop =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 2.8f, 280u, 31u).pcm_mono;
    const auto sfx_crystal_chime =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::CrystalChime, 4.0f, 480u, 32u).pcm_mono;
    const auto sfx_iron_gate =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.0f, 380u, 7u).pcm_mono;
    const auto sfx_piton =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 3.4f, 220u, 33u).pcm_mono;
    const auto sfx_cart_roll = media::audio::synthesize_scrape(wk, 3.6f, 480u, 8u);
    const auto sfx_flare_hiss = media::audio::synthesize_fire(wk, 1.4f, 520u, 34u);
    const auto sfx_blast = media::audio::synthesize_waveguide(wk, 8.5f, 680u, 35u);
    const auto sfx_shaft_moan = media::audio::synthesize_waveguide(wk, 21.0f, 950u, 36u);
    const auto sfx_stalker_roar = media::audio::synthesize_organic(wk, 11u, 620u, 37u);
    const auto sfx_cricket = media::audio::synthesize_organic(wk, 5u, 320u, 38u);
    const auto sfx_bat_sonar = media::audio::synthesize_organic(wk, 10u, 300u, 39u);

    if (!offscreen) {
        auto air_bed = media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 9500u, 90u);
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.14f, 0.0f, 9000.0f,
                        true);
    }

    float yaw = args.has("yaw-deg") ? static_cast<float>(*yaw_res) * (3.14159265f / 180.0f) : 0.0f;
    float pitch = args.has("pitch-deg")
                      ? std::clamp(static_cast<float>(*pitch_res) * (3.14159265f / 180.0f), -1.42f, 1.42f)
                      : -0.08f;
    runtime::FpsControllerState fps_ctrl{};
    fps_ctrl.free_fly = false;
    bool show_viewmodels = true;
    int voice_mode_idx = 0; // 0 = Deterministic Klatt Q16.16 (default), 1 = Natural Offline OS Voice (SAPI5 opt-in)
    std::string live_status =
        "WASD Move | E Interact | H/R Hammer/Mine | K/X Breadcrumb/Beacon | V Voice | TAB/F1 Workbench";
    ChunkCoord3D prev_acoustics_chunk{999999, 999999, 999999};
    std::uint32_t step_cycle = 0u;
    std::uint32_t music_section = 0u;
    float music_timer_s = 0.0f;
    float drip_timer_s = 1.8f;
    float geology_timer_s = 7.5f;
    float waterfall_timer_s = 0.2f;
    std::uint32_t nhpp_rng = 0x9E3779B9u;
    auto next_nhpp_u01 = [&]() noexcept -> float {
        nhpp_rng ^= nhpp_rng << 13;
        nhpp_rng ^= nhpp_rng >> 17;
        nhpp_rng ^= nhpp_rng << 5;
        return static_cast<float>(nhpp_rng & 0xFFFFu) / 65535.0f;
    };

    static constexpr std::array<const char*, 3> kUtterances{{
        "Hold the lantern high, and follow the glowing beacon back to your checkpoint.",
        "Warning: methane halo detected near the crown; extinguish open flares immediately.",
        "Survey transit locked: limestone bedding dips northeast toward the flooded gallery.",
    }};

    std::uint64_t frame_num = 0;
    const std::uint64_t t0_us = platform::Platform::monotonic_time_us();
    std::uint64_t prev_us = t0_us;

    while (!plat.input().quit_requested) {
        if (!offscreen) {
            plat.poll_events();
            const auto tel0 = vk.telemetry();
            if (plat.width() >= 64u && plat.height() >= 64u &&
                (plat.width() != tel0.width || plat.height() != tel0.height)) {
                (void)vk.resize(plat.width(), plat.height());
                ropts.width = vk.telemetry().width;
                ropts.height = vk.telemetry().height;
            }
        }
        const auto& in = plat.input();
        if (in.keys_pressed[platform::Platform::kKeyEscape]) {
            if (in.mouse_captured)
                plat.set_mouse_capture(false);
            else
                break;
        }
        if (in.keys_pressed[platform::Platform::kKeyTab] || in.keys_pressed[platform::Platform::kKeyF1]) {
            show_ui = !show_ui;
            if (show_ui && in.mouse_captured) plat.set_mouse_capture(false);
        }
        if (in.keys_pressed['F']) {
            fps_ctrl.free_fly = !fps_ctrl.free_fly;
            fps_ctrl.vy = 0.0f;
        }
        if (in.keys_pressed['M'] && !offscreen) plat.set_mouse_capture(!in.mouse_captured);
        if (in.keys_pressed['L']) {
            fps_ctrl.lantern_lit = !fps_ctrl.lantern_lit;
            live_status = fps_ctrl.lantern_lit ? "[LAMP] Davy Safety Lantern ignited."
                                               : "[LAMP] Lantern doused — sighted NPCs lose visual lock in darkness!";
        }

        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const float dt_s = (offscreen || has_capture_time)
                               ? 0.025f
                               : std::clamp(static_cast<float>(now_us - prev_us) * 1e-6f, 0.001f, 0.05f);
        prev_us = now_us;

        const float fx = std::sin(yaw), fz = -std::cos(yaw);
        const float rx = std::cos(yaw), rz = std::sin(yaw);
        const float look_dx = std::sin(yaw) * std::cos(pitch);
        const float look_dy = std::sin(pitch);
        const float look_dz = -std::cos(yaw) * std::cos(pitch);
        float wish_x = 0.0f, wish_z = 0.0f, fly_y = 0.0f;
        if (in.keys['W']) {
            wish_x += fx;
            wish_z += fz;
        }
        if (in.keys['S']) {
            wish_x -= fx;
            wish_z -= fz;
        }
        if (in.keys['D']) {
            wish_x += rx;
            wish_z += rz;
        }
        if (in.keys['A']) {
            wish_x -= rx;
            wish_z -= rz;
        }
        if (in.keys['Q']) fly_y -= 1.0f;
        if (in.keys[0x25]) yaw -= 1.8f * dt_s;
        if (in.keys[0x27]) yaw += 1.8f * dt_s;
        if (in.keys[0x26]) pitch = std::clamp(pitch + 1.4f * dt_s, -1.42f, 1.42f);
        if (in.keys[0x28]) pitch = std::clamp(pitch - 1.4f * dt_s, -1.42f, 1.42f);
        if (in.rmb_down || in.mouse_captured) {
            yaw += in.raw_mouse_dx * 0.0020f;
            pitch = std::clamp(pitch - in.raw_mouse_dy * 0.0020f, -1.42f, 1.42f);
        }

        const float lp_cut = fps_ctrl.diving ? 650.0f : 16500.0f;

        if (in.keys_pressed['E']) {
            if (fps_ctrl.free_fly) {
                fly_y += 1.0f;
            } else {
                const auto ir = streamer.try_interact(lx, ly, lz, look_dx, look_dy, look_dz, &fps_ctrl);
                if (ir.triggered) {
                    live_status = ir.prompt_or_status;
                    if (!ir.klatt_speech_text.empty()) {
                        auto tts =
                            audio::synthesize_speech_48k(wk, ir.klatt_speech_text, ir.voice_pitch_hz,
                                                         static_cast<std::uint32_t>(frame_num), voice_mode_idx == 1);
                        mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue,
                                        std::move(tts.pcm_mono_48k), 0.94f, 0.0f, lp_cut);
                    } else if (ir.gate_toggled || ir.item_collected) {
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_iron_gate, 0.82f, 0.0f,
                                        lp_cut);
                    } else if (ir.water_changed) {
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_plunge, 0.85f, 0.0f, lp_cut);
                    } else if (ir.minecart_pushed) {
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_cart_roll, 0.85f, 0.0f,
                                        lp_cut);
                    }
                }
            }
        }
        const bool mouse_on_workbench =
            show_ui && in.mouse_x >= 14.0f && in.mouse_x <= 470.0f && in.mouse_y >= 14.0f && in.mouse_y <= 664.0f;
        const bool lmb_melee =
            in.lmb_pressed && (in.mouse_captured || ((active_tab == 0 || !show_ui) && !mouse_on_workbench));
        if (in.keys_pressed['H'] || lmb_melee || in.keys_pressed['R']) {
            const bool excavate = in.keys_pressed['R'];
            const auto hr = streamer.strike_survey_hammer(lx, ly, lz, look_dx, look_dy, look_dz, excavate, fps_ctrl);
            live_status = hr.report;
            if (hr.triggered_collapse) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_blast, 0.95f, 0.0f, 3800.0f);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.92f, 0.0f, lp_cut);
            } else if (hr.hit_enemy) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.90f, 0.0f, lp_cut);
                if (hr.defeated_enemy)
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_stalker_roar, 0.72f, 0.0f,
                                    lp_cut);
            } else if (hr.pending_windup) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_wood, 0.55f, 0.0f, lp_cut);
            } else if (hr.hit_crystal) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.85f, 0.0f, lp_cut);
            } else {
                auto tap = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap,
                                                          hr.hollow_behind ? hr.wall_thickness_m : 3.6f, 260u,
                                                          static_cast<std::uint32_t>(frame_num & 63u));
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.88f, 0.0f,
                                lp_cut);
                mixer.trigger_echolocation_reflection(hr.echo_distance_m);
            }
        }
        if (in.keys_pressed['G']) {
            streamer.throw_flare_or_stone(lx, ly, lz, look_dx, look_dy, look_dz, true);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_flare_hiss, 0.72f, 0.0f, lp_cut);
            live_status = "[FLARE] Threw magnesium flare — illuminates shafts & dazzles rock-lurkers!";
        }
        if (in.keys_pressed['B']) {
            if (streamer.place_chalk_blaze(lx, ly, lz, look_dx, look_dy, look_dz, 0u)) {
                live_status = "[SURVEY] Marked rock wall with luminous mineral chalk blaze.";
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_stone[0], 0.45f, 0.0f, lp_cut);
            }
        }
        if (in.keys_pressed['T']) {
            if (streamer.anchor_guideline_piton(lx, ly, lz, look_dx, look_dy, look_dz)) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.78f, 0.0f, lp_cut);
                live_status = "[GUIDELINE] Anchored steel piton & paid out taut 3D guideline cord!";
            }
        }
        if (in.keys_pressed['Y']) {
            live_status = streamer.inspect_survey_transit(lx, ly, lz, yaw, pitch);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.35f, 0.0f, lp_cut);
        }
        if (in.keys_pressed['K'] && !fps_ctrl.is_dead) {
            const auto bc = streamer.place_checkpoint_breadcrumb(lx, ly, lz, fps_ctrl, yaw);
            live_status = bc.message;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.78f, 0.0f, lp_cut);
        }
        if (in.keys_pressed['X'] && !fps_ctrl.is_dead) {
            const auto bs = streamer.toggle_breadcrumb_beacon(lx, ly, lz, fps_ctrl, yaw);
            live_status = bs.message;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.85f, 0.0f, lp_cut);
        }
        if (fps_ctrl.is_dead && in.keys_pressed[platform::Platform::kKeySpace]) {
            streamer.respawn_player(lx, ly, lz, fps_ctrl, true);
        }

        streamer.step_fps_controller(lx, ly, lz, fps_ctrl, wish_x, wish_z, fly_y,
                                     in.keys[platform::Platform::kKeyShift], in.keys[platform::Platform::kKeySpace],
                                     in.keys['C'], in.keys[platform::Platform::kKeyCtrl], dt_s, pitch, yaw);
        if (fps_ctrl.has_completed_melee_result) {
            fps_ctrl.has_completed_melee_result = false;
            if (!fps_ctrl.completed_melee_report.empty()) {
                live_status = fps_ctrl.completed_melee_report;
            }
            if (fps_ctrl.completed_melee_hit_enemy) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.90f, 0.0f, lp_cut);
                if (fps_ctrl.completed_melee_defeated_enemy) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_stalker_roar, 0.72f, 0.0f,
                                    lp_cut);
                }
            }
            fps_ctrl.completed_melee_hit_enemy = false;
            fps_ctrl.completed_melee_defeated_enemy = false;
            fps_ctrl.completed_melee_report.clear();
        }

        float proj_imp = 0.0f;
        bool proj_splash = false;
        runtime::LivingWorldAudioEvents ev{};
        streamer.step_living_entities(lx, ly, lz, fps_ctrl, dt_s, &proj_imp, &proj_splash, &ev, yaw);
        const auto env = streamer.sample_local_environment(lx, ly, lz, fps_ctrl, yaw);
        if (env.o2_pct < 11.8f) streamer.apply_player_damage(fps_ctrl, 8.5f * dt_s, "Chokedamp CO2 asphyxiation");
        if (fps_ctrl.just_died_this_frame) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_hard_impact, 0.95f, 0.0f, 950.0f);
            live_status = "[FALLEN!] " + fps_ctrl.last_death_cause + " — Respawning at Checkpoint!";
        } else if (fps_ctrl.just_respawned_this_frame) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_crystal_chime, 0.88f, 0.0f, lp_cut);
            live_status = streamer.has_checkpoint_breadcrumb()
                              ? "[RESPAWNED] Restored to 100% Health at your Checkpoint Breadcrumb!"
                              : "[RESPAWNED] Restored to 100% Health at Sanctum Checkpoint (0,0,0)!";
        }
        const float eff_ch4_halo = std::max(ch4_halo, env.ch4_halo);
        if (env.lamp_choked && fps_ctrl.lantern_lit) {
            fps_ctrl.lantern_lit = false;
            live_status = "[CHOKEDAMP!] O2 below 12.5% in floor sump — Davy Safety Lamp extinguished!";
        }

        const float flicker_cap =
            std::clamp(static_cast<float>(rules.presentation.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
        if (ev.firedamp_deflagration) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_blast, 1.0f, 0.0f, 6500.0f);
            piezo_flash = flicker_cap;
            live_status = "[DEFLAGRATION!] Open flare ignited ceiling CH4 firedamp pocket!";
        } else {
            piezo_flash = std::min(flicker_cap, std::max(0.0f, piezo_flash - dt_s * 1.8f));
        }
        if (ev.player_attacked) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_stalker_roar, 0.95f,
                            ev.predator_az_rad, lp_cut);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.85f, ev.predator_az_rad,
                            lp_cut);
            char abuf[128];
            std::snprintf(abuf, sizeof(abuf),
                          "[AMBUSH!] Subterranean predator struck you (-%.0f HP)! Swing Hammer (H/LMB)!",
                          ev.attack_damage);
            live_status = abuf;
        } else if (ev.predator_shriek) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_stalker_roar, 0.78f, ev.predator_az_rad,
                            lp_cut);
            live_status = "[PREDATOR!] Blind Echo Stalker heard your noise — crouch (C) or ready hammer!";
        } else if (!ev.predator_mimic_speech.empty() && !offscreen) {
            auto mimic = audio::synthesize_speech_48k(wk, ev.predator_mimic_speech, 94,
                                                      static_cast<std::uint32_t>(frame_num), voice_mode_idx == 1);
            mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Sfx, std::move(mimic.pcm_mono_48k), 0.46f,
                            ev.predator_az_rad, 2200.0f);
        }
        if (ev.trap_triggered) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_piton, 0.92f, 0.0f, lp_cut);
            live_status = "[TRAP!] Stepped on 35 mm stone pressure plate (-20 HP)! Crouch (C) or press [E] to wedge!";
        }
        if (ev.fauna_call && !offscreen) {
            const auto& fclip = (ev.fauna_species_idx == 10u) ? sfx_bat_sonar : sfx_cricket;
            mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, fclip, 0.26f, ev.fauna_az_rad,
                            lp_cut);
        }
        if (ev.stepped_mycelium) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_mycelium, 0.55f, 0.0f, lp_cut);
            live_status = "[MYCELIUM] Stepped on conductive rhizomorph web — seismic pulse sent 20 m!";
        }
        if (proj_splash) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_wade_slosh, 0.65f, 0.0f, lp_cut);
        } else if (proj_imp > 1.8f) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_stone[step_cycle++ & 3u],
                            std::clamp(proj_imp * 0.06f, 0.2f, 0.75f), 0.15f, lp_cut);
        }
        if (fps_ctrl.entered_water_this_frame) {
            const float g = std::clamp(fps_ctrl.water_entry_speed_mps * 0.07f, 0.35f, 1.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_plunge, g, 0.0f, 1800.0f);
        }
        if (fps_ctrl.landed_this_frame && fps_ctrl.impact_speed_mps > 3.2f) {
            const float gain = std::clamp(fps_ctrl.impact_speed_mps * 0.075f, 0.28f, 1.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx,
                            (fps_ctrl.impact_speed_mps > 8.5f) ? sfx_hard_impact : sfx_step_stone[step_cycle++ & 3u],
                            gain, 0.0f, lp_cut);
        } else if (fps_ctrl.footstep_this_frame) {
            if (fps_ctrl.footstep_wading) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx_wade_slosh, 0.42f, 0.0f, lp_cut);
            } else {
                const auto& clip = (fps_ctrl.footstep_mat_id == 2u)
                                       ? sfx_step_wood
                                       : ((fps_ctrl.footstep_mat_id == 3u)
                                              ? sfx_step_iron
                                              : ((fps_ctrl.footstep_mat_id == 6u) ? sfx_step_mycelium
                                                                                  : sfx_step_stone[step_cycle++ & 3u]));
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, clip,
                                fps_ctrl.crouching ? 0.14f : 0.34f, 0.0f, lp_cut);
            }
        }

        if (!offscreen) {
            drip_timer_s -= dt_s;
            if (drip_timer_s <= 0.0f) {
                const float az = (next_nhpp_u01() * 2.0f - 1.0f) * 2.8f;
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                                sfx_drips[static_cast<std::size_t>(nhpp_rng & 3u)], 0.18f + 0.16f * next_nhpp_u01(), az,
                                lp_cut);
                drip_timer_s = 1.4f + next_nhpp_u01() * 4.2f;
            }
            geology_timer_s -= dt_s;
            if (geology_timer_s <= 0.0f) {
                const float az = (next_nhpp_u01() * 2.0f - 1.0f) * 2.9f;
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                                (next_nhpp_u01() > 0.55f) ? sfx_shaft_moan : sfx_rock_pop, 0.16f, az, 4800.0f);
                geology_timer_s = (env.safety_factor < 1.35f ? 3.5f : 8.5f) + next_nhpp_u01() * 9.0f;
            }
            if (env.near_waterfall) {
                waterfall_timer_s -= dt_s;
                if (waterfall_timer_s <= 0.0f) {
                    mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx_plunge, 0.24f,
                                    env.waterfall_az_rad, 5500.0f);
                    waterfall_timer_s = 0.48f;
                }
            }
            music_timer_s -= dt_s;
            if (music_timer_s <= 0.0f) {
                const auto cur_p = streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y,
                                                        streamer.origin_chunk().z);
                const auto cult = (cur_p->archetype == runtime::ChunkArchetype::AncientDungeon)
                                      ? media::audio::MusicCulture::PluckedChamber
                                      : ((cur_p->archetype == runtime::ChunkArchetype::DelverMine)
                                             ? media::audio::MusicCulture::Delver
                                             : media::audio::MusicCulture::Deepfolk);
                const auto danger_i = static_cast<std::int32_t>(env.nearest_danger_q16);
                auto phr = media::audio::compose_cultural_music(wk, cult,
                                                                WorldTime{static_cast<std::int64_t>(frame_num * 50u)},
                                                                music_section++, 24000 + danger_i / 2, danger_i, 7600u);
                mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, std::move(phr.pcm_stereo), 0.34f,
                                  false);
                music_timer_s = 7.4f;
            }
        }

        streamer.update_player(lx, ly, lz, fps_ctrl.vx, fps_ctrl.vy, fps_ctrl.vz, offscreen);
        streamer.register_spawn_window();
        if (streamer.origin_chunk() != prev_acoustics_chunk) {
            prev_acoustics_chunk = streamer.origin_chunk();
            const auto acp =
                streamer.ensure_plan(prev_acoustics_chunk.x, prev_acoustics_chunk.y, prev_acoustics_chunk.z);
            sabine_vol_m3 = acp->chamber_volume_m3;
            sabine_area_m2 = acp->chamber_surface_m2;
            sabine_abs = acp->rock_absorption;
            mixer.configure_cavern_acoustics(sabine_vol_m3, sabine_area_m2, sabine_abs);
        }
        audio_dev.pump(offscreen ? 25000u : 0u);

        const float time_s = has_capture_time ? capture_time_s
                                              : (offscreen ? static_cast<float>(frame_num) * 0.05f
                                                           : static_cast<float>(now_us - t0_us) * 1e-6f);
        render::HudCanvas hud(ropts.width, ropts.height, &atlas);

        if (show_ui) {
            deck.begin_frame(&hud, in.mouse_x, in.mouse_y, in.lmb_down, in.lmb_pressed);
            deck.begin_panel("PROCEDURAL DUNGEONS QA WORKBENCH", 14.0f, 14.0f, 456.0f, 650.0f);
            active_tab = deck.tab_bar({"UNIV", "ASSETS", "AUDIO", "TTS/UX", "QA"}, active_tab);
            const std::string_view active_loc = (locale_idx == 1) ? "ar" : ((locale_idx == 2) ? "en-XA" : "en");

            if (active_tab == 0) {
                const auto cp = streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y,
                                                     streamer.origin_chunk().z);
                const auto ls = streamer.last_lod_stats();
                const std::string_view arch_label = runtime::chunk_archetype_display_name(cp->archetype, active_loc);
                char info[160];
                std::snprintf(info, sizeof(info), "CHUNK (%lld,%lld,%lld) %.*s | HP:%.0f%%",
                              static_cast<long long>(cp->coord.x), static_cast<long long>(cp->coord.y),
                              static_cast<long long>(cp->coord.z), static_cast<int>(arch_label.size()),
                              arch_label.data(), fps_ctrl.health_hp);
                deck.text_line(info);
                char geo_info[160];
                std::string_view regime_sv = generation::geology::depth_regime_name(cp->geo.regime);
                if (regime_sv.size() > 24u) regime_sv = regime_sv.substr(0u, 24u);
                std::snprintf(geo_info, sizeof(geo_info), "%.*s | WT:%.1fm | M(%lld)",
                              static_cast<int>(regime_sv.size()), regime_sv.data(),
                              static_cast<double>(cp->hydro.water_surface_y_mm) * 0.001,
                              static_cast<long long>(streamer.macro_shift().x));
                deck.text_line(geo_info, 0.72f, 0.88f, 0.96f);
                char lod_info[160];
                std::snprintf(lod_info, sizeof(lod_info), "LOD:%u/%u/%u CULL:%u | TRIS:%uk SH:%uk | %.1fms",
                              ls.lod0_chunks, ls.lod1_chunks, ls.lod2_chunks, ls.culled_chunks,
                              ls.total_triangles / 1000u, ls.shadow_triangles / 1000u, ls.last_lod0_mesh_ms);
                deck.text_line(lod_info, 0.56f, 0.94f, 0.72f);

                // Live HydroChamberNode + evaluate_safety_lamp simulator (AP8-A3)
                world::HydroChamberNode sim_ch =
                    generation::hydrology::make_hydro_chamber(wk, cp->coord, 0, 6000, 6000, 0, false, cp->geo);
                sim_ch.gas_umol[2].fill(0LL);
                sim_ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::O2)] = 209'000LL;
                sim_ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::N2)] = 780'000LL;
                sim_ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] =
                    static_cast<std::int64_t>(std::llround(eff_ch4_halo * 120'000.0));
                sim_ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CO2)] = 4'000LL;
                const auto sim_lamp = simulation::evaluate_safety_lamp(sim_ch, 2u);
                const char* lamp_badge = "[SAFE]";
                if (sim_lamp.flame_extinguished || sim_lamp.flame_dim_red) {
                    lamp_badge = "[LOW-O2!]";
                } else if (sim_lamp.explosive_envelope) {
                    lamp_badge = "[LEL!]";
                } else if (sim_lamp.methane_halo_q16 > 0) {
                    lamp_badge = "[HALO]";
                }
                const bool lamp_warn =
                    sim_lamp.explosive_envelope || sim_lamp.flame_extinguished || sim_lamp.flame_dim_red;
                char lsim[128];
                std::snprintf(lsim, sizeof(lsim), "Davy Sim: CH4=%d.%d%% O2=%d.%d%% %s", sim_lamp.ch4_permille / 10,
                              sim_lamp.ch4_permille % 10, sim_lamp.o2_permille / 10, sim_lamp.o2_permille % 10,
                              lamp_badge);
                deck.text_line(lsim, lamp_warn ? 1.0f : 0.88f, lamp_warn ? 0.38f : 0.90f, 0.52f);

                deck.slider_int("SLICE dCY", slice_dy, -2, 2, 230.0f);
                deck.combo_cycle("SHADE", shade_mode, {"Lit GGX PBR", "Normals", "Albedo", "Depth", "LOD Tiers"});
                deck.combo_cycle("LIGHT RIG", light_rig_idx, {"Davy Lantern", "Low Oil", "Darkness", "Survey Flood"});
                deck.checkbox("6-Face Cubemap Shadows", shadows_on);
                deck.checkbox("1st-Person Lamp & Hammer", show_viewmodels);
                deck.checkbox("Free-Fly Mode (Key F)", fps_ctrl.free_fly);
                deck.slider_float("CH4 Halo", ch4_halo, 0.0f, 1.0f, 230.0f);
                deck.slider_float("Silt Turb", silt_turb, 0.0f, 1.85f, 230.0f);
                deck.slider_float("Piezo (<=8%)", piezo_flash, 0.0f, flicker_cap, 230.0f);
                if (deck.button("Jump (0,-1,0)")) {
                    fps_ctrl.vy = 0.0f;
                    streamer.teleport_to_chunk(0, -1, 0, lx, ly, lz, true);
                }
                deck.same_line();
                if (deck.button("Macro -1024km")) {
                    fps_ctrl.vy = 0.0f;
                    streamer.shift_macro(-1, 0, 0);
                    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                }
                deck.same_line();
                if (deck.button("Macro +1024km")) {
                    fps_ctrl.vy = 0.0f;
                    streamer.shift_macro(1, 0, 0);
                    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                }

                // Live 7x7 Multi-Slice Underground Radar with Non-Colour-Solely Icons & Click-to-Teleport (AP8-B4)
                const auto map = streamer.map_snapshot(3, slice_dy);
                const float rx0 = 28.0f, ry0 = 442.0f, cs = 28.0f;
                for (int r = 0; r < 7; ++r) {
                    for (int c = 0; c < 7; ++c) {
                        const auto& cell = map[static_cast<std::size_t>(r) * 7u + static_cast<std::size_t>(c)];
                        const float x = rx0 + static_cast<float>(c) * cs;
                        const float y = ry0 + static_cast<float>(r) * cs;
                        const bool is_cur = (r == 3 && c == 3 && slice_dy == 0);
                        float cr = cell.has_water ? 0.14f : (cell.has_ore ? 0.62f : 0.24f);
                        float cg = cell.has_water ? 0.42f : (cell.has_ore ? 0.46f : 0.30f);
                        float cb = cell.has_water ? 0.58f : (cell.has_ore ? 0.18f : 0.38f);
                        if (is_cur) {
                            cr = 0.96f;
                            cg = 0.78f;
                            cb = 0.22f;
                        }
                        hud.add_rect(x, y, cs - 4.0f, cs - 4.0f, cr, cg, cb, 0.92f);
                        if (cell.portal_e)
                            hud.add_rect(x + cs - 4.0f, y + 9.0f, 4.0f, 6.0f, 0.85f, 0.88f, 0.94f, 0.90f);
                        if (cell.portal_s)
                            hud.add_rect(x + 9.0f, y + cs - 4.0f, 6.0f, 4.0f, 0.85f, 0.88f, 0.94f, 0.90f);
                        if (cell.portal_up) { // '+' shape for Up Shaft
                            hud.add_rect(x + 2.0f, y + 5.0f, 7.0f, 2.0f, 0.30f, 0.96f, 0.55f, 1.0f);
                            hud.add_rect(x + 4.5f, y + 2.5f, 2.0f, 7.0f, 0.30f, 0.96f, 0.55f, 1.0f);
                        }
                        if (cell.portal_down) { // '-' bar for Down Shaft
                            hud.add_rect(x + 14.0f, y + 17.0f, 7.0f, 2.5f, 0.98f, 0.42f, 0.32f, 1.0f);
                        }
                        if (in.lmb_pressed && in.mouse_x >= x && in.mouse_x <= x + cs - 4.0f && in.mouse_y >= y &&
                            in.mouse_y <= y + cs - 4.0f) {
                            fps_ctrl.vy = 0.0f;
                            streamer.teleport_to_chunk(cell.cx, cell.cy, cell.cz, lx, ly, lz, true);
                        }
                    }
                }
                hud.add_text(236.0f, 448.0f, 1.05f, "RADAR LEGEND:", 0.92f, 0.90f, 0.82f, 1.0f);
                hud.add_text(236.0f, 470.0f, 0.98f, "[+] SHAFT UP", 0.35f, 0.96f, 0.58f, 1.0f);
                hud.add_text(236.0f, 490.0f, 0.98f, "[-] SHAFT DOWN", 0.98f, 0.48f, 0.38f, 1.0f);
                hud.add_text(236.0f, 510.0f, 0.98f, "CLICK CELL: JUMP", 0.82f, 0.88f, 0.96f, 1.0f);
            } else if (active_tab == 1) {
                if (deck.button("Prev Subject")) {
                    asset_idx = (asset_idx + static_cast<int>(recipes.size()) - 1) % static_cast<int>(recipes.size());
                    cur_asset =
                        media::geometry::compile_subject_mesh(wk, recipes[static_cast<std::size_t>(asset_idx)].family,
                                                              recipes[static_cast<std::size_t>(asset_idx)].subject_id);
                }
                deck.same_line();
                if (deck.button("Next Subject")) {
                    asset_idx = (asset_idx + 1) % static_cast<int>(recipes.size());
                    cur_asset =
                        media::geometry::compile_subject_mesh(wk, recipes[static_cast<std::size_t>(asset_idx)].family,
                                                              recipes[static_cast<std::size_t>(asset_idx)].subject_id);
                }
                deck.text_line(recipes[static_cast<std::size_t>(asset_idx)].display_name);
                if (deck.button("Cycle PBR Material")) {
                    mat_idx = (mat_idx + 1) % 13;
                    upload_active_pbr(mat_idx);
                }
                char pbuf[96];
                const char* mat_label =
                    (mat_idx == 12)
                        ? "mat.glacial_ice"
                        : media::materials::material_class_name(static_cast<media::materials::MaterialClass>(mat_idx));
                std::snprintf(pbuf, sizeof(pbuf), "%s (%ux%u PBR, 3-Pt GGX)", mat_label,
                              rules.presentation.pbr_texture_size, rules.presentation.pbr_texture_size);
                deck.text_line(pbuf);
                if (deck.button("Export .OBJ") && cur_asset) {
                    std::ofstream ofs("showcase_asset.obj", std::ios::binary | std::ios::trunc);
                    const std::string obj = cur_asset->to_obj_string();
                    ofs.write(obj.data(), static_cast<std::streamsize>(obj.size()));
                    live_status = "Exported showcase_asset.obj";
                }
            } else if (active_tab == 2) {
                std::vector<float> sl, sr;
                mixer.copy_oscilloscope(sl, sr);
                deck.plot_lines("LEFT 48kHz", sl, 410.0f, 64.0f, 0.25f, 0.90f, 0.65f);
                deck.plot_lines("RIGHT 48kHz", sr, 410.0f, 64.0f, 0.35f, 0.72f, 0.98f);
                deck.slider_float("Wall Thick (m)", wall_thick_m, 0.20f, 4.00f, 230.0f);
                deck.slider_float("Echo Dist (m)", echo_dist_m, 1.50f, 32.0f, 230.0f);
                // All 9 physical SFX triggers (AP8-A3)
                if (deck.button("Hammer")) {
                    auto m = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap,
                                                            wall_thick_m);
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, m.pcm_mono, 0.9f);
                    mixer.trigger_echolocation_reflection(echo_dist_m);
                }
                deck.same_line();
                if (deck.button("Drip")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx,
                                    media::audio::synthesize_water(wk, 1.8f), 0.85f);
                }
                deck.same_line();
                if (deck.button("Crystal")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.85f);
                }
                if (deck.button("Iron")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_iron_gate, 0.85f);
                }
                deck.same_line();
                if (deck.button("RockPop")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_rock_pop, 0.85f);
                }
                deck.same_line();
                if (deck.button("Scrape")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_cart_roll, 0.82f);
                }
                if (deck.button("Waveguide")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_blast, 0.82f);
                }
                deck.same_line();
                if (deck.button("Fire")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_flare_hiss, 0.82f);
                }
                deck.same_line();
                if (deck.button("Organic")) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_cricket, 0.82f);
                }
                // All 7 NHPP Ambience Families + All 3 Music Cultures (AP8-A3)
                deck.combo_cycle("NHPP BED", ambience_idx,
                                 {"Hydrology", "Airflow", "Ecology", "Settlement", "Machinery", "Fire", "Geology"});
                if (deck.button("Play NHPP Bed")) {
                    auto bed = media::audio::synthesize_nhpp_ambience(
                        wk, static_cast<media::audio::AmbienceFamily>(ambience_idx), 3200u,
                        100u + static_cast<std::uint32_t>(ambience_idx));
                    mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(bed), 0.45f);
                }
                if (deck.button("Delver")) {
                    auto ph = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::Delver, WorldTime{0},
                                                                   0, 16384, 8192);
                    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, ph.pcm_stereo, 0.55f, true);
                }
                deck.same_line();
                if (deck.button("Deepfolk 5/4")) {
                    auto ph = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::Deepfolk,
                                                                   WorldTime{0}, 1, 32768, 16384);
                    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, ph.pcm_stereo, 0.55f, true);
                }
                deck.same_line();
                if (deck.button("Plucked")) {
                    auto ph = media::audio::compose_cultural_music(wk, media::audio::MusicCulture::PluckedChamber,
                                                                   WorldTime{0}, 2, 24000, 12000);
                    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, ph.pcm_stereo, 0.55f, true);
                }
                // Live Sabine 8-line Hadamard FDN controls (AP8-A3)
                bool fdn_changed = deck.slider_float("FDN Vol m3", sabine_vol_m3, 80.0f, 3600.0f, 220.0f);
                fdn_changed = deck.slider_float("FDN Area m2", sabine_area_m2, 60.0f, 1800.0f, 220.0f) || fdn_changed;
                fdn_changed = deck.slider_float("FDN Absorb", sabine_abs, 0.03f, 0.65f, 220.0f) || fdn_changed;
                if (fdn_changed) mixer.configure_cavern_acoustics(sabine_vol_m3, sabine_area_m2, sabine_abs);
                char rbuf[96];
                std::snprintf(rbuf, sizeof(rbuf), "Sabine RT60: %.2fs | Echo: %.0fms", mixer.current_rt60(),
                              mixer.last_echo_delay_s() * 1000.0f);
                deck.text_line(rbuf, 0.56f, 0.94f, 0.80f);
            } else if (active_tab == 3) {
                deck.combo_cycle("LOCALE", locale_idx, {"en", "ar", "en-XA"});
                const std::string_view loc = (locale_idx == 1) ? "ar" : ((locale_idx == 2) ? "en-XA" : "en");
                deck.text_line(text::localize_string(loc, "ui.new_world"), 0.96f, 0.88f, 0.52f);
                deck.text_line(text::localize_string(loc, "ui.ok"), 0.75f, 0.95f, 0.78f);
                deck.combo_cycle("UTTERANCE", utterance_idx, {"Lantern & Beacon", "CH4 Warning", "Transit Survey"});
                deck.combo_cycle("VOICE", voice_mode_idx, {"Klatt Q16.16 (Default)", "Natural OS 48kHz (Opt-in)"});
                if (deck.button("Speak Selected")) {
                    auto tts = audio::synthesize_speech_48k(wk, kUtterances[static_cast<std::size_t>(utterance_idx)],
                                                            118, 1u, voice_mode_idx == 1);
                    mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, tts.pcm_mono_48k, 0.95f);
                    live_status = "[" + tts.backend_tag + "] " + tts.subtitle_text;
                }
                deck.same_line();
                if (deck.button("Speak Klatt Q16")) {
                    auto tts = audio::synthesize_speech_48k(wk, kUtterances[static_cast<std::size_t>(utterance_idx)],
                                                            118, 1u, false);
                    mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, tts.pcm_mono_48k, 0.95f);
                    live_status = "[" + tts.backend_tag + "] " + tts.subtitle_text;
                }
                // Working Quality Tier selector: reconfigures Vulkan shadow cubemap, PBR size & cache budget (AP7-A1)
                if (deck.combo_cycle("QUALITY", quality_idx, {"Low", "Medium", "High", "Ultra"})) {
                    config::apply_quality_tier(rules, static_cast<config::QualityTier>(quality_idx));
                    shadows_on = rules.presentation.shadows_enabled;
                    (void)vk.reconfigure_shadow_cubemap(rules.presentation.shadow_cubemap_size);
                    streamer.set_max_cached_meshes(rules.presentation.max_cached_chunk_meshes);
                    upload_active_pbr(mat_idx);
                    live_status = std::string("[QUALITY] Reconfigured renderer to ") +
                                  config::quality_tier_name(rules.presentation.quality_tier);
                }
                char qbuf[128];
                std::snprintf(qbuf, sizeof(qbuf), "Shadow:%u | Lights:%u | Dust:%s | PBR:%u",
                              rules.presentation.shadow_cubemap_size, rules.presentation.max_point_lights,
                              rules.presentation.volumetric_dust_enabled ? "ON" : "OFF",
                              rules.presentation.pbr_texture_size);
                deck.text_line(qbuf, 0.72f, 0.90f, 0.98f);
                deck.text_line("ID HASH: " + hex_encode(rules.identity_hash).substr(0, 18));
                deck.text_line("GP HASH: " + hex_encode(rules.gameplay_hash).substr(0, 18));
            } else {
                const auto tel = vk.telemetry();
                deck.text_line("GPU: " + tel.gpu_name);
                deck.text_line(std::string("VK 1.3: ") +
                               (tel.dynamic_rendering ? "DYN_RENDER=ON " : "DYN_RENDER=OFF ") +
                               (tel.synchronization2 ? "SYNC2=ON" : "SYNC2=OFF"));
                char vbuf[128];
                std::snprintf(vbuf, sizeof(vbuf), "VRAM Alloc: %.1f MB | Chunks GPU: %u | Audio UF: %llu",
                              static_cast<double>(tel.allocated_vram_bytes) / (1024.0 * 1024.0),
                              tel.uploaded_chunk_meshes, static_cast<unsigned long long>(audio_dev.underflow_count()));
                deck.text_line(vbuf, 0.72f, 0.92f, 0.84f);
                deck.text_line("AUDIO: " + audio_dev.backend_name());
                deck.text_line(qa_status, 0.45f, 0.95f, 0.65f);
                if (deck.button("Verify V2 .islwe Save+Compact+Reload")) {
                    const auto tmp = std::filesystem::temp_directory_path() / "islwe_showcase_qa.islwe";
                    std::error_code ec;
                    std::filesystem::remove(tmp, ec);
                    world::World tw = world::World::create(seed, rules);
                    const Blake3Hash orig_hash = tw.compute_authoritative_hash();
                    bool pass = false;
                    {
                        auto sc = persistence::SaveContainer::create_new(tmp, tw.Omega.world_id, seed);
                        if (sc && sc->save_world_snapshot(tw, true)) {
                            const auto h0 = sc->world_checkpoint_hash();
                            if (sc->compact() && sc->world_checkpoint_hash() == h0) {
                                pass = true;
                            }
                        }
                    }
                    if (pass) {
                        auto reopened = persistence::SaveContainer::open_existing(tmp);
                        auto reloaded =
                            reopened ? reopened->load_world_snapshot() : Result<world::World>{std::unexpected(Error{})};
                        pass = reloaded.has_value() && (reloaded->compute_authoritative_hash() == orig_hash);
                    }
                    qa_status = pass ? "V2 Save+Compact+Reopen+Reload: PASS" : "V2 Save+Compact+Reopen+Reload: FAIL";
                    std::filesystem::remove(tmp, ec);
                }
            }
            deck.end_panel();
        }

        vk.upload_glyph_atlas(atlas);

        render::RenderFrameDesc frame{};
        frame.hud_vertices = hud.vertices();
        frame.render_shadows = shadows_on;
        frame.max_flicker_frac = flicker_cap;

        if (active_tab == 1 && cur_asset) {
            // True 3-Point GGX Studio Turntable (Key + Fill + Rim lights, AP8-A3)
            build_asset_turntable_mesh(*cur_asset, time_s * 0.8f, frame.world_vertices, frame.world_indices);
            const auto proj = render::make_vulkan_perspective(0.95f, static_cast<float>(ropts.width) /
                                                                         static_cast<float>(ropts.height));
            const auto view = render::make_look_at(0.0f, 0.45f, 1.45f, 0.0f, 0.20f, 0.0f, 0.0f, 1.0f, 0.0f);
            frame.push.mvp = render::mul_mat4(proj, view);
            frame.push.camera_pos_mode = {0.0f, 0.45f, 1.45f, 0.0f}; // UV PBR mode.
            frame.push.light_pos_radius = {1.3f, 1.5f, 1.4f, 8.0f};  // Key light (warm studio key)
            frame.push.fog_color_density = {0.01f, 0.015f, 0.025f, 0.01f};
            frame.push.key_color_shade = {1.0f, 0.92f, 0.82f, static_cast<float>(shade_mode)};
            frame.lights.meta = {2.0f, time_s, -10.0f, 3.0f};
            frame.lights.pos_rad[0] = {-1.5f, 0.8f, 1.1f, 8.0f}; // Fill light (cool soft fill)
            frame.lights.col_int[0] = {0.38f, 0.62f, 0.96f, 0.85f};
            frame.lights.pos_rad[1] = {0.2f, 1.2f, -1.6f, 8.0f}; // Rim light (crisp silhouette backlight)
            frame.lights.col_int[1] = {0.95f, 0.86f, 0.72f, 1.35f};
        } else {
            const float cx_scr = static_cast<float>(ropts.width) * 0.5f;
            const float cy_scr = static_cast<float>(ropts.height) * 0.5f;
            hud.add_rect(cx_scr - 6.0f, cy_scr - 1.0f, 12.0f, 2.0f, 0.95f, 0.92f, 0.78f, 0.75f);
            hud.add_rect(cx_scr - 1.0f, cy_scr - 6.0f, 2.0f, 12.0f, 0.95f, 0.92f, 0.78f, 0.75f);

            const std::string prompt = streamer.peek_interaction_prompt(lx, ly, lz, look_dx, look_dy, look_dz);
            if (!prompt.empty()) {
                float text_px = 0.0f;
                for (char ch : prompt)
                    text_px += (ch == ' ' ? 6.0f : 8.0f) * 1.15f;
                const float max_pr_w = std::max(220.0f, static_cast<float>(ropts.width) - 32.0f);
                const float pr_w = std::clamp(text_px + 24.0f, 220.0f, max_pr_w);
                const float pr_x = cx_scr - pr_w * 0.5f;
                hud.add_rect(pr_x, cy_scr + 22.0f, pr_w, 28.0f, 0.04f, 0.08f, 0.12f, 0.86f);
                hud.add_rect_outline(pr_x, cy_scr + 22.0f, pr_w, 28.0f, 1.5f, 0.95f, 0.78f, 0.32f, 0.92f);
                hud.add_text(pr_x + 12.0f, cy_scr + 28.0f, 1.15f, prompt, 0.98f, 0.92f, 0.65f, 1.0f);
            }
            const float hp_frac = std::clamp(fps_ctrl.health_hp / std::max(1.0f, fps_ctrl.max_health_hp), 0.0f, 1.0f);
            const float hbx = static_cast<float>(ropts.width) - 340.0f;
            hud.add_rect(hbx, 14.0f, 322.0f, 44.0f, 0.04f, 0.06f, 0.10f, 0.84f);
            hud.add_rect_outline(hbx, 14.0f, 322.0f, 44.0f, 1.5f, 0.32f, 0.82f, 0.76f, 0.88f);
            const float h_r = (hp_frac < 0.5f) ? 0.95f : (0.95f - (hp_frac - 0.5f) * 1.4f);
            const float h_g = (hp_frac > 0.5f) ? 0.86f : (hp_frac * 1.6f);
            hud.add_rect(hbx + 10.0f, 20.0f, 302.0f * hp_frac, 12.0f, h_r, h_g, 0.28f, 0.92f);
            char bstat[96];
            if (streamer.is_breadcrumb_beacon_active()) {
                std::snprintf(bstat, sizeof(bstat), "HP %.0f%% | BEACON ON: %.1fm", fps_ctrl.health_hp,
                              streamer.active_beacon_distance_m());
            } else if (streamer.has_checkpoint_breadcrumb()) {
                std::snprintf(bstat, sizeof(bstat), "HP %.0f%% | BREADCRUMB SET [X:BEACON]", fps_ctrl.health_hp);
            } else {
                std::snprintf(bstat, sizeof(bstat), "HP %.0f%% | [K] BREADCRUMB  [X] BEACON", fps_ctrl.health_hp);
            }
            hud.add_text(hbx + 10.0f, 38.0f, 0.98f, bstat, 0.88f, 0.98f, 0.92f, 1.0f);

            const float sb_w = std::max(300.0f, static_cast<float>(ropts.width) - 496.0f);
            hud.add_rect(482.0f, static_cast<float>(ropts.height) - 42.0f, sb_w, 28.0f, 0.03f, 0.05f, 0.08f, 0.80f);
            hud.add_text(492.0f, static_cast<float>(ropts.height) - 35.0f, 1.00f, live_status, 0.90f, 0.94f, 0.84f,
                         1.0f);

            const float cam_eff_y = ly - fps_ctrl.camera_dip_m + std::sin(fps_ctrl.walk_bob_phase) * 0.022f;
            const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) /
                                                                         static_cast<float>(ropts.height));
            const auto view =
                render::make_look_at(lx, cam_eff_y, lz, lx + look_dx, cam_eff_y + look_dy, lz + look_dz,
                                     std::sin(fps_ctrl.camera_roll_rad), std::cos(fps_ctrl.camera_roll_rad), 0.0f);
            frame.push.mvp = render::mul_mat4(proj, view);
            frame.push.camera_pos_mode = {lx, cam_eff_y, lz, 1.0f};
            const float rig_r =
                (light_rig_idx == 2) ? 0.5f : ((light_rig_idx == 1) ? 9.5f : ((light_rig_idx == 3) ? 28.0f : 16.0f));
            const float rig_k =
                (light_rig_idx == 2) ? 0.12f : ((light_rig_idx == 1) ? 0.55f : ((light_rig_idx == 3) ? 1.45f : 1.0f));
            const float lamp_r = fps_ctrl.lantern_lit ? rig_r : 0.2f;
            frame.push.light_pos_radius = {lx + 0.35f, cam_eff_y - 0.20f, lz - 0.35f, lamp_r};
            frame.push.fog_color_density = {0.008f, 0.012f, 0.020f, 0.028f};
            const float lk_scale = fps_ctrl.lantern_lit ? rig_k : 0.0f;
            frame.push.key_color_shade = {1.0f * lk_scale, 0.78f * lk_scale, 0.48f * lk_scale,
                                          static_cast<float>(shade_mode)};

            runtime::ScenePresentationOptions sopts{};
            sopts.max_point_lights = rules.presentation.max_point_lights;
            sopts.volumetric_dust_enabled = rules.presentation.volumetric_dust_enabled;
            sopts.flicker_cap_frac = flicker_cap;
            sopts.static_gpu_renderer = &vk;
            sopts.static_chunk_draws_out = &frame.static_chunk_draws;
            sopts.static_shadow_chunk_draws_out = &frame.static_shadow_chunk_draws;
            streamer.build_render_scene(time_s, lx, cam_eff_y, lz, eff_ch4_halo, piezo_flash, silt_turb,
                                        static_cast<float>(shade_mode), frame.world_vertices, frame.world_indices,
                                        frame.lights, &frame.shadow_index_count, &frame.push.mvp,
                                        show_viewmodels ? &fps_ctrl : nullptr, yaw, pitch, &sopts);
            frame.hud_vertices = hud.vertices();
            frame.render_shadows = shadows_on && fps_ctrl.lantern_lit;
        }

        vk.upload_glyph_atlas(atlas);
        (void)vk.render_frame(frame);
        ++frame_num;

        if (max_frames > 0 && static_cast<std::int64_t>(frame_num) >= max_frames) {
            if (args.has("screenshot")) (void)vk.capture_screenshot_bmp(args.get("screenshot"));
            break;
        }
    }

    audio_dev.stop();
    vk.shutdown();
    plat.shutdown();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
