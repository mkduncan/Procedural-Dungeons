#!/usr/bin/env python3
"""Check on an unpacked package that each expedition is a world of its own, chosen in the main menu.

Each session has an empty data folder of its own and starts without a seed. Keys are real OS key events.
  1. and 2. "New Expedition", then "Begin", twice: the system gives two seeds, and the first pictures differ.
  3. and 4. The same, with the same seed typed: both worlds begin at the same place with the same picture, which is
     also the one of `--seed` (5.).
  6. In the folder of the first session the game offers to continue first, and goes on in that world.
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

import verify_packaged_quit_save as qs  # noqa: E402
from verify_packaged_expeditions import Game  # noqa: E402
from verify_packaged_launch import parse_startup_log  # noqa: E402

TYPED_SEED = "2026"
SAME_PICTURE = 6.0  # Of 255, the mean difference of two first pictures: the light flickers, and animals move
OTHER_PICTURE = 12.0


def _logged(game: Game, phase: str, key: str) -> str:
    return next((str(e["kv"].get(key, "")) for e in parse_startup_log(game.log) if e["phase"] == phase), "")


def _difference(a: pathlib.Path, b: pathlib.Path) -> float:
    """Mean difference of the colours of two screenshots, without the lines of text at the edges."""
    pictures = []
    for path in (a, b):
        data = path.read_bytes()
        first, width, height = (int.from_bytes(data[at : at + 4], "little") for at in (10, 18, 22))
        line = (width * 3 + 3) // 4 * 4
        rows = range(height // 5, height * 4 // 5, 3)
        pictures.append(b"".join(data[first + y * line : first + y * line + width * 3] for y in rows))
    if len(pictures[0]) != len(pictures[1]):
        raise RuntimeError(f"{a.name} and {b.name} do not have the same size")
    return sum(abs(x - y) for x, y in zip(*pictures)) / len(pictures[0])


def _menu_picture(game: Game, path: pathlib.Path) -> None:
    """Of the menu, to look at"""
    path.unlink(missing_ok=True)
    assert game.qa is not None
    if not game.qa.send({"op": "screenshot", "path": str(path)}).get("ok"):
        raise RuntimeError("the menu took no screenshot")
    frame = int(game.status()["frame"])
    qs._wait_for_frames(game.qa, frame + 3)


def _first_picture(game: Game, path: pathlib.Path) -> Dict[str, object]:
    """Waits until the world is there and takes a picture of it."""
    path.unlink(missing_ok=True)
    st = game.wait_for_play()
    assert game.qa is not None
    if not game.qa.send({"op": "screenshot", "path": str(path)}).get("ok"):
        raise RuntimeError("the game took no screenshot")
    qs._wait_for_frames(game.qa, int(st["frame"]) + 4)
    return {
        "seed": _logged(game, "new_expedition", "seed"),
        "begins": _logged(game, "first_chunk", "chunk") + " " + _logged(game, "first_chunk", "archetype"),
        "picture": str(path),
    }


def evaluate(report: Dict[str, Dict[str, object]], differ: Dict[str, float]) -> List[str]:
    errors: List[str] = []

    def need(ok: bool, text: str) -> None:
        if not ok:
            errors.append(text)

    one, two = report["1_random"], report["2_random"]
    need(str(one["seed"]).isdigit() and str(two["seed"]).isdigit(), f"no seed: {one['seed']!r}, {two['seed']!r}")
    need(one["seed"] != two["seed"], f"both new expeditions have the seed {one['seed']}")
    need(one["seed"] == one["offered"] and two["seed"] == two["offered"], "the seed is not the one that the menu showed")
    need(differ["random"] >= OTHER_PICTURE, f"the first pictures of two seeds differ by {differ['random']} only")
    three, four, five = report["3_typed"], report["4_typed"], report["5_option"]
    need(three["seed"] == four["seed"] == TYPED_SEED, f"typed {TYPED_SEED}, got {three['seed']!r} and {four['seed']!r}")
    need(three["begins"] == four["begins"] == five["begins"], f"{three['begins']}, {four['begins']}, {five['begins']}")
    for name in ("typed", "option"):
        need(differ[name] <= SAME_PICTURE, f"the same seed shows another world ({name}): {differ[name]}")
    back = report["6_continue"]
    need(back["expeditions"] == 1 and back["row"] == 0, f"continue is not offered first: {back}")
    need("Expedition 1" in str(back["message"]), f"not back in the first expedition: {back['message']!r}")
    need(float(back["dist_m"]) <= 0.5, f"{back['dist_m']} m from where the player stopped")
    for name, session in report.items():
        need(session["exit_code"] == 0, f"{name}: exit code {session['exit_code']}")
    return errors


def run_self_test() -> int:
    def world(seed: str, begins: str, **more: object) -> Dict[str, object]:
        return {"seed": seed, "begins": begins, "exit_code": 0, **more}

    good = {
        "1_random": world("482913004117", "(0,0,0) Settlement", offered="482913004117"),
        "2_random": world("77120", "(0,0,0) Crystal Rift", offered="77120"),
        "3_typed": world(TYPED_SEED, "(0,0,0) Mine"),
        "4_typed": world(TYPED_SEED, "(0,0,0) Mine"),
        "5_option": world("", "(0,0,0) Mine"),
        "6_continue": {"expeditions": 1, "row": 0, "message": "Continued (Expedition 1)", "dist_m": 0.1, "exit_code": 0},
    }
    differ = {"random": 30.0, "typed": 1.0, "option": 1.0}
    assert evaluate(good, differ) == [], evaluate(good, differ)
    for name, key, value in (
        ("1_random", "seed", "77120"),
        ("2_random", "offered", "5"),
        ("3_typed", "seed", "42"),
        ("4_typed", "begins", "(0,0,0) Settlement"),
        ("5_option", "begins", "(0,0,0) Settlement"),
        ("6_continue", "row", 1),
        ("6_continue", "expeditions", 0),
        ("6_continue", "message", ""),
        ("6_continue", "dist_m", 3.0),
        ("2_random", "exit_code", 1),
    ):
        bad = copy.deepcopy(good)
        bad[name][key] = value
        assert evaluate(bad, differ), f"a wrong {name}.{key} passed"
    for key, amount in (("random", 1.0), ("typed", 30.0), ("option", 30.0)):
        assert evaluate(good, {**differ, key: amount}), f"a wrong picture passed: {key}"
    print("OK: verify_packaged_main_menu.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report: Dict[str, Dict[str, object]] = {}
    with tempfile.TemporaryDirectory(prefix="islwe_main_menu_") as td:
        folders = {name: pathlib.Path(td) / name for name in ("1_random", "2_random", "3_typed", "4_typed", "5_option")}
        stopped: Dict[str, int] = {}
        for name, folder in folders.items():
            folder.mkdir()
            flags = ["--seed", TYPED_SEED] if name == "5_option" else []
            with Game(args, folder, name, flags) as game:
                offered = ""
                if not flags:
                    if name == "1_random":
                        _menu_picture(game, out_dir / "main_menu_empty.bmp")
                    game.press("enter")  # "New Expedition", the first row of an empty menu
                    if name.endswith("typed"):
                        game.press(*(f"digit_{digit}" for digit in TYPED_SEED))
                    offered = str(game.status()["new_seed"])
                    if name == "3_typed":
                        _menu_picture(game, out_dir / "main_menu_new_expedition.bmp")
                    game.begin("enter")
                report[name] = {**_first_picture(game, out_dir / f"menu_{name}.bmp"), "offered": offered}
                if name == "1_random":
                    assert game.qa is not None
                    stopped = qs._pose_dict(qs._wait_until_still(game.qa))
                report[name]["exit_code"] = game.close_normally()

        with Game(args, folders["1_random"], "6_continue", []) as game:
            st = game.status()
            report["6_continue"] = {"expeditions": st.get("expeditions"), "row": st.get("menu_row")}
            _menu_picture(game, out_dir / "main_menu_with_a_save.bmp")
            game.begin("enter")
            st = game.wait_for_play()
            report["6_continue"].update(
                message=st.get("continue_message", ""),
                dist_m=round(qs._dist_after_loading_m(stopped, qs._placed_pose(game.log), qs._pose_dict(st)), 3),
            )
            report["6_continue"]["exit_code"] = game.close_normally()

    def differ(a: str, b: str) -> float:
        return round(_difference(out_dir / f"menu_{a}.bmp", out_dir / f"menu_{b}.bmp"), 2)

    pictures = {
        "random": differ("1_random", "2_random"),
        "typed": differ("3_typed", "4_typed"),
        "option": differ("3_typed", "5_option"),
    }
    errors = evaluate(report, pictures)
    text = json.dumps({**report, "pictures": pictures, "errors": errors}, indent=2)
    (out_dir / "main_menu_report.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    for err in errors:
        print(f"FAIL: {err}", file=sys.stderr)
    if not errors:
        print("OK: each new expedition has a world of its own, a typed seed gives the same one, and a save comes first.")
    return 1 if errors else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Check the main menu on an unpacked package.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", default="")
    parser.add_argument("--workdir", default="")
    parser.add_argument("--out-dir", default="")
    parser.add_argument("--force-fast-start", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    if not args.exe or not args.workdir or not args.out_dir:
        parser.error("--exe, --workdir and --out-dir are required unless --self-test is set")
    return run_live_check(args)


if __name__ == "__main__":
    raise SystemExit(main())
