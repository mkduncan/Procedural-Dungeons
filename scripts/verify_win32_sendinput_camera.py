#!/usr/bin/env python3
"""Verify packaged Windows islwe_game camera look, click-to-capture, Esc release, and controls hint via SendInput."""

from __future__ import annotations

import argparse
import json
import math
import os
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Tuple

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_launch as vpl  # noqa: E402


def _controls_hint_rect(width: int, height: int) -> Tuple[int, int, int, int]:
    """Mirror apps/islwe_game/game_hud.cpp first-run hint banner rect at ui_scale=1.0, locale='en'."""
    max_hud_w = max(320.0, float(width) - 24.0)
    rad_w = max(5.0 * 22.0 + 18.0, 218.0)
    rad_left = float(width) - rad_w - 14.0
    hint_x = 12
    hint_y = 110
    hint_h = 52
    hint_w = int(min(max_hud_w, min(680.0, max(320.0, rad_left - 24.0))))
    _ = height
    return hint_x, hint_y, hint_w, hint_h


def detect_controls_hint_banner(bmp_path: pathlib.Path) -> Dict[str, object]:
    """Measure cyan-teal controls-hint outline coverage on a 24-bit or 32-bit BMP screenshot."""
    if not bmp_path.is_file():
        raise ValueError(f"BMP file does not exist: {bmp_path}")
    data = bmp_path.read_bytes()
    if len(data) < 54 or data[0:2] != b"BM":
        raise ValueError(f"{bmp_path}: invalid BMP header")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    if dib_size < 40:
        raise ValueError(f"{bmp_path}: unsupported DIB header size {dib_size}")
    width = struct.unpack_from("<i", data, 18)[0]
    raw_height = struct.unpack_from("<i", data, 22)[0]
    planes = struct.unpack_from("<H", data, 26)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if planes != 1 or bpp not in (24, 32) or compression not in (0, 3):
        raise ValueError(f"{bmp_path}: unsupported BMP format (planes={planes}, bpp={bpp}, comp={compression})")
    abs_w = abs(width)
    abs_h = abs(raw_height)
    top_down = raw_height < 0
    bytes_per_px = bpp // 8
    row_stride = ((abs_w * bytes_per_px + 3) // 4) * 4
    if len(data) < pixel_offset + row_stride * abs_h:
        raise ValueError(f"{bmp_path}: truncated BMP pixel buffer")

    hint_x, hint_y, hint_w, hint_h = _controls_hint_rect(abs_w, abs_h)
    border_rows = [r for r in (hint_y, hint_y + 1, hint_y + hint_h - 2, hint_y + hint_h - 1) if 0 <= r < abs_h]
    x_start = max(0, hint_x + 4)
    x_end = min(abs_w, hint_x + hint_w - 4)

    matched = 0
    total = 0
    for y_top in border_rows:
        y_file = y_top if top_down else (abs_h - 1 - y_top)
        row_start = pixel_offset + y_file * row_stride
        row = data[row_start : row_start + abs_w * bytes_per_px]
        for x in range(x_start, x_end):
            off = x * bytes_per_px
            b = row[off]
            g = row[off + 1]
            r = row[off + 2]
            total += 1
            if r <= 90 and g >= 200 and b >= 190:
                matched += 1

    frac = (float(matched) / float(total)) if total > 0 else 0.0
    result: Dict[str, object] = {
        "width": abs_w,
        "height": abs_h,
        "hint_rect": [hint_x, hint_y, hint_w, hint_h],
        "border_pixels_total": total,
        "border_pixels_matched": matched,
        "border_match_frac": round(frac, 4),
    }
    if frac < 0.85 and x_end > x_start:
        row_span = x_end - x_start
        cyan_rows: List[int] = []
        for y_top in range(abs_h):
            y_file = y_top if top_down else (abs_h - 1 - y_top)
            row_start = pixel_offset + y_file * row_stride
            row = data[row_start : row_start + abs_w * bytes_per_px]
            row_matched = 0
            for x in range(x_start, x_end):
                off = x * bytes_per_px
                b = row[off]
                g = row[off + 1]
                r = row[off + 2]
                if r <= 90 and g >= 200 and b >= 190:
                    row_matched += 1
            if row_matched * 2 >= row_span:
                cyan_rows.append(y_top)
        result["cyan_rows_found"] = cyan_rows
    return result


def evaluate_camera_probe(probe: Dict[str, object]) -> List[str]:
    """Validate measured camera responses, click-capture, Esc release, hint lifecycle, and startup-log telemetry."""
    errors: List[str] = []

    click_cap = probe.get("click_capture")
    if not isinstance(click_cap, dict):
        errors.append("missing click_capture probe results")
    else:
        if click_cap.get("mouse_captured_before") is not False:
            errors.append(f"click_capture: expected mouse_captured_before=False, got {click_cap.get('mouse_captured_before')!r}")
        if click_cap.get("mouse_captured_after_click") is not True:
            errors.append(
                f"click_capture: expected mouse_captured_after_click=True, got {click_cap.get('mouse_captured_after_click')!r}"
            )
        if click_cap.get("clip_confined") is not True:
            errors.append(f"click_capture: expected clip_confined=True, got {click_cap.get('clip_confined')!r}")
        if click_cap.get("cursor_hidden") is not True:
            errors.append(f"click_capture: expected cursor_hidden=True, got {click_cap.get('cursor_hidden')!r}")
        c_dyaw = int(click_cap.get("captured_dyaw_mrad", -999999))
        c_dpitch = int(click_cap.get("captured_dpitch_mrad", -999999))
        if not (190 <= c_dyaw <= 210):
            errors.append(f"click_capture: captured_dyaw_mrad={c_dyaw} outside [190, 210]")
        if not (90 <= c_dpitch <= 110):
            errors.append(f"click_capture: captured_dpitch_mrad={c_dpitch} outside [90, 110]")

    esc_rel = probe.get("esc_release")
    if not isinstance(esc_rel, dict):
        errors.append("missing esc_release probe results")
    else:
        if esc_rel.get("mouse_captured_after_esc") is not False:
            errors.append(
                f"esc_release: expected mouse_captured_after_esc=False, got {esc_rel.get('mouse_captured_after_esc')!r}"
            )
        if esc_rel.get("paused_after_esc") is not False:
            errors.append(f"esc_release: expected paused_after_esc=False, got {esc_rel.get('paused_after_esc')!r}")
        if esc_rel.get("clip_restored") is not True:
            errors.append(f"esc_release: expected clip_restored=True, got {esc_rel.get('clip_restored')!r}")
        if esc_rel.get("cursor_restored") is not True:
            errors.append(f"esc_release: expected cursor_restored=True, got {esc_rel.get('cursor_restored')!r}")
        u_dyaw = int(esc_rel.get("uncaptured_dyaw_mrad", 999999))
        u_dpitch = int(esc_rel.get("uncaptured_dpitch_mrad", 999999))
        if u_dyaw != 0 or u_dpitch != 0:
            errors.append(
                f"esc_release: camera moved while uncaptured (dyaw_mrad={u_dyaw}, dpitch_mrad={u_dpitch})"
            )

    hint = probe.get("controls_hint")
    if not isinstance(hint, dict):
        errors.append("missing controls_hint probe results")
    else:
        f_idx = int(hint.get("first_frame_index", 999999))
        f_vis = hint.get("first_hint_visible")
        f_frac = float(hint.get("first_border_match_frac", 0.0))
        l_idx = int(hint.get("frame600_index", -1))
        l_vis = hint.get("frame600_hint_visible")
        l_frac = float(hint.get("frame600_border_match_frac", 1.0))
        s_seen = hint.get("settings_hint_seen")
        if f_idx > 30:
            errors.append(f"controls_hint: first_frame_index={f_idx} > 30")
        if f_vis is not True:
            errors.append(f"controls_hint: expected first_hint_visible=True, got {f_vis!r}")
        if not math.isfinite(f_frac) or f_frac < 0.85:
            errors.append(f"controls_hint: first_border_match_frac={f_frac:.4f} < 0.85")
        if l_idx < 600:
            errors.append(f"controls_hint: frame600_index={l_idx} < 600")
        if l_vis is not False:
            errors.append(f"controls_hint: expected frame600_hint_visible=False, got {l_vis!r}")
        if not math.isfinite(l_frac) or l_frac > 0.05:
            errors.append(f"controls_hint: frame600_border_match_frac={l_frac:.4f} > 0.05")
        if s_seen is not True:
            errors.append(f"controls_hint: expected settings_hint_seen=True, got {s_seen!r}")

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
        "click_capture": {
            "mouse_captured_before": False,
            "mouse_captured_after_click": True,
            "clip_confined": True,
            "cursor_hidden": True,
            "captured_dyaw_mrad": 200,
            "captured_dpitch_mrad": 100,
        },
        "esc_release": {
            "mouse_captured_after_esc": False,
            "paused_after_esc": False,
            "clip_restored": True,
            "cursor_restored": True,
            "uncaptured_dyaw_mrad": 0,
            "uncaptured_dpitch_mrad": 0,
        },
        "controls_hint": {
            "first_frame_index": 5,
            "first_hint_visible": True,
            "first_border_match_frac": 1.0,
            "frame600_index": 600,
            "frame600_hint_visible": False,
            "frame600_border_match_frac": 0.0,
            "settings_hint_seen": True,
        },
        "abs_sweep": {
            "abs_pitch_rad": 0.110,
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
            "raw_rel_packets": 13,
            "raw_device_handles": "0x0",
            "max_look_delta_rad": 0.2236,
        },
    }


