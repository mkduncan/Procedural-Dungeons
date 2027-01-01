#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('solids are taken from too near', 'libs/L8_runtime/src/infinite_world_sdf.cpp', 'beside_collider_mm(col, rel_mm) <= kNearMm + kSolidsNearMm', 'beside_collider_mm(col, rel_mm) <= 600'), ('bodies are taken from too near', 'libs/L8_runtime/src/infinite_world_sdf.cpp', '<= kNearMm + kBodyReachMm;', '<= 900;'), ('what is near is used everywhere', 'libs/L8_runtime/src/infinite_world_sdf.cpp', 'return here ? &*around.near : nullptr;', 'return here || g_mm.x != m.x ? &*around.near : nullptr;'), ('nobody asks the solids farther off', 'libs/L8_runtime/src/infinite_world_sdf.cpp', 'if (near == nullptr || d_mm > static_cast<double>(kSolidsNearMm))', 'if (near == nullptr)')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
