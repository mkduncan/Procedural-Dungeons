#!/usr/bin/env python3
"""Check on an unpacked package that the graphics settings survive a restart.

Three sessions share one empty data folder. Keys are real OS key events.
  1. Resolution Scale goes from Auto to 50% and Graphics Device from Auto to the first device, in the menu.
     The scale must change the drawn picture at once.
  2. The next start must use both without any key press or flag.
  3. The saved device is replaced by one that does not exist. The game must start on the best one left and say so.
"""

from __future__ import annotations

import argparse
import copy
import json
import pathlib
import sys
import tempfile
from typing import Dict, List

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from verify_packaged_expeditions import Game  # noqa: E402
from verify_packaged_launch import parse_startup_log  # noqa: E402

MISSING_GPU = "Unplugged Test Device"


def _session(game: Game) -> Dict[str, object]:
    """What the start log says about the device and the scale, and the message about the device."""
    found = {str(ev["phase"]): ev["kv"] for ev in parse_startup_log(game.log) if str(ev["status"]) == "ok"}
    tier, device = found.get("quality_tier", {}), found.get("vulkan_device", {})
    return {
        "render_scale_q8": int(tier.get("render_scale_q8", 0)),
        "scene_width": int(tier.get("scene_width", 0)),
        "display_width": int(tier.get("display_width", 0)),
        "device": str(device.get("device", "")),
        "selection": str(device.get("selection", "")),
        "fallback": str(device.get("fallback", "")),
        "message": str(game.status().get("gpu_message", "")),
    }


def evaluate(report: Dict[str, Dict[str, object]]) -> List[str]:
    errors: List[str] = []
    first, second, third = report["1_change"], report["2_restart"], report["3_missing"]
    saved = first["settings"]
    assert isinstance(saved, dict)
    if saved.get("render_scale_pct") != 50 or not saved.get("preferred_gpu"):
        errors.append(f"the menu did not save scale and device: {saved}")
    if first["render_scale_q8"] == 128:
        errors.append("the first start already used 50%, so the restart proves nothing")
    if abs(2 * int(first["live_scene_width"]) - int(first["display_width"])) > 4:
        errors.append(f"50% did not apply at once: {first['live_scene_width']} of {first['display_width']} pixels")
    if second["render_scale_q8"] != 128 or abs(2 * int(second["scene_width"]) - int(second["display_width"])) > 4:
        errors.append(f"50% did not survive the restart: {second}")
    if second["device"] != saved.get("preferred_gpu") or second["selection"] != "saved_name" \
            or second["fallback"] != "0" or second["message"]:
        errors.append(f"the chosen device did not survive the restart: {second}")
    if third["fallback"] != "1" or third["selection"] != "fallback_best_available" or not third["device"]:
        errors.append(f"a missing device did not fall back to the best one left: {third}")
    if MISSING_GPU not in str(third["message"]) or str(third["device"]) not in str(third["message"]):
        errors.append(f"the message does not name both devices: {third['message']!r}")
    for name, session in report.items():
        if session["exit_code"] != 0:
            errors.append(f"{name}: exit code {session['exit_code']}")
    return errors


def run_self_test() -> int:
    def session(q8: int, width: int, fallback: str, selection: str, message: str) -> Dict[str, object]:
        return {
            "render_scale_q8": q8, "scene_width": width, "display_width": 1280, "device": "Device A",
            "selection": selection, "fallback": fallback, "message": message, "exit_code": 0,
        }

    good: Dict[str, Dict[str, object]] = {
        "1_change": {
            **session(172, 860, "0", "auto_ranked", ""),
            "live_scene_width": 640,
            "settings": {"render_scale_pct": 50, "preferred_gpu": "Device A"},
        },
        "2_restart": session(128, 640, "0", "saved_name", ""),
        "3_missing": session(128, 640, "1", "fallback_best_available", f'[GPU] Saved device "{MISSING_GPU}" unavailable; using Device A'),
    }
    assert not evaluate(good), evaluate(good)
    for name, key, value in (
        ("1_change", "settings", {"render_scale_pct": 0, "preferred_gpu": "Device A"}),
        ("1_change", "settings", {"render_scale_pct": 50, "preferred_gpu": ""}),
        ("1_change", "render_scale_q8", 128),
        ("1_change", "live_scene_width", 860),
        ("2_restart", "render_scale_q8", 172),
        ("2_restart", "scene_width", 860),
        ("2_restart", "device", "Device B"),
        ("2_restart", "fallback", "1"),
        ("3_missing", "fallback", "0"),
        ("3_missing", "message", ""),
        ("3_missing", "exit_code", 1),
    ):
        bad = copy.deepcopy(good)
        bad[name][key] = value
        assert evaluate(bad), f"a wrong {name}.{key} passed"
    print("OK: verify_packaged_graphics_settings.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report: Dict[str, Dict[str, object]] = {}
    with tempfile.TemporaryDirectory(prefix="islwe_graphics_") as td:
        data_root = pathlib.Path(td)

        with Game(args, data_root, "1_change", ["--seed", str(args.seed)]) as game:
            report["1_change"] = _session(game)
            game.press("escape", "down", "down", "down", "down", "enter")  # Pause menu, then Settings
            game.press("down", "enter", "down", "enter")  # Resolution Scale, then Graphics Device
            report["1_change"]["live_scene_width"] = int(game.status().get("scene_width", 0))
            path = next(data_root.rglob("settings.json"))
            report["1_change"]["settings"] = json.loads(path.read_text(encoding="utf-8"))
            report["1_change"]["exit_code"] = game.close_normally()

        with Game(args, data_root, "2_restart", []) as game:
            report["2_restart"] = _session(game)
            report["2_restart"]["exit_code"] = game.close_normally()

        settings = json.loads(path.read_text(encoding="utf-8"))
        settings["preferred_gpu"] = MISSING_GPU
        path.write_text(json.dumps(settings, indent=2) + "\n", encoding="utf-8", newline="\n")
        with Game(args, data_root, "3_missing", []) as game:
            report["3_missing"] = _session(game)
            report["3_missing"]["exit_code"] = game.close_normally()

    errors = evaluate(report)
    text = json.dumps({**report, "errors": errors}, indent=2)
    (out_dir / "graphics_settings_report.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if not errors:
        print("OK: render scale and graphics device survive a restart, and a missing device falls back with a message.")
    return 1 if errors else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Check the graphics settings on an unpacked package.")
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
