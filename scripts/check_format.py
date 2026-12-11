#!/usr/bin/env python3
"""Check (or fix) C++ formatting across tracked ISLWE sources using clang-format."""

from __future__ import annotations

import argparse
import pathlib
import shutil
import subprocess
import sys

CPP_EXTS = {".cpp", ".hpp", ".h"}
ALLOWED_ROOTS = ("libs/", "apps/", "tests/", "tools/")
# Verbatim specification headers checked byte-for-byte by scripts/sync_spec.py
VERBATIM_EXCLUDED = {"libs/L0_core/include/islwe/core/upg_backend_v1.h"}


def collect_files(repo_root: pathlib.Path) -> list[pathlib.Path]:
    tracked = subprocess.check_output(["git", "ls-files"], cwd=repo_root, text=True).splitlines()
    files: list[pathlib.Path] = []
    for rel in tracked:
        if rel in VERBATIM_EXCLUDED:
            continue
        if not any(rel.startswith(prefix) for prefix in ALLOWED_ROOTS):
            continue
        p = repo_root / rel
        if p.suffix.lower() in CPP_EXTS and p.is_file():
            files.append(p)
    return sorted(files)


def main() -> int:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Verify or apply clang-format across tracked C++ sources.")
    parser.add_argument("--clang-format", default=None, help="Path or binary name for clang-format (e.g., clang-format-18)")
    parser.add_argument("--fix", action="store_true", help="Format files in place instead of checking")
    args = parser.parse_args()

    cf = args.clang_format or shutil.which("clang-format-18") or shutil.which("clang-format")
    if not cf:
        print("ERROR: clang-format binary not found on PATH.", file=sys.stderr)
        return 2

    ver = subprocess.check_output([cf, "--version"], text=True).strip()
    files = collect_files(repo_root)
    print(f"Using {ver} on {len(files)} tracked C++ files...", flush=True)

    if args.fix:
        for i in range(0, len(files), 25):
            batch = [str(p) for p in files[i : i + 25]]
            subprocess.run([cf, "-i", "--style=file", *batch], cwd=repo_root, check=True)
        print(f"OK: formatted {len(files)} C++ files.")
        return 0

    failed: list[str] = []
    for p in files:
        res = subprocess.run(
            [cf, "--dry-run", "--Werror", "--style=file", str(p)],
            cwd=repo_root,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if res.returncode != 0:
            rel = p.relative_to(repo_root).as_posix()
            failed.append(rel)
            if len(failed) <= 10:
                print(res.stderr.strip(), file=sys.stderr)

    if failed:
        print(f"FAIL: {len(failed)} file(s) need formatting: {', '.join(failed[:10])}", file=sys.stderr)
        return 1

    print(f"OK: all {len(files)} tracked C++ files match .clang-format.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
