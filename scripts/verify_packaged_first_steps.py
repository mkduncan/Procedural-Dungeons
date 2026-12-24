#!/usr/bin/env python3
"""Check on an unpacked package that the first steps guide and the frame time display work and are kept.

Three sessions share one empty data folder. The game's own key handling gets every key ("press_key").
  1. A new player: the guide asks for the lamp. Putting it out does not end the step, lighting it again does.
     A blow at the floor ends the hammer step. F7 shows the frame times.
  2. After Continue the guide goes on with the beacon, and the frame times still show. The breadcrumb alone does not end
     the step, the beacon does. The card disappears.
  3. The guide does not come back.
"""

from __future__ import annotations

import argparse
import copy
import json
import pathlib
import re
import sys
import tempfile
import time
from typing import Callable, Dict, List

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from verify_packaged_expeditions import Game  # noqa: E402

FRAME_TIMES_RE = re.compile(r"FRAME \d+\.\d\dms \| P50 \d+\.\d\dms \| P99 \d+\.\d\dms \| (\d+\.\d) FPS")


def _wait(game: Game, ready: Callable[[Dict[str, object]], bool], timeout_s: float = 20.0) -> Dict[str, object]:
    """The first status that is ready, or the last one before the time is up: evaluate() judges it."""
    deadline = time.monotonic() + timeout_s
    while True:
        st = game.status()
        if ready(st) or time.monotonic() >= deadline:
            return {k: st.get(k) for k in ("guide_visible", "guide_step", "guide_hint_text", "lamp_lit",
                                           "frame_times_visible", "frame_times_text")}
        time.sleep(0.05)


def _press_hinted_key(game: Game) -> None:
    """Do what the guide says: press the key it names."""
    keys = re.findall(r"\[([^\]]+)\]", str(game.status()["guide_hint_text"]))
    assert game.qa is not None
    if len(keys) != 1 or not game.qa.send({"op": "press_key", "key": keys[0]}).get("ok"):
        raise RuntimeError(f"the guide does not name one key: {keys}")


def evaluate(report: Dict[str, Dict[str, object]]) -> List[str]:
    errors: List[str] = []

    def need(name: str, **want: object) -> None:
        got = report[name]
        for key, value in want.items():
            if got.get(key) != value:
                errors.append(f"{name}: {key} is {got.get(key)!r}, not {value!r}")

    need("1_start", guide_visible=True, guide_step="lamp", lamp_lit=True, frame_times_visible=False)
    need("1_lamp_out", guide_step="lamp", lamp_lit=False)
    need("1_lamp_lit", guide_step="hammer", lamp_lit=True)
    need("1_rock_hit", guide_step="beacon")
    need("1_f7", frame_times_visible=True)
    need("2_continue", guide_visible=True, guide_step="beacon", frame_times_visible=True)
    need("2_breadcrumb", guide_visible=True, guide_step="beacon")
    if report["2_breadcrumb"].get("guide_hint_text") == report["2_continue"].get("guide_hint_text"):
        errors.append("2_breadcrumb: the hint did not change")
    need("2_beacon", guide_visible=True, guide_step="done")
    need("2_card_gone", guide_visible=False)
    need("3_continue", guide_visible=False, guide_step="done", frame_times_visible=True)
    for name in ("1_f7", "2_continue", "3_continue"):
        match = FRAME_TIMES_RE.fullmatch(str(report[name].get("frame_times_text")))
        if not match or float(match.group(1)) <= 0.0:
            errors.append(f"{name}: no frame times: {report[name].get('frame_times_text')!r}")
    need("exit_codes", first=0, second=0, third=0)
    return errors


