#!/usr/bin/env python3
"""Experiment, never merged: a world of 3.6.0 in both games in turns, a world of this build in 3.6.0, and the time to load."""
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
        with Game(args(a.old), root, "1_old", ["--seed", str(a.seed)]) as g:
            g.keys.set_w(True)
            qs._wait_for_frames(g.qa, 60)
            g.keys.set_w(False)
            first = qs._pose_dict(g.status())
            print("3.6.0 begins: pose", first, "exit", g.close_normally(), "saves", sizes(root), flush=True)
        for name, folder in (("2_new", a.new), ("3_old_again", a.old), ("4_new_again", a.new)):
            with Game(args(folder), root, name, ["--continue"]) as g:
                pose = qs._pose_dict(g.status())
                code = g.close_normally()
            print(name, "pose", pose, "exit", code, "saves", sizes(root), flush=True)
            # Whom a creature hits is thrown back.
            if (qs._dist_3d_m(first, pose) > 1.0 and pose["hp"] >= first["hp"]) or code != 0:
                failures.append(f"{name}: {qs._dist_3d_m(first, pose):.2f} m from where the player was, exit {code}")
            first = pose
    with tempfile.TemporaryDirectory() as td:
        root = pathlib.Path(td)
        with Game(args(a.new), root, "5_new", ["--seed", str(a.seed)]) as g:
            qs._wait_for_frames(g.qa, 30)
            print("this build begins: exit", g.close_normally(), "saves", sizes(root), flush=True)
        before = {f: f.read_bytes() for f in root.rglob("*.islwe")}
        try:
            with Game(args(a.old), root, "6_old_opens_new", ["--continue"]) as g:
                print("3.6.0 begins anew:", qs._pose_dict(g.status()), flush=True)
                g.close_normally()
        except BaseException as e:
            print("3.6.0 does not play a world of this build:", repr(e)[:600], flush=True)
        print("afterwards:", sizes(root), flush=True)
        for f, was in before.items():
            if not f.exists() or f.read_bytes() != was:
                failures.append(f"3.6.0 changed {f.name} of this build")
        with Game(args(a.new), root, "7_new_goes_on", ["--continue"]) as g:
            print("this build goes on:", qs._pose_dict(g.status()), "exit", g.close_normally(), sizes(root), flush=True)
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
