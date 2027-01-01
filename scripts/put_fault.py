#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [("a room's own timber rusts away", 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'sp.shoring_support_mm = std::max(lasts_mm, sp.shoring_support_mm - bolt_decay);', 'sp.shoring_support_mm = std::max(0, sp.shoring_support_mm - bolt_decay);'), ("a room's own timber burns", 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'if (sp.chunk == ch.chunk && !sp.collapsed && sp.shoring_support_mm > lasts_mm) {\n                    sp.shoring_support_mm = std::max(lasts_mm,', 'if (sp.chunk == ch.chunk && !sp.collapsed && sp.shoring_support_mm > 0) {\n                    sp.shoring_support_mm = std::max(0,'), ('no timber rusts in new worlds', 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'sp.shoring_support_mm > lasts_mm && bolt_decay > 0', 'sp.shoring_support_mm > lasts_mm && lasts_mm == 0 && bolt_decay > 0'), ('no timber burns in new worlds', 'libs/L5_simulation/src/hydro_gas_fire.cpp', '!sp.collapsed && sp.shoring_support_mm > lasts_mm) {', '!sp.collapsed && lasts_mm == 0 && sp.shoring_support_mm > lasts_mm) {')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