def run_self_test() -> int:
    text = "FRAME 16.70ms | P50 16.60ms | P99 20.10ms | 60.0 FPS"

    def state(step: str, visible: bool = True, times: bool = True, lamp: bool = True, hint: str = "a") -> Dict[str, object]:
        return {"guide_visible": visible, "guide_step": step, "guide_hint_text": hint, "lamp_lit": lamp,
                "frame_times_visible": times, "frame_times_text": text}

    good: Dict[str, Dict[str, object]] = {
        "1_start": state("lamp", times=False),
        "1_lamp_out": state("lamp", lamp=False),
        "1_lamp_lit": state("hammer"),
        "1_rock_hit": state("beacon"),
        "1_f7": state("beacon"),
        "2_continue": state("beacon"),
        "2_breadcrumb": state("beacon", hint="b"),
        "2_beacon": state("done"),
        "2_card_gone": state("done", visible=False),
        "3_continue": state("done", visible=False),
        "exit_codes": {"first": 0, "second": 0, "third": 0},
    }
    assert not evaluate(good), evaluate(good)
    for name, key, value in (
        ("1_start", "guide_visible", False),
        ("1_start", "frame_times_visible", True),
        ("1_lamp_out", "guide_step", "hammer"),
        ("1_lamp_lit", "guide_step", "lamp"),
        ("1_rock_hit", "guide_step", "hammer"),
        ("1_f7", "frame_times_visible", False),
        ("1_f7", "frame_times_text", text.replace("60.0", "0.0")),
        ("2_continue", "guide_step", "lamp"),
        ("2_continue", "frame_times_visible", False),
        ("2_breadcrumb", "guide_step", "done"),
        ("2_breadcrumb", "guide_hint_text", "a"),
        ("2_beacon", "guide_step", "beacon"),
        ("2_card_gone", "guide_visible", True),
        ("3_continue", "guide_visible", True),
        ("3_continue", "frame_times_text", ""),
        ("exit_codes", "second", 1),
    ):
        bad = copy.deepcopy(good)
        bad[name][key] = value
        assert evaluate(bad), f"a wrong {name}.{key} passed"
    print("OK: verify_packaged_first_steps.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report: Dict[str, Dict[str, object]] = {}
    exits: Dict[str, object] = {}
    with tempfile.TemporaryDirectory(prefix="islwe_first_steps_") as td:
        data_root = pathlib.Path(td)

        with Game(args, data_root, "1_new_player", ["--seed", str(args.seed)]) as game:
            assert game.qa is not None
            report["1_start"] = _wait(game, lambda st: bool(st["guide_visible"]))
            _press_hinted_key(game)
            report["1_lamp_out"] = _wait(game, lambda st: not st["lamp_lit"])
            _press_hinted_key(game)
            report["1_lamp_lit"] = _wait(game, lambda st: st["guide_step"] == "hammer")
            game.qa.send({"op": "look", "dyaw_mrad": 0, "dpitch_mrad": -1400})  # At the floor, which is in reach
            _press_hinted_key(game)
            report["1_rock_hit"] = _wait(game, lambda st: st["guide_step"] == "beacon")
            game.qa.send({"op": "press_key", "key": "F7"})
            report["1_f7"] = _wait(game, lambda st: bool(st["frame_times_visible"]))
            game.qa.send({"op": "screenshot", "path": str(out_dir / "first_steps.bmp")})
            game.press("escape", "escape")  # A few more frames, so that the picture is written
            exits["first"] = game.close_normally()

        with Game(args, data_root, "2_continue", ["--continue"]) as game:
            report["2_continue"] = _wait(game, lambda st: bool(st["guide_visible"]))
            hint = report["2_continue"]["guide_hint_text"]
            _press_hinted_key(game)
            report["2_breadcrumb"] = _wait(game, lambda st: st["guide_hint_text"] != hint)
            _press_hinted_key(game)
            report["2_beacon"] = _wait(game, lambda st: st["guide_step"] == "done")
            report["2_card_gone"] = _wait(game, lambda st: not st["guide_visible"])
            exits["second"] = game.close_normally()

        with Game(args, data_root, "3_continue", ["--continue"]) as game:
            report["3_continue"] = _wait(game, lambda st: bool(st["frame_times_visible"]))
            exits["third"] = game.close_normally()
    report["exit_codes"] = exits

    errors = evaluate(report)
    text = json.dumps({**report, "errors": errors}, indent=2)
    (out_dir / "first_steps_report.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if not errors:
        print("OK: the guide ends each step only when it worked, goes on after Continue, and stays away when done.")
    return 1 if errors else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Check the first steps guide and the frame time display on a package.")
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
