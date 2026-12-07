#!/usr/bin/env python3
"""Generate or check the README.md benchmark table from recorded JSON benchmark data."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

START_MARKER = "<!-- BENCH_TABLE_START -->"
END_MARKER = "<!-- BENCH_TABLE_END -->"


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
    local = data.get("local_hardware")

    lines = [
        f"Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py) (verified in CI against drift).",
        "",
        f"- **CI Source:** [GitHub Actions run `{ci_meta['run_id']}`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/{ci_meta['run_id']}) on commit `{ci_meta['commit']}` ({ci_meta['date']}); median of `3` runs per runner.",
    ]
    if local:
        rf = local.get("bench", {}).get("render_frames", 12)
        lines.append(
            f"- **Local Hardware Source:** {local['machine']} ({local['os']}, GPU `{local['gpu']}`), commit `{local['commit']}` ({local['date']}); median of `3` runs, `{rf}` measured frames."
        )
    lines.append("")

    header = "| Metric | Spec Budget (§19.2) | Enforced in CI | Windows MSVC (CI) | Linux GCC 14 (CI) | Linux Clang 18 (CI) |"
    sep = "| :--- | :---: | :---: | :---: | :---: | :---: |"
    if local:
        header += " Local Hardware |"
        sep += " :---: |"
    lines.extend([header, sep])

    def row(metric: str, budget: str, enforced: str, v_msvc: str, v_gcc: str, v_clang: str, v_loc: str = "—") -> str:
        r = f"| {metric} | {budget} | {enforced} | {v_msvc} | {v_gcc} | {v_clang} |"
        if local:
            r += f" {v_loc} |"
        return r

    mb = msvc["bench"]
    gb = gcc["bench"]
    cb = clang["bench"]
    mv = msvc["verify_budgets"]
    gv = gcc["verify_budgets"]
    cv = clang["verify_budgets"]
    lb = local["bench"] if local else {}
    lv = local["verify_budgets"] if local else {}

    lines.append(row(
        "20 Hz sim tick 1T / NT (`islwe_bench`)",
        "`<= 4.00 ms`",
        "Yes",
        f"{fmt_us(mb['sim_tick_avg_us'])} / {fmt_us(mb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(gb['sim_tick_avg_us'])} / {fmt_us(gb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(cb['sim_tick_avg_us'])} / {fmt_us(cb['sim_parallel_tick_avg_us'])}",
        f"{fmt_us(lb.get('sim_tick_avg_us'))} / {fmt_us(lb.get('sim_parallel_tick_avg_us'))}",
    ))
    lines.append(row(
        "Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids)",
        "`<= 4.00 ms`",
        "Yes",
        fmt_us(mv["sim_tick_avg_us"]),
        fmt_us(gv["sim_tick_avg_us"]),
        fmt_us(cv["sim_tick_avg_us"]),
        fmt_us(lv.get("sim_tick_avg_us")),
    ))
    lines.append(row(
        "Cold chunk `(0,0,0)` LOD0 Surface Nets (`6,014` verts)",
        "`<= 85.00 ms` (`NDEBUG`)",
        "Yes (`NDEBUG`)",
        fmt_us(mb["chunk_lod0_mesh_us"]),
        fmt_us(gb["chunk_lod0_mesh_us"]),
        fmt_us(cb["chunk_lod0_mesh_us"]),
        fmt_us(lb.get("chunk_lod0_mesh_us")),
    ))
    lines.append(row(
        "48 kHz Early Reflections + 8-line FDN block (`islwe_bench`)",
        "`<= 600 µs`",
        "Yes",
        fmt_us(mb["audio_block_avg_us"]),
        fmt_us(gb["audio_block_avg_us"]),
        fmt_us(cb["audio_block_avg_us"]),
        fmt_us(lb.get("audio_block_avg_us")),
    ))
    lines.append(row(
        "Full-world working-set RAM (`--verify-budgets`)",
        "`<= 640 MiB`",
        "Yes",
        fmt_mib(mv["working_set_bytes"]),
        fmt_mib(gv["working_set_bytes"]),
        fmt_mib(cv["working_set_bytes"]),
        fmt_mib(lv.get("working_set_bytes")),
    ))
    lines.append(row(
        "Streamer estimated VRAM (`estimated_vram_bytes`, estimate)",
        "`<= 512 MiB`",
        "Yes",
        fmt_mib(mv["estimated_vram_bytes"]),
        fmt_mib(gv["estimated_vram_bytes"]),
        fmt_mib(cv["estimated_vram_bytes"]),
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
        fmt_vram(lb),
    ))
    lines.append(row(
        "Main-thread synchronous mesh stalls (`--verify-budgets`)",
        "`0`",
        "Yes",
        f"`{mv['main_thread_mesh_stalls']}`",
        f"`{gv['main_thread_mesh_stalls']}`",
        f"`{cv['main_thread_mesh_stalls']}`",
        f"`{lv.get('main_thread_mesh_stalls', 0)}`",
    ))
    lines.append(row(
        "Offscreen `1280×720` CPU frame time (`p50` / `p95` / `p99`)",
        "`<= 16.6 ms` *(60 FPS HW target)*",
        "No *(SW in CI)*",
        "— *(no GPU)*",
        fmt_frame_pct(gb, "cpu"),
        fmt_frame_pct(cb, "cpu"),
        fmt_frame_pct(lb, "cpu"),
    ))
    lines.append(row(
        "Offscreen `1280×720` GPU timestamp time (`p50` / `p95` / `p99`)",
        "`<= 16.6 ms` *(60 FPS HW target)*",
        "No *(SW in CI)*",
        "— *(no GPU)*",
        fmt_frame_pct(gb, "gpu"),
        fmt_frame_pct(cb, "gpu"),
        fmt_frame_pct(lb, "gpu"),
    ))
    if local and local.get("bench", {}).get("gpu_main_p50_us") is not None:
        lm = fmt_us(lb.get("gpu_main_p50_us"))
        ls = fmt_us(lb.get("gpu_shadow_p50_us"))
        lh = fmt_us(lb.get("gpu_hud_p50_us"))
        lines.append(row(
            "Local Iris Xe GPU pass breakdown (`main` / `shadow` / `HUD` `p50`)",
            "*(profiling)*",
            "No",
            "—",
            "—",
            "—",
            f"{lm} / {ls} / {lh}",
        ))
    if local and local.get("bench_low"):
        ll = local["bench_low"]
        lines.append(row(
            "Local Iris Xe `Low` tier (`1280×720`, shadows off, `300` frames GPU `p50`/`p95`)",
            "`<= 16.6 ms` *(60 FPS HW target)*",
            "No",
            "—",
            "—",
            "—",
            f"{fmt_us(ll.get('gpu_frame_p50_us'))} / {fmt_us(ll.get('gpu_frame_p95_us'))}",
        ))
    lines.append("")
    lines.append(
        "> **Caveat on CI & Local measurements:** Linux CI runs offscreen rendering on **Mesa Lavapipe** (CPU software Vulkan rasterizer), so Linux CI working-set RAM includes the Lavapipe driver footprint (whereas GPU-less Windows CI does not) and Linux CI frame times establish functional timestamp/pipeline telemetry rather than hardware GPU performance. Local Intel Iris Xe hardware numbers are 300-frame captures taken on an integrated mobile iGPU (`i5-1135G7`) after replacing 6× finite-difference shader noise with analytical 3D noise gradients (`vnoise_d`/`fbm3_d`), adding a vertex-only depth pre-pass (`1.0×` overdraw), and sorting chunks front-to-back: `1280×720 High` GPU `p50` improved from `64.13 ms` (`56.47 ms` main) to `23.98 ms` (`16.41 ms` main, `7.56 ms` 6-face shadow cubemap), and `1280×720 Low` (shadows off) reaches `12.06 ms` GPU `p50` / `14.70 ms` `p95` (`15.72 ms` CPU `p50`, clearing `60 FPS` on integrated graphics). Note that the local cold-chunk mesh time (`123.6 ms` for `12,200` 2-manifold vertices) was measured under background laptop CPU contention; clean CI runners remain the authoritative `<= 85 ms` gate, and the Part 19 `60 FPS` `High`-tier target on mid-range discrete desktop GPUs is **not verified in CI**."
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
    if cur.get("audio_underflows", 0) != 0:
        errors.append(f"{runner_key}.audio_underflows={cur.get('audio_underflows')} (must be 0)")
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--data", type=Path, default=Path("docs/benchmarks/ci_benchmarks.json"))
    ap.add_argument("--readme", type=Path, default=Path("README.md"))
    ap.add_argument("--check", action="store_true", help="Verify README.md matches generated table without modifying it")
    ap.add_argument("--compare-current", type=Path, default=None, help="Compare a fresh islwe_bench JSON against baseline")
    ap.add_argument("--runner-key", default="windows_msvc", help="CI baseline runner key for --compare-current")
    ap.add_argument("--tolerance", type=float, default=3.0, help="Allowed regression multiplier vs baseline")
    args = ap.parse_args()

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
        print("OK: README.md benchmark table matches docs/benchmarks/ci_benchmarks.json.")
        return 0

    updated = readme[:sidx] + expected_block + readme[eidx + len(END_MARKER) :]
    args.readme.write_text(updated, encoding="utf-8", newline="\n")
    print(f"Updated benchmark table in {args.readme} from {args.data}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
