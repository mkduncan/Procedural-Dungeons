#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('the fine patch stays at the dripstone, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_meshing.cpp', 'if (!edits || !edits->try_sample_override_mm(eye, d_mm)) return std::nullopt;', 'if (!edits || !edits->try_sample_override_mm(eye, d_mm) || d_mm < 1000000) return std::nullopt;'), ('around the player it goes with the state of the rock too', 'libs/L8_runtime/src/infinite_world_scene.cpp', '? shell <= 1', '? shell == 0 && (!under || under->edit_epoch == hero_lod_mesh_->edit_epoch)'), ('over the border it is drawn in the wrong place', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'hero_move = {static_cast<float>(at.x) * kChunkM', 'hero_move = {static_cast<float>(at.x) * 0.0f')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
