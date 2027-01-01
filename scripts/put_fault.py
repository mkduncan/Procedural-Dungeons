#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [("a room's own timber rusts away", 'libs/L5_simulation/src/hydro_gas_fire.cpp', '? structure::timber_of_room_mm(true) : 0;', '? 0 : 0;'), ('that of a mine rusts down to that of other rooms', 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'structure::timber_of_room_mm(true) : 0;', 'structure::timber_of_room_mm(false) : 0;'), ('no iron rusts in new worlds', 'libs/L5_simulation/src/hydro_gas_fire.cpp', 'sp.shoring_support_mm > own_timber_mm && bolt_decay > 0', 'sp.shoring_support_mm > own_timber_mm && own_timber_mm == 0 && bolt_decay > 0')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
