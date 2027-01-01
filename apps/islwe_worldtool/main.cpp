#include "census.hpp"
#include "islwe/tools/tools_common.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// World inspection & maintenance CLI: diff, repair, compact, seedscan, conformance, slo (§16.2.2)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_worldtool " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout
            << "islwe_worldtool " << kEngineVersion << "\n"
            << "Usage: islwe_worldtool <conformance|slo|seedscan|census|diff|repair|compact|drop-caches|migrate|fork> "
               "[options]\n"
            << "  diff <a.islwe> <b.islwe>             Compare world container hashes, generations, and branches\n"
            << "  repair <world.islwe>                 Recover latest valid superblock and compact\n"
            << "  compact <world.islwe>                Compact append-only segments preserving checkpoint hash\n"
            << "  drop-caches <world.islwe>            Drop derivable cache segments preserving checkpoint hash\n"
            << "  migrate <v2.islwe> [out.v3.islwe]    Non-destructively migrate V2 container to V3\n"
            << "  fork <v3.islwe> <out_fork.islwe>     Fork divergent local branch with fresh BranchId\n"
            << "  seedscan [--start <u64> --count <n>] Survey procedural geology and speleogenesis across seeds\n"
            << "  census [--start <u64> --count <n>]   Count what a part of each world is like: its rock, floors, "
               "slopes, kinds\n"
            << "         [--across <n>] [--up <n>]     of chunks, built places and persons, one line of JSON for each "
               "seed\n"
            << "  conformance                          Audit mass balance and single-custodian invariants\n"
            << "  slo                                  Measure 20 Hz simulation tick budget compliance\n";
        return 0;
    }
    const std::string cmd = args.command.empty() ? "conformance" : args.command;

    JsonValue out = JsonValue::object();
    if (cmd == "diff") {
        if (args.positional.size() < 2u) {
            out["ok"] = false;
            out["error"] = "usage: islwe_worldtool diff <a.islwe> <b.islwe>";
        } else {
            out = tools::diff_world_containers(args.positional[0], args.positional[1]);
        }
    } else if (cmd == "repair") {
        const std::string p = args.positional.empty() ? args.get("world") : args.positional[0];
        out = tools::repair_world_container(p);
    } else if (cmd == "compact") {
        const std::string p = args.positional.empty() ? args.get("world") : args.positional[0];
        out = tools::compact_world_container(p);
    } else if (cmd == "drop-caches") {
        const std::string p = args.positional.empty() ? args.get("world") : args.positional[0];
        out = tools::drop_world_derivable_caches(p);
    } else if (cmd == "migrate") {
        if (args.positional.empty() && args.get("world").empty()) {
            out["ok"] = false;
            out["error"] = "usage: islwe_worldtool migrate <v2.islwe> [out.v3.islwe]";
        } else {
            const std::filesystem::path src = args.positional.empty() ? args.get("world") : args.positional[0];
            const std::filesystem::path dst = (args.positional.size() >= 2u) ? args.positional[1] : args.get("out");
            out = tools::migrate_world_container(src, dst);
        }
    } else if (cmd == "fork") {
        if (args.positional.size() < 2u) {
            out["ok"] = false;
            out["error"] = "usage: islwe_worldtool fork <v3.islwe> <out_fork.islwe>";
            std::cout << out.to_canonical_json() << "\n";
            return 2;
        }
        out = tools::fork_world_container(args.positional[0], args.positional[1]);
    } else if (cmd == "seedscan") {
        const auto start_r = args.try_get_i64("start", 1);
        const auto count_r = args.try_get_i64("count", 8);
        if (!start_r || !count_r || *start_r < 0 || *count_r < 1 || *count_r > 10000) {
            out["ok"] = false;
            out["error"] = !start_r ? start_r.error().message
                                    : (!count_r ? count_r.error().message : "seedscan start/count out of range");
            std::cout << out.to_canonical_json() << "\n";
            return 2;
        }
        out = tools::scan_seeds(static_cast<std::uint64_t>(*start_r), static_cast<std::uint32_t>(*count_r));
    } else if (cmd == "census") {
        const auto start_r = args.try_get_i64("start", 1);
        const auto count_r = args.try_get_i64("count", 1);
        const auto across_r = args.try_get_i64("across", 9);
        const auto up_r = args.try_get_i64("up", 3);
        if (!start_r || !count_r || !across_r || !up_r || *start_r < 0 || *count_r < 1 || *count_r > 10000 ||
            *across_r < 1 || *across_r > 33 || *up_r < 1 || *up_r > 33) {
            out["ok"] = false;
            out["error"] =
                "usage: islwe_worldtool census [--start <u64>] [--count <n>] [--across <1-33>] [--up <1-33>]";
            std::cout << out.to_canonical_json() << "\n";
            return 2;
        }
        tools::CensusPart part;
        part.across = *across_r;
        part.up = *up_r;
        // A world for each thread; the lines come in the order of the seeds.
        const auto count = static_cast<std::size_t>(*count_r);
        std::vector<std::string> lines(count);
        std::mutex turn;
        std::size_t next = 0, written = 0;
        std::vector<std::thread> threads;
        for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); ++t)
            threads.emplace_back([&] {
                ScopedDeterministicFp each_thread;
                std::unique_lock lock(turn);
                while (next < count) {
                    const std::size_t i = next++;
                    lock.unlock();
                    const auto seed = seed128_from_u64(0x1517E2026ull, static_cast<std::uint64_t>(*start_r) + i);
                    std::string line = tools::take_census(seed, part).to_canonical_json();
                    lock.lock();
                    lines[i] = std::move(line);
                    for (; written < count && !lines[written].empty(); ++written)
                        std::cout << lines[written] << std::endl;
                }
            });
        for (auto& t : threads)
            t.join();
        return 0;
    } else if (cmd == "conformance") {
        out = tools::run_conformance_audit();
    } else if (cmd == "slo") {
        out = tools::run_slo_check();
    } else {
        out["ok"] = false;
        out["error"] = "unknown worldtool command: " + cmd;
        std::cout << out.to_canonical_json() << "\n";
        return 2;
    }

    std::cout << out.to_canonical_json() << "\n";
    return out["ok"].as_bool() ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
