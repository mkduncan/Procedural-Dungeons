#include "game_cli_modes.hpp"
#include "game_settings.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/geometry/mesh_verifier.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/platform/platform.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/render/renderer.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/text/text_shaper.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <vector>

namespace islwe::game {

namespace {

std::int64_t percentile_i64(std::vector<std::int64_t> v, double pct) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const double rank_f = std::ceil((pct / 100.0) * static_cast<double>(v.size()));
    const std::size_t rank = (rank_f <= 1.0) ? 1u : static_cast<std::size_t>(rank_f);
    const std::size_t idx = std::min(v.size() - 1u, rank - 1u);
    return v[idx];
}

} // namespace

int emit_game_cli_error(const std::string& msg) {
    JsonValue err = JsonValue::object();
    err["ok"] = false;
    err["error"] = msg;
    std::cout << err.to_canonical_json() << "\n";
    return 2;
}

Blake3Hash hash_chunk_mesh_entry(const runtime::ChunkMeshEntry& mesh) {
    return runtime::hash_chunk_mesh_entry(mesh);
}

int run_smoke(std::uint32_t threads) {
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 777ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    if (!rules) return 1;

    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 200u);

    JobSystem jobs(threads);
    std::vector<std::uint64_t> job_vals(16u, 0u);
    jobs.parallel_for_deterministic(
        job_vals.size(), [&](std::size_t idx) { job_vals[idx] = static_cast<std::uint64_t>(idx * idx + 17u); });
    std::uint64_t job_sum = 0;
    for (auto v : job_vals)
        job_sum += v;

    simulation::ClockSession clock(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
    clock.advance_real_time(w, 120'000); // 20 authoritative ticks (1.0 s at 120 kHz)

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

// Horizontal 16x16 volumetric SDF cross-section report for the requested chunk (§16.2.2, AP8-A8)
int run_slice(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_game_cli_error(seed_res.error().message);
    const auto chunk_res = args.try_get_chunk({0, 0, 0});
    if (!chunk_res) return emit_game_cli_error(chunk_res.error().message);

    const Seed128 seed = *seed_res;
    const ChunkCoord3D c = *chunk_res;
    runtime::InfiniteWorldStreamer streamer(seed, 0u);
    const auto plan = streamer.ensure_plan(c.x, c.y, c.z);

    std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
    int nidx = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                nb[static_cast<std::size_t>(nidx++)] = streamer.ensure_plan(c.x + dx, c.y + dy, c.z + dz);
            }
        }
    }

    const std::int64_t slice_y_mm =
        c.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((plan->floor_ly + 1.2f) * 1000.0));
    JsonValue rows = JsonValue::array();
    std::int64_t air_cells = 0;
    std::int64_t solid_cells = 0;
    std::int64_t water_cells = 0;
    const std::int64_t water_y_mm = streamer.effective_chunk_water_mm(*plan);
    for (int gz = 0; gz < 16; ++gz) {
        std::string row(16u, '#');
        for (int gx = 0; gx < 16; ++gx) {
            const Vec3Mm pt{c.x * kChunkExtentMm + static_cast<std::int64_t>(gx * 2048 + 1024), slice_y_mm,
                            c.z * kChunkExtentMm + static_cast<std::int64_t>(gz * 2048 + 1024)};
            const float d = streamer.eval_world_sdf_mm(pt, nb, nullptr);
            if (d > 0.0f) {
                if (plan->has_water && slice_y_mm <= water_y_mm) {
                    row[static_cast<std::size_t>(gx)] = '~';
                    ++water_cells;
                } else {
                    row[static_cast<std::size_t>(gx)] = '.';
                    ++air_cells;
                }
            } else {
                ++solid_cells;
            }
        }
        rows.mutable_array().emplace_back(row);
    }

    JsonValue out = JsonValue::object();
    out["ok"] = true;
    out["mode"] = "slice";
    out["seed_hex"] = hex_encode(seed);
    out["cx"] = c.x;
    out["cy"] = c.y;
    out["cz"] = c.z;
    out["archetype"] = std::string(runtime::chunk_archetype_display_name(plan->archetype, "en"));
    out["rock_unit"] = std::string(generation::geology::rock_unit_by_id(plan->geo.rock_id).logical_id);
    out["depth_regime"] = std::string(generation::geology::depth_regime_name(plan->geo.regime));
    out["dominant_crustal_regime"] =
        std::string(generation::geology::depth_regime_name(plan->province_dominant_regime));
    out["province_neighbor_count"] = static_cast<std::int64_t>(plan->province_neighbor_count);
    out["stratum_thickness_mm"] = static_cast<std::int64_t>(plan->stratum_thickness_mm);
    out["stratum_layer_rank"] = static_cast<std::int64_t>(plan->stratum_layer_rank);
    out["slice_y_mm"] = slice_y_mm;
    out["has_water"] = plan->has_water;
    out["gas_hazard"] = plan->gas_hazard;
    out["portals"] = std::string() + (plan->portal_n ? "N" : "") + (plan->portal_s ? "S" : "") +
                     (plan->portal_e ? "E" : "") + (plan->portal_w ? "W" : "") + (plan->portal_up ? "U" : "") +
                     (plan->portal_down ? "D" : "");
    out["air_cells"] = air_cells;
    out["solid_cells"] = solid_cells;
    out["water_cells"] = water_cells;
    out["grid_16x16"] = std::move(rows);
    std::cout << out.to_canonical_json() << "\n";
    return 0;
}

