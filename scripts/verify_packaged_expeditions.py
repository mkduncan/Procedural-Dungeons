#!/usr/bin/env python3
"""Check on an unpacked package that expeditions keep their own saves and survive a crash.

Four sessions share one empty saves folder. Keys are real OS key events.
  1. A first expedition is played until its second autosave, at the default interval, and killed.
     The newest autosave is then damaged.
  2. "Continue" must skip it, name it, and come back from the other one, at most 60 seconds behind.
     The game is closed normally.
  3. A new expedition is started from the main menu, played for ten autosaves (as many as five
     minutes write at the default interval) and killed. The first expedition's files must not change.
  4. The first expedition is chosen from the main menu's list. It must come back where session 2 left it.
"""

from __future__ import annotations

import argparse
import copy
import hashlib
import json
import math
import os
import pathlib
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_quit_save as qs  # noqa: E402

MAX_BEHIND_S = 60.0
MAX_SAMPLE_DIST_M = 3.0
MAX_RETURN_DIST_M = 0.5
MAX_RETURN_DIFF_S = 1.0
NEW_EXPEDITION_AUTOSAVES = 10


class Game:
    """One running game."""

    def __init__(self, args: argparse.Namespace, data_root: pathlib.Path, name: str, flags: List[str]) -> None:
        out_dir = pathlib.Path(args.out_dir).resolve()
        self.log = out_dir / f"startup_{name}.log"
        self.log.unlink(missing_ok=True)
        env = os.environ.copy()
        for var in ("LOCALAPPDATA", "APPDATA") if sys.platform == "win32" else ("XDG_DATA_HOME",):
            env[var] = str(data_root)
        env.update({"ISLWE_VK_VALIDATION": "0", "ISLWE_NO_MESSAGEBOX": "1", "ISLWE_STARTUP_LOG": str(self.log)})
        port = qs._pick_free_port()
        cmd = [str(pathlib.Path(args.exe).resolve()), *flags, "--no-messagebox"]
        if args.force_fast_start:
            cmd.append("--force-fast-start")
        cmd += ["--input-listen", str(port), "--startup-log", str(self.log)]
        self.qa: Optional[qs._QaClient] = None
        self.keys = None
        with open(out_dir / f"stdout_{name}.log", "wb") as out, open(out_dir / f"stderr_{name}.log", "wb") as err:
            self.proc = subprocess.Popen(cmd, cwd=str(pathlib.Path(args.workdir).resolve()), env=env, stdout=out, stderr=err)
        try:
            playing = {"--seed", "--continue", "--world"} & set(flags)
            began = "first_frame" if playing else "main_menu"
            qs._wait_for_log_phase(self.log, self.proc, f"phase={began} status=ok", timeout_s=90.0)
            self.keys = qs._Win32KeySender(self.proc.pid) if sys.platform == "win32" else qs._XcbKeySender()
            self.qa = qs._QaClient(port)
            qs._wait_for_frames(self.qa, 3)
        except BaseException:
            self.stop()
            raise

    def __enter__(self) -> "Game":
        return self

    def __exit__(self, *_exc: object) -> None:
        self.stop()

    def status(self) -> Dict[str, object]:
        assert self.qa is not None
        return self.qa.send({"op": "status"})

    def press(self, *names: str) -> None:
        """Press keys one after another; the menu handles one press per frame."""
        assert self.qa is not None and self.keys is not None
        for name in names:
            frame = int(self.status()["frame"])
            tapped = self.keys.tap_digit(int(name[-1])) if name.startswith("digit_") else getattr(self.keys, f"tap_{name}")()
            if not tapped:
                raise RuntimeError(f"could not send the {name} key")
            qs._wait_for_frames(self.qa, frame + 3)

    def begin(self, name: str) -> None:
        """Press the key that leaves the main menu: the world is made then, and no frame comes until it is there."""
        assert self.keys is not None
        if not getattr(self.keys, f"tap_{name}")():
            raise RuntimeError(f"could not send the {name} key")

    def wait_for_play(self) -> Dict[str, object]:
        """Wait until the menu is closed and two more frames were shown."""
        qs._wait_for_log_phase(self.log, self.proc, "phase=first_frame status=ok", timeout_s=90.0)
        deadline = time.monotonic() + 30.0
        while time.monotonic() < deadline:
            st = self.status()
            if not st.get("menu_open"):
                assert self.qa is not None
                return qs._wait_for_frames(self.qa, int(st["frame"]) + 2)
            time.sleep(0.1)
        raise RuntimeError("the main menu did not close")

    def walk_until_saved(self, count: int, timeout_s: float) -> List[Dict[str, int]]:
        """Walk, turning at obstacles, until `count` autosaves are written. Returns where the player was."""
        assert self.qa is not None and self.keys is not None
        samples: List[Dict[str, int]] = []
        deadline = time.monotonic() + timeout_s
        prev, last_check = qs._pose_dict(self.status()), time.monotonic()
        while time.monotonic() < deadline:
            self.keys.set_w(True)
            time.sleep(0.2)
            st = self.status()
            pose = qs._pose_dict(st)
            samples.append(pose)
            if int(st.get("autosave_count", 0)) >= count:
                return samples
            if time.monotonic() - last_check >= 0.75:
                if qs._dist_3d_m(prev, pose) < 0.35:
                    self.qa.send({"op": "look", "dyaw_mrad": 900, "dpitch_mrad": 0})
                prev, last_check = pose, time.monotonic()
        raise RuntimeError(f"fewer than {count} autosaves after {timeout_s:.0f} s")

    def kill(self) -> None:
        self.proc.kill()
        self.proc.wait(timeout=10.0)

    def close_normally(self) -> int:
        return qs._close_gracefully(self.proc, self.keys if sys.platform == "win32" else None)

    def stop(self) -> None:
        if self.qa is not None:
            self.qa.close()
        if self.proc.poll() is None:
            self.kill()
        if self.keys is not None and hasattr(self.keys, "close"):
            self.keys.close()


