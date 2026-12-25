#!/usr/bin/env python3
"""Verify release gate on a tagged (or dry-run) commit and extract required CI figures.

Checks:
  1. Every workflow under .github/workflows/ that triggers on `push` (excluding
     `push.tags`-only workflows like release.yml) has a completed `success` run
     on the target commit SHA (and no job failed on that run).
  2. The `ci.yml` run on that commit contains `ALL_FOUR_TARGETS_BIT_IDENTICAL`,
     full 8-gate test suite counts, LLVM source coverage totals, and timing
     figures for all 4 determinism targets (MSVC x64, GCC x64, Clang x64,
     GCC ARM64). Fails rather than leaving any figure missing.
  3. Writes coverage JSON and timing JSON for `scripts/extract_release_notes.py`,
     and prints machine-readable `KEY=VALUE` lines for `$GITHUB_OUTPUT`.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from ci_tree_dedup import run_has_all_full_jobs  # noqa: E402

ANSI_RE = re.compile(r"\x1b\[[0-9;]*[a-zA-Z]")
TS_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?Z\s+")
TOTAL_COV_RE = re.compile(
    r"^TOTAL\s+\d+\s+\d+\s+([0-9.]+%)\s+\d+\s+\d+\s+([0-9.]+%)\s+\d+\s+\d+\s+([0-9.]+%)"
    r"(?:\s+\d+\s+\d+\s+([0-9.]+%))?"
)
SUITE_RE = re.compile(r"ISLWE Verification Suite:\s*(\d+)/(\d+) assertions passed across (\d+) distinct check sites")
RUN_URL_RE = re.compile(r"https://github\.com/[^/\s]+/[^/\s]+/actions/runs/(\d+)")
# Bare 10-11 digit run IDs (GitHub Actions run IDs in 2026 are 11 digits, e.g. 50367240535).
# Avoid matching hex digests, comma-formatted numbers, or job IDs (12 digits / preceded by 'job').
BARE_RUN_ID_RE = re.compile(r"(?<![0-9a-fA-F,.\-:/])(\d{10,11})(?![0-9a-fA-F,.\-])")
NON_RUN_PREFIX_RE = re.compile(r"(?:job|jobs|job_id|seed|bytes?|ram|vram|offset|addr|size|ticks?)\s*[:=#`\"']?\s*$", re.IGNORECASE)
NEGATIVE_PROOF_RE = re.compile(
    r"\b(?:revert\s+proofs?|CI\s+proof\s+PR|PROOF-\d+|failed\s+as\s+expected|expected\s+failure)\b",
    re.IGNORECASE,
)

TARGET_JOBS = {
    "Windows x64 (MSVC Determinism)": "windows_msvc",
    "Linux x64 (GCC 14 Determinism)": "linux_gcc",
    "Linux x64 (Clang 18 Determinism)": "linux_clang",
    "Linux ARM64 (GCC 14 Determinism)": "linux_arm64",
}


def discover_push_workflows(workflows_dir: Path) -> list[str]:
    """Return workflow filenames that trigger on branch `push` (not `push.tags` only)."""
    found: list[str] = []
    for p in sorted(workflows_dir.glob("*.y*ml")):
        text = p.read_text(encoding="utf-8")
        # Lightweight line-based check of top-level `on:` block (no PyYAML required).
        in_on = False
        in_push = False
        push_seen = False
        push_has_branches_or_bare = False
        push_has_tags = False
        for raw in text.splitlines():
            line = raw.split("#", 1)[0].rstrip()
            if not line.strip():
                continue
            indent = len(line) - len(line.lstrip(" "))
            if indent == 0:
                in_on = bool(re.match(r"^on\s*:", line))
                if in_on and re.search(r"\bpush\b", line.split(":", 1)[1]):
                    push_seen = True
                    push_has_branches_or_bare = True
                in_push = False
                continue
            if not in_on:
                continue
            if indent == 2:
                stripped = line.strip()
                if stripped == "push:" or stripped == "- push":
                    push_seen = True
                    in_push = (stripped == "push:")
                    if stripped == "- push":
                        push_has_branches_or_bare = True
                elif stripped.startswith("push:"):
                    push_seen = True
                    push_has_branches_or_bare = True
                    in_push = False
                else:
                    in_push = False
            elif in_push and indent == 4:
                stripped = line.strip()
                if stripped.startswith(("branches:", "branches-ignore:", "paths:", "paths-ignore:")):
                    push_has_branches_or_bare = True
                elif stripped.startswith("tags:"):
                    push_has_tags = True
        if push_seen and (push_has_branches_or_bare or not push_has_tags):
            found.append(p.name)
    return found


def gh_api_json(path: str) -> dict | list:
    out = subprocess.check_output(["gh", "api", path], text=True, encoding="utf-8", errors="replace")
    return json.loads(out)


def gh_job_log(repo: str, job_id: int) -> str:
    url = f"repos/{repo}/actions/jobs/{job_id}/logs"
    res = subprocess.run(
        ["gh", "api", "--allow-escape-sequences", url],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if res.returncode != 0 and "unknown flag" in res.stderr:
        res = subprocess.run(
            ["gh", "api", url],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
    if res.returncode != 0:
        raise RuntimeError(f"gh api {url} failed (rc={res.returncode}): {res.stderr.strip()}")
    return ANSI_RE.sub("", res.stdout)


def _expected_conclusion_for_clause(line: str, pos: int) -> str:
    """Return 'failure' only if the same clause before pos has an explicit negative-proof marker."""
    left_bound = 0
    for sep in (";", ". "):
        idx = line.rfind(sep, 0, pos)
        if idx >= 0:
            left_bound = max(left_bound, idx + len(sep))
    # Only consider an enclosing (unclosed) '(' before pos as a possible clause boundary,
    # and ignore simple citation wrappers like "(`50589298828`)" or "(run `50589298828`)".
    depth = 0
    for i in range(pos - 1, left_bound - 1, -1):
        ch = line[i]
        if ch == ")":
            depth += 1
        elif ch == "(":
            if depth > 0:
                depth -= 1
                continue
            between = line[i + 1 : pos].strip()
            if between and not re.fullmatch(
                r"(?:(?:ci|run|runs|pr)\s*[#`\"']*\d*[`\"']*\s*,?\s*|[`*\[\],:\s])+",
                between,
                re.IGNORECASE,
            ):
                left_bound = max(left_bound, i + 1)
                break
    prefix = line[left_bound:pos]
    return "failure" if NEGATIVE_PROOF_RE.search(prefix) else "success"


def extract_cited_run_expectations(text: str) -> list[tuple[str, str]]:
    """Extract (run_id, expected_conclusion) pairs from run URLs and bare 10-11 digit IDs."""
    results: list[tuple[str, str]] = []
    seen: set[str] = set()
    for line in text.splitlines():
        for m in RUN_URL_RE.finditer(line):
            rid = m.group(1)
            if rid not in seen:
                seen.add(rid)
                results.append((rid, _expected_conclusion_for_clause(line, m.start())))
        # Mask URLs with equal-length spaces so offsets still align with the original line.
        masked = RUN_URL_RE.sub(lambda m: " " * (m.end() - m.start()), line)
        masked = re.sub(r"https?://[^\s)>\"]+", lambda m: " " * (m.end() - m.start()), masked)
        for m in BARE_RUN_ID_RE.finditer(masked):
            rid = m.group(1)
            if rid in seen:
                continue
            val = int(rid)
            if val < 1_000_000_000 or val >= 100_000_000_000:
                continue
            prefix = masked[max(0, m.start() - 24):m.start()]
            suffix = masked[m.end():m.end() + 8]
            if NON_RUN_PREFIX_RE.search(prefix):
                continue
            if re.match(r"^\s*`?\s*(?:B|KiB|MiB|GiB|bytes?|us|µs|ms|ns|mm|mK|Hz)\b", suffix):
                continue
            seen.add(rid)
            results.append((rid, _expected_conclusion_for_clause(masked, m.start())))
    return results


def extract_cited_run_ids(text: str) -> list[str]:
    """Extract all cited GitHub Actions run IDs from URLs and bare 10-11 digit IDs."""
    return [rid for rid, _ in extract_cited_run_expectations(text)]


def verify_cited_runs(repo: str, notes_text: str, resolver=None, *, may_cite_none: bool = False) -> list[str]:
    """Verify every cited run URL and bare run ID matches its expected conclusion."""
    if resolver is None:
        def resolver(rid: str) -> dict:
            data = gh_api_json(f"repos/{repo}/actions/runs/{rid}")
            return data if isinstance(data, dict) else {}
    errors: list[str] = []
    expectations = extract_cited_run_expectations(notes_text)
    if not expectations and not may_cite_none:
        errors.append("Release notes cite zero GitHub Actions run IDs/URLs")
        return errors
    for rid, expected in expectations:
        try:
            run = resolver(rid)
        except Exception as exc:
            errors.append(f"Cited run {rid} could not be fetched: {exc}")
            continue
        status = run.get("status")
        conclusion = run.get("conclusion")
        if expected == "failure":
            if status != "completed" or conclusion != "failure":
                errors.append(
                    f"Cited negative-proof run {rid} did not fail as expected "
                    f"(status={status!r}, conclusion={conclusion!r})"
                )
        elif status != "completed" or conclusion != "success":
            errors.append(f"Cited run {rid} did not succeed (status={status!r}, conclusion={conclusion!r})")
    return errors


def notes_of_next_release(changelog_text: str) -> str:
    """The unreleased part of the changelog and the newest version below it, which it becomes on the day of a release."""
    sections = re.split(r"^(?=## \[)", changelog_text, flags=re.MULTILINE)[1:]
    if not sections or not sections[0].startswith("## [Unreleased]"):
        raise RuntimeError("The changelog does not begin with an [Unreleased] section")
    return "".join(sections[:2])


def git_tree_sha(repo: str, sha: str) -> str:
    res = subprocess.run(
        ["git", "rev-parse", f"{sha}^{{tree}}"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=False,
    )
    if res.returncode == 0 and res.stdout.strip():
        return res.stdout.strip()
    data = gh_api_json(f"repos/{repo}/git/commits/{sha}")
    if isinstance(data, dict):
        tree = data.get("tree") or {}
        tsha = str(tree.get("sha") or "")
        if tsha:
            return tsha
    raise RuntimeError(f"Could not resolve git tree SHA for commit {sha}")


def resolve_full_ci_run(
    sha: str,
    *,
    tree_sha: str,
    sha_runs: list[dict],
    workflow_runs_fetcher,
    jobs_fetcher,
) -> tuple[dict | None, list[dict]]:
    """Return (run, jobs) for a green full CI run on sha, or on another commit with the same git tree."""
    def sort_key(r: dict) -> tuple[bool, int, int]:
        return (r.get("event") == "push", int(r.get("run_number", 0)), int(r.get("id", 0)))

    direct_green = [
        r for r in sha_runs if r.get("status") == "completed" and r.get("conclusion") == "success"
    ]
    direct_green.sort(key=sort_key, reverse=True)
    for r in direct_green:
        jobs = jobs_fetcher(int(r["id"]))
        if run_has_all_full_jobs(jobs):
            return r, jobs

    if tree_sha:
        wf_runs = workflow_runs_fetcher()
        same_tree = [
            r
            for r in wf_runs
            if r.get("status") == "completed"
            and r.get("conclusion") == "success"
            and str((r.get("head_commit") or {}).get("tree_id") or "") == tree_sha
        ]
        same_tree.sort(key=lambda r: (str(r.get("created_at", "")), int(r.get("id", 0))), reverse=True)
        seen_ids = {int(r["id"]) for r in direct_green}
        for r in same_tree:
            rid = int(r["id"])
            if rid in seen_ids:
                continue
            jobs = jobs_fetcher(rid)
            if run_has_all_full_jobs(jobs):
                return r, jobs

    return None, []


def run_self_test() -> int:
    sample = (
        "CI: https://github.com/o/r/actions/runs/50367240535 and bare `50354835724` "
        "(job `155384479056`, bytes 1079951360 B, seed 4290512345)."
    )
    ids = extract_cited_run_ids(sample)
    assert ids == ["50367240535", "50354835724"], ids

    def mock_ok(rid: str) -> dict:
        return {"status": "completed", "conclusion": "success"}

    assert verify_cited_runs("o/r", sample, resolver=mock_ok) == []

    def mock_fail_bare(rid: str) -> dict:
        if rid == "50354835724":
            return {"status": "completed", "conclusion": "failure"}
        return {"status": "completed", "conclusion": "success"}

    errs = verify_cited_runs("o/r", sample, resolver=mock_fail_bare)
    assert any("50354835724" in e for e in errs), errs

    def mock_fail_url(rid: str) -> dict:
        if rid == "50367240535":
            return {"status": "completed", "conclusion": "cancelled"}
        return {"status": "completed", "conclusion": "success"}

    errs = verify_cited_runs("o/r", sample, resolver=mock_fail_url)
    assert any("50367240535" in e for e in errs), errs

    assert verify_cited_runs("o/r", "No runs cited here", resolver=mock_ok)

    # Probe PRs and MUT-* harness runs that are NOT revert proofs must still expect success.
    probe_sample = "Measured in never-merged PR #105, run `50598681301`; `MUT-12b` [`50502143101`] passed."
    assert extract_cited_run_expectations(probe_sample) == [
        ("50598681301", "success"),
        ("50502143101", "success"),
    ], extract_cited_run_expectations(probe_sample)
    assert verify_cited_runs("o/r", probe_sample, resolver=mock_ok) == []
    probe_fail = verify_cited_runs(
        "o/r", probe_sample, resolver=lambda rid: {"status": "completed", "conclusion": "failure"}
    )
    assert len(probe_fail) == 2 and all("did not succeed" in e for e in probe_fail), probe_fail

    # Explicit negative-proof clauses (including parenthetical citations) must expect conclusion == "failure".
    neg_sample = (
        "Executed revert proofs in never-merged PRs #98-#99, runs `50589298828`, `50589305752`; "
        "replaced by never-merged CI proof PR #104, run `50597065217`; PROOF-96 `50574303802`."
    )
    expected_neg = [
        ("50589298828", "failure"),
        ("50589305752", "failure"),
        ("50597065217", "failure"),
        ("50574303802", "failure"),
    ]
    assert extract_cited_run_expectations(neg_sample) == expected_neg, extract_cited_run_expectations(neg_sample)
    paren_neg = "Executed all 7 isolated revert proofs: `3.32a` PR #98 (`50589298828`), `3.32b` PR #99 (run `50589305752`)."
    assert extract_cited_run_expectations(paren_neg) == [
        ("50589298828", "failure"),
        ("50589305752", "failure"),
    ], extract_cited_run_expectations(paren_neg)
    assert (
        verify_cited_runs("o/r", neg_sample, resolver=lambda rid: {"status": "completed", "conclusion": "failure"})
        == []
    )
    neg_pass_errs = verify_cited_runs(
        "o/r", neg_sample, resolver=lambda rid: {"status": "completed", "conclusion": "success"}
    )
    assert len(neg_pass_errs) == 4 and all("did not fail as expected" in e for e in neg_pass_errs), neg_pass_errs
    neg_cancel_errs = verify_cited_runs(
        "o/r", neg_sample, resolver=lambda rid: {"status": "completed", "conclusion": "cancelled"}
    )
    assert len(neg_cancel_errs) == 4 and all("did not fail as expected" in e for e in neg_cancel_errs), neg_cancel_errs

    # The changelog check sees the unreleased part and the newest version, not the older ones, and accepts no citation.
    changelog = (
        "# Changelog\n\n## [Unreleased]\n- A (run `50000000001`).\n\n"
        "## [3.3.2] - 2026-12-25\n- B (run `50000000002`).\n\n## [3.3.1] - 2026-12-24\n- C (run `50000000003`).\n"
    )
    assert extract_cited_run_ids(notes_of_next_release(changelog)) == ["50000000001", "50000000002"]
    errs = verify_cited_runs("o/r", notes_of_next_release(changelog), resolver=lambda rid: {
        "status": "completed", "conclusion": "failure" if rid == "50000000001" else "success"
    })
    assert len(errs) == 1 and "50000000001" in errs[0], errs
    assert verify_cited_runs("o/r", "No runs cited here", resolver=mock_ok, may_cite_none=True) == []

    # Same-tree full CI run resolution checks
    from ci_tree_dedup import REQUIRED_FULL_CI_JOBS
    full_job_list = [{"name": n, "conclusion": "success"} for n in REQUIRED_FULL_CI_JOBS]
    skipped_job_list = [{"name": n, "conclusion": "skipped"} for n in REQUIRED_FULL_CI_JOBS]
    t_sha = "1" * 40
    other_tree = "2" * 40
    deduped_run = {"id": 500, "event": "push", "status": "completed", "conclusion": "success", "head_sha": "aaa", "head_commit": {"tree_id": t_sha}}
    pr_full_run = {"id": 499, "event": "pull_request", "status": "completed", "conclusion": "success", "head_sha": "bbb", "head_commit": {"tree_id": t_sha}}
    wrong_tree_run = {"id": 498, "event": "push", "status": "completed", "conclusion": "success", "head_sha": "ccc", "head_commit": {"tree_id": other_tree}}
    r_jobs = {500: skipped_job_list, 499: full_job_list, 498: full_job_list}

    chosen, chosen_jobs = resolve_full_ci_run(
        "aaa",
        tree_sha=t_sha,
        sha_runs=[deduped_run],
        workflow_runs_fetcher=lambda: [deduped_run, pr_full_run, wrong_tree_run],
        jobs_fetcher=lambda rid: r_jobs[rid],
    )
    assert chosen is not None and chosen["id"] == 499 and len(chosen_jobs) == len(REQUIRED_FULL_CI_JOBS), chosen

    # Must reject when only skipped runs match target tree (even if another tree has a full run)
    none_chosen, _ = resolve_full_ci_run(
        "aaa",
        tree_sha=t_sha,
        sha_runs=[deduped_run],
        workflow_runs_fetcher=lambda: [deduped_run, wrong_tree_run],
        jobs_fetcher=lambda rid: r_jobs[rid],
    )
    assert none_chosen is None, none_chosen

    print("OK: verify_release_gate.py --self-test passed (URL, bare ID, probe-success, negative-proof, changelog, and same-tree checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--repo", help="owner/repo")
    ap.add_argument("--sha", help="Full 40-char commit SHA to verify")
    ap.add_argument("--workflows-dir", type=Path, default=Path(".github/workflows"))
    ap.add_argument("--coverage-out", type=Path)
    ap.add_argument("--timing-out", type=Path)
    ap.add_argument("--github-output", type=Path, default=None)
    ap.add_argument("--check-cited-runs", type=Path, default=None, help="Verify every run URL and bare run ID in this file succeeded")
    ap.add_argument(
        "--check-changelog-runs", type=Path, default=None, help="The same for what the changelog says about the next release"
    )
    ap.add_argument("--self-test", action="store_true", help="Run built-in self-test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    cited_in = args.check_cited_runs or args.check_changelog_runs
    if cited_in is not None:
        if not args.repo:
            ap.error("--repo is required with --check-cited-runs and --check-changelog-runs")
        txt = cited_in.read_text(encoding="utf-8")
        if args.check_changelog_runs:
            txt = notes_of_next_release(txt)
        errs = verify_cited_runs(args.repo, txt, may_cite_none=args.check_changelog_runs is not None)
        if errs:
            print("ERROR: Cited-run verification failed:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1
        print(f"OK: all {len(extract_cited_run_ids(txt))} cited run(s) in {cited_in} matched their expected conclusion.")
        return 0
    if not (args.repo and args.sha and args.coverage_out and args.timing_out):
        ap.error("--repo, --sha, --coverage-out, and --timing-out are required")

    push_wfs = discover_push_workflows(args.workflows_dir)
    if not push_wfs:
        print("ERROR: No push workflows discovered under .github/workflows/", file=sys.stderr)
        return 1
    if "ci.yml" not in push_wfs:
        print(f"ERROR: Expected ci.yml in discovered push workflows, got {push_wfs}", file=sys.stderr)
        return 1
    print(f"Discovered branch-push workflows: {push_wfs}")

    # Query all workflow runs on this exact commit SHA.
    data = gh_api_json(f"repos/{args.repo}/actions/runs?head_sha={args.sha}&per_page=100")
    all_runs = data.get("workflow_runs", []) if isinstance(data, dict) else []
    target_tree_sha = git_tree_sha(args.repo, args.sha)

    ci_run = None
    ci_jobs: list[dict] = []
    for wf_name in push_wfs:
        wf_path = f".github/workflows/{wf_name}"
        matching = [r for r in all_runs if r.get("path") == wf_path]
        if wf_name == "ci.yml":
            def fetch_wf_runs() -> list[dict]:
                wdata = gh_api_json(f"repos/{args.repo}/actions/workflows/ci.yml/runs?status=completed&per_page=50")
                return wdata.get("workflow_runs", []) if isinstance(wdata, dict) else []

            def fetch_run_jobs(rid: int) -> list[dict]:
                jdata = gh_api_json(f"repos/{args.repo}/actions/runs/{rid}/jobs?per_page=100")
                return jdata.get("jobs", []) if isinstance(jdata, dict) else []

            chosen, ci_jobs = resolve_full_ci_run(
                args.sha,
                tree_sha=target_tree_sha,
                sha_runs=matching,
                workflow_runs_fetcher=fetch_wf_runs,
                jobs_fetcher=fetch_run_jobs,
            )
            if chosen is None:
                print(
                    f"ERROR: No full green ci.yml run found on commit {args.sha} "
                    f"or on any commit with identical tree {target_tree_sha}.",
                    file=sys.stderr,
                )
                return 1
            ci_run = chosen
            if chosen.get("head_sha") == args.sha:
                print(f"OK: 'ci.yml' full green on {args.sha[:12]} -> run {chosen['id']} ({chosen['html_url']})")
            else:
                print(
                    f"OK: 'ci.yml' full green on identical tree {target_tree_sha[:12]} "
                    f"(commit {str(chosen.get('head_sha', ''))[:12]}) -> run {chosen['id']} ({chosen['html_url']})"
                )
            continue

        if not matching:
            print(f"ERROR: Push workflow '{wf_name}' has NO workflow run on commit {args.sha}.", file=sys.stderr)
            return 1
        # Check whether any run is completed+success (prefer push event, newest first).
        matching.sort(key=lambda r: (r.get("event") == "push", r.get("run_number", 0), r.get("id", 0)), reverse=True)
        green = [r for r in matching if r.get("status") == "completed" and r.get("conclusion") == "success"]
        if not green:
            latest = matching[0]
            print(
                f"ERROR: Push workflow '{wf_name}' has not succeeded on commit {args.sha} "
                f"(latest: id={latest.get('id')} event={latest.get('event')} status={latest.get('status')} conclusion={latest.get('conclusion')}).",
                file=sys.stderr,
            )
            return 1
        chosen = green[0]
        print(f"OK: '{wf_name}' green on {args.sha[:12]} -> run {chosen['id']} ({chosen['html_url']})")

    assert ci_run is not None
    ci_id = ci_run["id"]
    ci_url = ci_run["html_url"]
    ci_commit = str(ci_run.get("head_sha") or args.sha)
    jobs = ci_jobs
    passed = sum(1 for j in jobs if j.get("conclusion") == "success")
    total = len(jobs)
    if total == 0 or passed != total:
        print(f"ERROR: CI run {ci_id} is not fully green ({passed}/{total}).", file=sys.stderr)
        return 1

    four_way = False
    coverage = None
    suite_full = None
    targets: dict[str, dict] = {}

    for j in jobs:
        name = j.get("name", "")
        jid = j["id"]
        if name == "Cross-Compiler Determinism (MSVC vs GCC vs Clang)":
            if "ALL_FOUR_TARGETS_BIT_IDENTICAL" in gh_job_log(args.repo, jid):
                four_way = True
        elif name == "Linux x64 (Clang 18 LLVM Source Coverage)":
            log = gh_job_log(args.repo, jid)
            for raw in log.splitlines():
                line = TS_RE.sub("", raw).strip()
                m = TOTAL_COV_RE.match(line)
                if m:
                    coverage = {
                        "regions_pct": m.group(1),
                        "functions_pct": m.group(2),
                        "lines_pct": m.group(3),
                    }
                    if m.group(4):
                        coverage["branches_pct"] = m.group(4)
                    break
        elif name in TARGET_JOBS:
            tk = TARGET_JOBS[name]
            log = gh_job_log(args.repo, jid)
            bench = None
            bud = None
            all_verify_ok = True
            verify_count = 0
            for raw in log.splitlines():
                if '"chunk_lod0_mesh_us"' in raw:
                    try:
                        bench = json.loads(raw[raw.index("{"):])
                    except Exception:
                        pass
                if '"mode":"verify-budgets"' in raw or '"mode": "verify-budgets"' in raw:
                    try:
                        cand_bud = json.loads(raw[raw.index("{"):])
                        verify_count += 1
                        if cand_bud.get("ok") is not True:
                            all_verify_ok = False
                        if bud is None:
                            bud = cand_bud
                    except Exception:
                        pass
                if tk == "linux_gcc":
                    ms = SUITE_RE.search(raw)
                    if ms and int(ms.group(1)) == int(ms.group(2)) and int(ms.group(1)) > 10000:
                        suite_full = {"assertions": int(ms.group(1)), "sites": int(ms.group(3))}
            if bench is None or bud is None:
                print(f"ERROR: Missing bench/verify-budgets JSON in job '{name}' ({jid}).", file=sys.stderr)
                return 1
            targets[tk] = {
                "chunk_lod0_mesh_us": bench.get("chunk_lod0_mesh_us"),
                "chunk_lod0_verts": bench.get("chunk_lod0_verts"),
                "sim_tick_avg_us": bench.get("sim_tick_avg_us"),
                "sim_parallel_tick_avg_us": bench.get("sim_parallel_tick_avg_us"),
                "audio_block_avg_us": bench.get("audio_block_avg_us"),
                "bench_ok": bench.get("ok"),
                "verify_sim_tick_avg_us": bud.get("sim_tick_avg_us"),
                "verify_ok": (bud.get("ok") is True and all_verify_ok),
                "verify_count": verify_count,
            }

    if not four_way:
        print(f"ERROR: CI run {ci_id} missing ALL_FOUR_TARGETS_BIT_IDENTICAL marker.", file=sys.stderr)
        return 1
    if coverage is None:
        print(f"ERROR: CI run {ci_id} missing LLVM coverage TOTAL line.", file=sys.stderr)
        return 1
    missing_targets = [k for k in TARGET_JOBS.values() if k not in targets]
    if missing_targets:
        print(f"ERROR: CI run {ci_id} missing timing data for targets: {missing_targets}", file=sys.stderr)
        return 1
    if suite_full is None:
        print(f"ERROR: CI run {ci_id} missing full 8-gate test suite count in linux-gcc.", file=sys.stderr)
        return 1
    bad_budgets = [
        f"{k}(bench_ok={v['bench_ok']},verify_ok={v['verify_ok']})"
        for k, v in targets.items()
        if v.get("bench_ok") is not True or v.get("verify_ok") is not True
    ]
    if bad_budgets:
        print(f"ERROR: CI run {ci_id} has failing budget JSON(s): {bad_budgets}", file=sys.stderr)
        return 1

    timings = {
        "ci_run_id": ci_id,
        "ci_run_url": ci_url,
        "ci_commit": ci_commit,
        "target_commit": args.sha,
        "tree_sha": target_tree_sha,
        "ci_jobs": f"{passed}/{total}",
        "four_way_bit_identical": True,
        "suite_full": suite_full,
        "targets": targets,
    }
    args.coverage_out.parent.mkdir(parents=True, exist_ok=True)
    args.coverage_out.write_text(json.dumps(coverage, indent=2) + "\n", encoding="utf-8", newline="\n")
    args.timing_out.parent.mkdir(parents=True, exist_ok=True)
    args.timing_out.write_text(json.dumps(timings, indent=2) + "\n", encoding="utf-8", newline="\n")

    print(f"Coverage: {coverage}")
    print(f"Suite: {suite_full}")
    for k, v in targets.items():
        print(f"  {k}: mesh={v['chunk_lod0_mesh_us']} sim1={v['sim_tick_avg_us']} simP={v['sim_parallel_tick_avg_us']} vsim={v['verify_sim_tick_avg_us']} (ok={v['verify_ok']}) aud={v['audio_block_avg_us']}")

    if args.github_output is not None:
        with args.github_output.open("a", encoding="utf-8", newline="\n") as fh:
            fh.write(f"ci_run_id={ci_id}\n")
            fh.write(f"ci_run_url={ci_url}\n")
            fh.write(f"ci_jobs={passed}/{total}\n")
            fh.write(f"ci_commit={ci_commit}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
