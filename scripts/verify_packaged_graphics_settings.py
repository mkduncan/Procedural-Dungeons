#!/usr/bin/env python3
"""Verify packaged islwe_game graphics settings persistence (50%-100% scale & GPU fallback)."""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time
from typing import Any, Dict, List, Tuple

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from verify_packaged_launch import parse_startup_log

MISSING_GPU_SENTINEL = "Nonexistent-Unplugged-GPU-9999"


def resolve_package_game_exe(package_dir: pathlib.Path) -> Tuple[pathlib.Path, pathlib.Path]:
    """Resolve package root and game executable to absolute paths for cwd-safe subprocess launches."""
    pkg_root = package_dir.resolve()
    exe = pkg_root / "bin" / ("islwe_game.exe" if sys.platform == "win32" else "islwe_game")
    return pkg_root, exe


def _extract_graphics_run(log_path: pathlib.Path, settings_path: pathlib.Path, exit_code: int) -> Dict[str, Any]:
    events = parse_startup_log(log_path)
    qt_kv: Dict[str, str] = {}
    dev_kv: Dict[str, str] = {}
    saw_first_frame = False
    exit_ok = False
    for ev in events:
        phase = str(ev["phase"])
        status = str(ev["status"])
        if phase == "quality_tier" and status == "ok":
            qt_kv = {k: str(v) for k, v in ev["kv"].items()}
        elif phase == "vulkan_device" and status == "ok":
            dev_kv = {k: str(v) for k, v in ev["kv"].items()}
        elif phase == "first_frame" and status == "ok":
            saw_first_frame = True
        elif phase == "exit" and status == "ok":
            exit_ok = True
    saved: Dict[str, Any] = {}
    if settings_path.is_file():
        saved = json.loads(settings_path.read_text(encoding="utf-8"))
    return {
        "exit_code": exit_code,
        "saw_first_frame": saw_first_frame,
        "exit_ok": exit_ok,
        "quality_tier": qt_kv,
        "vulkan_device": dev_kv,
        "settings": saved,
    }


def _check_launch_ok(label: str, run: Dict[str, Any], errors: List[str]) -> None:
    if run.get("exit_code") != 0:
        errors.append(f"{label}: exit_code={run.get('exit_code')} != 0")
    if not run.get("saw_first_frame"):
        errors.append(f"{label}: missing phase=first_frame status=ok")
    if not run.get("exit_ok"):
        errors.append(f"{label}: missing phase=exit status=ok")


def evaluate_graphics_settings_runs(
    run_scale50_1: Dict[str, Any],
    run_scale50_restart: Dict[str, Any],
    run_scale100_gpu: Dict[str, Any],
    run_missing_gpu_fallback: Dict[str, Any],
) -> Dict[str, Any]:
    errors: List[str] = []
    for label, run in (
        ("scale50_1", run_scale50_1),
        ("scale50_restart", run_scale50_restart),
        ("scale100_gpu", run_scale100_gpu),
        ("missing_gpu_fallback", run_missing_gpu_fallback),
    ):
        _check_launch_ok(label, run, errors)

    for label, run in (("scale50_1", run_scale50_1), ("scale50_restart", run_scale50_restart)):
        qt = run.get("quality_tier", {})
        if qt.get("render_scale_q8") != "128":
            errors.append(f"{label}: expected render_scale_q8=128, got {qt.get('render_scale_q8')!r}")
        if run.get("settings", {}).get("render_scale_pct") != 50:
            errors.append(
                f"{label}: expected settings.render_scale_pct=50, got {run.get('settings', {}).get('render_scale_pct')!r}"
            )
        try:
            sw = int(qt.get("scene_width", "0"))
            dw = int(qt.get("display_width", "0"))
            if dw <= 0 or abs(sw - (dw // 2)) > 4:
                errors.append(f"{label}: scene_width={sw} does not match ~50% of display_width={dw}")
        except ValueError:
            errors.append(f"{label}: non-integer scene_width/display_width")

    qt100 = run_scale100_gpu.get("quality_tier", {})
    dv100 = run_scale100_gpu.get("vulkan_device", {})
    st100 = run_scale100_gpu.get("settings", {})
    if qt100.get("render_scale_q8") != "256":
        errors.append(f"scale100_gpu: expected render_scale_q8=256, got {qt100.get('render_scale_q8')!r}")
    if qt100.get("scene_width") != qt100.get("display_width"):
        errors.append(
            f"scale100_gpu: scene_width={qt100.get('scene_width')!r} != display_width={qt100.get('display_width')!r}"
        )
    if st100.get("render_scale_pct") != 100:
        errors.append(f"scale100_gpu: expected settings.render_scale_pct=100, got {st100.get('render_scale_pct')!r}")
    if dv100.get("fallback") != "0":
        errors.append(f"scale100_gpu: expected fallback=0, got {dv100.get('fallback')!r}")
    if not st100.get("preferred_gpu"):
        errors.append("scale100_gpu: expected non-empty settings.preferred_gpu")
    elif dv100.get("device") != st100.get("preferred_gpu"):
        errors.append(
            f"scale100_gpu: selected device={dv100.get('device')!r} != saved preferred_gpu={st100.get('preferred_gpu')!r}"
        )

    dv_fb = run_missing_gpu_fallback.get("vulkan_device", {})
    if dv_fb.get("fallback") != "1":
        errors.append(f"missing_gpu_fallback: expected fallback=1, got {dv_fb.get('fallback')!r}")
    if dv_fb.get("selection") != "fallback_best_available":
        errors.append(
            f"missing_gpu_fallback: expected selection=fallback_best_available, got {dv_fb.get('selection')!r}"
        )
    if not dv_fb.get("device"):
        errors.append("missing_gpu_fallback: missing fallback device name")

    return {
        "ok": len(errors) == 0,
        "errors": errors,
        "scale50_1": run_scale50_1,
        "scale50_restart": run_scale50_restart,
        "scale100_gpu": run_scale100_gpu,
        "missing_gpu_fallback": run_missing_gpu_fallback,
    }


def _post_wm_close_to_pid(pid: int) -> bool:
    if sys.platform != "win32":
        return False
    user32 = ctypes.windll.user32
    WM_CLOSE = 0x0010
    found: List[int] = []
    EnumWindowsProc = ctypes.WINFUNCTYPE(ctypes.wintypes.BOOL, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)

    def cb(hwnd: int, _lparam: int) -> bool:
        win_pid = ctypes.wintypes.DWORD(0)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(win_pid))
        if win_pid.value == pid and user32.IsWindowVisible(hwnd):
            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(cb), 0)
    return len(found) > 0


