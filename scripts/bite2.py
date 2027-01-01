"""Experiment for 3.6.0, never merged: where the player is just after going on from a save, with a creature beside them."""
import argparse, json, pathlib, sys, tempfile, time
sys.path.insert(0, str(pathlib.Path("scripts").resolve()))
import verify_packaged_expeditions as ve
import verify_packaged_quit_save as qs

p = argparse.ArgumentParser()
p.add_argument("--exe"); p.add_argument("--workdir"); p.add_argument("--out-dir"); p.add_argument("--first", type=int); p.add_argument("--count", type=int)
p.add_argument("--force-fast-start", action="store_true")
a = p.parse_args(); pathlib.Path(a.out_dir).mkdir(parents=True, exist_ok=True)


def nearest(game):
    try:
        rep = game.qa.send({"op": "creatures"})
        st = qs._pose_dict(rep)
        rows = [(round(qs._dist_3d_m({**st, **{k: r[k] for k in ("lx_mm", "ly_mm", "lz_mm")}}, st), 2), r["name"]) for r in rep.get("creatures", []) if r.get("active")]
        return min(rows) if rows else None
    except Exception as e:  # 3.5.0 may not know it
        return str(e)[:60]


SEEDS = [42, 108, 777, 2026, 99999, 7, 11, 23]
for i in range(a.first, a.first + a.count):
    seed, bitten = SEEDS[i % len(SEEDS)], i % 2 == 0
    try:
        with tempfile.TemporaryDirectory(prefix="bite_") as td:
            root = pathlib.Path(td)
            with ve.Game(a, root, f"{i}_a", ["--seed", str(seed)]) as g:
                prev, last, t0 = qs._pose_dict(g.status()), time.monotonic(), time.monotonic()
                while time.monotonic() - t0 < (75 if bitten else 6 + (i * 7) % 30):
                    g.keys.set_w(True); time.sleep(0.15)
                    pose = qs._pose_dict(g.status())
                    if bitten and pose["hp"] < 100: break
                    if time.monotonic() - last >= 0.75:
                        if qs._dist_3d_m(prev, pose) < 0.35: g.qa.send({"op": "look", "dyaw_mrad": 900, "dpitch_mrad": 0})
                        prev, last = pose, time.monotonic()
                time.sleep((i * 37 % 12) * 0.1)  # In the middle of the fight, the key still down in half of them
                if i % 4 < 2: g.keys.set_w(False)
                stopped = qs._pose_dict(g.qa.send({"op": "pause"})); near = nearest(g); g.keys.set_w(False); g.close_normally()
            with ve.Game(a, root, f"{i}_b", []) as g:
                g.press("enter"); pose = qs._pose_dict(g.wait_for_play())
                trace, placed = [pose], qs._placed_pose(g.log)
                for _ in range(12):
                    time.sleep(0.05); trace.append(qs._pose_dict(g.status()))
        f = lambda q: (round((q["tick"] - stopped["tick"]) / qs.TICKS_PER_SECOND, 2), round(qs._dist_3d_m(stopped, q), 3), q["hp"])
        t, d, hp = f(pose)
        put, late = qs._dist_3d_m(stopped, placed), (placed["tick"] - stopped["tick"]) / qs.TICKS_PER_SECOND
        ok = "GOOD" if qs._dist_after_loading_m(stopped, placed, pose) <= 0.5 else "MOVED"
        kind = ("PUT" if put <= 0.01 and placed["hp"] == stopped["hp"] else "WRONG") + ok + ("BITTEN" if hp < stopped["hp"] else "DEAD" if stopped["hp"] <= 0 else "")
        print(f"[BACK] {i} seed {seed} {kind}: put {put:.3f} m away, {late:.2f} s later, hp {stopped['hp']} -> {placed['hp']}; seen {d} m after {t} s, hp {hp}, nearest {near}; then {[f(q) for q in trace[1:]]}", flush=True)
    except Exception as e:
        print(f"[NONE] {i} seed {seed}: {type(e).__name__} {str(e)[:160]}", flush=True)
