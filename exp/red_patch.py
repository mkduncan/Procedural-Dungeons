"""Builds faults into the new code, one of which is switched on by ISLWE_MUTANT=<n>, and lets ONLY=<suite> run one suite.
red_patch.py steps | body"""
import os, pathlib, subprocess, sys
which = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("WHICH", "steps")
if not os.environ.get("TRY"):
    subprocess.run(["git", "apply", "--exclude=.github/*", os.environ["RUNNER_TEMP"] + f"/exp/{which}.diff"], check=True)
pathlib.Path("libs/L0_core/include/islwe/core/mutant.hpp").write_text(
    "#pragma once\n#include <cstdlib>\nnamespace islwe {\ninline int mutant() {\n    static const int n = std::getenv(\"ISLWE_MUTANT\") ? std::atoi(std::getenv(\"ISLWE_MUTANT\")) : 0;\n    return n;\n}\n}\n")


def sub(rel, *pairs):
    p = pathlib.Path(rel)
    t = p.read_text(encoding="utf-8")
    for old, new in pairs:
        assert t.count(old) == 1, (rel, t.count(old), old[:80])
        t = t.replace(old, new)
    i = t.index("#include \"")
    t = t[:i] + '#include "islwe/core/mutant.hpp"\n' + t[i:]
    p.write_text(t, encoding="utf-8")


suites = {"steps": ["large_worlds"], "body": ["bodies_get_out", "first_look"]}[which]
calls = "".join(f'        if (std::string_view(only) == "{s}") {s}();\n' for s in suites)
if which == "body":
    calls += '        if (std::string_view(only) == "drawn_is_solid") drawn_is_solid(1u, 3u, true);\n'
sub("tests/islwe_tests/main.cpp",
    ("    if (stress_async_loops > 0) {\n",
     "    if (const char* only = std::getenv(\"ONLY\")) {\n" + calls +
     "        std::cout << \"MUTANT \" << mutant() << \" \" << only << \": \" << g_failures << \" of \" << g_assertions << \" failed\\n\";\n"
     "        return g_failures == 0 ? 0 : 1;\n    }\n\n    if (stress_async_loops > 0) {\n"))

