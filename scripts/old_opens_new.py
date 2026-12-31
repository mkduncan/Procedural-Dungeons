#!/usr/bin/env python3
"""Experiment, never merged: 3.5.0 goes on from a save of 3.6.0, 3.6.0 goes on from that, and from a save of 3.5.0."""
import argparse, json, pathlib, shutil, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_packaged_quit_save as qs
import verify_packaged_startup_time as st
import verify_packaged_wounds_stay as ws
from verify_packaged_expeditions import Game


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--new", required=True)
    p.add_argument("--old", required=True)
    p.add_argument("--out-dir", required=True)
    p.add_argument("--seed", type=int, default=42)
    a = p.parse_args()
    pathlib.Path(a.out_dir).mkdir(parents=True, exist_ok=True)
    def args(folder: str) -> argparse.Namespace:
        return argparse.Namespace(exe=str(pathlib.Path(folder) / "bin" / "islwe_game"), workdir=folder, out_dir=a.out_dir,
                                  seed=a.seed, force_fast_start=True)
    failures = []
    def sizes(root: pathlib.Path) -> list:
        return sorted((str(f.relative_to(root)), f.stat().st_size) for f in root.rglob("*.islwe"))
    with tempfile.TemporaryDirectory() as td:
        root = pathlib.Path(td)
        report = {"struck": {}, "before": {}, "after": {}, "exit_codes": {}}
        with Game(args(a.new), root, "1_new", ["--seed", str(a.seed)]) as g:
            ws.wound_one(g, report)
            first = qs._pose_dict(g.status())
            print("new: wounded", report["before"], "pose", first, "exit", g.close_normally())
        print("saves", sizes(root))
        beast = int(report["before"]["id_lo"])
        for name, folder in (("2_old", a.old), ("3_new_again", a.new)):
            with Game(args(folder), root, name, ["--continue"]) as g:
                pose, seen = qs._pose_dict(g.status()), ws._find(g, beast)
                code = g.close_normally()
            print(name, "pose", pose, "creature", seen, "exit", code)
            far = qs._dist_3d_m(first, pose)
            if far > 1.0 or code != 0:
                failures.append(f"{name}: {far:.2f} m from where the player was, exit {code}")
            first = pose
            print("saves", sizes(root))
    with tempfile.TemporaryDirectory() as td:
        root = pathlib.Path(td)
        with Game(args(a.old), root, "4_old", ["--seed", str(a.seed)]) as g:
            g.keys.set_w(True)
            qs._wait_for_frames(g.qa, 60)
            g.keys.set_w(False)
            first = qs._pose_dict(g.status())
            code = g.close_normally()
        print("old: pose", first, "exit", code, "saves", sizes(root))
        with Game(args(a.new), root, "5_new", ["--continue"]) as g:
            pose = qs._pose_dict(g.status())
            code = g.close_normally()
        print("new from old: pose", pose, "exit", code, "saves", sizes(root))
        if qs._dist_3d_m(first, pose) > 1.0 or code != 0:
            failures.append(f"new from old: {qs._dist_3d_m(first, pose):.2f} m, exit {code}")
    # How much memory each of them takes, at the start and after the same walk
    for turn in range(2):
        for name, folder in (("old", a.old), ("new", a.new)):
            with tempfile.TemporaryDirectory() as td, Game(args(folder), pathlib.Path(td), f"mem_{name}_{turn}",
                                                           ["--seed", str(a.seed)]) as g:
                def memory() -> str:
                    lines = pathlib.Path(f"/proc/{g.proc.pid}/status").read_text().splitlines()
                    return " ".join(l.replace("	", " ") for l in lines if l.startswith(("VmHWM", "VmRSS")))
                g.wait_for_play()
                qs._wait_for_frames(g.qa, 120)
                start = memory()
                g.keys.set_w(True)
                qs._wait_for_frames(g.qa, 600, 150.0)
                g.keys.set_w(False)
                print("memory", name, "start:", start, "after a walk to", qs._pose_dict(g.status()), memory())
    # How long it takes to load a save of its own, after the same walk, each on its own copy, in turns
    with tempfile.TemporaryDirectory() as td:
        roots = {}
        for name, folder in (("old", a.old), ("new", a.new), ("new_from_old", a.new)):
            if name == "new_from_old":
                roots[name] = roots["old"]
                continue
            roots[name] = pathlib.Path(td) / name
            roots[name].mkdir()
            with Game(args(folder), roots[name], f"walk_{name}", ["--seed", str(a.seed)]) as g:
                g.wait_for_play()
                g.keys.set_w(True)
                qs._wait_for_frames(g.qa, 600, 150.0)
                g.keys.set_w(False)
                print("walked", name, qs._pose_dict(g.status()), "exit", g.close_normally(), sizes(roots[name]))
            newest = max(roots[name].rglob("*.islwe"), key=lambda f: f.stat().st_mtime)
            shutil.copy(newest, pathlib.Path(a.out_dir) / f"walk_{name}.islwe")
        times = {name: [] for name in roots}
        for turn in range(7):
            for name, folder in (("old", a.old), ("new", a.new), ("new_from_old", a.new)):
                root = pathlib.Path(td) / f"{name}_{turn}"
                shutil.copytree(roots[name], root)
                at = args(folder)
                at.force_fast_start = False
                with Game(at, root, f"load_{name}_{turn}", ["--continue"]) as g:
                    stages = st._extract_run_metrics(g.log, 0)["stages_ms"]
                    g.close_normally()
                times[name].append(stages["first_frame"])
                if turn == 0:
                    print("stages", name, stages)
        for name, ms in times.items():
            print("load", name, "median", sorted(ms)[len(ms) // 2], "ms of", ms)
    for f in failures:
        print("FAIL:", f)
    for log in sorted(pathlib.Path(a.out_dir).glob("std*_*.log")):
        text = log.read_text(errors="replace").strip()
        print("==", log.name, "\n", text[-1500:])
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
