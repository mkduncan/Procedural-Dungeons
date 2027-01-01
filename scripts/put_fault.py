#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('after loading, old receipts are taken', 'libs/L3_world/src/flux_ledger.cpp', 'before_.from_tick = latest_.from_tick = now_tick;', 'before_.from_tick = latest_.from_tick = now_tick * 0;'), ('the save lacks the receipts since the last step', 'libs/L4_persistence/src/container_v2.cpp', 'if (auto upgx = w.upgx_batch_for_save();', 'if (auto upgx = w.last_upgx_batch;'), ('the loaded world gives ids again', 'libs/L5_simulation/src/realization.cpp', '} while (w.flux_gate.knows(id));', '} while (false);')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
