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
    "libs/L6_release_support/",
    "libs/L7_tools_common/",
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
    "apps/islwe_game/game_cli_modes.cpp",
    "apps/islwe_headless/main.cpp",
}

CMATH_TRANSCENDENTAL_RE = re.compile(
    r"(?<![.>A-Za-z0-9_])(?:std::)?(sin|cos|tan|asin|acos|atan|atan2|pow|exp|exp2|expm1|log|log1p|log2|log10|tanh|cbrt|hypot)f?\s*\("
)
STRING_LIT_RE = re.compile(r'"(?:\\.|[^"\\])*"')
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
    head = line if idx < 0 else line[:idx]
    return STRING_LIT_RE.sub('""', head)


def check_compile_commands(cc_path: Path, repo_root: Path) -> list[str]:
    if not cc_path.is_file():
        return [f"compile_commands.json not found: {cc_path}"]
    entries = json.loads(cc_path.read_text(encoding="utf-8"))
    errors: list[str] = []
    required_fp = ("-ffp-contract=off", "-fno-fast-math", "-fno-associative-math", "-fno-reciprocal-math")
    required_warn = ("-Wall", "-Wextra", "-Wpedantic", "-Wconversion")
    for entry in entries:
        src = Path(entry["file"])
        try:
            rel = src.resolve().relative_to(repo_root.resolve()).as_posix()
        except ValueError:
            rel = src.as_posix().replace("\\", "/")
        cmd = entry.get("command", "")
        if not cmd:
            cmd = " ".join(entry.get("arguments", []))
        is_cpp = rel.endswith(".cpp")
        is_c = rel.endswith(".c")
        if not (is_cpp or is_c):
            continue
        is_first_party = rel.startswith(("libs/", "apps/", "tests/", "tools/"))
        is_vendor = rel.startswith((
            "third_party/vendor/meshoptimizer/",
            "third_party/vendor/zstd/",
            "third_party/vendor/Manifold/",
            "third_party/vendor/JoltPhysics/",
            "third_party/vendor/RecastDetour/",
        ))
        if not (is_first_party or is_vendor):
            continue
        cmd_low = cmd.lower()
        is_cl = "cl.exe" in cmd_low and "clang-cl" not in cmd_low
        if is_cl:
            if is_cpp and is_first_party:
                for flag in ("/fp:strict", "/utf-8", "/W4", "/permissive-"):
                    if flag not in cmd:
                        errors.append(f"{rel}: missing required MSVC flag '{flag}' in compile_commands.json")
                if not any(s in cmd for s in ("/std:c++latest", "-std:c++latest", "/std:c++23", "-std:c++23")):
                    errors.append(f"{rel}: missing required MSVC C++23 flag '/std:c++latest' in compile_commands.json")
            elif is_c and is_first_party:
                for flag in ("/W4", "/utf-8", "/fp:strict"):
                    if flag not in cmd:
                        errors.append(f"{rel}: missing required MSVC C flag '{flag}' in compile_commands.json")
                if "-std:c11" not in cmd and "/std:c11" not in cmd:
                    errors.append(f"{rel}: missing required C11 flag '-std:c11' in compile_commands.json")
            elif is_vendor:
                for flag in ("/fp:strict", "/utf-8"):
                    if flag not in cmd:
                        errors.append(f"{rel}: missing required MSVC vendor flag '{flag}' in compile_commands.json")
        else:
            if "clang-cl" in cmd_low:
                for flag in ("/fp:strict", "/utf-8", "-clang:-ffp-contract=off"):
                    if flag not in cmd:
                        errors.append(f"{rel}: missing required clang-cl flag '{flag}' in compile_commands.json")
                if is_cpp and is_first_party and not any(
                    s in cmd for s in ("/std:c++23", "-std:c++23", "/std:c++latest", "-std:c++latest")
                ):
                    errors.append(f"{rel}: missing required clang-cl C++23 flag in compile_commands.json")
            else:
                for flag in required_fp:
                    if flag not in cmd:
                        errors.append(f"{rel}: missing required deterministic FP flag '{flag}' in compile_commands.json")
                if "-fvisibility=hidden" not in cmd:
                    errors.append(f"{rel}: missing '-fvisibility=hidden' in compile_commands.json")
                if is_cpp and is_first_party:
                    if "-std=c++23" not in cmd:
                        errors.append(f"{rel}: missing required ISO C++23 flag '-std=c++23' in compile_commands.json")
                    if "-std=gnu++" in cmd:
                        errors.append(f"{rel}: forbidden GNU C++ extension flag '-std=gnu++*' in compile_commands.json")
                    if "-fvisibility-inlines-hidden" not in cmd:
                        errors.append(f"{rel}: missing '-fvisibility-inlines-hidden' in compile_commands.json")
                    for flag in required_warn:
                        if flag not in cmd:
                            errors.append(f"{rel}: missing required warning flag '{flag}' in compile_commands.json")
                elif is_c and is_first_party:
                    if "-std=c11" not in cmd:
                        errors.append(f"{rel}: missing required C11 flag '-std=c11' in compile_commands.json")
                    for flag in required_warn:
                        if flag not in cmd:
                            errors.append(f"{rel}: missing required C warning flag '{flag}' in compile_commands.json")
    return errors