def _launch_and_collect(
    package_dir: pathlib.Path,
    data_dir: pathlib.Path,
    settings_path: pathlib.Path,
    timeout_s: float,
) -> Dict[str, Any]:
    pkg_root, exe = resolve_package_game_exe(package_dir)
    if not exe.is_file():
        raise FileNotFoundError(f"missing game binary: {exe}")
    log_path = data_dir / "startup.log"
    if log_path.exists():
        log_path.unlink()
    env = os.environ.copy()
    env["ISLWE_STARTUP_LOG"] = str(log_path)
    env["ISLWE_NO_MESSAGEBOX"] = "1"
    if sys.platform == "win32":
        env["LOCALAPPDATA"] = str(data_dir)
    else:
        env["XDG_DATA_HOME"] = str(data_dir)

    proc = subprocess.Popen(
        [str(exe)],
        cwd=str(pkg_root),
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    t0 = time.monotonic()
    saw_first = False
    while time.monotonic() - t0 < timeout_s:
        if log_path.is_file():
            txt = log_path.read_text(encoding="utf-8", errors="replace")
            if "phase=first_frame status=ok" in txt:
                saw_first = True
                break
        if proc.poll() is not None:
            break
        time.sleep(0.05)

    if saw_first:
        time.sleep(0.15)
        if sys.platform == "win32":
            _post_wm_close_to_pid(proc.pid)
        else:
            proc.terminate()
        try:
            rc = proc.wait(timeout=10.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            rc = proc.wait(timeout=5.0)
    else:
        if proc.poll() is None:
            proc.kill()
        rc = proc.wait(timeout=5.0)
    return _extract_graphics_run(log_path, settings_path, rc)


def _settings_file_for_data_dir(data_dir: pathlib.Path) -> pathlib.Path:
    if sys.platform == "win32":
        return data_dir / "ProceduralDungeons" / "settings.json"
    return data_dir / "procedural-dungeons" / "settings.json"


def _write_settings(settings_path: pathlib.Path, obj: Dict[str, Any]) -> None:
    settings_path.parent.mkdir(parents=True, exist_ok=True)
    settings_path.write_text(json.dumps(obj, indent=2) + "\n", encoding="utf-8", newline="\n")


def _mock_run(
    q8: str,
    sw: str,
    dw: str,
    pct: int,
    dev: str,
    saved_gpu: str,
    fallback: str,
    selection: str,
    exit_code: int = 0,
    first_frame: bool = True,
) -> Dict[str, Any]:
    return {
        "exit_code": exit_code,
        "saw_first_frame": first_frame,
        "exit_ok": exit_code == 0,
        "quality_tier": {"render_scale_q8": q8, "scene_width": sw, "display_width": dw},
        "vulkan_device": {"device": dev, "fallback": fallback, "selection": selection},
        "settings": {"render_scale_pct": pct, "preferred_gpu": saved_gpu},
    }


def run_self_test() -> int:
    gpu = "Intel(R) Iris(R) Xe Graphics"
    ok50 = _mock_run("128", "720", "1440", 50, gpu, "", "0", "auto_ranked")
    ok100 = _mock_run("256", "1440", "1440", 100, gpu, gpu, "0", "saved_name")
    okfb = _mock_run("256", "1440", "1440", 100, gpu, MISSING_GPU_SENTINEL, "1", "fallback_best_available")

    assert evaluate_graphics_settings_runs(ok50, ok50, ok100, okfb)["ok"]
    assert not evaluate_graphics_settings_runs(
        _mock_run("172", "968", "1440", 50, gpu, "", "0", "auto_ranked"), ok50, ok100, okfb
    )["ok"]
    assert not evaluate_graphics_settings_runs(
        ok50, _mock_run("128", "720", "1440", 75, gpu, "", "0", "auto_ranked"), ok100, okfb
    )["ok"]
    assert not evaluate_graphics_settings_runs(
        ok50, ok50, _mock_run("256", "968", "1440", 100, gpu, gpu, "0", "saved_name"), okfb
    )["ok"]
    assert not evaluate_graphics_settings_runs(
        ok50, ok50, _mock_run("256", "1440", "1440", 100, "Other GPU", gpu, "0", "saved_name"), okfb
    )["ok"]
    assert not evaluate_graphics_settings_runs(
        ok50, ok50, ok100, _mock_run("256", "1440", "1440", 100, gpu, MISSING_GPU_SENTINEL, "0", "auto_ranked")
    )["ok"]
    assert not evaluate_graphics_settings_runs(
        ok50, ok50, ok100, _mock_run("256", "1440", "1440", 100, gpu, MISSING_GPU_SENTINEL, "1", "fallback_best_available", exit_code=1)
    )["ok"]

    old_cwd = pathlib.Path.cwd()
    with tempfile.TemporaryDirectory(prefix="islwe-gfx-rel-") as td:
        try:
            os.chdir(td)
            rel_root, rel_exe = resolve_package_game_exe(pathlib.Path("rel_pkg"))
            expected_root = (pathlib.Path(td) / "rel_pkg").resolve()
            assert rel_root.is_absolute() and rel_root == expected_root, rel_root
            assert rel_exe.is_absolute() and rel_exe.parent == rel_root / "bin", rel_exe
        finally:
            os.chdir(old_cwd)

    print("OK: verify_packaged_graphics_settings.py --self-test passed (1 positive, 6 negative, 1 relative-path checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--package-dir", type=pathlib.Path, help="Unpacked release package directory containing bin/")
    ap.add_argument("--timeout-s", type=float, default=30.0)
    ap.add_argument("--out-json", type=pathlib.Path, help="Optional JSON output report path")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.package_dir is None:
        ap.error("--package-dir is required unless --self-test is passed")

    with tempfile.TemporaryDirectory(prefix="islwe-gfx-settings-") as td:
        data_dir = pathlib.Path(td)
        sp = _settings_file_for_data_dir(data_dir)
        _write_settings(sp, {"schema_version": 2, "render_scale_pct": 50, "preferred_gpu": ""})
        r50_1 = _launch_and_collect(args.package_dir, data_dir, sp, args.timeout_s)
        r50_2 = _launch_and_collect(args.package_dir, data_dir, sp, args.timeout_s)

        detected_gpu = r50_1.get("vulkan_device", {}).get("device", "")
        _write_settings(sp, {"schema_version": 2, "render_scale_pct": 100, "preferred_gpu": detected_gpu})
        r100 = _launch_and_collect(args.package_dir, data_dir, sp, args.timeout_s)

        _write_settings(sp, {"schema_version": 2, "render_scale_pct": 100, "preferred_gpu": MISSING_GPU_SENTINEL})
        rfb = _launch_and_collect(args.package_dir, data_dir, sp, args.timeout_s)

    report = evaluate_graphics_settings_runs(r50_1, r50_2, r100, rfb)
    if args.out_json is not None:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    if report["ok"]:
        print("OK: packaged graphics settings persistence & missing-GPU fallback passed.")
        return 0
    print("FAIL: packaged graphics settings check failed:", file=sys.stderr)
    for err in report["errors"]:
        print(f"  - {err}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
