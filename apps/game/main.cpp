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
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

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
    jobs.parallel_for_deterministic(
        job_vals.size(), [&](std::size_t idx) { job_vals[idx] = static_cast<std::uint64_t>(idx * idx + 17u); });
    std::uint64_t job_sum = 0;
    for (auto v : job_vals)
        job_sum += v;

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

inline std::uint32_t canonical_f32_bits(float v) noexcept {
    return std::bit_cast<std::uint32_t>(v == 0.0f ? 0.0f : v);
}

Blake3Hash hash_chunk_mesh_entry(const runtime::ChunkMeshEntry& mesh) {
    std::vector<std::uint8_t> buf;
    buf.reserve(16u + mesh.vertices.size() * 24u + mesh.indices.size() * 4u);
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.vertices.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.indices.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.lod));
    for (const auto& v : mesh.vertices) {
        append_u32_le(buf, canonical_f32_bits(v.x));
        append_u32_le(buf, canonical_f32_bits(v.y));
        append_u32_le(buf, canonical_f32_bits(v.z));
        append_u32_le(buf, canonical_f32_bits(v.nx));
        append_u32_le(buf, canonical_f32_bits(v.ny));
        append_u32_le(buf, canonical_f32_bits(v.nz));
    }
    for (const auto idx : mesh.indices)
        append_u32_le(buf, idx);
    return blake3_hash(buf);
}

int emit_game_cli_error(const std::string& msg) {
    JsonValue err = JsonValue::object();
    err["ok"] = false;
    err["error"] = msg;
    std::cout << err.to_canonical_json() << "\n";
    return 2;
}

int run_hash_geometry(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_game_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;
    runtime::InfiniteWorldStreamer streamer(seed, 0u);

    const std::array<ChunkCoord3D, 4> chunks = {{{0, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}}};
    std::vector<std::uint8_t> sdf_bytes;
    std::array<std::vector<std::uint8_t>, 3> lod_hashes{};
    std::array<std::int64_t, 3> lod_verts{0, 0, 0};
    std::array<std::int64_t, 3> lod_tris{0, 0, 0};

    for (const auto& c : chunks) {
        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
        int nidx = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    nb[static_cast<std::size_t>(nidx++)] = streamer.ensure_plan(c.x + dx, c.y + dy, c.z + dz);
                }
            }
        }
        const double ox = static_cast<double>(c.x) * 32.768;
        const double oy = static_cast<double>(c.y) * 32.768;
        const double oz = static_cast<double>(c.z) * 32.768;
        for (int iz = 0; iz < 5; ++iz) {
            for (int iy = 0; iy < 5; ++iy) {
                for (int ix = 0; ix < 5; ++ix) {
                    std::uint16_t mat_id = 0;
                    const float d = streamer.eval_world_sdf_3d(ox + static_cast<double>(ix) * 8.192,
                                                               oy + static_cast<double>(iy) * 8.192,
                                                               oz + static_cast<double>(iz) * 8.192, nb, &mat_id);
                    append_u32_le(sdf_bytes, canonical_f32_bits(d));
                    append_u16_le(sdf_bytes, mat_id);
                }
            }
        }
        for (std::uint8_t lod = 0; lod < 3u; ++lod) {
            const auto mesh = streamer.build_chunk_mesh(c.x, c.y, c.z, lod);
            const Blake3Hash mh = hash_chunk_mesh_entry(mesh);
            lod_hashes[lod].insert(lod_hashes[lod].end(), mh.begin(), mh.end());
            lod_verts[lod] += static_cast<std::int64_t>(mesh.vertices.size());
            lod_tris[lod] += static_cast<std::int64_t>(mesh.indices.size() / 3u);
        }
    }

    JsonValue out = JsonValue::object();
    out["ok"] = true;
    out["mode"] = "hash-geometry";
    out["chunks"] = static_cast<std::int64_t>(chunks.size());
    out["sdf_hash"] = hex_encode(blake3_hash(sdf_bytes));
    out["lod0_mesh_hash"] = hex_encode(blake3_hash(lod_hashes[0]));
    out["lod1_mesh_hash"] = hex_encode(blake3_hash(lod_hashes[1]));
    out["lod2_mesh_hash"] = hex_encode(blake3_hash(lod_hashes[2]));
    out["lod0_verts"] = lod_verts[0];
    out["lod1_verts"] = lod_verts[1];
    out["lod2_verts"] = lod_verts[2];
    out["lod0_tris"] = lod_tris[0];
    out["lod1_tris"] = lod_tris[1];
    out["lod2_tris"] = lod_tris[2];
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

    // Compare (1) 1-thread vs N-thread parallel step_world_tick() (with spatial gas + surge grids)
    // and (2) 1-thread vs N-thread parallel chunk meshing.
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
            simulation::step_world_tick(w, 50, sim_pool);

        runtime::InfiniteWorldStreamer streamer(seed, 0u);
        std::array<Blake3Hash, 4> mesh_hashes{};
        js.parallel_for_deterministic(chunks.size(), [&](std::size_t idx) {
            const auto& c = chunks[idx];
            const auto mesh = streamer.build_chunk_mesh(c.x, c.y, c.z, 0u);
            mesh_hashes[idx] = hash_chunk_mesh_entry(mesh);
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
    const std::int64_t frames = std::clamp<std::int64_t>(*frames_res, 4, 240);
    const std::int64_t runs = std::clamp<std::int64_t>(*runs_res, 1, 11);
    const bool offscreen_render = args.has("offscreen-render");

    auto percentile = [](std::vector<std::int64_t> v, double pct) -> std::int64_t {
        if (v.empty()) return 0;
        std::sort(v.begin(), v.end());
        const double idx_f = (pct / 100.0) * static_cast<double>(v.size() - 1u);
        const std::size_t idx = std::min(v.size() - 1u, static_cast<std::size_t>(std::llround(idx_f)));
        return v[idx];
    };

    auto rules = config::resolve_rule_stack("default", seed);
    if (!rules) return 2;

    std::vector<std::int64_t> sim_avg_samples;
    std::vector<std::int64_t> cpu_frame_us;
    std::vector<std::int64_t> gpu_frame_us;
    std::uint64_t rss_bytes = 0;
    std::uint64_t vram_est = 0;
    std::uint32_t stalls = 0;
    std::int64_t worker_cnt = 0;
    bool render_ok = true;
    render::RendererTelemetry last_tel{};

    for (std::int64_t r = 0; r < runs; ++r) {
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, rules->identity.history_years);

        JobSystem sim_jobs(threads);
        worker_cnt = static_cast<std::int64_t>(sim_jobs.worker_count());
        runtime::InfiniteWorldStreamer streamer(seed, threads);
        streamer.set_attached_world(&w);
        float lx = 16.384f, ly = 12.32f, lz = 16.384f;
        streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        streamer.sync_chunk_to_world(w, ChunkCoord3D{0, 0, 0});

        const ChunkCoord3D oc = streamer.origin_chunk();
        simulation::transition_region_tier(w, oc, world::RealizationTier::R4);
        (void)simulation::enable_spatial_gas_grid(w, oc, 0u, 280, -140);
        (void)simulation::enable_coupled_surge_grid(w, oc, 0u);

        render::VulkanRenderer vk;
        text::GlyphAtlas512 atlas;
        render::RendererInitOptions ropts{};
        ropts.width = 1280u;
        ropts.height = 720u;
        ropts.offscreen = true;
        ropts.shadow_cubemap_size = 512u;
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

            const std::uint64_t t0 = platform::Platform::monotonic_time_us();
            simulation::step_world_tick(w, 50, &sim_jobs);
            const std::uint64_t t1 = platform::Platform::monotonic_time_us();
            total_sim_us += (t1 >= t0) ? (t1 - t0) : 0u;

            streamer.update_player(lx, ly, lz, ctrl.vx, ctrl.vy, ctrl.vz, false);
            streamer.build_render_scene(static_cast<float>(f) * 0.05f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, verts,
                                        indices, lights, nullptr, nullptr, &ctrl, 0.0f, 0.0f);

            if (do_render_this_run && vk.initialized()) {
                render::RenderFrameDesc rf{};
                rf.world_vertices = verts;
                rf.world_indices = indices;
                rf.lights = lights;
                const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) /
                                                                             static_cast<float>(ropts.height));
                const auto view = render::make_look_at(lx, ly, lz, lx, ly - 0.15f, lz - 8.0f, 0.0f, 1.0f, 0.0f);
                rf.push.mvp = render::mul_mat4(proj, view);
                rf.push.camera_pos_mode = {lx, ly, lz, 1.0f};
                rf.push.light_pos_radius = {lx + 0.35f, ly - 0.25f, lz - 0.45f, 14.0f};
                rf.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.032f};
                rf.push.key_color_shade = {1.0f, 0.78f, 0.48f, 0.0f};
                rf.render_shadows = true;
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
                    }
                }
            }
        }
        streamer.flush_streaming();
        sim_avg_samples.push_back(static_cast<std::int64_t>(total_sim_us / static_cast<std::uint64_t>(frames)));
        rss_bytes = std::max(rss_bytes, release_support::process_working_set_bytes());
        vram_est = static_cast<std::uint64_t>(streamer.estimated_vram_bytes());
        stalls += streamer.main_thread_mesh_stalls();
        if (do_render_this_run && vk.initialized()) {
            last_tel = vk.telemetry();
            vk.shutdown();
        }
    }

    const std::int64_t sim_avg_us = percentile(sim_avg_samples, 50.0);
    constexpr std::int64_t kSimBudgetUs = 4000;
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;
    constexpr std::uint64_t kVramBudget = 512ull * 1024ull * 1024ull;
    const bool ok = (sim_avg_us <= kSimBudgetUs) && (rss_bytes <= kRamBudget) && (vram_est <= kVramBudget) &&
                    (stalls == 0u) && (!offscreen_render || render_ok);

    JsonValue j = JsonValue::object();
    j["ok"] = ok;
    j["mode"] = "verify-budgets";
    j["runs"] = runs;
    j["frames"] = frames;
    j["sim_threads"] = worker_cnt;
    j["sim_tick_avg_us"] = sim_avg_us;
    j["sim_budget_us"] = kSimBudgetUs;
    j["sim_margin_us"] = kSimBudgetUs - sim_avg_us;
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    j["ram_margin_bytes"] = static_cast<std::int64_t>(kRamBudget) - static_cast<std::int64_t>(rss_bytes);
    j["estimated_vram_bytes"] = static_cast<std::int64_t>(vram_est);
    j["vram_budget_bytes"] = static_cast<std::int64_t>(kVramBudget);
    j["vram_margin_bytes"] = static_cast<std::int64_t>(kVramBudget) - static_cast<std::int64_t>(vram_est);
    j["main_thread_mesh_stalls"] = static_cast<std::int64_t>(stalls);
    if (offscreen_render) {
        j["offscreen_render_ok"] = render_ok;
        j["gpu_name"] = last_tel.gpu_name;
        j["gpu_is_software_rasterizer"] = last_tel.is_software_rasterizer;
        j["gpu_timestamps_valid"] = last_tel.has_timestamp_queries && !gpu_frame_us.empty();
        j["cpu_frame_p50_us"] = percentile(cpu_frame_us, 50.0);
        j["cpu_frame_p95_us"] = percentile(cpu_frame_us, 95.0);
        j["cpu_frame_p99_us"] = percentile(cpu_frame_us, 99.0);
        j["gpu_frame_p50_us"] = percentile(gpu_frame_us, 50.0);
        j["gpu_frame_p95_us"] = percentile(gpu_frame_us, 95.0);
        j["gpu_frame_p99_us"] = percentile(gpu_frame_us, 99.0);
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
        streamer.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, frame.world_vertices, frame.world_indices,
                                    frame.lights);
        const auto proj =
            render::make_vulkan_perspective(1.15f, static_cast<float>(opts.width) / static_cast<float>(opts.height));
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

// =============================================================================
// Cohesive First-Person Play Session Subsystems (Decomposed from run_play)
// =============================================================================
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
    std::array<std::vector<float>, 7> nhpp_ambiences; // All 7 AmbienceFamily NHPP clips (§14.1, AP6-D31)
};

