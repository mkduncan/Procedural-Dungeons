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
    "moment-by-the-feet": ("--gate 6", [("apps/islwe_game/play_core.cpp", "return std::llabs(a - b) <= 1;", "return a == b;")]),
    "gate-lifted": ("--gate 6", [(MOMENT, "        gates_moving_.clear(); // A gate at rest stays shut when somebody leans on it." + NL, "")]),
    "numbers-go-on": ("--gate 6", [(MOMENT, "std::max(1u, m.next_thing_id)", "std::max(next_phys_prop_id_, m.next_thing_id)")]),
    "few-rooms": ("--gate 6", [("libs/L8_runtime/src/play_moment.cpp", "rooms(io, m.fields.chunks, kMostExcavations,", "rooms(io, m.fields.chunks, kMostRooms,")]),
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
