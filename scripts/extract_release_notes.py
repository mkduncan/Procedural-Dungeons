#!/usr/bin/env python3
"""Extract and validate release notes for a specific version from CHANGELOG.md."""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
CI_URL_RE = re.compile(r"https://github\.com/[^/\s]+/[^/\s]+/actions/runs/\d+")
PCT_RE = re.compile(r"\b\d+(?:\.\d+)?%")
TIMING_RE = re.compile(r"\b\d[\d,]*(?:\.\d+)?\s*(?:ms|µs|us)\b")
PLACEHOLDER_RE = re.compile(r"\b(?:TBD|TODO|FIXME|PENDING_CI)\b|\?\?\?", re.IGNORECASE)
MOJIBAKE_TOKENS = (
    "\u00e2\u20ac\u2014",  # â€”
    "\u00e2\u20ac\u201c",  # â€“
    "\u00e2\u20ac\u02dc",  # â€˜
    "\u00e2\u20ac\u2122",  # â€™
    "\u00e2\u20ac\u0153",  # â€œ
    "\u00e2\u20ac\u009d",  # â€
    "\u00e2\u2020\u2019",  # â†’
    "\u00c3\u2014",        # Ã—
    "\u00c2\u00b5",        # Âµ
    "\u00c2\u00a7",        # Â§
    "\u00c2\u00b1",        # Â±
    "\u00c2\u00b0",        # Â°
    "\u00c3\u00a9",        # Ã©
    "\u00ef\u00bf\u00bd",
    "\ufffd",
)
REQUIRED_TARGETS = ("windows_msvc", "linux_gcc", "linux_clang", "linux_arm64")
TARGET_LABELS = {
    "windows_msvc": "Windows x64 (MSVC)",
    "linux_gcc": "Linux x64 (GCC 14)",
    "linux_clang": "Linux x64 (Clang 18)",
    "linux_arm64": "Linux ARM64 (GCC 14)",
}


def extract_version_notes(
    changelog_text: str,
    version: str,
    *,
    require_date: bool = False,
    expect_date: str | None = None,
) -> tuple[str, str]:
    ver = version.lstrip("v")
    if ver.lower() == "unreleased":
        raise RuntimeError("Cannot extract release notes for [Unreleased]")
    lines = changelog_text.splitlines()
    start_idx = None
    heading_date = ""
    pat = re.compile(rf"^##\s+\[{re.escape(ver)}\](?:\s*-\s*(.*))?$")
    for idx, line in enumerate(lines):
        m = pat.match(line.strip())
        if m:
            start_idx = idx + 1
            heading_date = (m.group(1) or "").strip()
            break
    if start_idx is None:
        raise RuntimeError(f"Version [{ver}] not found in CHANGELOG.md")
    if require_date and not DATE_RE.match(heading_date):
        raise RuntimeError(f"CHANGELOG.md section [{ver}] must carry a YYYY-MM-DD date (got {heading_date!r})")
    if expect_date:
        if not DATE_RE.match(expect_date):
            raise RuntimeError(f"Invalid --expect-date format (expected YYYY-MM-DD, got {expect_date!r})")
        if heading_date != expect_date:
            raise RuntimeError(
                f"CHANGELOG.md section [{ver}] date {heading_date!r} does not match expected UTC publication date {expect_date!r}"
            )

    body: list[str] = []
    for line in lines[start_idx:]:
        if line.startswith("## [") or re.match(r"^\[[^\]]+\]:\s+https?://", line):
            break
        body.append(line)

    while body and not body[0].strip():
        body.pop(0)
    while body and not body[-1].strip():
        body.pop()
    if not body:
        raise RuntimeError(f"CHANGELOG.md section [{ver}] body is empty")

    header = f"# Procedural-Dungeons v{ver} ({heading_date})\n" if heading_date else f"# Procedural-Dungeons v{ver}\n"
    return header + "\n" + "\n".join(body) + "\n", heading_date


def fmt_us(val: int | float) -> str:
    v = float(val)
    if v >= 1000.0:
        return f"`{v / 1000.0:.2f} ms` (`{int(round(v)):,} µs`)"
    return f"`{int(round(v)):,} µs`"


