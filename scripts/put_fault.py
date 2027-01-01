#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('a dug chunk goes at once, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_meshing.cpp', 'outdated_meshes_[it->first] = std::move(it->second);', 'pending_gpu_evictions_.push_back({macro_shift_.x, macro_shift_.y, macro_shift_.z, c.x, c.y, c.z, lod});'), ('nothing stands in for a chunk that waits, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'if (!gpu.has_chunk_mesh(key_of(lod))) continue;', 'if (gpu.initialized()) continue;'), ('what stands in goes too early', 'libs/L8_runtime/src/infinite_world_scene.cpp', 'if (stand_ins.contains(key)) {', 'if (stand_ins.contains(key) && key.lod > 9u) {'), ('the middle level ends at the border, as in 3.6.0', 'libs/L2_geometry/src/surface_nets.cpp', 'lod >= 1u, scope_fn, cert_fn', 'lod >= 2u, scope_fn, cert_fn'), ('loaded in the order of the map, as in 3.6.0', 'libs/L3_world/src/stream_director.cpp', 'if (a.distance2 != b.distance2) return a.distance2 < b.distance2;\n        return *a.key', 'return *a.key'), ('what is out of view is loaded as early', 'libs/L3_world/src/stream_director.cpp', 'return 2 * first + (in_view(k.chunk) ? 0 : 1);', 'return 2 * first;'), ('dug rock looks like the masonry, as in 3.6.0', 'libs/L8_runtime/src/infinite_world_meshing.cpp', 'if (std::abs(accel.eval_mm_d(g_mm)) <= kSkinMm) return ms;', 'if (std::abs(accel.eval_mm_d(g_mm)) <= 1e9 * kSkinMm) return ms;')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
