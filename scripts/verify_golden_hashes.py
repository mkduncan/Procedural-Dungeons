#!/usr/bin/env python3
"""Verify or regenerate committed cross-compiler golden determinism hashes (Part A §4).

Usage:
    python scripts/verify_golden_hashes.py --build-dir build/determinism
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


def run_json(cmd: list[str]) -> dict:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(f"Command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stdout}\n{proc.stderr}")
    lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip().startswith("{")]
    if not lines:
        raise RuntimeError(f"No JSON object in output of {' '.join(cmd)}:\n{proc.stdout}")
    return json.loads(lines[-1])


def collect_hashes(build_dir: Path) -> dict:
    ext = ".exe" if os.name == "nt" else ""
    headless = build_dir / "apps" / "headless" / f"islwe_headless{ext}"
    game = build_dir / "apps" / "game" / f"islwe_game{ext}"
    bench = build_dir / "apps" / "bench" / f"islwe_bench{ext}"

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
        if game.exists():
            ggeom = run_json([str(game), "--hash-geometry", "--seed", s])
            entry["game_sdf_hash"] = ggeom.get("sdf_hash")
            entry["game_lod0_hash"] = ggeom.get("lod0_mesh_hash")
            entry["game_lod1_hash"] = ggeom.get("lod1_mesh_hash")
            entry["game_lod2_hash"] = ggeom.get("lod2_mesh_hash")
        missing = [k for k, v in entry.items() if not isinstance(v, str) or len(v) < 16]
        if missing:
            raise RuntimeError(f"Seed {s} missing/empty hash fields: {missing}")
        result["seeds"][s] = entry
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify or regenerate committed golden hashes.")
    parser.add_argument("--build-dir", default="build/determinism", help="CMake build directory")
    parser.add_argument("--golden", default="tests/islwe_tests/golden_hashes.json", help="Golden hashes JSON path")
    parser.add_argument("--update", action="store_true", help="Regenerate golden_hashes.json from current build")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    golden_path = repo_root / args.golden
    actual = collect_hashes(repo_root / args.build_dir)

    if args.update:
        golden_path.write_text(json.dumps(actual, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
        print(f"Wrote golden hashes for {len(SEEDS)} seeds to {golden_path}")
        return 0

    if not golden_path.exists():
        print(f"error: golden file missing: {golden_path}", file=sys.stderr)
        return 2

    expected = json.loads(golden_path.read_text(encoding="utf-8"))
    mismatches: list[str] = []
    for seed in SEEDS:
        s = str(seed)
        exp_s = expected.get("seeds", {}).get(s, {})
        act_s = actual.get("seeds", {}).get(s, {})
        for k, v_act in act_s.items():
            v_exp = exp_s.get(k)
            if v_exp is None:
                mismatches.append(f"seed={s} {k}: missing in golden file")
            elif v_act != v_exp:
                mismatches.append(f"seed={s} {k}: expected {v_exp}, got {v_act}")
    if mismatches:
        print("GOLDEN HASH MISMATCHES:", file=sys.stderr)
        for m in mismatches:
            print(f"  - {m}", file=sys.stderr)
        return 1

    print(f"Golden hashes verified bit-for-bit across all {len(SEEDS)} canonical seeds ({golden_path.name}).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
