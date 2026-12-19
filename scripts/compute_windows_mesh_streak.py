#!/usr/bin/env python3
"""Recompute the Windows x64 MSVC main-push chunk_lod0_mesh_us streak.

Rule:
  - Process distinct chronological `push`-event attempts on `main`
    (deduplicated by GitHub Actions job ID; reused jobs are skipped).
  - An attempt increments the consecutive streak ONLY when:
      result == "success"
      AND chunk_lod0_mesh_us is an integer < budget_us (default 85000)
      AND bench_ok is not False
  - Any other attempt (including `failure` even if islwe_bench itself
    reported < 85000 us, `not reached`, missing JSON, or >= budget_us)
    resets the consecutive streak to 0.
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

ANSI_RE = re.compile(r"\x1b\[[0-9;]*[a-zA-Z]")
TS_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?Z\s+")
ROW_NUM_RE = re.compile(r"^\d+$")
RUN_ATT_RE = re.compile(r"`(\d+)`\s*\(att\s*(\d+)\)")
COMMIT_RE = re.compile(r"`([0-9a-f]{7,40})`")
JOB_ID_RE = re.compile(r"`(\d+)`")
RESULT_RE = re.compile(r"`([a-z_]+)`")
MESH_US_RE = re.compile(r"`([\d,]+)`")
SUMMARY_RE = re.compile(
    r"Current consecutive streak `< 85,000 us` \(since [^)]+\):\*\*\s*"
    r"\*\*`(\d+)\s*/\s*20`\*\*\s*\(`([0-9a-f]{7,40})\.\.([0-9a-f]{7,40})`;\s*"
    r"`min = ([\d,]+) us`,\s*`median = ([\d,]+(?:\.\d+)?) us`,\s*`max = ([\d,]+) us`\)"
)
WINDOWS_JOB_NAME = "Windows x64 (MSVC Determinism)"


@dataclass(frozen=True)
class AttemptEntry:
    run_id: str
    attempt: int
    commit: str
    job_id: str
    result: str
    chunk_lod0_mesh_us: int | None
    bench_ok: bool | None
    reused: bool = False


@dataclass(frozen=True)
class StreakResult:
    streak: int
    start_commit: str
    end_commit: str
    min_us: int | None
    median_us: float | None
    max_us: int | None
    last_reset_commit: str
    last_reset_run_id: str
    total_distinct: int
    total_measured: int


def parse_history_markdown(path: Path) -> list[AttemptEntry]:
    entries: list[AttemptEntry] = []
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line.startswith("|"):
            continue
        cols = [c.strip() for c in line.strip("|").split("|")]
        if len(cols) < 7:
            continue
        row_idx = cols[0]
        if row_idx in ("#", "---:", "---", ":---"):
            continue
        if row_idx.startswith("---"):
            continue
        reused = not ROW_NUM_RE.match(row_idx)
        m_ra = RUN_ATT_RE.search(cols[1])
        m_c = COMMIT_RE.search(cols[3])
        m_j = JOB_ID_RE.search(cols[4])
        m_r = RESULT_RE.search(cols[5])
        if not (m_ra and m_c and m_j and m_r):
            continue
        mesh_cell = cols[6]
        if "not reached" in mesh_cell.lower() or mesh_cell in ("—", "-"):
            mesh_us: int | None = None
        else:
            m_m = MESH_US_RE.search(mesh_cell)
            mesh_us = int(m_m.group(1).replace(",", "")) if m_m else None
        bench_ok: bool | None = None
        if mesh_us is not None:
            notes = cols[13] if len(cols) > 13 else ""
            if "ok: false" in notes.lower():
                bench_ok = False
            elif "ok: true" in notes.lower() or m_r.group(1) == "success":
                bench_ok = True
        entries.append(
            AttemptEntry(
                run_id=m_ra.group(1),
                attempt=int(m_ra.group(2)),
                commit=m_c.group(1),
                job_id=m_j.group(1),
                result=m_r.group(1),
                chunk_lod0_mesh_us=mesh_us,
                bench_ok=bench_ok,
                reused=reused,
            )
        )
    return entries


def extract_bench_json_from_log(log_text: str) -> tuple[int, bool] | None:
    """Extract (chunk_lod0_mesh_us, ok) from the islwe_bench JSON in a raw job log."""
    cleaned = [TS_RE.sub("", ANSI_RE.sub("", ln)).rstrip("\r") for ln in log_text.splitlines()]
    decoder = json.JSONDecoder()
    joined = "\n".join(cleaned)
    found: tuple[int, bool] | None = None
    idx = 0
    while True:
        pos = joined.find('"chunk_lod0_mesh_us"', idx)
        if pos < 0:
            break
        start = joined.rfind("{", 0, pos)
        if start >= 0:
            try:
                obj, _ = decoder.raw_decode(joined, start)
                if isinstance(obj, dict) and "chunk_lod0_mesh_us" in obj and "ok" in obj:
                    if not isinstance(obj["ok"], bool):
                        raise ValueError(f"islwe_bench ok field is not boolean: {obj['ok']!r}")
                    found = (int(obj["chunk_lod0_mesh_us"]), obj["ok"])
            except json.JSONDecodeError:
                pass
        idx = pos + 20
    return found


def compute_streak(entries: list[AttemptEntry], *, budget_us: int = 85000, at_commit: str = "") -> StreakResult:
    seen_jobs: set[str] = set()
    streak_entries: list[AttemptEntry] = []
    last_reset_commit = ""
    last_reset_run_id = ""
    total_distinct = 0
    total_measured = 0
    matched_target = not at_commit

    for e in entries:
        if e.reused or e.job_id in seen_jobs:
            continue
        seen_jobs.add(e.job_id)
        total_distinct += 1
        if e.chunk_lod0_mesh_us is not None:
            total_measured += 1

        passed = (
            e.result == "success"
            and e.chunk_lod0_mesh_us is not None
            and e.chunk_lod0_mesh_us < budget_us
            and e.bench_ok is not False
        )
        if passed:
            streak_entries.append(e)
        else:
            streak_entries.clear()
            last_reset_commit = e.commit
            last_reset_run_id = e.run_id

        if at_commit and (e.commit.startswith(at_commit) or at_commit.startswith(e.commit)):
            matched_target = True
            break

    if not matched_target:
        raise RuntimeError(f"Commit prefix {at_commit!r} not found in history entries")

    if not streak_entries:
        return StreakResult(
            streak=0,
            start_commit="",
            end_commit="",
            min_us=None,
            median_us=None,
            max_us=None,
            last_reset_commit=last_reset_commit,
            last_reset_run_id=last_reset_run_id,
            total_distinct=total_distinct,
            total_measured=total_measured,
        )

    vals = [int(e.chunk_lod0_mesh_us) for e in streak_entries if e.chunk_lod0_mesh_us is not None]
    med = float(statistics.median(vals))
    return StreakResult(
        streak=len(streak_entries),
        start_commit=streak_entries[0].commit,
        end_commit=streak_entries[-1].commit,
        min_us=min(vals),
        median_us=med,
        max_us=max(vals),
        last_reset_commit=last_reset_commit,
        last_reset_run_id=last_reset_run_id,
        total_distinct=total_distinct,
        total_measured=total_measured,
    )


def _gh_api_json(path: str) -> dict | list:
    import time

    last_err: Exception | None = None
    for attempt in range(3):
        try:
            out = subprocess.check_output(["gh", "api", path], text=True, encoding="utf-8", errors="replace")
            return json.loads(out)
        except Exception as exc:  # noqa: BLE001
            last_err = exc
            if attempt < 2:
                time.sleep(2.0 * (attempt + 1))
    raise RuntimeError(f"gh api {path} failed after 3 attempts: {last_err}")


def _gh_job_log(repo: str, job_id: str) -> str:
    import time

    url = f"repos/{repo}/actions/jobs/{job_id}/logs"
    last_err = ""
    for attempt in range(3):
        res = subprocess.run(
            ["gh", "api", "--allow-escape-sequences", url],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        if res.returncode == 0:
            return res.stdout
        last_err = res.stderr.strip()
        if attempt < 2:
            time.sleep(2.0 * (attempt + 1))
    raise RuntimeError(f"gh api {url} failed after 3 attempts: {last_err}")


def fetch_entries_from_github(repo: str, since_run: int, until_commit: str = "") -> list[AttemptEntry]:
    runs: list[dict] = []
    page = 1
    while True:
        data = _gh_api_json(f"repos/{repo}/actions/workflows/ci.yml/runs?branch=main&event=push&per_page=100&page={page}")
        batch = data.get("workflow_runs", []) if isinstance(data, dict) else []
        if not batch:
            break
        runs.extend(batch)
        if all(int(r["id"]) < since_run for r in batch):
            break
        if len(batch) < 100:
            break
        page += 1

    filtered = [r for r in runs if int(r["id"]) >= since_run]
    filtered.sort(key=lambda r: (r["created_at"], int(r["id"])))

    entries: list[AttemptEntry] = []
    for r in filtered:
        rid = str(r["id"])
        sha = str(r["head_sha"])[:7]
        total_attempts = int(r.get("run_attempt", 1))
        for att in range(1, total_attempts + 1):
            jdata = _gh_api_json(f"repos/{repo}/actions/runs/{rid}/attempts/{att}/jobs?per_page=100")
            jobs = jdata.get("jobs", []) if isinstance(jdata, dict) else []
            win = next((j for j in jobs if j.get("name") == WINDOWS_JOB_NAME), None)
            if not win:
                continue
            jid = str(win["id"])
            conclusion = str(win.get("conclusion") or win.get("status") or "unknown")
            if conclusion not in ("success", "failure", "cancelled", "timed_out"):
                continue
            mesh_us: int | None = None
            bench_ok: bool | None = None
            if conclusion in ("success", "failure"):
                log_text = _gh_job_log(repo, jid)
                parsed = extract_bench_json_from_log(log_text)
                if parsed is not None:
                    mesh_us, bench_ok = parsed
            entries.append(
                AttemptEntry(
                    run_id=rid,
                    attempt=att,
                    commit=sha,
                    job_id=jid,
                    result=conclusion,
                    chunk_lod0_mesh_us=mesh_us,
                    bench_ok=bench_ok,
                )
            )
        if until_commit and (sha.startswith(until_commit) or until_commit.startswith(sha)):
            break
    return entries


def check_history_summary(path: Path, res: StreakResult) -> list[str]:
    text = path.read_text(encoding="utf-8")
    m = SUMMARY_RE.search(text)
    if not m:
        return [f"{path}: could not find current consecutive streak summary line"]
    errs: list[str] = []
    doc_streak = int(m.group(1))
    doc_start = m.group(2)
    doc_end = m.group(3)
    doc_min = int(m.group(4).replace(",", ""))
    doc_med = float(m.group(5).replace(",", ""))
    doc_max = int(m.group(6).replace(",", ""))
    if doc_streak != res.streak:
        errs.append(f"streak mismatch: doc says {doc_streak}/20, recomputed {res.streak}/20")
    if doc_start != res.start_commit:
        errs.append(f"streak start mismatch: doc says {doc_start}, recomputed {res.start_commit}")
    if doc_end != res.end_commit:
        errs.append(f"streak end mismatch: doc says {doc_end}, recomputed {res.end_commit}")
    if res.min_us is not None and doc_min != res.min_us:
        errs.append(f"streak min mismatch: doc says {doc_min}, recomputed {res.min_us}")
    if res.median_us is not None and abs(doc_med - res.median_us) > 0.05:
        errs.append(f"streak median mismatch: doc says {doc_med:.1f}, recomputed {res.median_us:.1f}")
    if res.max_us is not None and doc_max != res.max_us:
        errs.append(f"streak max mismatch: doc says {doc_max}, recomputed {res.max_us}")
    return errs


def format_result(res: StreakResult, at_commit: str) -> str:
    label = at_commit or res.end_commit or "none"
    if res.streak == 0:
        return f"streak=0 at {label} (last_reset={res.last_reset_commit}/{res.last_reset_run_id})"
    return (
        f"streak={res.streak} at {label} "
        f"(start={res.start_commit}, end={res.end_commit}, "
        f"last_reset={res.last_reset_commit}/{res.last_reset_run_id}, "
        f"min={res.min_us} us, median={res.median_us:.1f} us, max={res.max_us} us)"
    )


def run_self_test() -> int:
    # 1. Basic reset on failure even with mesh < 85000
    ents = [
        AttemptEntry("1", 1, "aaaaaaa", "101", "success", 50000, True),
        AttemptEntry("2", 1, "bbbbbbb", "102", "failure", 72830, True),
        AttemptEntry("3", 1, "ccccccc", "103", "success", 40000, True),
        AttemptEntry("3", 2, "ccccccc", "103", "success", 40000, True, reused=True),  # dedup
        AttemptEntry("4", 1, "ddddddd", "104", "success", 60000, True),
    ]
    r = compute_streak(ents)
    assert r.streak == 2 and r.start_commit == "ccccccc" and r.end_commit == "ddddddd", r
    assert r.last_reset_commit == "bbbbbbb" and r.last_reset_run_id == "2", r
    assert r.min_us == 40000 and r.median_us == 50000.0 and r.max_us == 60000, r
    assert r.total_distinct == 4, r

    # 2. Reset on >= 85000 even if result == success
    ents2 = [
        AttemptEntry("1", 1, "aaaaaaa", "201", "success", 50000, True),
        AttemptEntry("2", 1, "bbbbbbb", "202", "success", 85000, True),
    ]
    assert compute_streak(ents2).streak == 0

    # 3. Reset on not reached (None)
    ents3 = [
        AttemptEntry("1", 1, "aaaaaaa", "301", "success", 50000, True),
        AttemptEntry("2", 1, "bbbbbbb", "302", "failure", None, None),
    ]
    assert compute_streak(ents3).streak == 0

    # 4. Raw log parser (positive and negative)
    raw = '2026-12-19T06:20:00Z {\n2026-12-19T06:20:00Z   "chunk_lod0_mesh_us": 51591,\n2026-12-19T06:20:00Z   "ok": true\n2026-12-19T06:20:00Z }\n'
    assert extract_bench_json_from_log(raw) == (51591, True)
    assert extract_bench_json_from_log("no json here") is None

    # 5. Summary checker rejects stale 29/20 and 30/20
    with tempfile.TemporaryDirectory() as td:
        p = Path(td) / "hist.md"
        good_doc = (
            "- **Current consecutive streak `< 85,000 us` (since `bbbbbbb`):** "
            "**`2 / 20`** (`ccccccc..ddddddd`; `min = 40,000 us`, `median = 50,000.0 us`, `max = 60,000 us`).\n"
        )
        p.write_text(good_doc, encoding="utf-8")
        assert check_history_summary(p, r) == []

        for stale in ("29 / 20", "30 / 20"):
            p.write_text(good_doc.replace("2 / 20", stale), encoding="utf-8")
            assert check_history_summary(p, r), f"Expected rejection of {stale}"

    # 6. Raw logs dir test
    with tempfile.TemporaryDirectory() as td:
        d = Path(td)
        (d / "sample.log").write_text(raw, encoding="utf-8")
        parsed = extract_bench_json_from_log((d / "sample.log").read_text(encoding="utf-8"))
        assert parsed == (51591, True)

    print("OK: compute_windows_mesh_streak.py --self-test passed (all positive and negative checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--history",
        type=Path,
        default=Path("docs/verification_logs/windows_main_push_mesh_history.md"),
    )
    ap.add_argument("--from-github", action="store_true", help="Fetch raw push run logs from GitHub API")
    ap.add_argument("--repo", default="mkduncan/Procedural-Dungeons")
    ap.add_argument("--since-run", type=int, default=48827766979)
    ap.add_argument("--raw-logs-dir", type=Path, default=None, help="Parse saved *.log files in directory (diagnostic)")
    ap.add_argument("--at-commit", default="", help="Truncate streak computation at commit SHA prefix")
    ap.add_argument("--budget-us", type=int, default=85000)
    ap.add_argument("--check", action="store_true", help="Fail if history markdown summary disagrees with recomputed streak")
    ap.add_argument("--self-test", action="store_true", help="Run built-in unit checks")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if args.raw_logs_dir is not None:
        for lp in sorted(args.raw_logs_dir.glob("*.log")):
            res_log = extract_bench_json_from_log(lp.read_text(encoding="utf-8", errors="replace"))
            print(f"{lp.name}: {res_log}")
        return 0

    if args.from_github:
        entries = fetch_entries_from_github(args.repo, args.since_run, until_commit=args.at_commit)
    else:
        entries = parse_history_markdown(args.history)

    res = compute_streak(entries, budget_us=args.budget_us, at_commit=args.at_commit)
    print(format_result(res, args.at_commit))

    if args.check:
        errs = check_history_summary(args.history, res)
        if errs:
            print("ERROR: Windows mesh streak check FAILED:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1
        print(f"OK: {args.history} summary matches recomputed streak ({res.streak}/20).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
