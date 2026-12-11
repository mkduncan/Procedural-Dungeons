#!/usr/bin/env python3
"""Enforce source encoding hygiene (UTF-8, no BOM, LF) and determinism invariants across tracked C++ sources."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".c", ".sh", ".vert", ".frag", ".comp", ".rgen", ".rmiss", ".rchit"}

AUTHORITATIVE_PREFIXES = (
    "libs/L0_core/",
    "libs/L1_math/",
    "libs/L1_config/",
    "libs/L2_geometry/",
    "libs/L3_world/",
    "libs/L4_generation/",
    "libs/L4_persistence/",
    "libs/L4_physics/",
    "libs/L4_navigation/",
    "libs/L5_simulation/",
)

AUTHORITATIVE_EXACT_FILES = {
    "libs/L5_media/src/geometry_assets.cpp",
    "libs/L5_media/src/voice_klatt.cpp",
    "libs/L8_runtime/include/infinite_world_geom_helpers.hpp",
    "libs/L8_runtime/include/infinite_world_internal.hpp",
    "libs/L8_runtime/src/infinite_world_planning.cpp",
    "libs/L8_runtime/src/infinite_world_sdf.cpp",
    "libs/L8_runtime/src/infinite_world_meshing.cpp",
    "libs/L8_runtime/src/infinite_world_physics.cpp",
    "libs/L8_runtime/src/infinite_world_entities.cpp",
    "libs/L8_runtime/src/infinite_world_interactions.cpp",
    "libs/L8_runtime/src/infinite_world_spawning.cpp",
    "apps/islwe_game/main.cpp",
    "apps/islwe_headless/main.cpp",
}

CMATH_TRANSCENDENTAL_RE = re.compile(
    r"\bstd::(sin|cos|tan|asin|acos|atan|atan2|pow|exp|log|log2|log10|hypot)\s*\("
)
STABLE_ID_REINTERPRET_RE = re.compile(
    r"reinterpret_cast\s*<[^>]*>\s*\([^)]*(StableId|stable_id|world_id|\.id\b)"
)


def list_tracked_files(repo_root: Path) -> list[str]:
    out = subprocess.check_output(
        ["git", "-C", str(repo_root), "ls-files"],
        text=True,
        encoding="utf-8",
    )
    return [line.strip() for line in out.splitlines() if line.strip()]


def is_authoritative_cpp(rel: str) -> bool:
    if not rel.endswith((".cpp", ".hpp")):
        return False
    return rel.startswith(AUTHORITATIVE_PREFIXES) or rel in AUTHORITATIVE_EXACT_FILES


def strip_line_comment(line: str) -> str:
    idx = line.find("//")
    return line if idx < 0 else line[:idx]


def check_compile_commands(cc_path: Path, repo_root: Path) -> list[str]:
    if not cc_path.is_file():
        return [f"compile_commands.json not found: {cc_path}"]
    entries = json.loads(cc_path.read_text(encoding="utf-8"))
    errors: list[str] = []
    required_fp = ("-ffp-contract=off", "-fno-fast-math", "-fno-associative-math", "-fno-reciprocal-math")
    for entry in entries:
        src = Path(entry["file"])
        try:
            rel = src.resolve().relative_to(repo_root.resolve()).as_posix()
        except ValueError:
            rel = src.as_posix().replace("\\", "/")
        cmd = entry.get("command", "")
        if not cmd:
            cmd = " ".join(entry.get("arguments", []))
        if not rel.endswith(".cpp"):
            continue
        is_first_party = rel.startswith(("libs/", "apps/", "tests/", "tools/"))
        is_meshopt = rel.startswith("third_party/vendor/meshoptimizer/")
        if (is_first_party or is_meshopt) and "cl.exe" not in cmd.lower():
            for flag in required_fp:
                if flag not in cmd:
                    errors.append(f"{rel}: missing required deterministic FP flag '{flag}' in compile_commands.json")
        if is_first_party and "cl.exe" not in cmd.lower() and "-fvisibility=hidden" not in cmd:
            errors.append(f"{rel}: missing '-fvisibility=hidden' in compile_commands.json")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--check-compile-commands", type=Path, default=None, help="Verify FP/visibility flags in compile_commands.json")
    args = ap.parse_args()
    repo_root = args.repo_root.resolve()

    if args.check_compile_commands is not None:
        cc_errors = check_compile_commands(args.check_compile_commands.resolve(), repo_root)
        if cc_errors:
            print("compile_commands.json check FAILED:", file=sys.stderr)
            for err in cc_errors[:40]:
                print(f"  - {err}", file=sys.stderr)
            return 1
        print(f"OK: verified deterministic FP & hidden-visibility flags in {args.check_compile_commands}.")
        return 0

    tracked = list_tracked_files(repo_root)
    errors: list[str] = []
    checked_sources = 0
    checked_auth = 0

    for rel in tracked:
        if rel.startswith("third_party/vendor/"):
            continue
        p = repo_root / rel
        if not p.is_file():
            continue
        if p.suffix in SOURCE_SUFFIXES:
            checked_sources += 1
            raw = p.read_bytes()
            if raw.startswith(b"\xef\xbb\xbf"):
                errors.append(f"{rel}: contains UTF-8 BOM (forbidden by §2.1)")
            if b"\r\n" in raw:
                errors.append(f"{rel}: contains CRLF line endings (LF required by §2.1)")
            try:
                text = raw.decode("utf-8")
            except UnicodeDecodeError as exc:
                errors.append(f"{rel}: invalid UTF-8 ({exc})")
                continue

            if is_authoritative_cpp(rel):
                checked_auth += 1
                in_block_comment = False
                for lineno, line in enumerate(text.splitlines(), start=1):
                    work = line
                    if in_block_comment:
                        end = work.find("*/")
                        if end < 0:
                            continue
                        work = work[end + 2 :]
                        in_block_comment = False
                    while "/*" in work:
                        s = work.find("/*")
                        e = work.find("*/", s + 2)
                        if e < 0:
                            work = work[:s]
                            in_block_comment = True
                            break
                        work = work[:s] + " " + work[e + 2 :]
                    code = strip_line_comment(work)
                    m_math = CMATH_TRANSCENDENTAL_RE.search(code)
                    if m_math:
                        errors.append(
                            f"{rel}:{lineno}: authoritative code calls std::{m_math.group(1)} "
                            "(use §3.3 Q16.16 deterministic evaluator)"
                        )
                    if rel.startswith(AUTHORITATIVE_PREFIXES) and STABLE_ID_REINTERPRET_RE.search(code):
                        errors.append(
                            f"{rel}:{lineno}: raw-memory reinterpret_cast on StableId "
                            "(use encode_stable_id_le per §3.1)"
                        )

    if errors:
        print("Hygiene & determinism lint FAILED:", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print(
        f"OK: verified UTF-8/no-BOM/LF across {checked_sources} source files and "
        f"zero <cmath> transcendentals / raw StableId casts across {checked_auth} authoritative C++ files."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