def _hashes(folder: pathlib.Path) -> Dict[str, str]:
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.iterdir()) if p.is_file()}


def _nearest_sample_m(samples: List[Dict[str, int]], pose: Dict[str, int]) -> float:
    """Distance to where the player was within a second of the restored moment."""
    near = [s for s in samples if abs(s["tick"] - pose["tick"]) <= qs.TICKS_PER_SECOND]
    return min((qs._dist_3d_m(s, pose) for s in near), default=math.inf)


def evaluate(report: Dict[str, Dict[str, object]]) -> List[str]:
    errors: List[str] = []

    def need(ok: bool, text: str) -> None:
        if not ok:
            errors.append(text)

    crash = report["crash"]
    msg = str(crash["message"])
    need(crash["saves_before_kill"] == ["autosave_0.islwe", "autosave_1.islwe"], f"saves: {crash['saves_before_kill']}")
    need(str(crash["damaged"]) in msg and "Skipped corrupt save" in msg, f"the damaged save is not named: {msg!r}")
    need(f"continued from {crash['expected']} (Expedition 1)" in msg, f"not continued from {crash['expected']}: {msg!r}")
    need(0.0 <= float(crash["behind_s"]) <= MAX_BEHIND_S, f"{crash['behind_s']} s behind")
    need(float(crash["nearest_sample_m"]) <= MAX_SAMPLE_DIST_M, f"{crash['nearest_sample_m']} m from the walked path")
    need(crash["exit_code"] == 0, f"exit code {crash['exit_code']}")

    new = report["new_expedition"]
    need(int(new["autosaves"]) >= NEW_EXPEDITION_AUTOSAVES, f"only {new['autosaves']} autosaves")
    need(new["saves"] == [f"autosave_{i}.islwe" for i in range(3)], f"the new expedition's saves: {new['saves']}")
    need(bool(new["first_before"]) and new["first_before"] == new["first_after"], "the first expedition's files changed")

    back = report["return"]
    need("(Expedition 1)" in str(back["message"]), f"not back in the first expedition: {back['message']!r}")
    need(int(back["listed"]) == 2, f"{back['listed']} expeditions listed")
    need(float(back["dist_m"]) <= MAX_RETURN_DIST_M, f"{back['dist_m']} m from where the player stopped")
    need(abs(float(back["diff_s"])) <= MAX_RETURN_DIFF_S, f"{back['diff_s']} s from when the player stopped")
    return errors


