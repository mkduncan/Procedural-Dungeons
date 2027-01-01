#!/usr/bin/env python3
"""Experiment, never merged: put_fault.py <number>: puts one fault in, or prints how many there are."""
import sys
FAULTS = [('old receipts are taken', 'libs/L3_world/src/flux_ledger.cpp', 'if (r.tick < before_.from_tick) {', 'if (r.tick < before_.from_tick && false) {'), ('ids of the second before are not looked up', 'libs/L3_world/src/flux_ledger.cpp', 'latest_.ids.contains(r.transaction_id) || before_.ids.contains(r.transaction_id)', 'latest_.ids.contains(r.transaction_id)'), ('nothing is forgotten', 'libs/L3_world/src/flux_ledger.cpp', 'tick - latest_.from_tick >= kReceiptKnownTicks', "tick - latest_.from_tick >= 1'000'000'000'000"), ('after loading, old receipts are taken', 'libs/L3_world/src/flux_ledger.cpp', '    before_.from_tick = latest_.from_tick = now_tick;\n', ''), ('the save lacks the receipts since the last step', 'libs/L4_persistence/src/container_v2.cpp', 'if (auto upgx = w.upgx_batch_for_save();', 'if (auto upgx = w.last_upgx_batch;'), ('the loaded world gives ids again', 'libs/L4_persistence/src/container_v2.cpp', '1u + static_cast<std::uint64_t>(since_last_step)', '1u'), ('a world saved before its first step has gas at once', 'libs/L4_persistence/src/container_v2.cpp', 'if (only_levels) w_res', 'if (only_levels && false) w_res')]
if len(sys.argv) < 2:
    print(len(FAULTS)); sys.exit()
name, path, old, new = FAULTS[int(sys.argv[1])]
s = open(path, encoding="utf-8").read()
assert s.count(old) == 1, (name, s.count(old))
open(path, "w", encoding="utf-8").write(s.replace(old, new)); print("FAULT", name)
