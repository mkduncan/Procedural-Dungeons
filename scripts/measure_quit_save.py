#!/usr/bin/env python3
"""Run verify_packaged_quit_save.py several times and print the player's health at both measurements (probe, never merged)."""

import argparse
import contextlib
import io
import json
import pathlib
import sys

sys.path.insert(0, "scripts")
import verify_packaged_quit_save as qs  # noqa: E402

plain_pose = qs._pose_dict
qs._pose_dict = lambda st: {
    **plain_pose(st),
    "hp": int(st["hp"]),
    "in_water": bool(st["in_water"]),
    "caption": str(st.get("last_caption", "")),
}

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--runs", type=int, default=10)
a = ap.parse_args()
for n in range(a.runs):
    out = pathlib.Path(f"/tmp/quit_save_{n}")
    args = argparse.Namespace(
        exe=a.exe, workdir=".", out_dir=str(out), seed=42, walk_seconds=8.0, min_walk_m=5.0, autosave_interval_s=600,
        max_pos_err_m=0.5, max_tick_diff_s=1.0, force_fast_start=True,
    )  # fmt: skip
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            rc = qs.run_live_check(args)
        r = json.loads((out / "quit_save_report.json").read_text(encoding="utf-8"))
        p, q = r["session1"]["pre_quit_pose"], r["session2"]["restored_pose"]
        print(
            f"RUN {n}: exit {rc} dist={r['comparison']['dist_err_m']} m in {r['comparison']['tick_diff_s']} s "
            f"hp {p.get('hp')} -> {q.get('hp')} water {p.get('in_water')} -> {q.get('in_water')} "
            f"at ({p.get('lx_mm')}, {p.get('ly_mm')}, {p.get('lz_mm')}) -> ({q.get('lx_mm')}, {q.get('ly_mm')}, {q.get('lz_mm')}) "
            f"captions {p.get('caption')!r} -> {q.get('caption')!r}",
            flush=True,
        )
    except Exception as exc:  # the runs go on
        print(f"RUN {n}: {type(exc).__name__}: {str(exc)[:300]}", flush=True)
