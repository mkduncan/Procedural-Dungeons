#!/usr/bin/env python3
"""Enforce the CI budget rules, required branch-protection check names, and retired-counter removal."""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path

REQUIRED_PROTECTION_CHECKS = (
    "Cross-Compiler Determinism (MSVC vs GCC vs Clang)",
    "Cross-Config Determinism (Dev == Release == Determinism == Headless)",
    "Format & Static Analysis (clang-format-18 / clang-tidy-18)",
    "Linux x64 (Clang 18 ASan + LSan + UBSan + Fuzzers)",
    "Linux x64 (Clang 18 Determinism)",
    "Linux x64 (Clang 18 LLVM Source Coverage)",
    "Linux x64 (Clang 18 ThreadSanitizer)",
    "Linux x64 (GCC 14 Determinism)",
    "Windows x64 (MSVC Determinism)",
)

FULL_SET_ONLY_JOBS = (
    "linux-clang",
    "linux-sanitizers",
    "linux-tsan",
    "cross-config-determinism",
    "linux-coverage",
    "linux-arm64",
    "verify-233-regressions",
    "many-seeds",
    "play-loop-bench",
    "cross-compiler-determinism",
)

REQUIRED_PR_TYPES = ("opened", "synchronize", "reopened", "ready_for_review")

REQUIRED_BUDGET_MARKERS = (
    "--verify-budgets",
    "check_budget_json.py",
    "generate_bench_table.py --compare-current",
    "compare_play_loop_bench.py",
)

JOB_HEADER_RE = re.compile(r"^  ([A-Za-z0-9_-]+):\s*(?:#.*)?$")
JOB_NAME_RE = re.compile(r'^    name:\s*"?(.+?)"?\s*$')
JOB_IF_RE = re.compile(r"^    if:\s*(.+?)\s*$")


def _parse_jobs(text: str) -> dict[str, list[str]]:
    jobs: dict[str, list[str]] = {}
    in_jobs = False
    cur: str | None = None
    for line in text.splitlines():
        if re.match(r"^jobs:\s*(?:#.*)?$", line):
            in_jobs = True
            cur = None
            continue
        if in_jobs and line and not line[0].isspace() and not line.startswith("#"):
            in_jobs = False
            cur = None
            continue
        if not in_jobs:
            continue
        m = JOB_HEADER_RE.match(line)
        if m:
            cur = m.group(1)
            jobs[cur] = []
            continue
        if cur is not None:
            jobs[cur].append(line)
    return jobs


def _job_field(lines: list[str], regex: re.Pattern[str]) -> str:
    for line in lines:
        m = regex.match(line)
        if m:
            return m.group(1).strip()
    return ""


