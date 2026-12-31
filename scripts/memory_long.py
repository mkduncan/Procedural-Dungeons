#!/usr/bin/env python3
"""Experiment, never merged: the memory of 3.5.0 and of this build, each minute, while the player stands still."""
import argparse, pathlib, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_packaged_quit_save as qs
from verify_packaged_expeditions import Game

p = argparse.ArgumentParser()
p.add_argument("--new", required=True)
p.add_argument("--old", required=True)
p.add_argument("--out-dir", required=True)
p.add_argument("--turns", type=int, default=7)
a = p.parse_args()
import json, threading, time
pathlib.Path(a.out_dir).mkdir(parents=True, exist_ok=True)
def one(name, folder):
    args = argparse.Namespace(exe=str(pathlib.Path(folder) / "bin" / "islwe_game"), workdir=folder,
                              out_dir=a.out_dir, seed=42, force_fast_start=True)
    with tempfile.TemporaryDirectory() as td, Game(args, pathlib.Path(td), f"long_{name}", ["--seed", "42"]) as g:
        g.wait_for_play()
        qs._wait_for_frames(g.qa, 120)
        begin = time.monotonic()
        for minute in range(0, 11):
            while time.monotonic() < begin + 60 * minute:
                time.sleep(1.0)
            rss = [int(l.split()[1]) // 1024 for l in pathlib.Path(f"/proc/{g.proc.pid}/status").read_text().splitlines() if l.startswith("VmRSS")][0]
            st = g.status()
            if minute == 0: print("STATUS", name, json.dumps(st)[:1500], flush=True)
            print("LONG", name, "minute", minute, "RSS", rss, "MB,", {k: v for k, v in st.items() if "tick" in k or "step" in k or "frame" in k}, flush=True)
        print("END", name, g.close_normally(), flush=True)
ts = [threading.Thread(target=one, args=x) for x in (("old", a.old), ("new", a.new))]
[t.start() for t in ts]; [t.join() for t in ts]
