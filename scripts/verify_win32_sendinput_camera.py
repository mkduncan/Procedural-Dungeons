#!/usr/bin/env python3
"""Verify packaged Windows islwe_game camera look via real Win32 SendInput + loopback QA readback."""

from __future__ import annotations

import argparse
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


def evaluate_camera_probe(probe: Dict[str, object]) -> List[str]:
    """Validate measured camera responses and startup-log raw-input telemetry."""
    errors: List[str] = []

    abs_sweep = probe.get("abs_sweep")
    if not isinstance(abs_sweep, dict):
        errors.append("missing abs_sweep probe results")
    else:
        abs_pitch = float(abs_sweep.get("abs_pitch_rad", float("nan")))
        abs_dpitch = float(abs_sweep.get("abs_dpitch_rad", float("nan")))
        abs_dyaw = float(abs_sweep.get("abs_dyaw_rad", float("nan")))
        if not math.isfinite(abs_pitch) or abs(abs_pitch) > 0.2:
            errors.append(f"abs_sweep: abs_pitch_rad={abs_pitch:.4f} outside [-0.2, 0.2]")
        if not math.isfinite(abs_dpitch) or abs_dpitch < 0.02:
            errors.append(f"abs_sweep: abs_dpitch_rad={abs_dpitch:.4f} < 0.02")
        if not math.isfinite(abs_dyaw) or not (-0.30 <= abs_dyaw <= -0.10):
            errors.append(f"abs_sweep: abs_dyaw_rad={abs_dyaw:.4f} outside [-0.30, -0.10]")

    gap_jump = probe.get("gap_jump")
    if not isinstance(gap_jump, dict):
        errors.append("missing gap_jump probe results")
    else:
        gap_ms = float(gap_jump.get("jump_gap_ms", 0.0))
        dist_px = float(gap_jump.get("jump_distance_px", 0.0))
        j_dyaw = int(gap_jump.get("jump_dyaw_mrad", 999999))
        j_dpitch = int(gap_jump.get("jump_dpitch_mrad", 999999))
        if not math.isfinite(gap_ms) or gap_ms < 150.0:
            errors.append(f"gap_jump: jump_gap_ms={gap_ms:.1f} < 150.0")
        if not math.isfinite(dist_px) or dist_px < 1000.0:
            errors.append(f"gap_jump: jump_distance_px={dist_px:.1f} < 1000.0")
        if j_dyaw != 0 or j_dpitch != 0:
            errors.append(f"gap_jump: camera turned after idle gap (dyaw_mrad={j_dyaw}, dpitch_mrad={j_dpitch})")

    rel_move = probe.get("rel_move")
    if not isinstance(rel_move, dict):
        errors.append("missing rel_move probe results")
    else:
        r_dyaw = int(rel_move.get("rel_dyaw_mrad", -999999))
        r_dpitch = int(rel_move.get("rel_dpitch_mrad", -999999))
        if not (190 <= r_dyaw <= 210):
            errors.append(f"rel_move: rel_dyaw_mrad={r_dyaw} outside [190, 210]")
        if not (90 <= r_dpitch <= 110):
            errors.append(f"rel_move: rel_dpitch_mrad={r_dpitch} outside [90, 110]")

    slog = probe.get("startup_log")
    if not isinstance(slog, dict):
        errors.append("missing startup_log telemetry")
    else:
        abs_pkts = int(slog.get("raw_abs_packets", 0))
        rel_pkts = int(slog.get("raw_rel_packets", 0))
        handles = str(slog.get("raw_device_handles", "none"))
        max_look = float(slog.get("max_look_delta_rad", float("nan")))
        if abs_pkts < 7:
            errors.append(f"startup_log: raw_abs_packets={abs_pkts} < 7")
        if rel_pkts < 5:
            errors.append(f"startup_log: raw_rel_packets={rel_pkts} < 5")
        if not handles or handles == "none":
            errors.append(f"startup_log: raw_device_handles={handles!r} must record at least one handle")
        if not math.isfinite(max_look) or not (0.0 < max_look < 0.5):
            errors.append(f"startup_log: max_look_delta_rad={max_look:.4f} outside (0.0, 0.5)")

    return errors