// Synthesizes all 12 Coupled Procedural PBR Material Classes into a 4x3 GPU texture atlas (§13.3, AP6-D28)
void upload_game_pbr_atlas_12(render::VulkanRenderer& vk, const WorldKey& wk, std::uint32_t req_tile_size) {
    const std::uint32_t tile = (req_tile_size >= 128u) ? 128u : 64u;
    const std::uint32_t atlas_w = tile * 4u;
    const std::uint32_t atlas_h = tile * 3u;
    std::vector<std::uint8_t> albedo_ao(static_cast<std::size_t>(atlas_w) * atlas_h * 4u, 255u);
    std::vector<std::uint8_t> nrm_rm(static_cast<std::size_t>(atlas_w) * atlas_h * 4u, 128u);

    for (std::uint8_t c = 0; c < 12u; ++c) {
        const auto mc = static_cast<media::materials::MaterialClass>(c);
        const auto pbr = media::materials::synthesize_pbr_material(wk, mc, tile, 0u);
        const std::uint32_t ox = (static_cast<std::uint32_t>(c) % 4u) * tile;
        const std::uint32_t oy = (static_cast<std::uint32_t>(c) / 4u) * tile;
        for (std::uint32_t y = 0; y < tile; ++y) {
            const std::size_t src_row = static_cast<std::size_t>(y) * tile * 4u;
            const std::size_t dst_row = (static_cast<std::size_t>(oy + y) * atlas_w + ox) * 4u;
            std::copy_n(pbr.albedo_ao_rgba8.data() + src_row, static_cast<std::size_t>(tile) * 4u,
                        albedo_ao.data() + dst_row);
            std::copy_n(pbr.normal_rough_metal_rgba8.data() + src_row, static_cast<std::size_t>(tile) * 4u,
                        nrm_rm.data() + dst_row);
        }
    }
    (void)vk.upload_pbr_textures(atlas_w, atlas_h, albedo_ao.data(), nrm_rm.data());
}

PlaySfxBank build_play_sfx_bank(const WorldKey& wk) {
    PlaySfxBank b{};
    b.step_stone = {
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.5f, 130u, 11u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.8f, 135u, 12u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 3.2f, 125u, 13u).pcm_mono,
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::StoneFootstep, 4.0f, 140u, 14u).pcm_mono,
    };
    b.drips = {
        media::audio::synthesize_water(wk, 1.2f, 220u, 21u),
        media::audio::synthesize_water(wk, 2.0f, 240u, 22u),
        media::audio::synthesize_water(wk, 3.1f, 260u, 23u),
        media::audio::synthesize_water(wk, 4.4f, 280u, 24u),
    };
    b.step_wood =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::HollowWallHammerTap, 1.1f, 120u, 2u).pcm_mono;
    b.step_iron = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.5f, 140u, 3u).pcm_mono;
    b.step_mycelium = media::audio::synthesize_organic(wk, 3u, 240u, 30u);
    b.wade_slosh = media::audio::synthesize_water(wk, 3.1f, 220u, 4u);
    b.plunge = media::audio::synthesize_water(wk, 1.4f, 540u, 5u);
    b.hard_impact =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 1.4f, 340u, 6u).pcm_mono;
    b.rock_pop =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::RockStressMicroPop, 2.8f, 280u, 31u).pcm_mono;
    b.crystal_chime =
        media::audio::synthesize_modal(wk, media::audio::ModalPreset::CrystalChime, 4.0f, 480u, 32u).pcm_mono;
    b.iron_gate = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 2.0f, 380u, 7u).pcm_mono;
    b.piton = media::audio::synthesize_modal(wk, media::audio::ModalPreset::IronClank, 3.4f, 220u, 33u).pcm_mono;
    b.cart_roll = media::audio::synthesize_scrape(wk, 3.6f, 480u, 8u);
    b.flare_hiss = media::audio::synthesize_fire(wk, 1.4f, 520u, 34u);
    b.blast = media::audio::synthesize_waveguide(wk, 8.5f, 680u, 35u);
    b.shaft_moan = media::audio::synthesize_waveguide(wk, 21.0f, 950u, 36u);
    b.stalker_roar = media::audio::synthesize_organic(wk, 11u, 620u, 37u);
    b.cricket = media::audio::synthesize_organic(wk, 5u, 320u, 38u);
    b.bat_sonar = media::audio::synthesize_organic(wk, 10u, 300u, 39u);
    return b;
}

void populate_play_ambience_bank(PlaySfxBank& b, const WorldKey& wk) {
    for (std::size_t i = 0; i < 7u; ++i) {
        b.nhpp_ambiences[i] =
            media::audio::synthesize_nhpp_ambience(wk, static_cast<media::audio::AmbienceFamily>(i), 2800u, 90u + static_cast<std::uint32_t>(i) * 11u);
    }
}

struct PlayState {
    float lx{16.384f}, ly{12.32f}, lz{16.384f};
    float prev_lx{16.384f}, prev_ly{12.32f}, prev_lz{16.384f};
    float yaw{0.0f}, pitch{-0.05f};
    runtime::FpsControllerState fps_ctrl{};
    runtime::LocalEnvironmentSample last_env{};
    bool paused{false};
    bool prefer_natural_voice{false}; // Default to built-in Q16.16 Klatt speech on all platforms; Shift+V /
                                      // --natural-voice opts into OS SAPI5
    bool expanded_radar{false};
    bool crouch_latched{false};
    bool crawl_latched{false};
    bool sprint_latched{false};
    bool climb_latched{false};
    std::int64_t radar_slice_dy{0};
    float hoist_sfx_cd{0.0f};
    float surge_sfx_cd{0.0f};
    std::filesystem::path save_file_path;
    std::string caption{"WASD Move | E Interact | H/R Hammer/Mine | K/X Breadcrumb/Beacon | 1-4 Craft/Shore | V Voice "
                        "| F5/F9 Save/Load"};
    ChunkCoord3D prev_acoustics_chunk{999999, 999999, 999999};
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

    float next_nhpp_u01() noexcept {
        nhpp_rng ^= nhpp_rng << 13;
        nhpp_rng ^= nhpp_rng >> 17;
        nhpp_rng ^= nhpp_rng << 5;
        return static_cast<float>(nhpp_rng & 0xFFFFu) / 65535.0f;
    }
};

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

bool apply_cli_presentation_overrides(const tools::CliArgs& args, config::RuleStack& rules) {
    if (args.has("bindings")) {
        std::ifstream bifs(args.get("bindings"), std::ios::binary);
        if (!bifs) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "failed to open bindings file: " + args.get("bindings");
            std::cout << err.to_canonical_json() << "\n";
            return false;
        }
        std::string btxt((std::istreambuf_iterator<char>(bifs)), std::istreambuf_iterator<char>());
        auto b_res = config::parse_input_bindings_json(btxt);
        if (!b_res) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = b_res.error().message;
            std::cout << err.to_canonical_json() << "\n";
            return false;
        }
        rules.presentation.bindings = *b_res;
    }
    if (args.has("toggle-crouch")) rules.presentation.bindings.toggle_crouch = true;
    if (args.has("toggle-crawl")) rules.presentation.bindings.toggle_crawl = true;
    if (args.has("toggle-sprint")) rules.presentation.bindings.toggle_sprint = true;
    if (args.has("toggle-climb")) rules.presentation.bindings.toggle_climb = true;
    if (args.has("locale")) {
        rules.presentation.locale = args.get("locale", "en");
    }
    if (args.has("ui-scale")) {
        const auto sc_res = args.try_get_f64("ui-scale", 1.0);
        if (!sc_res) {
            (void)emit_game_cli_error(sc_res.error().message);
            return false;
        }
        const double sc_d = std::clamp(*sc_res, 1.0, 1.75);
        rules.presentation.ui_scale_q8 = static_cast<std::uint16_t>(std::llround(sc_d * 256.0));
    }
    if (args.has("flicker-cap")) {
        const auto fc_res = args.try_get_f64("flicker-cap", 8.0);
        if (!fc_res) {
            (void)emit_game_cli_error(fc_res.error().message);
            return false;
        }
        const double fc_pct = std::clamp(*fc_res, 0.0, 8.0);
        rules.presentation.flicker_cap_u16 = static_cast<std::uint16_t>(std::llround((fc_pct / 100.0) * 65535.0));
    }
    rules.presentation_hash = config::compute_presentation_hash(rules);
    return true;
}

persistence::PlayerStateSnapshot build_player_state_snapshot(const world::World& w,
                                                             const runtime::InfiniteWorldStreamer& streamer,
                                                             const PlayState& st) {
    persistence::PlayerStateSnapshot ps{};
    const ChunkCoord3D oc = streamer.origin_chunk();
    ps.pos = QuantizedWorldPoint{oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0)),
                                 oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0)),
                                 oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0))};
    ps.macro_shift = streamer.macro_shift();
    ps.yaw_mdeg = static_cast<std::int32_t>(std::llround(static_cast<double>(st.yaw) * (180000.0 / 3.141592653589793)));
    ps.pitch_mdeg =
        static_cast<std::int32_t>(std::llround(static_cast<double>(st.pitch) * (180000.0 / 3.141592653589793)));
    ps.posture = static_cast<std::uint8_t>(streamer.authoritative_character_body().mode);
    ps.health_hp = static_cast<std::int32_t>(std::llround(st.fps_ctrl.health_hp));
    ps.stamina_ms = static_cast<std::int32_t>(std::llround(st.fps_ctrl.stamina * 100.0f));
    ps.pulmonary_o2_ms = static_cast<std::int32_t>(std::llround(st.fps_ctrl.breath_o2_s * 1000.0f));
    ps.body_temp_mC = static_cast<std::int32_t>(std::llround(st.fps_ctrl.body_temp_c * 1000.0f));
    ps.wetness_u16 = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.wetness * 655.35f), 0LL, 65535LL));
    ps.lamp_oil_mL = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.lamp_oil * 10.0f), 0LL, 1000LL));
    ps.lantern_lit = st.fps_ctrl.lantern_lit;
    ps.safety_lamp_intact = st.fps_ctrl.safety_lamp_intact;
    ps.free_fly = st.fps_ctrl.free_fly;
    ps.flares = static_cast<std::int32_t>(st.fps_ctrl.flare_count);
    ps.pitons = static_cast<std::int32_t>(st.fps_ctrl.piton_count);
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
                                   runtime::InfiniteWorldStreamer& streamer, PlayState& st) {
    streamer.set_macro_shift_for_load(ps.macro_shift);
    const std::int64_t tcx = floor_div(ps.pos.x_mm, kChunkExtentMm);
    const std::int64_t tcy = floor_div(ps.pos.y_mm, kChunkExtentMm);
    const std::int64_t tcz = floor_div(ps.pos.z_mm, kChunkExtentMm);
    streamer.teleport_to_chunk(tcx, tcy, tcz, st.lx, st.ly, st.lz, true);
    st.lx = static_cast<float>(floor_mod(ps.pos.x_mm, kChunkExtentMm)) * 0.001f;
    st.ly = static_cast<float>(floor_mod(ps.pos.y_mm, kChunkExtentMm)) * 0.001f;
    st.lz = static_cast<float>(floor_mod(ps.pos.z_mm, kChunkExtentMm)) * 0.001f;
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    st.yaw = static_cast<float>(static_cast<double>(ps.yaw_mdeg) * (3.141592653589793 / 180000.0));
    st.pitch = std::clamp(static_cast<float>(static_cast<double>(ps.pitch_mdeg) * (3.141592653589793 / 180000.0)),
                          -1.42f, 1.42f);
    st.fps_ctrl.health_hp = std::clamp<float>(static_cast<float>(ps.health_hp), 1.0f, st.fps_ctrl.max_health_hp);
    st.fps_ctrl.stamina = std::clamp<float>(static_cast<float>(ps.stamina_ms) * 0.01f, 0.0f, 100.0f);
    st.fps_ctrl.breath_o2_s = std::clamp<float>(static_cast<float>(ps.pulmonary_o2_ms) * 0.001f, 0.0f, 45.0f);
    st.fps_ctrl.body_temp_c = std::clamp<float>(static_cast<float>(ps.body_temp_mC) * 0.001f, 31.5f, 37.4f);
    st.fps_ctrl.wetness = std::clamp<float>(static_cast<float>(ps.wetness_u16) / 655.35f, 0.0f, 100.0f);
    st.fps_ctrl.lamp_oil = std::clamp<float>(static_cast<float>(ps.lamp_oil_mL) * 0.1f, 0.0f, 100.0f);
    st.fps_ctrl.lantern_lit = ps.lantern_lit;
    st.fps_ctrl.safety_lamp_intact = ps.safety_lamp_intact;
    st.fps_ctrl.free_fly = ps.free_fly;
    st.fps_ctrl.flare_count = static_cast<std::uint32_t>(std::max(0, ps.flares));
    st.fps_ctrl.piton_count = static_cast<std::uint32_t>(std::max(0, ps.pitons));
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
    st.fps_ctrl.is_dead = false;
    st.fps_ctrl.vx = st.fps_ctrl.vy = st.fps_ctrl.vz = 0.0f;
    streamer.restore_breadcrumb(ps.has_breadcrumb, ps.breadcrumb_chunk, ps.breadcrumb_mm);
    streamer.sync_world_edits_from_dcal(w, true);
}