if which == "steps":
    sub("libs/L5_simulation/src/living_world.cpp",
        ("            w.lists->lost_crusts(region);\n", "            if (mutant() != 15) w.lists->lost_crusts(region);\n"),
        ("            door_things.push_back(DoorThing{place, *open});\n            marks[place] |= kStateOfDoor;\n",
         "            door_things.push_back(DoorThing{place, *open});\n            if (mutant() != 18) marks[place] |= kStateOfDoor;\n"),
        ("    if (changed)\n        if (const auto it", "    if (changed && mutant() != 20)\n        if (const auto it"),
        ("        if (marked(a, b, kCollapsed)) {\n            ge.blocked = true;\n",
         "        if (marked(a, mutant() == 2 ? a : b, kCollapsed)) {\n            ge.blocked = true;\n"))
    sub("libs/L3_world/include/islwe/world/channels.hpp",
        ("        std::erase(finest, region);\n", "        if (mutant() != 21) std::erase(finest, region);\n"),
        ("        ++edits_of_falls;\n", "        edits_of_falls += mutant() == 22 ? 0u : 1u;\n"))
    sub("libs/L3_world/src/step_lists.cpp",
        ("    if (numbering_ == w.flux_gate.numbering()) return;\n",
         "    if (numbering_ == w.flux_gate.numbering() || (mutant() == 14 && numbering_ != 0u)) return;\n"),
        ("{ return apart(w.Gamma.nodes[i].chunk, nodes_[i]); }",
         "{ return mutant() == 3 ? std::uint64_t{0} : apart(w.Gamma.nodes[i].chunk, nodes_[i]); }"),
        ("            gates.insert_or_assign(both(e), i);\n",
         "        {\n            if (mutant() == 1) gates.emplace(both(e), i);\n            else gates.insert_or_assign(both(e), i);\n        }\n"))
    sub("libs/L5_simulation/src/rock_mechanics.cpp",
        ("        const world::StructuralSpan& eff = turned ? *turned : sp;\n",
         "        const world::StructuralSpan& eff = turned && mutant() != 28 ? *turned : sp;\n"),
        ("        if (const world::RoofCheck::From from = world::RoofCheck::from_of(eff); check.from != from) {\n",
         "        world::RoofCheck::From from = world::RoofCheck::from_of(eff);\n"
         "        if (mutant() == 4) from[8] = 900;\n        if (check.from != from) {\n"))
    sub("libs/L3_world/src/flux_ledger.cpp",
        ("owners_[guess] == owner && stocks_[accounts_[guess].stock] == stock)",
         "owners_[guess] == owner && (mutant() == 5 || stocks_[accounts_[guess].stock] == stock))"),
        ("            for (std::size_t i = 0; i < block.size() && done > 0u; ++i, --done) {\n",
         "            for (std::size_t i = 0; i < block.size() && done > 0u && mutant() != 6; ++i, --done) {\n"),
        ("    if (!std::ranges::all_of(across, wide_is_zero))\n", "    if (!std::ranges::all_of(across, wide_is_zero) && mutant() != 24)\n"),
        ("            accounts_[a].open = false;\n", "            accounts_[a].open = mutant() == 30;\n"))
    p = pathlib.Path("libs/L2_geometry/src/sparse_volume.cpp")
    t = p.read_text(encoding="utf-8")
    head, tail = t.rsplit("    compacted_hash_.reset();\n", 1)
    # The last is in apply_edit()
    t = head + "    if (mutant() != 7) compacted_hash_.reset();\n" + tail
    i = t.index("#include")
    p.write_text(t[:i] + '#include "islwe/core/mutant.hpp"\n' + t[i:], encoding="utf-8")
    sub("libs/L5_simulation/src/hydro_gas_fire.cpp",
        ("    if (seized.empty()) return;\n", "    if (seized.empty() || mutant() == 8) return;\n"),
        ("        if ((seized[a] | seized[b]) == 0u) continue;\n",
         "        if ((seized[a] | (mutant() == 25 ? std::uint8_t{0} : seized[b])) == 0u) continue;\n"),
        ("                    constexpr std::int64_t kStays = 10'000LL / kMostMixedBp - 1LL;\n",
         "                    const std::int64_t kStays = 10'000LL / kMostMixedBp - (mutant() == 26 ? -40LL : 1LL);\n"),
        ("!(abs_dh >= 2LL && below_a_mm(donor)", "!((mutant() == 27 || abs_dh >= 2LL) && (mutant() == 29 || below_a_mm(donor))"),
        ("            if (beside[side] == nullptr) continue;\n",
         "            if (beside[side] == nullptr || (mutant() == 9 && side == 5u)) continue;\n"),
        ("            if (!read_air(*grids[gi].grid, *before[gi])) counts",
         "            if (!read_air(*grids[gi].grid, *before[gi]) && mutant() != 11) counts"),
        ("(works ? 1u : 0u) << z;\n", "(works && mutant() != 16 ? 1u : 0u) << z;\n"),
        ("        if (!counted.load(std::memory_order_relaxed)) {\n", "        if (!counted.load(std::memory_order_relaxed) && mutant() != 36) {\n"),
        ("        if (const auto it = psi.chunks.find(cc); it != psi.chunks.end()) calm(it->second);\n",
         "        if (const auto it = psi.chunks.find(cc); it != psi.chunks.end() && mutant() != 19) calm(it->second);\n"),
        ("        for (; left > 0LL; left -= whole)\n            ++gap;\n",
         "        if (mutant() == 23) return gap;\n        for (; left > 0LL; left -= whole)\n            ++gap;\n"),
        ("        return (amount_times_share - std::copysign(0.49995, amount_times_share)) + kToWhole - kToWhole;\n",
         "        return (amount_times_share - std::copysign(mutant() == 12 ? 0.5 : 0.49995, amount_times_share)) + kToWhole - kToWhole;\n"))
    sub("libs/L5_simulation/src/flood_cells.hpp",
        ("            if (west) row |= west->wet[z] >> 31u;\n", "            if (west && mutant() != 13) row |= west->wet[z] >> 31u;\n"),
        ("        l.c[i] = either(is_low, wave[i], before.wave[i]);\n",
         "        l.c[i] = either(mutant() == 10 ? 0ull : is_low, wave[i], before.wave[i]);\n"),
        ("only_if(less(sum, 0.0) & less(whole * by[i], rest), 1.0)", "only_if(mutant() == 31 ? 0ull : less(sum, 0.0) & less(whole * by[i], rest), 1.0)"),
        ("            look_beside(&Scratch::along_x, -1.0);\n", "            look_beside(&Scratch::along_x, mutant() == 32 ? 1.0 : -1.0);\n"),
        ("            if (too_large < 0) return false;\n", "            if (too_large < 0 && mutant() != 33) return false;\n"),
        ("        const bool anew = !std::exchange(counted, true);\n", "        const bool anew = !std::exchange(counted, true) && mutant() != 34;\n"),
        ("    return below_zero(a - b + 0.0);", "    return below_zero(a - b + (mutant() == 35 ? -0.0 : 0.0));"))
