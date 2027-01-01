#!/usr/bin/env python3
"""Verify v3.3.1 PR 2 autosave + Continue acceptance on an unpacked Windows islwe_game package.

Subtests:
  A. Median frame overhead (< 5.0 ms): 60s walk with --autosave-interval-s 0 vs default 30s autosave.
  B. 2-minute walk + abrupt kill without warning (TerminateProcess / proc.kill()) + ONE "Continue"
     action (single Win32 Enter key press on the startup Continue menu) restoring within 60 seconds
     of where the player was when killed.
  C. Corrupt newest autosave file (garbage header, truncated, mtime kept strictly newest) skipped
     with a clear visible message in startup.log, stderr, continue_message, and HUD caption,
     falling back to the second-newest valid autosave.
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import math
import os
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_launch as vpl  # noqa: E402
import verify_packaged_walk_perf as wp  # noqa: E402

WM_CLOSE = 0x0010
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
VK_RETURN = 0x0D
SCAN_RETURN = 0x1C
LPARAM_RET_DOWN = (SCAN_RETURN << 16) | 1
LPARAM_RET_UP = (1 << 31) | (1 << 30) | (SCAN_RETURN << 16) | 1

CHUNK_EXTENT_MM = 32768.0
TICKS_PER_SECOND = 120000


def _post_enter_key(hwnd: int) -> bool:
    if sys.platform != "win32" or not hwnd:
        return False
    ok_d = bool(ctypes.windll.user32.PostMessageW(wt.HWND(hwnd), WM_KEYDOWN, VK_RETURN, LPARAM_RET_DOWN))
    time.sleep(0.05)
    ok_u = bool(ctypes.windll.user32.PostMessageW(wt.HWND(hwnd), WM_KEYUP, VK_RETURN, LPARAM_RET_UP))
    return ok_d and ok_u


def _global_xyz_m(pos: Dict[str, int]) -> Tuple[float, float, float]:
    return (
        (pos["cx"] * CHUNK_EXTENT_MM + pos["lx_mm"]) * 0.001,
        (pos["cy"] * CHUNK_EXTENT_MM + pos["ly_mm"]) * 0.001,
        (pos["cz"] * CHUNK_EXTENT_MM + pos["lz_mm"]) * 0.001,
    )


def _dist_3d_m(a: Dict[str, int], b: Dict[str, int]) -> float:
    ax, ay, az = _global_xyz_m(a)
    bx, by, bz = _global_xyz_m(b)
    return math.sqrt((bx - ax) ** 2 + (by - ay) ** 2 + (bz - az) ** 2)


def find_best_trajectory_match(
    samples: List[Dict[str, object]],
    restored_pos: Dict[str, int],
    restored_tick: int,
    kill_elapsed_s: float,
    final_tick: int,
    max_pos_err_m: float = 2.0,
    max_age_s: float = 60.0,
) -> Dict[str, object]:
    """Match a restored position/tick against recorded walk samples and check <= 60s age."""
    best: Optional[Tuple[float, Dict[str, object]]] = None
    for s in samples:
        s_pos = {
            "cx": int(s["cx"]),
            "cy": int(s["cy"]),
            "cz": int(s["cz"]),
            "lx_mm": int(s["lx_mm"]),
            "ly_mm": int(s["ly_mm"]),
            "lz_mm": int(s["lz_mm"]),
        }
        d_m = _dist_3d_m(s_pos, restored_pos)
        if best is None or d_m < best[0]:
            best = (d_m, s)
    if best is None:
        return {"ok": False, "error": "empty_trajectory"}
    best_dist_m, best_sample = best
    matched_elapsed_s = float(best_sample["elapsed_s"])
    recovery_age_s = max(0.0, kill_elapsed_s - matched_elapsed_s)
    tick_age_s = max(0.0, float(final_tick - restored_tick) / float(TICKS_PER_SECOND))
    ok = best_dist_m <= max_pos_err_m and recovery_age_s <= max_age_s and tick_age_s <= max_age_s
    return {
        "ok": ok,
        "best_dist_m": round(best_dist_m, 4),
        "matched_elapsed_s": round(matched_elapsed_s, 2),
        "recovery_age_s": round(recovery_age_s, 2),
        "tick_age_s": round(tick_age_s, 2),
        "restored_tick": restored_tick,
        "final_tick": final_tick,
        "max_pos_err_m": max_pos_err_m,
        "max_age_s": max_age_s,
    }


def evaluate_autosave_report(report: Dict[str, object], max_median_delta_ms: float = 5.0) -> List[str]:
    errs: List[str] = []
    ov = report.get("overhead", {})
    if not isinstance(ov, dict):
        errs.append("missing overhead subtest")
    else:
        delta = ov.get("delta_p50_ms")
        if not isinstance(delta, (int, float)) or delta >= max_median_delta_ms:
            errs.append(f"overhead.delta_p50_ms={delta} >= {max_median_delta_ms}")
        as_cnt = ov.get("autosave_count", 0)
        if not isinstance(as_cnt, int) or as_cnt < 1:
            errs.append(f"overhead.autosave_count={as_cnt} < 1")
        as_p50 = ov.get("autosave_p50_ms")
        if not isinstance(as_p50, (int, float)) or as_p50 <= 0.0 or as_p50 > 33.3:
            errs.append(f"overhead.autosave_p50_ms={as_p50} out of (0, 33.3]")
        as_max = ov.get("autosave_max_ms")
        if not isinstance(as_max, (int, float)) or as_max <= 0.0 or as_max > 100.0:
            errs.append(f"overhead.autosave_max_ms={as_max} out of (0, 100.0]")
        as_snap_cnt = ov.get("autosave_snap_count")
        if not isinstance(as_snap_cnt, int) or isinstance(as_snap_cnt, bool) or as_snap_cnt < 2:
            errs.append(f"overhead.autosave_snap_count={as_snap_cnt} < 2")
        as_snap_max = ov.get("autosave_snap_max_ms")
        if (
            not isinstance(as_snap_max, (int, float))
            or isinstance(as_snap_max, bool)
            or as_snap_max < 0.0
            or as_snap_max >= max_median_delta_ms
        ):
            errs.append(f"overhead.autosave_snap_max_ms={as_snap_max} >= {max_median_delta_ms}")
        over100 = ov.get("autosave_frames_over_100ms")
        if not isinstance(over100, int) or over100 != 0:
            errs.append(f"overhead.autosave_frames_over_100ms={over100} != 0")

    kr = report.get("kill_continue", {})
    if not isinstance(kr, dict):
        errs.append("missing kill_continue subtest")
    else:
        walk_snap_cnt = kr.get("walk_snap_count")
        if not isinstance(walk_snap_cnt, int) or isinstance(walk_snap_cnt, bool) or walk_snap_cnt < 2:
            errs.append(f"kill_continue.walk_snap_count={walk_snap_cnt} < 2")
        walk_snap_max = kr.get("walk_snap_max_ms")
        if (
            not isinstance(walk_snap_max, (int, float))
            or isinstance(walk_snap_max, bool)
            or walk_snap_max < 0.0
            or walk_snap_max >= max_median_delta_ms
        ):
            errs.append(f"kill_continue.walk_snap_max_ms={walk_snap_max} >= {max_median_delta_ms}")
        if not kr.get("continue_prompt_shown"):
            errs.append("kill_continue.continue_prompt_shown is not True")
        if not kr.get("continue_menu_closed"):
            errs.append("kill_continue.continue_menu_closed is not True")
        if int(kr.get("autosave_files_after_kill", 0)) < 2:
            errs.append(f"kill_continue.autosave_files_after_kill={kr.get('autosave_files_after_kill')} < 2")
        match = kr.get("trajectory_match", {})
        if not isinstance(match, dict) or not match.get("ok"):
            errs.append(f"kill_continue.trajectory_match failed: {match!r}")
        if kr.get("exit_code") != 0:
            errs.append(f"kill_continue.exit_code={kr.get('exit_code')} != 0")

    cr = report.get("corrupt_newest_skip", {})
    if not isinstance(cr, dict):
        errs.append("missing corrupt_newest_skip subtest")
    else:
        if not cr.get("continue_prompt_shown"):
            errs.append("corrupt_newest_skip.continue_prompt_shown is not True")
        if int(cr.get("skipped_corrupt_count", 0)) < 1:
            errs.append(f"corrupt_newest_skip.skipped_corrupt_count={cr.get('skipped_corrupt_count')} < 1")
        corrupt_name = str(cr.get("corrupted_file", ""))
        fallback_name = str(cr.get("expected_fallback_file", ""))
        if str(cr.get("chosen_file", "")) != fallback_name:
            errs.append(f"corrupt_newest_skip.chosen_file={cr.get('chosen_file')!r} != {fallback_name!r}")
        for field in ("startup_log_message", "continue_message", "last_caption", "stderr_text"):
            txt = str(cr.get(field, ""))
            if "Skipped corrupt save" not in txt or corrupt_name not in txt:
                errs.append(f"corrupt_newest_skip.{field} missing skipped-corrupt notice for {corrupt_name!r}: {txt!r}")
        match = cr.get("trajectory_match", {})
        if not isinstance(match, dict) or not match.get("ok"):
            errs.append(f"corrupt_newest_skip.trajectory_match failed: {match!r}")
        if cr.get("exit_code") != 0:
            errs.append(f"corrupt_newest_skip.exit_code={cr.get('exit_code')} != 0")
    return errs


def run_self_test() -> int:
    samples = [
        {"elapsed_s": 10.0, "cx": 0, "cy": 0, "cz": 0, "lx_mm": 16000, "ly_mm": 12000, "lz_mm": 16000, "tick": 1200000},
        {"elapsed_s": 90.0, "cx": 1, "cy": 0, "cz": 0, "lx_mm": 4000, "ly_mm": 12000, "lz_mm": 16000, "tick": 10800000},
        {"elapsed_s": 120.0, "cx": 2, "cy": 0, "cz": 0, "lx_mm": 8000, "ly_mm": 12000, "lz_mm": 16000, "tick": 14400000},
    ]
    good_m = find_best_trajectory_match(
        samples, {"cx": 1, "cy": 0, "cz": 0, "lx_mm": 4500, "ly_mm": 12000, "lz_mm": 16000}, 10800000, 122.0, 14640000
    )
    assert good_m["ok"] and good_m["recovery_age_s"] == 32.0
    stale_m = find_best_trajectory_match(
        samples, {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 16000, "ly_mm": 12000, "lz_mm": 16000}, 1200000, 122.0, 14640000
    )
    assert not stale_m["ok"]

    ok_rep = {
        "overhead": {
            "baseline_p50_ms": 20.8,
            "autosave_p50_ms": 20.9,
            "delta_p50_ms": 0.1,
            "autosave_count": 2,
            "autosave_max_ms": 42.0,
            "autosave_snap_count": 2,
            "autosave_snap_max_ms": 1.25,
            "autosave_frames_over_100ms": 0,
        },
        "kill_continue": {
            "walk_snap_count": 3,
            "walk_snap_max_ms": 1.80,
            "continue_prompt_shown": True,
            "continue_menu_closed": True,
            "autosave_files_after_kill": 3,
            "trajectory_match": good_m,
            "exit_code": 0,
        },
        "corrupt_newest_skip": {
            "continue_prompt_shown": True,
            "skipped_corrupt_count": 1,
            "corrupted_file": "autosave_2.islwe",
            "expected_fallback_file": "autosave_1.islwe",
            "chosen_file": "autosave_1.islwe",
            "startup_log_message": "[CONTINUE] Skipped corrupt save autosave_2.islwe; continued from autosave_1.islwe",
            "continue_message": "[CONTINUE] Skipped corrupt save autosave_2.islwe; continued from autosave_1.islwe",
            "last_caption": "[CONTINUE] Skipped corrupt save autosave_2.islwe; continued from autosave_1.islwe",
            "stderr_text": "[Procedural Dungeons] [CONTINUE] Skipped corrupt save autosave_2.islwe; continued from autosave_1.islwe",
            "trajectory_match": good_m,
            "exit_code": 0,
        },
    }
    assert evaluate_autosave_report(ok_rep) == []
    empty_snap_rep = {
        "overhead": {**ok_rep["overhead"], "autosave_snap_count": 0, "autosave_snap_max_ms": None},
        "kill_continue": {**ok_rep["kill_continue"], "walk_snap_count": 0, "walk_snap_max_ms": None},
        "corrupt_newest_skip": ok_rep["corrupt_newest_skip"],
    }
    assert len(evaluate_autosave_report(empty_snap_rep)) >= 4
    bad_rep = {
        "overhead": {
            "delta_p50_ms": 5.5,
            "autosave_count": 0,
            "autosave_p50_ms": 26.0,
            "autosave_max_ms": 110.0,
            "autosave_snap_count": 1,
            "autosave_snap_max_ms": 6.0,
            "autosave_frames_over_100ms": 1,
        },
        "kill_continue": {
            "walk_snap_count": 1,
            "walk_snap_max_ms": 12.0,
            "continue_prompt_shown": False,
            "continue_menu_closed": False,
            "autosave_files_after_kill": 1,
            "trajectory_match": stale_m,
            "exit_code": 1,
        },
        "corrupt_newest_skip": {"continue_prompt_shown": True, "skipped_corrupt_count": 0, "corrupted_file": "autosave_2.islwe", "expected_fallback_file": "autosave_1.islwe", "chosen_file": "autosave_2.islwe", "startup_log_message": "", "continue_message": "", "last_caption": "", "stderr_text": "", "trajectory_match": stale_m, "exit_code": 0},
    }
    assert len(evaluate_autosave_report(bad_rep)) >= 14
    print("OK: verify_packaged_autosave_continue.py self-test passed.")
    return 0


class QaClient:
    def __init__(self, port: int, timeout: float = 10.0) -> None:
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=timeout)
        self.sock.settimeout(timeout)
        self.buf = bytearray()

    def send(self, cmd: Dict[str, object]) -> Dict[str, object]:
        self.sock.sendall((json.dumps(cmd) + "\n").encode("utf-8"))
        while b"\n" not in self.buf:
            data = self.sock.recv(8192)
            if not data:
                raise RuntimeError("Loopback socket closed unexpectedly")
            self.buf.extend(data)
        nl = self.buf.index(b"\n")
        line = bytes(self.buf[:nl]).decode("utf-8", errors="replace")
        del self.buf[: nl + 1]
        rep = json.loads(line)
        if not isinstance(rep, dict) or not rep.get("ok"):
            raise RuntimeError(f"Bad QA reply: {rep!r}")
        return rep

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def _wait_for_log_phase(startup_log: pathlib.Path, proc: subprocess.Popen[bytes], marker: str, timeout_s: float = 60.0) -> None:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if startup_log.is_file():
            txt = startup_log.read_text(encoding="utf-8", errors="replace")
            if marker in txt:
                return
        if proc.poll() is not None:
            raise RuntimeError(f"islwe_game exited early (rc={proc.returncode}) waiting for {marker!r}")
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for {marker!r} in {startup_log}")


def _close_gracefully(proc: subprocess.Popen[bytes], hwnd: int) -> int:
    if proc.poll() is None:
        if not hwnd:
            hwnd = wp._find_window_for_pid(proc.pid)
        if hwnd and sys.platform == "win32":
            ctypes.windll.user32.PostMessageW(wt.HWND(hwnd), WM_CLOSE, 0, 0)
        try:
            proc.wait(timeout=15.0)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait(timeout=10.0)
    return int(proc.returncode if proc.returncode is not None else -1)


def _walk_session(
    exe: pathlib.Path,
    workdir: pathlib.Path,
    localappdata: pathlib.Path,
    out_prefix: pathlib.Path,
    duration_s: float,
    extra_args: List[str],
    hard_kill: bool = False,
) -> Dict[str, object]:
    startup_log = pathlib.Path(f"{out_prefix}_startup.log")
    stdout_log = pathlib.Path(f"{out_prefix}_stdout.log")
    stderr_log = pathlib.Path(f"{out_prefix}_stderr.log")
    if startup_log.exists():
        startup_log.unlink()
    port = wp._pick_free_port()
    env = os.environ.copy()
    env["LOCALAPPDATA"] = str(localappdata)
    env["APPDATA"] = str(localappdata)
    env["ISLWE_VK_VALIDATION"] = "0"
    env["ISLWE_NO_MESSAGEBOX"] = "1"
    env["ISLWE_STARTUP_LOG"] = str(startup_log)

    samples: List[Dict[str, object]] = []
    visited = set()
    cardinal_yaws = (0, 4712, 1571, 3142)
    cardinal_idx = 0
    stall_streak = 0
    kill_elapsed_s = 0.0
    final_tick = 0
    final_autosaves = 0
    exit_code = -1

    with open(stdout_log, "wb") as fout, open(stderr_log, "wb") as ferr:
        proc = subprocess.Popen(
            [str(exe), *extra_args, "--input-listen", str(port), "--startup-log", str(startup_log), "--no-messagebox"],
            cwd=str(workdir),
            env=env,
            stdout=fout,
            stderr=ferr,
        )
        qa: Optional[QaClient] = None
        hwnd = 0
        try:
            _wait_for_log_phase(startup_log, proc, "phase=first_frame status=ok")
            hwnd = wp._find_window_for_pid(proc.pid)
            if not hwnd and sys.platform == "win32":
                raise RuntimeError(f"Could not find visible HWND for pid={proc.pid}")
            qa = QaClient(port)
            st_init = qa.send({"op": "status"})
            t_start = time.monotonic()
            last_check_t = t_start
            last_retarget_t = t_start
            st_check = st_init
            prev_chunk = wp._chunk_from_status(st_init)
            prev_border_dist_mm = wp._border_dist_mm(st_init)
            visited.add(prev_chunk)
            samples.append(
                {
                    "elapsed_s": 0.0,
                    "cx": int(st_init["cx"]),
                    "cy": int(st_init["cy"]),
                    "cz": int(st_init["cz"]),
                    "lx_mm": int(st_init["lx_mm"]),
                    "ly_mm": int(st_init["ly_mm"]),
                    "lz_mm": int(st_init["lz_mm"]),
                    "tick": int(st_init["tick"]),
                    "autosave_count": int(st_init.get("autosave_count", 0)),
                }
            )
            wp._post_w_key(hwnd, True)

            while True:
                elapsed_s = time.monotonic() - t_start
                if elapsed_s >= duration_s:
                    break
                time.sleep(0.5)
                if proc.poll() is not None:
                    raise RuntimeError(f"islwe_game exited early with rc={proc.returncode}")
                wp._post_w_key(hwnd, True)
                st_cur = qa.send({"op": "status"})
                elapsed_s = time.monotonic() - t_start
                final_tick = int(st_cur["tick"])
                final_autosaves = int(st_cur.get("autosave_count", 0))
                cur_chunk = wp._chunk_from_status(st_cur)
                visited.add(cur_chunk)
                samples.append(
                    {
                        "elapsed_s": round(elapsed_s, 3),
                        "cx": int(st_cur["cx"]),
                        "cy": int(st_cur["cy"]),
                        "cz": int(st_cur["cz"]),
                        "lx_mm": int(st_cur["lx_mm"]),
                        "ly_mm": int(st_cur["ly_mm"]),
                        "lz_mm": int(st_cur["lz_mm"]),
                        "tick": final_tick,
                        "autosave_count": final_autosaves,
                    }
                )
                cur_border_dist_mm = wp._border_dist_mm(st_cur)
                now = time.monotonic()
                if cur_chunk != prev_chunk:
                    prev_chunk = cur_chunk
                    prev_border_dist_mm = cur_border_dist_mm
                    last_retarget_t = now
                    stall_streak = 0
                    st_check = st_cur
                    last_check_t = now
                    continue
                retarget_elapsed = now - last_retarget_t
                approaching_border = cur_border_dist_mm <= prev_border_dist_mm - 1200
                if retarget_elapsed >= 7.0 or (retarget_elapsed >= 4.0 and not approaching_border):
                    cur_yaw = int(st_cur.get("yaw_mrad", 0))
                    if retarget_elapsed >= 7.0 and cur_border_dist_mm < 6000:
                        target_yaw = wp._yaw_toward_center_mrad(st_cur)
                    else:
                        cardinal_idx = (cardinal_idx + 1) % len(cardinal_yaws)
                        target_yaw = cardinal_yaws[cardinal_idx]
                        if abs(wp._wrap_mrad(target_yaw - cur_yaw)) > 2600:
                            cardinal_idx = (cardinal_idx + 1) % len(cardinal_yaws)
                            target_yaw = cardinal_yaws[cardinal_idx]
                    dyaw = wp._wrap_mrad(target_yaw - cur_yaw)
                    if abs(dyaw) > 50:
                        qa.send({"op": "look", "dyaw_mrad": dyaw})
                    last_retarget_t = now
                    prev_border_dist_mm = cur_border_dist_mm
                    stall_streak = 0
                    st_check = st_cur
                    last_check_t = now
                elif now - last_check_t >= 0.5:
                    disp_m = wp._compute_horiz_disp_m(st_check, st_cur)
                    if disp_m < 0.45:
                        stall_streak += 1
                        turn = 1047 if stall_streak == 1 else (1571 if stall_streak == 2 else 2356)
                        qa.send({"op": "look", "dyaw_mrad": turn})
                    else:
                        stall_streak = 0
                    st_check = st_cur
                    last_check_t = now

            kill_elapsed_s = time.monotonic() - t_start
            if hard_kill:
                proc.kill()
                proc.wait(timeout=10.0)
                exit_code = int(proc.returncode if proc.returncode is not None else -1)
        finally:
            if hwnd and not hard_kill:
                wp._post_w_key(hwnd, False)
            if qa is not None:
                qa.close()
            if proc.poll() is None:
                if hard_kill:
                    proc.kill()
                    proc.wait(timeout=10.0)
                    exit_code = int(proc.returncode if proc.returncode is not None else -1)
                else:
                    exit_code = _close_gracefully(proc, hwnd)

    events = vpl.parse_startup_log(startup_log)
    ex_kv = next((e["kv"] for e in reversed(events) if e["phase"] == "exit"), {})
    assert isinstance(ex_kv, dict)
    return {
        "samples": samples,
        "distinct_chunks": len(visited),
        "kill_elapsed_s": round(kill_elapsed_s, 3),
        "final_tick": final_tick,
        "autosave_count": final_autosaves,
        "exit_code": exit_code,
        "exit_kv": ex_kv,
        "events": events,
    }


def _relaunch_and_continue(
    exe: pathlib.Path,
    workdir: pathlib.Path,
    localappdata: pathlib.Path,
    out_prefix: pathlib.Path,
) -> Dict[str, object]:
    startup_log = pathlib.Path(f"{out_prefix}_startup.log")
    stdout_log = pathlib.Path(f"{out_prefix}_stdout.log")
    stderr_log = pathlib.Path(f"{out_prefix}_stderr.log")
    if startup_log.exists():
        startup_log.unlink()
    port = wp._pick_free_port()
    env = os.environ.copy()
    env["LOCALAPPDATA"] = str(localappdata)
    env["APPDATA"] = str(localappdata)
    env["ISLWE_VK_VALIDATION"] = "0"
    env["ISLWE_NO_MESSAGEBOX"] = "1"
    env["ISLWE_STARTUP_LOG"] = str(startup_log)

    with open(stdout_log, "wb") as fout, open(stderr_log, "wb") as ferr:
        proc = subprocess.Popen(
            [str(exe), "--input-listen", str(port), "--startup-log", str(startup_log), "--no-messagebox"],
            cwd=str(workdir),
            env=env,
            stdout=fout,
            stderr=ferr,
        )
        qa: Optional[QaClient] = None
        hwnd = 0
        try:
            _wait_for_log_phase(startup_log, proc, "phase=main_menu status=ok")
            hwnd = wp._find_window_for_pid(proc.pid)
            if not hwnd and sys.platform == "win32":
                raise RuntimeError(f"Could not find visible HWND for relaunched pid={proc.pid}")
            qa = QaClient(port)
            st_prompt = qa.send({"op": "status"})
            prompt_shown = bool(st_prompt.get("menu_open")) and bool(st_prompt.get("main_menu")) and st_prompt.get("menu_row") == 0
            # Let one or two frames render so PauseMenuState initializes mouse tracking cleanly
            time.sleep(0.25)
            # ONE "Continue" action: single Win32 Enter key press on Row 0 ("Continue")
            if not _post_enter_key(hwnd):
                raise RuntimeError("Failed to post Enter key to continue menu")
            _wait_for_log_phase(startup_log, proc, "phase=continue_save status=ok", timeout_s=30.0)
            _wait_for_log_phase(startup_log, proc, "phase=first_frame status=ok")
            # Wait briefly for main loop to process restored position and render
            deadline = time.monotonic() + 10.0
            st_after = qa.send({"op": "status"})
            while st_after.get("menu_open") and time.monotonic() < deadline:
                time.sleep(0.1)
                st_after = qa.send({"op": "status"})
            exit_code = _close_gracefully(proc, hwnd)
        finally:
            if qa is not None:
                qa.close()
            if proc.poll() is None:
                exit_code = _close_gracefully(proc, hwnd)

    events = vpl.parse_startup_log(startup_log)
    cs_kv = next((e["kv"] for e in events if e["phase"] == "continue_save"), {})
    assert isinstance(cs_kv, dict)
    stderr_txt = stderr_log.read_text(encoding="utf-8", errors="replace") if stderr_log.is_file() else ""
    return {
        "continue_prompt_shown": prompt_shown,
        "continue_menu_closed": not bool(st_after.get("menu_open", True)),
        "chosen_file": str(cs_kv.get("chosen", "")),
        "skipped_corrupt_count": int(cs_kv.get("skipped_corrupt", 0)),
        "skipped_files": str(cs_kv.get("skipped_files", "")),
        "startup_log_message": str(cs_kv.get("message", "")),
        "continue_message": str(st_after.get("continue_message", "")),
        "last_caption": str(st_after.get("last_caption", "")),
        "stderr_text": stderr_txt,
        "restored_pos": {
            "cx": int(st_after["cx"]),
            "cy": int(st_after["cy"]),
            "cz": int(st_after["cz"]),
            "lx_mm": int(st_after["lx_mm"]),
            "ly_mm": int(st_after["ly_mm"]),
            "lz_mm": int(st_after["lz_mm"]),
        },
        "restored_tick": int(st_after["tick"]),
        "exit_code": exit_code,
    }


def run_acceptance(args: argparse.Namespace) -> int:
    exe = pathlib.Path(args.exe).resolve()
    workdir = pathlib.Path(args.workdir).resolve() if args.workdir else exe.parent
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    # Subtest A: Median frame overhead (< 5.0 ms) comparing --autosave-interval-s 0 vs default 30s
    with tempfile.TemporaryDirectory(prefix="islwe-as-base-") as tmp_base, tempfile.TemporaryDirectory(
        prefix="islwe-as-on-"
    ) as tmp_on:
        base_res = _walk_session(
            exe,
            workdir,
            pathlib.Path(tmp_base),
            out_dir / "overhead_baseline",
            args.overhead_duration_s,
            ["--seed", str(args.seed), "--width", str(args.width), "--height", str(args.height), "--autosave-interval-s", "0"],
        )
        on_res = _walk_session(
            exe,
            workdir,
            pathlib.Path(tmp_on),
            out_dir / "overhead_autosave",
            args.overhead_duration_s,
            ["--seed", str(args.seed), "--width", str(args.width), "--height", str(args.height)],
        )
    base_p50 = float(base_res["exit_kv"].get("frame_time_p50_ms", 0.0))  # type: ignore[union-attr]
    base_p99 = float(base_res["exit_kv"].get("frame_time_p99_ms", 0.0))  # type: ignore[union-attr]
    base_max = float(base_res["exit_kv"].get("frame_time_max_ms", 0.0))  # type: ignore[union-attr]
    on_p50 = float(on_res["exit_kv"].get("frame_time_p50_ms", 0.0))  # type: ignore[union-attr]
    on_p99 = float(on_res["exit_kv"].get("frame_time_p99_ms", 0.0))  # type: ignore[union-attr]
    on_max = float(on_res["exit_kv"].get("frame_time_max_ms", 0.0))  # type: ignore[union-attr]
    on_over100 = int(on_res["exit_kv"].get("frames_over_100ms", -1))  # type: ignore[union-attr]
    on_snap_vals = [
        float(e["kv"]["snap_ms"])  # type: ignore[index]
        for e in on_res["events"]  # type: ignore[union-attr]
        if e["phase"] == "autosave" and isinstance(e["kv"], dict) and "snap_ms" in e["kv"]
    ]
    overhead_report = {
        "duration_s": float(args.overhead_duration_s),
        "baseline_p50_ms": base_p50,
        "baseline_p99_ms": base_p99,
        "baseline_max_ms": base_max,
        "autosave_p50_ms": on_p50,
        "autosave_p99_ms": on_p99,
        "delta_p50_ms": round(on_p50 - base_p50, 3),
        "autosave_max_ms": on_max,
        "autosave_snap_count": len(on_snap_vals),
        "autosave_snap_max_ms": max(on_snap_vals) if on_snap_vals else None,
        "autosave_frames_over_100ms": on_over100,
        "autosave_count": int(on_res["autosave_count"]),  # type: ignore[arg-type]
        "baseline_distinct_chunks": int(base_res["distinct_chunks"]),  # type: ignore[arg-type]
        "autosave_distinct_chunks": int(on_res["distinct_chunks"]),  # type: ignore[arg-type]
    }

    # Subtest B & C: 2-minute walk -> hard kill without warning -> one Continue -> corrupt newest -> skip with message
    with tempfile.TemporaryDirectory(prefix="islwe-as-kill-") as tmp_kill:
        la_dir = pathlib.Path(tmp_kill)
        walk2m = _walk_session(
            exe,
            workdir,
            la_dir,
            out_dir / "walk_2min",
            args.walk_duration_s,
            [],
            hard_kill=True,
        )
        saves_dir = la_dir / "ProceduralDungeons" / "saves"
        autosaves = sorted(
            [p for p in saves_dir.rglob("autosave_*.islwe") if p.is_file()],
            key=lambda p: p.stat().st_mtime,
            reverse=True,
        )
        if len(autosaves) < 2:
            raise RuntimeError(f"Expected >= 2 autosave files after {args.walk_duration_s}s walk, found {autosaves}")

        cont_b = _relaunch_and_continue(exe, workdir, la_dir, out_dir / "continue_after_kill")
        match_b = find_best_trajectory_match(
            walk2m["samples"],  # type: ignore[arg-type]
            cont_b["restored_pos"],  # type: ignore[arg-type]
            int(cont_b["restored_tick"]),  # type: ignore[arg-type]
            float(walk2m["kill_elapsed_s"]),  # type: ignore[arg-type]
            int(walk2m["final_tick"]),  # type: ignore[arg-type]
        )
        walk_snap_vals = [
            float(e["kv"]["snap_ms"])  # type: ignore[index]
            for e in walk2m["events"]  # type: ignore[union-attr]
            if e["phase"] == "autosave" and isinstance(e["kv"], dict) and "snap_ms" in e["kv"]
        ]
        kill_report = {
            "walk_duration_s": float(walk2m["kill_elapsed_s"]),  # type: ignore[arg-type]
            "distinct_chunks": int(walk2m["distinct_chunks"]),  # type: ignore[arg-type]
            "autosave_count_before_kill": int(walk2m["autosave_count"]),  # type: ignore[arg-type]
            "autosave_files_after_kill": len(autosaves),
            "walk_snap_count": len(walk_snap_vals),
            "walk_snap_max_ms": max(walk_snap_vals) if walk_snap_vals else None,
            "newest_autosave_file": autosaves[0].name,
            "second_autosave_file": autosaves[1].name,
            "kill_returncode": int(walk2m["exit_code"]),  # type: ignore[arg-type]
            **cont_b,
            "trajectory_match": match_b,
        }

        # Subtest C: corrupt newest autosave (preserving strictly newest mtime) and verify skip + message
        corrupt_target = autosaves[0]
        expected_fallback = autosaves[1]
        orig_stat = corrupt_target.stat()
        corrupt_target.write_bytes(b"CORRUPTED_AUTOSAVE_TEST_GARBAGE_" * 8)
        os.utime(corrupt_target, (orig_stat.st_atime, max(orig_stat.st_mtime, expected_fallback.stat().st_mtime + 2.0)))

        cont_c = _relaunch_and_continue(exe, workdir, la_dir, out_dir / "continue_skip_corrupt")
        match_c = find_best_trajectory_match(
            walk2m["samples"],  # type: ignore[arg-type]
            cont_c["restored_pos"],  # type: ignore[arg-type]
            int(cont_c["restored_tick"]),  # type: ignore[arg-type]
            float(walk2m["kill_elapsed_s"]),  # type: ignore[arg-type]
            int(walk2m["final_tick"]),  # type: ignore[arg-type]
            max_age_s=90.0,  # Second-newest autosave is ~1 slot older (~60s)
        )
        corrupt_report = {
            "corrupted_file": corrupt_target.name,
            "expected_fallback_file": expected_fallback.name,
            **cont_c,
            "trajectory_match": match_c,
        }

    report = {
        "exe": str(exe),
        "overhead": overhead_report,
        "kill_continue": kill_report,
        "corrupt_newest_skip": corrupt_report,
    }
    report["acceptance_errors"] = evaluate_autosave_report(report)
    report["ok"] = len(report["acceptance_errors"]) == 0
    (out_dir / "autosave_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify v3.3.1 PR 2 autosave + Continue on unpacked Windows package.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", default="")
    parser.add_argument("--workdir", default="")
    parser.add_argument("--out-dir", default="")
    parser.add_argument("--seed", default="42")
    parser.add_argument("--width", type=int, default=1440)
    parser.add_argument("--height", type=int, default=900)
    parser.add_argument("--overhead-duration-s", type=float, default=60.0)
    parser.add_argument("--walk-duration-s", type=float, default=125.0)
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    if not args.exe or not args.out_dir:
        parser.error("--exe and --out-dir are required unless --self-test is passed")
    return run_acceptance(args)


if __name__ == "__main__":
    sys.exit(main())