bool load_or_create_play_world(const tools::CliArgs& args, const config::RuleStack& rules, const Seed128& seed,
                               world::World& w, bool& loaded_existing_out, bool& has_player_state_out,
                               persistence::PlayerStateSnapshot& player_state_out) {
    const std::string world_path = args.get("world", "");
    const bool create_new = args.has("new");
    loaded_existing_out = false;
    has_player_state_out = false;
    w = world::World::create(seed, rules);

    if (!world_path.empty()) {
        if (create_new && std::filesystem::exists(world_path)) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "world file already exists (omit --new to open existing): " + world_path;
            std::cout << err.to_canonical_json() << "\n";
            return false;
        }
        if (std::filesystem::exists(world_path)) {
            auto sc = persistence::SaveContainer::open_existing(world_path);
            if (!sc) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to open world: " + sc.error().message;
                std::cout << err.to_canonical_json() << "\n";
                return false;
            }
            auto loaded = sc->load_world_snapshot();
            if (!loaded) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to load world snapshot: " + loaded.error().message;
                std::cout << err.to_canonical_json() << "\n";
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
            if (const auto parent = std::filesystem::path(world_path).parent_path(); !parent.empty()) {
                std::error_code ec;
                std::filesystem::create_directories(parent, ec);
            }
            simulation::run_world_genesis(w, rules.identity.history_years);
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, w.Omega.master_seed);
            if (!sc || !sc->save_world_snapshot(w, true)) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to save new world snapshot: " + world_path;
                std::cout << err.to_canonical_json() << "\n";
                return false;
            }
        } else {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "world file does not exist (pass --new to create): " + world_path;
            std::cout << err.to_canonical_json() << "\n";
            return false;
        }
    } else {
        simulation::run_world_genesis(w, rules.identity.history_years);
    }
    return true;
}

void handle_play_quicksave_and_load(const platform::InputState& in, world::World& w,
                                    runtime::InfiniteWorldStreamer& streamer, audio::Mixer& mixer,
                                    const PlaySfxBank& sfx, PlayState& st, float lp_cut) {
    if (in.keys_pressed[0x74]) { // F5 Quick-Save
        const ChunkCoord3D oc = streamer.origin_chunk();
        world::EntityRecord* p_ent = nullptr;
        for (auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                p_ent = &ent;
                break;
            }
        }
        if (!p_ent) {
            w.E.entities.push_back(world::EntityRecord{StableId{1, 1}, world::EntityKind::Player, "player"});
            p_ent = &w.E.entities.back();
        }
        p_ent->pos =
            QuantizedWorldPoint{oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0)),
                                oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0)),
                                oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0))};
        p_ent->health_hp = static_cast<std::int32_t>(std::llround(st.fps_ctrl.health_hp));
        p_ent->lantern_lit = st.fps_ctrl.lantern_lit;

        if (const auto parent = st.save_file_path.parent_path(); !parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }

        const bool file_exists = std::filesystem::exists(st.save_file_path);
        auto sc = file_exists
                      ? persistence::SaveContainer::open_existing(st.save_file_path)
                      : persistence::SaveContainer::create_new(st.save_file_path, w.Omega.world_id, w.Omega.master_seed);
        if (!sc) {
            st.caption = "[QUICKSAVE FAILED] " + sc.error().message;
            return;
        }
        if (file_exists) {
            StableId file_world_id{};
            file_world_id.hi = decode_u64_le(sc->header().world_id);
            file_world_id.lo = decode_u64_le(sc->header().world_id + 8);
            if (file_world_id != w.Omega.world_id) {
                st.caption = "[QUICKSAVE FAILED] Refused to overwrite " + st.save_file_path.filename().string() +
                             " (belongs to a different world_id)!";
                return;
            }
        }
        const auto ps = build_player_state_snapshot(w, streamer, st);
        auto sb = sc->save_world_snapshot(w, true, &ps);
        if (!sb) {
            st.caption = "[QUICKSAVE FAILED] " + sb.error().message;
            return;
        }
        std::error_code sz_ec;
        const auto file_sz = std::filesystem::file_size(st.save_file_path, sz_ec);
        if ((!sz_ec && file_sz > 4u * 1024u * 1024u) || (sb->generation > 0u && (sb->generation % 8u) == 0u)) {
            (void)sc->compact();
        }
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Dialogue, sfx.crystal_chime, 0.82f, 0.0f, lp_cut);
        st.caption = "[QUICKSAVE F5] Transactional V2 snapshot + PlayerState saved to " +
                     st.save_file_path.filename().string() + " (gen " + std::to_string(sb->generation) + ")!";
    }
    if (in.keys_pressed[0x78]) { // F9 Quick-Load
        if (!std::filesystem::exists(st.save_file_path)) {
            st.caption = "[QUICKLOAD FAILED] No save file exists at " + st.save_file_path.string();
            return;
        }
        auto sc = persistence::SaveContainer::open_existing(st.save_file_path);
        if (!sc) {
            st.caption = "[QUICKLOAD FAILED] " + sc.error().message;
            return;
        }
        auto loaded = sc->load_world_snapshot();
        if (!loaded) {
            st.caption = "[QUICKLOAD FAILED] " + loaded.error().message;
            return;
        }
        w = std::move(*loaded);
        auto ps = sc->load_player_state();
        if (ps) {
            restore_player_state_snapshot(*ps, w, streamer, st);
        } else {
            for (const auto& ent : w.E.entities) {
                if (ent.kind == world::EntityKind::Player) {
                    const std::int64_t tcx = floor_div(ent.pos.x_mm, kChunkExtentMm);
                    const std::int64_t tcy = floor_div(ent.pos.y_mm, kChunkExtentMm);
                    const std::int64_t tcz = floor_div(ent.pos.z_mm, kChunkExtentMm);
                    streamer.teleport_to_chunk(tcx, tcy, tcz, st.lx, st.ly, st.lz, true);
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
            streamer.sync_world_edits_from_dcal(w, true);
        }
        st.prev_acoustics_chunk = ChunkCoord3D{999999, 999999, 999999};
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.88f, 0.0f, lp_cut);
        st.caption = "[QUICKLOAD F9] Restored verified V2 snapshot + PlayerState from " +
                     st.save_file_path.filename().string() + "!";
    }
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

// Render-rate camera look + edge-triggered one-shot actions (executed once per rendered frame)
MovementWish process_play_frame_input_and_actions(const platform::InputState& in, world::World& w,
                                                  runtime::InfiniteWorldStreamer& streamer, audio::Mixer& mixer,
                                                  const PlaySfxBank& sfx, PlayState& st, bool recording_replay,
                                                  simulation::ReplaySession& replay_rec, float frame_dt_s,
                                                  float& look_dx, float& look_dy, float& look_dz, float lp_cut) {
    const auto& wk = w.Omega.world_key;
    const auto& bind = w.Omega.rules.presentation.bindings;

    const float dz_norm = std::clamp(static_cast<float>(bind.gamepad_deadzone_u16) / 65535.0f, 0.0f, 0.55f);
    float dyaw_frame = 0.0f, dpitch_frame = 0.0f;
    const float look_y_sign = bind.invert_look_y ? -1.0f : 1.0f;
    const float mouse_sens = 0.0032f * (static_cast<float>(bind.mouse_sensitivity_q8) / 256.0f);
    const float pad_sens = 2.25f * (static_cast<float>(bind.gamepad_look_sensitivity_q8) / 256.0f);
    if (in.keys[0x25]) dyaw_frame -= 1.8f * frame_dt_s;
    if (in.keys[0x27]) dyaw_frame += 1.8f * frame_dt_s;
    if (in.keys[0x26]) dpitch_frame += 1.4f * frame_dt_s * look_y_sign;
    if (in.keys[0x28]) dpitch_frame -= 1.4f * frame_dt_s * look_y_sign;
    if (in.rmb_down || in.mouse_captured) {
        dyaw_frame += in.raw_mouse_dx * mouse_sens;
        dpitch_frame -= in.raw_mouse_dy * mouse_sens * look_y_sign;
    }
    if (in.pad_connected) {
        const float rs_mag = std::hypot(in.pad_rx, in.pad_ry);
        if (rs_mag > dz_norm) {
            const float rs_scale = (rs_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
            dyaw_frame += (in.pad_rx / rs_mag) * rs_scale * pad_sens * frame_dt_s;
            dpitch_frame += (in.pad_ry / rs_mag) * rs_scale * pad_sens * frame_dt_s * look_y_sign;
        }
    }
    st.yaw += dyaw_frame;
    st.pitch = std::clamp(st.pitch + dpitch_frame, -1.42f, 1.42f);
    st.fps_ctrl.view_sway_x += (-std::clamp(dyaw_frame * 0.35f, -0.045f, 0.045f) - st.fps_ctrl.view_sway_x) *
                               std::min(1.0f, frame_dt_s * 12.0f);
    st.fps_ctrl.view_sway_y += (-std::clamp(dpitch_frame * 0.35f, -0.040f, 0.040f) - st.fps_ctrl.view_sway_y) *
                               std::min(1.0f, frame_dt_s * 12.0f);

    look_dx = std::sin(st.yaw) * std::cos(st.pitch);
    look_dy = std::sin(st.pitch);
    look_dz = -std::cos(st.yaw) * std::cos(st.pitch);

    const float fx = std::sin(st.yaw), fz = -std::cos(st.yaw);
    const float rx = std::cos(st.yaw), rz = std::sin(st.yaw);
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
    if (in.keys['Q']) {
        mv.fly_y -= 1.0f;
    }
    if (st.fps_ctrl.free_fly && in.keys[bind.key_interact]) {
        mv.fly_y += 1.0f;
    }

    if (in.pad_connected) {
        const float ls_mag = std::hypot(in.pad_lx, in.pad_ly);
        if (ls_mag > dz_norm) {
            const float ls_scale = (ls_mag - dz_norm) / std::max(1.0f - dz_norm, 0.1f);
            const float nx = (in.pad_lx / ls_mag) * ls_scale;
            const float ny = (in.pad_ly / ls_mag) * ls_scale;
            mv.wish_x += fx * ny + rx * nx;
            mv.wish_z += fz * ny + rz * nx;
        }
    }

    if (in.keys_pressed[platform::Platform::kKeyTab]) st.expanded_radar = !st.expanded_radar;
    if (in.keys_pressed[0xDB] || in.keys_pressed['['])
        st.radar_slice_dy = std::max<std::int64_t>(-2, st.radar_slice_dy - 1);
    if (in.keys_pressed[0xDD] || in.keys_pressed[']'])
        st.radar_slice_dy = std::min<std::int64_t>(2, st.radar_slice_dy + 1);

    if (in.keys_pressed[bind.key_interact] && !st.fps_ctrl.free_fly) {
        const auto ir = streamer.try_interact(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, &st.fps_ctrl);
        if (ir.triggered) {
            st.caption = ir.prompt_or_status;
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

    if (in.keys_pressed[bind.key_hammer] || (in.mouse_captured && in.lmb_pressed) ||
        in.keys_pressed[bind.key_excavate]) {
        const bool excavate = in.keys_pressed[bind.key_excavate];
        const auto hr =
            streamer.strike_survey_hammer(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, excavate, st.fps_ctrl);
        st.caption = hr.report;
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
            st.caption = "[ECHO] Threw magnesium flare — illuminates shafts & dazzles rock-lurkers!";
        } else {
            streamer.throw_flare_or_stone(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, false);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_stone[0], 0.55f, 0.0f, lp_cut);
            st.caption = "[ECHO] Out of flares (Press 3 to forge from Ore) — threw acoustic echo stone!";
        }
    }

    if (in.keys_pressed[bind.key_blaze]) {
        if (in.keys[bind.key_sprint]) {
            st.fps_ctrl.selected_blaze_symbol = static_cast<std::uint8_t>((st.fps_ctrl.selected_blaze_symbol + 1u) % 7u);
            st.caption = std::string("[SURVEY] Selected chalk blaze symbol: ") +
                         runtime::InfiniteWorldStreamer::chalk_blaze_symbol_name(st.fps_ctrl.selected_blaze_symbol);
        } else if (streamer.place_chalk_blaze(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz,
                                              st.fps_ctrl.selected_blaze_symbol)) {
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_stone[0], 0.45f, 0.0f, lp_cut);
            st.caption = std::string("[SURVEY] Marked rock wall with chalk blaze [") +
                         runtime::InfiniteWorldStreamer::chalk_blaze_symbol_name(st.fps_ctrl.selected_blaze_symbol) +
                         "] (Shift+B cycles symbol).";
        }
    }

    if (in.keys_pressed[bind.key_piton]) {
        if (st.fps_ctrl.piton_count > 0u || st.fps_ctrl.free_fly) {
            std::string g_msg;
            std::int32_t* rope_ptr = st.fps_ctrl.free_fly ? nullptr : &st.fps_ctrl.rope_remaining_mm;
            if (streamer.anchor_guideline_piton(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, rope_ptr, &g_msg)) {
                if (!st.fps_ctrl.free_fly) --st.fps_ctrl.piton_count;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.78f, 0.0f, lp_cut);
                st.caption = g_msg.empty() ? "[GUIDELINE] Anchored steel piton & paid out taut 3D guideline cord!" : g_msg;
            } else if (!g_msg.empty()) {
                st.caption = g_msg;
            }
        } else {
            st.caption = "[PITON] No steel pitons remaining — press [3] to field-forge from mined Sulfide Ore!";
        }
    }

    // Gram-conserving Field Crafting & Timber Shoring (Keys 1..4 -> World::Xi recipes & World::Rho, AP8-B2)
    auto can_run_recipe = [&](std::uint8_t recipe_id) -> bool {
        if (w.Xi.holds.empty()) return false;
        const auto& r = simulation::recipes_catalog()[recipe_id];
        const auto& h = w.Xi.holds[0];
        for (std::uint8_t i = 0; i < r.input_count; ++i) {
            if (h.goods_units[r.inputs[i].good_id] < r.inputs[i].count) return false;
        }
        return true;
    };
    if (in.keys_pressed['1'] && !st.fps_ctrl.is_dead) {
        if (st.fps_ctrl.health_hp >= st.fps_ctrl.max_health_hp) {
            st.caption = "[CRAFT 1] Health is already at 100%.";
        } else if (can_run_recipe(10u)) { // recipe.brew_medicine (gram-balanced)
            simulation::RecordedCommand ccmd{};
            ccmd.command_type = "craft";
            ccmd.chunk = streamer.origin_chunk();
            ccmd.arg0 = 0;
            ccmd.arg1 = 10;
            streamer.dispatch_world_command(w, std::move(ccmd));
            if (st.fps_ctrl.collected_flora > 0u) --st.fps_ctrl.collected_flora;
            st.fps_ctrl.health_hp = std::min(st.fps_ctrl.max_health_hp, st.fps_ctrl.health_hp + 35.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_mycelium, 0.70f, 0.0f, lp_cut);
            st.caption = "[CRAFT 1] Brewed gram-conserved Antiseptic Medicine (recipe #10: +35 HP)!";
        } else {
            st.caption =
                "[CRAFT 1] Need rations + sulfur salt + crystal shard in hold stock (harvest Bioluminescent Flora)!";
        }
    }
    if (in.keys_pressed['2'] && !st.fps_ctrl.is_dead) {
        if (can_run_recipe(8u)) { // recipe.press_lamp_oil (gram-balanced: 2 rations -> 1 oil + 1 organic_substrate)
            simulation::RecordedCommand ccmd{};
            ccmd.command_type = "craft";
            ccmd.chunk = streamer.origin_chunk();
            ccmd.arg0 = 0;
            ccmd.arg1 = 8;
            streamer.dispatch_world_command(w, std::move(ccmd));
            if (st.fps_ctrl.collected_flora > 0u) --st.fps_ctrl.collected_flora;
            st.fps_ctrl.lamp_oil = std::min(100.0f, st.fps_ctrl.lamp_oil + 55.0f);
            st.fps_ctrl.lantern_lit = true;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.flare_hiss, 0.55f, 0.0f, lp_cut);
            st.caption = "[CRAFT 2] Pressed gram-conserved Lamp Oil (recipe #8: +55% Oil, Davy Lamp relit)!";
        } else {
            st.caption = "[CRAFT 2] Need 2 fungal rations in hold stock (Press E on Bioluminescent Flora)!";
        }
    }
    if (in.keys_pressed['3'] && !st.fps_ctrl.is_dead) {
        const bool forged_pitons = can_run_recipe(6u);  // recipe.forge_pitons (1 steel_ingot -> 4 climb_piton)
        const bool extracted_sulf = can_run_recipe(9u); // recipe.extract_sulfur (1 ore_lump -> 2 sulfur_salt + 4 slag)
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
            st.caption = "[CRAFT 3] Executed gram-conserved forge/sulfur recipes (#6/#9) for Pitons & Flares!";
        } else {
            st.caption =
                "[CRAFT 3] Need steel ingot or mined Sulfide Ore in hold stock (Press R on ore veins / E on cobbles)!";
        }
    }
    if (in.keys_pressed['4'] && !st.fps_ctrl.is_dead) {
        const bool has_timber = !w.Xi.holds.empty() && w.Xi.holds[0].goods_units[3] > 0;
        if (st.fps_ctrl.piton_count > 0u || has_timber || st.fps_ctrl.free_fly) {
            std::string sh_msg;
            if (streamer.erect_timber_shoring(st.lx, st.ly, st.lz, look_dx, look_dz, &sh_msg)) {
                if (!st.fps_ctrl.free_fly && st.fps_ctrl.piton_count > 0u) --st.fps_ctrl.piton_count;
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_wood, 0.88f, 0.0f, lp_cut);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.65f, 0.0f, lp_cut);
            }
            st.caption = sh_msg;
        } else {
            st.caption = "[CRAFT 4] Need 1 Iron Piton/Pin (Press 3 to forge) to brace a Timber Shoring Post!";
        }
    }
    (void)recording_replay;
    (void)replay_rec;

    handle_play_quicksave_and_load(in, w, streamer, mixer, sfx, st, lp_cut);

    if (in.keys_pressed[bind.key_transit]) {
        st.caption = streamer.inspect_survey_transit(st.lx, st.ly, st.lz, st.yaw, st.pitch);
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.35f, 0.0f, lp_cut);
    }
    // Display persisted subjective Kappa_a parchment maps (chunks, blazes & outdated rumors, AP4-C8)
    if (in.keys_pressed['M']) {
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
            std::string note = shown->annotations.empty() ? std::string("Surveyed passages") : shown->annotations.front();
            st.caption = "[PARCHMENT MAP] " + std::to_string(shown->known_chunks.size()) + " surveyed sectors" +
                         (shown->contains_outdated_drift ? " (OUTDATED DRIFT)" : "") + " | " + note;
        } else {
            st.caption = "[PARCHMENT MAP] No parchment survey maps acquired yet (collect maps with [E]).";
        }
    }
    if (in.keys_pressed[bind.key_breadcrumb] && !st.fps_ctrl.is_dead) {
        const auto bc = streamer.place_checkpoint_breadcrumb(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
        st.caption = bc.message;
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.78f, 0.0f, lp_cut);
    }
    if (in.keys_pressed[bind.key_beacon] && !st.fps_ctrl.is_dead) {
        const auto bs = streamer.toggle_breadcrumb_beacon(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
        st.caption = bs.message;
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.85f, 0.0f, lp_cut);
    }
    if (in.keys_pressed[bind.key_voice]) {
        if (in.keys[bind.key_sprint]) {
            st.prefer_natural_voice = !st.prefer_natural_voice;
        }
        const char* msg =
            st.prefer_natural_voice
                ? "Safety lamp is steady, and the cavern air is clear and breathable."
                : "Klatt formant synthesizer active. Safety lamp is steady, and the cavern air is breathable.";
        auto tts = audio::synthesize_speech_48k(wk, msg, 120, static_cast<std::uint32_t>(st.frame_num),
                                                st.prefer_natural_voice);
        mixer.play_mono(audio::BusId::Dialogue, audio::VoicePriority::Dialogue, std::move(tts.pcm_mono_48k), 0.94f,
                        0.0f, lp_cut);
        st.caption = std::string("[VOICE] [") + tts.backend_tag + "] " + tts.subtitle_text;
    }
    if (st.fps_ctrl.is_dead && in.keys_pressed[bind.key_jump]) {
        streamer.respawn_player(st.lx, st.ly, st.lz, st.fps_ctrl, true);
        st.prev_lx = st.lx;
        st.prev_ly = st.ly;
        st.prev_lz = st.lz;
    }

    if (bind.toggle_crouch && in.keys_pressed[bind.key_crouch]) st.crouch_latched = !st.crouch_latched;
    if (bind.toggle_crawl && in.keys_pressed[bind.key_crawl]) st.crawl_latched = !st.crawl_latched;
    if (bind.toggle_sprint && in.keys_pressed[bind.key_sprint]) st.sprint_latched = !st.sprint_latched;
    if (bind.toggle_climb && in.keys_pressed[bind.key_jump]) st.climb_latched = !st.climb_latched;

    mv.sprint = bind.toggle_sprint ? st.sprint_latched : in.keys[bind.key_sprint];
    mv.crouch = bind.toggle_crouch ? st.crouch_latched : in.keys[bind.key_crouch];
    mv.crawl = bind.toggle_crawl ? st.crawl_latched : in.keys[bind.key_crawl];
    mv.jump = in.keys[bind.key_jump] || (bind.toggle_climb && st.climb_latched);
    return mv;
}