else:
    sub("libs/L4_physics/src/physics.cpp",
        ("    ask(height_mm - 80, radius_mm / 2 - kLeastRoomMm);\n",
         "    if (mutant() != 1) ask(height_mm - 80, radius_mm / 2 - kLeastRoomMm);\n"),
        ("    if (n <= 21LL) return false;", "    if (n <= 21LL || mutant() == 2) return false;"),
        ("                body.grounded = true;\n                (void)slide_off",
         "                body.grounded = mutant() != 3;\n                if (mutant() != 3) (void)slide_off"),
        ("    if (mm <= 0 || mm >= enough_mm) return mm;\n", "    if (mm <= 0 || mm >= enough_mm || mutant() == 4) return mm;\n"),
        ("    for (const std::int64_t part : {2LL, 4LL}) {\n", "    for (const std::int64_t part : {2LL, 4LL}) {\n        if (mutant() == 10) return false;\n"))
    sub("libs/L8_runtime/src/infinite_world_planning.cpp",
        ("    plan->stones_blend = generator() >= config::WorldGenerator::V380;\n",
         "    plan->stones_blend = generator() >= config::WorldGenerator::V380 && mutant() != 5;\n"),
        ("                if (room.trap_telegraph != \"visible_dart_embrasure\") continue;\n",
         "                if (room.trap_telegraph != \"visible_dart_embrasure\" || mutant() == 6) continue;\n"))
    sub("libs/L8_runtime/src/infinite_world_meshing.cpp",
        ("(generator() >= config::WorldGenerator::V380) ? 1'200LL : 0LL", "(mutant() != 7) ? 1'200LL : 0LL"))
    sub("apps/islwe_game/play_core.cpp",
        ("    return std::llround((static_cast<double>(chunk.y", "    return (mutant() == 8 ? -1 : 1) * std::llround((static_cast<double>(chunk.y"))
    sub("libs/L8_runtime/src/infinite_world_places.cpp",
        ("        give_body(thing);\n", "        if (mutant() != 9 || thing.tpl != tpl.crystal) give_body(thing);\n"))
    sub("tests/islwe_tests/bodies_get_out.cpp",
        ("            int out = 0, eye_in_rock = 0, still = 0;\n", r"""            if (held.in_a_slot) {
                for (const std::int64_t up : {350, 426, 274}) {
                    std::cout << "ROOM at " << up << " generator " << static_cast<int>(generator) << "\n";
                    for (int j = -10; j <= 10; ++j) {
                        std::cout << "ROOM";
                        for (int i = -10; i <= 10; ++i)
                            std::cout << " " << s->eval_collision_sdf_mm({held.eye_mm.x + i * 16, held.eye_mm.y - 1'720 + up, held.eye_mm.z + j * 16});
                        std::cout << "\n";
                    }
                }
            }
            int out = 0, eye_in_rock = 0, still = 0;
"""),
        ("                out += t.out;\n", r"""                out += t.out;
                if (held.in_a_slot) {
                    const auto& b = s->authoritative_character_body();
                    std::cout << "ROOM way " << way << " out " << t.out << " ends at " << b.pos.x_mm - held.eye_mm.x << " "
                              << b.pos.y_mm - held.eye_mm.y + 1'720 << " " << b.pos.z_mm - held.eye_mm.z << "\n";
                }
"""))
