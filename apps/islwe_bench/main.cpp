#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/tools/tools_common.hpp"
#ifndef ISLWE_HEADLESS_ONLY
#include "islwe/render/renderer.hpp"
#include "islwe/text/text_shaper.hpp"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::int64_t percentile_i64(std::vector<std::int64_t> samples, double pct) {
    if (samples.empty()) return 0;
    std::sort(samples.begin(), samples.end());
    const double idx_f = (pct / 100.0) * static_cast<double>(samples.size() - 1u);
    const std::size_t idx = std::min(samples.size() - 1u, static_cast<std::size_t>(std::llround(idx_f)));
    return samples[idx];
}

} // namespace

// Deterministic Throughput, Frame-Time & Memory Benchmark Runner (§16.2.2, §16.3.1 Budgets)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_bench " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_bench " << kEngineVersion << "\n"
                  << "Usage: islwe_bench [--runs <N>] [--offscreen-render] [--frames <N>] [--quality "
                     "<low|medium|high|ultra>]\n"
                  << "                   [--hash-audio --seed <u64|hex128>] [--version]\n"
                  << "  Runs median-sampled 20 Hz simulation tick (1T & NT), LOD0 Surface Nets,\n"
                  << "  48 kHz Hadamard FDN audio, offline audio hashing, and optional Vulkan offscreen frame-time "
                     "benchmarks.\n";
        return 0;
    }
    const auto runs_r = args.try_get_i64("runs", 3);
    const auto frames_r = args.try_get_i64("frames", 12);
    const auto seed_r = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!runs_r || !frames_r || !seed_r) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] =
            !runs_r ? runs_r.error().message : (!frames_r ? frames_r.error().message : seed_r.error().message);
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }
    const int runs = std::clamp(static_cast<int>(*runs_r), 1, 15);
    const bool offscreen_render = args.has("offscreen-render");
    const bool hash_audio = args.has("hash-audio");
    const int render_frames = std::clamp(static_cast<int>(*frames_r), 4, 1000);
    config::QualityTier bench_quality = config::QualityTier::High;
    if (args.has("quality")) {
        const auto qr = config::parse_quality_tier(args.get("quality"));
        if (!qr) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = qr.error().message;
            std::cout << err.to_canonical_json() << "\n";
            return 2;
        }
        bench_quality = *qr;
    }

    if (hash_audio) {
        const Seed128 audio_seed = *seed_r;
        const auto aud = audio::run_offline_audio_audit(derive_world_key(audio_seed));
        JsonValue aj = JsonValue::object();
        aj["ok"] = aud.ok;
        aj["mode"] = "hash-audio";
        aj["seed_hex"] = hex_encode(audio_seed);
        aj["stereo_frames"] = static_cast<std::int64_t>(aud.stereo_frames);
        aj["clipped"] = aud.clipped;
        aj["tone_target_band_ratio_x100"] = static_cast<std::int64_t>(std::llround(aud.tone_target_band_ratio * 100.0));
        aj["klatt_speech_band_ratio_x1000"] =
            static_cast<std::int64_t>(std::llround(aud.klatt_speech_band_ratio * 1000.0));
        aj["audio_mix_hash"] = hex_encode(aud.mix_pcm16_hash);
        std::cout << aj.to_canonical_json() << "\n";
        return aud.ok ? 0 : 1;
    }
    const Seed128 seed = seed128_from_u64(0xBE4C0001ull, 2026ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    config::apply_quality_tier(*rules, bench_quality);
    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 200u);

    JobSystem sim_jobs(0u);
    std::vector<std::int64_t> sim_samples;
    std::vector<std::int64_t> sim_par_samples;
    std::vector<std::int64_t> mesh_samples;
    std::vector<std::int64_t> audio_samples;
    std::int64_t lod0_verts = 0;
    std::uint64_t vram_est = 0;

    // 1. Authoritative 20 Hz simulation tick budget (<= 4.0 ms per 50 ms step) — 1T and Parallel NT
    for (int r = 0; r < runs; ++r) {
        const auto t_sim0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 40; ++i)
            simulation::step_world_tick(w, kEnvStepTicks20Hz, nullptr);
        const auto t_sim1 = std::chrono::steady_clock::now();
        sim_samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(t_sim1 - t_sim0).count() / 40);

        const auto t_psim0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 40; ++i)
            simulation::step_world_tick(w, kEnvStepTicks20Hz, &sim_jobs);
        const auto t_psim1 = std::chrono::steady_clock::now();
        sim_par_samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(t_psim1 - t_psim0).count() /
                                  40);
    }

    // 2. Surface Nets 3D cold chunk extraction throughput (budget <= 85 ms in NDEBUG)
    for (int r = 0; r < runs; ++r) {
        runtime::InfiniteWorldStreamer streamer(seed, 1u);
        const auto t_mesh0 = std::chrono::steady_clock::now();
        const auto m0 = streamer.build_chunk_mesh(0, 0, 0, 0);
        const auto t_mesh1 = std::chrono::steady_clock::now();
        mesh_samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(t_mesh1 - t_mesh0).count());
        lod0_verts = static_cast<std::int64_t>(m0.vertices.size());
        vram_est =
            m0.vertices.size() * sizeof(render::GpuPresentationVertex) + m0.indices.size() * sizeof(std::uint32_t);
    }

    // 3. Real-time 48 kHz audio + 8-line Hadamard FDN block DSP budget (<= 600 us per 5.33 ms block) + 0 underflows
    audio::Mixer mixer;
    auto phrase = media::audio::compose_cultural_music(w.Omega.world_key, media::audio::MusicCulture::Delver,
                                                       WorldTime{0}, 0, 16384, 8192, 1000u);
    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, phrase.pcm_stereo, 0.5f, true);
    std::array<float, audio::kMixerBlockFrames * 2u> blk{};
    for (int r = 0; r < runs; ++r) {
        const auto t_aud0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 64; ++i)
            mixer.render_block(blk);
        const auto t_aud1 = std::chrono::steady_clock::now();
        audio_samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(t_aud1 - t_aud0).count() / 64);
    }
    audio::AudioDevice audio_dev;
    (void)audio_dev.start(&mixer, false);
    for (int f = 0; f < 20; ++f)
        (void)audio_dev.pump(50000u);
    const std::uint64_t audio_underflows = audio_dev.underflow_count();
    audio_dev.stop();

    const std::int64_t sim_us = percentile_i64(sim_samples, 50.0);
    const std::int64_t sim_par_us = percentile_i64(sim_par_samples, 50.0);
    const std::int64_t mesh_us = percentile_i64(mesh_samples, 50.0);
    const std::int64_t audio_us = percentile_i64(audio_samples, 50.0);

    const std::uint64_t rss_bytes = release_support::process_working_set_bytes();
    constexpr std::int64_t kSimBudgetUs = 4000;
    constexpr std::int64_t kMeshBudgetUs = 85000;
    constexpr std::int64_t kAudioBudgetUs = 600;
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;
    constexpr std::uint64_t kVramBudget = 512ull * 1024ull * 1024ull;
