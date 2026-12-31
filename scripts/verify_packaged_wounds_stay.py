#!/usr/bin/env python3
"""Check on an unpacked package that what was done to a creature is still so after saving, quitting and loading.

Two sessions share one empty saves folder.
  1. A new expedition is started. The player steps up to a creature and strikes it with the hammer until it is wounded.
     The game is paused at once and closed normally, which saves it.
  2. "--continue" loads it. The creature must be there, exactly as badly wounded, and near where it was: no farther
     than it can have gone in the time that the second session has run.
"""

from __future__ import annotations

import argparse
import copy
import json
import math
import pathlib
import sys
import tempfile
import time
from typing import Dict, List, Optional

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_quit_save as qs  # noqa: E402
from verify_linux_loopback_playtest import _compute_approach_point, _wrap_angle_mrad  # noqa: E402
from verify_packaged_expeditions import Game  # noqa: E402

FASTEST_CREATURE_M_S = 4.0
MAX_SECONDS_RUN = 10.0
SWING_TICKS = 84_000
TRIES_FOR_EACH = 14
AZIMUTHS = (0.0, 90.0, 180.0, -90.0)


def evaluate(report: Dict[str, Dict[str, object]]) -> List[str]:
    errors: List[str] = []

    def need(ok: bool, text: str) -> None:
        if not ok:
            errors.append(text)

    struck, before, after = report["struck"], report["before"], report["after"]
    need(bool(before) and before["active"] is True, "no creature was wounded")
    if not before:
        return errors
    need(0 < int(before["hp_milli"]) < int(before["max_hp_milli"]), f"it is not wounded before saving: {before['hp_milli']}")
    need(int(before["hp_milli"]) < int(struck["hp_milli"]), "no blow hurt it")
    if not after:
        errors.append("the creature is gone after loading")
        return errors
    need(after["active"] is True, "it is dead after loading")
    need(after["hp_milli"] == before["hp_milli"], f"its health was {before['hp_milli']}, now {after['hp_milli']}")
    ran_s = (int(after["tick"]) - int(before["tick"])) / qs.TICKS_PER_SECOND
    need(0.0 <= ran_s <= MAX_SECONDS_RUN, f"the second session starts {ran_s:.2f} s after the save")
    gone_m = qs._dist_3d_m(before, after)
    need(gone_m <= 0.5 + FASTEST_CREATURE_M_S * max(0.0, ran_s), f"it is {gone_m:.2f} m away after {ran_s:.2f} s")
    for name, code in report["exit_codes"].items():
        need(code == 0, f"the {name} session ended with code {code}")
    return errors


def run_self_test() -> int:
    beast = {"active": True, "max_hp_milli": 80_000, "cx": 0, "cy": 0, "cz": 0, "lx_mm": 9_000, "ly_mm": 2_000, "lz_mm": 4_000}
    good: Dict[str, Dict[str, object]] = {
        "struck": {**beast, "hp_milli": 80_000, "tick": 100},
        "before": {**beast, "hp_milli": 25_000, "tick": 6_000_000},
        "after": {**beast, "hp_milli": 25_000, "tick": 6_120_000, "lx_mm": 11_000},
        "exit_codes": {"first": 0, "second": 0},
    }
    assert not evaluate(good), evaluate(good)
    for name, key, value in (
        ("before", "hp_milli", 80_000),
        ("before", "hp_milli", 0),
        ("before", "active", False),
        ("struck", "hp_milli", 25_000),
        ("after", "hp_milli", 80_000),
        ("after", "hp_milli", 25_001),
        ("after", "active", False),
        ("after", "lx_mm", 14_000),
        ("after", "cx", 1),
        ("after", "tick", 5_000_000),
        ("after", "tick", 9_000_000),
        ("exit_codes", "second", 1),
    ):
        bad = copy.deepcopy(good)
        bad[name][key] = value
        assert evaluate(bad), f"a wrong {name}.{key} passed"
    for name in ("before", "after"):
        assert evaluate({**good, name: {}}), f"no creature {name} passed"
    print("OK: verify_packaged_wounds_stay.py self-test passed.")
    return 0


def _find(game: Game, id_lo: int) -> Dict[str, object]:
    """The creature with this id and where it is, or {}."""
    assert game.qa is not None
    rep = game.qa.send({"op": "creatures", "track_id_lo": id_lo})
    for row in rep["creatures"]:
        if int(row["id_lo"]) == id_lo:
            return {**row, **{k: rep[k] for k in ("cx", "cy", "cz", "tick")}}
    return {}