int run_hash_geometry(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_game_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;
    const auto report = runtime::hash_canonical_world_geometry(seed);

    JsonValue out = JsonValue::object();
    out["ok"] = true;
    out["mode"] = "hash-geometry";
    out["chunks"] = report.chunks;
    out["sdf_hash"] = hex_encode(report.sdf_hash);
    out["lod0_mesh_hash"] = hex_encode(report.lod_mesh_hashes[0]);
    out["lod1_mesh_hash"] = hex_encode(report.lod_mesh_hashes[1]);
    out["lod2_mesh_hash"] = hex_encode(report.lod_mesh_hashes[2]);
    out["lod0_verts"] = report.lod_verts[0];
    out["lod1_verts"] = report.lod_verts[1];
    out["lod2_verts"] = report.lod_verts[2];
    out["lod0_tris"] = report.lod_tris[0];
    out["lod1_tris"] = report.lod_tris[1];
    out["lod2_tris"] = report.lod_tris[2];
    out["walk_tile_hash"] = hex_encode(report.walk_tile_hash);
    out["walk_polygons"] = report.walk_polygons;
    std::cout << out.to_canonical_json() << "\n";
    return 0;
}

int run_determinism_check(const tools::CliArgs& args, std::uint32_t threads) {
    ScopedDeterministicFp fp;
    Seed128 seed = seed128_from_u64(0x5EED1234ull, 0xCAFEBABEull);
    if (args.has("seed")) {
        const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
        if (!seed_res) return emit_game_cli_error(seed_res.error().message);
        seed = *seed_res;
    }
    const std::array<ChunkCoord3D, 4> chunks = {{{0, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}}};

    auto run_once = [&](std::uint32_t worker_threads) -> std::string {
        auto rules = config::resolve_rule_stack("determinism_reference", seed);
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 220u);
        for (const auto& c : chunks) {
            (void)simulation::enable_spatial_gas_grid(w, c, 0u, 350, -180);
            (void)simulation::enable_coupled_surge_grid(w, c, 0u);
        }
        (void)simulation::inject_flash_flood_surge(w, 0u, {0, 0, 0}, 16, 16, 4'500'000LL, 0u);

        JobSystem js(std::max(1u, worker_threads));
        JobSystem* sim_pool = (worker_threads > 1u) ? &js : nullptr;
        for (int i = 0; i < 40; ++i)
            simulation::step_world_tick(w, kEnvStepTicks20Hz, sim_pool);

        runtime::InfiniteWorldStreamer streamer(seed, 0u);
        std::array<Blake3Hash, 4> mesh_hashes{};
        js.parallel_for_deterministic(chunks.size(), [&](std::size_t idx) {
            const auto& c = chunks[idx];
            const auto mesh = streamer.build_chunk_mesh(c.x, c.y, c.z, 0u);
            mesh_hashes[idx] = runtime::hash_chunk_mesh_entry(mesh);
        });
        std::vector<std::uint8_t> agg;
        for (const auto& h : mesh_hashes)
            agg.insert(agg.end(), h.begin(), h.end());

        JsonValue r = w.summarize_canonical();
        r["chunk_mesh_hash"] = hex_encode(blake3_hash(agg));
        return r.to_canonical_json();
    };

    const std::uint32_t eff_threads = std::max(2u, threads);
    const std::string h1 = run_once(1u);
    const std::string hn = run_once(eff_threads);
    const bool eq = (h1 == hn);
    JsonValue out = JsonValue::object();
    out["ok"] = eq;
    out["mode"] = "determinism-check";
    out["seed_hex"] = hex_encode(seed);
    out["threads_tested"] = static_cast<std::int64_t>(eff_threads);
    out["single_vs_multi_sim_and_mesh_identical"] = eq;
    out["digest"] = hex_encode(blake3_hash(h1));
    std::cout << out.to_canonical_json() << "\n";
    return eq ? 0 : 1;
}

