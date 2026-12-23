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
#include <filesystem>
#include <fstream>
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
                  << "Usage: islwe_bench [--runs <N>] [--offscreen-render] [--render-only] [--frames <N>] [--quality "
                     "<low|medium|high|ultra>]\n"
                  << "                   [--width <W>] [--height <H>] [--upscale-filter <sharpened_bicubic|bilinear>]\n"
                  << "                   [--verify-upscale-quality] [--hash-audio --seed <u64|hex128>] [--version]\n"
                  << "  Runs median-sampled 20 Hz simulation tick (1T & NT), LOD0 Surface Nets,\n"
                  << "  48 kHz Hadamard FDN audio, offline audio hashing, and optional Vulkan offscreen frame-time\n"
                  << "  and upscale quality benchmarks.\n";
        return 0;
    }
    const auto runs_r = args.try_get_i64("runs", 3);
    const auto frames_r = args.try_get_i64("frames", 12);
    const auto seed_r = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    const auto width_r = args.try_get_i64("width", 1280);
    const auto height_r = args.try_get_i64("height", 720);
    if (!runs_r || !frames_r || !seed_r || !width_r || !height_r) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = !runs_r
                           ? runs_r.error().message
                           : (!frames_r ? frames_r.error().message
                                        : (!seed_r ? seed_r.error().message
                                                   : (!width_r ? width_r.error().message : height_r.error().message)));
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }
    const int runs = std::clamp(static_cast<int>(*runs_r), 1, 15);
    const bool offscreen_render = args.has("offscreen-render");
    const bool render_only = args.has("render-only");
    const bool verify_upscale_quality = args.has("verify-upscale-quality");
    const bool hash_audio = args.has("hash-audio");
    const int render_frames = std::clamp(static_cast<int>(*frames_r), 4, 1000);
#ifndef ISLWE_HEADLESS_ONLY
    const std::uint32_t req_width = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*width_r, 320, 3840));
    const std::uint32_t req_height = static_cast<std::uint32_t>(std::clamp<std::int64_t>(*height_r, 240, 2160));
    render::RenderUpscaleFilter req_upscale_filter = render::RenderUpscaleFilter::SharpenedBicubic;
    if (args.has("upscale-filter")) {
        const std::string uf = args.get("upscale-filter", "sharpened_bicubic");
        if (uf == "sharpened_bicubic") {
            req_upscale_filter = render::RenderUpscaleFilter::SharpenedBicubic;
        } else if (uf == "bilinear") {
            req_upscale_filter = render::RenderUpscaleFilter::Bilinear;
        } else {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = "invalid --upscale-filter (expected sharpened_bicubic|bilinear): " + uf;
            std::cout << err.to_canonical_json() << "\n";
            return 2;
        }
    }
