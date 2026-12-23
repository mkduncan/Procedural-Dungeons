#!/usr/bin/env python3
"""Verify live-play determinism across 1, 2, and 4 background threads with forced worker delays.

Runs islwe_game --play-loop-bench (which now exercises the real live path: async streaming,
deterministic simulation-tick ChunkWorldSyncQueue, and AsyncMusicComposer) across four
(threads, worker_delay_ms) configurations and asserts bit-identical world_hash and state_digest
with at least one chunk-border crossing.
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

DEFAULT_CONFIGS: tuple[tuple[int, int], ...] = (
    (1, 0),
    (2, 12),
    (4, 0),
    (4, 25),
)


def _is_int(v: object) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def validate_runs(
    results: list[tuple[tuple[int, int], dict]],
    expected_frames: int | None = None,
    min_crossings: int = 1,
) -> tuple[bool, list[str]]:
    errors: list[str] = []
    if len(results) < 2:
        return False, ["need at least 2 run configurations to compare determinism"]

    ref_label = None
    ref_world = None
    ref_digest = None
    for (threads, delay_ms), data in results:
        label = f"T{threads}/d{delay_ms}ms"
        if not isinstance(data, dict):
            errors.append(f"{label}: output is not a JSON object")
            continue
        if data.get("ok") is not True:
            errors.append(f"{label}: ok must be boolean true (got {data.get('ok')!r})")
        if data.get("mode") != "play-loop-bench":
            errors.append(f"{label}: mode must be 'play-loop-bench' (got {data.get('mode')!r})")
        frames = data.get("frames")
        if expected_frames is not None and frames != expected_frames:
            errors.append(f"{label}: frames={frames!r} != expected {expected_frames}")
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
        if ref_world is None:
            ref_label = label
            ref_world = wh
            ref_digest = sd
        else:
            if wh != ref_world:
                errors.append(f"{label}: world_hash {wh} != {ref_label} {ref_world}")
            if sd != ref_digest:
                errors.append(f"{label}: state_digest {sd} != {ref_label} {ref_digest}")

    return (len(errors) == 0), errors


def format_hash_line(seed: str, results: list[tuple[tuple[int, int], dict]]) -> str:
    ref = results[0][1]
    return (
        f"LIVE_PLAY_SEED_{seed}: world_hash={ref['world_hash']} "
        f"state_digest={ref['state_digest']} crossings={ref['chunk_border_crossings']}"
    )


def _run_one(game_exe: Path, frames: int, seed: str, tier: str, threads: int, delay_ms: int) -> dict:
    cmd = [
        str(game_exe),
        "--play-loop-bench",
        "--frames",
        str(frames),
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
            f"T{threads}/d{delay_ms}ms exited with {res.returncode}\nstdout:\n{res.stdout}\nstderr:\n{res.stderr}"
        )
    lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    for ln in reversed(lines):
        if ln.startswith("{") and ln.endswith("}"):
            return json.loads(ln)
    raise RuntimeError(f"T{threads}/d{delay_ms}ms emitted no JSON object:\n{res.stdout}")


def run_self_test() -> int:
    good = {
        "ok": True,
        "mode": "play-loop-bench",
        "frames": 600,
        "chunk_border_crossings": 2,
        "world_hash": "a" * 64,
        "state_digest": "b" * 64,
    }
    ok, errs = validate_runs([((1, 0), good), ((2, 12), dict(good)), ((4, 25), dict(good))], 600, 1)
    assert ok and not errs, f"expected pass, got {errs}"

    # Mismatched world_hash must fail
    bad_wh = dict(good, world_hash="c" * 64)
    ok, errs = validate_runs([((1, 0), good), ((4, 25), bad_wh)], 600, 1)
    assert not ok and any("world_hash" in e for e in errs)

    # Mismatched state_digest must fail
    bad_sd = dict(good, state_digest="d" * 64)
    ok, errs = validate_runs([((1, 0), good), ((2, 12), bad_sd)], 600, 1)
    assert not ok and any("state_digest" in e for e in errs)

    # Zero chunk crossings must fail
    no_cross = dict(good, chunk_border_crossings=0)
    ok, errs = validate_runs([((1, 0), no_cross), ((4, 0), no_cross)], 600, 1)
    assert not ok and any("chunk_border_crossings" in e for e in errs)

    # ok=false must fail
    bad_ok = dict(good, ok=False)
    ok, errs = validate_runs([((1, 0), bad_ok), ((4, 0), good)], 600, 1)
    assert not ok and any("ok must be" in e for e in errs)

    # Fewer than 2 configs must fail
    ok, errs = validate_runs([((1, 0), good)], 600, 1)
    assert not ok

    # format_hash_line and --append-hash-file output contract
    line = format_hash_line("42", [((1, 0), good), ((4, 25), dict(good))])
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

    print("OK: verify_live_play_determinism.py --self-test passed (1 positive, 5 negative, hash-line checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--game-exe", type=Path, default=None)
    ap.add_argument("--frames", type=int, default=600)
    ap.add_argument("--seed", default="42")
    ap.add_argument("--tier", default="low")
    ap.add_argument("--min-crossings", type=int, default=1)
    ap.add_argument("--json-out", type=Path, default=None)
    ap.add_argument("--append-hash-file", type=Path, default=None)
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if args.game_exe is None:
        ap.error("--game-exe is required (or pass --self-test)")

    results: list[tuple[tuple[int, int], dict]] = []
    for threads, delay_ms in DEFAULT_CONFIGS:
        data = _run_one(args.game_exe, args.frames, args.seed, args.tier, threads, delay_ms)
        results.append(((threads, delay_ms), data))
        print(
            f"  [T{threads}/d{delay_ms}ms] ok={data.get('ok')} crossings={data.get('chunk_border_crossings')} "
            f"step_p50={data.get('step_p50_us')}us world_hash={str(data.get('world_hash'))[:16]}... "
            f"state_digest={str(data.get('state_digest'))[:16]}..."
        )

    passed, errs = validate_runs(results, expected_frames=args.frames, min_crossings=args.min_crossings)
    payload = {
        "ok": passed,
        "frames": args.frames,
        "seed": args.seed,
        "tier": args.tier,
        "min_crossings": args.min_crossings,
        "errors": errs,
        "runs": [
            {"threads": t, "worker_delay_ms": d, "result": data}
            for (t, d), data in results
        ],
    }
    if args.json_out is not None:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")

    if not passed:
        print("FAIL: live-play determinism check failed:", file=sys.stderr)
        for e in errs:
            print(f"  - {e}", file=sys.stderr)
        return 1

    if args.append_hash_file is not None:
        args.append_hash_file.parent.mkdir(parents=True, exist_ok=True)
        line = format_hash_line(str(args.seed), results)
        with args.append_hash_file.open("ab") as fh:
            fh.write((line + "\n").encode("utf-8"))

    print(
        f"OK: live-play determinism passed across {len(results)} configs "
        f"(world_hash={results[0][1]['world_hash']}, state_digest={results[0][1]['state_digest']}, "
        f"crossings={results[0][1]['chunk_border_crossings']})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
