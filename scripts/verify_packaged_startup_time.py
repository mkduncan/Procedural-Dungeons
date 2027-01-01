#!/usr/bin/env python3
"""Measure and verify packaged islwe_game cold startup time to first_frame."""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes
import json
import os
import pathlib
import statistics
import subprocess
import sys
import tempfile
import time
from typing import Any, Dict, List, Optional

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from verify_packaged_launch import DEFAULT_REQUIRED_PHASES, parse_startup_log

TRACKED_STAGES = (
    "window",
    "swapchain",
    "world_genesis",
    "audio_banks",
    "starting_chunk",
    "first_chunk",
    "pbr_atlas",
    "ready",
    "first_frame",
)


def _extract_run_metrics(log_path: pathlib.Path, exit_code: int) -> Dict[str, Any]:
    events = parse_startup_log(log_path)
    by_phase: Dict[str, List[Dict[str, Any]]] = {}
    stages_ms: Dict[str, int] = {}
    for ev in events:
        phase = str(ev["phase"])
        by_phase.setdefault(phase, []).append(ev)
        ms = int(ev["ms"])
        if phase == "loading_screen":
            stage = str(ev["kv"].get("stage", ""))
            if stage in TRACKED_STAGES and stage not in stages_ms:
                stages_ms[stage] = ms
        elif phase in TRACKED_STAGES and phase not in stages_ms:
            stages_ms[phase] = ms
    missing = [p for p in DEFAULT_REQUIRED_PHASES if p not in by_phase]
    first_frame_ms = stages_ms.get("first_frame")
    exit_ok = "exit" in by_phase and by_phase["exit"][-1].get("status") == "ok"
    return {
        "exit_code": exit_code,
        "first_frame_ms": first_frame_ms,
        "stages_ms": stages_ms,
        "missing_phases": missing,
        "exit_ok": exit_ok,
    }


def evaluate_startup_runs(
    run_metrics: List[Dict[str, Any]],
    required_runs: int,
    max_median_ms: float,
    baseline_median_ms: Optional[float] = None,
) -> Dict[str, Any]:
    errors: List[str] = []
    if len(run_metrics) < required_runs:
        errors.append(f"insufficient runs: got {len(run_metrics)}, required {required_runs}")
    first_frames: List[int] = []
    for idx, rm in enumerate(run_metrics, start=1):
        if rm.get("exit_code") != 0:
            errors.append(f"run {idx}: non-zero exit_code={rm.get('exit_code')}")
        if rm.get("missing_phases"):
            errors.append(f"run {idx}: missing phases {rm['missing_phases']}")
        if not rm.get("exit_ok", False):
            errors.append(f"run {idx}: exit phase not ok")
        ff = rm.get("first_frame_ms")
        if not isinstance(ff, int) or ff < 0:
            errors.append(f"run {idx}: missing or invalid first_frame_ms={ff!r}")
        else:
            first_frames.append(ff)

    median_ms: Optional[float] = None
    if first_frames:
        median_ms = float(statistics.median(sorted(first_frames)))
        if median_ms > max_median_ms:
            errors.append(f"median_first_frame_ms={median_ms:.1f} exceeds max_median_ms={max_median_ms:.1f}")

    speedup: Optional[float] = None
    if baseline_median_ms is not None and median_ms is not None and median_ms > 0.0:
        speedup = baseline_median_ms / median_ms

    return {
        "ok": len(errors) == 0,
        "errors": errors,
        "runs_completed": len(run_metrics),
        "first_frame_ms_list": first_frames,
        "median_first_frame_ms": median_ms,
        "min_first_frame_ms": min(first_frames) if first_frames else None,
        "max_first_frame_ms": max(first_frames) if first_frames else None,
        "baseline_median_ms": baseline_median_ms,
        "max_median_ms": max_median_ms,
        "speedup_vs_baseline": round(speedup, 3) if speedup is not None else None,
        "runs": run_metrics,
    }


