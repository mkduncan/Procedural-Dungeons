#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('what always held a room rusts away', 'libs/L5_simulation/src/hydro_gas_fire.cpp', '    const std::int32_t lasts_mm = lasting_timber_mm(w, false);', '    const std::int32_t lasts_mm = 0;'), ('what always held a cave burns', 'libs/L5_simulation/src/hydro_gas_fire.cpp', '            const std::int32_t lasts_mm = lasting_timber_mm(w, true);', '            const std::int32_t lasts_mm = 0;'), ('the frames of a mine do not burn', 'libs/L5_simulation/src/hydro_gas_fire.cpp', '            const std::int32_t lasts_mm = lasting_timber_mm(w, true);', '            const std::int32_t lasts_mm = lasting_timber_mm(w, false);'), ('no timber rusts in new worlds', 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'sp.shoring_support_mm > lasts_mm && bolt_decay > 0', 'sp.shoring_support_mm > lasts_mm && lasts_mm == 0 && bolt_decay > 0')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