def self_test() -> None:
    assert CMATH_TRANSCENDENTAL_RE.search("auto x = std::sin(1.0);")
    assert CMATH_TRANSCENDENTAL_RE.search("auto x = std::exp2f(1.0f);")
    assert CMATH_TRANSCENDENTAL_RE.search("auto x = std::cbrt(8.0);")
    assert CMATH_TRANSCENDENTAL_RE.search("auto x = sin(1.0);")
    assert CMATH_TRANSCENDENTAL_RE.search("auto x = powf(2.0f, 3.0f);")
    assert not CMATH_TRANSCENDENTAL_RE.search("auto x = math::sin_q16(1);")
    assert not CMATH_TRANSCENDENTAL_RE.search("auto x = det_sin_f(1.0f);")
    assert not CMATH_TRANSCENDENTAL_RE.search("auto x = obj.log(1);")
    assert not CMATH_TRANSCENDENTAL_RE.search(strip_line_comment('const char* s = "sin(x)";'))
    assert STABLE_ID_REINTERPRET_RE.search("reinterpret_cast<const uint8_t*>(&world_id)")
    assert is_authoritative_cpp("apps/islwe_game/game_cli_modes.cpp")
    assert is_authoritative_cpp("libs/L6_release_support/src/release_support.cpp")
    assert is_authoritative_cpp("libs/L7_tools_common/src/tools_common.cpp")
    assert not is_authoritative_cpp("tests/islwe_tests/gate_1.cpp")
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        cc = root / "compile_commands.json"
        cc.write_text(json.dumps([
            {"file": str(root / "libs/L0_core/src/a.cpp"), "command": "clang++ -std=c++23 -Wall -Wextra -Wpedantic -Wconversion -fvisibility=hidden -fvisibility-inlines-hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math a.cpp"},
            {"file": str(root / "tests/islwe_tests/u.c"), "command": "clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -fvisibility=hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math u.c"},
            {"file": str(root / "third_party/vendor/zstd/lib/z.c"), "command": "clang -std=c11 -w -fvisibility=hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math z.c"},
            {"file": str(root / "libs/L0_core/src/b.cpp"), "command": "ccache g++-14 -std=c++23 -Wall -Wextra -Wpedantic -Wconversion -fvisibility=hidden -fvisibility-inlines-hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math b.cpp"},
            {"file": str(root / "libs/L0_core/src/c.cpp"), "command": "ccache.exe cl.exe /std:c++latest /O2 /W4 /utf-8 /permissive- /fp:strict c.cpp"},
        ]), encoding="utf-8")
        assert check_compile_commands(cc, root) == [], check_compile_commands(cc, root)
        cc.write_text(json.dumps([
            {"file": str(root / "libs/L0_core/src/a.cpp"), "command": "C:\\cl.exe /O2 /W4 /utf-8 /permissive- a.cpp"},
        ]), encoding="utf-8")
        errs = check_compile_commands(cc, root)
        assert any("/fp:strict" in e for e in errs), errs
        cc.write_text(json.dumps([
            {"file": str(root / "tests/islwe_tests/u.c"), "command": "clang -std=c11 -Wall -Wextra -Wpedantic -fvisibility=hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math u.c"},
        ]), encoding="utf-8")
        errs = check_compile_commands(cc, root)
        assert any("-Wconversion" in e for e in errs), errs
        cc.write_text(json.dumps([
            {"file": str(root / "libs/L0_core/src/a.cpp"), "command": "g++ -std=gnu++23 -Wall -Wextra -Wpedantic -Wconversion -fvisibility=hidden -fvisibility-inlines-hidden -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math a.cpp"},
        ]), encoding="utf-8")
        errs = check_compile_commands(cc, root)
        assert any("-std=c++23" in e for e in errs) and any("gnu++" in e for e in errs), errs
    print("OK: check_hygiene_and_determinism self-test passed.")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--check-compile-commands", type=Path, default=None, help="Verify FP/visibility/warning flags in compile_commands.json")
    ap.add_argument("--self-test", action="store_true", help="Run built-in lint self-tests")
    args = ap.parse_args()
    repo_root = args.repo_root.resolve()

    if args.self_test:
        self_test()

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
                            f"{rel}:{lineno}: authoritative code calls {m_math.group(0).strip()} "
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