def run_self_test() -> int:
    good: Dict[str, Dict[str, object]] = {
        "crash": {
            "saves_before_kill": ["autosave_0.islwe", "autosave_1.islwe"],
            "damaged": "autosave_1.islwe",
            "expected": "autosave_0.islwe",
            "message": "[CONTINUE] Skipped corrupt save autosave_1.islwe; continued from autosave_0.islwe (Expedition 1)",
            "behind_s": 31.0,
            "nearest_sample_m": 0.4,
            "exit_code": 0,
        },
        "new_expedition": {
            "autosaves": 10,
            "saves": ["autosave_0.islwe", "autosave_1.islwe", "autosave_2.islwe"],
            "first_before": {"autosave_0.islwe": "aa"},
            "first_after": {"autosave_0.islwe": "aa"},
        },
        "return": {
            "message": "[CONTINUE] Continued from autosave_2.islwe (Expedition 1)",
            "listed": 2,
            "dist_m": 0.1,
            "diff_s": 0.1,
        },
    }
    assert evaluate(good) == [], evaluate(good)
    for part, key, value in (
        ("crash", "saves_before_kill", ["autosave_0.islwe"]),
        ("crash", "message", "[CONTINUE] Skipped corrupt save autosave_1.islwe; continued from autosave_0.islwe"),
        ("crash", "expected", "autosave_2.islwe"),
        ("crash", "behind_s", 60.5),
        ("crash", "nearest_sample_m", math.inf),
        ("crash", "exit_code", 1),
        ("new_expedition", "autosaves", 9),
        ("new_expedition", "saves", ["autosave_0.islwe"]),
        ("new_expedition", "first_after", {"autosave_0.islwe": "bb"}),
        ("return", "message", "[CONTINUE] Continued from autosave_2.islwe (Expedition 2)"),
        ("return", "listed", 1),
        ("return", "dist_m", 0.6),
        ("return", "diff_s", -1.5),
    ):
        bad = copy.deepcopy(good)
        bad[part][key] = value
        assert len(evaluate(bad)) == 1, (part, key, evaluate(bad))
    pose = {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 1000, "ly_mm": 0, "lz_mm": 0, "tick": 600000}
    assert _nearest_sample_m([{**pose, "lx_mm": 3000}, {**pose, "tick": 0}], pose) == 2.0
    assert _nearest_sample_m([{**pose, "tick": 0}], pose) == math.inf
    print("OK: verify_packaged_expeditions.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report: Dict[str, Dict[str, object]] = {}
    with tempfile.TemporaryDirectory(prefix="islwe_expeditions_") as td:
        data_root = pathlib.Path(td)

        with Game(args, data_root, "1_first", ["--seed", str(args.seed)]) as game:
            samples = game.walk_until_saved(2, timeout_s=300.0)
            game.kill()
        first = next(data_root.rglob("expedition_0001"))
        saves = sorted((p for p in first.glob("*.islwe")), key=lambda p: p.stat().st_mtime_ns)
        damaged, expected = saves[-1], saves[-2] if len(saves) > 1 else saves[-1]
        stamp = damaged.stat()
        damaged.write_bytes(b"damaged on purpose " * 16)
        os.utime(damaged, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))

        with Game(args, data_root, "2_continue", []) as game:
            game.begin("enter")
            st = game.wait_for_play()
            pose = qs._pose_dict(st)
            report["crash"] = {
                "saves_before_kill": sorted(p.name for p in saves),
                "damaged": damaged.name,
                "expected": expected.name,
                "message": st.get("continue_message", ""),
                "behind_s": round((samples[-1]["tick"] - pose["tick"]) / qs.TICKS_PER_SECOND, 2),
                "nearest_sample_m": round(
                    max(_nearest_sample_m(samples, p) for p in qs._places_to_judge(qs._placed_pose(game.log), pose)), 3
                ),
            }
            assert game.qa is not None
            stopped = qs._pose_dict(qs._wait_until_still(game.qa))
            report["crash"]["exit_code"] = game.close_normally()
        before = _hashes(first)

        with Game(args, data_root, "3_new", ["--autosave-interval-s", "5"]) as game:
            game.press("down", "enter")  # The page with the seed
            game.begin("enter")
            game.wait_for_play()
            game.walk_until_saved(NEW_EXPEDITION_AUTOSAVES, timeout_s=300.0)
            autosaves = int(game.status()["autosave_count"])
            game.kill()
        report["new_expedition"] = {
            "autosaves": autosaves,
            "saves": sorted(p.name for p in (first.parent / "expedition_0002").glob("*.islwe")),
            "first_before": before,
            "first_after": _hashes(first),
        }

        with Game(args, data_root, "4_return", []) as game:
            game.press("down", "down", "enter", "down")
            game.begin("enter")
            st = game.wait_for_play()
            pose = qs._pose_dict(st)
            log = game.log.read_text(encoding="utf-8", errors="replace")
            report["return"] = {
                "message": st.get("continue_message", ""),
                "listed": log.partition("phase=main_menu")[2].partition("expeditions=")[2].split()[0],
                "dist_m": round(qs._dist_after_loading_m(stopped, qs._placed_pose(game.log), pose), 3),
                "stopped": stopped,
                "placed": qs._placed_pose(game.log),
                "seen": pose,
                "diff_s": round((pose["tick"] - stopped["tick"]) / qs.TICKS_PER_SECOND, 2),
            }

    errors = evaluate(report)
    text = json.dumps({**report, "errors": errors}, indent=2)
    (out_dir / "expeditions_report.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if not errors:
        print("OK: expeditions keep their own saves and survive a crash.")
    return 1 if errors else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Check expedition saves on an unpacked package.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", default="")
    parser.add_argument("--workdir", default="")
    parser.add_argument("--out-dir", default="")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--force-fast-start", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    if not args.exe or not args.workdir or not args.out_dir:
        parser.error("--exe, --workdir and --out-dir are required unless --self-test is set")
    return run_live_check(args)


if __name__ == "__main__":
    raise SystemExit(main())