def render_evidence_block(
    ci_run_url: str,
    ci_commit: str,
    ci_jobs: str,
    coverage: dict | None,
    timings: dict | None,
    tagged_commit: str = "",
) -> str:
    lines = ["", "## Tagged-Commit Verification Evidence (Automated)", ""]
    if not ci_run_url or not CI_URL_RE.fullmatch(ci_run_url.strip()):
        raise RuntimeError(f"Invalid or missing --ci-run-url: {ci_run_url!r}")
    if not ci_commit or not re.fullmatch(r"[0-9a-f]{7,40}", ci_commit.strip()):
        raise RuntimeError(f"Invalid or missing --ci-commit: {ci_commit!r}")
    if not ci_jobs or not re.fullmatch(r"\d+/\d+", ci_jobs.strip()):
        raise RuntimeError(f"Invalid or missing --ci-jobs: {ci_jobs!r}")
    passed, total = (int(x) for x in ci_jobs.strip().split("/"))
    if total == 0 or passed != total:
        raise RuntimeError(f"CI run is not fully green: {ci_jobs}")

    t_commit = tagged_commit.strip() if tagged_commit.strip() else ci_commit.strip()
    if t_commit[:12] != ci_commit.strip()[:12]:
        lines.append(f"- **Tagged commit:** `{t_commit[:12]}`")
        lines.append(
            f"- **Full CI run (identical git tree, commit `{ci_commit.strip()[:12]}`, `{ci_jobs.strip()}` PASS):** {ci_run_url.strip()}"
        )
    else:
        lines.append(f"- **Tagged commit:** `{ci_commit.strip()[:12]}`")
        lines.append(f"- **Tagged-commit CI (`{ci_jobs.strip()}` PASS):** {ci_run_url.strip()}")
    if timings is not None:
        if timings.get("four_way_bit_identical") is not True:
            raise RuntimeError("Timing evidence missing four_way_bit_identical == true")
        lines.append("- **Cross-target determinism:** `ALL_FOUR_TARGETS_BIT_IDENTICAL` (MSVC x64, GCC x64, Clang x64, GCC ARM64)")
        suite = timings.get("suite_full")
        if suite and isinstance(suite, dict) and suite.get("assertions") and suite.get("sites"):
            lines.append(f"- **Full 8-gate test suite:** `{int(suite['assertions']):,}` assertions across `{int(suite['sites']):,}` check sites")

    if coverage is not None:
        for k in ("lines_pct", "regions_pct", "functions_pct"):
            if k not in coverage or not PCT_RE.fullmatch(str(coverage[k]).strip()):
                raise RuntimeError(f"Coverage JSON missing valid percentage for {k!r}")
        br = str(coverage.get("branches_pct", "")).strip()
        br_txt = f", branches `{br}`" if br and PCT_RE.fullmatch(br) else ""
        lines.append(
            f"- **LLVM source coverage (Gates 1–7 headless, Clang 18):** lines `{coverage['lines_pct']}`, "
            f"regions `{coverage['regions_pct']}`, functions `{coverage['functions_pct']}`{br_txt}"
        )

    if timings is not None:
        targets = timings.get("targets") or {}
        lines.extend([
            "",
            "| Target | Cold `(0,0,0)` LOD0 Mesh | `islwe_bench` 20 Hz Tick (1T / NT) | `--verify-budgets` 20 Hz Tick (4T) | 48 kHz Audio Block |",
            "| :--- | :---: | :---: | :---: | :---: |",
        ])
        for key in REQUIRED_TARGETS:
            t = targets.get(key)
            if not isinstance(t, dict):
                raise RuntimeError(f"Timing JSON missing target {key!r}")
            for req in ("chunk_lod0_mesh_us", "sim_tick_avg_us", "sim_parallel_tick_avg_us", "verify_sim_tick_avg_us", "audio_block_avg_us"):
                if req not in t or t[req] is None:
                    raise RuntimeError(f"Timing JSON target {key!r} missing field {req!r}")
            vsim = fmt_us(t["verify_sim_tick_avg_us"])
            if t.get("verify_ok") is False:
                vsim += " *(`ok=false`)*"
            lines.append(
                f"| {TARGET_LABELS[key]} | {fmt_us(t['chunk_lod0_mesh_us'])} | "
                f"{fmt_us(t['sim_tick_avg_us'])} / {fmt_us(t['sim_parallel_tick_avg_us'])} | "
                f"{vsim} | {fmt_us(t['audio_block_avg_us'])} |"
            )
    return "\n".join(lines) + "\n"