def _make_passing_probe() -> Dict[str, object]:
    return {
        "abs_sweep": {
            "abs_pitch_rad": 0.010,
            "abs_dpitch_rad": 0.060,
            "abs_dyaw_rad": -0.200,
        },
        "gap_jump": {
            "jump_gap_ms": 162.5,
            "jump_distance_px": 1000.0,
            "jump_dyaw_mrad": 0,
            "jump_dpitch_mrad": 0,
        },
        "rel_move": {
            "rel_dyaw_mrad": 200,
            "rel_dpitch_mrad": 100,
        },
        "startup_log": {
            "raw_abs_packets": 8,
            "raw_rel_packets": 5,
            "raw_device_handles": "0x0",
            "max_look_delta_rad": 0.2236,
        },
    }


def run_self_test() -> int:
    ok_probe = _make_passing_probe()
    assert evaluate_camera_probe(ok_probe) == [], evaluate_camera_probe(ok_probe)

    # Bypassed decoder slams pitch straight to the ground (-1.42 rad).
    p_bypass = json.loads(json.dumps(ok_probe))
    p_bypass["abs_sweep"]["abs_pitch_rad"] = -1.42
    errs = evaluate_camera_probe(p_bypass)
    assert any("abs_pitch_rad" in e for e in errs), errs

    # Un-reseeded 1,000 px jump after 150 ms rotates the camera.
    p_jump = json.loads(json.dumps(ok_probe))
    p_jump["gap_jump"]["jump_dyaw_mrad"] = 2000
    errs = evaluate_camera_probe(p_jump)
    assert any("gap_jump" in e for e in errs), errs

    # Wrong relative sensitivity.
    p_rel = json.loads(json.dumps(ok_probe))
    p_rel["rel_move"]["rel_dyaw_mrad"] = 320
    errs = evaluate_camera_probe(p_rel)
    assert any("rel_dyaw_mrad" in e for e in errs), errs

    # Missing raw-input counts and "none" device handle.
    p_log = json.loads(json.dumps(ok_probe))
    p_log["startup_log"]["raw_abs_packets"] = 0
    p_log["startup_log"]["raw_rel_packets"] = 0
    p_log["startup_log"]["raw_device_handles"] = "none"
    p_log["startup_log"]["max_look_delta_rad"] = 1.42
    errs = evaluate_camera_probe(p_log)
    assert len(errs) == 4, errs

    print("OK: verify_win32_sendinput_camera.py self-test passed.")
    return 0


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _run_live_windows_probe(
    exe: pathlib.Path,
    workdir: pathlib.Path,
    startup_log: pathlib.Path,
    out_dir: pathlib.Path,
) -> int:
    import ctypes
    from ctypes import wintypes

    if sys.platform != "win32":
        print("ERROR: live SendInput probe requires Windows", file=sys.stderr)
        return 2

    ULONG_PTR = ctypes.c_uint64 if ctypes.sizeof(ctypes.c_void_p) == 8 else ctypes.c_uint32

    class MOUSEINPUT(ctypes.Structure):
        _fields_ = [
            ("dx", wintypes.LONG),
            ("dy", wintypes.LONG),
            ("mouseData", wintypes.DWORD),
            ("dwFlags", wintypes.DWORD),
            ("time", wintypes.DWORD),
            ("dwExtraInfo", ULONG_PTR),
        ]

    class KEYBDINPUT(ctypes.Structure):
        _fields_ = [
            ("wVk", wintypes.WORD),
            ("wScan", wintypes.WORD),
            ("dwFlags", wintypes.DWORD),
            ("time", wintypes.DWORD),
            ("dwExtraInfo", ULONG_PTR),
        ]

    class HARDWAREINPUT(ctypes.Structure):
        _fields_ = [
            ("uMsg", wintypes.DWORD),
            ("wParamL", wintypes.WORD),
            ("wParamH", wintypes.WORD),
        ]

    class _INPUT_UNION(ctypes.Union):
        _fields_ = [
            ("mi", MOUSEINPUT),
            ("ki", KEYBDINPUT),
            ("hi", HARDWAREINPUT),
        ]

    class INPUT(ctypes.Structure):
        _anonymous_ = ("u",)
        _fields_ = [
            ("type", wintypes.DWORD),
            ("u", _INPUT_UNION),
        ]

    if ctypes.sizeof(ctypes.c_void_p) == 8:
        assert ctypes.sizeof(INPUT) == 40, f"Expected 64-bit INPUT size 40, got {ctypes.sizeof(INPUT)}"

    INPUT_MOUSE = 0
    MOUSEEVENTF_MOVE = 0x0001
    MOUSEEVENTF_RIGHTDOWN = 0x0008
    MOUSEEVENTF_RIGHTUP = 0x0010
    MOUSEEVENTF_ABSOLUTE = 0x8000
    SM_CXSCREEN = 0
    SM_CYSCREEN = 1
    SW_RESTORE = 9
    WM_CLOSE = 0x0010

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(INPUT), ctypes.c_int]
    user32.SendInput.restype = wintypes.UINT
    user32.GetSystemMetrics.argtypes = [ctypes.c_int]
    user32.GetSystemMetrics.restype = ctypes.c_int
    user32.GetForegroundWindow.argtypes = []
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.SetForegroundWindow.argtypes = [wintypes.HWND]
    user32.SetForegroundWindow.restype = wintypes.BOOL
    user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
    user32.ShowWindow.restype = wintypes.BOOL
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    user32.IsWindowVisible.restype = wintypes.BOOL
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowThreadProcessId.restype = wintypes.DWORD
    user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.GetClientRect.restype = wintypes.BOOL
    user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    user32.ClientToScreen.restype = wintypes.BOOL
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    user32.PostMessageW.restype = wintypes.BOOL

    EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.EnumWindows.argtypes = [EnumWindowsProc, wintypes.LPARAM]
    user32.EnumWindows.restype = wintypes.BOOL

    def find_window_for_pid(pid: int) -> Optional[int]:
        found: List[int] = []

        @EnumWindowsProc
        def cb(hwnd: int, _lp: int) -> bool:
            if not user32.IsWindowVisible(hwnd):
                return True
            owner_pid = wintypes.DWORD(0)
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner_pid))
            if owner_pid.value == pid:
                found.append(int(hwnd))
                return False
            return True

        user32.EnumWindows(cb, 0)
        return found[0] if found else None

    def send_mouse(dx: int, dy: int, flags: int) -> None:
        inp = INPUT()
        inp.type = INPUT_MOUSE
        inp.mi = MOUSEINPUT(dx=dx, dy=dy, mouseData=0, dwFlags=flags, time=0, dwExtraInfo=0)
        sent = user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
        if sent != 1:
            err = ctypes.get_last_error()
            raise RuntimeError(f"SendInput failed (sent={sent}, GetLastError={err})")

    sw = int(user32.GetSystemMetrics(SM_CXSCREEN))
    sh = int(user32.GetSystemMetrics(SM_CYSCREEN))
    if sw <= 0 or sh <= 0:
        raise RuntimeError(f"Invalid screen metrics: {sw}x{sh}")

    def to_abs(x: int, y: int) -> Tuple[int, int]:
        ax = int(round(max(0, min(sw, x)) * 65535.0 / float(sw)))
        ay = int(round(max(0, min(sh, y)) * 65535.0 / float(sh)))
        return ax, ay

    out_dir.mkdir(parents=True, exist_ok=True)
    startup_log.parent.mkdir(parents=True, exist_ok=True)
    if startup_log.exists():
        startup_log.unlink()

    stdout_path = out_dir / "sendinput_stdout.log"
    stderr_path = out_dir / "sendinput_stderr.log"
    port = _pick_free_port()

    with tempfile.TemporaryDirectory(prefix="islwe-sendinput-appdata-") as tmp_appdata:
        env = os.environ.copy()
        env["LOCALAPPDATA"] = tmp_appdata
        env["APPDATA"] = tmp_appdata
        env["ISLWE_VK_VALIDATION"] = "0"
        env["ISLWE_NO_MESSAGEBOX"] = "1"
        env["ISLWE_STARTUP_LOG"] = str(startup_log)

        with open(stdout_path, "wb") as fout, open(stderr_path, "wb") as ferr:
            proc = subprocess.Popen(
                [
                    str(exe),
                    "--input-listen",
                    str(port),
                    "--startup-log",
                    str(startup_log),
                    "--no-messagebox",
                ],
                cwd=str(workdir),
                env=env,
                stdout=fout,
                stderr=ferr,
            )
            sock: Optional[socket.socket] = None
            rmb_down = False
            try:
                deadline = time.monotonic() + 90.0
                saw_first_frame = False
                while time.monotonic() < deadline:
                    if startup_log.is_file():
                        txt = startup_log.read_text(encoding="utf-8", errors="replace")
                        if "phase=first_frame status=ok" in txt:
                            saw_first_frame = True
                            break
                    if proc.poll() is not None:
                        break
                    time.sleep(0.25)
                if not saw_first_frame:
                    raise RuntimeError(f"islwe_game did not reach first_frame within 90s (rc={proc.poll()})")

                sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
                sock.settimeout(10.0)
                recv_buf = bytearray()

                def query_status() -> Dict[str, object]:
                    assert sock is not None
                    sock.sendall(b'{"op":"status"}\n')
                    while b"\n" not in recv_buf:
                        chunk = sock.recv(4096)
                        if not chunk:
                            raise RuntimeError("Loopback QA socket closed unexpectedly")
                        recv_buf.extend(chunk)
                    nl = recv_buf.index(b"\n")
                    line = bytes(recv_buf[:nl]).decode("utf-8", errors="replace")
                    del recv_buf[: nl + 1]
                    rep = json.loads(line)
                    if not isinstance(rep, dict) or not rep.get("ok"):
                        raise RuntimeError(f"Bad QA status reply: {rep!r}")
                    return rep

                def wait_frames(delta: int = 2, timeout_s: float = 30.0) -> Dict[str, object]:
                    start = query_status()
                    target = int(start["frame"]) + delta
                    t_end = time.monotonic() + timeout_s
                    cur = start
                    while int(cur["frame"]) < target:
                        if time.monotonic() > t_end:
                            raise RuntimeError(f"Timed out waiting for frame {target} (at {cur['frame']})")
                        if proc.poll() is not None:
                            raise RuntimeError(f"islwe_game exited early with rc={proc.poll()}")
                        time.sleep(0.05)
                        cur = query_status()
                    return cur

                cur = query_status()
                if int(cur["frame"]) < 2:
                    cur = wait_frames(2 - int(cur["frame"]))

                hwnd = None
                for _ in range(40):
                    hwnd = find_window_for_pid(proc.pid)
                    if hwnd:
                        break
                    time.sleep(0.1)
                if not hwnd:
                    raise RuntimeError(f"Could not find visible HWND for PID {proc.pid}")

                user32.ShowWindow(hwnd, SW_RESTORE)
                user32.SetForegroundWindow(hwnd)
                for _ in range(20):
                    if user32.GetForegroundWindow() == hwnd:
                        break
                    user32.SetForegroundWindow(hwnd)
                    time.sleep(0.05)
                fg = user32.GetForegroundWindow()
                if fg != hwnd:
                    raise RuntimeError(f"Failed to focus game window (expected HWND={hwnd:#x}, got {int(fg or 0):#x})")

                crect = wintypes.RECT()
                if not user32.GetClientRect(hwnd, ctypes.byref(crect)):
                    raise RuntimeError("GetClientRect failed")
                pt = wintypes.POINT(
                    (crect.left + crect.right) // 2,
                    (crect.top + crect.bottom) // 2,
                )
                user32.ClientToScreen(hwnd, ctypes.byref(pt))
                cx, cy = int(pt.x), int(pt.y)

                # Position cursor in client center and enter RMB look mode.
                ax, ay = to_abs(cx, cy)
                send_mouse(ax, ay, MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE)
                wait_frames(2)

                send_mouse(0, 0, MOUSEEVENTF_RIGHTDOWN)
                rmb_down = True
                wait_frames(2)
                time.sleep(0.16)
                s0 = query_status()

                # Phase A: Absolute sweep (-100 px, -30 px) starting from (112, 90).
                ax, ay = to_abs(112, 90)
                send_mouse(ax, ay, MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE)
                time.sleep(0.015)
                for tx, ty in ((92, 84), (72, 78), (52, 72), (32, 66), (12, 60)):
                    ax, ay = to_abs(tx, ty)
                    send_mouse(ax, ay, MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE)
                    time.sleep(0.015)
                s_abs = wait_frames(2)

                # Phase B: >= 150 ms quiet gap followed by a single >= 1,000 px absolute jump.
                s_pre_jump = query_status()
                t_gap0 = time.perf_counter()
                time.sleep(0.16)
                jump_gap_ms = (time.perf_counter() - t_gap0) * 1000.0
                if sw >= 1020:
                    jtx, jty = 1012, 60
                else:
                    jtx, jty = sw - 10, sh - 10
                jump_dist_px = math.hypot(jtx - 12, jty - 60)
                if jump_dist_px < 1000.0:
                    raise RuntimeError(f"Desktop {sw}x{sh} too small for 1000 px jump (max={jump_dist_px:.1f})")
                ax, ay = to_abs(jtx, jty)
                send_mouse(ax, ay, MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE)
                s_post_jump = wait_frames(2)

                # Phase C: Relative movement (+100 counts, -50 counts -> +200 mrad yaw, +100 mrad pitch).
                s_pre_rel = query_status()
                for _ in range(5):
                    send_mouse(20, -10, MOUSEEVENTF_MOVE)
                    time.sleep(0.010)
                s_post_rel = wait_frames(2)

                send_mouse(0, 0, MOUSEEVENTF_RIGHTUP)
                rmb_down = False
                user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
                rc = proc.wait(timeout=20.0)
                if rc != 0:
                    raise RuntimeError(f"islwe_game exited with non-zero code {rc}")
            finally:
                if rmb_down:
                    try:
                        send_mouse(0, 0, MOUSEEVENTF_RIGHTUP)
                    except Exception:
                        pass
                if sock is not None:
                    sock.close()
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5.0)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=5.0)

    if startup_log.is_file():
        print(startup_log.read_text(encoding="utf-8", errors="replace"), end="")

    log_errs = vpl.check_startup_log(
        startup_log,
        list(vpl.DEFAULT_REQUIRED_PHASES),
        "win32",
        0,
        1,
        None,
        None,
        False,
    )
    events = vpl.parse_startup_log(startup_log)
    exit_ev = [e for e in events if e["phase"] == "exit"][-1]
    kv = exit_ev["kv"]
    assert isinstance(kv, dict)

    probe = {
        "screen": {"width": sw, "height": sh, "client_center": [cx, cy]},
        "abs_sweep": {
            "start_yaw_mrad": int(s0["yaw_mrad"]),
            "start_pitch_mrad": int(s0["pitch_mrad"]),
            "end_yaw_mrad": int(s_abs["yaw_mrad"]),
            "end_pitch_mrad": int(s_abs["pitch_mrad"]),
            "abs_pitch_rad": int(s_abs["pitch_mrad"]) * 0.001,
            "abs_dpitch_rad": (int(s_abs["pitch_mrad"]) - int(s0["pitch_mrad"])) * 0.001,
            "abs_dyaw_rad": (int(s_abs["yaw_mrad"]) - int(s0["yaw_mrad"])) * 0.001,
        },
        "gap_jump": {
            "jump_gap_ms": round(jump_gap_ms, 2),
            "jump_distance_px": round(jump_dist_px, 2),
            "jump_dyaw_mrad": int(s_post_jump["yaw_mrad"]) - int(s_pre_jump["yaw_mrad"]),
            "jump_dpitch_mrad": int(s_post_jump["pitch_mrad"]) - int(s_pre_jump["pitch_mrad"]),
        },
        "rel_move": {
            "rel_dyaw_mrad": int(s_post_rel["yaw_mrad"]) - int(s_pre_rel["yaw_mrad"]),
            "rel_dpitch_mrad": int(s_post_rel["pitch_mrad"]) - int(s_pre_rel["pitch_mrad"]),
        },
        "startup_log": {
            "raw_abs_packets": int(kv.get("raw_abs_packets", "0")),
            "raw_rel_packets": int(kv.get("raw_rel_packets", "0")),
            "raw_device_handles": str(kv.get("raw_device_handles", "none")),
            "max_look_delta_rad": float(kv.get("max_look_delta_rad", "nan")),
        },
    }
    print(json.dumps(probe, indent=2))
    (out_dir / "sendinput_camera_probe.json").write_text(json.dumps(probe, indent=2) + "\n", encoding="utf-8")

    errors = list(log_errs) + evaluate_camera_probe(probe)
    if errors:
        for e in errors:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1
    print("OK: packaged Windows SendInput camera probe passed.")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify packaged Windows islwe_game camera look via SendInput.")
    ap.add_argument("--self-test", action="store_true", help="Run internal evaluator unit tests and exit")
    ap.add_argument("--exe", type=pathlib.Path, help="Path to unpacked islwe_game.exe")
    ap.add_argument("--workdir", type=pathlib.Path, help="Working directory for islwe_game.exe")
    ap.add_argument("--startup-log", type=pathlib.Path, help="Path to startup log written by islwe_game.exe")
    ap.add_argument("--out-dir", type=pathlib.Path, help="Directory for probe logs and JSON output")
    args = ap.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if not (args.exe and args.workdir and args.startup_log and args.out_dir):
        ap.error("Specify --self-test or all of --exe, --workdir, --startup-log, and --out-dir")
    return _run_live_windows_probe(args.exe, args.workdir, args.startup_log, args.out_dir)


if __name__ == "__main__":
    raise SystemExit(main())
