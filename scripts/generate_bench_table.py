#!/usr/bin/env python3
"""Generate or check the README.md benchmark table from recorded JSON benchmark data."""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

START_MARKER = "<!-- BENCH_TABLE_START -->"
END_MARKER = "<!-- BENCH_TABLE_END -->"

ANSI_RE = re.compile(r"\x1b\[[0-9;]*[a-zA-Z]")
TS_RE = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?Z\s?")

CI_RUNNER_META: dict[str, tuple[str, dict[str, str]]] = {
    "linux_gcc": (
        "Linux x64 (GCC 14 Determinism)",
        {"runner": "ubuntu-24.04", "compiler": "GCC 14 (libstdc++)", "preset": "determinism"},
    ),
    "windows_msvc": (
        "Windows x64 (MSVC Determinism)",
        {"runner": "windows-2025", "preset": "determinism"},
    ),
    "linux_clang": (
        "Linux x64 (Clang 18 Determinism)",
        {"runner": "ubuntu-24.04", "compiler": "Clang 18 (libc++)", "preset": "determinism"},
    ),
    "linux_arm64": (
        "Linux ARM64 (GCC 14 Determinism)",
        {"runner": "ubuntu-24.04-arm", "compiler": "GCC 14 (libstdc++)", "preset": "determinism"},
    ),
}


def fmt_us(val: int | float | None) -> str:
    if val is None:
        return "—"
    v = float(val)
    if v >= 1000.0:
        return f"`{v / 1000.0:.2f} ms`"
    return f"`{int(round(v))} µs`"


def fmt_mib(val: int | None) -> str:
    if val is None:
        return "—"
    return f"`{val / (1024.0 * 1024.0):.2f} MiB` (`{val:,} B`)"


def fmt_frame_pct(obj: dict | None, prefix: str) -> str:
    if not obj or not obj.get("offscreen_render_ok"):
        return "— *(no GPU)*"
    if prefix == "gpu" and not obj.get("gpu_timestamps_valid"):
        return "— *(no timestamps)*"
    p50 = fmt_us(obj.get(f"{prefix}_frame_p50_us"))
    p95 = fmt_us(obj.get(f"{prefix}_frame_p95_us"))
    p99 = fmt_us(obj.get(f"{prefix}_frame_p99_us"))
    sw = " *(Lavapipe SW)*" if obj.get("gpu_is_software_rasterizer") else ""
    return f"{p50} / {p95} / {p99}{sw}"