def check_ci_budget(repo_root: Path, *, ci_yml_path: Path | None = None) -> list[str]:
    errors: list[str] = []
    ci_path = ci_yml_path if ci_yml_path is not None else (repo_root / ".github" / "workflows" / "ci.yml")
    if not ci_path.is_file():
        return [f"Missing workflow file: {ci_path}"]
    text = ci_path.read_text(encoding="utf-8")

    # 1. pull_request trigger types
    m_pr = re.search(r"(?ms)^  pull_request:\s*\n((?:    .+\n?)*)", text)
    if not m_pr:
        errors.append("ci.yml: missing pull_request trigger block")
    else:
        pr_block = m_pr.group(1)
        m_types = re.search(r"types:\s*\[([^\]]+)\]", pr_block)
        if not m_types:
            errors.append("ci.yml: pull_request trigger missing 'types: [opened, synchronize, reopened, ready_for_review]'")
        else:
            actual_types = {t.strip() for t in m_types.group(1).split(",") if t.strip()}
            missing_types = [t for t in REQUIRED_PR_TYPES if t not in actual_types]
            if missing_types:
                errors.append(f"ci.yml: pull_request trigger missing event type(s): {', '.join(missing_types)}")

    # 2. permissions: actions: read and ci-plan job
    if not re.search(r"(?m)^  actions:\s*read\s*$", text):
        errors.append("ci.yml: top-level permissions must include 'actions: read' for same-tree dedup")

    jobs = _parse_jobs(text)
    if "ci-plan" not in jobs:
        errors.append("ci.yml: missing 'ci-plan' job")

    # 3. All 9 required branch-protection check names unchanged
    names = {_job_field(lines, JOB_NAME_RE) for lines in jobs.values()}
    for req in REQUIRED_PROTECTION_CHECKS:
        if req not in names:
            errors.append(f"ci.yml: missing required branch-protection check name {req!r}")

    # 4. Full-set-only jobs gated by !draft, skip_same_tree, docs_only; draft PR <= 5 jobs
    for jid in FULL_SET_ONLY_JOBS:
        if jid not in jobs:
            errors.append(f"ci.yml: expected job '{jid}' not found")
            continue
        cond = _job_field(jobs[jid], JOB_IF_RE)
        if "!github.event.pull_request.draft" not in cond:
            errors.append(f"ci.yml job '{jid}': condition must gate drafts with '!github.event.pull_request.draft' (got {cond!r})")
        if "needs.ci-plan.outputs.skip_same_tree != 'true'" not in cond:
            errors.append(f"ci.yml job '{jid}': condition must check skip_same_tree != 'true' (got {cond!r})")
        if "needs.ci-plan.outputs.docs_only != 'true'" not in cond:
            errors.append(f"ci.yml job '{jid}': condition must check docs_only != 'true' (got {cond!r})")

    draft_jobs = []
    for jid, jlines in jobs.items():
        cond = _job_field(jlines, JOB_IF_RE)
        if "!github.event.pull_request.draft" not in cond:
            draft_jobs.append(jid)
    if len(draft_jobs) > 5:
        errors.append(f"ci.yml: draft PRs would run {len(draft_jobs)} jobs (> 5 budget): {', '.join(draft_jobs)}")

    # 5. Retired Windows meshing streak script removed and unreferenced
    if (repo_root / "scripts" / "compute_windows_mesh_streak.py").exists():
        errors.append("scripts/compute_windows_mesh_streak.py must be deleted (streak counter retired)")
    if "compute_windows_mesh_streak.py" in text:
        errors.append("ci.yml: must not reference retired compute_windows_mesh_streak.py")

    # 6. Performance budget gates remain present
    for marker in REQUIRED_BUDGET_MARKERS:
        if marker not in text:
            errors.append(f"ci.yml: missing required performance budget gate marker {marker!r}")

    # 7. Disallow non-existent GitHub Actions context property runner.home (use runner.temp)
    if "runner.home" in text:
        errors.append("ci.yml: invalid context 'runner.home' (use runner.temp for ccache paths)")

    return errors