#ifdef NDEBUG
    constexpr bool kEnforceMeshBudget = true;
#else
    constexpr bool kEnforceMeshBudget = false;
#endif

    bool ok = (sim_us <= kSimBudgetUs) && (sim_par_us <= kSimBudgetUs) && (audio_us <= kAudioBudgetUs) &&
              (audio_underflows == 0u) && (rss_bytes <= kRamBudget) && (vram_est <= kVramBudget);
    if (kEnforceMeshBudget) {
        ok = ok && (mesh_us <= kMeshBudgetUs);
    }

    JsonValue j = JsonValue::object();
    j["runs"] = static_cast<std::int64_t>(runs);
    j["sim_tick_avg_us"] = sim_us;
    j["sim_parallel_tick_avg_us"] = sim_par_us;
    j["sim_parallel_threads"] = static_cast<std::int64_t>(sim_jobs.worker_count());
    j["sim_budget_us"] = kSimBudgetUs;
    j["sim_margin_us"] = kSimBudgetUs - sim_us;
    j["chunk_lod0_mesh_us"] = mesh_us;
    j["chunk_lod0_mesh_budget_us"] = kMeshBudgetUs;
    j["chunk_lod0_mesh_enforced"] = kEnforceMeshBudget;
    j["chunk_lod0_mesh_margin_us"] = kMeshBudgetUs - mesh_us;
    j["chunk_lod0_verts"] = lod0_verts;
    j["audio_block_avg_us"] = audio_us;
    j["audio_budget_us"] = kAudioBudgetUs;
    j["audio_margin_us"] = kAudioBudgetUs - audio_us;
    j["audio_underflows"] = static_cast<std::int64_t>(audio_underflows);
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    j["estimated_vram_bytes"] = static_cast<std::int64_t>(vram_est);
    j["vram_budget_bytes"] = static_cast<std::int64_t>(kVramBudget);

