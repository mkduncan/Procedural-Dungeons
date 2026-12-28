#!/usr/bin/env python3
"""Stdlib-only CI guard for resilient apt-get installs and format-and-tidy gating."""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path
from typing import Dict, List

REQUIRED_CI_NEEDS_FORMAT = (
    "windows-msvc",
    "linux-gcc",
    "linux-clang",
    "linux-sanitizers",
    "linux-tsan",
    "cross-config-determinism",
    "linux-coverage",
    "linux-arm64",
    "verify-233-regressions",
    "many-seeds",
    "play-loop-bench",
)

RAW_APT_RE = re.compile(r"\bapt-get\s+(?:update|install)\b")
JOB_HEADER_RE = re.compile(r"^  ([A-Za-z0-9_-]+):\s*(?:#.*)?$")
TIMEOUT_RE = re.compile(r"^\s*timeout-minutes:\s*([0-9]+)\s*(?:#.*)?$")
NEEDS_INLINE_RE = re.compile(r"^    needs:\s*(.+?)\s*(?:#.*)?$")


def _strip_comment(line: str) -> str:
    in_single = False
    in_double = False
    for i, ch in enumerate(line):
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            in_double = not in_double
        elif ch == "#" and not in_single and not in_double:
            return line[:i]
    return line


def _parse_jobs(text: str) -> Dict[str, List[str]]:
    jobs: Dict[str, List[str]] = {}
    in_jobs = False
    cur_job: str | None = None
    for line in text.splitlines():
        if re.match(r"^jobs:\s*(?:#.*)?$", line):
            in_jobs = True
            cur_job = None
            continue
        if in_jobs and line and not line[0].isspace() and not line.startswith("#"):
            in_jobs = False
            cur_job = None
            continue
        if not in_jobs:
            continue
        m = JOB_HEADER_RE.match(line)
        if m:
            cur_job = m.group(1)
            jobs[cur_job] = []
            continue
        if cur_job is not None:
            jobs[cur_job].append(line)
    return jobs


def _parse_needs(job_lines: List[str]) -> List[str]:
    needs: List[str] = []
    i = 0
    while i < len(job_lines):
        line = job_lines[i]
        m = NEEDS_INLINE_RE.match(line)
        if m:
            val = m.group(1).strip()
            if val.startswith("[") and val.endswith("]"):
                inner = val[1:-1]
                needs.extend(p.strip().strip("'\"") for p in inner.split(",") if p.strip())
            elif val:
                needs.append(val.strip("'\""))
            else:
                i += 1
                while i < len(job_lines):
                    lm = re.match(r"^      -\s*([A-Za-z0-9_-]+)\s*(?:#.*)?$", job_lines[i])
                    if not lm:
                        break
                    needs.append(lm.group(1))
                    i += 1
                continue
        i += 1
    return needs


def _split_steps(job_lines: List[str]) -> List[List[str]]:
    steps: List[List[str]] = []
    in_steps = False
    cur: List[str] | None = None
    for line in job_lines:
        if re.match(r"^    steps:\s*(?:#.*)?$", line):
            in_steps = True
            continue
        if in_steps and re.match(r"^    [A-Za-z0-9_-]+:", line):
            if cur is not None:
                steps.append(cur)
                cur = None
            in_steps = False
            continue
        if not in_steps:
            continue
        if line.startswith("      - "):
            if cur is not None:
                steps.append(cur)
            cur = [line]
        elif cur is not None:
            cur.append(line)
    if cur is not None:
        steps.append(cur)
    return steps


