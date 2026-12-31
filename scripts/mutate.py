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
    "none": ("--gate 4 --gate 5 --gate 6", []),
    "levers-in-plan": ("--gate 4", [(SPAWN, LEVERS, ""), (SPAWN, REMEMBER, "    for (std::size_t ei = first_new_entity; ei < inhabitants.size(); ++ei) {" + NL
        + "        auto& e = inhabitants[ei];" + NL + LEVERS + "    }" + NL + REMEMBER)]),
    "levers-not-set": ("--gate 4", [(SPAWN, LEVERS, "        (void)e;" + NL)]),
    "twins": ("--gate 6", [("libs/L3_world/src/population.cpp", "    number_twins(inhabitants, first_inhabitant);" + NL
        + "    number_twins(things, first_thing);" + NL, "    (void)&number_twins<Inhabitant>;" + NL + "    (void)&number_twins<LooseThing>;" + NL)]),
    "rooms-due": ("--fights 1 20", [(MOMENT, "        if (turn > 1u) rooms_due_[c] = static_cast<std::uint8_t>(turn - 1u);" + NL, "")]),
    "rooms-asked": ("--fights 1 20", [(MOMENT, "    run_in_frames(true);", "    //")]),
    "no-bonus": ("--gate 5", [("libs/L5_simulation/include/islwe/simulation/realization.hpp", "kLevelBonusQ16 = 8'192;", "kLevelBonusQ16 = 0;")]),
    "evict": ("--fights 11 20", [(MOMENT, "    evict_distant_entities_locked(); // No room", "    // No room"), (MESHING, "        origin_chunk_ = ChunkCoord3D{cx, cy, cz};" + NL + "        evict_distant_entities_locked();" + NL, "        origin_chunk_ = ChunkCoord3D{cx, cy, cz};" + NL)]),
    "levels-lost": ("--fights 1 20", [(MOMENT, "    m.levels = saved_levels_locked();" + NL, "")]),
    "ties": ("--gate 5", [(LEVELS, "                if (x.id != y.id) return x.id < y.id;" + NL, "                if (x.id != y.id) return y.id < x.id;" + NL)]),
    "not-booked": ("--gate 5", [("libs/L8_runtime/src/infinite_world_levels.cpp", "    if (attached_world_ != nullptr) book_levels_locked();" + NL, "")]),
    "foreign-moment": ("--gate 6", [("libs/L4_persistence/src/container_v2.cpp", "std::equal(checkpoint.begin(), checkpoint.end(), moment->begin()))", "!checkpoint.empty())")]),
    "slopes": ("--gate 4", [("libs/L4_navigation/src/walk_mesh.cpp", "    out.clear();" + NL + "    for (const WalkTile::Slope& s", "    out.clear();" + NL + "    if (chunk.y > -1'000'000) return;" + NL + "    for (const WalkTile::Slope& s")]),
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
