#!/usr/bin/env python3
"""Plan CI execution mode: tree-SHA deduplication, docs-only fast path, and draft PR budget."""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Callable

REQUIRED_FULL_CI_JOBS = (
    "Format & Static Analysis (clang-format-18 / clang-tidy-18)",
    "Windows x64 (MSVC Determinism)",
    "Linux x64 (GCC 14 Determinism)",
    "Linux x64 (Clang 18 Determinism)",
    "Linux x64 (Clang 18 ASan + LSan + UBSan + Fuzzers)",
    "Linux x64 (Clang 18 ThreadSanitizer)",
    "Cross-Config Determinism (Dev == Release == Determinism == Headless)",
    "Linux x64 (Clang 18 LLVM Source Coverage)",
    "Linux ARM64 (GCC 14 Determinism)",
    "Regression Guard (Revert 2.3.3 Fixes -> Expect 3.27 & 3.28 Fail)",
    "Tests over 200 Seeds (GCC 14 x64), 1 to 100",
    "Tests over 200 Seeds (GCC 14 x64), 101 to 200",
    "Play-Loop Benchmark (600-Frame Same-Job 1.25x Gate)",
    "Cross-Compiler Determinism (MSVC vs GCC vs Clang)",
)

ZERO_SHA = "0" * 40

# Below docs/, but read by a check in the full set: the recorded budgets that CI compares its benchmarks with.
NOT_DOCS = {"docs/benchmarks/ci_benchmarks.json"}


def is_docs_only_paths(paths: list[str]) -> bool:
    """Return True iff paths is non-empty and every entry is a Markdown file or under docs/, except NOT_DOCS."""
    cleaned = [p.strip().replace("\\", "/") for p in paths if p.strip()]
    if not cleaned:
        return False
    for rel in cleaned:
        while rel.startswith("./"):
            rel = rel[2:]
        if rel.startswith("/") or ".." in rel.split("/"):
            return False
        if rel in NOT_DOCS or not (rel.endswith(".md") or rel.startswith("docs/")):
            return False
    return True


def run_has_all_full_jobs(jobs: list[dict]) -> bool:
    """Return True iff every required full CI job is present with conclusion == 'success'."""
    status_by_name: dict[str, str] = {}
    for job in jobs:
        name = str(job.get("name", ""))
        conclusion = str(job.get("conclusion") or "")
        # Prefer recording success if a job name somehow appears twice with an older retry,
        # otherwise overwrite with latest seen. Wait: GitHub returns one entry per job in a run attempt.
        if name not in status_by_name or conclusion == "success":
            status_by_name[name] = conclusion
    for req in REQUIRED_FULL_CI_JOBS:
        if status_by_name.get(req) != "success":
            return False
    return True


def find_matching_full_run(
    runs: list[dict],
    *,
    tree_sha: str,
    exclude_run_id: int,
    jobs_fetcher: Callable[[int], list[dict]],
) -> dict | None:
    """Return the newest completed green full-CI run whose head_commit.tree_id matches tree_sha."""
    if not tree_sha:
        return None
    candidates = [
        r
        for r in runs
        if int(r.get("id", 0)) != exclude_run_id
        and r.get("status") == "completed"
        and r.get("conclusion") == "success"
        and str((r.get("head_commit") or {}).get("tree_id") or "") == tree_sha
    ]
    candidates.sort(key=lambda r: (str(r.get("created_at", "")), int(r.get("id", 0))), reverse=True)
    for run in candidates:
        rid = int(run["id"])
        jobs = jobs_fetcher(rid)
        if run_has_all_full_jobs(jobs):
            return run
    return None


def _gh_api_json(path: str) -> dict | list:
    out = subprocess.check_output(["gh", "api", path], text=True, encoding="utf-8", errors="replace")
    return json.loads(out)


def _git_tree_sha(sha: str) -> str:
    return subprocess.check_output(["git", "rev-parse", f"{sha}^{{tree}}"], text=True, encoding="utf-8").strip()


def _changed_files(repo: str, base_sha: str, head_sha: str) -> list[str]:
    if not base_sha or base_sha == ZERO_SHA or not head_sha or head_sha == ZERO_SHA:
        return []
    res = subprocess.run(
        ["git", "diff", "--name-only", base_sha, head_sha],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )
    if res.returncode == 0:
        return [line.strip() for line in res.stdout.splitlines() if line.strip()]
    data = _gh_api_json(f"repos/{repo}/compare/{base_sha}...{head_sha}")
    if isinstance(data, dict):
        files = data.get("files") or []
        return [str(f.get("filename", "")).strip() for f in files if f.get("filename")]
    return []


def _write_outputs(path: Path | None, outputs: dict[str, str]) -> None:
    if path is None:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8", newline="\n") as fh:
        for k, v in outputs.items():
            fh.write(f"{k}={v}\n")