def render_table(data: dict) -> str:
    ci_meta = data["ci"]
    msvc = ci_meta["windows_msvc"]
    gcc = ci_meta["linux_gcc"]
    clang = ci_meta["linux_clang"]
    arm64 = ci_meta.get("linux_arm64")
    local = data.get("local_hardware")

    ci_ver = ci_meta.get("engine_version", "2.3.2")
    ci_commit = ci_meta["commit"]
    tagged_ver = ci_meta.get("tagged_version")
    tag_suffix = f" (tag `v{tagged_ver}`)" if tagged_ver else ""
    col_tag = f"`{ci_commit}` CI"
    lines = [
        f"Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py).",
        "",
        f"- **CI Source (commit `{ci_commit}`{tag_suffix}):** [GitHub Actions run `{ci_meta['run_id']}`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/{ci_meta['run_id']}) on commit `{ci_commit}`, version `{ci_ver}` ({ci_meta['date']}); median of `3` runs per runner. This is the last full run before the release; the timings of a release are in its notes.",
    ]
    if local:
        rf = local.get("bench", {}).get("render_frames", 12)
        loc_ver = local.get("engine_version", "2.3.0")
        lines.append(
            f"- **Provisional Local Laptop Source (`v{loc_ver}`, static-scene offscreen bench + game-loop verify-budgets):** {local['machine']} ({local['os']}, GPU `{local['gpu']}`), commit `{local['commit']}` ({local['date']}); median of `3` runs, `{rf}` static frames (`islwe_bench --offscreen-render` re-submits one static frame `{rf}` times). All local laptop timings are provisional."
        )
    lines.append("")

    header = f"| Metric | Spec Budget (§16.3.1) | CI Gate | Windows MSVC ({col_tag}) | Linux GCC 14 ({col_tag}) | Linux Clang 18 ({col_tag}) |"
    sep = "| :--- | :---: | :---: | :---: | :---: | :---: |"
    if arm64:
        header += f" Linux ARM64 ({col_tag}) |"
        sep += " :---: |"
    if local:
        header += " Local Laptop (Provisional) |"
        sep += " :---: |"
    lines.extend([header, sep])

    def row(metric: str, budget: str, enforced: str, v_msvc: str, v_gcc: str, v_clang: str, v_arm64: str = "—", v_loc: str = "—") -> str:
        r = f"| {metric} | {budget} | {enforced} | {v_msvc} | {v_gcc} | {v_clang} |"
        if arm64:
            r += f" {v_arm64} |"
        if local:
            r += f" {v_loc} |"
        return r

    mb = msvc["bench"]
    gb = gcc["bench"]
    cb = clang["bench"]
    ab = arm64["bench"] if arm64 else {}
    mv = msvc["verify_budgets"]
    gv = gcc["verify_budgets"]
    cv = clang["verify_budgets"]
    av = arm64["verify_budgets"] if arm64 else {}
    lb = local["bench"] if local else {}
    lv = local["verify_budgets"] if local else {}

    lines.append(row(
        "20 Hz sim tick 1T / NT (`islwe_bench`)",
        "`<= 4.00 ms`",
        "Yes (all 4)",
        f"{fmt_us(mb['sim_tick_avg_us'])} / {fmt_us(mb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(gb['sim_tick_avg_us'])} / {fmt_us(gb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(cb['sim_tick_avg_us'])} / {fmt_us(cb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(ab.get('sim_tick_avg_us'))} / {fmt_us(ab.get('sim_parallel_tick_avg_us'))}",
        f"{fmt_us(lb.get('sim_tick_avg_us'))} / {fmt_us(lb.get('sim_parallel_tick_avg_us'))}",
    ))
    def fmt_vb_sim(obj: dict | None) -> str:
        if not obj or obj.get("sim_tick_avg_us") is None:
            return "—"
        s = fmt_us(obj.get("sim_tick_avg_us"))
        return f"{s} *(`ok=false`)*" if obj.get("ok") is False else s

    lines.append(row(
        "Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids)",
        "`<= 4.00 ms`",
        "Yes (all 4)",
        fmt_vb_sim(mv),
        fmt_vb_sim(gv),
        fmt_vb_sim(cv),
        fmt_vb_sim(av),
        fmt_vb_sim(lv),
    ))
    def fmt_lod0(obj: dict | None) -> str:
        if not obj or obj.get("chunk_lod0_mesh_us") is None:
            return "—"
        t = fmt_us(obj.get("chunk_lod0_mesh_us"))
        verts = obj.get("chunk_lod0_verts")
        ok = obj.get("ok")
        extra = []
        if verts is not None:
            extra.append(f"`{verts:,}` verts")
        if ok is False:
            extra.append("`ok=false`")
        return f"{t} ({', '.join(extra)})" if extra else t

    lines.append(row(
        "Cold chunk `(0,0,0)` LOD0 Surface Nets",
        "`<= 85.00 ms` (`NDEBUG`)",
        "Yes (all 4, `NDEBUG`)",
        fmt_lod0(mb),
        fmt_lod0(gb),
        fmt_lod0(cb),
        fmt_lod0(ab),
        fmt_lod0(lb),
    ))
    lines.append(row(
        "48 kHz Early Reflections + 8-line FDN block (`islwe_bench`)",
        "`<= 600 µs`",
        "Yes (all 4)",
        fmt_us(mb["audio_block_avg_us"]),
        fmt_us(gb["audio_block_avg_us"]),
        fmt_us(cb["audio_block_avg_us"]),
        fmt_us(ab.get("audio_block_avg_us")),
        fmt_us(lb.get("audio_block_avg_us")),
    ))
    lines.append(row(
        "Full-world working-set RAM (`--verify-budgets`)",
        "`<= 640 MiB`",
        "Yes (all 4)",
        fmt_mib(mv["working_set_bytes"]),
        fmt_mib(gv["working_set_bytes"]),
        fmt_mib(cv["working_set_bytes"]),
        fmt_mib(av.get("working_set_bytes")),
        fmt_mib(lv.get("working_set_bytes")),
    ))
    lines.append(row(
        "Streamer estimated VRAM (`estimated_vram_bytes`, estimate)",
        "`<= 512 MiB`",
        "Yes (all 4)",
        fmt_mib(mv["estimated_vram_bytes"]),
        fmt_mib(gv["estimated_vram_bytes"]),
        fmt_mib(cv["estimated_vram_bytes"]),
        fmt_mib(av.get("estimated_vram_bytes")),
        fmt_mib(lv.get("estimated_vram_bytes")),
    ))
    def fmt_vram(obj: dict | None) -> str:
        if not obj or not obj.get("vram_memory_budget_ext"):
            return "— *(no GPU)*"
        base = fmt_mib(obj.get("device_vram_used_bytes"))
        if obj.get("gpu_is_software_rasterizer"):
            return f"{base} *(host RAM, Lavapipe)*"
        return base

    lines.append(row(
        "Vulkan device-local VRAM (`VK_EXT_memory_budget`)",
        "`<= 512 MiB`",
        "No *(telemetry)*",
        "— *(no GPU)*",
        fmt_vram(gb),
        fmt_vram(cb),
        fmt_vram(ab),
        fmt_vram(lb),
    ))
    lines.append(row(
        "Main-thread synchronous mesh stalls (`--verify-budgets`)",
        "`0`",
        "Yes (all 4)",
        f"`{mv['main_thread_mesh_stalls']}`",
        f"`{gv['main_thread_mesh_stalls']}`",
        f"`{cv['main_thread_mesh_stalls']}`",
        f"`{av.get('main_thread_mesh_stalls')}`" if arm64 else "—",
        f"`{lv.get('main_thread_mesh_stalls', 0)}`",
    ))
    lines.append(row(
        "Offscreen `1280×720` static-scene CPU frame time (`p50` / `p95` / `p99`)",
        "`<= 16.6 ms` *(60 FPS HW target)*",
        "No *(SW in CI)*",
        "— *(no GPU)*",
        fmt_frame_pct(gb, "cpu"),
        fmt_frame_pct(cb, "cpu"),
        fmt_frame_pct(ab, "cpu"),
        fmt_frame_pct(lb, "cpu"),
    ))
    lines.append(row(
        "Offscreen `1280×720` static-scene GPU timestamp time (`p50` / `p95` / `p99`)",
        "`<= 16.6 ms` *(60 FPS HW target)*",
        "No *(SW in CI)*",
        "— *(no GPU)*",
        fmt_frame_pct(gb, "gpu"),
        fmt_frame_pct(cb, "gpu"),
        fmt_frame_pct(ab, "gpu"),
        fmt_frame_pct(lb, "gpu"),
    ))
    if local and lv.get("cpu_frame_p50_us") is not None:
        lines.append(row(
            "Game-loop `--verify-budgets` `High` `1280×720` CPU / GPU `p50` (`p95` CPU)",
            "`<= 16.6 ms` *(60 FPS HW target)*",
            "No",
            "—",
            "—",
            "—",
            "—",
            f"{fmt_us(lv.get('cpu_frame_p50_us'))} / {fmt_us(lv.get('gpu_frame_p50_us'))} (`p95` {fmt_us(lv.get('cpu_frame_p95_us'))})",
        ))
    if local and local.get("bench", {}).get("gpu_main_p50_us") is not None:
        lm = fmt_us(lb.get("gpu_main_p50_us"))
        ls = fmt_us(lb.get("gpu_shadow_p50_us"))
        lh = fmt_us(lb.get("gpu_hud_p50_us"))
        lines.append(row(
            "Local Iris Xe static-scene GPU pass breakdown (`main` / `shadow` / `HUD` `p50`)",
            "*(profiling)*",
            "No",
            "—",
            "—",
            "—",
            "—",
            f"{lm} / {ls} / {lh}",
        ))
    if local and local.get("bench_low"):
        ll = local["bench_low"]
        lines.append(row(
            "Local Iris Xe `Low` static-scene (`1280×720`, shadows off, GPU `p50`/`p95`; CPU `p95`)",
            "`<= 16.6 ms` *(60 FPS HW target)*",
            "No",
            "—",
            "—",
            "—",
            "—",
            f"{fmt_us(ll.get('gpu_frame_p50_us'))} / {fmt_us(ll.get('gpu_frame_p95_us'))}; CPU `p95` {fmt_us(ll.get('cpu_frame_p95_us'))}",
        ))
    lines.append("")
    ci_col_desc = "four CI columns (`windows-2025`, `ubuntu-24.04`, and `ubuntu-24.04-arm`)" if arm64 else "three CI columns (`windows-2025` and `ubuntu-24.04`)"
    vb_fail_notes = [
        f"{lbl} `{obj['sim_tick_avg_us'] / 1000.0:.2f} ms`"
        for lbl, obj in (("Windows MSVC", mv), ("Linux GCC 14", gv), ("Linux Clang 18", cv), ("Linux ARM64", av))
        if obj and obj.get("ok") is False
    ]
    vb_clause = (
        f"all `islwe_bench` CPU, cold LOD0 Surface Nets (`<= 85 ms`), audio, RAM, estimated-VRAM, and mesh-stall budgets pass (`ok=true`); `--verify-budgets` `4.00 ms` sim budget reported `ok=false` on {', '.join(vb_fail_notes)}"
        if vb_fail_notes
        else "all hard CPU, cold LOD0 Surface Nets (`<= 85 ms`), audio, RAM, estimated-VRAM, and mesh-stall budgets pass (`ok=true`)"
    )
    if local:
        local_clause = " Local hardware figures are provisional captures; see `docs/VERIFICATION.md`."
        title = "Caveat on CI Software Rasterizer & Provisional Local Measurements"
    else:
        local_clause = " Local laptop measurements are excluded from this table; CI runs are the evidence of record (Phase 10 A0 GPU timing is covered separately)."
        title = "Caveat on CI Software Rasterizer & Budget Enforcement"
    lines.append(
        f"> **{title}:** The {ci_col_desc} are **commit `{ci_commit}`**{tag_suffix} GitHub Actions runs on standard free runners, where {vb_clause}. Linux CI executes offscreen Vulkan 1.3 rendering on **Mesa Lavapipe** (CPU software rasterizer), so CI frame times and `VK_EXT_memory_budget` (host RAM) do not represent discrete GPU performance. **CI budget enforcement:** all four determinism jobs (`Windows x64`, `Linux GCC 14`, `Linux Clang 18`, and `Linux ARM64`) enforce both `--verify-budgets` (including the separate `A0` `Low` check on `Linux GCC 14`) and `islwe_bench` with `set -o pipefail`, explicit boolean `ok == true` validation via `scripts/check_budget_json.py`, and `scripts/generate_bench_table.py --compare-current --tolerance 3.0` (both checkers run `--self-test` against failing inputs in CI). `Linux ARM64 (GCC 14 Determinism)` is not a required branch-protection check on `main`.{local_clause} The §1.3 / §16.3.1 `60 FPS` `High`-tier target on mid-range discrete desktop GPUs is **not verified**."
    )
    return "\n".join(lines)


