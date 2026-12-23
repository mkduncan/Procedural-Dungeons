#!/usr/bin/env python3
"""Verify sharper Low-tier upscaling on an unpacked release package.

Checks:
1. islwe_bench --runs 1 --offscreen-render --quality low --width 1440 --height 900 --frames 60
   (SharpenedBicubic default vs Bilinear baseline timing)
2. islwe_bench --verify-upscale-quality (4 reference scenes strictly lower RMSE and MAE,
   GPU upscale p50 <= max_gpu_upscale_ms)
3. islwe_game --frames 60 --no-messagebox --startup-log <tmp> --screenshot <tmp.bmp>
   (reaches first_frame, Low tier 968x605 -> 1440x900, frame p50 <= max_frame_p50_ms,
   valid non-black 1440x900 BMP)
"""

from __future__ import annotations

import argparse
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any


def _parse_json_line(stdout: str) -> dict[str, Any]:
    for line in reversed(stdout.splitlines()):
        line = line.strip()
        if line.startswith("{") and line.endswith("}"):
            return json.loads(line)
    raise ValueError(f"no JSON object found in stdout ({len(stdout)} bytes)")


def _inspect_bmp(path: Path, expected_w: int, expected_h: int) -> tuple[bool, float, str]:
    if not path.exists():
        return False, 0.0, f"missing BMP: {path}"
    data = path.read_bytes()
    if len(data) < 54 or data[:2] != b"BM":
        return False, 0.0, "invalid BMP header"
    pix_off = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    h_abs = abs(h)
    if w != expected_w or h_abs != expected_h or bpp != 24:
        return False, 0.0, f"unexpected BMP format {w}x{h} {bpp}bpp"
    stride = ((w * 3) + 3) & ~3
    if len(data) < pix_off + stride * h_abs:
        return False, 0.0, "truncated BMP pixel data"
    luma_sum = 0.0
    n_pix = w * h_abs
    for y in range(0, h_abs, 4):
        row_off = pix_off + y * stride
        for x in range(0, w, 4):
            i = row_off + x * 3
            b, g, r = data[i], data[i + 1], data[i + 2]
            luma_sum += 0.2126 * r + 0.7152 * g + 0.0722 * b
    sampled = ((h_abs + 3) // 4) * ((w + 3) // 4)
    mean_luma = luma_sum / max(1, sampled)
    if mean_luma <= 1.0:
        return False, mean_luma, f"BMP appears black (mean_luma={mean_luma:.3f})"
    return True, mean_luma, "ok"


def _parse_kv_line(text: str, phase: str) -> dict[str, str]:
    marker = f"phase={phase} status=ok"
    for line in text.splitlines():
        if marker in line:
            kv: dict[str, str] = {}
            for m in re.finditer(r'([a-zA-Z0-9_]+)=("[^"]*"|\S+)', line):
                kv[m.group(1)] = m.group(2).strip('"')
            return kv
    return {}


def evaluate_results(
    bench_bicubic: dict[str, Any],
    bench_bilinear: dict[str, Any],
    quality: dict[str, Any],
    game_log_text: str,
    game_exit_code: int,
    bmp_ok: bool,
    bmp_reason: str,
    max_gpu_upscale_ms: float,
    max_frame_p50_ms: float,
) -> tuple[bool, list[str], dict[str, Any]]:
    errors: list[str] = []
    max_up_us = max_gpu_upscale_ms * 1000.0

    # 1. Bicubic offscreen bench check
    if not bench_bicubic.get("ok"):
        errors.append("bench_bicubic.ok is not true")
    if not bench_bicubic.get("gpu_timestamps_valid"):
        errors.append("bench_bicubic.gpu_timestamps_valid is not true")
    if bench_bicubic.get("upscale_filter") != "sharpened_bicubic":
        errors.append(f"bench_bicubic.upscale_filter={bench_bicubic.get('upscale_filter')!r} != 'sharpened_bicubic'")
    if bench_bicubic.get("scene_width") != 968 or bench_bicubic.get("scene_height") != 605:
        errors.append(
            f"bench_bicubic scene size {bench_bicubic.get('scene_width')}x{bench_bicubic.get('scene_height')} != 968x605"
        )
    b_up_us = bench_bicubic.get("gpu_upscale_p50_us")
    if not isinstance(b_up_us, (int, float)) or b_up_us > max_up_us:
        errors.append(f"bench_bicubic.gpu_upscale_p50_us={b_up_us!r} > {max_up_us:.1f}")

    # 2. Bilinear baseline bench check
    if not bench_bilinear.get("ok"):
        errors.append("bench_bilinear.ok is not true")
    if bench_bilinear.get("upscale_filter") != "bilinear":
        errors.append(f"bench_bilinear.upscale_filter={bench_bilinear.get('upscale_filter')!r} != 'bilinear'")

    # 3. Quality proof check (non-vacuous 4 scenes)
    if not quality.get("ok"):
        errors.append("quality.ok is not true")
    if not quality.get("gpu_timestamps_valid"):
        errors.append("quality.gpu_timestamps_valid is not true")
    q_up_us = quality.get("gpu_upscale_p50_us")
    if not isinstance(q_up_us, (int, float)) or q_up_us > max_up_us:
        errors.append(f"quality.gpu_upscale_p50_us={q_up_us!r} > {max_up_us:.1f}")
    scenes = quality.get("scenes")
    if not isinstance(scenes, list) or len(scenes) < 4:
        errors.append(f"quality.scenes must contain >= 4 scenes, got {0 if not isinstance(scenes, list) else len(scenes)}")
    else:
        for sc in scenes:
            name = sc.get("scene", "?")
            bil_r = sc.get("bilinear_rmse_x1000")
            bic_r = sc.get("bicubic_rmse_x1000")
            bil_m = sc.get("bilinear_mae_x1000")
            bic_m = sc.get("bicubic_mae_x1000")
            if not all(isinstance(v, (int, float)) for v in (bil_r, bic_r, bil_m, bic_m)):
                errors.append(f"scene {name} missing numeric RMSE/MAE metrics")
                continue
            if not (bic_r < bil_r):
                errors.append(f"scene {name} bicubic_rmse_x1000={bic_r} >= bilinear_rmse_x1000={bil_r}")
            if not (bic_m < bil_m):
                errors.append(f"scene {name} bicubic_mae_x1000={bic_m} >= bilinear_mae_x1000={bil_m}")

    # 4. Packaged game run check
    if game_exit_code != 0:
        errors.append(f"islwe_game exited with {game_exit_code}")
    ff_kv = _parse_kv_line(game_log_text, "first_frame")
    if not ff_kv:
        errors.append("startup.log missing phase=first_frame status=ok")
    qt_kv = _parse_kv_line(game_log_text, "quality_tier")
    if qt_kv.get("tier") != "low":
        errors.append(f"quality_tier.tier={qt_kv.get('tier')!r} != 'low'")
    if qt_kv.get("render_scale_q8") != "172":
        errors.append(f"quality_tier.render_scale_q8={qt_kv.get('render_scale_q8')!r} != '172'")
    if qt_kv.get("scene_width") != "968" or qt_kv.get("scene_height") != "605":
        errors.append(
            f"quality_tier scene size {qt_kv.get('scene_width')}x{qt_kv.get('scene_height')} != 968x605"
        )
    ex_kv = _parse_kv_line(game_log_text, "exit")
    p50_raw = ex_kv.get("frame_time_p50_ms")
    try:
        p50_ms = float(p50_raw) if p50_raw is not None else float("inf")
    except ValueError:
        p50_ms = float("inf")
    if p50_ms > max_frame_p50_ms:
        errors.append(f"game frame_time_p50_ms={p50_ms:.3f} > {max_frame_p50_ms:.3f}")
    if not bmp_ok:
        errors.append(f"game screenshot failed: {bmp_reason}")

    summary: dict[str, Any] = {
        "ok": len(errors) == 0,
        "errors": errors,
        "gpu_name": bench_bicubic.get("gpu_name", ""),
        "gpu_upscale_p50_us_bench": b_up_us,
        "gpu_upscale_p50_us_bilinear": bench_bilinear.get("gpu_upscale_p50_us"),
        "gpu_upscale_p50_us_quality": q_up_us,
        "mean_bilinear_rmse_x1000": quality.get("mean_bilinear_rmse_x1000"),
        "mean_bicubic_rmse_x1000": quality.get("mean_bicubic_rmse_x1000"),
        "mean_bilinear_mae_x1000": quality.get("mean_bilinear_mae_x1000"),
        "mean_bicubic_mae_x1000": quality.get("mean_bicubic_mae_x1000"),
        "scenes": scenes,
        "game_frame_time_p50_ms": p50_ms if p50_ms != float("inf") else None,
        "game_frame_time_p99_ms": float(ex_kv["frame_time_p99_ms"]) if "frame_time_p99_ms" in ex_kv else None,
        "game_gpu_main_p50_ms": float(ex_kv["gpu_main_p50_ms"]) if "gpu_main_p50_ms" in ex_kv else None,
    }
    return len(errors) == 0, errors, summary


def run_self_test() -> int:
    good_bic = {
        "ok": True,
        "gpu_timestamps_valid": True,
        "upscale_filter": "sharpened_bicubic",
        "scene_width": 968,
        "scene_height": 605,
        "gpu_upscale_p50_us": 250,
        "gpu_name": "Mock GPU",
    }
    good_bil = {
        "ok": True,
        "gpu_timestamps_valid": True,
        "upscale_filter": "bilinear",
        "scene_width": 968,
        "scene_height": 605,
        "gpu_upscale_p50_us": 120,
    }
    good_q = {
        "ok": True,
        "gpu_timestamps_valid": True,
        "gpu_upscale_p50_us": 240,
        "mean_bilinear_rmse_x1000": 6000,
        "mean_bicubic_rmse_x1000": 4800,
        "mean_bilinear_mae_x1000": 3000,
        "mean_bicubic_mae_x1000": 2400,
        "scenes": [
            {
                "scene": f"s{i}",
                "bilinear_rmse_x1000": 6000,
                "bicubic_rmse_x1000": 4800,
                "bilinear_mae_x1000": 3000,
                "bicubic_mae_x1000": 2400,
            }
            for i in range(4)
        ],
    }
    good_log = (
        '[+100ms] phase=quality_tier status=ok tier=low source=default device_type=integrated '
        'software=0 render_scale_q8=172 scene_width=968 scene_height=605 display_width=1440 display_height=900\n'
        '[+1500ms] phase=first_frame status=ok frame=1 frames_rendered=1\n'
        '[+2800ms] phase=exit status=ok exit_code=0 frames_rendered=60 frame_time_p50_ms=20.800 '
        'frame_time_p99_ms=22.100 gpu_main_p50_ms=1.500\n'
    )

    ok, errs, _ = evaluate_results(good_bic, good_bil, good_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert ok and not errs, f"positive case failed: {errs}"

    # 1. Over-budget GPU upscale (1001 us)
    bad = dict(good_bic, gpu_upscale_p50_us=1001)
    ok, errs, _ = evaluate_results(bad, good_bil, good_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("gpu_upscale_p50_us" in e for e in errs)

    # 2. Missing timestamps
    bad = dict(good_bic, gpu_timestamps_valid=False)
    ok, errs, _ = evaluate_results(bad, good_bil, good_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("gpu_timestamps_valid" in e for e in errs)

    # 3. Empty scenes list
    bad_q = dict(good_q, scenes=[])
    ok, errs, _ = evaluate_results(good_bic, good_bil, bad_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("scenes" in e for e in errs)

    # 4. bicubic_rmse_x1000 >= bilinear_rmse_x1000
    bad_scenes = list(good_q["scenes"])
    bad_scenes[2] = {
        "scene": "s2",
        "bilinear_rmse_x1000": 5000,
        "bicubic_rmse_x1000": 5000,
        "bilinear_mae_x1000": 3000,
        "bicubic_mae_x1000": 2400,
    }
    bad_q = dict(good_q, scenes=bad_scenes)
    ok, errs, _ = evaluate_results(good_bic, good_bil, bad_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("bicubic_rmse_x1000" in e for e in errs)

    # 5. bicubic_mae_x1000 >= bilinear_mae_x1000
    bad_scenes = list(good_q["scenes"])
    bad_scenes[1] = {
        "scene": "s1",
        "bilinear_rmse_x1000": 6000,
        "bicubic_rmse_x1000": 4800,
        "bilinear_mae_x1000": 3000,
        "bicubic_mae_x1000": 3100,
    }
    bad_q = dict(good_q, scenes=bad_scenes)
    ok, errs, _ = evaluate_results(good_bic, good_bil, bad_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("bicubic_mae_x1000" in e for e in errs)

    # 6. Wrong upscale_filter
    bad = dict(good_bic, upscale_filter="bilinear")
    ok, errs, _ = evaluate_results(bad, good_bil, good_q, good_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("upscale_filter" in e for e in errs)

    # 7. Game frame_time_p50_ms > 33.3
    bad_log = good_log.replace("frame_time_p50_ms=20.800", "frame_time_p50_ms=34.000")
    ok, errs, _ = evaluate_results(good_bic, good_bil, good_q, bad_log, 0, True, "ok", 1.0, 33.3)
    assert not ok and any("frame_time_p50_ms" in e for e in errs)

    # 8. Relative --package-dir resolves to absolute executable paths matching pkg_bin
    old_cwd = Path.cwd()
    with tempfile.TemporaryDirectory(prefix="islwe-low-sharp-rel-") as td:
        try:
            os.chdir(td)
            rel_bin, rel_bench, rel_game = resolve_package_executables(Path("rel_pkg"))
            expected_bin = (Path(td) / "rel_pkg" / "bin").resolve()
            assert rel_bin.is_absolute() and rel_bin == expected_bin, rel_bin
            assert rel_bench.is_absolute() and rel_bench.parent == rel_bin, rel_bench
            assert rel_game.is_absolute() and rel_game.parent == rel_bin, rel_game
        finally:
            os.chdir(old_cwd)

    print("self-test: PASS (1 positive + 7 negative + 1 relative-path cases)")
    return 0


def resolve_package_executables(package_dir: Path) -> tuple[Path, Path, Path]:
    """Resolve package bin dir and executables to absolute paths for cwd-safe subprocess launches."""
    pkg_bin = (package_dir / "bin").resolve()
    exe_ext = ".exe" if os.name == "nt" else ""
    return pkg_bin, pkg_bin / f"islwe_bench{exe_ext}", pkg_bin / f"islwe_game{exe_ext}"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--package-dir", type=Path, help="Unpacked release package directory containing bin/")
    ap.add_argument("--out-json", type=Path, help="Optional output JSON report path")
    ap.add_argument("--max-gpu-upscale-ms", type=float, default=1.0)
    ap.add_argument("--max-frame-p50-ms", type=float, default=33.3)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if not args.package_dir:
        ap.error("--package-dir is required unless --self-test is passed")

    pkg_bin, bench_exe, game_exe = resolve_package_executables(args.package_dir)
    if not bench_exe.exists() or not game_exe.exists():
        print(f"ERROR: missing executables under {pkg_bin}", file=sys.stderr)
        return 2

    env = os.environ.copy()
    env["ISLWE_VK_VALIDATION"] = "0"

    p_bic = subprocess.run(
        [
            str(bench_exe),
            "--runs",
            "1",
            "--offscreen-render",
            "--render-only",
            "--quality",
            "low",
            "--width",
            "1440",
            "--height",
            "900",
            "--frames",
            "60",
        ],
        cwd=str(pkg_bin),
        env=env,
        capture_output=True,
        text=True,
        timeout=180,
    )
    bench_bic = _parse_json_line(p_bic.stdout) if p_bic.stdout.strip() else {"ok": False}

    p_bil = subprocess.run(
        [
            str(bench_exe),
            "--runs",
            "1",
            "--offscreen-render",
            "--render-only",
            "--quality",
            "low",
            "--width",
            "1440",
            "--height",
            "900",
            "--frames",
            "60",
            "--upscale-filter",
            "bilinear",
        ],
        cwd=str(pkg_bin),
        env=env,
        capture_output=True,
        text=True,
        timeout=180,
    )
    bench_bil = _parse_json_line(p_bil.stdout) if p_bil.stdout.strip() else {"ok": False}

    p_q = subprocess.run(
        [str(bench_exe), "--verify-upscale-quality"],
        cwd=str(pkg_bin),
        env=env,
        capture_output=True,
        text=True,
        timeout=180,
    )
    quality = _parse_json_line(p_q.stdout) if p_q.stdout.strip() else {"ok": False}

    with tempfile.TemporaryDirectory(prefix="islwe-low-sharp-") as td:
        tmp_dir = Path(td)
        startup_log = tmp_dir / "startup.log"
        shot_bmp = tmp_dir / "low_sharp_game.bmp"
        p_game = subprocess.run(
            [
                str(game_exe),
                "--frames",
                "60",
                "--no-messagebox",
                "--startup-log",
                str(startup_log),
                "--screenshot",
                str(shot_bmp),
            ],
            cwd=str(pkg_bin),
            env=env,
            capture_output=True,
            text=True,
            timeout=180,
        )
        log_text = startup_log.read_text(encoding="utf-8", errors="replace") if startup_log.exists() else ""
        bmp_ok, bmp_luma, bmp_reason = _inspect_bmp(shot_bmp, 1440, 900)

    ok, errors, summary = evaluate_results(
        bench_bic,
        bench_bil,
        quality,
        log_text,
        p_game.returncode,
        bmp_ok,
        bmp_reason,
        args.max_gpu_upscale_ms,
        args.max_frame_p50_ms,
    )
    summary["game_screenshot_mean_luma"] = bmp_luma
    text = json.dumps(summary, indent=2)
    print(text)
    if args.out_json:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(text + "\n", encoding="utf-8")
    if not ok:
        print(f"FAIL: {errors}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