def check_balanced_backticks(text: str) -> list[str]:
    """Check balanced/uninverted inline backtick spans and fenced code blocks."""
    errs: list[str] = []
    in_fence = False
    fence_char = ""
    fence_len = 0
    fence_start = 0
    for idx, line in enumerate(text.splitlines(), start=1):
        stripped = line.lstrip()
        m_fence = re.match(r"^(`{3,}|~{3,})", stripped)
        if in_fence:
            if m_fence and m_fence.group(1)[0] == fence_char and len(m_fence.group(1)) >= fence_len:
                if stripped[len(m_fence.group(1)):].strip() == "":
                    in_fence = False
            continue
        if m_fence:
            in_fence = True
            fence_char = m_fence.group(1)[0]
            fence_len = len(m_fence.group(1))
            fence_start = idx
            continue
        pos = 0
        spans: list[str] = []
        outside_parts: list[str] = []
        last = 0
        unbalanced = False
        while pos < len(line):
            if line[pos] == "`":
                j = pos
                while j < len(line) and line[j] == "`":
                    j += 1
                n = j - pos
                delim = "`" * n
                end = line.find(delim, j)
                while end != -1:
                    if (end == 0 or line[end - 1] != "`") and (end + n == len(line) or line[end + n] != "`"):
                        break
                    end = line.find(delim, end + 1)
                if end == -1:
                    errs.append(f"Unbalanced backtick code span (opened with {n} backtick(s)) on line {idx}")
                    unbalanced = True
                    break
                outside_parts.append(line[last:pos])
                spans.append(line[pos + n : end])
                last = end + n
                pos = end + n
            else:
                pos += 1
        if not unbalanced:
            outside_parts.append(line[last:])
            outside = "".join(outside_parts)
            if outside.count("**") % 2 != 0:
                errs.append(f"Unbalanced bold marker '**' (possible inverted backtick) on line {idx}")
            for sp in spans:
                if sp.strip() == "**" or sp.startswith("** ") or sp.endswith(" **"):
                    errs.append(f"Inverted backtick wrapping bold marker ({sp[:32]!r}) on line {idx}")
                if "](" in sp and not sp.startswith("http"):
                    errs.append(f"Inverted backtick wrapping markdown link ({sp[:40]!r}) on line {idx}")
    if in_fence:
        errs.append(f"Unclosed fenced code block opened on line {fence_start}")
    return errs


def check_text_hygiene(text: str) -> list[str]:
    """Check control characters, mojibake, and balanced backticks."""
    errs: list[str] = []
    for idx, line in enumerate(text.splitlines(), start=1):
        for col, ch in enumerate(line, start=1):
            cp = ord(ch)
            if (cp < 32 and ch not in ("\t", "\r")) or cp == 127 or (0x80 <= cp <= 0x9F):
                errs.append(f"Unexpected control character U+{cp:04X} on line {idx}:{col}")
        for tok in MOJIBAKE_TOKENS:
            if tok in line:
                errs.append(f"Mis-encoded text {tok!r} on line {idx}")
    errs.extend(check_balanced_backticks(text))
    return errs


def validate_release_notes(notes: str) -> list[str]:
    errs: list[str] = []
    if not CI_URL_RE.search(notes):
        errs.append("Missing GitHub Actions CI run URL")
    if not PCT_RE.search(notes):
        errs.append("Missing coverage percentage figure")
    if not TIMING_RE.search(notes):
        errs.append("Missing timing figure (ms / µs / us)")
    for label in TARGET_LABELS.values():
        if label not in notes:
            errs.append(f"Missing timing row for target '{label}'")
    for idx, line in enumerate(notes.splitlines(), start=1):
        m = PLACEHOLDER_RE.search(line)
        if m:
            errs.append(f"Unresolved placeholder {m.group(0)!r} on line {idx}")
    errs.extend(check_text_hygiene(notes))
    return errs