#endif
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

    if (verify_upscale_quality) {
#ifdef ISLWE_HEADLESS_ONLY
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = "--verify-upscale-quality requires Vulkan rendering (not headless-only build)";
        std::cout << err.to_canonical_json() << "\n";
        return 1;
#else
        auto load_bmp_rgb = [](const std::filesystem::path& path, std::uint32_t expected_w,
                               std::uint32_t expected_h) -> std::vector<std::uint8_t> {
            std::ifstream ifs(path, std::ios::binary);
            if (!ifs) return {};
            std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (data.size() < 54u || data[0] != 'B' || data[1] != 'M') return {};
            const auto u32le = [&](std::size_t off) -> std::uint32_t {
                return static_cast<std::uint32_t>(data[off]) | (static_cast<std::uint32_t>(data[off + 1u]) << 8u) |
                       (static_cast<std::uint32_t>(data[off + 2u]) << 16u) |
                       (static_cast<std::uint32_t>(data[off + 3u]) << 24u);
            };
            const std::uint32_t pix_off = u32le(10u);
            const std::uint32_t w = u32le(18u);
            const std::uint32_t h = u32le(22u);
            if (w != expected_w || h != expected_h) return {};
            const std::uint32_t stride = ((w * 3u) + 3u) & ~3u;
            if (data.size() < static_cast<std::size_t>(pix_off) + static_cast<std::size_t>(stride) * h) return {};
            std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3u, 0u);
            for (std::uint32_t y = 0; y < h; ++y) {
                const std::uint32_t src_y = h - 1u - y;
                const std::uint8_t* row = data.data() + pix_off + static_cast<std::size_t>(src_y) * stride;
                std::uint8_t* dst = rgb.data() + static_cast<std::size_t>(y) * w * 3u;
                for (std::uint32_t x = 0; x < w; ++x) {
                    dst[x * 3u + 0u] = row[x * 3u + 2u];
                    dst[x * 3u + 1u] = row[x * 3u + 1u];
                    dst[x * 3u + 2u] = row[x * 3u + 0u];
                }
            }
            return rgb;
        };
        auto compute_err = [](const std::vector<std::uint8_t>& ref,
                              const std::vector<std::uint8_t>& test) -> std::pair<double, double> {
            if (ref.empty() || ref.size() != test.size()) return {1e9, 1e9};
            double sq_sum = 0.0;
            double abs_sum = 0.0;
            for (std::size_t i = 0; i < ref.size(); ++i) {
                const double d = static_cast<double>(test[i]) - static_cast<double>(ref[i]);
                sq_sum += d * d;
                abs_sum += std::abs(d);
            }
            const double n = static_cast<double>(ref.size());
            return {std::sqrt(sq_sum / n), abs_sum / n};
        };

        const Seed128 qseed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
        constexpr std::uint32_t kQW = 1280u;
        constexpr std::uint32_t kQH = 720u;
        constexpr std::uint16_t kLowScaleQ8 = 172u;
        render::VulkanRenderer vk;
        render::RendererInitOptions qopts{};
        qopts.width = kQW;
        qopts.height = kQH;
        qopts.offscreen = true;
        qopts.shadow_cubemap_size = 1u;
        qopts.render_scale_q8 = 256u;
        qopts.upscale_filter = render::RenderUpscaleFilter::SharpenedBicubic;
        const Status init_st = vk.init(qopts);
        if (!init_st.ok()) {
            JsonValue err = JsonValue::object();
            err["ok"] = false;
            err["error"] = init_st.message ? std::string(init_st.message) : std::string("vk.init failed");
            std::cout << err.to_canonical_json() << "\n";
            return 1;
        }
        text::GlyphAtlas512 atlas;
        (void)vk.upload_glyph_atlas(atlas);

        struct QualitySceneSpec {
            const char* name;
            ChunkCoord3D chunk;
            float ch4_halo;
        };
        const std::array<QualitySceneSpec, 4> kScenes = {{
            {"01_ancient_dungeon", ChunkCoord3D{-1, -2, -1}, 0.0f},
            {"05_delver_mine", ChunkCoord3D{-2, -1, 1}, 0.35f},
            {"06_crystal_rift", ChunkCoord3D{0, -3, 1}, 0.0f},
            {"19_subterranean_settlement", ChunkCoord3D{0, 0, 1}, 0.0f},
        }};
        runtime::InfiniteWorldStreamer streamer(qseed, 0u);
        std::error_code ec;
        const auto tmp_dir = std::filesystem::temp_directory_path() / "islwe_bench_upscale_quality";
        std::filesystem::create_directories(tmp_dir, ec);

        bool q_ok = true;
        double sum_bil_rmse = 0.0;
        double sum_bic_rmse = 0.0;
        double sum_bil_mae = 0.0;
        double sum_bic_mae = 0.0;
        JsonValue::Array scenes_arr;
        const auto proj =
            render::make_vulkan_perspective(1.10f, static_cast<float>(kQW) / static_cast<float>(kQH), 0.10f, 256.0f);

        for (const auto& sc : kScenes) {
            float lx = 16.384f;
            float ly = 12.4f;
            float lz = 16.384f;
            streamer.teleport_to_chunk(sc.chunk.x, sc.chunk.y, sc.chunk.z, lx, ly, lz, true);
            float cam_x = lx - 1.2f;
            float cam_y = ly + 0.55f;
            float cam_z = lz + 5.6f;
            for (int pull = 0; pull < 8; ++pull) {
                if (streamer.eval_local_sdf(cam_x, cam_y, cam_z) > 0.55f) break;
                cam_x = lx + (cam_x - lx) * 0.72f;
                cam_y = ly + (cam_y - ly) * 0.72f;
                cam_z = lz + (cam_z - lz) * 0.72f;
            }
            render::RenderFrameDesc fr{};
            streamer.build_render_scene(2.5f, cam_x, cam_y, cam_z, sc.ch4_halo, 0.0f, 0.0f, 0.0f, fr.world_vertices,
                                        fr.world_indices, fr.lights, nullptr);
            const auto view =
                render::make_look_at(cam_x, cam_y, cam_z, lx + 0.4f, ly + 0.15f, lz - 4.2f, 0.0f, 1.0f, 0.0f);
            fr.push.mvp = render::mul_mat4(proj, view);
            fr.push.camera_pos_mode = {cam_x, cam_y, cam_z, 1.0f};
            fr.push.light_pos_radius = {cam_x + 2.2f, cam_y + 0.4f, cam_z - 1.6f, 18.0f};
            fr.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
            fr.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
            fr.lights.env_params = {0.0f, 0.0f, 0.0f, 0.0f};
            fr.render_shadows = false;

            const auto p_ref = tmp_dir / (std::string(sc.name) + "_ref.bmp");
            const auto p_bil = tmp_dir / (std::string(sc.name) + "_bil.bmp");
            const auto p_bic = tmp_dir / (std::string(sc.name) + "_bic.bmp");

            const bool r0 = vk.set_render_scale(256u).ok();
            fr.capture_screenshot_bmp_path = p_ref;
            const bool r1 = r0 && vk.render_frame(fr).ok();
            const auto rgb_ref = r1 ? load_bmp_rgb(p_ref, kQW, kQH) : std::vector<std::uint8_t>{};

            const bool r2 = vk.set_render_scale(kLowScaleQ8).ok();
            const bool r3 = r2 && vk.set_upscale_filter(render::RenderUpscaleFilter::Bilinear).ok();
            fr.capture_screenshot_bmp_path = p_bil;
            const bool r4 = r3 && vk.render_frame(fr).ok();
            const auto rgb_bil = r4 ? load_bmp_rgb(p_bil, kQW, kQH) : std::vector<std::uint8_t>{};

            const bool r5 = vk.set_upscale_filter(render::RenderUpscaleFilter::SharpenedBicubic).ok();
            fr.capture_screenshot_bmp_path = p_bic;
            const bool r6 = r5 && vk.render_frame(fr).ok();
            const auto rgb_bic = r6 ? load_bmp_rgb(p_bic, kQW, kQH) : std::vector<std::uint8_t>{};
            q_ok = q_ok && r0 && r1 && r2 && r3 && r4 && r5 && r6;

            std::filesystem::remove(p_ref, ec);
            std::filesystem::remove(p_bil, ec);
            std::filesystem::remove(p_bic, ec);

            const auto [bil_rmse, bil_mae] = compute_err(rgb_ref, rgb_bil);
            const auto [bic_rmse, bic_mae] = compute_err(rgb_ref, rgb_bic);
            const bool scene_better =
                (!rgb_ref.empty() && !rgb_bil.empty() && !rgb_bic.empty() && bic_rmse < bil_rmse && bic_mae < bil_mae);
            q_ok = q_ok && scene_better;
            sum_bil_rmse += bil_rmse;
            sum_bic_rmse += bic_rmse;
            sum_bil_mae += bil_mae;
            sum_bic_mae += bic_mae;

            JsonValue sj = JsonValue::object();
            sj["scene"] = std::string(sc.name);
            sj["bilinear_rmse_x1000"] = static_cast<std::int64_t>(std::llround(bil_rmse * 1000.0));
            sj["bicubic_rmse_x1000"] = static_cast<std::int64_t>(std::llround(bic_rmse * 1000.0));
            sj["bilinear_mae_x1000"] = static_cast<std::int64_t>(std::llround(bil_mae * 1000.0));
            sj["bicubic_mae_x1000"] = static_cast<std::int64_t>(std::llround(bic_mae * 1000.0));
            sj["ok"] = scene_better;
            scenes_arr.push_back(std::move(sj));
        }

        // Measure median GPU upscale time over 30 frames at 1440x900 Low tier on active GPU.
        std::vector<std::int64_t> up_us;
        up_us.reserve(30u);
        const bool tr0 = vk.resize(1440u, 900u).ok();
        const bool tr1 = tr0 && vk.set_render_scale(kLowScaleQ8).ok();
        const bool tr2 = tr1 && vk.set_upscale_filter(render::RenderUpscaleFilter::SharpenedBicubic).ok();
        q_ok = q_ok && tr0 && tr1 && tr2;
        {
            float lx = 16.384f;
            float ly = 12.4f;
            float lz = 16.384f;
            streamer.teleport_to_chunk(0, 0, 1, lx, ly, lz, true);
            render::RenderFrameDesc tf{};
            const auto tproj = render::make_vulkan_perspective(1.10f, 1440.0f / 900.0f, 0.10f, 256.0f);
            const auto tview =
                render::make_look_at(lx, ly + 0.55f, lz + 3.0f, lx, ly + 0.15f, lz - 4.0f, 0.0f, 1.0f, 0.0f);
            tf.push.mvp = render::mul_mat4(tproj, tview);
            streamer.build_render_scene(2.5f, lx, ly + 0.55f, lz + 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, tf.world_vertices,
                                        tf.world_indices, tf.lights, nullptr);
            tf.push.camera_pos_mode = {lx, ly + 0.55f, lz + 3.0f, 1.0f};
            tf.push.light_pos_radius = {lx, ly + 0.55f, lz + 2.0f, 18.0f};
            tf.push.fog_color_density = {0.006f, 0.009f, 0.014f, 0.022f};
            tf.push.key_color_shade = {1.00f, 0.78f, 0.46f, 0.0f};
            tf.lights.env_params = {0.0f, 0.0f, 0.0f, 0.0f};
            tf.render_shadows = false;
            for (int f = 0; f < 32; ++f) {
                const Status rst = vk.render_frame(tf);
                if (!rst.ok()) {
                    q_ok = false;
                    break;
                }
                if (f >= 2) {
                    const auto t = vk.telemetry();
                    if (t.has_timestamp_queries) {
                        up_us.push_back(static_cast<std::int64_t>(std::llround(t.last_gpu_upscale_us)));
                    }
                }
            }
        }
        const auto qtel = vk.telemetry();
        vk.shutdown();
        std::filesystem::remove_all(tmp_dir, ec);

        const std::int64_t up_p50_us = percentile_i64(up_us, 50.0);
        const std::int64_t up_p99_us = percentile_i64(up_us, 99.0);
        const bool ts_valid = qtel.has_timestamp_queries && !up_us.empty();
        q_ok = q_ok && (qtel.validation_errors == 0u);

        JsonValue out = JsonValue::object();
        out["ok"] = q_ok;
        out["mode"] = "verify-upscale-quality";
        out["gpu_name"] = qtel.gpu_name;
        out["gpu_is_software_rasterizer"] = qtel.is_software_rasterizer;
        out["gpu_timestamps_valid"] = ts_valid;
        out["width"] = static_cast<std::int64_t>(kQW);
        out["height"] = static_cast<std::int64_t>(kQH);
        out["render_scale_q8"] = static_cast<std::int64_t>(kLowScaleQ8);
        out["timing_width"] = 1440;
        out["timing_height"] = 900;
        out["timing_scene_width"] = static_cast<std::int64_t>(qtel.scene_width);
        out["timing_scene_height"] = static_cast<std::int64_t>(qtel.scene_height);
        out["gpu_upscale_p50_us"] = up_p50_us;
        out["gpu_upscale_p99_us"] = up_p99_us;
        out["mean_bilinear_rmse_x1000"] =
            static_cast<std::int64_t>(std::llround((sum_bil_rmse / static_cast<double>(kScenes.size())) * 1000.0));
        out["mean_bicubic_rmse_x1000"] =
            static_cast<std::int64_t>(std::llround((sum_bic_rmse / static_cast<double>(kScenes.size())) * 1000.0));
        out["mean_bilinear_mae_x1000"] =
            static_cast<std::int64_t>(std::llround((sum_bil_mae / static_cast<double>(kScenes.size())) * 1000.0));
        out["mean_bicubic_mae_x1000"] =
            static_cast<std::int64_t>(std::llround((sum_bic_mae / static_cast<double>(kScenes.size())) * 1000.0));
        out["scenes"] = JsonValue(std::move(scenes_arr));
        std::cout << out.to_canonical_json() << "\n";
        return q_ok ? 0 : 1;