def compare_current_bench(baseline_data: dict, current_path: Path, runner_key: str, tolerance: float) -> list[str]:
    errors: list[str] = []
    cur = json.loads(current_path.read_text(encoding="utf-8"))
    ref_runner = baseline_data.get("ci", {}).get(runner_key)
    if not ref_runner:
        return [f"Runner key '{runner_key}' not found in baseline ci_benchmarks.json"]
    ref = ref_runner.get("bench", {})
    checks = [
        ("sim_tick_avg_us", 4000),
        ("audio_block_avg_us", 600),
        ("chunk_lod0_mesh_us", 85000),
        ("working_set_bytes", 671088640),
    ]
    for key, hard_budget in checks:
        if key not in cur or key not in ref:
            continue
        c_val = float(cur[key])
        r_val = float(ref[key])
        limit = min(float(hard_budget), max(r_val * tolerance, r_val + 150.0))
        if c_val > float(hard_budget):
            errors.append(f"{runner_key}.{key}={c_val:.0f} exceeds hard budget {hard_budget}")
        elif c_val > limit:
            errors.append(
                f"{runner_key}.{key}={c_val:.0f} regressed beyond {tolerance:.1f}x baseline ({r_val:.0f}; limit {limit:.0f})"
            )
    if cur.get("ok") is not True:
        errors.append(f"{runner_key}.ok={cur.get('ok')!r} (must be boolean true)")
    if cur.get("audio_underflows", 0) != 0:
        errors.append(f"{runner_key}.audio_underflows={cur.get('audio_underflows')} (must be 0)")
    return errors