def _aim(game: Game, at: Dict[str, object], azimuth_deg: Optional[float]) -> None:
    """Look at a creature, and with an azimuth, step up to it first."""
    assert game.qa is not None
    st = game.status()
    x, y, z = int(at["lx_mm"]), int(at["ly_mm"]), int(at["lz_mm"])
    if azimuth_deg is not None:
        to_x, to_z = _compute_approach_point(x, z, int(st["lx_mm"]), int(st["lz_mm"]), 1050.0, azimuth_deg)
        game.qa.send({"op": "move", "dx": to_x - int(st["lx_mm"]), "dy": y + 1620 - int(st["ly_mm"]), "dz": to_z - int(st["lz_mm"])})
        st = qs._wait_for_frames(game.qa, int(st["frame"]) + 2)
    dx, dy, dz = x - int(st["lx_mm"]), y + 300 - int(st["ly_mm"]), z - int(st["lz_mm"])
    yaw = round(math.atan2(dx, -dz) * 1000.0)
    pitch = max(-1420, min(1420, round(math.atan2(dy, max(1.0, math.hypot(dx, dz))) * 1000.0)))
    game.qa.send(
        {"op": "look", "dyaw_mrad": _wrap_angle_mrad(yaw - int(st["yaw_mrad"])), "dpitch_mrad": pitch - int(st["pitch_mrad"])}
    )


def wound_one(game: Game, report: Dict[str, Dict[str, object]]) -> None:
    """Strike one creature after another until one is wounded and lives, and pause the game."""
    assert game.qa is not None
    for row in game.qa.send({"op": "creatures"})["creatures"]:
        id_lo = int(row["id_lo"])
        report["struck"] = first = _find(game, id_lo)
        for attempt in range(TRIES_FOR_EACH):
            seen = _find(game, id_lo)
            if not seen or not seen["active"]:
                break
            _aim(game, seen, AZIMUTHS[attempt % len(AZIMUTHS)])
            seen = _find(game, id_lo)
            if not seen:
                break
            _aim(game, seen, None)
            tapped = int(game.qa.send({"op": "hammer_tap"})["tick"])
            deadline = time.monotonic() + 15.0
            while time.monotonic() < deadline:
                now = _find(game, id_lo)
                hurt = bool(now) and int(now["hp_milli"]) < int(first["hp_milli"])
                if hurt and now["active"]:
                    game.qa.send({"op": "pause"})
                    report["before"] = _find(game, id_lo)
                    return
                if hurt or not now or int(now["tick"]) - tapped > SWING_TICKS:
                    break
                time.sleep(0.02)


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    exits: Dict[str, object] = {}
    report: Dict[str, Dict[str, object]] = {"struck": {}, "before": {}, "after": {}, "exit_codes": exits}
    with tempfile.TemporaryDirectory(prefix="islwe_wounds_") as td:
        data_root = pathlib.Path(td)
        with Game(args, data_root, "1_fight", ["--seed", str(args.seed)]) as game:
            wound_one(game, report)
            exits["first"] = game.close_normally()
        if report["before"]:
            with Game(args, data_root, "2_continue", ["--continue"]) as game:
                report["after"] = _find(game, int(report["before"]["id_lo"]))
                exits["second"] = game.close_normally()

    (out_dir / "wounds_stay_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    errors = evaluate(report)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if errors:
        return 1
    print(
        f"OK: {report['before']['name']} has {int(report['after']['hp_milli']) / 1000:.0f} of "
        f"{int(report['after']['max_hp_milli']) / 1000:.0f} health after saving, quitting and loading, "
        f"{qs._dist_3d_m(report['before'], report['after']):.2f} m from where it was."
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify that a wounded creature is still wounded after loading.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", default="", help="Path to islwe_game executable.")
    parser.add_argument("--workdir", default="", help="Working directory for islwe_game.")
    parser.add_argument("--out-dir", default="", help="Directory for startup logs and the JSON report.")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--force-fast-start", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    if not args.exe or not args.workdir or not args.out_dir:
        parser.error("--exe, --workdir, and --out-dir are required unless --self-test is set")
    return run_live_check(args)


if __name__ == "__main__":
    raise SystemExit(main())
