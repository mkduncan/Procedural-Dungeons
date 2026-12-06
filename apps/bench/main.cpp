#include "infinite_world.hpp"

#include "islwe/audio/audio_engine.hpp"
#include "islwe/config/config.hpp"
#include "islwe/media/audio_synth.hpp"
#include "islwe/release_support/release_support.hpp"
#include "islwe/simulation/living_world.hpp"

#include <chrono>
#include <iostream>
#include <string_view>

// Deterministic Throughput & Memory Benchmark Runner (§18.3, §19 Budgets)
int main(int argc, char** argv) {
    using namespace islwe;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a(argv[i]);
        if (a == "--version" || a == "-V" || a == "-v") {
            std::cout << "islwe_bench " << kEngineVersion << "\n";
            return 0;
        }
        if (a == "--help" || a == "-h" || a == "-?" || a == "/?" || a == "help") {
            std::cout << "islwe_bench " << kEngineVersion << "\n"
                      << "Usage: islwe_bench [--version]\n"
                      << "  Runs deterministic 20 Hz simulation tick, LOD0 Surface Nets, and 48 kHz Hadamard FDN benchmarks.\n";
            return 0;
        }
    }
    ScopedDeterministicFp fp;
    const Seed128 seed = seed128_from_u64(0xBE4C0001ull, 2026ull);
    auto rules = config::resolve_rule_stack("determinism_reference", seed);
    world::World w = world::World::create(seed, *rules);
    simulation::run_world_genesis(w, 200u);

    // 1. Authoritative 20 Hz simulation tick budget (<= 4.0 ms per 50 ms step) — 1T and Parallel NT
    const auto t_sim0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 40; ++i) simulation::step_world_tick(w, 50, nullptr);
    const auto t_sim1 = std::chrono::steady_clock::now();
    const std::int64_t sim_us = std::chrono::duration_cast<std::chrono::microseconds>(t_sim1 - t_sim0).count() / 40;

    JobSystem sim_jobs(0u);
    const auto t_psim0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 40; ++i) simulation::step_world_tick(w, 50, &sim_jobs);
    const auto t_psim1 = std::chrono::steady_clock::now();
    const std::int64_t sim_par_us = std::chrono::duration_cast<std::chrono::microseconds>(t_psim1 - t_psim0).count() / 40;

    // 2. Surface Nets 3D chunk extraction throughput
    runtime::InfiniteWorldStreamer streamer(seed, 1u);
    const auto t_mesh0 = std::chrono::steady_clock::now();
    const auto m0 = streamer.build_chunk_mesh(0, 0, 0, 0);
    const auto t_mesh1 = std::chrono::steady_clock::now();
    const std::int64_t mesh_us = std::chrono::duration_cast<std::chrono::microseconds>(t_mesh1 - t_mesh0).count();

    // 3. Real-time 48 kHz audio + 8-line Hadamard FDN block DSP budget (<= 600 us per 5.33 ms block)
    audio::Mixer mixer;
    auto phrase = media::audio::compose_cultural_music(w.Omega.world_key, media::audio::MusicCulture::Delver, WorldTime{0}, 0, 16384, 8192, 1000u);
    mixer.play_stereo(audio::BusId::Music, audio::VoicePriority::Ambient, phrase.pcm_stereo, 0.5f, true);
    std::array<float, audio::kMixerBlockFrames * 2u> blk{};
    const auto t_aud0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 64; ++i) mixer.render_block(blk);
    const auto t_aud1 = std::chrono::steady_clock::now();
    const std::int64_t audio_us = std::chrono::duration_cast<std::chrono::microseconds>(t_aud1 - t_aud0).count() / 64;

    const std::uint64_t rss_bytes = release_support::process_working_set_bytes();
    const std::uint64_t vram_est = static_cast<std::uint64_t>(streamer.estimated_vram_bytes());
    constexpr std::uint64_t kRamBudget = 640ull * 1024ull * 1024ull;
    constexpr std::uint64_t kVramBudget = 512ull * 1024ull * 1024ull;

    JsonValue j = JsonValue::object();
    j["ok"] = (sim_us <= 4000 && sim_par_us <= 4000 && audio_us <= 600 && rss_bytes <= kRamBudget && vram_est <= kVramBudget);
    j["sim_tick_avg_us"] = sim_us;
    j["sim_parallel_tick_avg_us"] = sim_par_us;
    j["sim_parallel_threads"] = static_cast<std::int64_t>(sim_jobs.worker_count());
    j["sim_budget_us"] = 4000;
    j["chunk_lod0_mesh_us"] = mesh_us;
    j["chunk_lod0_verts"] = static_cast<std::int64_t>(m0.vertices.size());
    j["audio_block_avg_us"] = audio_us;
    j["audio_budget_us"] = 600;
    j["working_set_bytes"] = static_cast<std::int64_t>(rss_bytes);
    j["ram_budget_bytes"] = static_cast<std::int64_t>(kRamBudget);
    j["estimated_vram_bytes"] = static_cast<std::int64_t>(vram_est);
    j["vram_budget_bytes"] = static_cast<std::int64_t>(kVramBudget);
    std::cout << j.to_canonical_json() << "\n";
    return j["ok"].as_bool() ? 0 : 1;
}
