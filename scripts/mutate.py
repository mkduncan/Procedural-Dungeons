"""mutate.py <name> | --list: takes one repair out of the tree. Each has the command that must fail then."""
import pathlib
import sys

NL = chr(10)
SPAWN = "libs/L8_runtime/src/infinite_world_spawning.cpp"
MOMENT = "libs/L8_runtime/src/infinite_world_moment.cpp"
MESHING = "libs/L8_runtime/src/infinite_world_meshing.cpp"
LEVELS = "libs/L5_simulation/src/realization.cpp"
LEVERS = "        if (e.kind == InteractiveKind::PortcullisLever) e.toggled = gate_open_locked(c);" + NL
REMEMBER = "    population().remember_plan(first_new_entity, first_new_thing);" + NL
M = {
    "none": ("--gate 6", []),
    "bookings-count": ("--gate 6", [("libs/L5_simulation/src/hydro_gas_fire.cpp", "w.flux_gate.revision() > w.level_bookings", "w.flux_gate.revision() > 0u")]),
    "measure-receipts": ("--gate 6", [("tests/islwe_tests/fights_go_on.cpp", "void replay_goes_as_the_game_did() {" + NL, """void replay_goes_as_the_game_did() {
    for (const std::uint64_t seed : {42ull, 7ull}) {
        Game g(seed, 2u, 0u, false);
        game::MovementWish wish;
        for (int i = 0; i < 6'000; ++i) {
            const int way = i / 100 % 7;
            wish.wish_z = way < 3 ? -1.0f : way == 5 ? 1.0f : 0.0f;
            wish.wish_x = way == 3 ? 1.0f : way == 4 || way == 6 ? -1.0f : 0.0f;
            g.step(wish);
            if (i % 2'000 == 1'999)
                CHECK_MSG(false, "MEASURE seed " + std::to_string(seed) + " steps " + std::to_string(i + 1) + " receipts " +
                                     std::to_string(g.w.flux_gate.committed_receipts().size()) + " of " +
                                     std::to_string(sizeof(tx::FluxReceipt)) + " bytes, bookings of levels " +
                                     std::to_string(g.w.level_bookings) + ", ticks " + std::to_string(g.w.Omega.now.ticks));
        }
    }
""")]),
}
if sys.argv[1] == "--list":
    print(" ".join(M))
    raise SystemExit
command, edits = M[sys.argv[1]]
for name, old, new in edits:
    p = pathlib.Path(name)
    t = p.read_bytes().decode("utf-8")
    assert t.count(old) == 1, (name, t.count(old), old)
    p.write_bytes(t.replace(old, new).encode("utf-8"))
print(command)
