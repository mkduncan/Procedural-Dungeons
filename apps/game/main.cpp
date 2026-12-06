#include "infinite_world.hpp"
#include "loopback_server.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/media/audio_synth.hpp"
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
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

// NOTE: islwe_game MUST NEVER include or link islwe/ui/immediate_deck.hpp (§1.3 #7, §16.4 #3).

namespace {

using namespace islwe;

int run_smoke(std::uint32_t threads) {
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 777ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    if (!rules) return 1;

    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 200u);

    JobSystem jobs(threads);
    std::vector<std::uint64_t> job_vals(16u, 0u);
    jobs.parallel_for_deterministic(job_vals.size(), [&](std::size_t idx) {
        job_vals[idx] = static_cast<std::uint64_t>(idx * idx + 17u);
    });
    std::uint64_t job_sum = 0;
    for (auto v : job_vals) job_sum += v;

    simulation::ClockSession clock(simulation::ClockDriverKind::RealTime, 50);
    clock.advance_real_time(w, 1000); // 20 authoritative ticks

    runtime::InfiniteWorldStreamer streamer(seed, threads);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.update_player(lx, ly, lz, 0.0f, 0.0f, -4.0f, true);
    lz -= 34.0f; // Walk North into (0, 0, -1)
    streamer.update_player(lx, ly, lz, 0.0f, 0.0f, -4.0f, true);

    JsonValue j = JsonValue::object();
    j["ok"] = (streamer.origin_chunk().z == -1 && streamer.rebase_events() >= 1u);
    j["mode"] = "smoke";
    j["authoritative_hash"] = hex_encode(w.compute_authoritative_hash());
    j["identity_hash"] = hex_encode(w.Omega.rules.identity_hash);
    j["gameplay_hash"] = hex_encode(w.Omega.rules.gameplay_hash);
    j["chunk_z"] = streamer.origin_chunk().z;
    j["rebase_events"] = static_cast<std::int64_t>(streamer.rebase_events());
    j["job_sum"] = static_cast<std::int64_t>(job_sum);
    std::cout << j.to_canonical_json() << "\n";
    return j["ok"].as_bool() ? 0 : 1;
}

int run_determinism_check(std::uint32_t threads) {
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0x5EED1234ull, 0xCAFEBABEull);
    auto run_once = [&](std::uint32_t th) -> std::string {
        auto rules = config::resolve_rule_stack("determinism_reference", seed);
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 220u);
        for (int i = 0; i < 40; ++i) simulation::step_world_tick(w, 50);
        JobSystem js(th);
        std::vector<Blake3Hash> hashes(8);
        js.parallel_for_deterministic(8u, [&](std::size_t idx) {
            std::uint8_t b[8];
            encode_u64_le(b, static_cast<std::uint64_t>(idx));
            hashes[idx] = blake3_keyed_hash(w.Omega.world_key, b);
        });
        std::vector<std::uint8_t> agg;
        for (const auto& h : hashes) agg.insert(agg.end(), h.begin(), h.end());
        const Blake3Hash par_h = blake3_hash(agg);
        JsonValue r = w.summarize_canonical();
        r["parallel_hash"] = hex_encode(par_h);
        return r.to_canonical_json();
    };

    const std::string h1 = run_once(1u);
    const std::string hn = run_once(std::max(1u, threads));
    const bool eq = (h1 == hn);
    JsonValue out = JsonValue::object();
    out["ok"] = eq;
    out["mode"] = "determinism-check";
    out["single_vs_multi_identical"] = eq;
    out["digest"] = hex_encode(blake3_hash(h1));
    std::cout << out.to_canonical_json() << "\n";
    return eq ? 0 : 1;
}

int run_inspect_presentation(const tools::CliArgs& args) {
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 42ull);
    runtime::InfiniteWorldStreamer streamer(seed, 1u);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

    render::VulkanRenderer vk;
    render::RendererInitOptions opts{};
    opts.width = 1280; opts.height = 720; opts.offscreen = true; opts.shadow_cubemap_size = 512;
    const Status st = vk.init(opts);

    bool rendered = false;
    bool captured = false;
    if (st.ok()) {
        text::GlyphAtlas512 atlas;
        render::HudCanvas hud(opts.width, opts.height, &atlas);
        hud.add_rect(14.0f, 14.0f, 520.0f, 44.0f, 0.04f, 0.06f, 0.10f, 0.78f);
        hud.add_text(22.0f, 22.0f, 1.5f, "CHUNK (0,0,0) | DEPTH -12M | O2 20.9% | CH4 0.0%", 0.94f, 0.96f, 0.98f, 1.0f);
        vk.upload_glyph_atlas(atlas);

        render::RenderFrameDesc frame{};
        streamer.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f,
                                    frame.world_vertices, frame.world_indices, frame.lights);
        const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(opts.width) / static_cast<float>(opts.height));
        const auto view = render::make_look_at(lx, ly, lz, lx, ly - 0.15f, lz - 8.0f, 0.0f, 1.0f, 0.0f);
        frame.push.mvp = render::mul_mat4(proj, view);
        frame.push.camera_pos_mode = {lx, ly, lz, 1.0f};
        frame.push.light_pos_radius = {lx + 0.35f, ly - 0.25f, lz - 0.45f, 14.0f};
        frame.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.032f};
        frame.push.key_color_shade = {1.0f, 0.78f, 0.48f, 0.0f};
        frame.hud_vertices = hud.vertices();
        frame.render_shadows = true;
        rendered = vk.render_frame(frame).ok();
        if (rendered && args.has("screenshot")) {
            captured = vk.capture_screenshot_bmp(args.get("screenshot")).ok();
        }
        vk.shutdown();
    }

    JsonValue j = JsonValue::object();
    j["ok"] = rendered;
    j["mode"] = "inspect-presentation";
    j["vulkan_ok"] = st.ok();
    j["rendered"] = rendered;
    j["captured"] = captured;
    std::cout << j.to_canonical_json() << "\n";
    return rendered ? 0 : 1;
}

int run_replay_file(const tools::CliArgs& args) {
    const std::string path = args.get("replay-file");
    auto loaded = simulation::ReplaySession::load_from_file(path);
    if (!loaded) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = loaded.error().message;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }
    const auto vr = simulation::run_verified_replay(*loaded);
    JsonValue j = JsonValue::object();
    j["ok"] = vr.ok;
    j["mode"] = "replay-file";
    j["file"] = path;
    j["preset"] = loaded->preset_id;
    j["end_ticks"] = loaded->end_tick.ticks;
    j["steps_executed"] = static_cast<std::int64_t>(vr.steps_executed);
    j["commands"] = static_cast<std::int64_t>(vr.commands_applied);
    j["final_hash"] = hex_encode(vr.actual_final_hash);
    j["expected_final_hash"] = hex_encode(vr.expected_final_hash);
    j["verified_hash_match"] = vr.ok;
    if (!vr.error.empty()) j["error"] = vr.error;
    std::cout << j.to_canonical_json() << "\n";
    return vr.ok ? 0 : 2;
}

