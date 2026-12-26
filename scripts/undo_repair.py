#!/usr/bin/env python3
"""Undo one part in the checked-out tree, for the proof that its test fails without it."""

import sys
from pathlib import Path

HIER = "libs/L4_navigation/src/hier_graph.cpp"
PLANNING = "libs/L8_runtime/src/infinite_world_planning.cpp"
ENTITIES = "libs/L8_runtime/src/infinite_world_entities.cpp"

# part: (file, text, replacement)
UNDO = {
    "tie": (HIER, "return c > o.c;", "return c < o.c;"),
    "shaft-cost": (HIER, "kShaftStep = 14", "kShaftStep = 10"),
    "closed-gate": (HIER, " || (e.has_door && !e.door_open)", ""),
    "intended-route": (HIER, "!e.realized || ", ""),
    "macro-level": (HIER, "cluster_of(q.goal, kRegionChunks)) > 1;", "cluster_of(q.goal, kRegionChunks)) > 99;"),
    "join-order": (PLANNING, "(pi == 5u) ? np.get() : nullptr", "nullptr"),
    "lever": (PLANNING, "            e.door_open = open;\n", ""),
    "way-round": (ENTITIES, "if (!astar.found && corridor.size() >= 3u", "if (false && corridor.size() >= 3u"),
}

path, old, new = UNDO[sys.argv[1]]
text = Path(path).read_text(encoding="utf-8")
assert text.count(old) == 1, (sys.argv[1], text.count(old))
Path(path).write_text(text.replace(old, new), encoding="utf-8")
