#!/usr/bin/env python3
"""Walk as verify_packaged_quit_save.py does, and print every loss of health on the way (probe, never merged)."""

import argparse
import contextlib
import io
import json
import pathlib
import sys

sys.path.insert(0, "scripts")
import verify_packaged_quit_save as qs  # noqa: E402

plain_pose = qs._pose_dict
trace = []


def pose(st):
    p = plain_pose(st)
    trace.append((p["tick"] / 120000.0, p["lx_mm"], p["ly_mm"], p["lz_mm"], int(st["hp"]), bool(st["in_water"])))
    return {**p, "hp": int(st["hp"])}


qs._pose_dict = pose
ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--runs", type=int, default=5)
a = ap.parse_args()
for walk in (8.0, 16.0):
    for n in range(a.runs):
        trace.clear()
        out = pathlib.Path(f"/tmp/quit_save_{walk:.0f}_{n}")
        args = argparse.Namespace(
            exe=a.exe, workdir=".", out_dir=str(out), seed=42, walk_seconds=walk, min_walk_m=5.0,
            autosave_interval_s=600, max_pos_err_m=0.5, max_tick_diff_s=1.0, force_fast_start=True,
        )  # fmt: skip
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                rc = qs.run_live_check(args)
            r = json.loads((out / "quit_save_report.json").read_text(encoding="utf-8"))
            p, q = r["session1"]["pre_quit_pose"], r["session2"]["restored_pose"]
            hits = [
                f"{t[0]:.2f}s ({t[1]},{t[2]},{t[3]}) {s[4]}->{t[4]}" for s, t in zip(trace, trace[1:]) if t[4] < s[4]
            ]
            print(
                f"RUN walk={walk:.0f} {n}: exit {rc} dist={r['comparison']['dist_err_m']} hp {p['hp']} -> {q['hp']} "
                f"stopped {p['tick'] / 120000.0:.2f}s hits: {'; '.join(hits)}",
                flush=True,
            )
            if n == 0:
                print("RUN PATH " + " ".join(f"{t[0]:.1f}:{t[1]},{t[3]}:{t[4]}{'w' if t[5] else ''}" for t in trace), flush=True)
        except Exception as exc:  # the runs go on
            print(f"RUN walk={walk:.0f} {n}: {type(exc).__name__}: {str(exc)[:300]}", flush=True)