def _write_summary(path: Path | None, lines: list[str]) -> None:
    if path is None:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")


def run_plan(args: argparse.Namespace) -> int:
    sha = args.sha
    tree_sha = _git_tree_sha(sha)
    event_name = args.event_name
    ref_type = args.ref_type
    pr_draft = args.pr_draft.strip().lower() == "true"
    run_id = int(args.run_id) if args.run_id else 0

    skip_same_tree = False
    matched_run_id = ""
    matched_run_url = ""
    matched_commit = ""
    docs_only = False
    mode = "full"
    changed: list[str] = []

    if event_name == "push":
        data = _gh_api_json(f"repos/{args.repo}/actions/workflows/{args.workflow}/runs?status=completed&per_page=50")
        runs = data.get("workflow_runs", []) if isinstance(data, dict) else []

        def fetch_jobs(rid: int) -> list[dict]:
            jd = _gh_api_json(f"repos/{args.repo}/actions/runs/{rid}/jobs?per_page=100")
            return jd.get("jobs", []) if isinstance(jd, dict) else []

        match = find_matching_full_run(runs, tree_sha=tree_sha, exclude_run_id=run_id, jobs_fetcher=fetch_jobs)
        if match is not None:
            skip_same_tree = True
            matched_run_id = str(match["id"])
            matched_run_url = str(match.get("html_url") or f"https://github.com/{args.repo}/actions/runs/{matched_run_id}")
            matched_commit = str(match.get("head_sha") or "")
            mode = "same-tree-skip"
            print(
                f"TREE_DEDUP_MATCH run_id={matched_run_id} commit={matched_commit} "
                f"tree={tree_sha} url={matched_run_url}"
            )

    if not skip_same_tree and event_name in ("pull_request", "push") and ref_type != "tag":
        diff_base = args.base_sha if event_name == "pull_request" else args.before
        changed = _changed_files(args.repo, diff_base, sha)
        if is_docs_only_paths(changed):
            docs_only = True
            mode = "docs-only"
            print(f"DOCS_ONLY_MATCH count={len(changed)} files={', '.join(changed[:10])}")

    if not skip_same_tree and not docs_only:
        if event_name == "pull_request" and pr_draft:
            mode = "draft-quick"
        else:
            mode = "full"

    outputs = {
        "tree_sha": tree_sha,
        "skip_same_tree": "true" if skip_same_tree else "false",
        "matched_run_id": matched_run_id,
        "matched_run_url": matched_run_url,
        "matched_commit": matched_commit,
        "docs_only": "true" if docs_only else "false",
        "mode": mode,
    }
    for k, v in outputs.items():
        print(f"{k}={v}")

    _write_outputs(args.github_output, outputs)
    summary = [
        f"### CI Execution Plan: `{mode}`",
        "",
        f"- **Event:** `{event_name}` (`ref={args.ref}`, `ref_type={ref_type}`, `draft={pr_draft}`)",
        f"- **Commit:** `{sha[:12]}` (tree `{tree_sha[:12]}`)",
    ]
    if skip_same_tree:
        summary.append(
            f"- **Same-tree full CI match:** run [`{matched_run_id}`]({matched_run_url}) on `{matched_commit[:12]}` — skipping duplicate build/test jobs."
        )
    elif docs_only:
        summary.append(f"- **Docs-only change ({len(changed)} file(s)):** running document, hygiene, and count checks only.")
    elif mode == "draft-quick":
        summary.append("- **Draft PR quick checks:** running `ci-plan`, `format-and-tidy`, `windows-msvc`, and `linux-gcc` (4 jobs).")
    else:
        summary.append("- **Full CI set:** running all 12 verification jobs.")
    _write_summary(args.step_summary, summary)
    return 0