void step_play_fixed_movement(const MovementWish& mv, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                              PlayState& st, float fixed_dt_s) {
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

void sync_play_tiers_and_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D prev_c,
                               ChunkCoord3D cur_c) {
    auto emit_tier = [&](ChunkCoord3D c, world::RealizationTier tier) {
        const auto it = w.Rcal.regions.find(c);
        if (it != w.Rcal.regions.end() && it->second.tier == tier) return;
        simulation::RecordedCommand tcmd{};
        tcmd.command_type = "set_tier";
        tcmd.chunk = c;
        tcmd.arg0 = static_cast<std::int64_t>(tier);
        streamer.dispatch_world_command(w, std::move(tcmd));
    };
    if (prev_c.x != 999999 && prev_c != cur_c) {
        for (std::int64_t dz = -2; dz <= 2; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -2; dx <= 2; ++dx) {
                    const ChunkCoord3D old_c{prev_c.x + dx, prev_c.y + dy, prev_c.z + dz};
                    const std::int64_t dist = std::max(
                        {std::llabs(old_c.x - cur_c.x), std::llabs(old_c.y - cur_c.y), std::llabs(old_c.z - cur_c.z)});
                    if (dist > 2) {
                        emit_tier(old_c, world::RealizationTier::R0);
                    }
                }
            }
        }
    }
    for (std::int64_t dz = -2; dz <= 2; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -2; dx <= 2; ++dx) {
                const ChunkCoord3D c{cur_c.x + dx, cur_c.y + dy, cur_c.z + dz};
                const std::int64_t dist = std::max({std::llabs(dx), std::llabs(dy), std::llabs(dz)});
                const auto tier = (dist <= 1) ? world::RealizationTier::R4 : world::RealizationTier::R3;
                emit_tier(c, tier);
            }
        }
    }
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                streamer.sync_chunk_to_world(w, ChunkCoord3D{cur_c.x + dx, cur_c.y + dy, cur_c.z + dz});
            }
        }
    }
    const auto plan = streamer.ensure_plan(cur_c.x, cur_c.y, cur_c.z);
    if (plan) {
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
}

