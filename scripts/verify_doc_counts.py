#!/usr/bin/env python3
"""Verify doc assertion counts, § citations, Part 13 recipe count, version sync, and truthfulness rules."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path


GATE_LINE_RE = re.compile(
    r"->\s+Gate\s+(\d+)\s+\([^)]+\):\s+(\d+)/(\d+)\s+assertions passed"
    r"(?:\s+across\s+(\d+)\s+distinct check sites)?\s+\((\d+)\s+failures\)"
)
TOTAL_LINE_RE = re.compile(
    r"ISLWE Verification Suite:\s+(\d+)/(\d+)\s+assertions passed"
    r"(?:\s+across\s+(\d+)\s+distinct check sites)?\s+\((\d+)\s+failures\)"
)
SPEC_CITE_RE = re.compile(r"§(\d+(?:\.\d+)*)")

BANNED_PHRASES = [
    ("hardware gpus in ci", "CI runs Mesa Lavapipe software Vulkan 1.3"),
    ("complete 20-part", "Physical Linux desktop/audio/gamepad auditioning remains outside automated CI"),
    ("cryptographically signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("blake3-signed", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed session replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("signed replay", "Replays use unkeyed BLAKE3 checksums, not signatures"),
    ("clean-room", "Avoid unverified clean-room claims"),
    ("420+", "Use exact Klatt lexicon entry count verified from voice_klatt.cpp"),
    ("zero third-party c/c++", "Align dependency claim with README: no third-party engine/middleware libraries"),
    ("zero external third-party c/c++", "Align dependency claim with README: no third-party engine/middleware libraries"),
    ("author-curated", "Klatt lexicon provenance is unconfirmed; use 'provenance unconfirmed'"),
    ("clearing 60 fps on integrated graphics", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("clearing `60 fps` on igpu", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("60+ fps` on integrated gpus", "Static-scene GPU timestamp is not 60 FPS gameplay"),
    ("57.3 ms", "Contradicted by local ci_benchmarks.json (117-149 ms, ok=false)"),
    ("complete uax #9", "Do not claim complete UAX #9 until full X1-X10 + isolates + conformance vectors are verified"),
]


def count_klatt_lexicon_entries(repo_root: Path) -> int:
    src = (repo_root / "islwe_media" / "src" / "voice_klatt.cpp").read_text(encoding="utf-8")
    m = re.search(r"static constexpr std::array<LexEntry,\s*(\d+)>\s*k(?:Klatt)?Lex(?:icon)?\s*=", src)
    if m:
        return int(m.group(1))
    start = src.find("kKlattLexicon")
    if start < 0:
        start = src.find("kLex")
    if start < 0:
        raise RuntimeError("Could not locate kKlattLexicon/kLex table in islwe_media/src/voice_klatt.cpp")
    brace = src.find("{", start)
    end = src.find("};", brace)
    if brace < 0 or end < 0:
        raise RuntimeError("Could not parse kLex array bounds in voice_klatt.cpp")
    block = src[brace:end]
    return len(re.findall(r'\{\s*"[a-z\'-]+"\s*,', block))


def count_part13_recipes(repo_root: Path) -> int:
    src = (repo_root / "islwe_media" / "src" / "geometry_assets.cpp").read_text(encoding="utf-8")
    start = src.find("canonical_subject_recipes()")
    if start < 0:
        raise RuntimeError("Could not locate canonical_subject_recipes() in geometry_assets.cpp")
    brace = src.find("kRecipes = {", start)
    end = src.find("};", brace)
    if brace < 0 or end < 0:
        raise RuntimeError("Could not parse kRecipes table in geometry_assets.cpp")
    block = src[brace:end]
    return len(re.findall(r"\{\s*AssetFamily::\w+\s*,", block))


def parse_spec_headings(spec_path: Path) -> set[str]:
    spec = spec_path.read_text(encoding="utf-8")
    headings: set[str] = set()
    for line in spec.splitlines():
        m = re.match(r"^#{1,4}\s+(.*)$", line)
        if not m:
            continue
        title = m.group(1).strip()
        sm = re.match(r"^(\d+(?:\.\d+)*)\b", title)
        if sm:
            headings.add(sm.group(1))
        pm = re.match(r"^Part\s+(\d+)\b", title)
        if pm:
            headings.add(pm.group(1))
    return headings


def verify_spec_citations(repo_root: Path) -> tuple[int, list[str]]:
    headings = parse_spec_headings(repo_root / "SPECIFICATION.md")
    draft_spec = repo_root / "SPECIFICATION-3.0.3.md"
    draft_headings = parse_spec_headings(draft_spec) if draft_spec.is_file() else headings
    ignored_root_files = {
        "SESSION_STATE.md",
        "islwe_monolithic_specification_v3_0_2.md",
        "UPG_ISLWE_Monolithic_Specification_v2.2.1.md",
    }
    errors: list[str] = []
    total_cites = 0
    exts = {".cpp", ".hpp", ".h", ".c", ".md", ".cmake", ".py", ".txt"}
    for path in sorted(repo_root.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(repo_root).as_posix()
        if rel.startswith(("build/", ".git/", "docs/images/")) or rel in ignored_root_files:
            continue
        if path.suffix.lower() not in exts:
            continue
        active_headings = draft_headings if rel == "SPECIFICATION-3.0.3.md" else headings
        text = path.read_text(encoding="utf-8", errors="replace")
        for idx, line in enumerate(text.splitlines(), start=1):
            for m in SPEC_CITE_RE.finditer(line):
                sec = m.group(1)
                total_cites += 1
                if sec not in active_headings:
                    errors.append(f"{rel}:{idx}: unresolved specification citation §{sec}")
    return total_cites, errors


def parse_test_log(log_path: Path) -> tuple[dict[int, int], dict[int, int], int, int]:
    text = log_path.read_text(encoding="utf-8")
    gates: dict[int, int] = {}
    sites: dict[int, int] = {}
    for m in GATE_LINE_RE.finditer(text):
        gate_num = int(m.group(1))
        passed = int(m.group(2))
        total = int(m.group(3))
        gate_sites = int(m.group(4)) if m.group(4) is not None else 0
        failures = int(m.group(5))
        if failures != 0 or passed != total or total == 0:
            raise RuntimeError(
                f"Gate {gate_num} invalid or failed in {log_path}: {passed}/{total} ({failures} failures)"
            )
        gates[gate_num] = total
        sites[gate_num] = gate_sites
    mt = TOTAL_LINE_RE.search(text)
    if not mt:
        raise RuntimeError(f"Could not locate total assertion summary in {log_path}")
    tot_pass, tot_all = int(mt.group(1)), int(mt.group(2))
    tot_sites = int(mt.group(3)) if mt.group(3) is not None else sum(sites.values())
    tot_fail = int(mt.group(4))
    if tot_fail != 0 or tot_pass != tot_all or tot_all == 0:
        raise RuntimeError(f"Test suite had failures in {log_path}: {tot_pass}/{tot_all}")
    if sum(gates.values()) != tot_all:
        raise RuntimeError(f"Sum of gate counts ({sum(gates.values())}) != reported total ({tot_all})")
    return gates, sites, tot_all, tot_sites


def verify_conformance_rollup(repo_root: Path) -> list[str]:
    path = repo_root / "docs" / "CONFORMANCE.md"
    if not path.is_file():
        return ["docs/CONFORMANCE.md is missing"]
    text = path.read_text(encoding="utf-8")
    rows: list[tuple[str, list[int]]] = []
    pat = re.compile(
        r"^\| (Part A.*|Appendix \d|\*\*Total\*\*) \| [^|]+ \| "
        r"\**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \| \**(\d+)\** \|$"
    )
    allowed_statuses = {"verified", "implemented", "closed-spec", "owner-decision", "open"}
    status_order = ["verified", "implemented", "closed-spec", "owner-decision", "open"]
    sec_counts: dict[str, dict[str, int]] = {}
    cur_sec: str | None = None
    errors: list[str] = []
    for idx, line in enumerate(text.splitlines(), start=1):
        if line.startswith("## Part A"):
            cur_sec = "Part A"
        elif sm := re.match(r"^## (Appendix \d+)", line):
            cur_sec = sm.group(1)
        m = pat.match(line)
        if m:
            rows.append((m.group(1), [int(m.group(i)) for i in range(2, 8)]))
            continue
        rm = re.match(r"^\|\s*(A-\d+|AP\d+-[^|]+)\s*\|[^|]+\|([^|]+)\|\s*`([^`]+)`\s*\|", line)
        if rm:
            st = rm.group(3)
            if st not in allowed_statuses:
                errors.append(
                    f"docs/CONFORMANCE.md:{idx}: invalid Rule 17 status `{st}` "
                    f"(allowed: {sorted(allowed_statuses)})"
                )
            elif cur_sec is not None:
                wm = re.search(r"\(`(\d+)` items\)", rm.group(2))
                w = int(wm.group(1)) if wm else 1
                sec_counts.setdefault(cur_sec, {k: 0 for k in status_order})[st] += w
    if len(rows) != 10:
        errors.append(f"docs/CONFORMANCE.md expected 10 rollup rows, found {len(rows)}")
        return errors
    for name, nums in rows:
        if nums[0] != sum(nums[1:]):
            errors.append(f"docs/CONFORMANCE.md row '{name}' total {nums[0]} != sum({nums[1:]})")
        sec_key = "Part A" if name.startswith("Part A") else (name if name.startswith("Appendix ") else None)
        if sec_key and sec_key in sec_counts:
            actual_vec = [sum(sec_counts[sec_key].values())] + [sec_counts[sec_key][k] for k in status_order]
            if nums != actual_vec:
                errors.append(f"docs/CONFORMANCE.md rollup '{name}' {nums} != row-summed {actual_vec}")
    tot = [sum(r[1][i] for r in rows[:-1]) for i in range(6)]
    if tot != rows[-1][1]:
        errors.append(f"docs/CONFORMANCE.md Total row {rows[-1][1]} != column sum {tot}")
    return errors


def fmt_int(n: int) -> str:
    return f"{n:,}"


def verify_readme_counts(readme: str, gates: dict[int, int], total: int, lex_count: int, recipe_count: int) -> list[str]:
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
        pat = re.compile(rf"\|\s*`{target}`\s*\|[^|]+\|(?:[^|]+\|)?\s*`({re.escape(expected)})`\s*\|")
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
    if f"{recipe_count} 3D subject" not in readme and f"{recipe_count} procedural 3D" not in readme and f"{recipe_count} canonical" not in readme:
        errors.append(f"README.md missing exact Part 13 recipe count ({recipe_count})")
    return errors


def verify_status_counts(status: str, gates: dict[int, int], total: int, lex_count: int, recipe_count: int) -> list[str]:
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
    if str(recipe_count) not in status:
        errors.append(f"docs/STATUS.md missing exact Part 13 recipe count {recipe_count}")
    return errors


def verify_spec_recipe_count(repo_root: Path, recipe_count: int) -> list[str]:
    spec = (repo_root / "SPECIFICATION.md").read_text(encoding="utf-8")
    errors: list[str] = []
    if f"Part 13 — Deterministic Non-ML Procedural 3D Asset ({recipe_count} Recipes)" not in spec:
        errors.append(f"SPECIFICATION.md Part 13 heading does not match {recipe_count} Recipes")
    if f"## 13.2 Embedded Catalog of All {recipe_count} Canonical 3D Subject Recipes" not in spec:
        errors.append(f"SPECIFICATION.md §13.2 heading does not match {recipe_count} Canonical 3D Subject Recipes")
    return errors


def verify_banned_phrases(repo_root: Path) -> list[str]:
    errors: list[str] = []
    docs = [
        repo_root / "README.md",
        repo_root / "SPECIFICATION.md",
        repo_root / "CONTRIBUTING.md",
        repo_root / "SECURITY.md",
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
    major_minor = ".".join(ver.split(".")[:2])
    readme = (repo_root / "README.md").read_text(encoding="utf-8")
    if f"`{ver}`" not in readme:
        errors.append(f"README.md does not mention CMake version `{ver}`")
    changelog = (repo_root / "CHANGELOG.md").read_text(encoding="utf-8")
    if f"## [{ver}]" not in changelog:
        errors.append(f"CHANGELOG.md missing heading `## [{ver}]`")
    types_hpp = (repo_root / "islwe_core" / "include" / "islwe" / "core" / "types.hpp").read_text(encoding="utf-8")
    if re.search(r'#\s*define\s+ISLWE_VERSION_STRING\s+"', types_hpp):
        errors.append("islwe_core/include/islwe/core/types.hpp must not define a fallback ISLWE_VERSION_STRING literal")
    security_md = (repo_root / "SECURITY.md").read_text(encoding="utf-8")
    if f"`{major_minor}.x`" not in security_md:
        errors.append(f"SECURITY.md does not list supported release line `{major_minor}.x`")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--test-log", type=Path, default=None, help="Path to captured islwe_tests stdout")
    ap.add_argument("--skip-version-check", action="store_true", help="Skip version sync check during intermediate commits")
    args = ap.parse_args()

    repo_root = args.repo_root.resolve()
    lex_count = count_klatt_lexicon_entries(repo_root)
    recipe_count = count_part13_recipes(repo_root)

    errors: list[str] = []
    cite_count, cite_errors = verify_spec_citations(repo_root)
    errors.extend(cite_errors)
    errors.extend(verify_spec_recipe_count(repo_root, recipe_count))
    errors.extend(verify_banned_phrases(repo_root))
    errors.extend(verify_conformance_rollup(repo_root))
    if not args.skip_version_check:
        errors.extend(verify_version_sync(repo_root))

    for helper in ("check_hygiene_and_determinism.py", "sync_spec.py"):
        helper_path = repo_root / "scripts" / helper
        if helper_path.is_file():
            cmd = [sys.executable, str(helper_path), "--repo-root", str(repo_root)]
            if helper == "sync_spec.py":
                cmd.append("--check")
            res = subprocess.run(cmd, capture_output=True, text=True, check=False)
            if res.returncode != 0:
                errors.append(res.stderr.strip() or f"{helper} failed with exit code {res.returncode}")

    bench_data = repo_root / "docs" / "benchmarks" / "ci_benchmarks.json"
    if bench_data.exists():
        res = subprocess.run(
            [
                sys.executable,
                str(repo_root / "scripts" / "generate_bench_table.py"),
                "--check",
                "--data",
                str(bench_data),
                "--readme",
                str(repo_root / "README.md"),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        if res.returncode != 0:
            errors.append(res.stderr.strip() or "README.md benchmark table drifted from docs/benchmarks/ci_benchmarks.json")
    else:
        errors.append("docs/benchmarks/ci_benchmarks.json is missing")

    gates: dict[int, int] = {}
    sites: dict[int, int] = {}
    total = 0
    total_sites = 0
    if args.test_log is not None:
        gates, sites, total, total_sites = parse_test_log(args.test_log)
        readme = (repo_root / "README.md").read_text(encoding="utf-8")
        status = (repo_root / "docs" / "STATUS.md").read_text(encoding="utf-8")
        errors.extend(verify_readme_counts(readme, gates, total, lex_count, recipe_count))
        errors.extend(verify_status_counts(status, gates, total, lex_count, recipe_count))

    if errors:
        print("Documentation drift / truthfulness check FAILED:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    gate_summary = (
        f"{len(gates)} gates ({fmt_int(total)} assertions / {fmt_int(total_sites)} check sites), " if gates else ""
    )
    print(
        f"OK: verified {gate_summary}{cite_count} § citations, Part 13 ({recipe_count} recipes), "
        f"Klatt lexicon ({lex_count} entries), CONFORMANCE rollup, spec sync, hygiene lint, version sync, "
        f"and banned-phrase audit."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
