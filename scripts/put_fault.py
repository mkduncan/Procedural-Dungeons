#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('rooms two floors away stay awake, as in 3.6.0', 'apps/islwe_game/play_core.cpp', 'sim_step_index, &w.Rcal);', 'sim_step_index);'), ('rooms two floors away keep the air of each cell', 'apps/islwe_game/play_core.cpp', 'std::llabs(c.y - cur_c.y) > 1 ? std::min(tier, world::RealizationTier::R3) : tier', 'tier'), ('the way down leaves rooms awake', 'apps/islwe_game/play_core.cpp', 'if (cheb(c, cur_c) > 2) return world::RealizationTier::R0;', '')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