// Executed strictly inside ClockSession's 20 Hz fixed-step pre-step callback (ClockSession steps w after this returns).
runtime::LocalEnvironmentSample step_play_world_and_audio(world::World& w, runtime::InfiniteWorldStreamer& streamer,
                                                          audio::Mixer& mixer, const PlaySfxBank& sfx, PlayState& st,
                                                          bool offscreen, bool recording_replay,
                                                          simulation::ReplaySession& replay_rec,
                                                          std::uint64_t sim_step_index, float fixed_dt_s,
                                                          float lp_cut) {
    const auto& wk = w.Omega.world_key;
    const auto& pres = w.Omega.rules.presentation;

    streamer.sync_world_edits_from_dcal(w, false);

    float proj_imp = 0.0f;
    bool proj_splash = false;
    runtime::LivingWorldAudioEvents ev{};
    streamer.step_living_entities(st.lx, st.ly, st.lz, st.fps_ctrl, fixed_dt_s, &proj_imp, &proj_splash, &ev, st.yaw);
    const auto env = streamer.sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);

    if (env.o2_pct < 10.0f) {
        streamer.apply_player_damage(st.fps_ctrl, 8.5f * fixed_dt_s, "Chokedamp CO2 asphyxiation (<10% O2)");
    }
    if (st.fps_ctrl.just_died_this_frame) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.95f, 0.0f, 950.0f);
        st.caption = "[FALLEN!] " + st.fps_ctrl.last_death_cause + " — Respawning at Checkpoint!";
    } else if (st.fps_ctrl.just_respawned_this_frame) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.crystal_chime, 0.88f, 0.0f, lp_cut);
        st.caption = streamer.has_checkpoint_breadcrumb()
                         ? "[RESPAWNED] Restored to 100% Health at your Checkpoint Breadcrumb!"
                         : "[RESPAWNED] Restored to 100% Health at Sanctum Checkpoint (0,0,0)!";
    }

    const float flicker_cap = std::clamp(static_cast<float>(pres.flicker_cap_u16) / 65535.0f, 0.0f, 0.08f);
    if (env.lamp_choked && st.fps_ctrl.lantern_lit) {
        st.fps_ctrl.lantern_lit = false;
        st.caption = "[GAS] CHOKEDAMP! O2 below 12.5% in floor sump — Davy Safety Lamp extinguished!";
    }
    if (ev.firedamp_deflagration) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.blast, 1.0f, 0.0f, 6500.0f);
        st.caption = "[GAS] FIREDAMP DEFLAGRATION! Open flare ignited ceiling CH4 pocket!";
    }
    // Piezoelectric quartz luminescence flashes driven strictly by piezo_active + MicroTremor/rockburst (§6.3, AP3-A2)
    // and authoritative Psi precursor-pop / rockburst spall acoustic events (§8.3, AP4-C5)
    const ChunkCoord3D cur_c = streamer.origin_chunk();
    if (auto pit = w.Psi.chunks.find(cur_c); pit != w.Psi.chunks.end()) {
        if (pit->second.rockburst_this_tick) {
            pit->second.rockburst_this_tick = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.blast, 0.88f, 0.0f, lp_cut);
            st.caption = "[ROCKBURST!] High-stress brittle rock spalled violently from the crown!";
        } else if (pit->second.precursor_pop_this_tick) {
            pit->second.precursor_pop_this_tick = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.rock_pop, 0.72f, 0.0f, lp_cut);
            st.caption = "[STRESS] Sharp rock precursor pop overhead (Hoek-Brown SF 1.00..1.25) — shore with [U]!";
        }
    }
    if (streamer.should_trigger_piezo_flash(w, cur_c)) {
        st.piezo_flash = flicker_cap;
        if (auto pit = w.Psi.chunks.find(cur_c); pit != w.Psi.chunks.end() && pit->second.last_tremor_active) {
            pit->second.last_tremor_active = false;
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact, 0.78f, 0.0f, 360.0f);
            st.caption = "[TREMOR] Micro-tremor shear slip triggered piezoelectric luminescence on quartz walls!";
        }
    } else {
        st.piezo_flash = std::min(flicker_cap, std::max(0.0f, st.piezo_flash - fixed_dt_s * 1.8f));
    }

    if (ev.player_attacked) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar,
                                   0.95f, 84.0f, ev.predator_pos_mm, lp_cut);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact,
                                   0.85f, 82.0f, ev.predator_pos_mm, lp_cut);
        char abuf[128];
        std::snprintf(abuf, sizeof(abuf),
                      "[AMBUSH!] Subterranean predator struck you (-%.0f HP)! Swing Hammer (H/LMB)!", ev.attack_damage);
        st.caption = abuf;
    } else if (ev.predator_shriek) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.stalker_roar,
                                   0.82f, 82.0f, ev.predator_pos_mm, lp_cut);
        st.caption = "[PREDATOR!] Blind Echo Stalker heard your noise — crouch (C) or ready hammer!";
    } else if (!ev.predator_mimic_speech.empty() && !offscreen) {
        auto mimic = audio::synthesize_speech_48k(wk, ev.predator_mimic_speech, 94,
                                                  static_cast<std::uint32_t>(st.frame_num), st.prefer_natural_voice);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Ambience, audio::VoicePriority::Sfx,
                                   std::move(mimic.pcm_mono_48k), 0.56f, 74.0f, ev.predator_pos_mm,
                                   std::min(lp_cut, 2600.0f));
    }

    if (ev.trap_triggered) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.piton, 0.92f,
                                   80.0f, ev.trap_pos_mm, lp_cut);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.hard_impact,
                                   0.78f, 78.0f, ev.trap_pos_mm, lp_cut);
        st.caption = "[TRAP!] Stepped on protruding 35 mm pressure plate (-20 HP)! Crouch (C) or press [E] to wedge!";
    }
    st.hoist_sfx_cd = std::max(0.0f, st.hoist_sfx_cd - fixed_dt_s);
    if (ev.hoist_moving && st.hoist_sfx_cd <= 0.0f) {
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Ambient, sfx.cart_roll,
                                   0.42f, 74.0f, ev.hoist_pos_mm, lp_cut);
        st.hoist_sfx_cd = 0.55f;
    }
    st.surge_sfx_cd = std::max(0.0f, st.surge_sfx_cd - fixed_dt_s);
    if (ev.water_surge_active && st.surge_sfx_cd <= 0.0f) {
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.wade_slosh, 0.40f, 0.0f, lp_cut);
        st.surge_sfx_cd = 0.45f;
    }
    if (ev.fauna_call && !offscreen) {
        const auto& fclip = (ev.fauna_species_idx == 10u) ? sfx.bat_sonar : sfx.cricket;
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Ambience, audio::VoicePriority::Ambient, fclip,
                                   0.34f, 68.0f, ev.fauna_pos_mm, lp_cut);
    }
    if (ev.stepped_mycelium) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.step_mycelium, 0.55f, 0.0f, lp_cut);
        st.caption = "[ROCK-STRESS] Stepped on conductive rhizomorph web — seismic pulse sent 20 m!";
    }
    if (ev.prop_impact_mps > 2.2f) {
        const float g_pr = std::clamp(ev.prop_impact_mps * 0.11f, 0.22f, 0.85f);
        const auto& pclip = (ev.prop_impact_mat == 3u)
                                ? sfx.iron_gate
                                : ((ev.prop_impact_mat == 2u) ? sfx.step_wood : sfx.step_stone[st.step_cycle++ & 3u]);
        play_diffracted_positional(streamer, mixer, st, audio::BusId::Sfx, audio::VoicePriority::Sfx, pclip, g_pr,
                                   74.0f, ev.prop_pos_mm, lp_cut);
    }

    if (proj_splash) {
        mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, sfx.wade_slosh, 0.65f, 0.0f, lp_cut);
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
        st.caption = wbuf;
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
            st.caption = ibuf;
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
            const float step_db_gain =
                0.34f * std::pow(10.0f, static_cast<float>(st.fps_ctrl.footstep_db - 44) / 20.0f);
            mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Ambient, clip,
                            std::clamp(step_db_gain, 0.04f, 0.72f), 0.0f, lp_cut);
        }
    }

    if (!offscreen) {
        // Schedule all 7 environment-appropriate NHPP ambience families (Hydrology, Airflow, Ecology, Settlement,
        // Machinery, Fire, Geology) based on live local chunk archetype & environment (§14.1, AP6-D31)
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
            const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.8f;
            const std::size_t di = static_cast<std::size_t>(st.nhpp_rng & 3u);
            mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, sfx.drips[di],
                            0.18f + 0.16f * st.next_nhpp_u01(), az, lp_cut);
            st.drip_timer_s = 1.4f + st.next_nhpp_u01() * 4.2f;
        }
        st.geology_timer_s -= fixed_dt_s;
        if (st.geology_timer_s <= 0.0f) {
            const float az = (st.next_nhpp_u01() * 2.0f - 1.0f) * 2.9f;
            const bool shaft_event = (st.next_nhpp_u01() > 0.55f);
            mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient,
                            shaft_event ? sfx.shaft_moan : sfx.rock_pop, 0.16f, az, 4800.0f);
            st.geology_timer_s = (env.safety_factor < 1.35f ? 3.5f : 8.5f) + st.next_nhpp_u01() * 9.0f;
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
        if (st.music_timer_s <= 0.0f) {
            const ChunkCoord3D music_c = streamer.origin_chunk();
            if (!w.S.chunks.count(music_c)) {
                streamer.sync_chunk_to_world(w, music_c);
            }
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
            st.music_timer_s = std::clamp(640.0f / static_cast<float>(std::max<std::uint16_t>(60u, cprof.base_tempo_bpm)),
                                          6.2f, 8.6f);
        }
    }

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
        streamer.dispatch_world_command(w, std::move(ps_cmd));
    }

    const ChunkCoord3D pre_oc = streamer.origin_chunk();
    streamer.update_player(st.lx, st.ly, st.lz, st.fps_ctrl.vx, st.fps_ctrl.vy, st.fps_ctrl.vz, offscreen);
    const ChunkCoord3D post_oc = streamer.origin_chunk();
    if (post_oc != pre_oc) {
        st.prev_lx -= static_cast<float>(post_oc.x - pre_oc.x) * 32.768f;
        st.prev_ly -= static_cast<float>(post_oc.y - pre_oc.y) * 32.768f;
        st.prev_lz -= static_cast<float>(post_oc.z - pre_oc.z) * 32.768f;
    }
    if (post_oc != st.prev_acoustics_chunk) {
        const ChunkCoord3D prev_c = st.prev_acoustics_chunk;
        st.prev_acoustics_chunk = post_oc;
        streamer.sync_chunk_to_world(w, post_oc);
        if (auto pit = w.Psi.chunks.find(post_oc); pit != w.Psi.chunks.end()) {
            mixer.configure_cavern_acoustics(pit->second.volume_m3, pit->second.surface_area_m2,
                                             pit->second.mean_absorption);
        }
        sync_play_tiers_and_grids(w, streamer, prev_c, st.prev_acoustics_chunk);
    }
    if (recording_replay && sim_step_index > 0u && (sim_step_index % 2u) == 0u) {
        replay_rec.checkpoints.push_back(simulation::ReplayCheckpoint{w.Omega.now, w.compute_authoritative_hash()});
    }
    return env;
}