int run_play(const tools::CliArgs& args) {
    release_support::install_crash_handlers("crash_reports");
    const std::string preset = args.get("preset", "default");
    if (!config::is_valid_rule_preset(preset)) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = "invalid preset: " + preset;
        std::cout << err.to_canonical_json() << "\n";
        return 2; // Fail closed on invalid preset (§18.1)
    }

    const Seed128 seed = seed128_from_u64(0x1517E2026ull, static_cast<std::uint64_t>(args.get_i64("seed", 42)));
    auto rules_res = config::resolve_rule_stack(preset, seed);
    if (!rules_res) return 2;

    // Apply CLI presentation/accessibility overrides WITHOUT touching identity_hash or gameplay_hash (§19.3)
    if (args.has("bindings")) {
        std::ifstream bifs(args.get("bindings"), std::ios::binary);
        if (!bifs) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "failed to open bindings file: " + args.get("bindings");
            std::cout << err.to_canonical_json() << "\n";
            return 2;
        }
        std::string btxt((std::istreambuf_iterator<char>(bifs)), std::istreambuf_iterator<char>());
        auto b_res = config::parse_input_bindings_json(btxt);
        if (!b_res) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = b_res.error().message;
            std::cout << err.to_canonical_json() << "\n";
            return 2;
        }
        rules_res->presentation.bindings = *b_res;
    }
    if (args.has("toggle-crouch")) rules_res->presentation.bindings.toggle_crouch = true;
    if (args.has("toggle-crawl"))  rules_res->presentation.bindings.toggle_crawl  = true;
    if (args.has("toggle-sprint")) rules_res->presentation.bindings.toggle_sprint = true;
    if (args.has("toggle-climb"))  rules_res->presentation.bindings.toggle_climb  = true;
    if (args.has("locale")) {
        rules_res->presentation.locale = args.get("locale", "en");
    }
    if (args.has("ui-scale")) {
        const double sc_d = std::clamp(std::atof(args.get("ui-scale", "1.0").c_str()), 1.0, 1.75);
        rules_res->presentation.ui_scale_q8 = static_cast<std::uint16_t>(std::llround(sc_d * 256.0));
    }
    if (args.has("flicker-cap")) {
        const double fc_pct = std::clamp(std::atof(args.get("flicker-cap", "8.0").c_str()), 0.0, 8.0);
        rules_res->presentation.flicker_cap_u16 = static_cast<std::uint16_t>(std::llround((fc_pct / 100.0) * 65535.0));
    }
    rules_res->presentation_hash = config::compute_presentation_hash(*rules_res);

    const std::string world_path = args.get("world", "");
    const bool create_new = args.has("new");
    world::World w = world::World::create(seed, *rules_res);

    if (!world_path.empty()) {
        if (std::filesystem::exists(world_path)) {
            auto sc = persistence::SaveContainer::open_existing(world_path);
            if (!sc) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to open world: " + sc.error().message;
                std::cout << err.to_canonical_json() << "\n";
                return 2;
            }
            auto loaded = sc->load_world_snapshot();
            if (!loaded) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to load world snapshot";
                std::cout << err.to_canonical_json() << "\n";
                return 2;
            }
            w = std::move(*loaded);
        } else if (create_new) {
            simulation::run_world_genesis(w, rules_res->identity.history_years);
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, w.Omega.master_seed);
            if (sc) (void)sc->save_world_snapshot(w, true);
        } else {
            // Fail closed if --world is missing without --new (§18.1)
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "world file does not exist (pass --new to create): " + world_path;
            std::cout << err.to_canonical_json() << "\n";
            return 2;
        }
    } else {
        simulation::run_world_genesis(w, rules_res->identity.history_years);
    }

    const bool offscreen = args.has("offscreen");
    const std::int64_t max_frames = args.get_i64("frames", offscreen ? 4 : 0);
    const std::string record_replay_path = args.get("record-replay", "");
    const bool recording_replay = !record_replay_path.empty();
    simulation::ReplaySession replay_rec{};
    if (recording_replay) {
        replay_rec.master_seed = w.Omega.master_seed;
        replay_rec.preset_id = preset;
        replay_rec.history_years = rules_res->identity.history_years;
        replay_rec.fixed_step_ms = 50;
        replay_rec.identity_hash = w.Omega.rules.identity_hash;
        replay_rec.gameplay_hash = w.Omega.rules.gameplay_hash;
    }

    platform::Platform plat;
    if (!offscreen) {
        platform::WindowConfig wcfg{};
        wcfg.title = "ISLWE — Infinite Subterranean Living-World Engine";
        wcfg.width = 1440;
        wcfg.height = 900;
        wcfg.video = true;
        if (!plat.init(wcfg)) return 1;
    }

    render::VulkanRenderer vk;
    render::RendererInitOptions ropts{};
    ropts.width = offscreen ? 1280u : plat.width();
    ropts.height = offscreen ? 720u : plat.height();
    ropts.offscreen = offscreen;
    ropts.shadow_cubemap_size = w.Omega.rules.presentation.shadow_cubemap_size;
    ropts.window = plat.native_handle();
    if (!vk.init(ropts).ok()) return 1;

    audio::Mixer mixer;
    audio::AudioDevice audio_dev;
    audio_dev.start(&mixer, !offscreen);

    // Pre-bake rich 48 kHz multi-variant physical SFX bank + start non-repetitive generative soundscape & music!
    const auto& wk = w.Omega.world_key;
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
    const auto sfx_step_wood     = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 1.1f, 120u, 2u).pcm_mono;
    const auto sfx_step_iron     = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.5f, 140u, 3u).pcm_mono;
    const auto sfx_step_mycelium = media::audio::synthesize_organic(wk, 3u, 240u, 30u);
    const auto sfx_wade_slosh    = media::audio::synthesize_water(wk, 3.1f, 220u, 4u);
    const auto sfx_plunge        = media::audio::synthesize_water(wk, 1.4f, 540u, 5u);
    const auto sfx_hard_impact   = media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 1.4f, 340u, 6u).pcm_mono;
    const auto sfx_rock_pop      = media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 2.8f, 280u, 31u).pcm_mono;
    const auto sfx_crystal_chime = media::audio::synthesize_modal(wk, media::audio::ModalPreset::CrystalChime, 4.0f, 480u, 32u).pcm_mono;
    const auto sfx_iron_gate     = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.0f, 380u, 7u).pcm_mono;
    const auto sfx_piton         = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 3.4f, 220u, 33u).pcm_mono;
    const auto sfx_cart_roll     = media::audio::synthesize_scrape(wk, 3.6f, 480u, 8u);
    const auto sfx_flare_hiss    = media::audio::synthesize_fire(wk, 1.4f, 520u, 34u);
    const auto sfx_blast         = media::audio::synthesize_waveguide(wk, 8.5f, 680u, 35u);
    const auto sfx_shaft_moan    = media::audio::synthesize_waveguide(wk, 21.0f, 950u, 36u);
    const auto sfx_stalker_roar  = media::audio::synthesize_organic(wk, 11u, 620u, 37u);
    const auto sfx_cricket       = media::audio::synthesize_organic(wk, 5u, 320u, 38u);
    const auto sfx_bat_sonar     = media::audio::synthesize_organic(wk, 10u, 300u, 39u);

    if (!offscreen) {
        auto air_bed = media::audio::synthesize_nhpp_ambience(wk, media::audio::AmbienceFamily::Airflow, 9500u, 90u);
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.14f, 0.0f, 9000.0f, true);
    }

    runtime::LoopbackQaServer qa_srv;
    if (args.has("input-listen")) {
        const auto port = static_cast<std::uint16_t>(args.get_i64("input-listen", 19777));
        (void)qa_srv.start(port);
    }

    runtime::InfiniteWorldStreamer streamer(w.Omega.master_seed, static_cast<std::uint32_t>(args.get_i64("threads", 0)));
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
    float yaw = 0.0f, pitch = -0.05f;
    runtime::FpsControllerState fps_ctrl{};
    fps_ctrl.free_fly = false;
    bool paused = false;
    bool prefer_natural_voice = true;
    bool expanded_radar = false;
    bool crouch_latched = false;
    bool crawl_latched = false;
    bool sprint_latched = false;
    bool climb_latched = false;
    std::int64_t radar_slice_dy = 0;
    float hoist_sfx_cd = 0.0f;
    float surge_sfx_cd = 0.0f;
    const std::filesystem::path save_file_path = world_path.empty()
        ? (std::filesystem::current_path() / "quicksave.islwe")
        : std::filesystem::path(world_path);
    std::string caption = "WASD Move | E Interact | H/R Hammer/Mine | K/X Breadcrumb/Beacon | 1-3 Craft | V Voice | F5/F9 Save/Load";
    text::GlyphAtlas512 atlas;
    ChunkCoord3D prev_acoustics_chunk{999999, 999999, 999999};
    std::uint32_t step_cycle = 0u;
    std::uint32_t music_section = 0u;
    float music_timer_s = 0.0f;
    float drip_timer_s = 1.8f;
    float geology_timer_s = 7.5f;
    float waterfall_timer_s = 0.2f;
    float piezo_flash = 0.0f;
    std::uint32_t nhpp_rng = 0x9E3779B9u;
    auto next_nhpp_u01 = [&]() noexcept -> float {
        nhpp_rng ^= nhpp_rng << 13; nhpp_rng ^= nhpp_rng >> 17; nhpp_rng ^= nhpp_rng << 5;
        return static_cast<float>(nhpp_rng & 0xFFFFu) / 65535.0f;
    };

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
        auto& pres = w.Omega.rules.presentation;
        auto& bind = pres.bindings;
        if (in.keys_pressed[platform::Platform::kKeyEscape]) {
            if (in.mouse_captured) {
                plat.set_mouse_capture(false);
            } else {
                break;
            }
        }
        if (in.keys_pressed[bind.key_free_fly]) {
            fps_ctrl.free_fly = !fps_ctrl.free_fly;
            fps_ctrl.vy = 0.0f;
            caption = fps_ctrl.free_fly ? "[MODE] Free-Fly Spectator (E/Q vertical)" : "[MODE] Grounded First-Person Physics";
        }
        if (in.keys_pressed['M'] && !offscreen) {
            plat.set_mouse_capture(!in.mouse_captured);
        }
        if (in.keys_pressed[bind.key_lantern]) {
            fps_ctrl.lantern_lit = !fps_ctrl.lantern_lit;
            caption = fps_ctrl.lantern_lit
                ? "[GAS] Davy Safety Lantern ignited."
                : "[GAS] Lantern doused — sighted NPCs lose visual lock in darkness!";
        }
        // Accessibility Hotkeys (§19.3): F2 cycles UI Scale (1.0x..1.75x), F3 cycles Locale (en/ar/en-XA), F4 toggles Hold/Toggle stance!
        if (in.keys_pressed[platform::Platform::kKeyF2]) {
            const std::uint16_t next_q8 = (pres.ui_scale_q8 < 320u) ? 320u
                                        : ((pres.ui_scale_q8 < 384u) ? 384u
                                        : ((pres.ui_scale_q8 < 448u) ? 448u : 256u));
            pres.ui_scale_q8 = next_q8;
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            char ubuf[96];
            std::snprintf(ubuf, sizeof(ubuf), "[UI] Accessibility HUD scale set to %.2fx (F2)", static_cast<float>(next_q8) / 256.0f);
            caption = ubuf;
        }
        if (in.keys_pressed[platform::Platform::kKeyF3]) {
            pres.locale = (pres.locale == "en") ? "ar" : ((pres.locale == "ar") ? "en-XA" : "en");
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            caption = "[VOICE] Locale switched to " + pres.locale + " — " + std::string(text::localize_string(pres.locale, "ui.new_world"));
        }
        if (in.keys_pressed[0x73]) { // F4
            bind.toggle_crouch = !bind.toggle_crouch;
            bind.toggle_sprint = bind.toggle_crouch;
            bind.toggle_climb  = bind.toggle_crouch;
            crouch_latched = sprint_latched = climb_latched = false;
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            caption = bind.toggle_crouch
                ? "[MODE] Hold-to-Toggle Stance/Sprint/Climb ENABLED (Accessibility §19.3)"
                : "[MODE] Standard Hold Stance/Sprint/Climb restored";
        }

        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const float dt_s = std::clamp(static_cast<float>(now_us - prev_us) * 1e-6f, 0.001f, 0.05f);
        prev_us = now_us;

        const float look_dx = std::sin(yaw) * std::cos(pitch);
        const float look_dy = std::sin(pitch);
        const float look_dz = -std::cos(yaw) * std::cos(pitch);
        const float lp_cut = fps_ctrl.diving ? 650.0f : 16500.0f;

        qa_srv.poll([&](const JsonValue& cmd) -> JsonValue {
            JsonValue rep = JsonValue::object();
            rep["ok"] = true;
            const auto& obj = cmd.as_object();
            const std::string op = (obj.count("op") && obj.at("op").is_string()) ? obj.at("op").as_string() : "status";
            if (op == "move") {
                if (obj.count("dx")) lx += static_cast<float>(obj.at("dx").as_int()) * 0.001f;
                if (obj.count("dy")) ly += static_cast<float>(obj.at("dy").as_int()) * 0.001f;
                if (obj.count("dz")) lz += static_cast<float>(obj.at("dz").as_int()) * 0.001f;
            } else if (op == "look") {
                if (obj.count("dyaw_mrad")) yaw += static_cast<float>(obj.at("dyaw_mrad").as_int()) * 0.001f;
                if (obj.count("dpitch_mrad")) pitch = std::clamp(pitch + static_cast<float>(obj.at("dpitch_mrad").as_int()) * 0.001f, -1.42f, 1.42f);
            } else if (op == "stance") {
                const std::string st = (obj.count("mode") && obj.at("mode").is_string()) ? obj.at("mode").as_string() : "walk";
                fps_ctrl.crouching = (st == "crouch");
                fps_ctrl.crawling = (st == "crawl");
            } else if (op == "pause") {
                paused = !paused;
            } else if (op == "hammer_tap") {
                const auto hr = streamer.strike_survey_hammer(lx, ly, lz, look_dx, look_dy, look_dz, false, fps_ctrl);
                auto tap = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap,
                                                          hr.hollow_behind ? hr.wall_thickness_m : 3.6f, 260u);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.85f, 0.0f, lp_cut);
                mixer.trigger_echolocation_reflection(hr.echo_distance_m);
                caption = hr.report;
            } else if (op == "sluice" || op == "interact") {
                const auto ir = streamer.try_interact(lx, ly, lz, look_dx, look_dy, look_dz, &fps_ctrl);
                if (ir.triggered) caption = ir.prompt_or_status;
            } else if (op == "blaze") {
                (void)streamer.place_chalk_blaze(lx, ly, lz, look_dx, look_dy, look_dz, 0u);
                w.Dcal.chalk_blazes.push_back(world::ChalkBlaze{
                    StableId{frame_num + 1, 1}, streamer.origin_chunk(),
                    Vec3Mm{static_cast<std::int64_t>(lx * 1000.0f), static_cast<std::int64_t>(ly * 1000.0f), static_cast<std::int64_t>(lz * 1000.0f)},
                    "ARROW_N", w.Omega.now.ticks
                });
            }
            rep["cx"] = streamer.origin_chunk().x;
            rep["cy"] = streamer.origin_chunk().y;
            rep["cz"] = streamer.origin_chunk().z;
            rep["tick"] = w.Omega.now.ticks;
            rep["paused"] = paused;
            rep["hp"] = static_cast<std::int64_t>(fps_ctrl.health_hp);
            rep["entities"] = static_cast<std::int64_t>(streamer.active_entity_count());
            return rep;
        });

        runtime::LocalEnvironmentSample env{};
        if (!paused) {
            const float fx = std::sin(yaw), fz = -std::cos(yaw);
            const float rx = std::cos(yaw), rz = std::sin(yaw);
            float wish_x = 0.0f, wish_z = 0.0f, fly_y = 0.0f;
            if (in.keys[bind.key_forward]) { wish_x += fx; wish_z += fz; }
            if (in.keys[bind.key_back])    { wish_x -= fx; wish_z -= fz; }
            if (in.keys[bind.key_right])   { wish_x += rx; wish_z += rz; }
            if (in.keys[bind.key_left])    { wish_x -= rx; wish_z -= rz; }
            if (in.keys['Q']) { fly_y -= 1.0f; }

            // Gamepad left-stick locomotion + right-stick look with configurable radial deadzone (§17, §19.3)!
            const float dz_norm = std::clamp(static_cast<float>(bind.gamepad_deadzone_u16) / 65535.0f, 0.0f, 0.55f);
            if (in.pad_connected) {
                const float ls_mag = std::hypot(in.pad_lx, in.pad_ly);
                if (ls_mag > dz_norm) {
                    const float ls_scale = (ls_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
                    const float nx = (in.pad_lx / ls_mag) * ls_scale;
                    const float ny = (in.pad_ly / ls_mag) * ls_scale;
                    wish_x += fx * ny + rx * nx;
                    wish_z += fz * ny + rz * nx;
                }
            }

            float dyaw_frame = 0.0f, dpitch_frame = 0.0f;
            const float look_y_sign = bind.invert_look_y ? -1.0f : 1.0f;
            const float mouse_sens = 0.0032f * (static_cast<float>(bind.mouse_sensitivity_q8) / 256.0f);
            const float pad_sens   = 2.25f  * (static_cast<float>(bind.gamepad_look_sensitivity_q8) / 256.0f);
            if (in.keys[0x25]) dyaw_frame -= 1.8f * dt_s;
            if (in.keys[0x27]) dyaw_frame += 1.8f * dt_s;
            if (in.keys[0x26]) dpitch_frame += 1.4f * dt_s * look_y_sign;
            if (in.keys[0x28]) dpitch_frame -= 1.4f * dt_s * look_y_sign;
            if (in.rmb_down || in.mouse_captured) {
                dyaw_frame += in.raw_mouse_dx * mouse_sens;
                dpitch_frame -= in.raw_mouse_dy * mouse_sens * look_y_sign;
            }
            if (in.pad_connected) {
                const float rs_mag = std::hypot(in.pad_rx, in.pad_ry);
                if (rs_mag > dz_norm) {
                    const float rs_scale = (rs_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
                    dyaw_frame   += (in.pad_rx / rs_mag) * rs_scale * pad_sens * dt_s;
                    dpitch_frame += (in.pad_ry / rs_mag) * rs_scale * pad_sens * dt_s * look_y_sign;
                }
            }
            yaw += dyaw_frame;
            pitch = std::clamp(pitch + dpitch_frame, -1.42f, 1.42f);
            fps_ctrl.view_sway_x += (-std::clamp(dyaw_frame * 0.35f, -0.045f, 0.045f) - fps_ctrl.view_sway_x) * std::min(1.0f, dt_s * 12.0f);
            fps_ctrl.view_sway_y += (-std::clamp(dpitch_frame * 0.35f, -0.040f, 0.040f) - fps_ctrl.view_sway_y) * std::min(1.0f, dt_s * 12.0f);

            if (in.keys_pressed[platform::Platform::kKeyTab]) {
                expanded_radar = !expanded_radar;
            }
            if (in.keys_pressed[0xDB] || in.keys_pressed['[']) {
                radar_slice_dy = std::max<std::int64_t>(-2, radar_slice_dy - 1);
            }
            if (in.keys_pressed[0xDD] || in.keys_pressed[']']) {
                radar_slice_dy = std::min<std::int64_t>(2, radar_slice_dy + 1);
            }

            if (in.keys_pressed[bind.key_interact]) {
                if (fps_ctrl.free_fly) {
                    fly_y += 1.0f;
                } else {
                    const auto ir = streamer.try_interact(lx, ly, lz, look_dx, look_dy, look_dz, &fps_ctrl);
                    if (ir.triggered) {
                        caption = ir.prompt_or_status;
                        if (!ir.klatt_speech_text.empty()) {
                            auto tts = audio::synthesize_speech_48k(wk, ir.klatt_speech_text, ir.voice_pitch_hz,
                                                                    static_cast<std::uint32_t>(frame_num), prefer_natural_voice);
                            mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k), 0.94f, 0.0f, lp_cut);
                        } else if (ir.gate_toggled || ir.item_collected) {
                            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_iron_gate, 0.85f, 0.0f, lp_cut);
                        } else if (ir.water_changed) {
                            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_plunge, 0.85f, 0.0f, lp_cut);
                        } else if (ir.minecart_pushed) {
                            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_cart_roll, 0.85f, 0.0f, lp_cut);
                        }
                    }
                }
            }
            if (in.keys_pressed[bind.key_hammer] || (in.mouse_captured && in.lmb_pressed) || in.keys_pressed[bind.key_excavate]) {
                const bool excavate = in.keys_pressed[bind.key_excavate];
                const auto hr = streamer.strike_survey_hammer(lx, ly, lz, look_dx, look_dy, look_dz, excavate, fps_ctrl);
                if (excavate) {
                    simulation::RecordedCommand cmd{};
                    cmd.at_tick = w.Omega.now;
                    cmd.command_type = "excavate";
                    cmd.chunk = streamer.origin_chunk();
                    cmd.arg0 = static_cast<std::int64_t>(std::llround((lx + look_dx * 1.6f) * 1000.0f));
                    cmd.arg1 = static_cast<std::int64_t>(std::llround((ly + look_dy * 1.6f) * 1000.0f));
                    cmd.arg2 = static_cast<std::int64_t>(std::llround((lz + look_dz * 1.6f) * 1000.0f));
                    cmd.arg3 = 650;
                    simulation::apply_recorded_command(w, cmd);
                    if (recording_replay) replay_rec.commands.push_back(std::move(cmd));
                }
                caption = hr.report;
                if (hr.triggered_collapse) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_blast, 0.95f, 0.0f, 3800.0f);
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.92f, 0.0f, lp_cut);
                } else if (hr.hit_enemy) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.90f, 0.0f, lp_cut);
                    if (hr.defeated_enemy) mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_stalker_roar, 0.72f, 0.0f, lp_cut);
                } else if (hr.hit_prop) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_iron_gate, 0.78f, 0.0f, lp_cut);
                } else if (hr.hit_crystal) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.85f, 0.0f, lp_cut);
                } else {
                    auto tap = media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap,
                                                              hr.hollow_behind ? hr.wall_thickness_m : 3.6f, 260u, static_cast<std::uint32_t>(frame_num & 63u));
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.88f, 0.0f, lp_cut);
                    mixer.trigger_echolocation_reflection(hr.echo_distance_m);
                }
            }
            if (in.keys_pressed[bind.key_flare]) {
                if (fps_ctrl.flare_count > 0u || fps_ctrl.free_fly) {
                    if (!fps_ctrl.free_fly) --fps_ctrl.flare_count;
                    streamer.throw_flare_or_stone(lx, ly, lz, look_dx, look_dy, look_dz, true);
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_flare_hiss, 0.72f, 0.0f, lp_cut);
                    caption = "[ECHO] Threw magnesium flare — illuminates shafts & dazzles rock-lurkers!";
                } else {
                    streamer.throw_flare_or_stone(lx, ly, lz, look_dx, look_dy, look_dz, false);
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_stone[0], 0.55f, 0.0f, lp_cut);
                    caption = "[ECHO] Out of flares (Press 3 to forge from Ore) — threw acoustic echo stone!";
                }
            }
            if (in.keys_pressed[bind.key_blaze]) {
                if (streamer.place_chalk_blaze(lx, ly, lz, look_dx, look_dy, look_dz, 0u)) {
                    simulation::RecordedCommand cmd{};
                    cmd.at_tick = w.Omega.now;
                    cmd.command_type = "blaze";
                    cmd.chunk = streamer.origin_chunk();
                    cmd.arg0 = static_cast<std::int64_t>(lx * 1000.0f);
                    cmd.arg1 = static_cast<std::int64_t>(ly * 1000.0f);
                    cmd.arg2 = static_cast<std::int64_t>(lz * 1000.0f);
                    cmd.tag = "ARROW_N";
                    simulation::apply_recorded_command(w, cmd);
                    if (recording_replay) replay_rec.commands.push_back(std::move(cmd));
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_stone[0], 0.45f, 0.0f, lp_cut);
                    caption = "[SURVEY] Marked rock wall with luminous mineral chalk blaze.";
                }
            }
            if (in.keys_pressed[bind.key_piton]) {
                if (fps_ctrl.piton_count > 0u || fps_ctrl.free_fly) {
                    if (streamer.anchor_guideline_piton(lx, ly, lz, look_dx, look_dy, look_dz)) {
                        if (!fps_ctrl.free_fly) --fps_ctrl.piton_count;
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.78f, 0.0f, lp_cut);
                        caption = "[GUIDELINE] Anchored steel piton & paid out taut 3D guideline cord!";
                    }
                } else {
                    caption = "[PITON] No steel pitons remaining — press [3] to field-forge from mined Sulfide Ore!";
                }
            }
            // Diegetic Mass-Balanced Field Crafting & Survival Kit (Keys 1, 2, 3 — §10.3)!
            if (in.keys_pressed['1'] && !fps_ctrl.is_dead) {
                if (fps_ctrl.collected_flora > 0u && fps_ctrl.health_hp < fps_ctrl.max_health_hp) {
                    --fps_ctrl.collected_flora;
                    fps_ctrl.health_hp = std::min(fps_ctrl.max_health_hp, fps_ctrl.health_hp + 35.0f);
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_mycelium, 0.70f, 0.0f, lp_cut);
                    caption = "[CRAFT 1] Applied Fungal-Sulfur Antiseptic Poultice (+35 HP restored)!";
                } else {
                    caption = (fps_ctrl.collected_flora == 0u)
                        ? "[CRAFT 1] Need harvested Bioluminescent Flora (Press E on mushrooms) for Poultice!"
                        : "[CRAFT 1] Health is already at 100%.";
                }
            }
            if (in.keys_pressed['2'] && !fps_ctrl.is_dead) {
                if (fps_ctrl.collected_flora > 0u) {
                    --fps_ctrl.collected_flora;
                    fps_ctrl.lamp_oil = std::min(100.0f, fps_ctrl.lamp_oil + 55.0f);
                    fps_ctrl.lantern_lit = true;
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_flare_hiss, 0.55f, 0.0f, lp_cut);
                    caption = "[CRAFT 2] Pressed Fungal-Lipid Lamp Oil (+55% Oil, Davy Safety Lamp relit)!";
                } else {
                    caption = "[CRAFT 2] Need harvested Bioluminescent Flora (Press E on mushrooms) to press Lamp Oil!";
                }
            }
            if (in.keys_pressed['3'] && !fps_ctrl.is_dead) {
                if (fps_ctrl.collected_ore > 0u) {
                    --fps_ctrl.collected_ore;
                    fps_ctrl.piton_count += 2u;
                    fps_ctrl.flare_count += 2u;
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.82f, 0.0f, lp_cut);
                    caption = "[CRAFT 3] Field-forged +2 Climbing Pitons & +2 Magnesium Flares from Sulfide Ore!";
                } else {
                    caption = "[CRAFT 3] Need mined Sulfide Ore (Press R on ore veins or E on cobbles) to forge Pitons/Flares!";
                }
            }
            if (in.keys_pressed['4'] && !fps_ctrl.is_dead) {
                if (fps_ctrl.piton_count > 0u || fps_ctrl.free_fly) {
                    std::string sh_msg;
                    if (streamer.erect_timber_shoring(lx, ly, lz, look_dx, look_dz, &sh_msg)) {
                        if (!fps_ctrl.free_fly) --fps_ctrl.piton_count;
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_wood, 0.88f, 0.0f, lp_cut);
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.65f, 0.0f, lp_cut);
                    }
                    caption = sh_msg;
                } else {
                    caption = "[CRAFT 4] Need 1 Iron Piton/Pin (Press 3 to forge from Ore) to brace a Timber Shoring Post!";
                }
            }
            // Transactional V2 .islwe Quick-Save (F5 = 0x74) & Quick-Load (F9 = 0x78) (§12)!
            if (in.keys_pressed[0x74]) {
                const ChunkCoord3D oc = streamer.origin_chunk();
                world::EntityRecord* p_ent = nullptr;
                for (auto& ent : w.E.entities) {
                    if (ent.kind == world::EntityKind::Player) { p_ent = &ent; break; }
                }
                if (!p_ent) {
                    w.E.entities.push_back(world::EntityRecord{StableId{1, 1}, world::EntityKind::Player, "player"});
                    p_ent = &w.E.entities.back();
                }
                p_ent->pos = QuantizedWorldPoint{
                    oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx * 1000.0)),
                    oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(ly * 1000.0)),
                    oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz * 1000.0))
                };
                p_ent->health_hp = static_cast<std::int32_t>(std::llround(fps_ctrl.health_hp));
                p_ent->lantern_lit = fps_ctrl.lantern_lit;
                auto sc = std::filesystem::exists(save_file_path)
                    ? persistence::SaveContainer::open_existing(save_file_path)
                    : persistence::SaveContainer::create_new(save_file_path, w.Omega.world_id, w.Omega.master_seed);
                if (sc && sc->save_world_snapshot(w, true)) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_crystal_chime, 0.82f, 0.0f, lp_cut);
                    caption = "[QUICKSAVE F5] Transactional V2 128B-Superblock snapshot saved to " + save_file_path.filename().string() + "!";
                }
            }
            if (in.keys_pressed[0x78] && std::filesystem::exists(save_file_path)) {
                auto sc = persistence::SaveContainer::open_existing(save_file_path);
                if (sc) {
                    auto loaded = sc->load_world_snapshot();
                    if (loaded) {
                        w = std::move(*loaded);
                        for (const auto& ent : w.E.entities) {
                            if (ent.kind == world::EntityKind::Player) {
                                const std::int64_t tcx = floor_div(ent.pos.x_mm, kChunkExtentMm);
                                const std::int64_t tcy = floor_div(ent.pos.y_mm, kChunkExtentMm);
                                const std::int64_t tcz = floor_div(ent.pos.z_mm, kChunkExtentMm);
                                streamer.teleport_to_chunk(tcx, tcy, tcz, lx, ly, lz, true);
                                lx = static_cast<float>(floor_mod(ent.pos.x_mm, kChunkExtentMm)) * 0.001f;
                                ly = static_cast<float>(floor_mod(ent.pos.y_mm, kChunkExtentMm)) * 0.001f;
                                lz = static_cast<float>(floor_mod(ent.pos.z_mm, kChunkExtentMm)) * 0.001f;
                                fps_ctrl.health_hp = std::clamp<float>(static_cast<float>(ent.health_hp), 10.0f, 100.0f);
                                fps_ctrl.lantern_lit = ent.lantern_lit;
                                break;
                            }
                        }
                        fps_ctrl.is_dead = false;
                        fps_ctrl.vx = fps_ctrl.vy = fps_ctrl.vz = 0.0f;
                        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_crystal_chime, 0.88f, 0.0f, lp_cut);
                        caption = "[QUICKLOAD F9] Restored verified V2 snapshot from " + save_file_path.filename().string() + "!";
                    }
                }
            }
            if (in.keys_pressed[bind.key_transit]) {
                caption = streamer.inspect_survey_transit(lx, ly, lz, yaw, pitch);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_piton, 0.35f, 0.0f, lp_cut);
            }
            if (in.keys_pressed[bind.key_breadcrumb] && !fps_ctrl.is_dead) {
                const auto bc = streamer.place_checkpoint_breadcrumb(lx, ly, lz, fps_ctrl, yaw);
                caption = bc.message;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.78f, 0.0f, lp_cut);
            }
            if (in.keys_pressed[bind.key_beacon] && !fps_ctrl.is_dead) {
                const auto bs = streamer.toggle_breadcrumb_beacon(lx, ly, lz, fps_ctrl, yaw);
                caption = bs.message;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_crystal_chime, 0.85f, 0.0f, lp_cut);
            }
            if (in.keys_pressed[bind.key_voice]) {
                if (in.keys[bind.key_sprint]) {
                    prefer_natural_voice = !prefer_natural_voice;
                }
                const char* msg = prefer_natural_voice
                    ? "Safety lamp is steady, and the cavern air is clear and breathable."
                    : "Diagnostic Klatt formant synthesizer active. Subterranean air is breathable.";
                auto tts = audio::synthesize_speech_48k(wk, msg, 120, static_cast<std::uint32_t>(frame_num), prefer_natural_voice);
                mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k), 0.94f, 0.0f, lp_cut);
                caption = std::string("[VOICE] [") + tts.backend_tag + "] " + tts.subtitle_text;
            }
            if (fps_ctrl.is_dead && in.keys_pressed[bind.key_jump]) {
                streamer.respawn_player(lx, ly, lz, fps_ctrl, true);
            }

            // Evaluate Hold-vs-Toggle stance, sprint & climb latches (§19.3)!
            if (bind.toggle_crouch && in.keys_pressed[bind.key_crouch]) crouch_latched = !crouch_latched;
            if (bind.toggle_crawl  && in.keys_pressed[bind.key_crawl])  crawl_latched  = !crawl_latched;
            if (bind.toggle_sprint && in.keys_pressed[bind.key_sprint]) sprint_latched = !sprint_latched;
            if (bind.toggle_climb  && in.keys_pressed[bind.key_jump])   climb_latched  = !climb_latched;

            const bool eff_sprint_in = bind.toggle_sprint ? sprint_latched : in.keys[bind.key_sprint];
            const bool eff_crouch_in = bind.toggle_crouch ? crouch_latched : in.keys[bind.key_crouch];
            const bool eff_crawl_in  = bind.toggle_crawl  ? crawl_latched  : in.keys[bind.key_crawl];
            const bool eff_jump_in   = in.keys[bind.key_jump] || (bind.toggle_climb && climb_latched);

            streamer.step_fps_controller(lx, ly, lz, fps_ctrl,
                                         wish_x, wish_z, fly_y,
                                         eff_sprint_in,
                                         eff_jump_in,
                                         eff_crouch_in,
                                         eff_crawl_in,
                                         dt_s, pitch, yaw);

            float proj_imp = 0.0f;
            bool proj_splash = false;
            runtime::LivingWorldAudioEvents ev{};
            streamer.step_living_entities(lx, ly, lz, fps_ctrl, dt_s, &proj_imp, &proj_splash, &ev, yaw);
            env = streamer.sample_local_environment(lx, ly, lz, fps_ctrl, yaw);
            if (env.o2_pct < 11.8f) {
                streamer.apply_player_damage(fps_ctrl, 8.5f * dt_s, "Chokedamp CO2 asphyxiation");
            }
            if (fps_ctrl.just_died_this_frame) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_hard_impact, 0.95f, 0.0f, 950.0f);
                caption = "[FALLEN!] " + fps_ctrl.last_death_cause + " — Respawning at Checkpoint!";
            } else if (fps_ctrl.just_respawned_this_frame) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_crystal_chime, 0.88f, 0.0f, lp_cut);
                caption = streamer.has_checkpoint_breadcrumb()
                    ? "[RESPAWNED] Restored to 100% Health at your Checkpoint Breadcrumb!"
                    : "[RESPAWNED] Restored to 100% Health at Sanctum Checkpoint (0,0,0)!";
            }
            const float flicker_cap = std::clamp(static_cast<float>(pres.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
            if (env.lamp_choked && fps_ctrl.lantern_lit) {
                fps_ctrl.lantern_lit = false;
                caption = "[GAS] CHOKEDAMP! O2 below 12.5% in floor sump — Davy Safety Lamp extinguished!";
            }
            if (ev.firedamp_deflagration) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_blast, 1.0f, 0.0f, 6500.0f);
                piezo_flash = flicker_cap; // Photophobia-safe <= 8% luminance modulation (§19.3)!
                caption = "[GAS] FIREDAMP DEFLAGRATION! Open flare ignited ceiling CH4 pocket!";
            } else {
                piezo_flash = std::min(flicker_cap, std::max(0.0f, piezo_flash - dt_s * 1.8f));
            }
            if (ev.player_attacked) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_stalker_roar, 0.95f, ev.predator_az_rad, lp_cut);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.85f, ev.predator_az_rad, lp_cut);
                char abuf[128];
                std::snprintf(abuf, sizeof(abuf), "[AMBUSH!] Subterranean predator struck you (-%.0f HP)! Swing Hammer (H/LMB)!", ev.attack_damage);
                caption = abuf;
            } else if (ev.predator_shriek) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_stalker_roar, 0.78f, ev.predator_az_rad, lp_cut);
                caption = "[PREDATOR!] Blind Echo Stalker heard your noise — crouch (C) or ready hammer!";
            } else if (!ev.predator_mimic_speech.empty() && !offscreen) {
                auto mimic = audio::synthesize_speech_48k(wk, ev.predator_mimic_speech, 94,
                                                          static_cast<std::uint32_t>(frame_num), prefer_natural_voice);
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Sfx, std::move(mimic.pcm_mono_48k), 0.46f, ev.predator_az_rad, 2200.0f);
            }
            if (ev.trap_triggered) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx_piton, 0.92f, 0.0f, lp_cut);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_hard_impact, 0.78f, 0.0f, lp_cut);
                caption = "[TRAP!] Stepped on protruding 35 mm pressure plate (-20 HP)! Crouch (C) or press [E] to wedge!";
            }
            hoist_sfx_cd = std::max(0.0f, hoist_sfx_cd - dt_s);
            if (ev.hoist_moving && hoist_sfx_cd <= 0.0f) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx_cart_roll, 0.38f, 0.0f, lp_cut);
                hoist_sfx_cd = 0.55f;
            }
            surge_sfx_cd = std::max(0.0f, surge_sfx_cd - dt_s);
            if (ev.water_surge_active && surge_sfx_cd <= 0.0f) {
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx_wade_slosh, 0.40f, 0.0f, lp_cut);
                surge_sfx_cd = 0.45f;
            }
            if (ev.fauna_call && !offscreen) {
                const auto& fclip = (ev.fauna_species_idx == 10u) ? sfx_bat_sonar : sfx_cricket;
                mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, fclip, 0.26f, ev.fauna_az_rad, lp_cut);
            }
            if (ev.stepped_mycelium) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_mycelium, 0.55f, 0.0f, lp_cut);
                caption = "[ROCK-STRESS] Stepped on conductive rhizomorph web — seismic pulse sent 20 m!";
            }
            if (ev.prop_impact_mps > 2.2f) {
                const float g_pr = std::clamp(ev.prop_impact_mps * 0.11f, 0.22f, 0.85f);
                const auto& pclip = (ev.prop_impact_mat == 3u) ? sfx_iron_gate
                                  : ((ev.prop_impact_mat == 2u) ? sfx_step_wood : sfx_step_stone[step_cycle++ & 3u]);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, pclip, g_pr, 0.0f, lp_cut);
            }

            if (proj_splash) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_wade_slosh, 0.65f, 0.0f, lp_cut);
            } else if (proj_imp > 1.8f) {
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_step_stone[step_cycle++ & 3u], std::clamp(proj_imp * 0.06f, 0.2f, 0.75f), 0.15f, lp_cut);
            }

            if (fps_ctrl.entered_water_this_frame) {
                const float g = std::clamp(fps_ctrl.water_entry_speed_mps * 0.07f, 0.35f, 1.0f);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx_plunge, g, 0.0f, 1800.0f);
                char wbuf[128];
                std::snprintf(wbuf, sizeof(wbuf), "[SURGE] Entered water at %.1f m/s — quadratic drag cushioning!", fps_ctrl.water_entry_speed_mps);
                caption = wbuf;
            }
            if (fps_ctrl.landed_this_frame && fps_ctrl.impact_speed_mps > 3.2f) {
                const float gain = std::clamp(fps_ctrl.impact_speed_mps * 0.075f, 0.28f, 1.0f);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx,
                                (fps_ctrl.impact_speed_mps > 8.5f) ? sfx_hard_impact : sfx_step_stone[step_cycle++ & 3u], gain, 0.0f, lp_cut);
                if (fps_ctrl.impact_speed_mps > 8.5f) {
                    char ibuf[128];
                    std::snprintf(ibuf, sizeof(ibuf), "[IMPACT] %.1f m/s (%.0f J) hard landing! HP: %.0f%%",
                                  fps_ctrl.impact_speed_mps, fps_ctrl.impact_energy_joules, fps_ctrl.health_hp);
                    caption = ibuf;
                }
            } else if (fps_ctrl.footstep_this_frame) {
                if (fps_ctrl.footstep_wading) {
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx_wade_slosh, 0.42f, 0.0f, lp_cut);
                } else {
                    const auto& clip = (fps_ctrl.footstep_mat_id == 2u) ? sfx_step_wood
                                     : ((fps_ctrl.footstep_mat_id == 3u) ? sfx_step_iron
                                     : ((fps_ctrl.footstep_mat_id == 6u) ? sfx_step_mycelium
                                     : sfx_step_stone[step_cycle++ & 3u]));
                    mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, clip, fps_ctrl.crouching ? 0.14f : 0.34f, 0.0f, lp_cut);
                }
            }

            // Non-Repetitive NHPP Stochastic Cave Soundscape + Evolving Cultural Music Streamer!
            if (!offscreen) {
                drip_timer_s -= dt_s;
                if (drip_timer_s <= 0.0f) {
                    const float az = (next_nhpp_u01() * 2.0f - 1.0f) * 2.8f;
                    const std::size_t di = static_cast<std::size_t>(nhpp_rng & 3u);
                    mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx_drips[di], 0.18f + 0.16f * next_nhpp_u01(), az, lp_cut);
                    drip_timer_s = 1.4f + next_nhpp_u01() * 4.2f;
                }
                geology_timer_s -= dt_s;
                if (geology_timer_s <= 0.0f) {
                    const float az = (next_nhpp_u01() * 2.0f - 1.0f) * 2.9f;
                    const bool shaft_event = (next_nhpp_u01() > 0.55f);
                    mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                                    shaft_event ? sfx_shaft_moan : sfx_rock_pop, 0.16f, az, 4800.0f);
                    geology_timer_s = (env.safety_factor < 1.35f ? 3.5f : 8.5f) + next_nhpp_u01() * 9.0f;
                }
                if (env.near_waterfall) {
                    waterfall_timer_s -= dt_s;
                    if (waterfall_timer_s <= 0.0f) {
                        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx_plunge, 0.24f, env.waterfall_az_rad, 5500.0f);
                        waterfall_timer_s = 0.48f;
                    }
                }
                music_timer_s -= dt_s;
                if (music_timer_s <= 0.0f) {
                    const auto cur_p = streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y, streamer.origin_chunk().z);
                    const auto cult = (cur_p->archetype == runtime::ChunkArchetype::AncientDungeon) ? media::audio::MusicCulture::PluckedChamber
                                    : ((cur_p->archetype == runtime::ChunkArchetype::DelverMine ||
                                        cur_p->archetype == runtime::ChunkArchetype::SubterraneanSettlement)
                                       ? media::audio::MusicCulture::Delver
                                       : media::audio::MusicCulture::Deepfolk);
                    const auto danger_i = static_cast<std::int32_t>(env.nearest_danger_q16);
                    auto phr = media::audio::compose_cultural_music(wk, cult, w.Omega.now,
                                                                    music_section++, 24000 + danger_i / 2, danger_i, 7600u);
                    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, std::move(phr.pcm_stereo), 0.34f, false);
                    music_timer_s = 7.4f;
                }
            }

            if (recording_replay) {
                const ChunkCoord3D oc = streamer.origin_chunk();
                simulation::RecordedCommand ps_cmd{};
                ps_cmd.at_tick = w.Omega.now;
                ps_cmd.command_type = "player_state";
                ps_cmd.chunk = oc;
                ps_cmd.arg0 = oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx * 1000.0));
                ps_cmd.arg1 = oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(ly * 1000.0));
                ps_cmd.arg2 = oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz * 1000.0));
                const std::int64_t hp_i = std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(fps_ctrl.health_hp)), 0LL, 100LL);
                ps_cmd.arg3 = (fps_ctrl.lantern_lit ? (1LL << 8) : 0LL) | (hp_i << 16);
                simulation::apply_recorded_command(w, ps_cmd);
                replay_rec.commands.push_back(std::move(ps_cmd));
            }
            simulation::step_world_tick(w, 50);
            streamer.update_player(lx, ly, lz, fps_ctrl.vx, fps_ctrl.vy, fps_ctrl.vz, offscreen);
            if (streamer.origin_chunk() != prev_acoustics_chunk) {
                prev_acoustics_chunk = streamer.origin_chunk();
                const auto acp = streamer.ensure_plan(prev_acoustics_chunk.x, prev_acoustics_chunk.y, prev_acoustics_chunk.z);
                mixer.configure_cavern_acoustics(acp->chamber_volume_m3, acp->chamber_surface_m2, acp->rock_absorption);
            }
        }

        audio_dev.pump();

        const float time_s = static_cast<float>(now_us - t0_us) * 1e-6f;
        const auto cur_plan = streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y, streamer.origin_chunk().z);

        // First-party shipping HUD with 1.0x..1.75x UI scaling & non-color-solely diegetic glyphs (§15.3, §19.3)
        render::HudCanvas hud(ropts.width, ropts.height, &atlas);
        const float ui_sc = std::clamp(static_cast<float>(pres.ui_scale_q8) / 256.0f, 1.0f, 1.75f);
        const float max_hud_w = std::max(320.0f, static_cast<float>(ropts.width) - 24.0f);
        const auto lamp = !w.Hcal.chambers.empty() ? simulation::evaluate_safety_lamp(w.Hcal.chambers[0], 1) : simulation::SafetyLampReading{};
        // Non-color-solely safety-lamp shape/state readout (§19.3):
        const char* lamp_badge = (!fps_ctrl.lantern_lit || lamp.flame_extinguished || env.lamp_choked) ? "LAMP:OUT[X]"
                               : (lamp.explosive_envelope ? "LAMP:LEL[!!]"
                               : ((lamp.methane_halo_q16 > 0 || env.ch4_halo > 0.18f) ? "LAMP:HALO[^]"
                               : (lamp.flame_dim_red ? "LAMP:LOW-O2[v]" : "LAMP:OK[*]")));
        const std::int64_t depth_m = -static_cast<std::int64_t>(streamer.origin_chunk().y * 32.768f + ly);
        const char* stance_str = fps_ctrl.free_fly ? "FLY"
                               : (fps_ctrl.diving ? "DIVE"
                               : (fps_ctrl.swimming ? "SWIM"
                               : (fps_ctrl.climbing ? "CLIMB"
                               : (fps_ctrl.crawling ? "CRAWL"
                               : (fps_ctrl.crouching ? "CROUCH"
                               : (fps_ctrl.grounded ? "WALK" : "FALL"))))));
        char top_bar[320];
        std::snprintf(top_bar, sizeof(top_bar),
                      "CHUNK (%lld,%lld,%lld) | %lldM | %s | %s | HP %.0f%% | O2 %.0fs | %s | CH4 %d.%d%%",
                      static_cast<long long>(streamer.origin_chunk().x),
                      static_cast<long long>(streamer.origin_chunk().y),
                      static_cast<long long>(streamer.origin_chunk().z),
                      static_cast<long long>(depth_m),
                      runtime::chunk_archetype_name(cur_plan->archetype),
                      stance_str,
                      fps_ctrl.health_hp, fps_ctrl.breath_o2_s,
                      lamp_badge,
                      lamp.ch4_permille / 10, lamp.ch4_permille % 10);

        const float top_h = 34.0f * ui_sc;
        const float top_w = std::min(max_hud_w, 1090.0f * ui_sc);
        hud.add_rect(12.0f, 12.0f, top_w, top_h, 0.04f, 0.06f, 0.10f, 0.80f);
        hud.add_rect_outline(12.0f, 12.0f, top_w, top_h, 1.0f, 0.34f, 0.56f, 0.74f, 0.85f);
        hud.add_text(22.0f, 12.0f + 8.0f * ui_sc, 1.12f * ui_sc, top_bar, 0.94f, 0.97f, 1.0f, 1.0f);

        // Live Survival Health Bar + Checkpoint Breadcrumb / Beacon Status Strip
        const float row2_y = 18.0f + top_h;
        const float row2_h = 20.0f * ui_sc;
        const float hp_w = 240.0f * ui_sc;
        const float hp_frac = std::clamp(fps_ctrl.health_hp / std::max(1.0f, fps_ctrl.max_health_hp), 0.0f, 1.0f);
        hud.add_rect(12.0f, row2_y, hp_w, row2_h, 0.06f, 0.05f, 0.07f, 0.84f);
        const float h_r = (hp_frac < 0.5f) ? 0.95f : (0.95f - (hp_frac - 0.5f) * 1.4f);
        const float h_g = (hp_frac > 0.5f) ? 0.86f : (hp_frac * 1.6f);
        hud.add_rect(14.0f, row2_y + 2.0f, (hp_w - 4.0f) * hp_frac, row2_h - 4.0f, h_r, h_g, 0.28f, 0.92f);
        hud.add_rect_outline(12.0f, row2_y, hp_w, row2_h, 1.0f, 0.75f, 0.78f, 0.82f, 0.85f);

        char bc_bar[160];
        if (streamer.is_breadcrumb_beacon_active()) {
            std::snprintf(bc_bar, sizeof(bc_bar), "BEACON ON [X]: %.1fm TO BREADCRUMB", streamer.active_beacon_distance_m());
        } else if (streamer.has_checkpoint_breadcrumb()) {
            std::snprintf(bc_bar, sizeof(bc_bar), "BREADCRUMB SET [K] | PRESS [X] FOR BEACON");
        } else {
            std::snprintf(bc_bar, sizeof(bc_bar), "PRESS [K] LEAVE BREADCRUMB | [X] BEACON");
        }
        const float bc_x = 20.0f + hp_w;
        const float bc_w = std::min(410.0f * ui_sc, std::max(120.0f, max_hud_w - bc_x));
        hud.add_rect(bc_x, row2_y, bc_w, row2_h, 0.03f, 0.07f, 0.10f, 0.82f);
        hud.add_rect_outline(bc_x, row2_y, bc_w, row2_h, 1.0f, 0.30f, 0.88f, 0.76f, 0.85f);
        hud.add_text(bc_x + 8.0f, row2_y + 4.0f * ui_sc, 0.94f * ui_sc, bc_bar, 0.78f, 0.98f, 0.92f, 1.0f);

        // Diegetic Lamp-Oil, Stamina, Roof-SF & Field-Crafting Kit Strip (+ Localized Banner when non-English!)
        const float row3_y = row2_y + row2_h + 4.0f;
        char kit_bar[240];
        std::snprintf(kit_bar, sizeof(kit_bar),
                      "OIL %.0f%% | STAM %.0f%% | %.1fC%s | SF %.2f | FLORA %u ORE %u PITON %u FLARE %u | [1-4]Craft/Shore",
                      fps_ctrl.lamp_oil, fps_ctrl.stamina,
                      fps_ctrl.body_temp_c, (fps_ctrl.wetness > 25.0f ? "[WET]" : ""),
                      env.safety_factor,
                      fps_ctrl.collected_flora, fps_ctrl.collected_ore, fps_ctrl.piton_count, fps_ctrl.flare_count);
        const float kit_w = std::min(max_hud_w, 820.0f * ui_sc);
        hud.add_rect(12.0f, row3_y, kit_w, row2_h, 0.04f, 0.06f, 0.09f, 0.80f);
        hud.add_rect_outline(12.0f, row3_y, kit_w, row2_h, 1.0f, 0.56f, 0.52f, 0.34f, 0.78f);
        hud.add_text(20.0f, row3_y + 4.0f * ui_sc, 0.90f * ui_sc, kit_bar, 0.92f, 0.88f, 0.74f, 1.0f);
        if (pres.locale != "en") {
            const float loc_y = row3_y + row2_h + 4.0f;
            hud.add_rect(12.0f, loc_y, 320.0f * ui_sc, row2_h, 0.05f, 0.07f, 0.11f, 0.84f);
            hud.add_text(20.0f, loc_y + 3.0f * ui_sc, 1.05f * ui_sc,
                         text::localize_string(pres.locale, "ui.new_world"), 0.98f, 0.88f, 0.54f, 1.0f);
        }

        // Top-Right Multi-Slice Subterranean Survey Radar & Magnetic/Gyro Compass ([ / ] slice, Tab expand) (§15.3, §18.1)
        {
            const int rad_r = expanded_radar ? 3 : 2;
            const int side = 2 * rad_r + 1;
            const float cell_px = expanded_radar ? 26.0f : 22.0f;
            const float map_w = static_cast<float>(side) * cell_px + 16.0f;
            const float map_h = static_cast<float>(side) * cell_px + 42.0f;
            const float mx0 = static_cast<float>(ropts.width) - map_w - 14.0f;
            const float my0 = 12.0f;
            hud.add_rect(mx0, my0, map_w, map_h, 0.03f, 0.05f, 0.08f, 0.84f);
            hud.add_rect_outline(mx0, my0, map_w, map_h, 1.2f, 0.34f, 0.62f, 0.78f, 0.88f);

            float gyro_deg = std::fmod(yaw * (180.0f / 3.14159265f), 360.0f);
            if (gyro_deg < 0.0f) gyro_deg += 360.0f;
            float mag_deg = std::fmod(gyro_deg + env.compass_dev_deg + 360.0f, 360.0f);
            char rhead[80];
            std::snprintf(rhead, sizeof(rhead), "RADAR dY=%+lld | MAG %.0f",
                          static_cast<long long>(radar_slice_dy), mag_deg);
            hud.add_text(mx0 + 6.0f, my0 + 6.0f, 0.84f, rhead, 0.76f, 0.94f, 1.0f, 1.0f);

            const auto snap = streamer.map_snapshot(rad_r, radar_slice_dy);
            for (std::size_t idx_m = 0; idx_m < snap.size(); ++idx_m) {
                const int gx_i = static_cast<int>(idx_m) % side;
                const int gz_i = static_cast<int>(idx_m) / side;
                const auto& ce = snap[idx_m];
                const float tx = mx0 + 8.0f + static_cast<float>(gx_i) * cell_px;
                const float ty = my0 + 22.0f + static_cast<float>(gz_i) * cell_px;
                float cr = 0.16f, cg = 0.20f, cb = 0.24f;
                if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) { cr = 0.48f; cg = 0.42f; cb = 0.20f; }
                else if (ce.archetype == runtime::ChunkArchetype::AncientDungeon) { cr = 0.42f; cg = 0.36f; cb = 0.24f; }
                else if (ce.archetype == runtime::ChunkArchetype::DelverMine) { cr = 0.38f; cg = 0.28f; cb = 0.18f; }
                else if (ce.has_water) { cr = 0.12f; cg = 0.38f; cb = 0.48f; }
                else if (ce.archetype == runtime::ChunkArchetype::CrystalRift || ce.archetype == runtime::ChunkArchetype::SeleniteGeode) { cr = 0.24f; cg = 0.34f; cb = 0.52f; }
                hud.add_rect(tx + 1.0f, ty + 1.0f, cell_px - 2.0f, cell_px - 2.0f, cr, cg, cb, ce.resident ? 0.92f : 0.45f);
                if (ce.portal_n) hud.add_rect(tx + cell_px * 0.42f, ty, cell_px * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f, 0.9f);
                if (ce.portal_s) hud.add_rect(tx + cell_px * 0.42f, ty + cell_px - 3.0f, cell_px * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f, 0.9f);
                if (ce.portal_w) hud.add_rect(tx, ty + cell_px * 0.42f, 3.0f, cell_px * 0.16f, 0.75f, 0.90f, 0.95f, 0.9f);
                if (ce.portal_e) hud.add_rect(tx + cell_px - 3.0f, ty + cell_px * 0.42f, 3.0f, cell_px * 0.16f, 0.75f, 0.90f, 0.95f, 0.9f);
                // Non-color-solely geometric shape icons (§19.3): '-' bar for shaft down, '+' cross for shaft up, outline keep for Settlement, '!' bar for gas!
                if (ce.portal_down) {
                    hud.add_rect(tx + 2.0f, ty + 4.0f, 6.0f, 2.0f, 0.98f, 0.58f, 0.24f, 0.98f);
                }
                if (ce.portal_up) {
                    hud.add_rect(tx + cell_px - 8.0f, ty + 4.0f, 6.0f, 2.0f, 0.38f, 0.98f, 0.72f, 0.98f);
                    hud.add_rect(tx + cell_px - 6.0f, ty + 2.0f, 2.0f, 6.0f, 0.38f, 0.98f, 0.72f, 0.98f);
                }
                if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                    hud.add_rect_outline(tx + cell_px * 0.26f, ty + cell_px * 0.26f, cell_px * 0.48f, cell_px * 0.48f, 1.2f, 1.0f, 0.88f, 0.42f, 0.95f);
                }
                if (ce.gas_hazard) {
                    hud.add_rect(tx + 3.0f, ty + cell_px - 7.0f, 2.0f, 5.0f, 1.0f, 0.36f, 0.32f, 0.95f);
                }
                if (gx_i == rad_r && gz_i == rad_r && radar_slice_dy == 0) {
                    hud.add_rect(tx + cell_px * 0.36f, ty + cell_px * 0.36f, cell_px * 0.28f, cell_px * 0.28f, 1.0f, 0.95f, 0.32f, 1.0f);
                }
            }
            hud.add_text(mx0 + 6.0f, my0 + map_h - 15.0f, 0.78f, "[ / ] SLICE | TAB ZOOM", 0.68f, 0.82f, 0.90f, 0.95f);
        }

        if (fps_ctrl.damage_flash_s > 0.01f || fps_ctrl.is_dead) {
            const float a_fl = fps_ctrl.is_dead ? 0.52f : (fps_ctrl.damage_flash_s * 0.34f);
            hud.add_rect(0.0f, 0.0f, static_cast<float>(ropts.width), static_cast<float>(ropts.height), 0.72f, 0.06f, 0.06f, a_fl);
        }
        if (fps_ctrl.is_dead) {
            const float bx_d = static_cast<float>(ropts.width) * 0.5f - 290.0f;
            const float by_d = static_cast<float>(ropts.height) * 0.5f - 36.0f;
            hud.add_rect(bx_d, by_d, 580.0f, 72.0f, 0.08f, 0.02f, 0.03f, 0.92f);
            hud.add_rect_outline(bx_d, by_d, 580.0f, 72.0f, 2.0f, 0.96f, 0.28f, 0.24f, 0.95f);
            hud.add_text(bx_d + 24.0f, by_d + 18.0f, 1.32f, "YOU HAVE FALLEN IN THE DEEP", 1.0f, 0.48f, 0.42f, 1.0f);
            hud.add_text(bx_d + 24.0f, by_d + 44.0f, 1.05f, "RESPAWNING AT CHECKPOINT BREADCRUMB...", 0.95f, 0.88f, 0.78f, 1.0f);
        }

        // Center reticle + live context-sensitive interaction prompt
        const float cx_px = static_cast<float>(ropts.width) * 0.5f;
        const float cy_px = static_cast<float>(ropts.height) * 0.5f;
        hud.add_rect(cx_px - 5.0f, cy_px - 1.0f, 10.0f, 2.0f, 0.95f, 0.88f, 0.65f, 0.72f);
        hud.add_rect(cx_px - 1.0f, cy_px - 5.0f, 2.0f, 10.0f, 0.95f, 0.88f, 0.65f, 0.72f);
        const std::string prompt = streamer.peek_interaction_prompt(lx, ly, lz, look_dx, look_dy, look_dz);
        if (!prompt.empty()) {
            hud.add_rect(cx_px - 230.0f, cy_px + 22.0f, 460.0f, 28.0f, 0.03f, 0.06f, 0.10f, 0.82f);
            hud.add_rect_outline(cx_px - 230.0f, cy_px + 22.0f, 460.0f, 28.0f, 1.0f, 0.90f, 0.72f, 0.32f, 0.90f);
            hud.add_text(cx_px - 218.0f, cy_px + 29.0f, 1.08f, prompt, 1.0f, 0.92f, 0.62f, 1.0f);
        }

        // Subtitle / caption strip at bottom (§19 Accessibility, scales 1.0x..1.75x)
        const float cap_h = 32.0f * ui_sc;
        const float cap_w = std::min(max_hud_w, 960.0f * ui_sc);
        const float cap_y = static_cast<float>(ropts.height) - cap_h - 12.0f;
        hud.add_rect(12.0f, cap_y, cap_w, cap_h, 0.03f, 0.05f, 0.08f, 0.82f);
        hud.add_text(22.0f, cap_y + 8.0f * ui_sc, 1.12f * ui_sc, caption, 0.92f, 0.88f, 0.62f, 1.0f);

        vk.upload_glyph_atlas(atlas);

        // Apply physical landing spring dip, stride head-bob & camera roll
        const float horiz_spd = std::sqrt(fps_ctrl.vx * fps_ctrl.vx + fps_ctrl.vz * fps_ctrl.vz);
        const float bob_y = (fps_ctrl.grounded && !fps_ctrl.free_fly)
            ? std::sin(fps_ctrl.walk_bob_phase) * std::min(0.038f, horiz_spd * 0.008f) : 0.0f;
        const float cam_y = ly - fps_ctrl.camera_dip_m + bob_y;
        const float look_x = lx + look_dx;
        const float look_y = cam_y + look_dy;
        const float look_z = lz + look_dz;
        const float up_x = std::sin(fps_ctrl.camera_roll_rad);
        const float up_y = std::cos(fps_ctrl.camera_roll_rad);
        const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) / static_cast<float>(ropts.height));
        const auto view = render::make_look_at(lx, cam_y, lz, look_x, look_y, look_z, up_x, up_y, 0.0f);
        const auto mvp = render::mul_mat4(proj, view);

        render::RenderFrameDesc frame{};
        const float ch4_halo = std::max(static_cast<float>(lamp.methane_halo_q16) / 65536.0f, env.ch4_halo);
        const float total_silt = std::clamp(fps_ctrl.dynamic_silt_turbidity, 0.0f, 1.0f);
        streamer.build_render_scene(time_s, lx, cam_y, lz, ch4_halo, piezo_flash, total_silt, 0.0f,
                                    frame.world_vertices, frame.world_indices, frame.lights,
                                    &frame.shadow_index_count, &mvp,
                                    fps_ctrl.free_fly ? nullptr : &fps_ctrl, yaw, pitch);

        frame.push.mvp = mvp;
        frame.push.camera_pos_mode = {lx, cam_y, lz, 1.0f};
        const float lamp_r = fps_ctrl.lantern_lit ? (fps_ctrl.diving ? 13.5f : 18.5f) : 2.8f;
        frame.push.light_pos_radius = {lx + 0.28f * std::cos(yaw), cam_y - 0.18f, lz + 0.28f * std::sin(yaw), lamp_r};
        if (fps_ctrl.diving) {
            frame.push.fog_color_density = {0.015f, 0.085f, 0.095f, 0.085f + total_silt * 0.14f};
            frame.push.key_color_shade = {0.58f, 0.92f, 0.88f, 0.0f};
        } else {
            frame.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.024f};
            frame.push.key_color_shade = {fps_ctrl.lantern_lit ? 1.0f : 0.24f,
                                          fps_ctrl.lantern_lit ? 0.78f : 0.28f,
                                          fps_ctrl.lantern_lit ? 0.48f : 0.36f, 0.0f};
        }
        frame.hud_vertices = hud.vertices();
        frame.render_shadows = w.Omega.rules.presentation.shadows_enabled && fps_ctrl.lantern_lit;

        (void)vk.render_frame(frame);
        ++frame_num;

        if (max_frames > 0 && static_cast<std::int64_t>(frame_num) >= max_frames) {
            if (args.has("screenshot")) {
                (void)vk.capture_screenshot_bmp(args.get("screenshot"));
            }
            break;
        }
    }

    if (recording_replay) {
        replay_rec.end_tick = w.Omega.now;
        replay_rec.expected_final_hash = w.compute_authoritative_hash();
        if (!replay_rec.save_to_file(record_replay_path)) {
            audio_dev.stop();
            qa_srv.stop();
            vk.shutdown();
            plat.shutdown();
            return 2;
        }
    }

    audio_dev.stop();
    qa_srv.stop();
    vk.shutdown();
    plat.shutdown();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const auto args = islwe::tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_game " << islwe::kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_game " << islwe::kEngineVersion << "\n"
                  << "Usage: islwe_game [--play] [--seed <u64>] [--preset <name>] [--world <file.islwe> [--new]]\n"
                  << "                  [--cx <i64> --cy <i64> --cz <i64>] [--threads <n>] [--qa-port <port>]\n"
                  << "                  [--bindings <keymap.json>] [--ui-scale <1.0..1.75>] [--locale <en|ar|en-XA>]\n"
                  << "                  [--toggle-crouch] [--toggle-sprint] [--toggle-climb] [--flicker-cap <0..8>]\n"
                  << "                  [--record-replay <out.replay.json> | --replay-file <in.replay.json>]\n"
                  << "                  [--smoke | --determinism-check | --inspect-presentation | --version]\n"
                  << "                  [--offscreen --frames <n> --screenshot <out.bmp>]\n";
        return 0;
    }
    const auto threads = static_cast<std::uint32_t>(args.get_i64("threads", 0));
    if (args.has("replay-file")) return run_replay_file(args);
    if (args.has("smoke")) return run_smoke(threads);
    if (args.has("determinism-check")) return run_determinism_check(threads);
    if (args.has("inspect-presentation")) return run_inspect_presentation(args);
    if (args.has("slice")) return run_smoke(threads);
    if (args.has("play")) return run_play(args);
    return run_smoke(threads);
}
