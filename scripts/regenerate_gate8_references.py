#!/usr/bin/env python3
"""Regenerate all 19 Gate 8 256x144 P6 PPM reference images and record driver metadata.

Usage:
    python scripts/regenerate_gate8_references.py --build-dir build/determinism
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import platform
import subprocess
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description="Regenerate Gate 8 256x144 P6 PPM reference images.")
    parser.add_argument("--build-dir", default="build/determinism", help="CMake build directory")
    parser.add_argument("--driver-note", default="", help="Optional Vulkan driver / Mesa version note")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    exe = repo_root / args.build_dir / "tests" / "islwe_tests" / ("islwe_tests.exe" if os.name == "nt" else "islwe_tests")
    if not exe.exists():
        print(f"error: test binary not found at {exe}", file=sys.stderr)
        return 2

    env = os.environ.copy()
    env["ISLWE_UPDATE_REFS"] = "1"
    proc = subprocess.run([str(exe), "--gate", "8"], env=env, capture_output=True, text=True)
    print(proc.stdout)
    if proc.stderr:
        print(proc.stderr, file=sys.stderr)
    if proc.returncode != 0:
        return proc.returncode

    gpu_line = ""
    for line in proc.stdout.splitlines():
        if "GPU:" in line:
            gpu_line = line.strip()
            break

    ref_dir = repo_root / "tests" / "islwe_tests" / "references"
    ppms = sorted(p.name for p in ref_dir.glob("*.ppm"))
    meta = {
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "platform": platform.platform(),
        "gpu_telemetry": gpu_line,
        "driver_note": args.driver_note,
        "reference_count": len(ppms),
        "references": ppms,
    }
    meta_path = ref_dir / "metadata.json"
    meta_path.write_text(json.dumps(meta, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
    print(f"Updated {len(ppms)} reference PPMs and wrote {meta_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