void build_play_hud(render::HudCanvas& hud, std::uint32_t width, std::uint32_t height, const world::World& w,
                    runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                    const runtime::LocalEnvironmentSample& env, const simulation::SafetyLampReading& lamp,
                    const PlayState& st, float look_dx, float look_dy, float look_dz) {
    const auto& pres = w.Omega.rules.presentation;
    const float ui_sc = std::clamp(static_cast<float>(pres.ui_scale_q8) / 256.0f, 1.0f, 1.75f);
    const float max_hud_w = std::max(320.0f, static_cast<float>(width) - 24.0f);

    const char* lamp_badge =
        (!st.fps_ctrl.lantern_lit || lamp.flame_extinguished || env.lamp_choked)
            ? "LAMP:OUT[X]"
            : (lamp.explosive_envelope ? "LAMP:LEL[!!]"
                                       : ((lamp.methane_halo_q16 > 0 || env.ch4_halo > 0.18f)
                                              ? "LAMP:HALO[^]"
                                              : (lamp.flame_dim_red ? "LAMP:LOW-O2[v]" : "LAMP:OK[*]")));
    const std::int64_t depth_m = -static_cast<std::int64_t>(streamer.origin_chunk().y * 32.768f + st.ly);
    const char* stance_str =
        st.fps_ctrl.free_fly
            ? "FLY"
            : (st.fps_ctrl.diving
                   ? "DIVE"
                   : (st.fps_ctrl.swimming
                          ? "SWIM"
                          : (st.fps_ctrl.climbing
                                 ? "CLIMB"
                                 : (st.fps_ctrl.crawling
                                        ? "CRAWL"
                                        : (st.fps_ctrl.crouching ? "CROUCH"
                                                                 : (st.fps_ctrl.grounded ? "WALK" : "FALL"))))));
    char top_bar[320];
    const std::string_view arch_label = runtime::chunk_archetype_display_name(cur_plan.archetype, pres.locale);
    std::snprintf(top_bar, sizeof(top_bar),
                  "CHUNK (%lld,%lld,%lld) | %lldM | %.*s | %s | HP %.0f%% | O2 %.0fs | %s | CH4 %d.%d%%",
                  static_cast<long long>(streamer.origin_chunk().x), static_cast<long long>(streamer.origin_chunk().y),
                  static_cast<long long>(streamer.origin_chunk().z), static_cast<long long>(depth_m),
                  static_cast<int>(arch_label.size()), arch_label.data(), stance_str, st.fps_ctrl.health_hp,
                  st.fps_ctrl.breath_o2_s, lamp_badge, lamp.ch4_permille / 10, lamp.ch4_permille % 10);

    const int rad_r_est = st.expanded_radar ? 3 : 2;
    const float rad_cell_est = st.expanded_radar ? 26.0f : 22.0f;
    const float rad_w_est = std::max(static_cast<float>(2 * rad_r_est + 1) * rad_cell_est + 16.0f, 184.0f);
    const float rad_left = static_cast<float>(width) - rad_w_est - 14.0f;

    const float top_h = 34.0f * ui_sc;
    const float top_w = std::min(max_hud_w, std::min(1068.0f * ui_sc, std::max(320.0f, rad_left - 24.0f)));
    hud.add_rect(12.0f, 12.0f, top_w, top_h, 0.04f, 0.06f, 0.10f, 0.80f);
    hud.add_rect_outline(12.0f, 12.0f, top_w, top_h, 1.0f, 0.34f, 0.56f, 0.74f, 0.85f);
    hud.add_text(22.0f, 12.0f + 8.0f * ui_sc, 1.08f * ui_sc, top_bar, 0.94f, 0.97f, 1.0f, 1.0f);

    const float row2_y = 18.0f + top_h;
    const float row2_h = 22.0f * ui_sc;
    const float hp_w = 240.0f * ui_sc;
    const float hp_frac = std::clamp(st.fps_ctrl.health_hp / std::max(1.0f, st.fps_ctrl.max_health_hp), 0.0f, 1.0f);
    hud.add_rect(12.0f, row2_y, hp_w, row2_h, 0.06f, 0.05f, 0.07f, 0.84f);
    const float h_r = (hp_frac < 0.5f) ? 0.95f : (0.95f - (hp_frac - 0.5f) * 1.4f);
    const float h_g = (hp_frac > 0.5f) ? 0.86f : (hp_frac * 1.6f);
    hud.add_rect(14.0f, row2_y + 2.0f, (hp_w - 4.0f) * hp_frac, row2_h - 4.0f, h_r, h_g, 0.28f, 0.92f);
    hud.add_rect_outline(12.0f, row2_y, hp_w, row2_h, 1.0f, 0.75f, 0.78f, 0.82f, 0.85f);

    char bc_bar[160];
    if (streamer.is_breadcrumb_beacon_active()) {
        std::snprintf(bc_bar, sizeof(bc_bar), "BEACON ON [X]: %.1fm TO BREADCRUMB",
                      streamer.active_beacon_distance_m());
    } else if (streamer.has_checkpoint_breadcrumb()) {
        std::snprintf(bc_bar, sizeof(bc_bar), "BREADCRUMB SET [K] | PRESS [X] FOR BEACON");
    } else {
        std::snprintf(bc_bar, sizeof(bc_bar), "PRESS [K] LEAVE BREADCRUMB | [X] BEACON");
    }
    const float bc_x = 20.0f + hp_w;
    const float bc_w = std::min(440.0f * ui_sc, std::max(120.0f, max_hud_w - bc_x));
    hud.add_rect(bc_x, row2_y, bc_w, row2_h, 0.03f, 0.07f, 0.10f, 0.82f);
    hud.add_rect_outline(bc_x, row2_y, bc_w, row2_h, 1.0f, 0.30f, 0.88f, 0.76f, 0.85f);
    hud.add_text(bc_x + 8.0f, row2_y + 4.0f * ui_sc, 1.00f * ui_sc, bc_bar, 0.78f, 0.98f, 0.92f, 1.0f);

    const float row3_y = row2_y + row2_h + 4.0f;
    char kit_bar[240];
    std::snprintf(
        kit_bar, sizeof(kit_bar),
        "OIL %.0f%% | STAM %.0f%% | %.1fC%s | SF %.2f | FLORA %u ORE %u PITON %u FLARE %u | [1-4] Craft/Shore",
        st.fps_ctrl.lamp_oil, st.fps_ctrl.stamina, st.fps_ctrl.body_temp_c,
        (st.fps_ctrl.wetness > 25.0f ? "[WET]" : ""), env.safety_factor, st.fps_ctrl.collected_flora,
        st.fps_ctrl.collected_ore, st.fps_ctrl.piton_count, st.fps_ctrl.flare_count);
    const float kit_w = std::min(max_hud_w, 920.0f * ui_sc);
    hud.add_rect(12.0f, row3_y, kit_w, row2_h, 0.04f, 0.06f, 0.09f, 0.80f);
    hud.add_rect_outline(12.0f, row3_y, kit_w, row2_h, 1.0f, 0.56f, 0.52f, 0.34f, 0.78f);
    hud.add_text(20.0f, row3_y + 4.0f * ui_sc, 1.00f * ui_sc, kit_bar, 0.92f, 0.88f, 0.74f, 1.0f);
    if (pres.locale != "en") {
        const float loc_y = row3_y + row2_h + 4.0f;
        hud.add_rect(12.0f, loc_y, 320.0f * ui_sc, row2_h, 0.05f, 0.07f, 0.11f, 0.84f);
        hud.add_text(20.0f, loc_y + 3.0f * ui_sc, 1.05f * ui_sc, text::localize_string(pres.locale, "ui.new_world"),
                     0.98f, 0.88f, 0.54f, 1.0f);
    }

    // Top-Right Multi-Slice Subterranean Survey Radar & Magnetic/Gyro Compass
    {
        const int rad_r = st.expanded_radar ? 3 : 2;
        const int side = 2 * rad_r + 1;
        const float cell_px = st.expanded_radar ? 26.0f : 22.0f;
        const float grid_w = static_cast<float>(side) * cell_px;
        const float map_w = std::max(grid_w + 16.0f, 184.0f);
        const float map_h = grid_w + 46.0f;
        const float mx0 = static_cast<float>(width) - map_w - 14.0f;
        const float my0 = 12.0f;
        const float grid_x0 = mx0 + (map_w - grid_w) * 0.5f;
        hud.add_rect(mx0, my0, map_w, map_h, 0.03f, 0.05f, 0.08f, 0.84f);
        hud.add_rect_outline(mx0, my0, map_w, map_h, 1.2f, 0.34f, 0.62f, 0.78f, 0.88f);

        float gyro_deg = std::fmod(st.yaw * (180.0f / 3.14159265f), 360.0f);
        if (gyro_deg < 0.0f) gyro_deg += 360.0f;
        float mag_deg = std::fmod(gyro_deg + env.compass_dev_deg + 360.0f, 360.0f);
        char rhead[80];
        std::snprintf(rhead, sizeof(rhead), "RADAR dY=%+lld | MAG %.0f", static_cast<long long>(st.radar_slice_dy),
                      mag_deg);
        hud.add_text(mx0 + 6.0f, my0 + 6.0f, 0.90f, rhead, 0.76f, 0.94f, 1.0f, 1.0f);

        const auto snap = streamer.map_snapshot(rad_r, st.radar_slice_dy);
        for (std::size_t idx_m = 0; idx_m < snap.size(); ++idx_m) {
            const int gx_i = static_cast<int>(idx_m) % side;
            const int gz_i = static_cast<int>(idx_m) / side;
            const auto& ce = snap[idx_m];
            const float tx = grid_x0 + static_cast<float>(gx_i) * cell_px;
            const float ty = my0 + 24.0f + static_cast<float>(gz_i) * cell_px;
            float cr = 0.16f, cg = 0.20f, cb = 0.24f;
            if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                cr = 0.48f;
                cg = 0.42f;
                cb = 0.20f;
            } else if (ce.archetype == runtime::ChunkArchetype::AncientDungeon) {
                cr = 0.42f;
                cg = 0.36f;
                cb = 0.24f;
            } else if (ce.archetype == runtime::ChunkArchetype::DelverMine) {
                cr = 0.38f;
                cg = 0.28f;
                cb = 0.18f;
            } else if (ce.has_water) {
                cr = 0.12f;
                cg = 0.38f;
                cb = 0.48f;
            } else if (ce.archetype == runtime::ChunkArchetype::CrystalRift ||
                       ce.archetype == runtime::ChunkArchetype::SeleniteGeode) {
                cr = 0.24f;
                cg = 0.34f;
                cb = 0.52f;
            }
            hud.add_rect(tx + 1.0f, ty + 1.0f, cell_px - 2.0f, cell_px - 2.0f, cr, cg, cb, ce.resident ? 0.92f : 0.45f);
            if (ce.portal_n) hud.add_rect(tx + cell_px * 0.42f, ty, cell_px * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f, 0.9f);
            if (ce.portal_s)
                hud.add_rect(tx + cell_px * 0.42f, ty + cell_px - 3.0f, cell_px * 0.16f, 3.0f, 0.75f, 0.90f, 0.95f,
                             0.9f);
            if (ce.portal_w) hud.add_rect(tx, ty + cell_px * 0.42f, 3.0f, cell_px * 0.16f, 0.75f, 0.90f, 0.95f, 0.9f);
            if (ce.portal_e)
                hud.add_rect(tx + cell_px - 3.0f, ty + cell_px * 0.42f, 3.0f, cell_px * 0.16f, 0.75f, 0.90f, 0.95f,
                             0.9f);
            if (ce.portal_down) hud.add_rect(tx + 2.0f, ty + 4.0f, 6.0f, 2.0f, 0.98f, 0.58f, 0.24f, 0.98f);
            if (ce.portal_up) {
                hud.add_rect(tx + cell_px - 8.0f, ty + 4.0f, 6.0f, 2.0f, 0.38f, 0.98f, 0.72f, 0.98f);
                hud.add_rect(tx + cell_px - 6.0f, ty + 2.0f, 2.0f, 6.0f, 0.38f, 0.98f, 0.72f, 0.98f);
            }
            if (ce.archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                hud.add_rect_outline(tx + cell_px * 0.26f, ty + cell_px * 0.26f, cell_px * 0.48f, cell_px * 0.48f, 1.2f,
                                     1.0f, 0.88f, 0.42f, 0.95f);
            }
            if (ce.gas_hazard) hud.add_rect(tx + 3.0f, ty + cell_px - 7.0f, 2.0f, 5.0f, 1.0f, 0.36f, 0.32f, 0.95f);
            if (gx_i == rad_r && gz_i == rad_r && st.radar_slice_dy == 0) {
                hud.add_rect(tx + cell_px * 0.36f, ty + cell_px * 0.36f, cell_px * 0.28f, cell_px * 0.28f, 1.0f, 0.95f,
                             0.32f, 1.0f);
            }
        }
        hud.add_text(mx0 + 6.0f, my0 + map_h - 15.0f, 0.78f, "[ / ] SLICE | TAB ZOOM", 0.68f, 0.82f, 0.90f, 0.95f);
    }

    if (st.fps_ctrl.damage_flash_s > 0.01f || st.fps_ctrl.is_dead) {
        const float a_fl = st.fps_ctrl.is_dead ? 0.52f : (st.fps_ctrl.damage_flash_s * 0.34f);
        hud.add_rect(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.72f, 0.06f, 0.06f, a_fl);
    }
    if (st.fps_ctrl.is_dead) {
        const float bx_d = static_cast<float>(width) * 0.5f - 290.0f;
        const float by_d = static_cast<float>(height) * 0.5f - 36.0f;
        hud.add_rect(bx_d, by_d, 580.0f, 72.0f, 0.08f, 0.02f, 0.03f, 0.92f);
        hud.add_rect_outline(bx_d, by_d, 580.0f, 72.0f, 2.0f, 0.96f, 0.28f, 0.24f, 0.95f);
        hud.add_text(bx_d + 24.0f, by_d + 18.0f, 1.32f, "YOU HAVE FALLEN IN THE DEEP", 1.0f, 0.48f, 0.42f, 1.0f);
        hud.add_text(bx_d + 24.0f, by_d + 44.0f, 1.05f, "RESPAWNING AT CHECKPOINT BREADCRUMB...", 0.95f, 0.88f, 0.78f,
                     1.0f);
    }

    const float cx_px = static_cast<float>(width) * 0.5f;
    const float cy_px = static_cast<float>(height) * 0.5f;
    hud.add_rect(cx_px - 5.0f, cy_px - 1.0f, 10.0f, 2.0f, 0.95f, 0.88f, 0.65f, 0.72f);
    hud.add_rect(cx_px - 1.0f, cy_px - 5.0f, 2.0f, 10.0f, 0.95f, 0.88f, 0.65f, 0.72f);
    const std::string prompt = streamer.peek_interaction_prompt(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz);
    if (!prompt.empty()) {
        hud.add_rect(cx_px - 230.0f, cy_px + 22.0f, 460.0f, 28.0f, 0.03f, 0.06f, 0.10f, 0.82f);
        hud.add_rect_outline(cx_px - 230.0f, cy_px + 22.0f, 460.0f, 28.0f, 1.0f, 0.90f, 0.72f, 0.32f, 0.90f);
        hud.add_text(cx_px - 218.0f, cy_px + 29.0f, 1.08f, prompt, 1.0f, 0.92f, 0.62f, 1.0f);
    }

    const float cap_h = 32.0f * ui_sc;
    const float cap_w = std::min(max_hud_w, 960.0f * ui_sc);
    const float cap_y = static_cast<float>(height) - cap_h - 12.0f;
    hud.add_rect(12.0f, cap_y, cap_w, cap_h, 0.03f, 0.05f, 0.08f, 0.82f);
    hud.add_text(22.0f, cap_y + 8.0f * ui_sc, 1.12f * ui_sc, st.caption, 0.92f, 0.88f, 0.62f, 1.0f);
}

