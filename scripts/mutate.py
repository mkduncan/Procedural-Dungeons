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
    "none": ("--gate 4 --gate 6", []),
    "receipts": ("--gate 6", [("libs/L5_simulation/src/hydro_gas_fire.cpp", "                w.next_flux_tx_ordinal = number;" + NL, "                (void)number;" + NL)]),
    "rooms-asked": ("--gate 6", [(MOMENT, "    run_in_frames(true);", "    //")]),
    "levers-in-plan": ("--gate 4 --gate 6", [(SPAWN, "        auto& e = inhabitants[ei];" + NL + LEVERS + "    }" + NL, "    }" + NL), (SPAWN, REMEMBER, "    for (std::size_t ei = first_new_entity; ei < inhabitants.size(); ++ei) {" + NL
        + "        auto& e = inhabitants[ei];" + NL + LEVERS + "    }" + NL + REMEMBER)]),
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
