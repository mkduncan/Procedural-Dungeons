#!/usr/bin/env python3
"""Validate and compare 600-frame real play-loop benchmark JSON outputs.

Enforces the PR regression gate: head.step_p50_us <= max_ratio * base.step_p50_us
(default max_ratio = 1.25) when both binaries are built and run in the same CI job.
With --turns N each binary runs N times, in turns, and the medians are compared.
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import subprocess
import sys
from pathlib import Path

HEX64_RE = re.compile(r"^[0-9a-f]{64}$")

BREAKDOWN_KEYS = (
    "step_p50_us",
    "step_p99_us",
    "sim_p50_us",
    "sim_input_p50_us",
    "sim_movement_p50_us",
    "sim_creatures_p50_us",
    "sim_world_p50_us",
    "sim_audio_p50_us",
    "render_record_p50_us",
)


def _is_int(v: object) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def validate_payload(data: object, expected_frames: int | None = None) -> list[str]:
    """Validate a single --play-loop-bench JSON object."""
    errors: list[str] = []
    if not isinstance(data, dict):
        return ["benchmark output must be a JSON object"]
    if data.get("ok") is not True:
        errors.append(f"benchmark ok must be true (got {data.get('ok')!r})")
    if data.get("mode") != "play-loop-bench":
        errors.append(f"mode must be 'play-loop-bench' (got {data.get('mode')!r})")

    frames = data.get("frames")
    if not _is_int(frames) or frames <= 0:
        errors.append(f"frames must be a positive integer (got {frames!r})")
    elif expected_frames is not None and frames != expected_frames:
        errors.append(f"frames mismatch: expected {expected_frames}, got {frames}")

    sim_steps = data.get("sim_steps_20hz")
    if not _is_int(sim_steps) or (_is_int(frames) and sim_steps != frames):
        errors.append(f"sim_steps_20hz must equal frames ({frames!r}), got {sim_steps!r}")

    p50 = data.get("step_p50_us")
    p99 = data.get("step_p99_us")
    if not _is_int(p50) or p50 <= 0:
        errors.append(f"step_p50_us must be > 0 (got {p50!r})")
    if not _is_int(p99) or (_is_int(p50) and p99 < p50):
        errors.append(f"step_p99_us must be >= step_p50_us ({p50!r}), got {p99!r}")

    for key in ("total_world_vertices", "total_hud_vertices"):
        val = data.get(key)
        if not _is_int(val) or val <= 0:
            errors.append(f"{key} must be > 0 (got {val!r})")

    digest = data.get("state_digest")
    if not isinstance(digest, str) or not HEX64_RE.match(digest):
        errors.append(f"state_digest must be a 64-char lowercase hex string (got {digest!r})")

    return errors


def compare_results(
    base: dict,
    head: dict,
    max_ratio: float,
    expected_frames: int | None = None,
) -> tuple[bool, dict]:
    """Compare head against base; returns (passed, summary_dict)."""
    base_errors = validate_payload(base, expected_frames=expected_frames)
    head_errors = validate_payload(head, expected_frames=expected_frames)
    if base_errors or head_errors:
        return False, {
            "ok": False,
            "base_errors": base_errors,
            "head_errors": head_errors,
        }

    base_p50 = float(base["step_p50_us"])
    head_p50 = float(head["step_p50_us"])
    ratio = head_p50 / base_p50
    passed = ratio <= max_ratio

    breakdown: dict[str, dict[str, float | int | None]] = {}
    for key in BREAKDOWN_KEYS:
        bv = base.get(key)
        hv = head.get(key)
        b_num = bv if _is_int(bv) else None
        h_num = hv if _is_int(hv) else None
        r = (float(h_num) / float(b_num)) if (b_num is not None and b_num > 0 and h_num is not None) else None
        breakdown[key] = {"base_us": b_num, "head_us": h_num, "ratio": round(r, 4) if r is not None else None}

    summary = {
        "ok": passed,
        "max_ratio": max_ratio,
        "ratio": round(ratio, 6),
        "base_step_p50_us": base["step_p50_us"],
        "head_step_p50_us": head["step_p50_us"],
        "base_state_digest": base["state_digest"],
        "head_state_digest": head["state_digest"],
        "digest_match": base["state_digest"] == head["state_digest"],
        "breakdown": breakdown,
    }
    return passed, summary


def _run_bench(
    binary: Path,
    frames: int,
    seed: str,
    tier: str,
    threads: int,
    script: str | None = None,
) -> dict:
    cmd = [
        str(binary),
        "--play-loop-bench",
        "--frames",
        str(frames),
        "--seed",
        str(seed),
        "--tier",
        tier,
        "--threads",
        str(threads),
    ]
    if script is not None:
        cmd += ["--script", script]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(
            f"{binary} exited with code {res.returncode}\nstdout:\n{res.stdout}\nstderr:\n{res.stderr}"
        )
    lines = [ln.strip() for ln in res.stdout.splitlines() if ln.strip()]
    for ln in reversed(lines):
        if ln.startswith("{") and ln.endswith("}"):
            return json.loads(ln)
    raise RuntimeError(f"no JSON object found in output of {binary}:\n{res.stdout}")


def merge_turns(turns: list[dict]) -> dict:
    """The first run of a binary with the median of every time over all of its runs, which must end alike."""
    digests = {t.get("state_digest") for t in turns}
    if len(digests) != 1:
        raise RuntimeError(f"{len(turns)} runs of one binary ended in {len(digests)} different states")
    merged = dict(turns[0])
    for key in BREAKDOWN_KEYS:
        values = [t.get(key) for t in turns]
        if all(_is_int(v) for v in values):
            merged[key] = int(statistics.median(values))
    return merged


def _run_in_turns(base_bin: Path, head_bin: Path, turns: int, args: argparse.Namespace) -> tuple[dict, dict]:
    runs: dict[str, list[dict]] = {"base": [], "head": []}
    for turn in range(turns):
        order = [("base", base_bin), ("head", head_bin)]
        for name, binary in order if turn % 2 == 0 else reversed(order):
            runs[name].append(_run_bench(binary, args.frames, args.seed, args.tier, args.threads, args.script))
    for name, results in runs.items():
        print(f"{name}: step_p50_us of each run = {[r.get('step_p50_us') for r in results]}")
    return merge_turns(runs["base"]), merge_turns(runs["head"])


def _format_summary(summary: dict) -> str:
    if "base_errors" in summary or "head_errors" in summary:
        parts = ["FAIL: invalid play-loop benchmark payload"]
        for e in summary.get("base_errors", []):
            parts.append(f"  base: {e}")
        for e in summary.get("head_errors", []):
            parts.append(f"  head: {e}")
        return "\n".join(parts)

    status = "PASS" if summary["ok"] else "FAIL"
    lines = [
        f"{status}: head/base step_p50_us ratio = {summary['ratio']:.4f} "
        f"(limit <= {summary['max_ratio']:.4f}; "
        f"base={summary['base_step_p50_us']} us, head={summary['head_step_p50_us']} us, "
        f"digest_match={summary['digest_match']})",
    ]
    for key in BREAKDOWN_KEYS:
        row = summary["breakdown"][key]
        r_str = f"{row['ratio']:.3f}x" if row["ratio"] is not None else "n/a"
        lines.append(f"  {key:<24} base={str(row['base_us']):>8} us  head={str(row['head_us']):>8} us  ({r_str})")
    return "\n".join(lines)


def run_self_test() -> int:
    valid_base = {
        "ok": True,
        "mode": "play-loop-bench",
        "frames": 600,
        "sim_steps_20hz": 600,
        "step_p50_us": 10000,
        "step_p99_us": 20000,
        "sim_p50_us": 6000,
        "sim_input_p50_us": 100,
        "sim_movement_p50_us": 400,
        "sim_creatures_p50_us": 4000,
        "sim_world_p50_us": 1200,
        "sim_audio_p50_us": 300,
        "render_record_p50_us": 4000,
        "total_world_vertices": 50000,
        "total_hud_vertices": 4000,
        "state_digest": "a" * 64,
    }

    # Exact 1.25x boundary must pass
    head_125 = dict(valid_base, step_p50_us=12500, step_p99_us=25000)
    ok, _ = compare_results(valid_base, head_125, max_ratio=1.25, expected_frames=600)
    assert ok, "Expected 1.25x ratio to pass"

    # Slightly above 1.25x must fail
    head_12501 = dict(valid_base, step_p50_us=12501, step_p99_us=25000)
    ok, _ = compare_results(valid_base, head_12501, max_ratio=1.25, expected_frames=600)
    assert not ok, "Expected 1.2501x ratio to fail"

    # Exact 0.50x boundary with --max-ratio 0.50 must pass
    head_050 = dict(valid_base, step_p50_us=5000, step_p99_us=10000)
    ok, _ = compare_results(valid_base, head_050, max_ratio=0.50, expected_frames=600)
    assert ok, "Expected 0.50x ratio to pass with max_ratio=0.50"

    # Slightly above 0.50x must fail with --max-ratio 0.50
    head_0501 = dict(valid_base, step_p50_us=5010, step_p99_us=10000)
    ok, _ = compare_results(valid_base, head_0501, max_ratio=0.50, expected_frames=600)
    assert not ok, "Expected 0.501x ratio to fail with max_ratio=0.50"

    # Invalid payloads must fail
    assert validate_payload(dict(valid_base, ok=False), expected_frames=600)
    assert validate_payload(dict(valid_base, frames=300, sim_steps_20hz=300), expected_frames=600)
    assert validate_payload(dict(valid_base, step_p50_us=0), expected_frames=600)
    assert validate_payload(dict(valid_base, state_digest="not-hex"), expected_frames=600)
    assert validate_payload(dict(valid_base, total_world_vertices=0), expected_frames=600)

    # The median of several runs counts, and one slow run does not decide
    turns = [dict(valid_base, step_p50_us=v, step_p99_us=v * 2) for v in (10000, 19000, 10100)]
    merged = merge_turns(turns)
    assert merged["step_p50_us"] == 10100 and merged["step_p99_us"] == 20200, merged
    try:
        merge_turns([valid_base, dict(valid_base, state_digest="b" * 64)])
    except RuntimeError:
        pass
    else:
        raise AssertionError("Expected runs of one binary with different digests to fail")

    print("OK: compare_play_loop_bench.py --self-test passed (1.25x, 0.50x, medians, and 6 negative checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--self-test", action="store_true", help="Run built-in unit tests")
    ap.add_argument("--validate-only", type=Path, default=None, help="Validate a single JSON output file")
    ap.add_argument("--base-json", type=Path, default=None, help="Baseline benchmark JSON file")
    ap.add_argument("--head-json", type=Path, default=None, help="Candidate benchmark JSON file")
    ap.add_argument("--base-bin", type=Path, default=None, help="Baseline islwe_game executable")
    ap.add_argument("--head-bin", type=Path, default=None, help="Candidate islwe_game executable")
    ap.add_argument("--frames", type=int, default=600)
    ap.add_argument("--seed", default="42")
    ap.add_argument("--tier", default="low")
    ap.add_argument("--threads", type=int, default=4)
    ap.add_argument("--script", choices=("walk", "fight"), default=None)
    ap.add_argument("--turns", type=int, default=1, help="Runs of each binary, base and head in turns")
    ap.add_argument("--max-ratio", type=float, default=1.25)
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if args.validate_only is not None:
        data = json.loads(args.validate_only.read_text(encoding="utf-8"))
        errs = validate_payload(data, expected_frames=args.frames)
        if errs:
            print("FAIL: invalid play-loop benchmark JSON:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1
        print(
            f"OK: valid play-loop-bench ({data['frames']} frames, step_p50_us={data['step_p50_us']}, "
            f"step_p99_us={data['step_p99_us']}, sim_creatures_p50_us={data.get('sim_creatures_p50_us')}, "
            f"render_record_p50_us={data.get('render_record_p50_us')}, digest={data['state_digest'][:16]}...)"
        )
        return 0

    if args.base_bin is not None or args.head_bin is not None:
        if args.base_bin is None or args.head_bin is None:
            ap.error("Both --base-bin and --head-bin are required")
        base_data, head_data = _run_in_turns(args.base_bin, args.head_bin, max(1, args.turns), args)
    elif args.base_json is not None or args.head_json is not None:
        if args.base_json is None or args.head_json is None:
            ap.error("Both --base-json and --head-json are required")
        base_data = json.loads(args.base_json.read_text(encoding="utf-8"))
        head_data = json.loads(args.head_json.read_text(encoding="utf-8"))
    else:
        ap.error("Specify --self-test, --validate-only, --base-json/--head-json, or --base-bin/--head-bin")

    passed, summary = compare_results(base_data, head_data, max_ratio=args.max_ratio, expected_frames=args.frames)
    if args.json_out is not None:
        args.json_out.write_text(json.dumps({"summary": summary, "base": base_data, "head": head_data}, indent=2) + "\n", encoding="utf-8")
    stream = sys.stdout if passed else sys.stderr
    print(_format_summary(summary), file=stream)
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