def check_workflows_dir(workflows_dir: Path) -> List[str]:
    errors: List[str] = []
    files = sorted(workflows_dir.glob("*.yml"))
    if not files:
        return [f"No workflow YAML files found under {workflows_dir}"]

    for wf in files:
        text = wf.read_text(encoding="utf-8")
        for lineno, line in enumerate(text.splitlines(), 1):
            code = _strip_comment(line)
            if RAW_APT_RE.search(code):
                errors.append(f"{wf.name}:{lineno}: raw apt-get call found; use scripts/apt_install_resilient.sh")

        jobs = _parse_jobs(text)
        for job_name, jlines in jobs.items():
            for idx, step in enumerate(_split_steps(jlines), 1):
                joined = "\n".join(_strip_comment(l) for l in step)
                if not re.search(r"\bbash\s+scripts/apt_install_resilient\.sh\b", joined):
                    continue
                if "--self-test" in joined:
                    continue
                timeout_val: int | None = None
                for sl in step:
                    tm = TIMEOUT_RE.match(sl)
                    if tm:
                        timeout_val = int(tm.group(1))
                        break
                if timeout_val is None:
                    errors.append(
                        f"{wf.name} job '{job_name}' step {idx}: apt_install_resilient.sh missing timeout-minutes"
                    )
                elif timeout_val < 1 or timeout_val > 10:
                    errors.append(
                        f"{wf.name} job '{job_name}' step {idx}: timeout-minutes={timeout_val} must be in [1, 10]"
                    )

        if wf.name == "ci.yml":
            for req_job in REQUIRED_CI_NEEDS_FORMAT:
                if req_job not in jobs:
                    errors.append(f"ci.yml: expected job '{req_job}' not found")
                    continue
                needs = _parse_needs(jobs[req_job])
                if "format-and-tidy" not in needs:
                    errors.append(
                        f"ci.yml job '{req_job}': must declare needs including 'format-and-tidy' (got {needs!r})"
                    )
    return errors


def _make_valid_ci_yaml() -> str:
    lines = [
        "name: CI",
        "jobs:",
        "  format-and-tidy:",
        "    runs-on: ubuntu-24.04",
        "    timeout-minutes: 30",
        "    steps:",
        "      - name: Install",
        "        timeout-minutes: 10",
        "        run: |",
        '          APT_CACHE_DIR="$HOME/.cache/islwe-apt-archives" bash scripts/apt_install_resilient.sh ninja-build',
        "      - name: Guard",
        "        run: |",
        "          bash scripts/apt_install_resilient.sh --self-test",
    ]
    for j in REQUIRED_CI_NEEDS_FORMAT:
        lines.extend(
            [
                f"  {j}:",
                "    needs: [format-and-tidy]",
                "    runs-on: ubuntu-24.04",
                "    timeout-minutes: 30",
                "    steps:",
                "      - name: Install",
                "        timeout-minutes: 10",
                "        run: |",
                '          APT_CACHE_DIR="$HOME/.cache/islwe-apt-archives" bash scripts/apt_install_resilient.sh cmake',
            ]
        )
    return "\n".join(lines) + "\n"


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        ci = d / "ci.yml"

        # Positive case
        ci.write_text(_make_valid_ci_yaml(), encoding="utf-8")
        errs = check_workflows_dir(d)
        assert errs == [], f"Unexpected errors on valid YAML: {errs}"

        # Negative (a): raw apt-get install
        ci.write_text(_make_valid_ci_yaml() + "          sudo apt-get install -y foo\n", encoding="utf-8")
        errs = check_workflows_dir(d)
        assert any("raw apt-get" in e for e in errs), f"Expected raw apt-get error, got {errs}"

        # Negative (b): missing timeout-minutes on apt_install_resilient.sh step
        ci.write_text(_make_valid_ci_yaml().replace("        timeout-minutes: 10\n", "", 1), encoding="utf-8")
        errs = check_workflows_dir(d)
        assert any("missing timeout-minutes" in e for e in errs), f"Expected missing timeout error, got {errs}"

        # Negative (c): timeout-minutes > 10
        ci.write_text(_make_valid_ci_yaml().replace("timeout-minutes: 10", "timeout-minutes: 15", 1), encoding="utf-8")
        errs = check_workflows_dir(d)
        assert any("must be in [1, 10]" in e for e in errs), f"Expected timeout range error, got {errs}"

        # Negative (d): long job missing needs: [format-and-tidy]
        ci.write_text(_make_valid_ci_yaml().replace("    needs: [format-and-tidy]\n", "", 1), encoding="utf-8")
        errs = check_workflows_dir(d)
        assert any("must declare needs including 'format-and-tidy'" in e for e in errs), (
            f"Expected missing needs error, got {errs}"
        )

    print("OK: check_ci_apt_resilience.py --self-test passed (positive + 4 negative cases).")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify CI apt resilience and format-and-tidy gating.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--workflows-dir", default=".github/workflows")
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    errors = check_workflows_dir(Path(args.workflows_dir))
    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1
    print(f"OK: all workflows under {args.workflows_dir} pass resilient apt and format-and-tidy gate checks.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