def _version_key(version: str) -> tuple[int, ...]:
    return tuple(int(p) for p in version.split("."))


def validate_bench_source(
    data: dict,
    rendered: str,
    release: str,
    released: list[str],
    version_at: Callable[[str], str | None],
) -> list[str]:
    """Verify that the table names what it measured, and that this is the version of the release or the one before it.

    `released` lists the versions that have a tag; `version_at` gives the version of a commit, or None.
    """
    req = release.strip().lstrip("v")
    ci_meta = data.get("ci")
    if not isinstance(ci_meta, dict):
        return ["ci_benchmarks.json missing 'ci' object"]
    measured = ci_meta.get("engine_version")
    commit = ci_meta.get("commit")
    errors: list[str] = []
    if data.get("engine_version") != measured:
        errors.append(f"ci_benchmarks.json names two versions: {data.get('engine_version')!r} and {measured!r}")
    earlier = [v for v in released if _version_key(v) < _version_key(req)]
    allowed = {req, *([max(earlier, key=_version_key)] if earlier else [])}
    if measured not in allowed:
        errors.append(f"measured version {measured!r} is neither the release nor the one before it ({sorted(allowed)})")
    at_commit = version_at(str(commit))
    if at_commit != measured:
        errors.append(f"commit {commit} has version {at_commit!r}, but the table says {measured!r}")
    if f"version `{measured}`" not in rendered or f"commit `{commit}`" not in rendered:
        errors.append("the table does not name the version and the commit it measured")
    tagged_ver = ci_meta.get("tagged_version")
    if tagged_ver not in (None, "", measured):
        errors.append(f"ci_benchmarks.json ci.tagged_version={tagged_ver!r} != measured {measured!r}")
    return errors


