#!/usr/bin/env python3
"""Undo one repair in the checked-out tree, for the proof that its test fails without it."""

import sys
from pathlib import Path

PHYSICS = "libs/L4_physics/src/physics.cpp"
PLACED = "libs/L8_runtime/src/infinite_world_physics.cpp"
MESHING = "libs/L8_runtime/src/infinite_world_meshing.cpp"
CONTAINER = "libs/L4_persistence/src/container_v2.cpp"
CLEAR = "auth_char_body_.push_mm_s = Vec3Mm{};"

# repair: (file, text, replacement, which occurrence)
UNDO = {
    "friction": (PHYSICS, "std::max<std::int64_t>(0LL, push - max_dv)", "push", 0),
    "wall": (PHYSICS, "vx = body.push_mm_s.x = 0;", "vx = 0;", 0),
    "mantle": (PHYSICS, "        body.push_mm_s = Vec3Mm{};\n", "", 0),
    "fly": (PHYSICS, "(body.mode == LocomotionMode::Fly) ? 0LL : ", "", 0),
    "respawn": (PLACED, CLEAR, "", 0),
    "placed": (PLACED, CLEAR, "", 1),
    "travel": (MESHING, CLEAR, "", 0),
    "load": (MESHING, CLEAR, "", 1),
    "migration-mark": (CONTAINER, "migrated ? kFileFlagMigratedFromV2 : 0u", "(migrated && rec_ver == 0u) ? kFileFlagMigratedFromV2 : 0u", 0),
    "any-generator": (CONTAINER, "std::memcmp(id.generator_bundle_hash, v2_gbh.data(), 32u) == 0;", "(std::memcmp(id.generator_bundle_hash, v2_gbh.data(), 32u) == 0 || rec_ver != 0u);", 0),
    "fight-steps": ("apps/islwe_game/main.cpp", 'script == "fight" && kFightDecisionSteps', "false && kFightDecisionSteps", 0),
}

path, old, new, nth = UNDO[sys.argv[1]]
text = Path(path).read_text(encoding="utf-8")
at = -1
for _ in range(nth + 1):
    at = text.index(old, at + 1)
Path(path).write_text(text[:at] + new + text[at + len(old) :], encoding="utf-8")