def compare_startup_runs(
    new_runs: List[Dict[str, Any]], old_runs: List[Dict[str, Any]], required_runs: int, max_ratio: float
) -> Dict[str, Any]:
    new = evaluate_startup_runs(new_runs, required_runs, float("inf"))
    old = evaluate_startup_runs(old_runs, required_runs, float("inf"))
    errors = [f"new package: {e}" for e in new["errors"]] + [f"old package: {e}" for e in old["errors"]]
    ratio: Optional[float] = None
    if new["median_first_frame_ms"] is not None and old["median_first_frame_ms"]:
        ratio = new["median_first_frame_ms"] / old["median_first_frame_ms"]
        if ratio > max_ratio:
            errors.append(f"the median start takes {ratio:.3f} times as long as before, at most {max_ratio:.2f} allowed")
    return {
        "ok": len(errors) == 0,
        "errors": errors,
        "ratio": ratio,
        "new_median_ms": new["median_first_frame_ms"],
        "old_median_ms": old["median_first_frame_ms"],
        "new_ms": new["first_frame_ms_list"],
        "old_ms": old["first_frame_ms_list"],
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


def resolve_package_game_exe(package_dir: pathlib.Path) -> tuple[pathlib.Path, pathlib.Path]:
    """Resolve package root and game executable to absolute paths for cwd-safe subprocess launches."""
    pkg_root = package_dir.resolve()
    exe = pkg_root / "bin" / ("islwe_game.exe" if sys.platform == "win32" else "islwe_game")
    return pkg_root, exe


def _run_once(package_dir: pathlib.Path, timeout_s: float) -> Dict[str, Any]:
    pkg_root, exe = resolve_package_game_exe(package_dir)
    if not exe.is_file():
        raise FileNotFoundError(f"missing game binary: {exe}")

    with tempfile.TemporaryDirectory(prefix="islwe_startup_time_") as td:
        tmp = pathlib.Path(td)
        log_path = tmp / "startup.log"
        data_dir = tmp / "data"
        data_dir.mkdir(parents=True, exist_ok=True)
        env = os.environ.copy()
        env["ISLWE_STARTUP_LOG"] = str(log_path)
        env["ISLWE_NO_MESSAGEBOX"] = "1"
        if sys.platform == "win32":
            env["LOCALAPPDATA"] = str(data_dir)
        else:
            env["XDG_DATA_HOME"] = str(data_dir)

        proc = subprocess.Popen(
            [str(exe), "--seed", "42"],  # Without a world it waits in the main menu
            cwd=str(pkg_root),
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        t0 = time.monotonic()
        saw_first_frame = False
        while time.monotonic() - t0 < timeout_s:
            if log_path.is_file():
                try:
                    txt = log_path.read_text(encoding="utf-8", errors="replace")
                    if "phase=first_frame status=ok" in txt:
                        saw_first_frame = True
                        break
                except OSError:
                    pass
            if proc.poll() is not None:
                break
            time.sleep(0.05)

        if saw_first_frame:
            time.sleep(0.15)
            if sys.platform == "win32":
                _post_wm_close_to_pid(proc.pid)
            else:
                proc.terminate()
            try:
                exit_code = proc.wait(timeout=10.0)
            except subprocess.TimeoutExpired:
                proc.kill()
                exit_code = proc.wait(timeout=5.0)
        else:
            if proc.poll() is None:
                proc.kill()
            exit_code = proc.wait(timeout=5.0)

        if not log_path.is_file():
            return {
                "exit_code": exit_code,
                "first_frame_ms": None,
                "stages_ms": {},
                "missing_phases": list(DEFAULT_REQUIRED_PHASES),
                "exit_ok": False,
                "error": "startup.log was not created",
            }
        return _extract_run_metrics(log_path, exit_code)


def _sample_log_text(first_frame_ms: int, include_first_frame: bool = True, exit_status: str = "ok") -> str:
    lines = [
        "[+2ms] phase=start status=ok version=3.3.0 mode=play seed=0",
        "[+40ms] phase=window status=ok backend=win32 width=1440 height=900",
        "[+100ms] phase=vulkan_instance status=ok api=1.3",
        "[+120ms] phase=vulkan_device status=ok index=0",
        "[+180ms] phase=swapchain status=ok width=1440 height=900",
        "[+190ms] phase=quality_tier status=ok tier=low",
        "[+200ms] phase=loading_screen status=ok stage=world_genesis progress=15",
        "[+210ms] phase=loading_screen status=ok stage=audio_banks progress=40",
        "[+320ms] phase=loading_screen status=ok stage=starting_chunk progress=65",
        "[+700ms] phase=first_chunk status=ok chunk=(0,0,0)",
        "[+710ms] phase=loading_screen status=ok stage=pbr_atlas progress=85",
        "[+790ms] phase=loading_screen status=ok stage=ready progress=100",
    ]
    if include_first_frame:
        lines.append(f"[+{first_frame_ms}ms] phase=first_frame status=ok frame=1 frames_rendered=1")
    lines.append(f"[+{first_frame_ms + 120}ms] phase=exit status={exit_status} exit_code=0 frames_rendered=2")
    return "\n".join(lines) + "\n"


def run_self_test() -> int:
    with tempfile.TemporaryDirectory(prefix="islwe_startup_selftest_") as td:
        tmp = pathlib.Path(td)

        # Positive case: 5 fast runs under 1985 ms
        good_runs = []
        for i, ms in enumerate([900, 950, 1000, 1100, 1200]):
            lp = tmp / f"good_{i}.log"
            lp.write_text(_sample_log_text(ms), encoding="utf-8")
            good_runs.append(_extract_run_metrics(lp, 0))
        res_ok = evaluate_startup_runs(good_runs, 5, 1985.0, 3971.0)
        assert res_ok["ok"] and res_ok["median_first_frame_ms"] == 1000.0, res_ok

        # Neg 1: median above budget
        slow_runs = []
        for i, ms in enumerate([1900, 1950, 2100, 2200, 2300]):
            lp = tmp / f"slow_{i}.log"
            lp.write_text(_sample_log_text(ms), encoding="utf-8")
            slow_runs.append(_extract_run_metrics(lp, 0))
        res_slow = evaluate_startup_runs(slow_runs, 5, 1985.0, 3971.0)
        assert not res_slow["ok"], res_slow

        # Neg 2: missing first_frame
        lp_miss = tmp / "miss.log"
        lp_miss.write_text(_sample_log_text(900, include_first_frame=False), encoding="utf-8")
        res_miss = evaluate_startup_runs([_extract_run_metrics(lp_miss, 0)], 1, 1985.0)
        assert not res_miss["ok"], res_miss

        # Neg 3: nonzero exit code
        res_exit = evaluate_startup_runs([dict(good_runs[0], exit_code=1)], 1, 1985.0)
        assert not res_exit["ok"], res_exit

        # Neg 4: insufficient runs
        res_few = evaluate_startup_runs(good_runs[:3], 5, 1985.0)
        assert not res_few["ok"], res_few

        # Neg 5: malformed log
        lp_bad = tmp / "bad.log"
        lp_bad.write_text("not a startup log line\n", encoding="utf-8")
        raised = False
        try:
            _extract_run_metrics(lp_bad, 0)
        except ValueError:
            raised = True
        assert raised, "expected ValueError on malformed log"

        # Two packages: 10% longer passes, more does not, nor does a failed run of either
        def timed(ms_list: List[int]) -> List[Dict[str, Any]]:
            return [dict(good_runs[0], first_frame_ms=ms) for ms in ms_list]

        old = timed([1000, 900, 1100, 1000, 3000])
        res_same = compare_startup_runs(timed([1100, 1200, 1000, 5000, 1100]), old, 5, 1.10)
        assert res_same["ok"] and abs(res_same["ratio"] - 1.10) < 1e-9, res_same
        assert not compare_startup_runs(timed([1101, 1200, 1000, 5000, 1101]), old, 5, 1.10)["ok"]
        assert not compare_startup_runs(timed([900] * 4), old, 5, 1.10)["ok"]
        assert not compare_startup_runs(timed([900] * 5), old[:4] + [dict(old[4], exit_code=1)], 5, 1.10)["ok"]

        # Relative --package-dir resolves both cwd and exe to absolute paths
        old_cwd = pathlib.Path.cwd()
        try:
            os.chdir(tmp)
            rel_root, rel_exe = resolve_package_game_exe(pathlib.Path("rel_pkg"))
            expected_root = (tmp / "rel_pkg").resolve()
            assert rel_root.is_absolute() and rel_root == expected_root, rel_root
            assert rel_exe.is_absolute() and rel_exe.parent == rel_root / "bin", rel_exe
        finally:
            os.chdir(old_cwd)

    print("OK: verify_packaged_startup_time.py --self-test passed (2 positive, 8 negative, 1 relative-path checks).")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--package-dir", type=pathlib.Path, help="Unpacked release package directory containing bin/")
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--timeout-s", type=float, default=30.0)
    ap.add_argument("--baseline-median-ms", type=float, default=3971.0)
    ap.add_argument("--max-median-ms", type=float, default=1985.0)
    ap.add_argument("--against", type=pathlib.Path, help="Another unpacked package: start both in turn, compare medians")
    ap.add_argument("--max-ratio", type=float, default=1.10, help="With --against: new median / old median")
    ap.add_argument("--out-json", type=pathlib.Path, help="Optional output JSON report path")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.package_dir is None:
        ap.error("--package-dir is required unless --self-test is passed")

    if args.against is not None:
        runs: Dict[str, List[Dict[str, Any]]] = {"old": [], "new": []}
        for i in range(args.runs):
            for name, package in (("old", args.against), ("new", args.package_dir)):
                rm = _run_once(package, args.timeout_s)
                runs[name].append(rm)
                print(f"  [run {i + 1}/{args.runs}, {name}] first_frame_ms={rm.get('first_frame_ms')} exit={rm.get('exit_code')}")
        report = compare_startup_runs(runs["new"], runs["old"], args.runs, args.max_ratio)
        if args.out_json is not None:
            args.out_json.parent.mkdir(parents=True, exist_ok=True)
            args.out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"{'OK' if report['ok'] else 'FAIL'}: median start new={report['new_median_ms']} ms, old={report['old_median_ms']} ms")
        for err in report["errors"]:
            print(f"  - {err}")
        return 0 if report["ok"] else 1

    run_metrics: List[Dict[str, Any]] = []
    for i in range(args.runs):
        rm = _run_once(args.package_dir, args.timeout_s)
        run_metrics.append(rm)
        print(
            f"  [run {i + 1}/{args.runs}] first_frame_ms={rm.get('first_frame_ms')} "
            f"exit={rm.get('exit_code')} stages={rm.get('stages_ms')}"
        )

    report = evaluate_startup_runs(run_metrics, args.runs, args.max_median_ms, args.baseline_median_ms)
    if args.out_json is not None:
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    if not report["ok"]:
        print("FAIL: startup time check failed:")
        for err in report["errors"]:
            print(f"  - {err}")
        return 1

    print(
        f"OK: startup time passed (median={report['median_first_frame_ms']:.1f} ms <= {args.max_median_ms:.1f} ms, "
        f"baseline={args.baseline_median_ms:.1f} ms, speedup={report['speedup_vs_baseline']}x, "
        f"runs={report['first_frame_ms_list']})."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