def _released_versions() -> list[str]:
    out = subprocess.run(["git", "tag", "--list", "v*"], capture_output=True, text=True, check=True).stdout
    return [t[1:] for t in out.split() if re.fullmatch(r"v\d+\.\d+\.\d+", t)]


def _version_at_commit(commit: str) -> str | None:
    res = subprocess.run(["git", "show", f"{commit}:CMakeLists.txt"], capture_output=True, text=True, encoding="utf-8")
    return _parse_project_version(res.stdout) if res.returncode == 0 else None


def _parse_project_version(cmake_text: str) -> str | None:
    m = re.search(r"^\s*project\(ISLWE\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", cmake_text, re.MULTILINE)
    return m.group(1) if m else None


def _read_cmake_project_version(cmake_path: Path) -> str:
    version = _parse_project_version(cmake_path.read_text(encoding="utf-8"))
    if version is None:
        raise ValueError(f"Could not parse project(ISLWE VERSION ...) from {cmake_path}")
    return version


def extract_bench_and_verify_from_log(log_text: str) -> tuple[dict, dict]:
    """Extract islwe_bench and High-tier --verify-budgets JSON objects from a CI job log."""
    lines = [TS_RE.sub("", ANSI_RE.sub("", line)) for line in log_text.splitlines()]
    blocks: list[dict] = []
    cur: list[str] | None = None
    depth = 0
    for raw in lines:
        s = raw.strip()
        if cur is None:
            if s.startswith("{"):
                if s.endswith("}"):
                    try:
                        obj = json.loads(s)
                        if isinstance(obj, dict):
                            blocks.append(obj)
                    except json.JSONDecodeError:
                        pass
                else:
                    cur = [s]
                    depth = s.count("{") - s.count("}")
        else:
            cur.append(s)
            depth += s.count("{") - s.count("}")
            if depth <= 0:
                try:
                    obj = json.loads("\n".join(cur))
                    if isinstance(obj, dict):
                        blocks.append(obj)
                except json.JSONDecodeError:
                    pass
                cur = None
                depth = 0

    bench_obj: dict | None = None
    verify_obj: dict | None = None
    for obj in blocks:
        if "chunk_lod0_mesh_us" in obj and "sim_tick_avg_us" in obj and "audio_block_avg_us" in obj:
            bench_obj = obj
        elif obj.get("mode") == "verify-budgets" and obj.get("quality_tier") == "High":
            verify_obj = obj

    if bench_obj is None:
        raise ValueError("Missing islwe_bench JSON object in job log")
    if verify_obj is None:
        raise ValueError("Missing High-tier verify-budgets JSON object in job log")
    if bench_obj.get("ok") is not True:
        raise ValueError(f"islwe_bench ok must be boolean true (got {bench_obj.get('ok')!r})")
    if verify_obj.get("ok") is not True:
        raise ValueError(f"verify-budgets ok must be boolean true (got {verify_obj.get('ok')!r})")
    return bench_obj, verify_obj


def _gh_api_json(endpoint: str) -> dict:
    raw = subprocess.check_output(["gh", "api", endpoint], text=True, encoding="utf-8", errors="replace")
    return json.loads(raw)