def _write_test_bmp(path: pathlib.Path, width: int, height: int, draw_hint_outline: bool) -> None:
    """Write a 24-bit bottom-up BMP optionally containing the controls-hint cyan outline."""
    row_stride = ((width * 3 + 3) // 4) * 4
    buf = bytearray(row_stride * height)
    if draw_hint_outline:
        hx, hy, hw, hh = _controls_hint_rect(width, height)
        for y_top in (hy, hy + 1, hy + hh - 2, hy + hh - 1):
            y_file = height - 1 - y_top
            for x in range(hx, hx + hw):
                off = y_file * row_stride + x * 3
                buf[off] = 237  # B
                buf[off + 1] = 243  # G
                buf[off + 2] = 56  # R
    file_sz = 54 + len(buf)
    header = struct.pack(
        "<2sIHHI",
        b"BM",
        file_sz,
        0,
        0,
        54,
    )
    dib = struct.pack(
        "<IIIHHIIIIII",
        40,
        width,
        height,
        1,
        24,
        0,
        len(buf),
        2835,
        2835,
        0,
        0,
    )
    path.write_bytes(header + dib + bytes(buf))


def run_self_test() -> int:
    ok_probe = _make_passing_probe()
    assert evaluate_camera_probe(ok_probe) == [], evaluate_camera_probe(ok_probe)

    # Click-capture failure modes
    p_cc = json.loads(json.dumps(ok_probe))
    p_cc["click_capture"]["mouse_captured_after_click"] = False
    p_cc["click_capture"]["clip_confined"] = False
    p_cc["click_capture"]["cursor_hidden"] = False
    p_cc["click_capture"]["captured_dyaw_mrad"] = 0
    errs = evaluate_camera_probe(p_cc)
    assert len(errs) == 4, errs

    # Esc-release failure modes
    p_er = json.loads(json.dumps(ok_probe))
    p_er["esc_release"]["mouse_captured_after_esc"] = True
    p_er["esc_release"]["paused_after_esc"] = True
    p_er["esc_release"]["clip_restored"] = False
    p_er["esc_release"]["cursor_restored"] = False
    p_er["esc_release"]["uncaptured_dyaw_mrad"] = 40
    errs = evaluate_camera_probe(p_er)
    assert len(errs) == 5, errs

    # Controls-hint lifecycle failure modes
    p_ch = json.loads(json.dumps(ok_probe))
    p_ch["controls_hint"]["first_frame_index"] = 80
    p_ch["controls_hint"]["first_hint_visible"] = False
    p_ch["controls_hint"]["first_border_match_frac"] = 0.0
    p_ch["controls_hint"]["frame600_index"] = 599
    p_ch["controls_hint"]["frame600_hint_visible"] = True
    p_ch["controls_hint"]["frame600_border_match_frac"] = 0.9
    p_ch["controls_hint"]["settings_hint_seen"] = False
    errs = evaluate_camera_probe(p_ch)
    assert len(errs) == 7, errs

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

    # Synthetic BMP banner detector self-tests (present vs absent)
    with tempfile.TemporaryDirectory(prefix="islwe-hint-selftest-") as tmpdir:
        bmp_on = pathlib.Path(tmpdir) / "on.bmp"
        bmp_off = pathlib.Path(tmpdir) / "off.bmp"
        _write_test_bmp(bmp_on, 1028, 749, True)
        _write_test_bmp(bmp_off, 1028, 749, False)
        det_on = detect_controls_hint_banner(bmp_on)
        det_off = detect_controls_hint_banner(bmp_off)
        assert float(det_on["border_match_frac"]) == 1.0, det_on
        assert float(det_off["border_match_frac"]) == 0.0, det_off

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

    class CURSORINFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("flags", wintypes.DWORD),
            ("hCursor", wintypes.HANDLE),
            ("ptScreenPos", wintypes.POINT),
        ]

    if ctypes.sizeof(ctypes.c_void_p) == 8:
        assert ctypes.sizeof(INPUT) == 40, f"Expected 64-bit INPUT size 40, got {ctypes.sizeof(INPUT)}"
        assert ctypes.sizeof(CURSORINFO) == 24, f"Expected 64-bit CURSORINFO size 24, got {ctypes.sizeof(CURSORINFO)}"

    INPUT_MOUSE = 0
    INPUT_KEYBOARD = 1
    MOUSEEVENTF_MOVE = 0x0001
    MOUSEEVENTF_LEFTDOWN = 0x0002
    MOUSEEVENTF_LEFTUP = 0x0004
    MOUSEEVENTF_RIGHTDOWN = 0x0008
    MOUSEEVENTF_RIGHTUP = 0x0010
    MOUSEEVENTF_ABSOLUTE = 0x8000
    KEYEVENTF_KEYUP = 0x0002
    VK_ESCAPE = 0x1B
    CURSOR_SHOWING = 0x00000001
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
    user32.GetClipCursor.argtypes = [ctypes.POINTER(wintypes.RECT)]
    user32.GetClipCursor.restype = wintypes.BOOL
    user32.GetCursorInfo.argtypes = [ctypes.POINTER(CURSORINFO)]
    user32.GetCursorInfo.restype = wintypes.BOOL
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
            raise RuntimeError(f"SendInput mouse failed (sent={sent}, GetLastError={err})")

    def send_key(vk: int, flags: int) -> None:
        inp = INPUT()
        inp.type = INPUT_KEYBOARD
        inp.ki = KEYBDINPUT(wVk=vk, wScan=0, dwFlags=flags, time=0, dwExtraInfo=0)
        sent = user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
        if sent != 1:
            err = ctypes.get_last_error()
            raise RuntimeError(f"SendInput key failed (sent={sent}, GetLastError={err})")

    def get_clip_rect() -> List[int]:
        rc = wintypes.RECT()
        if not user32.GetClipCursor(ctypes.byref(rc)):
            raise RuntimeError(f"GetClipCursor failed (GetLastError={ctypes.get_last_error()})")
        return [int(rc.left), int(rc.top), int(rc.right), int(rc.bottom)]

    def rect_area(r: List[int]) -> int:
        return max(0, r[2] - r[0]) * max(0, r[3] - r[1])

    def get_cursor_state() -> Dict[str, object]:
        ci = CURSORINFO()
        ci.cbSize = ctypes.sizeof(CURSORINFO)
        if not user32.GetCursorInfo(ctypes.byref(ci)):
            raise RuntimeError(f"GetCursorInfo failed (GetLastError={ctypes.get_last_error()})")
        return {
            "flags": int(ci.flags),
            "showing": bool(ci.flags & CURSOR_SHOWING),
            "has_hcursor": bool(ci.hCursor),
            "pos": [int(ci.ptScreenPos.x), int(ci.ptScreenPos.y)],
        }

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
    first_bmp = out_dir / "hint_first_captured.bmp"
    frame600_bmp = out_dir / "hint_frame600.bmp"
    for bp in (first_bmp, frame600_bmp):
        if bp.exists():
            bp.unlink()

    port = _pick_free_port()

    with tempfile.TemporaryDirectory(prefix="islwe-sendinput-appdata-") as tmp_appdata:
        settings_path = pathlib.Path(tmp_appdata) / "ProceduralDungeons" / "settings.json"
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
                    "--seed",
                    "42",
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
            captured_by_probe = False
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
                    time.sleep(0.02)
                if not saw_first_frame:
                    raise RuntimeError(f"islwe_game did not reach first_frame within 90s (rc={proc.poll()})")

                sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
                sock.settimeout(10.0)
                recv_buf = bytearray()

                def send_qa_cmd(cmd: Dict[str, object]) -> Dict[str, object]:
                    assert sock is not None
                    sock.sendall((json.dumps(cmd) + "\n").encode("utf-8"))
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
                        raise RuntimeError(f"Bad QA reply to {cmd!r}: {rep!r}")
                    return rep

                def query_status() -> Dict[str, object]:
                    return send_qa_cmd({"op": "status"})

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
                        time.sleep(0.01)
                        cur = query_status()
                    return cur

                def capture_bmp(target_path: pathlib.Path) -> Dict[str, object]:
                    send_qa_cmd({"op": "screenshot", "path": str(target_path)})
                    st = wait_frames(1, timeout_s=30.0)
                    t_end = time.monotonic() + 10.0
                    while not target_path.is_file() and time.monotonic() < t_end:
                        time.sleep(0.05)
                    if not target_path.is_file():
                        raise RuntimeError(f"Screenshot was not written: {target_path}")
                    return st

                cur = query_status()
                if int(cur["frame"]) < 2:
                    cur = wait_frames(2 - int(cur["frame"]))

                hwnd = None
                for _ in range(40):
                    hwnd = find_window_for_pid(proc.pid)
                    if hwnd:
                        break
                    time.sleep(0.02)
                if not hwnd:
                    raise RuntimeError(f"Could not find visible HWND for PID {proc.pid}")

                user32.ShowWindow(hwnd, SW_RESTORE)
                user32.SetForegroundWindow(hwnd)
                for _ in range(20):
                    if user32.GetForegroundWindow() == hwnd:
                        break
                    user32.SetForegroundWindow(hwnd)
                    time.sleep(0.01)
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

                # Move cursor into client center before click-to-capture
                ax, ay = to_abs(cx, cy)
                send_mouse(ax, ay, MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE)
                s_before = wait_frames(2)
                clip_before = get_clip_rect()
                cursor_before = get_cursor_state()

                # Phase 0a: LMB click captures mouse; first captured frame shows controls hint; move turns camera
                send_mouse(0, 0, MOUSEEVENTF_LEFTDOWN)
                time.sleep(0.02)
                send_mouse(0, 0, MOUSEEVENTF_LEFTUP)
                s_captured = wait_frames(2)
                captured_by_probe = bool(s_captured.get("mouse_captured"))
                s_first_cap = capture_bmp(first_bmp)
                vpl.analyze_bmp(first_bmp)
                hint_first_det = detect_controls_hint_banner(first_bmp)
                clip_captured = get_clip_rect()
                cursor_captured = get_cursor_state()

                s_pre_cap_move = query_status()
                for _ in range(5):
                    send_mouse(20, -10, MOUSEEVENTF_MOVE)
                    time.sleep(0.010)
                s_post_cap_move = wait_frames(2)

                # Phase 0b: Esc releases capture (does NOT pause), restores cursor & clip rect, stops turning
                send_key(VK_ESCAPE, 0)
                time.sleep(0.02)
                send_key(VK_ESCAPE, KEYEVENTF_KEYUP)
                s_after_esc = wait_frames(2)
                captured_by_probe = bool(s_after_esc.get("mouse_captured"))
                clip_after_esc = get_clip_rect()
                cursor_after_esc_imm = get_cursor_state()

                for _ in range(3):
                    send_mouse(20, -10, MOUSEEVENTF_MOVE)
                    time.sleep(0.010)
                s_after_uncap_move = wait_frames(2)
                cursor_after_esc_moved = get_cursor_state()

                # Existing RMB look tests (Phases A, B, C)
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

                # Phase D: Wait until frame 600 and confirm controls hint is gone & persisted
                t_f600_end = time.monotonic() + 420.0
                s_f600 = query_status()
                while int(s_f600["frame"]) < 600:
                    if time.monotonic() > t_f600_end:
                        raise RuntimeError(f"Timed out waiting for frame 600 (at {s_f600['frame']})")
                    if proc.poll() is not None:
                        raise RuntimeError(f"islwe_game exited early while waiting for frame 600 (rc={proc.poll()})")
                    time.sleep(0.25)
                    s_f600 = query_status()
                s_f600_cap = capture_bmp(frame600_bmp)
                vpl.analyze_bmp(frame600_bmp)
                hint_f600_det = detect_controls_hint_banner(frame600_bmp)

                settings_hint_seen: Optional[bool] = None
                if settings_path.is_file():
                    s_json = json.loads(settings_path.read_text(encoding="utf-8", errors="replace"))
                    settings_hint_seen = bool(s_json.get("controls_hint_seen", False))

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
                if captured_by_probe and proc.poll() is None:
                    try:
                        send_key(VK_ESCAPE, 0)
                        send_key(VK_ESCAPE, KEYEVENTF_KEYUP)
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
        600,
        None,
        None,
        False,
    )
    events = vpl.parse_startup_log(startup_log)
    exit_ev = [e for e in events if e["phase"] == "exit"][-1]
    kv = exit_ev["kv"]
    assert isinstance(kv, dict)

    clip_confined = (clip_captured != clip_before) or (rect_area(clip_captured) < rect_area(clip_before))
    clip_restored = clip_after_esc == clip_before
    cursor_hidden = not bool(cursor_captured["showing"])
    cursor_restored = bool(cursor_after_esc_imm["showing"]) and bool(cursor_after_esc_imm["has_hcursor"])

    probe = {
        "screen": {"width": sw, "height": sh, "client_center": [cx, cy]},
        "click_capture": {
            "mouse_captured_before": bool(s_before.get("mouse_captured")),
            "mouse_captured_after_click": bool(s_captured.get("mouse_captured")),
            "clip_before": clip_before,
            "clip_captured": clip_captured,
            "clip_confined": clip_confined,
            "cursor_before": cursor_before,
            "cursor_captured": cursor_captured,
            "cursor_hidden": cursor_hidden,
            "captured_dyaw_mrad": int(s_post_cap_move["yaw_mrad"]) - int(s_pre_cap_move["yaw_mrad"]),
            "captured_dpitch_mrad": int(s_post_cap_move["pitch_mrad"]) - int(s_pre_cap_move["pitch_mrad"]),
        },
        "esc_release": {
            "mouse_captured_after_esc": bool(s_after_esc.get("mouse_captured")),
            "paused_after_esc": bool(s_after_esc.get("paused")),
            "clip_after_esc": clip_after_esc,
            "clip_restored": clip_restored,
            "cursor_after_esc_immediate": cursor_after_esc_imm,
            "cursor_after_esc_moved": cursor_after_esc_moved,
            "cursor_restored": cursor_restored,
            "uncaptured_dyaw_mrad": int(s_after_uncap_move["yaw_mrad"]) - int(s_after_esc["yaw_mrad"]),
            "uncaptured_dpitch_mrad": int(s_after_uncap_move["pitch_mrad"]) - int(s_after_esc["pitch_mrad"]),
        },
        "controls_hint": {
            "first_frame_index": int(s_first_cap["frame"]),
            "first_hint_visible": bool(s_first_cap.get("controls_hint_visible")),
            "first_bmp_detection": hint_first_det,
            "first_border_match_frac": float(hint_first_det["border_match_frac"]),
            "frame600_index": int(s_f600_cap["frame"]),
            "frame600_hint_visible": bool(s_f600_cap.get("controls_hint_visible")),
            "frame600_bmp_detection": hint_f600_det,
            "frame600_border_match_frac": float(hint_f600_det["border_match_frac"]),
            "settings_hint_seen": settings_hint_seen,
        },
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
    print("OK: packaged Windows SendInput camera, click-capture, Esc release, and controls-hint probe passed.")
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