#endif
    }
    const Seed128 seed = seed128_from_u64(0xBE4C0001ull, 2026ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    config::apply_quality_tier(*rules, bench_quality);
    const bool skip_cpu_benches = offscreen_render && render_only;
#ifdef ISLWE_HEADLESS_ONLY
    (void)skip_cpu_benches;
    if (offscreen_render && render_only) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = "--render-only requires Vulkan rendering (not headless-only build)";
        std::cout << err.to_canonical_json() << "\n";
        return 1;
    }
#endif
    bool ok = true;
    JsonValue j = JsonValue::object();
    if (!skip_cpu_benches) {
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

        // 3. Real-time 48 kHz audio + 8-line Hadamard FDN block DSP budget (<= 600 us per 5.33 ms block) + 0
        // underflows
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
            audio_samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(t_aud1 - t_aud0).count() /
                                    64);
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

        ok = (sim_us <= kSimBudgetUs) && (sim_par_us <= kSimBudgetUs) && (audio_us <= kAudioBudgetUs) &&
             (audio_underflows == 0u) && (rss_bytes <= kRamBudget) && (vram_est <= kVramBudget);
        if (kEnforceMeshBudget) {
            ok = ok && (mesh_us <= kMeshBudgetUs);
        }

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
    } else {
        j["mode"] = "render-only";
        j["runs"] = static_cast<std::int64_t>(runs);
    }