int run_verify_budgets(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_game_cli_error(seed_res.error().message);
    const auto threads_res = args.try_get_i64("threads", 2);
    if (!threads_res || *threads_res < 1 || *threads_res > 64) {
        return emit_game_cli_error(!threads_res ? threads_res.error().message : "threads must be in 1..64");
    }
    const auto frames_res = args.try_get_i64("frames", 20);
    if (!frames_res || *frames_res < 1) {
        return emit_game_cli_error(!frames_res ? frames_res.error().message : "frames must be >= 1");
    }
    const auto runs_res = args.try_get_i64("runs", 3);
    if (!runs_res || *runs_res < 1) {
        return emit_game_cli_error(!runs_res ? runs_res.error().message : "runs must be >= 1");
    }
    const Seed128 seed = *seed_res;
    const std::uint32_t threads = static_cast<std::uint32_t>(*threads_res);
    const std::int64_t frames = std::clamp<std::int64_t>(*frames_res, 4, 1000);
    const std::int64_t runs = std::clamp<std::int64_t>(*runs_res, 1, 11);
    const bool offscreen_render = args.has("offscreen-render");

    auto rules = config::resolve_rule_stack("default", seed);
    if (!rules) return 2;
    if (args.has("rules-toml")) {
        std::ifstream tifs(args.get("rules-toml"), std::ios::binary);
        if (!tifs) return emit_game_cli_error("failed to open rules-toml file: " + args.get("rules-toml"));
        std::string ttxt((std::istreambuf_iterator<char>(tifs)), std::istreambuf_iterator<char>());
        auto tr = config::apply_rule_overrides_toml(*rules, ttxt);
        if (!tr) return emit_game_cli_error(tr.error().message);
    }
    if (args.has("hardware-tier")) {
        const auto ht = config::parse_hardware_tier(args.get("hardware-tier"));
        if (!ht) return emit_game_cli_error(ht.error().message);
        config::apply_hardware_tier(*rules, *ht);
    }
    if (args.has("quality")) {
        const auto qr = config::parse_quality_tier(args.get("quality"));
        if (!qr) return emit_game_cli_error(qr.error().message);
        config::apply_quality_tier(*rules, *qr);
    }
    if (args.has("tier")) {
        const auto qr = config::parse_quality_tier(args.get("tier"));
        if (!qr) return emit_game_cli_error(qr.error().message);
        config::apply_quality_tier(*rules, *qr);
    }

    std::vector<std::int64_t> sim_avg_samples;
    std::array<std::uint64_t, 9> stage_sum_us{};
    std::array<std::uint64_t, 9> stage_max_us{};
    std::uint64_t det_hash_sum_us = 0u;
    std::uint64_t det_hash_max_us = 0u;
    std::uint64_t det_hash_calls = 0u;
    std::uint64_t sim_tick_max_us = 0u;
    std::vector<std::int64_t> cpu_frame_us;
    std::vector<std::int64_t> gpu_frame_us;
    std::vector<std::int64_t> gpu_shadow_us;
    std::vector<std::int64_t> gpu_main_us;
    std::vector<std::int64_t> gpu_hud_us;
    std::vector<std::int64_t> commit_barrier_us;
    std::uint64_t rss_bytes = 0;
    std::uint64_t vram_est = 0;
    std::uint64_t renderer_vram = 0;
    std::uint32_t stalls = 0;
    std::uint32_t plan_stalls = 0;
    std::uint64_t max_barrier_us = 0;
    std::uint64_t audio_underflows = 0;
    std::int64_t worker_cnt = 0;
    bool render_ok = true;
    render::RendererTelemetry last_tel{};

    for (std::int64_t r = 0; r < runs; ++r) {
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, rules->identity.history_years);

        JobSystem sim_jobs(threads);
        worker_cnt = static_cast<std::int64_t>(sim_jobs.worker_count());
        runtime::InfiniteWorldStreamer streamer(w, threads, rules->presentation.max_cached_chunk_meshes,
                                                std::max<std::size_t>(rules->presentation.max_cached_chunk_plans,
                                                                      rules->presentation.max_cached_chunk_meshes));
        streamer.set_walk_tiles(true);
        streamer.set_attached_world(&w);
        float lx = 16.384f, ly = 12.32f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        streamer.sync_chunk_to_world(w, ChunkCoord3D{0, 0, 0});

        const ChunkCoord3D oc = streamer.origin_chunk();
        simulation::transition_region_tier(w, oc, world::RealizationTier::R4);
        (void)simulation::enable_spatial_gas_grid(w, oc, 0u, 280, -140);
        (void)simulation::enable_coupled_surge_grid(w, oc, 0u);

        audio::Mixer mixer;
        audio::AudioDevice audio_dev;
        (void)audio_dev.start(&mixer, false);
        auto air = media::audio::synthesize_nhpp_ambience(w.Omega.world_key, media::audio::AmbienceFamily::Airflow,
                                                          2000u, 11u);
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air), 0.25f, 0.0f, 9000.0f,
                        true);

        render::VulkanRenderer vk;
        text::GlyphAtlas512 atlas;
        render::RendererInitOptions ropts{};
        ropts.width = 1280u;
        ropts.height = 720u;
        ropts.offscreen = true;
        ropts.shadow_cubemap_size = rules->presentation.shadow_cubemap_size;
        const bool do_render_this_run = offscreen_render && (r == runs - 1);
        if (do_render_this_run) {
            if (!vk.init(ropts).ok()) {
                render_ok = false;
            } else {
                (void)vk.upload_glyph_atlas(atlas);
            }
        }

        runtime::FpsControllerState ctrl{};
        std::vector<render::GpuPresentationVertex> verts;
        std::vector<std::uint32_t> indices;
        render::SceneLightsUbo lights{};

        std::uint64_t total_sim_us = 0;
        for (std::int64_t f = 0; f < frames; ++f) {
            Vec3Mm drag{};
            if (auto it = w.Hcal.surge_grids.find(streamer.origin_chunk()); it != w.Hcal.surge_grids.end()) {
                const int gx = std::clamp(static_cast<int>(lx / 1.024f), 0, 31);
                const int gz = std::clamp(static_cast<int>(lz / 1.024f), 0, 31);
                drag = simulation::compute_surge_drag_force_mN(it->second, gx, gz,
                                                               Vec3Mm{static_cast<std::int64_t>(ctrl.vx * 1000.0f), 0,
                                                                      static_cast<std::int64_t>(ctrl.vz * 1000.0f)});
            }
            streamer.step_fps_controller(lx, ly, lz, ctrl, 0.0f, -0.5f, 0.0f, false, false, false, false, 0.05f, 0.0f,
                                         0.0f, drag);
            streamer.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, nullptr, 0.0f);

            simulation::TickStageTimings tick_timings{};
            tick_timings.now_us = &platform::Platform::monotonic_time_us;
            const std::uint64_t t0 = platform::Platform::monotonic_time_us();
            simulation::step_world_tick(w, kEnvStepTicks20Hz, &sim_jobs, &tick_timings);
            const std::uint64_t t1 = platform::Platform::monotonic_time_us();
            const std::uint64_t tick_dt = (t1 >= t0) ? (t1 - t0) : 0u;
            total_sim_us += tick_dt;
            sim_tick_max_us = std::max(sim_tick_max_us, tick_dt);
            for (std::size_t si = 0u; si < 9u; ++si) {
                stage_sum_us[si] += tick_timings.stage_us[si];
                stage_max_us[si] = std::max(stage_max_us[si], tick_timings.stage_us[si]);
            }
            det_hash_sum_us += tick_timings.determinism_hash_us;
            det_hash_max_us = std::max(det_hash_max_us, tick_timings.determinism_hash_us);
            det_hash_calls += tick_timings.determinism_hash_calls;
            (void)audio_dev.pump(50000u); // Advance 50 ms on real 48 kHz silent audio clock (AP8-A6)

            streamer.update_player(lx, ly, lz, ctrl.vx, ctrl.vy, ctrl.vz, false);
            commit_barrier_us.push_back(static_cast<std::int64_t>(streamer.last_commit_barrier_us()));

            render::RenderFrameDesc rf{};
            runtime::ScenePresentationOptions sopts{};
            sopts.max_point_lights = rules->presentation.max_point_lights;
            sopts.volumetric_dust_enabled = rules->presentation.volumetric_dust_enabled;
            sopts.flicker_cap_frac =
                std::clamp(static_cast<float>(rules->presentation.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
            if (do_render_this_run && vk.initialized()) {
                sopts.static_gpu_renderer = &vk;
                sopts.static_chunk_draws_out = &rf.static_chunk_draws;
                sopts.static_shadow_chunk_draws_out = &rf.static_shadow_chunk_draws;
                sopts.light_ids_out = &rf.light_ids;
                sopts.rock_in_picture_out = &rf.rock_in_picture;
            }
            const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) /
                                                                         static_cast<float>(ropts.height));
            const auto view = render::make_look_at(lx, ly, lz, lx, ly - 0.15f, lz - 8.0f, 0.0f, 1.0f, 0.0f);
            const auto mvp = render::mul_mat4(proj, view);
            streamer.build_render_scene(static_cast<float>(f) * 0.05f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, verts,
                                        indices, lights, &rf.shadow_index_count, &mvp, &ctrl, 0.0f, 0.0f, &sopts);

            if (do_render_this_run && vk.initialized()) {
                rf.world_vertices = verts;
                rf.world_indices = indices;
                rf.lights = lights;
                rf.push.mvp = mvp;
                rf.push.camera_pos_mode = {lx, ly, lz, 1.0f};
                render::carry_lamp(rf.push, {lx + 0.35f, ly - 0.25f, lz - 0.45f}, render::kLampCandela);
                rf.render_shadows = rules->presentation.shadows_enabled;
                rf.max_flicker_frac = sopts.flicker_cap_frac;
                rf.lights_drawn_anew_each_picture = f < 2 ? 0u : lights_anew_of(rules->presentation.quality_tier);
                const std::uint64_t tf0 = platform::Platform::monotonic_time_us();
                const Status rst = vk.render_frame(rf);
                const std::uint64_t tf1 = platform::Platform::monotonic_time_us();
                if (!rst.ok()) {
                    render_ok = false;
                } else if (f >= 2) {
                    cpu_frame_us.push_back(static_cast<std::int64_t>((tf1 >= tf0) ? (tf1 - tf0) : 0u));
                    const auto tel = vk.telemetry();
                    if (tel.has_timestamp_queries) {
                        gpu_frame_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_frame_us)));
                        gpu_shadow_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_shadow_us)));
                        gpu_main_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_main_us)));
                        gpu_hud_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_hud_us)));
                    }
                }
            }
        }
        streamer.flush_streaming();
        audio_underflows += audio_dev.underflow_count();
        audio_dev.stop();
        sim_avg_samples.push_back(static_cast<std::int64_t>(total_sim_us / static_cast<std::uint64_t>(frames)));
        rss_bytes = std::max(rss_bytes, release_support::process_working_set_bytes());
        vram_est = static_cast<std::uint64_t>(streamer.estimated_vram_bytes());
        stalls += streamer.main_thread_mesh_stalls();
        plan_stalls += streamer.main_thread_plan_stalls();
        max_barrier_us = std::max(max_barrier_us, streamer.max_commit_barrier_us());
        if (do_render_this_run && vk.initialized()) {
            last_tel = vk.telemetry();
            renderer_vram = last_tel.allocated_vram_bytes;
            vk.shutdown();
        }
    }

    const std::int64_t sim_avg_us = percentile_i64(sim_avg_samples, 50.0);
    const std::int64_t commit_barrier_p99_us = percentile_i64(commit_barrier_us, 99.0);
    const std::uint64_t total_vram = offscreen_render ? renderer_vram : vram_est;
    constexpr std::int64_t kSimBudgetUs = 4000;
    constexpr std::int64_t kCommitBarrierP99BudgetUs = 2000;
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;
    constexpr std::uint64_t kVramBudget = 512ull * 1024ull * 1024ull;
    const bool barrier_ok = (commit_barrier_p99_us <= kCommitBarrierP99BudgetUs);

    // Run conservative enclosure & manifold verifier (UNI-MESH-001..004) in shipped islwe_game (§7.2 #4, 7.2-R7)
    bool mesh_verifier_ok = true;
    {
        runtime::InfiniteWorldStreamer mv_streamer(seed, 1u, 32u, 128u);
        const auto mv_raw = mv_streamer.extract_chunk_raw_surface(ChunkCoord3D{0, 0, 0}, 0u);
        const AabbMm mv_dom{Vec3Mm{0, 0, 0}, Vec3Mm{kChunkExtentMm, kChunkExtentMm, kChunkExtentMm}};
        auto mv_rep = geometry::verify_mesh_manifold_and_enclosure(mv_raw, mv_dom, {}, true);
        Vec3Mm void_seed{16'384LL, 12'800LL, 16'384LL};
        bool found_void = false;
        for (int ky = 2; ky < 30 && !found_void; ++ky) {
            for (int kz = 2; kz < 30 && !found_void; ++kz) {
                for (int kx = 2; kx < 30 && !found_void; ++kx) {
                    const Vec3Mm cand{static_cast<std::int64_t>(kx) * 1024LL + 512LL,
                                      static_cast<std::int64_t>(ky) * 1024LL + 512LL,
                                      static_cast<std::int64_t>(kz) * 1024LL + 512LL};
                    if (mv_streamer.eval_world_sdf_global_mm(cand) > 0.25f) {
                        void_seed = cand;
                        found_void = true;
                    }
                }
            }
        }
        if (found_void) {
            geometry::verify_conservative_voxel_enclosure(
                mv_dom, 1024LL, [&](Vec3Mm p) -> float { return mv_streamer.eval_world_sdf_global_mm(p); }, void_seed,
                {}, true, mv_rep);
        }
        mesh_verifier_ok = !mv_raw.vertices.empty() && mv_rep.ok() &&
                           (!found_void || (mv_rep.flood_fill_checked && mv_rep.flood_fill_agreed));
    }

    const bool ok = (sim_avg_us <= kSimBudgetUs) && (rss_bytes <= kRamBudget) && (total_vram <= kVramBudget) &&
                    (stalls == 0u) && (plan_stalls == 0u) && barrier_ok && (audio_underflows == 0u) &&
                    mesh_verifier_ok && (!offscreen_render || render_ok);

    JsonValue j = JsonValue::object();
    j["ok"] = ok;
    j["mode"] = "verify-budgets";
    j["quality_tier"] = std::string(config::quality_tier_name(rules->presentation.quality_tier));
    j["hardware_tier"] = std::string(hardware_tier_name(rules->presentation.hardware_tier));
    j["runs"] = runs;
    j["frames"] = frames;
    j["sim_threads"] = worker_cnt;
    j["sim_tick_avg_us"] = sim_avg_us;
    j["sim_tick_max_us"] = static_cast<std::int64_t>(sim_tick_max_us);
    {
        JsonValue::Array run_avgs;
        run_avgs.reserve(sim_avg_samples.size());
        for (const std::int64_t s : sim_avg_samples) {
            run_avgs.emplace_back(s);
        }
        j["sim_run_avg_us"] = JsonValue(std::move(run_avgs));
        const std::uint64_t total_ticks = static_cast<std::uint64_t>(runs) * static_cast<std::uint64_t>(frames);
        static constexpr std::array<const char*, 9> kStageNames = {
            "s1_events",   "s2_entity_soa", "s3_rock_mech", "s4_conduits", "s5_hydrology",
            "s6_gas_fire", "s7_eco_econ",   "s8_barrier",   "s9_fidelity",
        };
        JsonValue st_avg = JsonValue::object();
        JsonValue st_max = JsonValue::object();
        for (std::size_t si = 0u; si < 9u; ++si) {
            st_avg[kStageNames[si]] = static_cast<std::int64_t>(stage_sum_us[si] / total_ticks);
            st_max[kStageNames[si]] = static_cast<std::int64_t>(stage_max_us[si]);
        }
        j["sim_stage_avg_us"] = std::move(st_avg);
        j["sim_stage_max_us"] = std::move(st_max);
        j["sim_det_hash_avg_us"] = static_cast<std::int64_t>(det_hash_sum_us / total_ticks);
        j["sim_det_hash_max_us"] = static_cast<std::int64_t>(det_hash_max_us);
        j["sim_det_hash_calls"] = static_cast<std::int64_t>(det_hash_calls);
    }
    j["sim_budget_us"] = kSimBudgetUs;
    j["sim_margin_us"] = kSimBudgetUs - sim_avg_us;
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    j["ram_margin_bytes"] = static_cast<std::int64_t>(kRamBudget) - static_cast<std::int64_t>(rss_bytes);
    j["estimated_vram_bytes"] = static_cast<std::int64_t>(total_vram);
    j["chunk_cache_mesh_bytes"] = static_cast<std::int64_t>(vram_est);
    j["vram_budget_bytes"] = static_cast<std::int64_t>(kVramBudget);
    j["vram_margin_bytes"] = static_cast<std::int64_t>(kVramBudget) - static_cast<std::int64_t>(total_vram);
    j["main_thread_mesh_stalls"] = static_cast<std::int64_t>(stalls);
    j["main_thread_plan_stalls"] = static_cast<std::int64_t>(plan_stalls);
    j["commit_barrier_p99_us"] = commit_barrier_p99_us;
    j["commit_barrier_max_us"] = static_cast<std::int64_t>(max_barrier_us);
    j["commit_barrier_budget_us"] = kCommitBarrierP99BudgetUs;
    j["mesh_verifier_ok"] = mesh_verifier_ok;
    j["audio_underflows"] = static_cast<std::int64_t>(audio_underflows);
    if (offscreen_render) {
        j["offscreen_render_ok"] = render_ok;
        j["gpu_name"] = last_tel.gpu_name;
        j["gpu_is_software_rasterizer"] = last_tel.is_software_rasterizer;
        j["gpu_timestamps_valid"] = last_tel.has_timestamp_queries && !gpu_frame_us.empty();
        j["cpu_frame_p50_us"] = percentile_i64(cpu_frame_us, 50.0);
        j["cpu_frame_p95_us"] = percentile_i64(cpu_frame_us, 95.0);
        j["cpu_frame_p99_us"] = percentile_i64(cpu_frame_us, 99.0);
        j["gpu_frame_p50_us"] = percentile_i64(gpu_frame_us, 50.0);
        j["gpu_frame_p95_us"] = percentile_i64(gpu_frame_us, 95.0);
        j["gpu_frame_p99_us"] = percentile_i64(gpu_frame_us, 99.0);
        j["gpu_shadow_p50_us"] = percentile_i64(gpu_shadow_us, 50.0);
        j["gpu_main_p50_us"] = percentile_i64(gpu_main_us, 50.0);
        j["gpu_hud_p50_us"] = percentile_i64(gpu_hud_us, 50.0);
        j["uploaded_chunk_meshes"] = static_cast<std::int64_t>(last_tel.uploaded_chunk_meshes);
        j["renderer_allocated_vram_bytes"] = static_cast<std::int64_t>(renderer_vram);
        j["vram_memory_budget_ext"] = last_tel.has_memory_budget_ext;
        j["device_vram_used_bytes"] = static_cast<std::int64_t>(last_tel.device_vram_used_bytes);
        j["device_vram_budget_bytes"] = static_cast<std::int64_t>(last_tel.device_vram_budget_bytes);
    }
    std::cout << j.to_canonical_json() << "\n";
    return ok ? 0 : 1;
}

