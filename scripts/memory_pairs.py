#!/usr/bin/env python3
"""Experiment, never merged: the memory of 3.6.0 and of this build, after the start and after the same walk, in turns."""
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
pathlib.Path(a.out_dir).mkdir(parents=True, exist_ok=True)
rows = {}
for turn in range(a.turns):
    seed = (42, 7, 108)[turn % 3]
    for name, folder in (("old", a.old), ("new", a.new))[:: 1 if turn % 2 == 0 else -1]:
        args = argparse.Namespace(exe=str(pathlib.Path(folder) / "bin" / "islwe_game"), workdir=folder,
                                  out_dir=a.out_dir, seed=seed, force_fast_start=True)
        with tempfile.TemporaryDirectory() as td, Game(args, pathlib.Path(td), f"mem_{name}_{turn}", ["--seed", str(seed)]) as g:
            def memory(what: str) -> int:
                for l in pathlib.Path(f"/proc/{g.proc.pid}/status").read_text().splitlines():
                    if l.startswith(what):
                        return int(l.split()[1]) // 1024
                raise RuntimeError(what)
            g.wait_for_play()
            qs._wait_for_frames(g.qa, 120)
            m = [memory("VmRSS")]
            g.keys.set_w(True)
            for frame in (320, 520, 720):
                qs._wait_for_frames(g.qa, frame, 120.0)
                m.append(memory("VmRSS"))
            g.keys.set_w(False)
            m.append(memory("VmHWM"))
            pose = qs._pose_dict(g.status())
            code = g.close_normally()
            size = max(f.stat().st_size for f in pathlib.Path(td).rglob("*.islwe"))
        rows.setdefault(name, []).append([*m, size])
        print("MEM", name, "seed", seed, "start", m[0], "walk", m[1:4], "peak", m[4], "MB, save", size, "bytes, exit", code,
              "at", pose, flush=True)
for name, r in rows.items():
    med = [sorted(c)[len(c) // 2] for c in zip(*r)]
    print("MEDIAN", name, "start", med[0], "walk", med[1:4], "peak", med[4], "MB, save", med[5], "bytes")