def run_self_test() -> int:
    sample_cl = "# Changelog\n\n## [Unreleased]\n\n## [9.9.9] - 2026-12-18\n\n- Test item.\n\n## [9.9.8]\n\n- Undated.\n"
    notes, d = extract_version_notes(sample_cl, "v9.9.9", require_date=True, expect_date="2026-12-18")
    assert d == "2026-12-18" and "Test item." in notes

    # Reject mismatched or malformed expected UTC publication date
    try:
        extract_version_notes(sample_cl, "v9.9.9", require_date=True, expect_date="2026-12-19")
        raise AssertionError("Expected mismatched expect_date failure")
    except RuntimeError:
        pass
    try:
        extract_version_notes(sample_cl, "v9.9.9", require_date=True, expect_date="18-12-2026")
        raise AssertionError("Expected malformed expect_date failure")
    except RuntimeError:
        pass

    # Reject undated section
    try:
        extract_version_notes(sample_cl, "v9.9.8", require_date=True)
        raise AssertionError("Expected undated failure")
    except RuntimeError:
        pass

    # Reject raw notes missing figures
    errs = validate_release_notes(notes)
    assert len(errs) >= 3, errs

    cov = {"lines_pct": "90.66%", "regions_pct": "87.47%", "functions_pct": "93.02%", "branches_pct": "76.55%"}
    t_row = {"chunk_lod0_mesh_us": 35000, "sim_tick_avg_us": 58, "sim_parallel_tick_avg_us": 120, "verify_sim_tick_avg_us": 990, "audio_block_avg_us": 12, "verify_ok": True}
    tim = {
        "four_way_bit_identical": True,
        "suite_full": {"assertions": 243198, "sites": 2825},
        "targets": {k: dict(t_row) for k in REQUIRED_TARGETS},
    }
    full = notes + render_evidence_block("https://github.com/o/r/actions/runs/123456", "abcdef1234567", "11/11", cov, tim)
    assert validate_release_notes(full) == [], validate_release_notes(full)

    # Reject placeholder
    bad = full + "\n- Fuzz run: TBD\n"
    assert any("TBD" in e for e in validate_release_notes(bad))

    # Reject control characters and mojibake
    assert any("control character" in e for e in validate_release_notes(full + "\n- Bad\x07char\n"))
    assert any("Mis-encoded" in e for e in validate_release_notes(full + "\n- Bad \u00e2\u20ac\u2014 dash\n"))

    # Balanced backticks: positive cases
    ok_bt = full + "\n- Single `ok`, double ``foo ` bar``.\n\n```text\nliteral ` tick\n```\n"
    assert validate_release_notes(ok_bt) == [], validate_release_notes(ok_bt)

    # Balanced backticks: negative cases (odd span, CHANGELOG.md:35 inverted span, unmatched double, unclosed fence)
    bad_bt_odd = full + "\n- Unclosed `backtick span here\n"
    assert any("Unbalanced backtick" in e for e in validate_release_notes(bad_bt_odd)), validate_release_notes(bad_bt_odd)
    bad_bt_inv = full + "\n- Achieved `**`29/20`** consecutive `main` runs ([`docs/foo.md`](docs/foo.md))`\n"
    assert any("Inverted backtick" in e for e in validate_release_notes(bad_bt_inv)), validate_release_notes(bad_bt_inv)
    bad_bt2 = full + "\n- Unmatched ``double ` span\n"
    assert any("Unbalanced backtick" in e for e in validate_release_notes(bad_bt2)), validate_release_notes(bad_bt2)
    bad_fence = full + "\n```text\nnever closed\n"
    assert any("Unclosed fenced code block" in e for e in validate_release_notes(bad_fence)), validate_release_notes(bad_fence)

    # Reject missing target
    tim_bad = {"four_way_bit_identical": True, "targets": {k: dict(t_row) for k in REQUIRED_TARGETS[:-1]}}
    try:
        render_evidence_block("https://github.com/o/r/actions/runs/123456", "abcdef1", "11/11", cov, tim_bad)
        raise AssertionError("Expected missing target failure")
    except RuntimeError:
        pass

    # Reject missing coverage field
    try:
        render_evidence_block("https://github.com/o/r/actions/runs/123456", "abcdef1", "11/11", {"lines_pct": "90%"}, tim)
        raise AssertionError("Expected missing coverage failure")
    except RuntimeError:
        pass

    # Reject non-green CI jobs
    try:
        render_evidence_block("https://github.com/o/r/actions/runs/123456", "abcdef1", "10/11", cov, tim)
        raise AssertionError("Expected non-green CI failure")
    except RuntimeError:
        pass

    # Same-tree different-commit citation
    same_tree_block = render_evidence_block(
        "https://github.com/o/r/actions/runs/123456",
        "abcdef1234567",
        "13/13",
        cov,
        tim,
        tagged_commit="9876543210fed",
    )
    assert "Tagged commit:** `9876543210fe`" in same_tree_block
    assert "identical git tree, commit `abcdef123456`, `13/13` PASS" in same_tree_block
    assert validate_release_notes(notes + same_tree_block) == []

    print("OK: extract_release_notes.py --self-test passed (all positive and negative checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("version", nargs="?", help="Version or tag (e.g. 3.2.1 or v3.2.1)")
    ap.add_argument("--changelog", type=Path, default=Path("CHANGELOG.md"))
    ap.add_argument("--out", type=Path, default=None, help="Optional output markdown file")
    ap.add_argument("--require-date", action="store_true", help="Fail if CHANGELOG heading lacks YYYY-MM-DD")
    ap.add_argument("--expect-date", default="", help="Fail if CHANGELOG heading date differs from this YYYY-MM-DD UTC date")
    ap.add_argument("--require-figures", action="store_true", help="Fail if CI URL, coverage, timings are missing or placeholders remain")
    ap.add_argument("--ci-run-url", default="", help="Tagged-commit green CI run URL to append")
    ap.add_argument("--ci-commit", default="", help="Commit SHA on which the full CI run executed (7-40 hex chars)")
    ap.add_argument("--tagged-commit", default="", help="Optional tagged commit SHA if different from --ci-commit (same git tree)")
    ap.add_argument("--ci-jobs", default="", help="Passed/total CI jobs (e.g. 11/11)")
    ap.add_argument("--coverage-json", type=Path, default=None, help="JSON file with coverage percentages")
    ap.add_argument("--timing-json", type=Path, default=None, help="JSON file with 4-target timing metrics")
    ap.add_argument("--check-backticks", type=Path, default=None, help="Check a markdown file for unbalanced backticks, control chars, and mojibake")
    ap.add_argument("--self-test", action="store_true", help="Run built-in unit checks and exit")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.check_backticks is not None:
        errs = check_text_hygiene(args.check_backticks.read_text(encoding="utf-8"))
        if errs:
            print(f"ERROR: Text hygiene / backtick check failed for {args.check_backticks}:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1
        print(f"OK: {args.check_backticks} passed backtick parity, control-char, and mojibake checks.")
        return 0
    if not args.version:
        ap.error("version is required unless --self-test is passed")

    notes, _ = extract_version_notes(
        args.changelog.read_text(encoding="utf-8"),
        args.version,
        require_date=args.require_date,
        expect_date=args.expect_date or None,
    )
    if args.ci_run_url or args.coverage_json or args.timing_json:
        cov = json.loads(args.coverage_json.read_text(encoding="utf-8")) if args.coverage_json else None
        tim = json.loads(args.timing_json.read_text(encoding="utf-8")) if args.timing_json else None
        notes += render_evidence_block(args.ci_run_url, args.ci_commit, args.ci_jobs, cov, tim, tagged_commit=args.tagged_commit)

    if args.require_figures:
        errs = validate_release_notes(notes)
        if errs:
            print("ERROR: Release notes validation failed:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1

    if args.out is not None:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(notes, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