def run_self_test() -> int:
    # 1. is_docs_only_paths positive and negative checks
    assert is_docs_only_paths(["README.md", "docs/VERIFICATION.md", "docs/conformance/part-01.md"]) is True
    assert is_docs_only_paths(["CHANGELOG.md"]) is True
    assert is_docs_only_paths(["docs/verification_logs/live_play.json"]) is True
    assert is_docs_only_paths(["docs/benchmarks/ci_benchmarks.json"]) is False
    assert is_docs_only_paths(["README.md", "./docs/benchmarks/ci_benchmarks.json"]) is False
    assert is_docs_only_paths([]) is False
    assert is_docs_only_paths(["README.md", "CMakeLists.txt"]) is False
    assert is_docs_only_paths([".github/workflows/ci.yml"]) is False
    assert is_docs_only_paths(["docs/../src/foo.cpp"]) is False
    assert is_docs_only_paths(["libs/L0_core/include/islwe/core/types.hpp"]) is False
    assert is_docs_only_paths(["scripts/ci_tree_dedup.py"]) is False
    assert is_docs_only_paths(["docs/notes.md", "tests/islwe_tests/CMakeLists.txt"]) is False

    # 2. run_has_all_full_jobs positive and negative checks
    full_jobs = [{"name": n, "conclusion": "success"} for n in REQUIRED_FULL_CI_JOBS]
    full_jobs.append({"name": "CI Execution Plan (Tree Dedup / Docs-Only / Draft Budget)", "conclusion": "success"})
    assert run_has_all_full_jobs(full_jobs) is True

    # Draft PR (4/12 active, others skipped) must be rejected
    draft_jobs = [
        {"name": n, "conclusion": "success" if idx < 3 else "skipped"}
        for idx, n in enumerate(REQUIRED_FULL_CI_JOBS)
    ]
    assert run_has_all_full_jobs(draft_jobs) is False

    # Docs-only (1/12 active) must be rejected
    docs_jobs = [
        {"name": n, "conclusion": "success" if idx == 0 else "skipped"}
        for idx, n in enumerate(REQUIRED_FULL_CI_JOBS)
    ]
    assert run_has_all_full_jobs(docs_jobs) is False

    # Tree-dedup-skipped (0/12 active) must be rejected
    skipped_jobs = [{"name": n, "conclusion": "skipped"} for n in REQUIRED_FULL_CI_JOBS]
    assert run_has_all_full_jobs(skipped_jobs) is False

    # 11/12 + 1 failure must be rejected
    failed_jobs = list(full_jobs)
    failed_jobs[5] = {"name": REQUIRED_FULL_CI_JOBS[5], "conclusion": "failure"}
    assert run_has_all_full_jobs(failed_jobs) is False

    # Missing a job must be rejected
    assert run_has_all_full_jobs(full_jobs[:-2]) is False

    # 3. find_matching_full_run checks
    target_tree = "a" * 40
    other_tree = "b" * 40
    runs = [
        {"id": 100, "status": "completed", "conclusion": "success", "created_at": "2026-12-24T05:00:00Z", "head_commit": {"tree_id": target_tree}},
        {"id": 99, "status": "completed", "conclusion": "success", "created_at": "2026-12-24T04:50:00Z", "head_commit": {"tree_id": target_tree}},
        {"id": 98, "status": "completed", "conclusion": "success", "created_at": "2026-12-24T04:40:00Z", "head_commit": {"tree_id": target_tree}},
        {"id": 97, "status": "completed", "conclusion": "success", "created_at": "2026-12-24T04:30:00Z", "head_commit": {"tree_id": other_tree}},
        {"id": 96, "status": "completed", "conclusion": "failure", "created_at": "2026-12-24T04:20:00Z", "head_commit": {"tree_id": target_tree}},
    ]
    jobs_map = {
        100: full_jobs,
        99: draft_jobs,   # partial/draft on same tree MUST be skipped
        98: full_jobs,    # older full run on same tree MUST match
        97: full_jobs,    # different tree MUST NOT match
        96: full_jobs,    # failed run MUST NOT match
    }
    found = find_matching_full_run(runs, tree_sha=target_tree, exclude_run_id=100, jobs_fetcher=lambda rid: jobs_map[rid])
    assert found is not None and found["id"] == 98, found

    not_found = find_matching_full_run(runs, tree_sha="c" * 40, exclude_run_id=100, jobs_fetcher=lambda rid: jobs_map[rid])
    assert not_found is None, not_found

    # 4. Output writer smoke check
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "out.txt"
        _write_outputs(out, {"mode": "full", "skip_same_tree": "false"})
        txt = out.read_text(encoding="utf-8")
        assert "mode=full\n" in txt and "skip_same_tree=false\n" in txt

    print("OK: ci_tree_dedup.py --self-test passed (docs-only, full-job-set, and tree-dedup checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--plan", action="store_true", help="Compute CI execution plan for current workflow run")
    ap.add_argument("--repo", default="")
    ap.add_argument("--workflow", default="ci.yml")
    ap.add_argument("--event-name", default=os.environ.get("GITHUB_EVENT_NAME", ""))
    ap.add_argument("--ref", default=os.environ.get("GITHUB_REF", ""))
    ap.add_argument("--ref-type", default=os.environ.get("GITHUB_REF_TYPE", ""))
    ap.add_argument("--sha", default=os.environ.get("GITHUB_SHA", ""))
    ap.add_argument("--before", default="")
    ap.add_argument("--base-sha", default="")
    ap.add_argument("--pr-draft", default="false")
    ap.add_argument("--run-id", default=os.environ.get("GITHUB_RUN_ID", "0"))
    ap.add_argument("--github-output", type=Path, default=None)
    ap.add_argument("--step-summary", type=Path, default=None)
    ap.add_argument("--self-test", action="store_true", help="Run built-in unit checks")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.plan:
        if not args.repo or not args.sha:
            ap.error("--repo and --sha are required with --plan")
        return run_plan(args)
    ap.error("Specify either --plan or --self-test")
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
