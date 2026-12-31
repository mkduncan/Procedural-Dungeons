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
    "falls-begin-anew": ("--gate 6", [(MOMENT, "    take_up_falls(m);" + NL, "")]),
    "pieces-get-new-ids": ("--gate 6", [(MOMENT, "std::exchange(next_phys_prop_id_, f.first_thing_id)", "std::exchange(next_phys_prop_id_, next_phys_prop_id_)")]),
    "pieces-stand-still-for-a-step": ("--gate 6", [(MOMENT, "            t.body.prev_pos_mm = before[t.fracture_shard_index].pos_mm;" + NL, "")]),
    "rubble-forgotten": ("--gate 6", [("libs/L8_runtime/src/infinite_world_interactions.cpp", "        catch_up_with_edits(hc);" + NL, "")]),
    "pieces-get-new-levels": ("--gate 6", [(MOMENT, "            t.level = static_cast<world::RealizationTier>(f.levels[t.fracture_shard_index]);" + NL, "")]),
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
