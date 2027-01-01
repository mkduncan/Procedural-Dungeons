#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [("a room's own timber rusts away", 'libs/L5_simulation/src/hydro_gas_fire.cpp', '\n    const std::int32_t lasts_mm = lasting_timber_mm(w);', '\n    const std::int32_t lasts_mm = 0;'), ("a room's own timber burns", 'libs/L5_simulation/src/hydro_gas_fire.cpp', '\n            const std::int32_t lasts_mm = lasting_timber_mm(w);', '\n            const std::int32_t lasts_mm = 0;')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
