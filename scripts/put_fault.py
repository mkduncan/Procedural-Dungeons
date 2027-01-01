#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('what is out of view goes up as early', 'libs/L8_runtime/src/infinite_world_scene.cpp', '            if (sc.in_view) bring_to_gpu(sc);\n', '            bring_to_gpu(sc);\n'), ('two in a picture at the start too', 'libs/L8_runtime/src/infinite_world_scene.cpp', '(all_in_view && sc.in_view)', '(all_in_view && sc.r < 0)'), ('what is out of view goes up at once at the start', 'libs/L8_runtime/src/infinite_world_scene.cpp', '(all_in_view && sc.in_view)', 'all_in_view'), ('what lies behind goes up at once at the start', 'libs/L8_runtime/src/infinite_world_scene.cpp', '.in_view = false});', '.in_view = true});')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