void render_play_frame(render::VulkanRenderer& vk, const render::RendererInitOptions& ropts, const world::World& w,
                       runtime::InfiniteWorldStreamer& streamer, const runtime::ChunkPlan& cur_plan,
                       const runtime::LocalEnvironmentSample& env, const PlayState& st, text::GlyphAtlas512& atlas,
                       float time_s, float interp_alpha, float look_dx, float look_dy, float look_dz) {
    const float a = std::clamp(interp_alpha, 0.0f, 1.0f);
    const float r_lx = st.prev_lx + (st.lx - st.prev_lx) * a;
    const float r_ly = st.prev_ly + (st.ly - st.prev_ly) * a;
    const float r_lz = st.prev_lz + (st.lz - st.prev_lz) * a;

    render::HudCanvas hud(ropts.width, ropts.height, &atlas);
    simulation::SafetyLampReading lamp{};
    if (auto git = w.Hcal.gas_grids.find(streamer.origin_chunk()); git != w.Hcal.gas_grids.end()) {
        lamp = simulation::sample_spatial_gas_lamp(git->second, r_lx, streamer.last_breathing_gas_zone(), r_lz);
    } else if (!w.Hcal.chambers.empty()) {
        lamp = simulation::evaluate_safety_lamp(w.Hcal.chambers[0], streamer.last_breathing_gas_zone());
    }
    build_play_hud(hud, ropts.width, ropts.height, w, streamer, cur_plan, env, lamp, st, look_dx, look_dy, look_dz);
    vk.upload_glyph_atlas(atlas);

    const float horiz_spd = std::sqrt(st.fps_ctrl.vx * st.fps_ctrl.vx + st.fps_ctrl.vz * st.fps_ctrl.vz);
    const float bob_y = (st.fps_ctrl.grounded && !st.fps_ctrl.free_fly)
                            ? std::sin(st.fps_ctrl.walk_bob_phase) * std::min(0.038f, horiz_spd * 0.008f)
                            : 0.0f;
    const float cam_y = r_ly - st.fps_ctrl.camera_dip_m + bob_y;
    const auto proj =
        render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) / static_cast<float>(ropts.height));
    const auto view =
        render::make_look_at(r_lx, cam_y, r_lz, r_lx + look_dx, cam_y + look_dy, r_lz + look_dz,
                             std::sin(st.fps_ctrl.camera_roll_rad), std::cos(st.fps_ctrl.camera_roll_rad), 0.0f);
    const auto mvp = render::mul_mat4(proj, view);

    render::RenderFrameDesc frame{};
    const float ch4_halo = std::max(static_cast<float>(lamp.methane_halo_q16) / 65536.0f, env.ch4_halo);
    const float total_silt = std::clamp(st.fps_ctrl.dynamic_silt_turbidity, 0.0f, 1.0f);
    streamer.build_render_scene(time_s, r_lx, cam_y, r_lz, ch4_halo, st.piezo_flash, total_silt, 0.0f,
                                frame.world_vertices, frame.world_indices, frame.lights, &frame.shadow_index_count,
                                &mvp, st.fps_ctrl.free_fly ? nullptr : &st.fps_ctrl, st.yaw, st.pitch);

    frame.push.mvp = mvp;
    frame.push.camera_pos_mode = {r_lx, cam_y, r_lz, 1.0f};
    const float lamp_r = st.fps_ctrl.lantern_lit ? (st.fps_ctrl.diving ? 13.5f : 18.5f) : 2.8f;
    frame.push.light_pos_radius = {r_lx + 0.28f * std::cos(st.yaw), cam_y - 0.18f, r_lz + 0.28f * std::sin(st.yaw),
                                   lamp_r};
    if (st.fps_ctrl.diving) {
        const std::int32_t silt_q16 = static_cast<std::int32_t>(std::lround(total_silt * 121242.0f));
        const float fog_d = physics::silt_turbidity_to_underwater_fog_density(silt_q16);
        frame.push.fog_color_density = {0.015f, 0.085f, 0.095f, fog_d};
        frame.push.key_color_shade = {0.58f, 0.92f, 0.88f, 0.0f};
    } else {
        frame.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.024f};
        frame.push.key_color_shade = {st.fps_ctrl.lantern_lit ? 1.0f : 0.24f, st.fps_ctrl.lantern_lit ? 0.78f : 0.28f,
                                      st.fps_ctrl.lantern_lit ? 0.48f : 0.36f, 0.0f};
    }
    frame.hud_vertices = hud.vertices();
    frame.render_shadows = w.Omega.rules.presentation.shadows_enabled && st.fps_ctrl.lantern_lit;
    (void)vk.render_frame(frame);
}