#ifndef ISLWE_HEADLESS_ONLY
    if (offscreen_render) {
        runtime::InfiniteWorldStreamer render_streamer(seed, 2u);
        float lx = 16.384f, ly = 12.32f, lz = 16.384f;
        render_streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

        render::VulkanRenderer vk;
        render::RendererInitOptions ropts{};
        ropts.width = 1280u;
        ropts.height = 720u;
        ropts.offscreen = true;
        ropts.shadow_cubemap_size = rules->presentation.shadow_cubemap_size;
        const Status vst = vk.init(ropts);
        j["quality_tier"] = std::string(config::quality_tier_name(rules->presentation.quality_tier));
        j["offscreen_render_ok"] = vst.ok();
        if (vst.ok()) {
            text::GlyphAtlas512 atlas;
            render::HudCanvas hud(ropts.width, ropts.height, &atlas);
            hud.add_rect(14.0f, 14.0f, 460.0f, 38.0f, 0.04f, 0.06f, 0.10f, 0.78f);
            hud.add_text(22.0f, 22.0f, 1.4f, "PROCEDURAL DUNGEONS BENCH 1280x720", 0.94f, 0.96f, 0.98f, 1.0f);
            (void)vk.upload_glyph_atlas(atlas);

            render::RenderFrameDesc frame{};
            const auto proj = render::make_vulkan_perspective(1.15f, static_cast<float>(ropts.width) /
                                                                         static_cast<float>(ropts.height));
            const auto view = render::make_look_at(lx, ly, lz, lx, ly - 0.15f, lz - 8.0f, 0.0f, 1.0f, 0.0f);
            frame.push.mvp = render::mul_mat4(proj, view);
            runtime::ScenePresentationOptions sopts{};
            sopts.max_point_lights = rules->presentation.max_point_lights;
            sopts.volumetric_dust_enabled = rules->presentation.volumetric_dust_enabled;
            sopts.static_gpu_renderer = &vk;
            sopts.static_chunk_draws_out = &frame.static_chunk_draws;
            sopts.static_shadow_chunk_draws_out = &frame.static_shadow_chunk_draws;
            render_streamer.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, frame.world_vertices,
                                               frame.world_indices, frame.lights, &frame.shadow_index_count,
                                               &frame.push.mvp, nullptr, 0.0f, 0.0f, &sopts);
            frame.push.camera_pos_mode = {lx, ly, lz, 1.0f};
            frame.push.light_pos_radius = {lx + 0.35f, ly - 0.25f, lz - 0.45f, 14.0f};
            frame.push.fog_color_density = {0.010f, 0.014f, 0.022f, 0.028f};
            frame.push.key_color_shade = {1.0f, 0.78f, 0.48f, 0.0f};
            frame.hud_vertices = hud.vertices();
            frame.render_shadows = rules->presentation.shadows_enabled;

            // 2 warmup frames followed by render_frames measured frames
            std::vector<std::int64_t> cpu_us;
            std::vector<std::int64_t> gpu_us;
            std::vector<std::int64_t> gpu_shadow_us;
            std::vector<std::int64_t> gpu_main_us;
            std::vector<std::int64_t> gpu_hud_us;
            cpu_us.reserve(static_cast<std::size_t>(render_frames));
            gpu_us.reserve(static_cast<std::size_t>(render_frames));
            bool render_ok = true;
            for (int f = 0; f < render_frames + 2; ++f) {
                const auto tf0 = std::chrono::steady_clock::now();
                const Status rst = vk.render_frame(frame);
                const auto tf1 = std::chrono::steady_clock::now();
                if (!rst.ok()) {
                    render_ok = false;
                    break;
                }
                if (f >= 2) {
                    cpu_us.push_back(std::chrono::duration_cast<std::chrono::microseconds>(tf1 - tf0).count());
                    const auto tel = vk.telemetry();
                    if (tel.has_timestamp_queries) {
                        gpu_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_frame_us)));
                        gpu_shadow_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_shadow_us)));
                        gpu_main_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_main_us)));
                        gpu_hud_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_hud_us)));
                    }
                }
            }
            const auto tel = vk.telemetry();
            j["offscreen_render_ok"] = render_ok;
            j["render_frames"] = static_cast<std::int64_t>(cpu_us.size());
            j["render_width"] = static_cast<std::int64_t>(ropts.width);
            j["render_height"] = static_cast<std::int64_t>(ropts.height);
            j["gpu_name"] = tel.gpu_name;
            j["gpu_is_software_rasterizer"] = tel.is_software_rasterizer;
            j["gpu_timestamps_valid"] = tel.has_timestamp_queries && !gpu_us.empty();
            j["cpu_frame_p50_us"] = percentile_i64(cpu_us, 50.0);
            j["cpu_frame_p95_us"] = percentile_i64(cpu_us, 95.0);
            j["cpu_frame_p99_us"] = percentile_i64(cpu_us, 99.0);
            j["gpu_frame_p50_us"] = percentile_i64(gpu_us, 50.0);
            j["gpu_frame_p95_us"] = percentile_i64(gpu_us, 95.0);
            j["gpu_frame_p99_us"] = percentile_i64(gpu_us, 99.0);
            j["gpu_shadow_p50_us"] = percentile_i64(gpu_shadow_us, 50.0);
            j["gpu_main_p50_us"] = percentile_i64(gpu_main_us, 50.0);
            j["gpu_hud_p50_us"] = percentile_i64(gpu_hud_us, 50.0);
            j["uploaded_chunk_meshes"] = static_cast<std::int64_t>(tel.uploaded_chunk_meshes);
            j["renderer_allocated_vram_bytes"] = static_cast<std::int64_t>(tel.allocated_vram_bytes);
            j["vram_memory_budget_ext"] = tel.has_memory_budget_ext;
            j["device_vram_used_bytes"] = static_cast<std::int64_t>(tel.device_vram_used_bytes);
            j["device_vram_budget_bytes"] = static_cast<std::int64_t>(tel.device_vram_budget_bytes);
            j["estimated_vram_bytes"] = static_cast<std::int64_t>(tel.allocated_vram_bytes);
            ok = ok && render_ok;
            vk.shutdown();
        } else {
            ok = false;
        }
    }
#else
    (void)offscreen_render;
    (void)render_frames;
#endif

    j["ok"] = ok;
    std::cout << j.to_canonical_json() << "\n";
    return ok ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
