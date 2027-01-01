#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('the room of a burst stays', 'libs/L3_world/include/islwe/world/flux_ledger.hpp', "if (slots.size() > 4'096u && slots.size() > next * 16u) slots = {};", "if (slots.size() > 4'096u && slots.size() < next) slots = {};")]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