int run_play(const tools::CliArgs& args) {
    ScopedDeterministicFp fp;
    release_support::install_crash_handlers("crash_reports");
    const std::string preset = args.get("preset", "default");
    if (!config::is_valid_rule_preset(preset)) return emit_game_cli_error("invalid preset: " + preset);

    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_game_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;

    const bool no_gpu = args.has("no-gpu");
    const bool offscreen = args.has("offscreen") || no_gpu;
    const auto max_frames_res = args.try_get_i64("frames", offscreen ? 4 : 0);
    if (!max_frames_res || *max_frames_res < 0) {
        return emit_game_cli_error(!max_frames_res ? max_frames_res.error().message : "frames must be >= 0");
    }
    const std::int64_t max_frames = *max_frames_res;
    const auto w_res = args.try_get_i64("width", offscreen ? 1280 : 1440);
    const auto h_res = args.try_get_i64("height", offscreen ? 720 : 900);
    if (!w_res || !h_res) return emit_game_cli_error(!w_res ? w_res.error().message : h_res.error().message);
    const std::uint32_t req_w = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*w_res, 320, 3840));
    const std::uint32_t req_h = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*h_res, 240, 2160));
    const bool has_capture_time = args.has("capture-time");
    const auto ct_res = args.try_get_f64("capture-time", 2.5);
    if (!ct_res) return emit_game_cli_error(ct_res.error().message);
    const float capture_time_s = has_capture_time ? static_cast<float>(*ct_res) : 0.0f;

    const auto threads_res = args.try_get_i64("threads", 0);
    if (!threads_res || *threads_res < 0 || *threads_res > 64) {
        return emit_game_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
    }
    const std::uint32_t sim_threads = static_cast<std::uint32_t>(*threads_res);

    const auto chunk_res = args.try_get_chunk({0, 0, 0});
    if (!chunk_res) return emit_game_cli_error(chunk_res.error().message);
    const auto dx_res = args.try_get_f64("dx", 0.0);
    const auto dy_res = args.try_get_f64("dy", 0.0);
    const auto dz_res = args.try_get_f64("dz", 0.0);
    const auto yaw_res = args.try_get_f64("yaw-deg", 0.0);
    const auto pitch_res = args.try_get_f64("pitch-deg", -3.0);
    if (!dx_res) return emit_game_cli_error(dx_res.error().message);
    if (!dy_res) return emit_game_cli_error(dy_res.error().message);
    if (!dz_res) return emit_game_cli_error(dz_res.error().message);
    if (!yaw_res) return emit_game_cli_error(yaw_res.error().message);
    if (!pitch_res) return emit_game_cli_error(pitch_res.error().message);

    auto rules_res = config::resolve_rule_stack(preset, seed);
    if (!rules_res) return 2;
    if (!apply_cli_presentation_overrides(args, *rules_res)) return 2;

    world::World w{};
    bool loaded_existing_world = false;
    bool loaded_player_state = false;
    persistence::PlayerStateSnapshot init_player_state{};
    if (!load_or_create_play_world(args, *rules_res, seed, w, loaded_existing_world, loaded_player_state,
                                   init_player_state))
        return 2;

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
        wcfg.width = req_w;
        wcfg.height = req_h;
        wcfg.video = true;
        if (!plat.init(wcfg)) return 1;
        std::cerr << "[ISLWE] platform_backend=" << platform::window_backend_name(plat.native_handle().backend) << "\n";
    }

    render::VulkanRenderer vk;
    render::RendererInitOptions ropts{};
    ropts.width = offscreen ? req_w : plat.width();
    ropts.height = offscreen ? req_h : plat.height();
    ropts.offscreen = offscreen;
    ropts.shadow_cubemap_size = w.Omega.rules.presentation.shadow_cubemap_size;
    ropts.window = plat.native_handle();
    if (!no_gpu) {
        if (!vk.init(ropts).ok()) return 1;
        upload_game_pbr_atlas_12(vk, w.Omega.world_key, w.Omega.rules.presentation.pbr_texture_size);
    }

    audio::Mixer mixer;
    audio::AudioDevice audio_dev;
    audio_dev.start(&mixer, !offscreen);
    // Re-assert deterministic FP state after Vulkan / audio driver init (§3.3)
    ScopedDeterministicFp fp_post_init;

    PlaySfxBank sfx = build_play_sfx_bank(w.Omega.world_key);
    if (!offscreen) {
        populate_play_ambience_bank(sfx, w.Omega.world_key);
        auto air_bed = media::audio::synthesize_nhpp_ambience(w.Omega.world_key, media::audio::AmbienceFamily::Airflow,
                                                              9500u, 90u);
        mixer.play_mono(audio::BusId::Ambience, audio::VoicePriority::Ambient, std::move(air_bed), 0.14f, 0.0f, 9000.0f,
                        true);
    }

    runtime::LoopbackQaServer qa_srv;
    if (args.has("input-listen")) {
        const std::string raw_port = args.get("input-listen", "19777");
        std::int64_t port_i64 = 19777;
        if (raw_port != "true") {
            std::from_chars_result pr =
                std::from_chars(raw_port.data(), raw_port.data() + raw_port.size(), port_i64);
            if (pr.ec != std::errc{} || pr.ptr != raw_port.data() + raw_port.size() || port_i64 < 1 ||
                port_i64 > 65535) {
                std::cerr << "[islwe_game] Invalid --input-listen port (must be 1..65535): " << raw_port << "\n";
                return 2;
            }
        }
        if (!qa_srv.start(static_cast<std::uint16_t>(port_i64))) {
            std::cerr << "[islwe_game] Failed to start loopback QA server on 127.0.0.1:" << port_i64 << " ("
                      << qa_srv.last_error() << ")\n";
            return 2;
        }
    }

    JobSystem sim_jobs(sim_threads);
    runtime::InfiniteWorldStreamer streamer(w.Omega.master_seed, sim_threads);
    streamer.set_attached_world(&w);
    if (recording_replay) {
        streamer.set_world_command_sink(
            [&](const simulation::RecordedCommand& cmd) { replay_rec.commands.push_back(cmd); });
    }
    PlayState st{};
    st.prefer_natural_voice = args.has("natural-voice");
    const std::string world_path = args.get("world", "");
    st.save_file_path = world_path.empty() ? (tools::default_user_data_dir() / "saves" / "quicksave.islwe")
                                           : std::filesystem::path(world_path);

    if (loaded_existing_world && loaded_player_state) {
        restore_player_state_snapshot(init_player_state, w, streamer, st);
    } else {
        streamer.teleport_to_chunk(chunk_res->x, chunk_res->y, chunk_res->z, st.lx, st.ly, st.lz, true);
        if (loaded_existing_world) {
            streamer.sync_world_edits_from_dcal(w, true);
        }
    }
    if (args.has("chunk") || args.has("chunk3") || args.has("cx") || args.has("cy") || args.has("cz")) {
        streamer.teleport_to_chunk(chunk_res->x, chunk_res->y, chunk_res->z, st.lx, st.ly, st.lz, true);
    }
    streamer.sync_chunk_to_world(w, streamer.origin_chunk());
    if (args.has("dx")) st.lx += static_cast<float>(*dx_res);
    if (args.has("dy")) st.ly += static_cast<float>(*dy_res);
    if (args.has("dz")) st.lz += static_cast<float>(*dz_res);
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    if (args.has("yaw-deg")) {
        st.yaw = static_cast<float>(*yaw_res) * (3.14159265f / 180.0f);
    }
    if (args.has("pitch-deg")) {
        st.pitch = std::clamp(static_cast<float>(*pitch_res) * (3.14159265f / 180.0f), -1.42f, 1.42f);
    }
    st.last_env = streamer.sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);

    // Fixed 20 Hz (50 ms) authoritative simulation clock (§10.5, Part A §3)
    simulation::ClockSession sim_clock(simulation::ClockDriverKind::RealTime, 50);
    std::uint64_t time_us_rem = 0u;

    text::GlyphAtlas512 atlas;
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
            if (in.mouse_captured)
                plat.set_mouse_capture(false);
            else
                break;
        }
        if (in.keys_pressed[bind.key_free_fly]) {
            st.fps_ctrl.free_fly = !st.fps_ctrl.free_fly;
            st.fps_ctrl.vy = 0.0f;
            st.caption = st.fps_ctrl.free_fly ? "[MODE] Free-Fly Spectator (E/Q vertical)"
                                              : "[MODE] Grounded First-Person Physics";
        }
        if (in.keys_pressed['M'] && !offscreen) plat.set_mouse_capture(!in.mouse_captured);
        if (in.keys_pressed[bind.key_lantern]) {
            st.fps_ctrl.lantern_lit = !st.fps_ctrl.lantern_lit;
            st.caption = st.fps_ctrl.lantern_lit ? "[GAS] Davy Safety Lantern ignited."
                                                 : "[GAS] Lantern doused — sighted NPCs lose visual lock in darkness!";
        }
        if (in.keys_pressed[platform::Platform::kKeyF2]) {
            const std::uint16_t next_q8 =
                (pres.ui_scale_q8 < 320u)
                    ? 320u
                    : ((pres.ui_scale_q8 < 384u) ? 384u : ((pres.ui_scale_q8 < 448u) ? 448u : 256u));
            pres.ui_scale_q8 = next_q8;
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            char ubuf[96];
            std::snprintf(ubuf, sizeof(ubuf), "[UI] Accessibility HUD scale set to %.2fx (F2)",
                          static_cast<float>(next_q8) / 256.0f);
            st.caption = ubuf;
        }
        if (in.keys_pressed[platform::Platform::kKeyF3]) {
            pres.locale = (pres.locale == "en") ? "ar" : ((pres.locale == "ar") ? "en-XA" : "en");
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            st.caption = "[VOICE] Locale switched to " + pres.locale + " — " +
                         std::string(text::localize_string(pres.locale, "ui.new_world"));
        }
        if (in.keys_pressed[0x73]) { // F4
            bind.toggle_crouch = !bind.toggle_crouch;
            bind.toggle_sprint = bind.toggle_crouch;
            bind.toggle_climb = bind.toggle_crouch;
            st.crouch_latched = st.sprint_latched = st.climb_latched = false;
            w.Omega.rules.presentation_hash = config::compute_presentation_hash(w.Omega.rules);
            st.caption = bind.toggle_crouch ? "[MODE] Hold-to-Toggle Stance/Sprint/Climb ENABLED (Accessibility §19.3)"
                                            : "[MODE] Standard Hold Stance/Sprint/Climb restored";
        }

        const std::uint64_t now_us = platform::Platform::monotonic_time_us();
        const std::uint64_t dt_us = (now_us >= prev_us) ? (now_us - prev_us) : 0u;
        prev_us = now_us;

        const float frame_dt_s =
            (offscreen || has_capture_time) ? 0.05f : std::clamp(static_cast<float>(dt_us) * 1e-6f, 0.0005f, 0.25f);
        std::int32_t elapsed_ms = 0;
        if (offscreen || has_capture_time) {
            elapsed_ms = sim_clock.fixed_step_ms(); // Deterministic 50 ms step per capture/offscreen frame
        } else {
            const std::uint64_t total_us = dt_us + time_us_rem;
            // Hard cap at 250 ms (5 fixed 50 ms steps) to prevent spiral-of-death on window drags/stalls
            elapsed_ms = static_cast<std::int32_t>(std::min<std::uint64_t>(total_us / 1000u, 250u));
            time_us_rem = (total_us >= 250'000u) ? 0u : (total_us % 1000u);
        }

        float look_dx = std::sin(st.yaw) * std::cos(st.pitch);
        float look_dy = std::sin(st.pitch);
        float look_dz = -std::cos(st.yaw) * std::cos(st.pitch);
        const float lp_cut = st.fps_ctrl.diving ? 650.0f : 16500.0f;

        qa_srv.poll([&](const JsonValue& cmd) -> JsonValue {
            JsonValue rep = JsonValue::object();
            rep["ok"] = true;
            const auto& obj = cmd.as_object();
            const std::string op = (obj.count("op") && obj.at("op").is_string()) ? obj.at("op").as_string() : "status";
            if (op == "move") {
                if (obj.count("dx")) st.lx += static_cast<float>(obj.at("dx").as_int()) * 0.001f;
                if (obj.count("dy")) st.ly += static_cast<float>(obj.at("dy").as_int()) * 0.001f;
                if (obj.count("dz")) st.lz += static_cast<float>(obj.at("dz").as_int()) * 0.001f;
                st.prev_lx = st.lx;
                st.prev_ly = st.ly;
                st.prev_lz = st.lz;
            } else if (op == "look") {
                if (obj.count("dyaw_mrad")) st.yaw += static_cast<float>(obj.at("dyaw_mrad").as_int()) * 0.001f;
                if (obj.count("dpitch_mrad"))
                    st.pitch = std::clamp(st.pitch + static_cast<float>(obj.at("dpitch_mrad").as_int()) * 0.001f,
                                          -1.42f, 1.42f);
                look_dx = std::sin(st.yaw) * std::cos(st.pitch);
                look_dy = std::sin(st.pitch);
                look_dz = -std::cos(st.yaw) * std::cos(st.pitch);
            } else if (op == "stance") {
                const std::string mode_s =
                    (obj.count("mode") && obj.at("mode").is_string()) ? obj.at("mode").as_string() : "walk";
                st.fps_ctrl.crouching = (mode_s == "crouch");
                st.fps_ctrl.crawling = (mode_s == "crawl");
            } else if (op == "pause") {
                st.paused = !st.paused;
            } else if (op == "hammer_tap") {
                const auto hr =
                    streamer.strike_survey_hammer(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, false, st.fps_ctrl);
                auto tap =
                    media::audio::synthesize_modal(w.Omega.world_key, media::audio::ModalPreset::HollowWallHammerTap,
                                                   hr.hollow_behind ? hr.wall_thickness_m : 3.6f, 260u);
                mixer.play_mono(audio::BusId::Sfx, audio::VoicePriority::Sfx, std::move(tap.pcm_mono), 0.85f, 0.0f,
                                lp_cut);
                mixer.trigger_echolocation_reflection(hr.echo_distance_m);
                st.caption = hr.report;
            } else if (op == "sluice" || op == "interact") {
                const auto ir = streamer.try_interact(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, &st.fps_ctrl);
                if (ir.triggered) st.caption = ir.prompt_or_status;
            } else if (op == "blaze") {
                (void)streamer.place_chalk_blaze(st.lx, st.ly, st.lz, look_dx, look_dy, look_dz, 0u);
            }
            rep["cx"] = streamer.origin_chunk().x;
            rep["cy"] = streamer.origin_chunk().y;
            rep["cz"] = streamer.origin_chunk().z;
            rep["tick"] = w.Omega.now.ticks;
            rep["paused"] = st.paused;
            rep["hp"] = static_cast<std::int64_t>(st.fps_ctrl.health_hp);
            rep["entities"] = static_cast<std::int64_t>(streamer.active_entity_count());
            return rep;
        });

        if (!st.paused) {
            const MovementWish mv = process_play_frame_input_and_actions(
                in, w, streamer, mixer, sfx, st, recording_replay, replay_rec, frame_dt_s, look_dx, look_dy, look_dz,
                lp_cut);
            (void)sim_clock.advance_real_time_with_callback(
                w, elapsed_ms,
                [&](std::int32_t step_ms) {
                    const float fixed_dt_s = static_cast<float>(step_ms) * 0.001f;
                    st.prev_lx = st.lx;
                    st.prev_ly = st.ly;
                    st.prev_lz = st.lz;
                    step_play_fixed_movement(mv, w, streamer, st, fixed_dt_s);
                    st.last_env = step_play_world_and_audio(w, streamer, mixer, sfx, st, offscreen, recording_replay,
                                                            replay_rec, sim_clock.total_steps(), fixed_dt_s, lp_cut);
                },
                &sim_jobs, 5u);
        }

        audio_dev.pump();

        if (!no_gpu) {
            const float interp_alpha =
                (offscreen || has_capture_time || st.paused) ? 1.0f : sim_clock.interpolation_alpha();
            const float time_s = has_capture_time ? capture_time_s
                                                  : (offscreen ? static_cast<float>(st.frame_num) * 0.05f
                                                               : static_cast<float>(now_us - t0_us) * 1e-6f);
            const auto cur_plan =
                streamer.ensure_plan(streamer.origin_chunk().x, streamer.origin_chunk().y, streamer.origin_chunk().z);
            render_play_frame(vk, ropts, w, streamer, *cur_plan, st.last_env, st, atlas, time_s, interp_alpha, look_dx,
                              look_dy, look_dz);
        }
        ++st.frame_num;

        if (max_frames > 0 && static_cast<std::int64_t>(st.frame_num) >= max_frames) {
            if (!no_gpu && args.has("screenshot")) {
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
            if (!no_gpu) vk.shutdown();
            plat.shutdown();
            return 2;
        }
    }

    audio_dev.stop();
    qa_srv.stop();
    if (!no_gpu) vk.shutdown();
    plat.shutdown();
    return 0;
}

} // namespace

int main(int argc, char** argv) try {
    const auto args = islwe::tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_game " << islwe::kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_game " << islwe::kEngineVersion << "\n"
                  << "Usage: islwe_game [--play] [--seed <u64|hex128>] [--preset <name>] [--world <file.islwe> [--new]]\n"
                  << "                  [--chunk <x> <z> | --chunk3 <x> <y> <z> | --cx <i64> --cy <i64> --cz <i64>]\n"
                  << "                  [--dx <f> --dy <f> --dz <f>] [--yaw-deg <f>] [--pitch-deg <f>]\n"
                  << "                  [--width <u32> --height <u32>] [--capture-time <sec>]\n"
                  << "                  [--threads <n>] [--natural-voice] [--input-listen <port>]\n"
                  << "                  [--bindings <keymap.json>] [--ui-scale <1.0..1.75>] [--locale <en|ar|en-XA>]\n"
                  << "                  [--toggle-crouch] [--toggle-sprint] [--toggle-climb] [--flicker-cap <0..8>]\n"
                  << "                  [--record-replay <out.replay.json> | --replay-file <in.replay.json>]\n"
                  << "                  [--smoke | --determinism-check | --verify-budgets | --hash-geometry | "
                     "--inspect-presentation | --version]\n"
                  << "                  [--offscreen | --no-gpu] [--frames <n>] [--screenshot <out.bmp>]\n";
        return 0;
    }
    const auto threads_res = args.try_get_i64("threads", 0);
    if (!threads_res || *threads_res < 0 || *threads_res > 64) {
        return emit_game_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
    }
    const auto threads = static_cast<std::uint32_t>(*threads_res);
    if (args.has("replay-file")) return run_replay_file(args);
    if (args.has("hash-geometry")) return run_hash_geometry(args);
    if (args.has("verify-budgets")) return run_verify_budgets(args);
    if (args.has("smoke")) return run_smoke(threads);
    if (args.has("determinism-check")) return run_determinism_check(args, threads);
    if (args.has("inspect-presentation")) return run_inspect_presentation(args);
    if (args.has("slice")) return run_smoke(threads);
    if (args.has("play")) return run_play(args);
    return run_smoke(threads);
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
