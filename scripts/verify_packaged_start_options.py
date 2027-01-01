#!/usr/bin/env python3
"""Check on an unpacked package what the main menu, the start options and a world file do for a player.

Six sessions share one data folder with the settings of a player who has played before. Keys are real OS key events,
except F7 and F8, which go to the game's own key handling ("press_key").
  1. Options for one start (--tier, --ui-scale, --locale, --flicker-cap, --toggle-crouch) apply. The frame time display
     is on F8 for this player: F7 does nothing, F8 shows it, and that saves the settings. They still hold the player's
     own values, not the options.
  2. Esc in the main menu goes to "Leave" and leaves nothing behind. "New Expedition" shows a seed first; only "Begin"
     on that page starts one.
  3. A world is created with --world, and the player walks and quits. No expedition folder appears.
  4. The same world file goes on where the player stopped, still without an expedition folder.
  5. The world file is played until an autosave makes a folder, and that folder is taken away. On quitting, the
     player is told that the world file holds the game and the expedition does not.
  6. A world from before 3.0 is opened, and the converted copy next to it is damaged. The world is converted again;
     the damaged copy is kept under another name, which the console and the startup log tell.
"""

from __future__ import annotations

import argparse
import copy
import json
import pathlib
import shutil
import sys
import tempfile
import time
from typing import Dict, List

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_quit_save as qs  # noqa: E402
from verify_packaged_expeditions import Game  # noqa: E402

OWN_SETTINGS: Dict[str, object] = {
    "schema_version": 2,
    "quality_tier": "Medium",
    "quality_tier_explicit": True,
    "ui_scale_q8": 320,
    "locale": "ar",
    "flicker_cap_u16": 1000,
    "controls_hint_seen": True,
    "first_session_guide_step": 3,
    "show_frame_times": False,
    "bindings": {"key_frame_times": 0x77, "toggle_crouch": False},
}
START_OPTIONS = ["--tier", "low", "--ui-scale", "1.5", "--locale", "en-XA", "--flicker-cap", "4", "--toggle-crouch"]
OLD_WORLD = SCRIPT_DIR.parent / "tests" / "fixtures" / "v233_genesis_seed42.islwe"
DAMAGED_COPY = b"not a world any more" * 100
MIN_WALK_M = 1.0
MAX_RETURN_DIST_M = 0.5


def _user_dir(data_root: pathlib.Path) -> pathlib.Path:
    return data_root / ("ProceduralDungeons" if sys.platform == "win32" else "procedural-dungeons")


def _expeditions(data_root: pathlib.Path) -> List[str]:
    return sorted(p.name for p in (_user_dir(data_root) / "saves").glob("expedition_*"))


def _start_screen(game: Game) -> Dict[str, object]:
    st = game.status()
    return {"menu_open": st.get("menu_open"), "start_screen": st.get("main_menu"), "page": st.get("menu_page")}


def _press_function_key(game: Game, key: str) -> object:
    """Press the key and tell whether the frame times show a few frames later."""
    assert game.qa is not None
    frame = int(game.status()["frame"])
    if not game.qa.send({"op": "press_key", "key": key}).get("ok"):
        raise RuntimeError(f"the game did not take {key}")
    return qs._wait_for_frames(game.qa, frame + 3).get("frame_times_visible")


def _walk(game: Game, timeout_s: float = 60.0) -> None:
    """Walk, turning at obstacles, until the player is MIN_WALK_M from where he started."""
    assert game.qa is not None and game.keys is not None
    start = prev = qs._pose_dict(game.status())
    deadline = time.monotonic() + timeout_s
    try:
        while time.monotonic() < deadline:
            game.keys.set_w(True)
            time.sleep(0.75)
            pose = qs._pose_dict(game.status())
            if qs._dist_3d_m(start, pose) >= MIN_WALK_M:
                return
            if qs._dist_3d_m(prev, pose) < 0.35:
                game.qa.send({"op": "look", "dyaw_mrad": 900, "dpitch_mrad": 0})
            prev = pose
    finally:
        game.keys.set_w(False)
    raise RuntimeError(f"the player did not get {MIN_WALK_M} m away in {timeout_s:.0f} s")


def _replace_by_file(folder: pathlib.Path) -> None:
    """Put a file in the place of a folder, so that nothing can be saved there. An autosave may just be writing."""
    deadline = time.monotonic() + 30.0
    while True:
        try:
            shutil.rmtree(folder)
            folder.write_bytes(b"")
            return
        except OSError:
            if time.monotonic() > deadline:
                raise
            time.sleep(0.1)