int run_inspect_presentation(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0x1517E2026ull, 42ull);
    runtime::InfiniteWorldStreamer streamer(seed, 1u);
    float lx = 16.384f, ly = 12.32f, lz = 16.384f;
    streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

    render::VulkanRenderer vk;
    render::RendererInitOptions opts{};
    opts.width = 1280;
    opts.height = 720;
    opts.offscreen = true;
    opts.shadow_cubemap_size = 512;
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
        const auto proj =
            render::make_vulkan_perspective(1.15f, static_cast<float>(opts.width) / static_cast<float>(opts.height));
        const auto view = render::make_look_at(lx, ly, lz, lx, ly - 0.15f, lz - 8.0f, 0.0f, 1.0f, 0.0f);
        frame.push.mvp = render::mul_mat4(proj, view);
        runtime::ScenePresentationOptions sopts{};
        sopts.static_gpu_renderer = &vk;
        sopts.static_chunk_draws_out = &frame.static_chunk_draws;
        sopts.static_shadow_chunk_draws_out = &frame.static_shadow_chunk_draws;
        streamer.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, frame.world_vertices, frame.world_indices,
                                    frame.lights, &frame.shadow_index_count, &frame.push.mvp, nullptr, 0.0f, 0.0f,
                                    &sopts);
        frame.push.camera_pos_mode = {lx, ly, lz, 1.0f};
        render::carry_lamp(frame.push, {lx + 0.35f, ly - 0.25f, lz - 0.45f}, render::kLampCandela);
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
    ScopedDeterministicFp fp;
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
    j["checkpoints_verified"] = static_cast<std::int64_t>(vr.checkpoints_verified);
    j["final_hash"] = hex_encode(vr.actual_final_hash);
    j["expected_final_hash"] = hex_encode(vr.expected_final_hash);
    j["verified_hash_match"] = vr.ok;
    if (!vr.error.empty()) j["error"] = vr.error;
    std::cout << j.to_canonical_json() << "\n";
    return vr.ok ? 0 : 2;
}

} // namespace islwe::game
