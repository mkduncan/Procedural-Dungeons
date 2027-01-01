#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('people and hunters in a mirror, as in 3.6.0', 'libs/L8_runtime/include/infinite_world_geom_helpers.hpp', 'x, feet_y, z, -yaw, 0.0f, 1.0f);\n}\n\n// 4-Bone', 'x, feet_y, z, yaw, 0.0f, 1.0f);\n}\n\n// 4-Bone'), ('fish in a mirror, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'lx, ly, lz, -e.yaw, 0.0f, f_scale, 1.0f', 'lx, ly, lz, e.yaw, 0.0f, f_scale, 1.0f'), ('other animals in a mirror, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'ftpl.indices, lx, ly, lz, -e.yaw, 0.0f,', 'ftpl.indices, lx, ly, lz, e.yaw, 0.0f,'), ('who walks looks where its mind is', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'if (mps < kWalksMps || mps > kRunsMps) return front;', 'return front;'), ('no places between two steps, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'const double part = std::clamp(between_steps, 0.0f, 1.0f);', 'const double part = between_steps > 0.0f ? 1.0 : 0.0;'), ('each bone turns about a place of its own, as in 3.6.0', 'libs/L8_runtime/include/infinite_world_geom_helpers.hpp', 'if (chain && b > 0u) {', 'if (chain && b > 4u) {'), ('the bones of 3.6.0', 'libs/L8_runtime/src/infinite_world_planning.cpp', '{{0.0f, 0.0f, -0.10f}, {0.0f, 0.0f, -0.05f}, {0.0f, 0.0f, 0.06f}, {0.0f, 0.0f, 0.06f}}', '{{0.0f, 0.06f, 0.08f}, {0.0f, 0.06f, 0.0f}, {0.0f, 0.06f, -0.10f}, {0.0f, 0.06f, -0.22f}}')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