def _make_valid_ci_yaml() -> str:
    lines = [
        "name: CI",
        "on:",
        "  pull_request:",
        "    types: [opened, synchronize, reopened, ready_for_review]",
        "permissions:",
        "  contents: read",
        "  actions: read",
        "jobs:",
        "  ci-plan:",
        '    name: "CI Execution Plan"',
        "    runs-on: ubuntu-24.04",
        "  format-and-tidy:",
        '    name: "Format & Static Analysis (clang-format-18 / clang-tidy-18)"',
        "    if: needs.ci-plan.outputs.skip_same_tree != 'true'",
        "  windows-msvc:",
        '    name: "Windows x64 (MSVC Determinism)"',
        "    if: needs.ci-plan.outputs.skip_same_tree != 'true' && needs.ci-plan.outputs.docs_only != 'true'",
        "    run: islwe_game --verify-budgets && python scripts/check_budget_json.py x && python scripts/generate_bench_table.py --compare-current x",
        "  linux-gcc:",
        '    name: "Linux x64 (GCC 14 Determinism)"',
        "    if: needs.ci-plan.outputs.skip_same_tree != 'true' && needs.ci-plan.outputs.docs_only != 'true'",
    ]
    full_names = {
        "linux-clang": "Linux x64 (Clang 18 Determinism)",
        "linux-sanitizers": "Linux x64 (Clang 18 ASan + LSan + UBSan + Fuzzers)",
        "linux-tsan": "Linux x64 (Clang 18 ThreadSanitizer)",
        "cross-config-determinism": "Cross-Config Determinism (Dev == Release == Determinism == Headless)",
        "linux-coverage": "Linux x64 (Clang 18 LLVM Source Coverage)",
        "linux-arm64": "Linux ARM64 (GCC 14 Determinism)",
        "verify-233-regressions": "Regression Guard (Revert 2.3.3 Fixes -> Expect 3.27 & 3.28 Fail)",
        "many-seeds": "Tests over 200 Seeds (GCC 14 x64)",
        "play-loop-bench": "Play-Loop Benchmark (600-Frame Same-Job 1.25x Gate)",
        "cross-compiler-determinism": "Cross-Compiler Determinism (MSVC vs GCC vs Clang)",
    }
    for jid in FULL_SET_ONLY_JOBS:
        lines.extend(
            [
                f"  {jid}:",
                f'    name: "{full_names[jid]}"',
                "    if: (github.event_name != 'pull_request' || !github.event.pull_request.draft) && needs.ci-plan.outputs.skip_same_tree != 'true' && needs.ci-plan.outputs.docs_only != 'true'",
            ]
        )
        if jid == "play-loop-bench":
            lines.append("    run: python3 scripts/compare_play_loop_bench.py --self-test")
    return "\n".join(lines) + "\n"


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        wf_dir = root / ".github" / "workflows"
        wf_dir.mkdir(parents=True)
        ci = wf_dir / "ci.yml"
        valid = _make_valid_ci_yaml()

        # Positive case
        ci.write_text(valid, encoding="utf-8")
        assert check_ci_budget(root) == [], check_ci_budget(root)

        # Negative 1: missing ready_for_review
        ci.write_text(valid.replace(", ready_for_review", ""), encoding="utf-8")
        assert any("ready_for_review" in e for e in check_ci_budget(root))

        # Negative 2: renamed required branch-protection check
        ci.write_text(valid.replace("Linux x64 (Clang 18 ThreadSanitizer)", "Linux TSan"), encoding="utf-8")
        assert any("ThreadSanitizer" in e for e in check_ci_budget(root))

        # Negative 3: >5 draft jobs (remove draft gate from linux-clang + linux-arm64)
        bad_draft = valid.replace(
            "  linux-clang:\n    name: \"Linux x64 (Clang 18 Determinism)\"\n    if: (github.event_name != 'pull_request' || !github.event.pull_request.draft) && ",
            "  linux-clang:\n    name: \"Linux x64 (Clang 18 Determinism)\"\n    if: ",
        ).replace(
            "  linux-arm64:\n    name: \"Linux ARM64 (GCC 14 Determinism)\"\n    if: (github.event_name != 'pull_request' || !github.event.pull_request.draft) && ",
            "  linux-arm64:\n    name: \"Linux ARM64 (GCC 14 Determinism)\"\n    if: ",
        )
        ci.write_text(bad_draft, encoding="utf-8")
        errs = check_ci_budget(root)
        assert any("> 5 budget" in e for e in errs), errs

        # Negative 4: reintroduced compute_windows_mesh_streak.py reference and file
        ci.write_text(valid + "    # compute_windows_mesh_streak.py\n", encoding="utf-8")
        assert any("compute_windows_mesh_streak.py" in e for e in check_ci_budget(root))
        (root / "scripts").mkdir(parents=True)
        (root / "scripts" / "compute_windows_mesh_streak.py").write_text("# back\n", encoding="utf-8")
        ci.write_text(valid, encoding="utf-8")
        assert any("must be deleted" in e for e in check_ci_budget(root))
        (root / "scripts" / "compute_windows_mesh_streak.py").unlink()

        # Negative 5: removed budget gate
        ci.write_text(valid.replace("compare_play_loop_bench.py", "removed.py"), encoding="utf-8")
        assert any("compare_play_loop_bench.py" in e for e in check_ci_budget(root))

        # Negative 6: invalid runner.home context
        ci.write_text(valid + "    # CCACHE_DIR: ${{ runner.home }}/.cache/ccache\n", encoding="utf-8")
        assert any("runner.home" in e for e in check_ci_budget(root))

    print("OK: check_ci_budget.py --self-test passed (positive + 6 negative checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    errors = check_ci_budget(args.repo_root.resolve())
    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1
    print("OK: CI budget rules, 9 required check names, draft <= 5 job cap, retired-counter removal, and budget gates verified.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