def _gh_job_log(repo: str, job_id: int) -> str:
    endpoint = f"repos/{repo}/actions/jobs/{job_id}/logs"
    res = subprocess.run(
        ["gh", "api", "--allow-escape-sequences", endpoint],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )
    if res.returncode != 0 and "unknown flag" in res.stderr:
        res = subprocess.run(
            ["gh", "api", endpoint],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
    if res.returncode != 0:
        raise RuntimeError(f"Failed to download log for job {job_id}: {res.stderr.strip()}")
    return res.stdout


def fetch_ci_benchmarks_from_run(
    repo: str,
    run_id: str,
    engine_version: str,
    tagged_version: str | None = None,
) -> dict:
    """Fetch and assemble ci_benchmarks.json verbatim from a green GitHub Actions CI run."""
    run = _gh_api_json(f"repos/{repo}/actions/runs/{run_id}")
    if run.get("status") != "completed" or run.get("conclusion") != "success":
        raise ValueError(
            f"CI run {run_id} is not completed/success (status={run.get('status')!r}, conclusion={run.get('conclusion')!r})"
        )
    jobs_resp = _gh_api_json(f"repos/{repo}/actions/runs/{run_id}/jobs?per_page=50")
    jobs_by_name = {j.get("name"): j for j in jobs_resp.get("jobs", [])}

    head_sha = str(run.get("head_sha", ""))
    commit_short = head_sha[:7]
    run_date = str(run.get("created_at", ""))[:10]
    run_url = str(run.get("html_url") or f"https://github.com/{repo}/actions/runs/{run_id}")
    ver = engine_version.strip().lstrip("v")
    tag_ver = tagged_version.strip().lstrip("v") if tagged_version else None
    tag_clause = f" on tag v{tag_ver} commit {commit_short}" if tag_ver else f" on commit {commit_short}"
    ci_block: dict = {
        "engine_version": ver,
    }
    if tag_ver:
        ci_block["tagged_version"] = tag_ver
    ci_block["note"] = (
        f"Recorded verbatim from green GitHub Actions CI run {run_id}{tag_clause} ({run_date}); "
        "all 4 determinism targets ok=true on both islwe_bench and High-tier --verify-budgets."
    )
    ci_block["run_id"] = str(run_id)
    ci_block["run_url"] = run_url
    ci_block["commit"] = commit_short
    ci_block["date"] = run_date

    for runner_key, (job_name, meta) in CI_RUNNER_META.items():
        job = jobs_by_name.get(job_name)
        if not job:
            raise ValueError(f"CI run {run_id} missing required job {job_name!r}")
        if job.get("conclusion") != "success":
            raise ValueError(f"CI run {run_id} job {job_name!r} conclusion={job.get('conclusion')!r} != 'success'")
        log_text = _gh_job_log(repo, int(job["id"]))
        bench_obj, verify_obj = extract_bench_and_verify_from_log(log_text)
        entry = dict(meta)
        entry["bench"] = bench_obj
        entry["verify_budgets"] = verify_obj
        ci_block[runner_key] = entry

    return {
        "schema_version": 1,
        "engine_version": ver,
        "ci": ci_block,
    }


def run_self_test() -> int:
    base = {
        "ci": {
            "test_runner": {
                "bench": {
                    "sim_tick_avg_us": 100,
                    "audio_block_avg_us": 20,
                    "chunk_lod0_mesh_us": 40000,
                    "working_set_bytes": 100000000,
                    "audio_underflows": 0,
                    "ok": True,
                }
            }
        }
    }
    with tempfile.TemporaryDirectory() as td:
        p = Path(td) / "cur.json"
        good = dict(base["ci"]["test_runner"]["bench"])
        p.write_text(json.dumps(good), encoding="utf-8")
        assert compare_current_bench(base, p, "test_runner", 3.0) == []

        for label, mutate in [
            ("hard_budget", lambda d: d.update(chunk_lod0_mesh_us=90000)),
            ("regression", lambda d: d.update(sim_tick_avg_us=500)),
            ("underflow", lambda d: d.update(audio_underflows=1)),
            ("ok_false", lambda d: d.update(ok=False)),
            ("ok_missing", lambda d: d.pop("ok", None)),
        ]:
            bad = dict(good)
            mutate(bad)
            p.write_text(json.dumps(bad), encoding="utf-8")
            errs = compare_current_bench(base, p, "test_runner", 3.0)
            assert errs, f"expected failure for {label}"

        p.write_text(json.dumps(good), encoding="utf-8")
        assert compare_current_bench(base, p, "missing_runner", 3.0), "expected failure for missing_runner"

    # Verify render_table labels columns by commit and never labels an untagged commit with a version tag
    fake_bench = {
        "sim_tick_avg_us": 50, "sim_parallel_tick_avg_us": 45, "chunk_lod0_mesh_us": 40000,
        "chunk_lod0_verts": 11585, "audio_block_avg_us": 12, "ok": True,
    }
    fake_vb = {
        "sim_tick_avg_us": 150, "working_set_bytes": 100000000, "estimated_vram_bytes": 30000000,
        "main_thread_mesh_stalls": 0, "ok": True,
    }
    fake_data = {
        "engine_version": "9.9.9",
        "ci": {
            "engine_version": "9.9.9",
            "commit": "abc1234",
            "run_id": "12345678901",
            "date": "2026-12-19",
            "windows_msvc": {"bench": fake_bench, "verify_budgets": fake_vb},
            "linux_gcc": {"bench": fake_bench, "verify_budgets": fake_vb},
            "linux_clang": {"bench": fake_bench, "verify_budgets": fake_vb},
            "linux_arm64": {"bench": fake_bench, "verify_budgets": fake_vb},
        }
    }
    rendered = render_table(fake_data)
    assert "Windows MSVC (`abc1234` CI)" in rendered, rendered
    assert "v9.9.9 CI" not in rendered, rendered
    assert "(tag `v9.9.9`)" not in rendered, rendered
    fake_data["ci"]["tagged_version"] = "9.9.9"
    rendered_tagged = render_table(fake_data)
    assert "(tag `v9.9.9`)" in rendered_tagged, rendered_tagged

    # What the table measured: the version of the release or of the one before it, named with its commit
    tags = ["9.9.7", "9.9.8", "9.10.0"]
    for release in ("9.9.9", "v9.9.9", "9.10.0", "9.9.10"):
        known = tags + (["9.9.9"] if release != "v9.9.9" else [])
        assert validate_bench_source(fake_data, rendered_tagged, release, known, lambda c: "9.9.9") == [], release
    for label, args in {
        "two versions": (dict(fake_data, engine_version="9.9.8"), rendered_tagged, "9.9.9", tags, lambda c: "9.9.9"),
        "older than the last release": (fake_data, rendered_tagged, "9.10.1", tags, lambda c: "9.9.9"),
        "newer than the release": (fake_data, rendered_tagged, "9.9.8", tags, lambda c: "9.9.9"),
        "another version at the commit": (fake_data, rendered_tagged, "9.9.9", tags, lambda c: "9.9.8"),
        "unknown commit": (fake_data, rendered_tagged, "9.9.9", tags, lambda c: None),
        "version not in the table": (fake_data, rendered.replace("version `9.9.9`", ""), "9.9.9", tags, lambda c: "9.9.9"),
        "another tag": (
            dict(fake_data, ci=dict(fake_data["ci"], tagged_version="9.9.8")), rendered_tagged, "9.9.9", tags, lambda c: "9.9.9",
        ),
    }.items():
        assert validate_bench_source(*args), f"expected an error: {label}"

    # Log extraction checks (1 positive, 3 negative)
    sample_log_lines = [
        "2026-12-22T17:00:00.1234567Z \x1b[32mRunning gates...\x1b[0m",
        '2026-12-22T17:00:01.0000000Z {"mode":"determinism-check","ok":true}',
        "2026-12-22T17:00:02.0000000Z {",
        '2026-12-22T17:00:02.0000000Z   "mode": "verify-budgets",',
        '2026-12-22T17:00:02.0000000Z   "quality_tier": "High",',
        '2026-12-22T17:00:02.0000000Z   "sim_tick_avg_us": 200,',
        '2026-12-22T17:00:02.0000000Z   "ok": true',
        "2026-12-22T17:00:02.0000000Z }",
        '2026-12-22T17:00:03.0000000Z {"mode":"verify-budgets","quality_tier":"Low","sim_tick_avg_us":150,"ok":true}',
        '2026-12-22T17:00:04.0000000Z {"chunk_lod0_mesh_us":45000,"sim_tick_avg_us":60,"audio_block_avg_us":11,"ok":true}',
        '2026-12-22T17:00:05.0000000Z {"mode":"smoke","ok":true}',
    ]
    sample_log = "\n".join(sample_log_lines) + "\n"
    b_ok, v_ok = extract_bench_and_verify_from_log(sample_log)
    assert b_ok["chunk_lod0_mesh_us"] == 45000 and v_ok["quality_tier"] == "High" and v_ok["sim_tick_avg_us"] == 200

    for label, bad_log in [
        ("missing_bench", sample_log.replace("chunk_lod0_mesh_us", "other_key")),
        ("verify_ok_false", sample_log.replace('"ok": true', '"ok": false', 1)),
        ("bench_ok_false", sample_log.replace('"audio_block_avg_us":11,"ok":true', '"audio_block_avg_us":11,"ok":false')),
    ]:
        failed = False
        try:
            extract_bench_and_verify_from_log(bad_log)
        except ValueError:
            failed = True
        assert failed, f"expected ValueError for {label}"

    print(
        "OK: generate_bench_table.py --self-test passed "
        "(compare: 1+/6-, source: 4+/7-, log-extract: 1+/3-, and commit-label checks)."
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--data", type=Path, default=Path("docs/benchmarks/ci_benchmarks.json"))
    ap.add_argument("--readme", type=Path, default=Path("README.md"))
    ap.add_argument("--check", action="store_true", help="Verify README.md matches generated table without modifying it")
    ap.add_argument(
        "--release",
        default=None,
        help="With --check, fail unless the table names what it measured: this version or the release before it",
    )
    ap.add_argument("--from-ci-run", default=None, help="Fetch ci_benchmarks.json verbatim from a green GitHub Actions CI run ID")
    ap.add_argument("--repo", default="mkduncan/Procedural-Dungeons", help="GitHub owner/repo for --from-ci-run")
    ap.add_argument(
        "--engine-version",
        default=None,
        help="Engine version string for --from-ci-run (defaults to CMakeLists.txt project version)",
    )
    ap.add_argument(
        "--tagged-version",
        default=None,
        help="Optional release tag version label (e.g. 3.3.0) when --from-ci-run points to a tagged commit",
    )
    ap.add_argument("--out-data", type=Path, default=None, help="Output JSON path for --from-ci-run (defaults to --data)")
    ap.add_argument("--no-update-readme", action="store_true", help="With --from-ci-run, write JSON without modifying --readme")
    ap.add_argument("--compare-current", type=Path, default=None, help="Compare a fresh islwe_bench JSON against baseline")
    ap.add_argument("--runner-key", default="windows_msvc", help="CI baseline runner key for --compare-current")
    ap.add_argument("--tolerance", type=float, default=3.0, help="Allowed regression multiplier vs baseline")
    ap.add_argument("--self-test", action="store_true", help="Run built-in self-test with failing benchmark inputs")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()

    if args.from_ci_run is not None:
        eng_ver = args.engine_version or _read_cmake_project_version(Path("CMakeLists.txt"))
        data = fetch_ci_benchmarks_from_run(args.repo, args.from_ci_run, eng_ver, args.tagged_version)
        out_path = args.out_data or args.data
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")
        print(f"Wrote CI benchmark JSON from run {args.from_ci_run} to {out_path}.")
        if args.no_update_readme:
            return 0
    else:
        data = json.loads(args.data.read_text(encoding="utf-8"))

    if args.compare_current is not None:
        errs = compare_current_bench(data, args.compare_current, args.runner_key, args.tolerance)
        if errs:
            print("Benchmark regression check FAILED:", file=sys.stderr)
            for e in errs:
                print(f"  - {e}", file=sys.stderr)
            return 1
        print(f"OK: {args.compare_current} within {args.tolerance:.1f}x of baseline '{args.runner_key}' and hard budgets.")
        return 0
    rendered = render_table(data)
    readme = args.readme.read_text(encoding="utf-8")

    sidx = readme.find(START_MARKER)
    eidx = readme.find(END_MARKER)
    if sidx < 0 or eidx < 0 or eidx < sidx:
        print(f"ERROR: Could not find {START_MARKER} .. {END_MARKER} markers in {args.readme}", file=sys.stderr)
        return 1

    expected_block = f"{START_MARKER}\n{rendered}\n{END_MARKER}"
    current_block = readme[sidx : eidx + len(END_MARKER)]
    if args.check:
        if current_block != expected_block:
            print("ERROR: README.md benchmark table drifted from docs/benchmarks/ci_benchmarks.json. Run scripts/generate_bench_table.py.", file=sys.stderr)
            return 1
        if args.release is not None:
            src_errs = validate_bench_source(data, rendered, args.release, _released_versions(), _version_at_commit)
            if src_errs:
                print(f"ERROR: Benchmark table check failed for release {args.release}:", file=sys.stderr)
                for e in src_errs:
                    print(f"  - {e}", file=sys.stderr)
                return 1
            print(f"OK: README.md benchmark table matches {args.data} and names version {data['ci']['engine_version']}.")
            return 0
        print("OK: README.md benchmark table matches docs/benchmarks/ci_benchmarks.json.")
        return 0

    updated = readme[:sidx] + expected_block + readme[eidx + len(END_MARKER) :]
    args.readme.write_text(updated, encoding="utf-8", newline="\n")
    print(f"Updated benchmark table in {args.readme} from {args.data}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