def evaluate(report: Dict[str, Dict[str, object]]) -> List[str]:
    errors: List[str] = []

    def need(name: str, **want: object) -> None:
        for key, value in want.items():
            if report[name].get(key) != value:
                errors.append(f"{name}: {key} is {report[name].get(key)!r}, not {value!r}")

    need("options", low_tier=True, frame_times_after_f7=False, frame_times_after_f8=True)
    own = {k: v for k, v in OWN_SETTINGS.items() if k != "bindings"}
    need("saved_settings", **{**own, "show_frame_times": True, "key_frame_times": 0x77, "toggle_crouch": False})
    for name, page in (("before", 0), ("after_esc", 0), ("new", 4), ("after_back", 0)):
        need(f"start_screen_{name}", menu_open=True, start_screen=True, page=page)
    need("expeditions", after_question=["expedition_0001"], after_start=["expedition_0001", "expedition_0002"],
         after_new_world=["expedition_0001", "expedition_0002"], after_world_again=["expedition_0001", "expedition_0002"])
    if float(report["world_file"]["dist_m"]) > MAX_RETURN_DIST_M:
        errors.append(f"world_file: {report['world_file']['dist_m']} m from where the player stopped")
    # In game ticks. The save on quitting is made after the player stopped, so being behind means lost play. The world
    # goes on until the first answer, longer on a slow computer, but not longer than the game has run.
    ahead_s, ran_s = float(report["world_file"]["ahead_s"]), float(report["world_file"]["ran_s"])
    if ahead_s < 0.0:
        errors.append(f"world_file: {-ahead_s} s of play are lost")
    if ahead_s > ran_s:
        errors.append(f"world_file: {ahead_s} s after the player stopped, but the game ran for {ran_s} s")
    need("lost_folder", told=True, world_file_written=True)
    need("old_world", converted=True, damaged_copy_kept=True, told=True, logged=True)
    need("exit_codes", options=0, start_screen=0, new_world=0, world_again=0, lost_folder=0, old_world=0)
    return errors


