#!/usr/bin/env python3
"""Verify that README.md and docs/STATUS.md match live test counts, lexicon size, and truthfulness rules."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


GATE_LINE_RE = re.compile(r"->\s+Gate\s+(\d+)\s+\([^)]+\):\s+(\d+)/(\d+)\s+assertions passed\s+\((\d+)\s+failures\)")
TOTAL_LINE_RE = re.compile(r"ISLWE Verification Suite:\s+(\d+)/(\d+)\s+assertions passed\s+\((\d+)\s+failures\)")

BANNED_PHRASES = [
    ("native wayland", "Linux backend is XCB-only (runs on X11 and XWayland)"),
    ("hardware gpus in ci", "CI runs Mesa Lavapipe software Vulkan 1.3"),
    ("complete 20-part", "Some specification components are Partial or Library and tests only"),
    ("cryptographically signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("blake3-signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed session replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("multi-threaded simulation", "Authoritative simulation ticks are single-threaded; chunk meshing is multi-threaded"),
    ("clean-room", "Avoid unverified clean-room claims"),
    ("420+", "Use exact Klatt lexicon entry count verified from voice_klatt.cpp"),
]


def count_klatt_lexicon_entries(repo_root: Path) -> int:
    src = (repo_root / "islwe_media" / "src" / "voice_klatt.cpp").read_text(encoding="utf-8")
    m = re.search(r"static constexpr std::array<LexEntry,\s*(\d+)>\s*kLex\s*=", src)
    if m:
        return int(m.group(1))
    start = src.find("kLex")
    if start < 0:
        raise RuntimeError("Could not locate kLex table in islwe_media/src/voice_klatt.cpp")
    brace = src.find("{", start)
    end = src.find("};", brace)
    if brace < 0 or end < 0:
        raise RuntimeError("Could not parse kLex array bounds in voice_klatt.cpp")
    block = src[brace:end]
    return len(re.findall(r'\{\s*"[a-z\'-]+"\s*,', block))


def parse_test_log(log_path: Path) -> tuple[dict[int, int], int]:
    text = log_path.read_text(encoding="utf-8")
    gates: dict[int, int] = {}
    for m in GATE_LINE_RE.finditer(text):
        gate_num = int(m.group(1))
        passed = int(m.group(2))
        total = int(m.group(3))
        failures = int(m.group(4))
        if failures != 0 or passed != total:
            raise RuntimeError(f"Gate {gate_num} had failures in {log_path}: {passed}/{total} ({failures} failures)")
        gates[gate_num] = total
    mt = TOTAL_LINE_RE.search(text)
    if not mt:
        raise RuntimeError(f"Could not locate total assertion summary in {log_path}")
    tot_pass, tot_all, tot_fail = int(mt.group(1)), int(mt.group(2)), int(mt.group(3))
    if tot_fail != 0 or tot_pass != tot_all:
        raise RuntimeError(f"Test suite had failures in {log_path}: {tot_pass}/{tot_all}")
    if sum(gates.values()) != tot_all:
        raise RuntimeError(f"Sum of gate counts ({sum(gates.values())}) != reported total ({tot_all})")
    return gates, tot_all


def fmt_int(n: int) -> str:
    return f"{n:,}"


def verify_readme_counts(readme: str, gates: dict[int, int], total: int, lex_count: int) -> list[str]:
    errors: list[str] = []
    gate_targets = {
        1: "gate_1_crypto_math_config",
        2: "gate_2_spatial_and_predicates",
        3: "gate_3_sdf_surfacenets_portal_lattice",
        4: "gate_4_geology_hydro_gas_structure_dungeons",
        5: "gate_5_ecology_economy_epistemic_realization",
        6: "gate_6_persistence_crash_recovery_sandbox",
        7: "gate_7_media_audio_klatt_bidi",
        8: "gate_8_vulkan_shadowed_ggx_screenshots",
    }
    for g, target in gate_targets.items():
        if g not in gates:
            continue
        expected = fmt_int(gates[g])
        pat = re.compile(rf"\|\s*`{target}`\s*\|[^|]+\|\s*`({re.escape(expected)})`\s*\|")
        if not pat.search(readme):
            errors.append(f"README.md gate table mismatch for {target}: expected `{expected}`")

    if len(gates) == 8:
        tot_str = fmt_int(total)
        headless_str = fmt_int(total - gates[8])
        g8_str = fmt_int(gates[8])
        if f"`{tot_str}`" not in readme:
            errors.append(f"README.md missing total assertion count `{tot_str}`")
        if f"`{headless_str}`" not in readme:
            errors.append(f"README.md missing headless Gates 1-7 assertion count `{headless_str}`")
        if f"`{g8_str}`" not in readme:
            errors.append(f"README.md missing Gate 8 assertion count `{g8_str}`")

    if str(lex_count) not in readme:
        errors.append(f"README.md missing exact Klatt lexicon entry count {lex_count}")
    return errors


def verify_status_counts(status: str, gates: dict[int, int], total: int, lex_count: int) -> list[str]:
    errors: list[str] = []
    if len(gates) == 8:
        tot_str = fmt_int(total)
        if f"`{tot_str}`" not in status:
            errors.append(f"docs/STATUS.md missing total assertion count `{tot_str}`")
    for g, cnt in gates.items():
        s = fmt_int(cnt)
        if f"Gate {g} (`{s}`" not in status:
            errors.append(f"docs/STATUS.md missing `Gate {g} (`{s}`...)` citation")
    if str(lex_count) not in status:
        errors.append(f"docs/STATUS.md missing exact Klatt lexicon entry count {lex_count}")
    return errors


def verify_banned_phrases(repo_root: Path) -> list[str]:
    errors: list[str] = []
    docs = [
        repo_root / "README.md",
        repo_root / "docs" / "STATUS.md",
        repo_root / "docs" / "ARCHITECTURE.md",
        repo_root / "docs" / "CONTROLS.md",
        repo_root / "docs" / "REPLAY_FORMAT.md",
        repo_root / "CHANGELOG.md",
    ]
    for path in docs:
        if not path.exists():
            continue
        lines = path.read_text(encoding="utf-8").splitlines()
        for idx, line in enumerate(lines, start=1):
            low = line.lower()
            for phrase, reason in BANNED_PHRASES:
                if phrase in low:
                    # Allow explicit negative disclosures like "no native Wayland" or "not cryptographically signed"
                    if re.search(rf"\b(no|not|without|rather than|replaced|removed)\b[^.\n]{{0,32}}{re.escape(phrase)}", low):
                        continue
                    errors.append(f"{path.relative_to(repo_root)}:{idx}: banned phrase '{phrase}' ({reason})")
    return errors


def verify_version_sync(repo_root: Path) -> list[str]:
    errors: list[str] = []
    cmake = (repo_root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(ISLWE\s+VERSION\s+(\d+\.\d+\.\d+)", cmake)
    if not m:
        return ["Could not parse project(ISLWE VERSION ...) from CMakeLists.txt"]
    ver = m.group(1)
    readme = (repo_root / "README.md").read_text(encoding="utf-8")
    if f"`{ver}`" not in readme:
        errors.append(f"README.md does not mention CMake version `{ver}`")
    changelog = (repo_root / "CHANGELOG.md").read_text(encoding="utf-8")
    if f"## [{ver}]" not in changelog:
        errors.append(f"CHANGELOG.md missing heading `## [{ver}]`")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--test-log", type=Path, required=True, help="Path to captured islwe_tests stdout")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    lex_count = count_klatt_lexicon_entries(repo_root)
    gates, total = parse_test_log(args.test_log)

    readme = (repo_root / "README.md").read_text(encoding="utf-8")
    status = (repo_root / "docs" / "STATUS.md").read_text(encoding="utf-8")

    errors: list[str] = []
    errors.extend(verify_readme_counts(readme, gates, total, lex_count))
    errors.extend(verify_status_counts(status, gates, total, lex_count))
    errors.extend(verify_banned_phrases(repo_root))
    errors.extend(verify_version_sync(repo_root))

    if errors:
        print("Documentation drift / truthfulness check FAILED:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    print(
        f"OK: verified {len(gates)} gates ({fmt_int(total)} assertions), "
        f"Klatt lexicon ({lex_count} entries), version sync, and banned-phrase audit."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