#ifndef ISLWE_HEADLESS_ONLY
    if (offscreen_render) {
        runtime::InfiniteWorldStreamer render_streamer(seed, 2u);
        float lx = 16.384f, ly = 12.32f, lz = 16.384f;
        render_streamer.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);

        render::VulkanRenderer vk;
        render::RendererInitOptions ropts{};
        ropts.width = req_width;
        ropts.height = req_height;
        ropts.offscreen = true;
        ropts.shadow_cubemap_size = rules->presentation.shadow_cubemap_size;
        ropts.render_scale_q8 = rules->presentation.render_scale_q8;
        ropts.upscale_filter = req_upscale_filter;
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
            std::vector<std::int64_t> gpu_upscale_us;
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
                        gpu_upscale_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_upscale_us)));
                        gpu_hud_us.push_back(static_cast<std::int64_t>(std::llround(tel.last_gpu_hud_us)));
                    }
                }
            }
            const auto tel = vk.telemetry();
            j["offscreen_render_ok"] = render_ok;
            j["render_frames"] = static_cast<std::int64_t>(cpu_us.size());
            j["render_width"] = static_cast<std::int64_t>(ropts.width);
            j["render_height"] = static_cast<std::int64_t>(ropts.height);
            j["scene_width"] = static_cast<std::int64_t>(tel.scene_width);
            j["scene_height"] = static_cast<std::int64_t>(tel.scene_height);
            j["render_scale_q8"] = static_cast<std::int64_t>(tel.render_scale_q8);
            j["upscale_filter"] = std::string(render::render_upscale_filter_name(tel.upscale_filter));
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
            j["gpu_upscale_p50_us"] = percentile_i64(gpu_upscale_us, 50.0);
            j["gpu_upscale_p95_us"] = percentile_i64(gpu_upscale_us, 95.0);
            j["gpu_upscale_p99_us"] = percentile_i64(gpu_upscale_us, 99.0);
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