def run_self_test() -> int:
    asked = {"menu_open": True, "start_screen": True, "page": 0}
    both = ["expedition_0001", "expedition_0002"]
    good: Dict[str, Dict[str, object]] = {
        "options": {"low_tier": True, "frame_times_after_f7": False, "frame_times_after_f8": True},
        "saved_settings": {**OWN_SETTINGS, "show_frame_times": True, "key_frame_times": 0x77, "toggle_crouch": False},
        "start_screen_before": dict(asked),
        "start_screen_after_esc": dict(asked),
        "start_screen_new": {**asked, "page": 4},
        "start_screen_after_back": dict(asked),
        "expeditions": {"after_question": both[:1], "after_start": both, "after_new_world": both, "after_world_again": both},
        "world_file": {"dist_m": 0.1, "ahead_s": 1.1, "ran_s": 9.0},
        "lost_folder": {"told": True, "world_file_written": True},
        "old_world": {"converted": True, "damaged_copy_kept": True, "told": True, "logged": True},
        "exit_codes": {
            "options": 0, "start_screen": 0, "new_world": 0, "world_again": 0, "lost_folder": 0, "old_world": 0,
        },
    }
    assert evaluate(good) == [], evaluate(good)
    for part, key, value in (
        ("options", "low_tier", False),
        ("options", "frame_times_after_f7", True),
        ("options", "frame_times_after_f8", False),
        ("saved_settings", "quality_tier", "Low"),
        ("saved_settings", "ui_scale_q8", 384),
        ("saved_settings", "locale", "en-XA"),
        ("saved_settings", "flicker_cap_u16", 2621),
        ("saved_settings", "toggle_crouch", True),
        ("saved_settings", "key_frame_times", 0x76),
        ("start_screen_after_esc", "menu_open", False),
        ("start_screen_new", "page", 0),
        ("start_screen_after_back", "start_screen", False),
        ("expeditions", "after_question", both),
        ("expeditions", "after_new_world", [*both, "expedition_0003"]),
        ("expeditions", "after_world_again", [*both, "expedition_0003"]),
        ("world_file", "dist_m", 0.6),
        ("world_file", "ahead_s", -0.05),
        ("world_file", "ahead_s", 9.1),
        ("lost_folder", "told", False),
        ("lost_folder", "world_file_written", False),
        ("old_world", "converted", False),
        ("old_world", "damaged_copy_kept", False),
        ("old_world", "told", False),
        ("old_world", "logged", False),
        ("exit_codes", "new_world", 1),
    ):
        bad = copy.deepcopy(good)
        bad[part][key] = value
        assert len(evaluate(bad)) == 1, (part, key, evaluate(bad))
    print("OK: verify_packaged_start_options.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report: Dict[str, Dict[str, object]] = {"expeditions": {}, "exit_codes": {}}
    folders, exits = report["expeditions"], report["exit_codes"]
    with tempfile.TemporaryDirectory(prefix="islwe_start_options_") as td:
        data_root = pathlib.Path(td)
        settings = _user_dir(data_root) / "settings.json"
        settings.parent.mkdir(parents=True)
        settings.write_text(json.dumps(OWN_SETTINGS), encoding="utf-8")

        with Game(args, data_root, "1_options", ["--seed", str(args.seed), *START_OPTIONS]) as game:
            log = game.log.read_text(encoding="utf-8", errors="replace")
            report["options"] = {
                "low_tier": "tier=low source=cli" in log,
                "frame_times_after_f7": _press_function_key(game, "F7"),
                "frame_times_after_f8": _press_function_key(game, "F8"),
            }
            exits["options"] = game.close_normally()
        saved = json.loads(settings.read_text(encoding="utf-8"))
        report["saved_settings"] = {
            **{k: saved.get(k) for k in OWN_SETTINGS if k != "bindings"},
            **{k: saved["bindings"].get(k) for k in ("key_frame_times", "toggle_crouch")},
        }

        with Game(args, data_root, "2_start_screen", ["--tier", "low"]) as game:
            report["start_screen_before"] = _start_screen(game)
            game.press("escape")
            report["start_screen_after_esc"] = _start_screen(game)
            game.press("down", "down", "enter")  # From "Leave" over "Continue" to "New Expedition"
            report["start_screen_new"] = _start_screen(game)
            game.press("escape")
            report["start_screen_after_back"] = _start_screen(game)
            folders["after_question"] = _expeditions(data_root)
            game.press("down", "enter")
            game.begin("enter")
            game.wait_for_play()
            exits["start_screen"] = game.close_normally()
        folders["after_start"] = _expeditions(data_root)

        world = ["--world", str(data_root / "world.islwe"), "--tier", "low", "--autosave-interval-s", "600"]
        with Game(args, data_root, "3_new_world", [*world, "--new", "--seed", str(args.seed)]) as game:
            _walk(game)
            assert game.qa is not None
            stopped = qs._pose_dict(qs._wait_until_still(game.qa))
            exits["new_world"] = game.close_normally()
        folders["after_new_world"] = _expeditions(data_root)

        started = time.monotonic()
        with Game(args, data_root, "4_world_again", world) as game:
            pose = qs._pose_dict(game.wait_for_play())
            report["world_file"] = {
                "dist_m": round(qs._dist_after_loading_m(stopped, qs._placed_pose(game.log), pose), 3),
                "ahead_s": round((pose["tick"] - stopped["tick"]) / qs.TICKS_PER_SECOND, 2),
                "ran_s": round(time.monotonic() - started, 2),
            }
            exits["world_again"] = game.close_normally()
        folders["after_world_again"] = _expeditions(data_root)

        world[-1] = "5"
        with Game(args, data_root, "5_lost_folder", world) as game:
            game.wait_for_play()
            game.walk_until_saved(1, timeout_s=60.0)
            _replace_by_file(_user_dir(data_root) / "saves" / _expeditions(data_root)[-1])
            before = (data_root / "world.islwe").stat().st_mtime_ns
            exits["lost_folder"] = game.close_normally()
        told = (out_dir / "stderr_5_lost_folder.log").read_text(encoding="utf-8", errors="replace")
        report["lost_folder"] = {
            "told": "saved in the world file" in told and "could not be updated" in told,
            "world_file_written": (data_root / "world.islwe").stat().st_mtime_ns > before,
        }

        shutil.copyfile(OLD_WORLD, data_root / "old.islwe")
        converted, kept = data_root / "old.v3.islwe", data_root / "old.v3.old-1.islwe"
        converted.write_bytes(DAMAGED_COPY)
        with Game(args, data_root, "6_old_world", ["--world", str(data_root / "old.islwe"), "--tier", "low"]) as game:
            game.wait_for_play()
            log = game.log.read_text(encoding="utf-8", errors="replace")
            exits["old_world"] = game.close_normally()
        told = (out_dir / "stderr_6_old_world.log").read_text(encoding="utf-8", errors="replace")
        report["old_world"] = {
            "converted": converted.is_file() and converted.read_bytes() != DAMAGED_COPY,
            "damaged_copy_kept": kept.is_file() and kept.read_bytes() == DAMAGED_COPY,
            "told": kept.name in told,
            "logged": any("phase=world_convert" in line and kept.name in line for line in log.splitlines()),
        }

    errors = evaluate(report)
    text = json.dumps({**report, "errors": errors}, indent=2)
    (out_dir / "start_options_report.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if not errors:
        print("OK: Esc asks, options last for one start, the frame time key can be changed, a world file is enough, "
              "and a converted copy is never replaced.")
    return 1 if errors else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Check the start screen, start options and world files on a package.")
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
