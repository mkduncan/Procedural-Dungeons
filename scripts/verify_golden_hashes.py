#!/usr/bin/env python3
"""Verify or regenerate committed cross-compiler golden determinism hashes (Part A §4).

Usage:
    python scripts/verify_golden_hashes.py --build-dir build/determinism
    python scripts/verify_golden_hashes.py --build-dir build/headless --headless-only
    python scripts/verify_golden_hashes.py --build-dir build/determinism --update
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

SEEDS = [42, 108, 777, 2026, 99999]

HEADLESS_KEYS = (
    "genesis_hash",
    "identity_hash",
    "gameplay_hash",
    "simulate_200_hash",
    "simulate_heavy_80_hash",
    "headless_sdf_hash",
    "headless_lod0_hash",
    "headless_lod1_hash",
    "headless_lod2_hash",
    "audio_mix_hash",
)

GAME_KEYS = (
    "game_sdf_hash",
    "game_lod0_hash",
    "game_lod1_hash",
    "game_lod2_hash",
)

ALL_KEYS = HEADLESS_KEYS + GAME_KEYS


def run_json(cmd: list[str]) -> dict:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(f"Command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stdout}\n{proc.stderr}")
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip().startswith("{")]
    if not lines:
        raise RuntimeError(f"No JSON object in output of {' '.join(cmd)}:\n{proc.stdout}")
    return json.loads(lines[-1])


def collect_hashes(build_dir: Path, *, headless_only: bool) -> dict:
    ext = ".exe" if os.name == "nt" else ""
    headless = build_dir / "apps" / "islwe_headless" / f"islwe_headless{ext}"
    game = build_dir / "apps" / "islwe_game" / f"islwe_game{ext}"
    bench = build_dir / "apps" / "islwe_bench" / f"islwe_bench{ext}"

    if not headless.exists():
        raise RuntimeError(f"Missing required binary: {headless}")
    if not bench.exists():
        raise RuntimeError(f"Missing required binary: {bench}")
    if not headless_only and not game.exists():
        raise RuntimeError(
            f"Missing required binary: {game} (pass --headless-only explicitly to verify only the "
            f"{len(SEEDS) * len(HEADLESS_KEYS)} headless keys)"
        )

    result: dict = {"format": "ISLWE-GOLDEN-HASHES-V1", "seeds": {}}
    for seed in SEEDS:
        s = str(seed)
        gen = run_json([str(headless), "genesis", "--seed", s])
        sim1 = run_json([str(headless), "simulate", "--seed", s, "--threads", "1", "--ticks", "200"])
        sim4 = run_json([str(headless), "simulate", "--seed", s, "--threads", "4", "--ticks", "200"])
        if sim1.get("authoritative_hash") != sim4.get("authoritative_hash"):
            raise RuntimeError(f"Seed {s} 1T vs 4T mismatch: {sim1} vs {sim4}")
        hvy1 = run_json([str(headless), "simulate-heavy", "--seed", s, "--threads", "1", "--ticks", "80"])
        hvy4 = run_json([str(headless), "simulate-heavy", "--seed", s, "--threads", "4", "--ticks", "80"])
        if hvy1.get("authoritative_hash") != hvy4.get("authoritative_hash"):
            raise RuntimeError(f"Seed {s} heavy 1T vs 4T mismatch: {hvy1} vs {hvy4}")
        hgeom = run_json([str(headless), "hash-geometry", "--seed", s])
        aud = run_json([str(bench), "--hash-audio", "--seed", s])

        entry = {
            "genesis_hash": gen.get("authoritative_hash"),
            "identity_hash": gen.get("identity_hash"),
            "gameplay_hash": gen.get("gameplay_hash"),
            "simulate_200_hash": sim1.get("authoritative_hash"),
            "simulate_heavy_80_hash": hvy1.get("authoritative_hash"),
            "headless_sdf_hash": hgeom.get("sdf_geology_hash", hgeom.get("sdf_hash")),
            "headless_lod0_hash": hgeom.get("lod0_mesh_hash"),
            "headless_lod1_hash": hgeom.get("lod1_mesh_hash"),
            "headless_lod2_hash": hgeom.get("lod2_mesh_hash"),
            "audio_mix_hash": aud.get("audio_mix_hash"),
        }
        if not headless_only:
            ggeom = run_json([str(game), "--hash-geometry", "--seed", s])
            entry["game_sdf_hash"] = ggeom.get("sdf_hash")
            entry["game_lod0_hash"] = ggeom.get("lod0_mesh_hash")
            entry["game_lod1_hash"] = ggeom.get("lod1_mesh_hash")
            entry["game_lod2_hash"] = ggeom.get("lod2_mesh_hash")
            # Enforce unified world-geometry path (AP8-D4): headless hash-geometry MUST match game --hash-geometry
            for suffix in ("sdf_hash", "lod0_hash", "lod1_hash", "lod2_hash"):
                if entry[f"headless_{suffix}"] != entry[f"game_{suffix}"]:
                    raise RuntimeError(
                        f"Seed {s} headless_{suffix} != game_{suffix}: "
                        f"{entry[f'headless_{suffix}']} vs {entry[f'game_{suffix}']}"
                    )

        required_keys = HEADLESS_KEYS if headless_only else ALL_KEYS
        missing = [k for k in required_keys if not isinstance(entry.get(k), str) or len(entry[k]) < 16]
        if missing:
            raise RuntimeError(f"Seed {s} missing/empty hash fields: {missing}")
        result["seeds"][s] = entry
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify or regenerate committed golden hashes.")
    parser.add_argument("--build-dir", default="build/determinism", help="CMake build directory")
    parser.add_argument("--golden", default="tests/islwe_tests/golden_hashes.json", help="Golden hashes JSON path")
    parser.add_argument("--headless-only", action="store_true", help="Verify only the 50 headless keys (no islwe_game)")
    parser.add_argument("--dump", default="", help="Optional path to write collected hash JSON")
    parser.add_argument("--update", action="store_true", help="Regenerate golden_hashes.json from current build")
    args = parser.parse_args()

    if args.update and args.headless_only:
        print("error: --update cannot be combined with --headless-only (would drop game_* keys)", file=sys.stderr)
        return 2

    repo_root = Path(__file__).resolve().parent.parent
    golden_path = repo_root / args.golden
    actual = collect_hashes(repo_root / args.build_dir, headless_only=args.headless_only)

    if args.dump:
        Path(args.dump).write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")

    if args.update:
        golden_path.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
        print(f"Wrote {len(SEEDS) * len(ALL_KEYS)} golden hashes for {len(SEEDS)} seeds to {golden_path}")
        return 0

    if not golden_path.exists():
        print(f"error: golden file missing: {golden_path}", file=sys.stderr)
        return 2

    expected = json.loads(golden_path.read_text(encoding="utf-8"))
    expected_keys = HEADLESS_KEYS if args.headless_only else ALL_KEYS
    mismatches: list[str] = []
    checked = 0

    for seed in SEEDS:
        s = str(seed)
        exp_s = expected.get("seeds", {}).get(s)
        act_s = actual.get("seeds", {}).get(s)
        if not isinstance(exp_s, dict):
            mismatches.append(f"seed={s}: missing seed object in golden file")
            continue
        if not isinstance(act_s, dict):
            mismatches.append(f"seed={s}: missing seed object in actual output")
            continue

        # Check every required expected key is present in both golden and actual, and matches.
        for k in expected_keys:
            v_exp = exp_s.get(k)
            v_act = act_s.get(k)
            if v_exp is None:
                mismatches.append(f"seed={s} {k}: missing in golden file")
            elif v_act is None:
                mismatches.append(f"seed={s} {k}: missing in actual output")
            elif v_act != v_exp:
                mismatches.append(f"seed={s} {k}: expected {v_exp}, got {v_act}")
            else:
                checked += 1

        # In full mode, fail if golden file contains any extra unverified keys or actual has extra keys.
        if not args.headless_only:
            extra_exp = sorted(set(exp_s.keys()) - set(expected_keys))
            extra_act = sorted(set(act_s.keys()) - set(expected_keys))
            for k in extra_exp:
                mismatches.append(f"seed={s} {k}: present in golden file but unverified by script")
            for k in extra_act:
                mismatches.append(f"seed={s} {k}: present in actual output but missing in golden file")

    if mismatches:
        print("GOLDEN HASH MISMATCHES:", file=sys.stderr)
        for m in mismatches:
            print(f"  - {m}", file=sys.stderr)
        return 1

    total_all = len(SEEDS) * len(ALL_KEYS)
    if args.headless_only:
        skipped = len(SEEDS) * len(GAME_KEYS)
        print(
            f"Golden hashes verified: {checked}/{checked} headless keys across {len(SEEDS)} canonical seeds "
            f"({skipped} game_* keys skipped in --headless-only mode; {golden_path.name})."
        )
    else:
        print(
            f"Golden hashes verified bit-for-bit: {checked}/{total_all} keys across all {len(SEEDS)} canonical seeds "
            f"({golden_path.name})."
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
