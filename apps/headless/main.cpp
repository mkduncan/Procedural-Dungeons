#include "islwe/config/config.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/tools/tools_common.hpp"

#include <iostream>

// Zero-GPU / Zero-Window Headless Simulation & World Tool:
// genesis, simulate, stats, region, audit, replay (§2.2, §18.3)
int main(int argc, char** argv) {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_headless " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_headless " << kEngineVersion << "\n"
                  << "Usage: islwe_headless <genesis|simulate|stats|region|audit|replay> [--seed <u64>] [--preset <name>]\n"
                  << "                      [--world <file.islwe>] [--years <n>] [--ticks <n>] [--threads <n>]\n"
                  << "                      [--cx <i64> --cy <i64> --cz <i64>] [--version]\n";
        return 0;
    }
    const std::string cmd = args.command.empty() ? "genesis" : args.command;

    const Seed128 seed = seed128_from_u64(0x1517E2026ull, static_cast<std::uint64_t>(args.get_i64("seed", 42)));
    const std::string preset = args.get("preset", "determinism_reference");
    auto rules = config::resolve_rule_stack(preset, seed);
    if (!rules) {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = rules.error().message;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    }

    const std::string world_path = args.get("world", "");
    const std::uint32_t threads = static_cast<std::uint32_t>(std::max<std::int64_t>(1, args.get_i64("threads", 1)));

    if (cmd == "genesis") {
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, static_cast<std::uint32_t>(args.get_i64("years", 200)));
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, seed);
            if (!sc || !sc->save_world_snapshot(w, true)) {
                JsonValue err = JsonValue::object(); err["ok"] = false; err["error"] = "save failed";
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
        }
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "genesis";
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "simulate") {
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        const std::int64_t ticks = std::max<std::int64_t>(1, args.get_i64("ticks", 20));
        JobSystem jobs(threads);
        std::vector<std::uint64_t> work(16, 0);
        jobs.parallel_for_deterministic(16u, [&](std::size_t i) { work[i] = i * 31u + 7u; });
        for (std::int64_t i = 0; i < ticks; ++i) simulation::step_world_tick(w, 50);
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, seed);
            if (sc) (void)sc->save_world_snapshot(w, true);
        }
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "simulate";
        out["steps_run"] = ticks;
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "stats") {
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::open_existing(world_path);
            if (!sc) {
                JsonValue err = JsonValue::object(); err["ok"] = false; err["error"] = sc.error().message;
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
            auto lw = sc->load_world_snapshot();
            if (!lw) return 1;
            JsonValue out = lw->summarize_canonical();
            out["ok"] = true;
            out["command"] = "stats";
            out["checkpoint_hash"] = hex_encode(sc->world_checkpoint_hash());
            std::cout << out.to_canonical_json() << "\n";
            return 0;
        }
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "stats";
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "region") {
        const std::int64_t cx = args.get_i64("cx", 0);
        const std::int64_t cy = args.get_i64("cy", 0);
        const std::int64_t cz = args.get_i64("cz", 0);
        generation::geology::GeologyContext gctx{};
        gctx.world_key = derive_world_key(seed);
        auto wp = chunk_to_world_center(MacroCoord{}, ChunkCoord3D{cx, cy, cz});
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        const auto cave = generation::speleogenesis::sample_cave(gctx, wp ? *wp : WorldPosition{}, geo);
        JsonValue out = JsonValue::object();
        out["ok"] = true;
        out["command"] = "region";
        out["cx"] = cx; out["cy"] = cy; out["cz"] = cz;
        out["rock"] = std::string(generation::geology::rock_unit_by_id(geo.rock_id).logical_id);
        out["regime"] = generation::geology::depth_regime_name(geo.regime);
        out["cave_process"] = cave.component_id;
        out["ore"] = std::string(geo.ore.logical_id);
        out["mag_deflection_mdeg"] = static_cast<std::int64_t>(geo.magnetic_deflection_mdeg);
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "audit") {
        JsonValue out = tools::run_conformance_audit();
        out["command"] = "audit";
        std::cout << out.to_canonical_json() << "\n";
        return out["ok"].as_bool() ? 0 : 1;
    }

    if (cmd == "replay") {
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        simulation::ClockSession clock(simulation::ClockDriverKind::Replay, 50);
        clock.set_replay_log({
            {WorldTime{100}, "craft", 0, 0},
            {WorldTime{250}, "craft", 0, 2},
        });
        clock.advance_replay_to(w, WorldTime{500});
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "replay";
        out["crafted"] = w.Xi.total_crafted_recipes;
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    JsonValue err = JsonValue::object();
    err["ok"] = false;
    err["error"] = "unknown command: " + cmd;
    std::cout << err.to_canonical_json() << "\n";
    return 2;
}
