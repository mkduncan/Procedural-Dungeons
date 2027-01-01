#!/usr/bin/env python3
"""Verify Item 5 (normal-exit quit-save + single Continue <= 1.0 s, <= 0.5 m) on Windows & Linux.

Runs two interactive sessions against the same isolated saves directory:
  Session 1: launches with --autosave-interval-s 600 (so periodic autosave cannot trigger),
             walks forward with real OS key events ('W') until moved >= min_walk_m, settles
             2 frames, records pre-quit pose & tick, sends normal close (WM_CLOSE / SIGTERM),
             and checks exit_code=0, phase=quit_save status=ok, and non-empty autosave_0.islwe.
  Session 2: relaunches without --continue, waits for the main menu, whose first row is Continue, sends
             one real Return key event, waits until the menu closes and >= 2 frames advance,
             checks restored pose/tick match within max_pos_err_m and max_tick_diff_s, and
             exits cleanly with phase=main_menu status=ok and phase=continue_save status=ok.
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.util
import json
import math
import os
import pathlib
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Tuple

CHUNK_EXTENT_MM = 32768.0
TICKS_PER_SECOND = 120000
MAX_CURRENT_M_S = 0.5  # How fast the current of a cave stream carries a player who does nothing

WM_CLOSE = 0x0010
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
VK_W = 0x57
SCAN_W = 0x11
VK_RETURN = 0x0D
SCAN_RETURN = 0x1C
VK_ESCAPE = 0x1B
SCAN_ESCAPE = 0x01
SCAN_1 = 0x02
VK_DOWN = 0x28
SCAN_DOWN = 0x150  # The arrow keys carry the extended-key bit

XCB_KEY_PRESS = 2
XCB_KEY_RELEASE = 3
XCB_EVENT_MASK_KEY_PRESS = 1
XCB_EVENT_MASK_KEY_RELEASE = 2
EVDEV_KEY_W_X11 = 17 + 8
EVDEV_KEY_RETURN_X11 = 28 + 8
EVDEV_KEY_DOWN_X11 = 108 + 8
EVDEV_KEY_ESCAPE_X11 = 1 + 8
EVDEV_KEY_1_X11 = 2 + 8


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _global_xyz_m(pos: Dict[str, object]) -> Tuple[float, float, float]:
    return (
        (int(pos["cx"]) * CHUNK_EXTENT_MM + int(pos["lx_mm"])) * 0.001,
        (int(pos["cy"]) * CHUNK_EXTENT_MM + int(pos["ly_mm"])) * 0.001,
        (int(pos["cz"]) * CHUNK_EXTENT_MM + int(pos["lz_mm"])) * 0.001,
    )


def _dist_3d_m(a: Dict[str, object], b: Dict[str, object]) -> float:
    ax, ay, az = _global_xyz_m(a)
    bx, by, bz = _global_xyz_m(b)
    return math.sqrt((bx - ax) ** 2 + (by - ay) ** 2 + (bz - az) ** 2)


def _pose_dict(st: Dict[str, object]) -> Dict[str, int]:
    return {
        "cx": int(st["cx"]),
        "cy": int(st["cy"]),
        "cz": int(st["cz"]),
        "lx_mm": int(st["lx_mm"]),
        "ly_mm": int(st["ly_mm"]),
        "lz_mm": int(st["lz_mm"]),
        "tick": int(st["tick"]),
        "hp": int(st["hp"]),
    }


def _pack_xcb_key_event(event_type: int, keycode: int, root_win: int, target_win: int) -> bytes:
    """Pack a 32-byte X11 xcb_key_press_event_t / xcb_key_release_event_t wire struct."""
    return struct.pack(
        "<BBHIIIIhhhhHBB",
        event_type & 0xFF,
        keycode & 0xFF,
        0,
        0,
        root_win & 0xFFFFFFFF,
        target_win & 0xFFFFFFFF,
        0,
        0,
        0,
        0,
        0,
        0,
        1,
        0,
    )


class _QaClient:
    def __init__(self, port: int, timeout_s: float = 15.0) -> None:
        deadline = time.monotonic() + timeout_s
        last_err: Optional[Exception] = None
        while time.monotonic() < deadline:
            try:
                sock = socket.create_connection(("127.0.0.1", port), timeout=5.0)
                sock.settimeout(10.0)
                self._sock = sock
                self._buf = b""
                return
            except OSError as exc:
                last_err = exc
                time.sleep(0.1)
        raise RuntimeError(f"Could not connect to LoopbackQaServer on 127.0.0.1:{port}: {last_err}")

    def send(self, payload: Dict[str, object]) -> Dict[str, object]:
        line = (json.dumps(payload) + "\n").encode("utf-8")
        self._sock.sendall(line)
        while b"\n" not in self._buf:
            chunk = self._sock.recv(65536)
            if not chunk:
                raise RuntimeError(f"LoopbackQaServer closed connection during op={payload.get('op')!r}")
            self._buf += chunk
        raw, self._buf = self._buf.split(b"\n", 1)
        rep = json.loads(raw.decode("utf-8", errors="replace"))
        if not isinstance(rep, dict):
            raise RuntimeError(f"Expected JSON object reply, got: {rep!r}")
        return rep

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass


class _Win32KeySender:
    def __init__(self, pid: int) -> None:
        import ctypes.wintypes as wt

        self._wt = wt
        self._user32 = ctypes.WinDLL("user32", use_last_error=True)
        self._user32.IsWindowVisible.argtypes = [wt.HWND]
        self._user32.IsWindowVisible.restype = wt.BOOL
        self._user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
        self._user32.GetWindowThreadProcessId.restype = wt.DWORD
        self._user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
        self._user32.PostMessageW.restype = wt.BOOL
        self._pid = pid
        self.hwnd = self._find_hwnd(pid)
        if not self.hwnd:
            raise RuntimeError(f"No visible top-level Win32 HWND found for pid={pid}")

    def _find_hwnd(self, pid: int, timeout_s: float = 5.0) -> int:
        wt = self._wt
        enum_proc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
        deadline = time.monotonic() + timeout_s

        while True:
            found: List[int] = []

            def _cb(hwnd: int, _lp: int) -> bool:
                win_pid = wt.DWORD(0)
                self._user32.GetWindowThreadProcessId(hwnd, ctypes.byref(win_pid))
                if int(win_pid.value) == pid and self._user32.IsWindowVisible(hwnd):
                    found.append(int(hwnd))
                    return False
                return True

            self._user32.EnumWindows(enum_proc(_cb), 0)
            if found:
                return found[0]
            if time.monotonic() >= deadline:
                return 0
            time.sleep(0.1)

    def send_key(self, vk: int, scan: int, down: bool) -> bool:
        msg = WM_KEYDOWN if down else WM_KEYUP
        lparam = (scan << 16) | 1
        if not down:
            lparam |= (1 << 31) | (1 << 30)
        return bool(self._user32.PostMessageW(self._wt.HWND(self.hwnd), msg, vk, lparam))

    def set_w(self, down: bool) -> bool:
        return self.send_key(VK_W, SCAN_W, down)

    def _tap(self, vk: int, scan: int) -> bool:
        ok_d = self.send_key(vk, scan, True)
        time.sleep(0.05)
        ok_u = self.send_key(vk, scan, False)
        return ok_d and ok_u

    def tap_enter(self) -> bool:
        return self._tap(VK_RETURN, SCAN_RETURN)

    def tap_down(self) -> bool:
        return self._tap(VK_DOWN, SCAN_DOWN)

    def tap_escape(self) -> bool:
        return self._tap(VK_ESCAPE, SCAN_ESCAPE)

    def tap_digit(self, digit: int) -> bool:
        return self._tap(ord("0") + digit, SCAN_1 + (digit + 9) % 10)

    def close_window(self) -> None:
        self._user32.PostMessageW(self._wt.HWND(self.hwnd), WM_CLOSE, 0, 0)


class _XcbSetup(ctypes.Structure):
    _fields_ = [("pad", ctypes.c_byte * 8)]


class _XcbScreen(ctypes.Structure):
    _fields_ = [("root", ctypes.c_uint32)]


class _XcbScreenIter(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.POINTER(_XcbScreen)),
        ("rem", ctypes.c_int),
        ("index", ctypes.c_int),
    ]


class _XcbVoidCookie(ctypes.Structure):
    _fields_ = [("sequence", ctypes.c_uint)]


class _XcbKeySender:
    """Pure-Python ctypes XCB key sender targeting child windows under the X11 root window."""

    def __init__(self) -> None:
        lib_name = ctypes.util.find_library("xcb") or "libxcb.so.1"
        self._xcb = ctypes.CDLL(lib_name)
        self._libc = ctypes.CDLL(ctypes.util.find_library("c") or "libc.so.6")
        self._configure_signatures()
        display = os.environ.get("DISPLAY")
        disp_bytes = display.encode("utf-8") if display else None
        screen_num = ctypes.c_int(0)
        self._conn = self._xcb.xcb_connect(disp_bytes, ctypes.byref(screen_num))
        if not self._conn or self._xcb.xcb_connection_has_error(self._conn):
            raise RuntimeError(f"xcb_connect failed for DISPLAY={display!r}")
        setup = self._xcb.xcb_get_setup(self._conn)
        if not setup:
            self._xcb.xcb_disconnect(self._conn)
            self._conn = None
            raise RuntimeError("xcb_get_setup returned NULL")
        it = self._xcb.xcb_setup_roots_iterator(setup)
        if not it.data:
            self._xcb.xcb_disconnect(self._conn)
            self._conn = None
            raise RuntimeError("xcb_setup_roots_iterator returned empty screen list")
        self._root = int(it.data.contents.root)
        self._targets = self._collect_windows(self._root, max_depth=3)

    def _configure_signatures(self) -> None:
        xcb = self._xcb
        xcb.xcb_connect.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_int)]
        xcb.xcb_connect.restype = ctypes.c_void_p
        xcb.xcb_connection_has_error.argtypes = [ctypes.c_void_p]
        xcb.xcb_connection_has_error.restype = ctypes.c_int
        xcb.xcb_disconnect.argtypes = [ctypes.c_void_p]
        xcb.xcb_disconnect.restype = None
        xcb.xcb_get_setup.argtypes = [ctypes.c_void_p]
        xcb.xcb_get_setup.restype = ctypes.c_void_p
        xcb.xcb_setup_roots_iterator.argtypes = [ctypes.c_void_p]
        xcb.xcb_setup_roots_iterator.restype = _XcbScreenIter
        xcb.xcb_query_tree.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        xcb.xcb_query_tree.restype = _XcbVoidCookie
        xcb.xcb_query_tree_reply.argtypes = [ctypes.c_void_p, _XcbVoidCookie, ctypes.c_void_p]
        xcb.xcb_query_tree_reply.restype = ctypes.c_void_p
        xcb.xcb_query_tree_children.argtypes = [ctypes.c_void_p]
        xcb.xcb_query_tree_children.restype = ctypes.POINTER(ctypes.c_uint32)
        xcb.xcb_query_tree_children_length.argtypes = [ctypes.c_void_p]
        xcb.xcb_query_tree_children_length.restype = ctypes.c_int
        xcb.xcb_send_event.argtypes = [
            ctypes.c_void_p,
            ctypes.c_uint8,
            ctypes.c_uint32,
            ctypes.c_uint32,
            ctypes.c_char_p,
        ]
        xcb.xcb_send_event.restype = _XcbVoidCookie
        xcb.xcb_flush.argtypes = [ctypes.c_void_p]
        xcb.xcb_flush.restype = ctypes.c_int
        self._libc.free.argtypes = [ctypes.c_void_p]
        self._libc.free.restype = None

    def _collect_windows(self, win: int, max_depth: int) -> List[int]:
        if max_depth <= 0 or not self._conn:
            return []
        result: List[int] = []
        cookie = self._xcb.xcb_query_tree(self._conn, win)
        reply = self._xcb.xcb_query_tree_reply(self._conn, cookie, None)
        if not reply:
            return []
        try:
            count = int(self._xcb.xcb_query_tree_children_length(reply))
            children = self._xcb.xcb_query_tree_children(reply)
            child_ids = [int(children[i]) for i in range(max(0, count))]
        finally:
            self._libc.free(reply)
        for cid in child_ids:
            result.append(cid)
            result.extend(self._collect_windows(cid, max_depth - 1))
        return result

    def _send_key(self, keycode: int, down: bool) -> bool:
        if not self._conn:
            return False
        self._targets = self._collect_windows(self._root, max_depth=3)
        if not self._targets:
            return False
        ev_type = XCB_KEY_PRESS if down else XCB_KEY_RELEASE
        ev_mask = XCB_EVENT_MASK_KEY_PRESS if down else XCB_EVENT_MASK_KEY_RELEASE
        for win in self._targets:
            raw = _pack_xcb_key_event(ev_type, keycode, self._root, win)
            self._xcb.xcb_send_event(self._conn, 0, win, ev_mask, raw)
        self._xcb.xcb_flush(self._conn)
        return True

    def set_w(self, down: bool) -> bool:
        return self._send_key(EVDEV_KEY_W_X11, down)

    def _tap(self, keycode: int) -> bool:
        ok_d = self._send_key(keycode, True)
        time.sleep(0.05)
        ok_u = self._send_key(keycode, False)
        return ok_d and ok_u

    def tap_enter(self) -> bool:
        return self._tap(EVDEV_KEY_RETURN_X11)

    def tap_down(self) -> bool:
        return self._tap(EVDEV_KEY_DOWN_X11)

    def tap_escape(self) -> bool:
        return self._tap(EVDEV_KEY_ESCAPE_X11)

    def tap_digit(self, digit: int) -> bool:
        return self._tap(EVDEV_KEY_1_X11 + (digit + 9) % 10)

    def close(self) -> None:
        if self._conn:
            self._xcb.xcb_disconnect(self._conn)
            self._conn = None


def _wait_for_log_phase(log_path: pathlib.Path, proc: subprocess.Popen, needle: str, timeout_s: float = 60.0) -> str:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if log_path.is_file():
            txt = log_path.read_text(encoding="utf-8", errors="replace")
            if needle in txt:
                return txt
        if proc.poll() is not None:
            txt = log_path.read_text(encoding="utf-8", errors="replace") if log_path.is_file() else ""
            raise RuntimeError(f"islwe_game exited early (rc={proc.returncode}) waiting for {needle!r}\n{txt}")
        time.sleep(0.1)
    txt = log_path.read_text(encoding="utf-8", errors="replace") if log_path.is_file() else ""
    raise RuntimeError(f"Timed out waiting for {needle!r} after {timeout_s}s\n{txt}")


def _placed_pose(log_path: pathlib.Path) -> Dict[str, int]:
    """Where the game put the player when it took up a save, before its first step."""
    lines = [ln for ln in log_path.read_text(encoding="utf-8", errors="replace").splitlines() if "phase=placed " in ln]
    if not lines:
        raise RuntimeError(f"{log_path.name} does not say where the player was put")
    return {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", lines[-1])}


def _places_to_judge(placed: Dict[str, int], seen: Dict[str, int]) -> List[Dict[str, int]]:
    """Where the game put the player, and where the player was seen some frames later if nothing moved them since.

    A loaded game goes on at once, with the creatures around the player too. One that bites throws the player about
    1.6 m back, and a player who was dead comes back to life elsewhere. Then only the first place counts.
    """
    return [placed] if seen["hp"] < placed["hp"] or placed["hp"] <= 0 else [placed, seen]


def _dist_after_loading_m(saved: Dict[str, int], placed: Dict[str, int], seen: Dict[str, int]) -> float:
    return max(_dist_3d_m(saved, place) for place in _places_to_judge(placed, seen))


def _wait_for_frames(qa: _QaClient, target_frame: int, timeout_s: float = 45.0) -> Dict[str, object]:
    deadline = time.monotonic() + timeout_s
    last_st: Dict[str, object] = {}
    while time.monotonic() < deadline:
        last_st = qa.send({"op": "status"})
        if int(last_st.get("frame", 0)) >= target_frame:
            return last_st
        time.sleep(0.05)
    raise RuntimeError(f"Timed out waiting for frame >= {target_frame} (last={last_st.get('frame')!r})")


def _wait_until_still(qa: _QaClient, timeout_s: float = 30.0) -> Dict[str, object]:
    """Wait until the player has stopped, and pause, so that nothing but the save decides where the next session starts.

    The keys are up, but the player may still be falling from the last step of the walk. Still means one
    position over 10 frames and 0.5 s of game time. Only in water, where a current carries the player along, may
    it change, and no faster than MAX_CURRENT_M_S. The pause keeps a creature from biting the player, who is
    thrown back by it, between this answer and the save. A player who was just bitten is about to be thrown, and a
    dead one comes back to life elsewhere, so neither is still.
    """

    def moved(since: Dict[str, object], st: Dict[str, object]) -> bool:
        if int(st["hp"]) < int(since["hp"]) or int(st["hp"]) <= 0:
            return True
        elapsed_s = (int(st["tick"]) - int(since["tick"])) / TICKS_PER_SECOND
        allowed_m = MAX_CURRENT_M_S * elapsed_s if st.get("in_water") else 0.0
        return _dist_3d_m(_pose_dict(st), _pose_dict(since)) > allowed_m

    deadline = time.monotonic() + timeout_s
    since = st = qa.send({"op": "status"})
    while time.monotonic() < deadline:
        time.sleep(0.05)
        st = qa.send({"op": "status"})
        if (
            not moved(since, st)
            and int(st["frame"]) - int(since["frame"]) >= 10
            and int(st["tick"]) - int(since["tick"]) >= TICKS_PER_SECOND // 2
        ):
            st = qa.send({"op": "pause"})
            if not moved(since, st):
                return st
            qa.send({"op": "pause"})
        if moved(since, st):
            since = st
    raise RuntimeError(
        f"The player did not come to rest within {timeout_s} s (last moved to {_pose_dict(since)}; "
        f"now {_pose_dict(st)}, frame {st['frame']}, paused {st.get('paused')}, in water {st.get('in_water')})"
    )


def _close_gracefully(proc: subprocess.Popen, win_sender: Optional[_Win32KeySender], timeout_s: float = 20.0) -> int:
    if proc.poll() is not None:
        return int(proc.returncode)
    if sys.platform == "win32" and win_sender is not None:
        win_sender.close_window()
    elif hasattr(signal, "SIGTERM"):
        proc.send_signal(signal.SIGTERM)
    else:
        proc.terminate()
    try:
        return int(proc.wait(timeout=timeout_s))
    except subprocess.TimeoutExpired:
        proc.kill()
        return int(proc.wait(timeout=5.0))


def evaluate_quit_save_report(
    report: Dict[str, object],
    max_pos_err_m: float = 0.5,
    max_tick_diff_s: float = 1.0,
    min_walk_m: float = 5.0,
) -> List[str]:
    """Validate Session 1 quit-save and Session 2 single-Continue recovery criteria."""
    errors: List[str] = []

    s1 = report.get("session1")
    if not isinstance(s1, dict):
        errors.append("missing session1 telemetry")
    else:
        if int(s1.get("exit_code", -1)) != 0:
            errors.append(f"session1: expected exit_code=0, got {s1.get('exit_code')!r}")
        moved_m = s1.get("moved_m")
        if not isinstance(moved_m, (int, float)) or not math.isfinite(float(moved_m)) or float(moved_m) < min_walk_m:
            errors.append(f"session1: moved_m={moved_m!r} < {min_walk_m}")
        if not s1.get("quit_save_log_ok"):
            errors.append("session1: missing phase=quit_save status=ok in startup log")
        if not s1.get("autosave_0_exists"):
            errors.append("session1: autosave_0.islwe missing")
        if int(s1.get("autosave_0_bytes", 0)) <= 0:
            errors.append(f"session1: autosave_0_bytes={s1.get('autosave_0_bytes')!r} <= 0")

    s2 = report.get("session2")
    if not isinstance(s2, dict):
        errors.append("missing session2 telemetry")
    else:
        if int(s2.get("exit_code", -1)) != 0:
            errors.append(f"session2: expected exit_code=0, got {s2.get('exit_code')!r}")
        if not s2.get("continue_prompt_opened"):
            errors.append("session2: the main menu did not open on relaunch")
        if not s2.get("continue_prompt_log_ok"):
            errors.append("session2: missing phase=main_menu status=ok in startup log")
        if not s2.get("continue_save_log_ok"):
            errors.append("session2: missing phase=continue_save status=ok in startup log")
        if not s2.get("continue_menu_closed"):
            errors.append("session2: continue menu did not close after one Return press")

    cmp_data = report.get("comparison")
    if not isinstance(cmp_data, dict):
        errors.append("missing comparison telemetry")
    else:
        dist_m = cmp_data.get("dist_err_m")
        if not isinstance(dist_m, (int, float)) or not math.isfinite(float(dist_m)) or float(dist_m) > max_pos_err_m:
            errors.append(f"comparison: dist_err_m={dist_m!r} > {max_pos_err_m}")
        tick_s = cmp_data.get("tick_diff_s")
        if not isinstance(tick_s, (int, float)) or not math.isfinite(float(tick_s)) or float(tick_s) > max_tick_diff_s:
            errors.append(f"comparison: tick_diff_s={tick_s!r} > {max_tick_diff_s}")

    return errors


def _make_passing_report() -> Dict[str, object]:
    return {
        "session1": {
            "exit_code": 0,
            "moved_m": 12.4,
            "autosave_count_before_quit": 0,
            "quit_save_log_ok": True,
            "autosave_0_exists": True,
            "autosave_0_bytes": 65536,
            "pre_quit_pose": {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 12000, "ly_mm": 1600, "lz_mm": 8000, "tick": 1200000},
        },
        "session2": {
            "exit_code": 0,
            "continue_prompt_opened": True,
            "continue_prompt_log_ok": True,
            "continue_save_log_ok": True,
            "continue_menu_closed": True,
            "restored_pose": {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 12120, "ly_mm": 1600, "lz_mm": 8000, "tick": 1206000},
        },
        "comparison": {
            "dist_err_m": 0.12,
            "tick_diff_s": 0.05,
        },
    }


def run_self_test() -> int:
    ok_rep = _make_passing_report()
    assert evaluate_quit_save_report(ok_rep) == [], evaluate_quit_save_report(ok_rep)

    # XCB packet packing sanity (32 bytes, exact header fields)
    pkt = _pack_xcb_key_event(XCB_KEY_PRESS, EVDEV_KEY_RETURN_X11, 0x100, 0x200)
    assert len(pkt) == 32, len(pkt)
    assert pkt[0] == XCB_KEY_PRESS and pkt[1] == EVDEV_KEY_RETURN_X11

    # Missing quit_save + missing autosave_0.islwe
    bad_qs = json.loads(json.dumps(ok_rep))
    bad_qs["session1"]["quit_save_log_ok"] = False
    bad_qs["session1"]["autosave_0_exists"] = False
    bad_qs["session1"]["autosave_0_bytes"] = 0
    errs = evaluate_quit_save_report(bad_qs)
    assert len(errs) == 3, errs

    # dist_err_m > 0.5 and tick_diff_s > 1.0
    bad_cmp = json.loads(json.dumps(ok_rep))
    bad_cmp["comparison"]["dist_err_m"] = 0.51
    bad_cmp["comparison"]["tick_diff_s"] = 1.05
    errs = evaluate_quit_save_report(bad_cmp)
    assert len(errs) == 2, errs

    # The place of the load counts, and that of some frames later unless the player was bitten or dead
    at = {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 1000, "ly_mm": 0, "lz_mm": 0, "tick": 0, "hp": 80}
    for placed_mm, placed_hp, seen_mm, seen_hp, want_m in (
        (1000, 80, 1000, 80, 0.0),
        (1000, 80, 3000, 80, 2.0),
        (1000, 80, 3000, 81, 2.0),
        (1000, 80, 3000, 60, 0.0),
        (1000, 0, 3000, 100, 0.0),
        (2000, 80, 1000, 80, 1.0),
        (2000, 80, 1000, 60, 1.0),
        (2000, 0, 1000, 100, 1.0),
    ):
        placed, seen = {**at, "lx_mm": placed_mm, "hp": placed_hp}, {**at, "lx_mm": seen_mm, "hp": seen_hp}
        assert _dist_after_loading_m(at, placed, seen) == want_m, (placed, seen)

    with tempfile.TemporaryDirectory(prefix="islwe-placed-") as td:
        log = pathlib.Path(td) / "startup.log"
        line = "[+12ms] phase=placed status=ok cx=0 cy=-1 cz=2 lx_mm=1000 ly_mm=0 lz_mm=5 tick=6000 hp=80"
        earlier = line.replace("hp=80", "hp=9")
        log.write_text("\n".join((earlier, line, "[+13ms] phase=first_frame status=ok")), encoding="utf-8")
        assert _placed_pose(log) == {**at, "cy": -1, "cz": 2, "lz_mm": 5, "tick": 6000}, _placed_pose(log)

    # Non-zero exits
    bad_rc = json.loads(json.dumps(ok_rep))
    bad_rc["session1"]["exit_code"] = 1
    bad_rc["session2"]["exit_code"] = 2
    errs = evaluate_quit_save_report(bad_rc)
    assert len(errs) == 2, errs

    # Walk shorter than min_walk_m
    bad_walk = json.loads(json.dumps(ok_rep))
    bad_walk["session1"]["moved_m"] = 4.9
    errs = evaluate_quit_save_report(bad_walk)
    assert len(errs) == 1, errs

    # Continue prompt did not open / save did not log
    bad_prompt = json.loads(json.dumps(ok_rep))
    bad_prompt["session2"]["continue_prompt_opened"] = False
    bad_prompt["session2"]["continue_prompt_log_ok"] = False
    bad_prompt["session2"]["continue_save_log_ok"] = False
    bad_prompt["session2"]["continue_menu_closed"] = False
    errs = evaluate_quit_save_report(bad_prompt)
    assert len(errs) == 4, errs

    # A falling player is not still; the wait ends 10 frames and 0.5 s of game time after the last movement.
    class _FallingPlayer:
        def __init__(self, lands_at: int, mm_per_frame: int = 10, in_water: bool = False, bites: int = 0) -> None:
            self.frame, self.lands_at, self.mm_per_frame, self.in_water = 0, lands_at, mm_per_frame, in_water
            self.paused, self.bites, self.lx_mm = False, bites, 0
            self.hp_from: Dict[int, int] = {0: 100}  # By frame

        def send(self, payload: Dict[str, object]) -> Dict[str, object]:
            if payload["op"] == "pause":
                self.paused = not self.paused
                if self.paused and self.bites > 0:  # In the last step before the pause
                    self.bites -= 1
                    self.lx_mm += 700
            if not self.paused:
                self.frame += 1
            lz = 21000 - self.mm_per_frame * min(self.frame, self.lands_at)
            return {
                "cx": 0, "cy": 0, "cz": 0, "lx_mm": self.lx_mm, "ly_mm": 0, "lz_mm": lz,
                "hp": [hp for frame, hp in self.hp_from.items() if frame <= self.frame][-1],
                "frame": self.frame, "tick": self.frame * TICKS_PER_SECOND // 10, "in_water": self.in_water,
            }  # fmt: skip

    landed = _FallingPlayer(4)
    still = _wait_until_still(landed)  # type: ignore[arg-type]
    assert still["lz_mm"] == 20960 and still["frame"] == 14 and landed.paused, still
    # Thrown back in the moment of the pause: the game goes on until the player is still again
    bitten = _FallingPlayer(4, bites=1)
    still = _wait_until_still(bitten)  # type: ignore[arg-type]
    assert still["lx_mm"] == 700 and int(still["frame"]) >= 24 and bitten.paused, still
    # Bitten but not thrown yet, or dead: neither is still
    for hp_from, first_frame in (({0: 100, 12: 75}, 22), ({0: 100, 2: 0, 20: 100}, 29)):
        hurt = _FallingPlayer(4)
        hurt.hp_from = hp_from
        still = _wait_until_still(hurt)  # type: ignore[arg-type]
        assert still["frame"] == first_frame and hurt.paused, still
    try:
        _wait_until_still(_FallingPlayer(10**6), timeout_s=0.3)  # type: ignore[arg-type]
    except RuntimeError as exc:
        assert "did not come to rest" in str(exc), exc
    else:
        raise AssertionError("a player who never lands was taken for still")

    # A current of 0.4 m/s counts as still, but only in water; one of 0.6 m/s never does.
    drifting = _wait_until_still(_FallingPlayer(10**6, 40, in_water=True))  # type: ignore[arg-type]
    assert drifting["frame"] == 11, drifting
    for mm_per_frame, in_water in ((40, False), (60, True)):
        try:
            _wait_until_still(_FallingPlayer(10**6, mm_per_frame, in_water), timeout_s=0.3)  # type: ignore[arg-type]
        except RuntimeError:
            continue
        raise AssertionError(f"{mm_per_frame} mm in 0.1 s was taken for still (in water: {in_water})")

    print("OK: verify_packaged_quit_save.py self-test passed.")
    return 0


def run_live_check(args: argparse.Namespace) -> int:
    exe = pathlib.Path(args.exe).resolve()
    workdir = pathlib.Path(args.workdir).resolve()
    out_dir = pathlib.Path(args.out_dir).resolve()
    if not exe.is_file():
        raise FileNotFoundError(f"Executable not found: {exe}")
    out_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="islwe_quitsave_data_") as td:
        data_root = pathlib.Path(td)
        base_env = os.environ.copy()
        if sys.platform == "win32":
            base_env["LOCALAPPDATA"] = str(data_root)
            base_env["APPDATA"] = str(data_root)
        else:
            base_env["XDG_DATA_HOME"] = str(data_root)
        base_env["ISLWE_VK_VALIDATION"] = "0"
        base_env["ISLWE_NO_MESSAGEBOX"] = "1"

        s1_flags = [
            "--seed",
            str(args.seed),
            "--autosave-interval-s",
            str(args.autosave_interval_s),
            "--no-messagebox",
        ]
        # Session 2 omits --seed because should_open_startup_continue_menu suppresses the prompt when --seed is set.
        s2_flags = [
            "--autosave-interval-s",
            str(args.autosave_interval_s),
            "--no-messagebox",
        ]
        if args.force_fast_start:
            s1_flags.append("--force-fast-start")
            s2_flags.append("--force-fast-start")

        # --- Session 1: walk & normal exit (must quit-save) ---
        s1_log = out_dir / "startup_s1.log"
        s1_out = out_dir / "stdout_s1.log"
        s1_err = out_dir / "stderr_s1.log"
        if s1_log.exists():
            s1_log.unlink()
        port1 = _pick_free_port()
        env1 = base_env.copy()
        env1["ISLWE_STARTUP_LOG"] = str(s1_log)

        win_s1: Optional[_Win32KeySender] = None
        xcb_s1: Optional[_XcbKeySender] = None
        qa1: Optional[_QaClient] = None
        p1: Optional[subprocess.Popen] = None
        st0: Dict[str, object] = {}
        pre_quit_pose: Dict[str, int] = {}
        autosave_count_before_quit = 0
        moved_m = 0.0
        rc1 = -1

        with open(s1_out, "wb") as fout, open(s1_err, "wb") as ferr:
            p1 = subprocess.Popen(
                [str(exe), *s1_flags, "--input-listen", str(port1), "--startup-log", str(s1_log)],
                cwd=str(workdir),
                env=env1,
                stdout=fout,
                stderr=ferr,
            )
            try:
                _wait_for_log_phase(s1_log, p1, "phase=first_frame status=ok", timeout_s=90.0)
                if sys.platform == "win32":
                    win_s1 = _Win32KeySender(p1.pid)
                    sender1 = win_s1
                else:
                    xcb_s1 = _XcbKeySender()
                    sender1 = xcb_s1
                qa1 = _QaClient(port1)
                st0 = _wait_for_frames(qa1, 5, timeout_s=60.0)
                prev_pose = _pose_dict(st0)

                t_start = time.monotonic()
                t_min_end = t_start + float(args.walk_seconds)
                t_hard_end = t_start + max(float(args.walk_seconds) + 12.0, 20.0)
                last_check = t_start
                sender1.set_w(True)
                while time.monotonic() < t_hard_end:
                    time.sleep(0.25)
                    cur_st = qa1.send({"op": "status"})
                    cur_pose = _pose_dict(cur_st)
                    moved_m = _dist_3d_m(st0, cur_pose)
                    now = time.monotonic()
                    if now >= t_min_end and moved_m >= float(args.min_walk_m):
                        break
                    if now - last_check >= 0.75:
                        step_m = _dist_3d_m(prev_pose, cur_pose)
                        if step_m < 0.35:
                            qa1.send({"op": "look", "dyaw_mrad": 900, "dpitch_mrad": 0})
                        prev_pose = cur_pose
                        last_check = now
                    sender1.set_w(True)
                sender1.set_w(False)

                st_settle = _wait_until_still(qa1)
                pre_quit_pose = _pose_dict(st_settle)
                moved_m = _dist_3d_m(st0, pre_quit_pose)
                autosave_count_before_quit = int(st_settle.get("autosave_count", 0))
            finally:
                if win_s1 is not None:
                    win_s1.set_w(False)
                if xcb_s1 is not None:
                    xcb_s1.set_w(False)
                if qa1 is not None:
                    qa1.close()
                rc1 = _close_gracefully(p1, win_s1, timeout_s=20.0)
                if xcb_s1 is not None:
                    xcb_s1.close()

        s1_log_txt = s1_log.read_text(encoding="utf-8", errors="replace") if s1_log.is_file() else ""
        autosave_matches = sorted(data_root.rglob("autosave_0.islwe"))
        autosave_0_exists = bool(autosave_matches)
        autosave_0_bytes = autosave_matches[0].stat().st_size if autosave_0_exists else 0

        # --- Session 2: relaunch without --continue, single Return key ---
        s2_log = out_dir / "startup_s2.log"
        s2_out = out_dir / "stdout_s2.log"
        s2_err = out_dir / "stderr_s2.log"
        if s2_log.exists():
            s2_log.unlink()
        port2 = _pick_free_port()
        env2 = base_env.copy()
        env2["ISLWE_STARTUP_LOG"] = str(s2_log)

        win_s2: Optional[_Win32KeySender] = None
        xcb_s2: Optional[_XcbKeySender] = None
        qa2: Optional[_QaClient] = None
        p2: Optional[subprocess.Popen] = None
        continue_prompt_opened = False
        continue_menu_closed = False
        restored_pose: Dict[str, int] = {}
        rc2 = -1

        with open(s2_out, "wb") as fout, open(s2_err, "wb") as ferr:
            p2 = subprocess.Popen(
                [str(exe), *s2_flags, "--input-listen", str(port2), "--startup-log", str(s2_log)],
                cwd=str(workdir),
                env=env2,
                stdout=fout,
                stderr=ferr,
            )
            try:
                _wait_for_log_phase(s2_log, p2, "phase=main_menu status=ok", timeout_s=90.0)
                if sys.platform == "win32":
                    win_s2 = _Win32KeySender(p2.pid)
                    sender2 = win_s2
                else:
                    xcb_s2 = _XcbKeySender()
                    sender2 = xcb_s2
                qa2 = _QaClient(port2)
                st_prompt = qa2.send({"op": "status"})
                continue_prompt_opened = bool(st_prompt.get("main_menu") is True and st_prompt.get("menu_row") == 0)
                if continue_prompt_opened:
                    time.sleep(0.2)
                    if not sender2.tap_enter():
                        raise RuntimeError("Failed to send Return key event to Session 2")
                    _wait_for_log_phase(s2_log, p2, "phase=first_frame status=ok", timeout_s=90.0)
                    deadline = time.monotonic() + 25.0
                    st_closed: Optional[Dict[str, object]] = None
                    while time.monotonic() < deadline:
                        time.sleep(0.1)
                        st_cur = qa2.send({"op": "status"})
                        if not st_cur.get("main_menu") and not st_cur.get("menu_open"):
                            st_closed = st_cur
                            break
                    if st_closed is not None:
                        continue_menu_closed = True
                        st_after = _wait_for_frames(qa2, int(st_closed.get("frame", 0)) + 2, timeout_s=30.0)
                        restored_pose = _pose_dict(st_after)
            finally:
                if qa2 is not None:
                    qa2.close()
                rc2 = _close_gracefully(p2, win_s2, timeout_s=20.0)
                if xcb_s2 is not None:
                    xcb_s2.close()

        s2_log_txt = s2_log.read_text(encoding="utf-8", errors="replace") if s2_log.is_file() else ""
        placed_pose = _placed_pose(s2_log) if restored_pose else {}
        dist_err_m = (
            _dist_after_loading_m(pre_quit_pose, placed_pose, restored_pose)
            if pre_quit_pose and restored_pose
            else float("inf")
        )
        tick_diff_s = (
            abs(int(restored_pose["tick"]) - int(pre_quit_pose["tick"])) / float(TICKS_PER_SECOND)
            if pre_quit_pose and restored_pose
            else float("inf")
        )

        report: Dict[str, object] = {
            "session1": {
                "exit_code": rc1,
                "moved_m": round(moved_m, 4),
                "autosave_count_before_quit": autosave_count_before_quit,
                "quit_save_log_ok": "phase=quit_save status=ok" in s1_log_txt,
                "autosave_0_exists": autosave_0_exists,
                "autosave_0_bytes": autosave_0_bytes,
                "pre_quit_pose": pre_quit_pose,
            },
            "session2": {
                "exit_code": rc2,
                "continue_prompt_opened": continue_prompt_opened,
                "continue_prompt_log_ok": "phase=main_menu status=ok" in s2_log_txt,
                "continue_save_log_ok": "phase=continue_save status=ok" in s2_log_txt,
                "continue_menu_closed": continue_menu_closed,
                "placed_pose": placed_pose,
                "restored_pose": restored_pose,
            },
            "comparison": {
                "dist_err_m": round(dist_err_m, 4) if math.isfinite(dist_err_m) else None,
                "tick_diff_s": round(tick_diff_s, 4) if math.isfinite(tick_diff_s) else None,
            },
        }
        report_path = out_dir / "quit_save_report.json"
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report, indent=2))
        errors = evaluate_quit_save_report(
            report,
            max_pos_err_m=float(args.max_pos_err_m),
            max_tick_diff_s=float(args.max_tick_diff_s),
            min_walk_m=float(args.min_walk_m),
        )
        if errors:
            for err in errors:
                print(f"FAIL: {err}", file=sys.stderr)
            return 1
        print(
            f"OK: quit-save verified (dist_err_m={dist_err_m:.4f} <= {args.max_pos_err_m}, "
            f"tick_diff_s={tick_diff_s:.4f} <= {args.max_tick_diff_s})."
        )
        return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify normal-exit quit-save and single Continue recovery.")
    parser.add_argument("--self-test", action="store_true", help="Run pure-Python evaluator & packet self-tests.")
    parser.add_argument("--exe", default="", help="Path to islwe_game executable.")
    parser.add_argument("--workdir", default="", help="Working directory for islwe_game.")
    parser.add_argument("--out-dir", default="", help="Directory for startup logs and JSON report.")
    parser.add_argument("--seed", type=int, default=42)
    # Longer, and in the world of seed 42 the player walks into a predator
    parser.add_argument("--walk-seconds", type=float, default=5.0)
    parser.add_argument("--min-walk-m", type=float, default=5.0)
    parser.add_argument("--autosave-interval-s", type=int, default=600)
    parser.add_argument("--max-pos-err-m", type=float, default=0.5)
    parser.add_argument("--max-tick-diff-s", type=float, default=1.0)
    parser.add_argument("--force-fast-start", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()
    if not args.exe or not args.workdir or not args.out_dir:
        parser.error("--exe, --workdir, and --out-dir are required unless --self-test is set")
    return run_live_check(args)


if __name__ == "__main__":
    raise SystemExit(main())
