#include "islwe/tools/tools_common.hpp"

#include <cstdio>
#include <exception>
#include <iostream>

// World inspection & maintenance CLI: diff, repair, compact, seedscan, conformance, slo (§18.3)
int main(int argc, char** argv) try {
    using namespace islwe;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_worldtool " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout << "islwe_worldtool " << kEngineVersion << "\n"
                  << "Usage: islwe_worldtool <conformance|slo|seedscan|diff|repair|compact> [options]\n"
                  << "  diff <a.islwe> <b.islwe>             Compare world container hashes and generations\n"
                  << "  repair <world.islwe>                 Recover latest valid superblock and compact\n"
                  << "  compact <world.islwe>                Compact append-only segments preserving checkpoint hash\n"
                  << "  seedscan [--start <u64> --count <n>] Survey procedural geology and speleogenesis across seeds\n"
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
    } else if (cmd == "seedscan") {
        out = tools::scan_seeds(static_cast<std::uint64_t>(args.get_i64("start", 1)),
                                static_cast<std::uint32_t>(args.get_i64("count", 8)));
    } else if (cmd == "conformance") {
        out = tools::run_conformance_audit();
    } else if (cmd == "slo") {
        out = tools::run_slo_check();
    } else {
        out["ok"] = false;
        out["error"] = "unknown worldtool command: " + cmd;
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
