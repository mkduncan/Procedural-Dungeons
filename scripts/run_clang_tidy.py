#!/usr/bin/env python3
"""Run clang-tidy in parallel across all C++ translation units in compile_commands.json."""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import pathlib
import shutil
import subprocess
import sys


def main() -> int:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Run clang-tidy over compile_commands.json.")
    parser.add_argument(
        "--build-dir",
        type=pathlib.Path,
        default=repo_root / "build" / "determinism",
        help="Build directory containing compile_commands.json",
    )
    parser.add_argument(
        "--clang-tidy",
        default=None,
        help="Path or binary name for clang-tidy (e.g., clang-tidy-18)",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=max(1, min(os.cpu_count() or 2, 6)),
        help="Parallel worker processes",
    )
    parser.add_argument(
        "--warnings-as-errors",
        action="store_true",
        help="Pass --warnings-as-errors=* to clang-tidy",
    )
    args = parser.parse_args()

    ct = args.clang_tidy or shutil.which("clang-tidy-18") or shutil.which("clang-tidy")
    if not ct:
        print("ERROR: clang-tidy binary not found on PATH.", file=sys.stderr)
        return 2

    build_dir = args.build_dir.resolve()
    cc_path = build_dir / "compile_commands.json"
    if not cc_path.is_file():
        print(f"ERROR: compile_commands.json not found at {cc_path}", file=sys.stderr)
        return 2

    ver = subprocess.check_output([ct, "--version"], text=True).strip().splitlines()[0]
    cc = json.loads(cc_path.read_text(encoding="utf-8"))
    files = sorted({
        entry["file"]
        for entry in cc
        if entry["file"].endswith(".cpp") and "/third_party/vendor/" not in entry["file"].replace("\\", "/")
    })
    print(f"Running {ver} across {len(files)} C++ translation units ({args.jobs} workers)...", flush=True)

    def run_one(src: str) -> tuple[str, int, str]:
        cmd = [ct, "-p", str(build_dir)]
        if args.warnings_as_errors:
            cmd.append("--warnings-as-errors=*")
        cmd.append(src)
        res = subprocess.run(cmd, cwd=repo_root, capture_output=True, text=True, encoding="utf-8", errors="replace")
        return src, res.returncode, res.stdout

    failures = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for src, rc, out in ex.map(run_one, files):
            diag_lines = [l for l in out.splitlines() if ": warning:" in l or ": error:" in l]
            if rc != 0 or diag_lines:
                failures += 1
                print(f"\n--- {src} (exit={rc}) ---", file=sys.stderr)
                for l in diag_lines[:30]:
                    print(l, file=sys.stderr)
                if not diag_lines and out.strip():
                    print(out.strip(), file=sys.stderr)

    if failures > 0:
        print(f"\nFAIL: clang-tidy reported diagnostics in {failures} translation unit(s).", file=sys.stderr)
        return 1

    print(f"OK: clang-tidy clean across all {len(files)} C++ translation units.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
