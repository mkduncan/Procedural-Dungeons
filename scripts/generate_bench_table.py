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
        lines.append(
            f"- **Local Hardware Source:** {local['machine']} ({local['os']}, GPU `{local['gpu']}`), commit `{local['commit']}` ({local['date']}); median of `3` runs."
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
    lines.append("")
    lines.append(
        "> **Caveat on frame-time measurements:** Linux CI renders offscreen on **Mesa Lavapipe** (CPU software Vulkan rasterizer), so CI frame times establish functional timestamp/pipeline telemetry rather than hardware GPU performance. The Part 19 `60 FPS` (`16.6 ms`) interactive target on desktop GPU hardware is **not verified in CI**; local integrated/discrete GPU measurements are reported separately in the rightmost column."
    )
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--data", type=Path, default=Path("docs/benchmarks/ci_benchmarks.json"))
    ap.add_argument("--readme", type=Path, default=Path("README.md"))
    ap.add_argument("--check", action="store_true", help="Verify README.md matches generated table without modifying it")
    args = ap.parse_args()

    data = json.loads(args.data.read_text(encoding="utf-8"))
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
