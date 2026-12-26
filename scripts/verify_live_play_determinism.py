#!/usr/bin/env python3
"""Verify live-play determinism across 1, 2, and 4 background threads with forced worker delays.

Runs islwe_game --play-loop-bench (which now exercises the real live path: async streaming,
deterministic simulation-tick ChunkWorldSyncQueue, and AsyncMusicComposer) across four
(threads, worker_delay_ms, steps_per_frame) configurations and asserts bit-identical world_hash and
state_digest with at least one chunk-border crossing. With `--script fight`, the scripted player hunts
the nearest creature, digs through what is in the way and strikes, and one configuration runs three world
steps per frame, as a slow computer does; at least one dig and one hit are required for every seed. The
digest of a fight covers the world, the player, the creatures, the loose props and the rock edits after
every step, and a failure names the first step that differs. No creature may plan a route through a chunk
that has not joined the world yet. The player of a fight decides on every third step, so the game must refuse
a fight at 2, 4 and 5 steps per frame, which would skip decisions.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HEX64_RE = re.compile(r"^[0-9a-f]{64}$")

# (threads, worker delay in ms, world steps per frame)
Config = tuple[int, int, int]
CONFIGS: dict[str, tuple[Config, ...]] = {
    "walk": ((1, 0, 1), (2, 12, 1), (4, 0, 1), (4, 25, 1)),
    "fight": ((1, 0, 1), (2, 12, 1), (4, 0, 3), (4, 25, 1)),
}
FIGHT_REFUSES_STEPS_PER_FRAME = (2, 4, 5)

STEP_PARTS = ("world", "player", "creatures", "props", "rock edits")


def _is_int(v: object) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def config_label(config: Config) -> str:
    threads, delay_ms, steps_per_frame = config
    return f"T{threads}/d{delay_ms}ms/s{steps_per_frame}"


def first_difference(ref: dict, data: dict) -> str:
    a, b = ref.get("step_hashes"), data.get("step_hashes")
    if not isinstance(a, list) or not isinstance(b, list):
        return ""
    for step, (x, y) in enumerate(zip(a, b), 1):
        if x != y:
            parts = [n for n, p, q in zip(STEP_PARTS, x.split("-"), y.split("-")) if p != q]
            return f" (first after step {step}: {', '.join(parts)})"
    return ""


def validate_runs(
    results: list[tuple[Config, dict]],
    expected_steps: int | None = None,
    min_crossings: int = 1,
    script: str = "walk",
) -> tuple[bool, list[str]]:
    errors: list[str] = []
    if len(results) < 2:
        return False, ["need at least 2 run configurations to compare determinism"]

    ref_label = None
    ref_world = None
    ref_digest = None
    ref_data: dict = {}
    for config, data in results:
        label = config_label(config)
        if not isinstance(data, dict):
            errors.append(f"{label}: output is not a JSON object")
            continue
        if data.get("ok") is not True:
            errors.append(f"{label}: ok must be boolean true (got {data.get('ok')!r})")
        if data.get("mode") != "play-loop-bench":
            errors.append(f"{label}: mode must be 'play-loop-bench' (got {data.get('mode')!r})")
        steps = data.get("sim_steps_20hz")
        if expected_steps is not None and steps != expected_steps:
            errors.append(f"{label}: sim_steps_20hz={steps!r} != expected {expected_steps}")
        if data.get("script") != script or data.get("steps_per_frame") != config[2]:
            errors.append(f"{label}: ran script {data.get('script')!r} at {data.get('steps_per_frame')!r} steps per frame")
        if script == "fight":
            for key in ("digs", "melee_hits"):
                if not _is_int(data.get(key)) or data[key] < 1:
                    errors.append(f"{label}: {key}={data.get(key)!r}, but the player must dig and hit a creature")
            if data.get("routes_outside_world") != 0:
                errors.append(f"{label}: routes_outside_world={data.get('routes_outside_world')!r}, but creatures must "
                              "keep to the chunks of the world")
        crossings = data.get("chunk_border_crossings")
        if not _is_int(crossings) or crossings < min_crossings:
            errors.append(
                f"{label}: chunk_border_crossings={crossings!r} < required min_crossings={min_crossings}"
            )
        wh = data.get("world_hash")
        sd = data.get("state_digest")
        if not isinstance(wh, str) or not HEX64_RE.match(wh):
            errors.append(f"{label}: invalid world_hash={wh!r}")
            continue
        if not isinstance(sd, str) or not HEX64_RE.match(sd):
            errors.append(f"{label}: invalid state_digest={sd!r}")
            continue
        if script == "fight" and len(data.get("step_hashes") or []) != steps:
            errors.append(f"{label}: no hashes for each of the {steps} steps")
        if ref_world is None:
            ref_data = data
            ref_label = label
            ref_world = wh
            ref_digest = sd
        else:
            if wh != ref_world:
                errors.append(f"{label}: world_hash {wh} != {ref_label} {ref_world}")
            if sd != ref_digest:
                errors.append(f"{label}: state_digest {sd} != {ref_label} {ref_digest}{first_difference(ref_data, data)}")

    return (len(errors) == 0), errors


def format_hash_line(seed: str, results: list[tuple[Config, dict]], script: str = "walk") -> str:
    ref = results[0][1]
    if script == "fight":
        return (
            f"LIVE_FIGHT_SEED_{seed}: world_hash={ref['world_hash']} state_digest={ref['state_digest']} "
            f"crossings={ref['chunk_border_crossings']} digs={ref['digs']} hits={ref['melee_hits']}"
        )
    return (
        f"LIVE_PLAY_SEED_{seed}: world_hash={ref['world_hash']} "
        f"state_digest={ref['state_digest']} crossings={ref['chunk_border_crossings']}"
    )


def check_refusals(game_exe: Path) -> list[str]:
    errors: list[str] = []
    for steps_per_frame in FIGHT_REFUSES_STEPS_PER_FRAME:
        cmd = [str(game_exe), "--play-loop-bench", "--script", "fight", "--steps-per-frame", str(steps_per_frame)]
        res = subprocess.run([*cmd, "--frames", "1"], capture_output=True, text=True, check=False)
        if res.returncode != 2 or "steps-per-frame must be" not in res.stdout:
            errors.append(f"a fight at {steps_per_frame} steps per frame must be refused with 2, got {res.returncode}")
    return errors


def _run_one(game_exe: Path, script: str, steps: int, seed: str, tier: str, config: Config) -> dict:
    threads, delay_ms, steps_per_frame = config
    label = config_label(config)
    cmd = [
        str(game_exe),
        "--play-loop-bench",
        "--script",
        script,
        "--steps-per-frame",
        str(steps_per_frame),
        "--frames",
        str(steps // steps_per_frame),
        "--seed",
        str(seed),
        "--tier",
        tier,
        "--threads",
        str(threads),
        "--worker-delay-ms",
        str(delay_ms),
        "--cold-start",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(
            f"seed {seed}, {label} exited with {res.returncode}\nstdout:\n{res.stdout}\nstderr:\n{res.stderr}"
        )
    lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    for ln in reversed(lines):
        if ln.startswith("{") and ln.endswith("}"):
            return json.loads(ln)
    raise RuntimeError(f"seed {seed}, {label} emitted no JSON object:\n{res.stdout}")


def run_self_test() -> int:
    good = {
        "ok": True,
        "mode": "play-loop-bench",
        "script": "walk",
        "steps_per_frame": 1,
        "sim_steps_20hz": 600,
        "chunk_border_crossings": 2,
        "world_hash": "a" * 64,
        "state_digest": "b" * 64,
    }
    ok, errs = validate_runs([((1, 0, 1), good), ((2, 12, 1), dict(good)), ((4, 25, 1), dict(good))], 600, 1)
    assert ok and not errs, f"expected pass, got {errs}"

    # Mismatched world_hash must fail
    bad_wh = dict(good, world_hash="c" * 64)
    ok, errs = validate_runs([((1, 0, 1), good), ((4, 25, 1), bad_wh)], 600, 1)
    assert not ok and any("world_hash" in e for e in errs)

    # Mismatched state_digest must fail
    bad_sd = dict(good, state_digest="d" * 64)
    ok, errs = validate_runs([((1, 0, 1), good), ((2, 12, 1), bad_sd)], 600, 1)
    assert not ok and any("state_digest" in e for e in errs)

    # Zero chunk crossings must fail
    no_cross = dict(good, chunk_border_crossings=0)
    ok, errs = validate_runs([((1, 0, 1), no_cross), ((4, 0, 1), no_cross)], 600, 1)
    assert not ok and any("chunk_border_crossings" in e for e in errs)

    # ok=false must fail
    bad_ok = dict(good, ok=False)
    ok, errs = validate_runs([((1, 0, 1), bad_ok), ((4, 0, 1), good)], 600, 1)
    assert not ok and any("ok must be" in e for e in errs)

    # A fight needs a dig and a hit, and the configuration that it was started with
    same = ["a-b-c-d-e"] * 600
    fight = dict(good, script="fight", digs=3, melee_hits=1, routes_outside_world=0, step_hashes=same)
    slow = dict(fight, steps_per_frame=3)
    ok, errs = validate_runs([((1, 0, 1), fight), ((4, 0, 3), slow)], 600, 1, "fight")
    assert ok and not errs, f"expected pass, got {errs}"
    for bad in (
        dict(slow, digs=0),
        dict(slow, melee_hits=0),
        dict(slow, steps_per_frame=1),
        dict(slow, script="walk"),
        dict(slow, routes_outside_world=1),
    ):
        ok, errs = validate_runs([((1, 0, 1), fight), ((4, 0, 3), bad)], 600, 1, "fight")
        assert not ok and len(errs) == 1, errs
    late = dict(slow, state_digest="d" * 64, step_hashes=[*same[:599], "a-b-x-d-y"])
    ok, errs = validate_runs([((1, 0, 1), fight), ((4, 0, 3), late)], 600, 1, "fight")
    assert not ok and errs[0].endswith("(first after step 600: creatures, rock edits)"), errs
    ok, errs = validate_runs([((1, 0, 1), fight), ((4, 0, 3), dict(slow, step_hashes=same[:599]))], 600, 1, "fight")
    assert not ok and len(errs) == 1, errs
    assert format_hash_line("7", [((1, 0, 1), fight)], "fight") == (
        f"LIVE_FIGHT_SEED_7: world_hash={'a' * 64} state_digest={'b' * 64} crossings=2 digs=3 hits=1"
    )

    # Fewer than 2 configs must fail
    ok, errs = validate_runs([((1, 0, 1), good)], 600, 1)
    assert not ok

    # format_hash_line and --append-hash-file output contract
    line = format_hash_line("42", [((1, 0, 1), good), ((4, 25, 1), dict(good))])
    assert line == (
        f"LIVE_PLAY_SEED_42: world_hash={'a' * 64} state_digest={'b' * 64} crossings=2"
    ), f"unexpected hash line: {line!r}"
    with tempfile.TemporaryDirectory() as td:
        hp = Path(td) / "hashes.txt"
        hp.write_bytes(b"HEADER\n")
        with hp.open("ab") as fh:
            fh.write((line + "\n").encode("utf-8"))
        raw = hp.read_bytes()
        assert raw == f"HEADER\n{line}\n".encode("utf-8") and b"\r" not in raw

    print("OK: verify_live_play_determinism.py --self-test passed (2 positive, 12 negative, hash-line checks).")
    return 0


def check_seed(args: argparse.Namespace, seed: str) -> dict:
    results: list[tuple[Config, dict]] = []
    for config in CONFIGS[args.script]:
        data = _run_one(args.game_exe, args.script, args.steps, seed, args.tier, config)
        results.append((config, data))
        print(
            f"  seed {seed} [{config_label(config)}] ok={data.get('ok')} crossings={data.get('chunk_border_crossings')} "
            f"digs={data.get('digs')} hits={data.get('melee_hits')} step_p50={data.get('step_p50_us')}us "
            f"world_hash={str(data.get('world_hash'))[:16]}... state_digest={str(data.get('state_digest'))[:16]}...",
            flush=True,
        )
    passed, errs = validate_runs(results, args.steps, args.min_crossings, args.script)
    if passed and args.append_hash_file is not None:
        args.append_hash_file.parent.mkdir(parents=True, exist_ok=True)
        with args.append_hash_file.open("ab") as fh:
            fh.write((format_hash_line(seed, results, args.script) + "\n").encode("utf-8"))
    return {
        "ok": passed,
        "seed": seed,
        "errors": errs,
        "runs": [{"threads": t, "worker_delay_ms": d, "steps_per_frame": s, "result": data} for (t, d, s), data in results],
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--game-exe", type=Path, default=None)
    ap.add_argument("--script", choices=sorted(CONFIGS), default="walk")
    ap.add_argument("--steps", type=int, default=600, help="world steps of each run (20 per second)")
    ap.add_argument("--seed", nargs="+", default=["42"])
    ap.add_argument("--tier", default="low")
    ap.add_argument("--min-crossings", type=int, default=1)
    ap.add_argument("--json-out", type=Path, default=None)
    ap.add_argument("--append-hash-file", type=Path, default=None)
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if args.game_exe is None:
        ap.error("--game-exe is required (or pass --self-test)")

    refusals = check_refusals(args.game_exe) if args.script == "fight" else []
    for e in refusals:
        print(f"FAIL: {e}", file=sys.stderr)
    seeds = [check_seed(args, seed) for seed in args.seed]
    failed = [s for s in seeds if not s["ok"]]
    if args.json_out is not None:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "ok": not failed and not refusals,
            "script": args.script,
            "steps": args.steps,
            "tier": args.tier,
            "min_crossings": args.min_crossings,
            "seeds": seeds,
        }
        args.json_out.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")

    if failed:
        print(f"FAIL: live-play determinism check failed for {len(failed)} of {len(seeds)} seeds:", file=sys.stderr)
        for s in failed:
            for e in s["errors"]:
                print(f"  - seed {s['seed']}: {e}", file=sys.stderr)
    if failed or refusals:
        return 1

    print(
        f"OK: live-play determinism passed: script {args.script}, {len(seeds)} seed(s) across "
        f"{len(CONFIGS[args.script])} configs."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
