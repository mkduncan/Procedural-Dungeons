#!/usr/bin/env python3
"""Measure 60-second moving play on the unpacked Windows islwe_game package across >= 3 chunks.

Drives movement directly via Win32 WM_KEYDOWN/WM_KEYUP for 'W' on the game window handle (always released
in finally, no focus stealing) and steers with loopback op=look (never op=move teleportation) when
horizontal displacement stalls. Tracks total_distance_m, start_pos, end_pos, and chunk_timeline, then
validates startup.log and prints present_mode, display_refresh_hz, chunks visited, and acceptance metrics.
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

WM_CLOSE = 0x0010
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
VK_W = 0x57
SCAN_W = 0x11
LPARAM_W_DOWN = (SCAN_W << 16) | 1
LPARAM_W_UP = (1 << 31) | (1 << 30) | (SCAN_W << 16) | 1


def _post_w_key(hwnd: int, down: bool) -> bool:
    if sys.platform != "win32" or not hwnd:
        return False
    msg = WM_KEYDOWN if down else WM_KEYUP
    lp = LPARAM_W_DOWN if down else LPARAM_W_UP
    return bool(ctypes.windll.user32.PostMessageW(wt.HWND(hwnd), msg, VK_W, lp))


def _find_window_for_pid(pid: int) -> int:
    if sys.platform != "win32":
        return 0
    found = [0]
    EnumProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def cb(hwnd: int, _lparam: int) -> bool:
        proc_id = wt.DWORD(0)
        ctypes.windll.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(proc_id))
        if proc_id.value == pid and ctypes.windll.user32.IsWindowVisible(hwnd):
            found[0] = hwnd
            return False
        return True

    ctypes.windll.user32.EnumWindows(EnumProc(cb), 0)
    return found[0]


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _chunk_from_status(rep: Dict[str, object]) -> Tuple[int, int, int]:
    return (int(rep.get("cx", 0)), int(rep.get("cy", 0)), int(rep.get("cz", 0)))


def _global_xz_mm(rep: Dict[str, object]) -> Tuple[float, float]:
    cx, _, cz = _chunk_from_status(rep)
    lx = float(rep.get("lx_mm", 0.0))
    lz = float(rep.get("lz_mm", 0.0))
    return (cx * 32768.0 + lx, cz * 32768.0 + lz)


def _pos_dict(rep: Dict[str, object]) -> Dict[str, int]:
    return {
        "cx": int(rep.get("cx", 0)),
        "cy": int(rep.get("cy", 0)),
        "cz": int(rep.get("cz", 0)),
        "lx_mm": int(rep.get("lx_mm", 0)),
        "ly_mm": int(rep.get("ly_mm", 0)),
        "lz_mm": int(rep.get("lz_mm", 0)),
        "yaw_mrad": int(rep.get("yaw_mrad", 0)),
    }


def _compute_horiz_disp_m(a: Dict[str, object], b: Dict[str, object]) -> float:
    ax, az = _global_xz_mm(a)
    bx, bz = _global_xz_mm(b)
    return math.hypot(bx - ax, bz - az) * 0.001


def _border_dist_mm(rep: Dict[str, object]) -> int:
    """Distance in mm from the nearest horizontal chunk boundary."""
    lx = int(rep.get("lx_mm", 0))
    lz = int(rep.get("lz_mm", 0))
    return min(lx, 32768 - lx, lz, 32768 - lz)


def _yaw_toward_center_mrad(rep: Dict[str, object]) -> int:
    """Yaw in milliradians pointing from player's local XZ toward chunk center (16384, 16384)."""
    dx = 16384.0 - float(rep.get("lx_mm", 16384.0))
    dz = 16384.0 - float(rep.get("lz_mm", 16384.0))
    return int(round(math.atan2(dx, -dz) * 1000.0))


def _wrap_mrad(diff_mrad: int) -> int:
    """Wrap yaw delta in milliradians into [-3142, +3142]."""
    two_pi = 6283
    d = ((int(diff_mrad) + 3142) % two_pi) - 3142
    if d < -3142:
        d += two_pi
    elif d > 3142:
        d -= two_pi
    return d


def evaluate_walk_report(
    report: Dict[str, object],
    min_chunks: int = 3,
    max_p50_ms: float = 33.3,
    max_p99_ms: float = 50.0,
    min_crossings: int = 5,
    max_frame_ms: float = 100.0,
) -> List[str]:
    errs: List[str] = []
    chunks = report.get("distinct_chunks_visited", 0)
    if not isinstance(chunks, int) or chunks < min_chunks:
        errs.append(f"distinct_chunks_visited={chunks} < {min_chunks}")
    crossings = report.get("chunk_border_crossings", 0)
    if not isinstance(crossings, int) or crossings < min_crossings:
        errs.append(f"chunk_border_crossings={crossings} < {min_crossings}")
    p50 = report.get("frame_time_p50_ms")
    p99 = report.get("frame_time_p99_ms")
    fmax = report.get("frame_time_max_ms")
    over100 = report.get("frames_over_100ms")
    if not isinstance(p50, (int, float)) or p50 <= 0.0 or p50 > max_p50_ms:
        errs.append(f"frame_time_p50_ms={p50} exceeds <= {max_p50_ms}")
    if not isinstance(p99, (int, float)) or p99 <= 0.0 or p99 > max_p99_ms:
        errs.append(f"frame_time_p99_ms={p99} exceeds <= {max_p99_ms}")
    if not isinstance(fmax, (int, float)) or fmax <= 0.0 or fmax > max_frame_ms:
        errs.append(f"frame_time_max_ms={fmax} exceeds <= {max_frame_ms}")
    if not isinstance(over100, int) or over100 != 0:
        errs.append(f"frames_over_100ms={over100} != 0")
    pm = report.get("present_mode", "")
    if pm not in vpl.VALID_PRESENT_MODES:
        errs.append(f"invalid present_mode={pm!r}")
    hz = report.get("display_refresh_hz")
    if not isinstance(hz, int) or hz < 0:
        errs.append(f"invalid display_refresh_hz={hz!r}")
    if report.get("exit_code") != 0:
        errs.append(f"exit_code={report.get('exit_code')} != 0")
    return errs


def run_self_test() -> int:
    ok_rep = {
        "distinct_chunks_visited": 4,
        "chunk_border_crossings": 5,
        "frame_time_p50_ms": 20.8,
        "frame_time_p99_ms": 35.1,
        "frame_time_max_ms": 62.4,
        "frames_over_100ms": 0,
        "present_mode": "fifo",
        "display_refresh_hz": 48,
        "exit_code": 0,
    }
    assert evaluate_walk_report(ok_rep) == []
    bad_rep = dict(
        ok_rep,
        distinct_chunks_visited=2,
        chunk_border_crossings=4,
        frame_time_p50_ms=34.0,
        frame_time_p99_ms=55.0,
        frame_time_max_ms=112.0,
        frames_over_100ms=2,
        present_mode="bad",
        display_refresh_hz=-1,
        exit_code=1,
    )
    assert len(evaluate_walk_report(bad_rep)) == 9
    s0 = {"cx": 0, "cy": 0, "cz": 0, "lx_mm": 32000, "lz_mm": 1000}
    s1 = {"cx": 1, "cy": 0, "cz": 0, "lx_mm": 2000, "lz_mm": 1000}
    assert abs(_compute_horiz_disp_m(s0, s1) - 2.768) < 1e-6
    assert _wrap_mrad(0) == 0
    assert abs(_wrap_mrad(6283)) <= 1
    assert abs(_wrap_mrad(-6283)) <= 1
    assert -3142 <= _wrap_mrad(4712) <= 3142
    assert -3142 <= _wrap_mrad(-4712) <= 3142
    assert _wrap_mrad(4712) < 0
    assert _border_dist_mm({"lx_mm": 16384, "lz_mm": 16384}) == 16384
    assert _border_dist_mm({"lx_mm": 1200, "lz_mm": 16384}) == 1200
    assert _border_dist_mm({"lx_mm": 30000, "lz_mm": 2500}) == 2500
    assert abs(_yaw_toward_center_mrad({"lx_mm": 16384, "lz_mm": 28000})) <= 1
    assert abs(_yaw_toward_center_mrad({"lx_mm": 2000, "lz_mm": 16384}) - 1571) <= 1
    print("OK: verify_packaged_walk_perf.py self-test passed.")
    return 0


def run_walk(args: argparse.Namespace) -> int:
    exe = pathlib.Path(args.exe).resolve()
    workdir = pathlib.Path(args.workdir).resolve() if args.workdir else exe.parent
    out_dir = pathlib.Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    startup_log = out_dir / "walk_startup.log"
    stdout_log = out_dir / "walk_stdout.log"
    stderr_log = out_dir / "walk_stderr.log"
    if startup_log.exists():
        startup_log.unlink()

    port = _pick_free_port()
    visited_chunks: List[List[int]] = []
    visited_set = set()
    chunk_timeline: List[List[object]] = []
    total_steers = 0
    total_distance_m = 0.0
    start_pos: Dict[str, int] = {}
    end_pos: Dict[str, int] = {}
    last_recorded_chunk: Optional[Tuple[int, int, int]] = None

    with tempfile.TemporaryDirectory(prefix="islwe-walk-localappdata-") as tmp_la:
        env = os.environ.copy()
        env["LOCALAPPDATA"] = tmp_la
        env["APPDATA"] = tmp_la
        env["ISLWE_VK_VALIDATION"] = "0"
        env["ISLWE_NO_MESSAGEBOX"] = "1"
        env["ISLWE_STARTUP_LOG"] = str(startup_log)

        with open(stdout_log, "wb") as fout, open(stderr_log, "wb") as ferr:
            proc = subprocess.Popen(
                [
                    str(exe),
                    "--seed",
                    str(args.seed),
                    "--width",
                    str(args.width),
                    "--height",
                    str(args.height),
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
            hwnd = 0
            try:
                deadline = time.monotonic() + 60.0
                ready = False
                while time.monotonic() < deadline:
                    if startup_log.is_file():
                        txt = startup_log.read_text(encoding="utf-8", errors="replace")
                        if "phase=first_frame status=ok" in txt:
                            ready = True
                            break
                    if proc.poll() is not None:
                        break
                    time.sleep(0.1)
                if not ready:
                    raise RuntimeError(f"islwe_game did not reach first_frame (rc={proc.poll()})")

                hwnd = _find_window_for_pid(proc.pid)
                if not hwnd and sys.platform == "win32":
                    raise RuntimeError(f"Could not find visible HWND for islwe_game pid={proc.pid}")

                sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
                sock.settimeout(10.0)
                buf = bytearray()

                def send_qa(cmd: Dict[str, object]) -> Dict[str, object]:
                    assert sock is not None
                    sock.sendall((json.dumps(cmd) + "\n").encode("utf-8"))
                    while b"\n" not in buf:
                        data = sock.recv(8192)
                        if not data:
                            raise RuntimeError("Loopback socket closed unexpectedly")
                        buf.extend(data)
                    nl = buf.index(b"\n")
                    line = bytes(buf[:nl]).decode("utf-8", errors="replace")
                    del buf[: nl + 1]
                    rep = json.loads(line)
                    if not isinstance(rep, dict) or not rep.get("ok"):
                        raise RuntimeError(f"Bad QA reply: {rep!r}")
                    return rep

                def record_chunk(rep: Dict[str, object], elapsed_s: float) -> None:
                    nonlocal last_recorded_chunk
                    c = _chunk_from_status(rep)
                    if c not in visited_set:
                        visited_set.add(c)
                        visited_chunks.append([c[0], c[1], c[2]])
                    if c != last_recorded_chunk:
                        last_recorded_chunk = c
                        chunk_timeline.append([round(elapsed_s, 2), c[0], c[1], c[2]])

                st_init = send_qa({"op": "status"})
                start_pos = _pos_dict(st_init)
                end_pos = dict(start_pos)
                record_chunk(st_init, 0.0)
                st_last = st_init
                st_check = st_init
                t_start = time.monotonic()
                last_check_t = t_start
                last_retarget_t = t_start
                prev_chunk = _chunk_from_status(st_init)
                prev_border_dist_mm = _border_dist_mm(st_init)
                cardinal_yaws = (0, 4712, 1571, 3142)  # N (-Z), W (-X), E (+X), S (+Z)
                cardinal_idx = 0
                stall_streak = 0

                _post_w_key(hwnd, True)

                while True:
                    elapsed_s = time.monotonic() - t_start
                    if elapsed_s >= float(args.duration_s):
                        break
                    time.sleep(0.5)
                    if proc.poll() is not None:
                        raise RuntimeError(f"islwe_game exited early with rc={proc.returncode}")
                    # Re-post WM_KEYDOWN so focus shifts cannot drop held movement key
                    _post_w_key(hwnd, True)
                    st_cur = send_qa({"op": "status"})
                    elapsed_s = time.monotonic() - t_start
                    total_distance_m += _compute_horiz_disp_m(st_last, st_cur)
                    st_last = st_cur
                    end_pos = _pos_dict(st_cur)
                    record_chunk(st_cur, elapsed_s)
                    cur_chunk = _chunk_from_status(st_cur)
                    cur_border_dist_mm = _border_dist_mm(st_cur)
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
                            target_yaw = _yaw_toward_center_mrad(st_cur)
                        else:
                            # Pick next cardinal heading, avoiding immediate 180-deg reversal on first attempt
                            cardinal_idx = (cardinal_idx + 1) % len(cardinal_yaws)
                            target_yaw = cardinal_yaws[cardinal_idx]
                            if abs(_wrap_mrad(target_yaw - cur_yaw)) > 2600:
                                cardinal_idx = (cardinal_idx + 1) % len(cardinal_yaws)
                                target_yaw = cardinal_yaws[cardinal_idx]
                        dyaw = _wrap_mrad(target_yaw - cur_yaw)
                        if abs(dyaw) > 50:
                            total_steers += 1
                            send_qa({"op": "look", "dyaw_mrad": dyaw})
                        last_retarget_t = now
                        prev_border_dist_mm = cur_border_dist_mm
                        stall_streak = 0
                        st_check = st_cur
                        last_check_t = now
                    elif now - last_check_t >= 0.5:
                        disp_m = _compute_horiz_disp_m(st_check, st_cur)
                        if disp_m < 0.45:
                            stall_streak += 1
                            total_steers += 1
                            turn = 1047 if stall_streak == 1 else (1571 if stall_streak == 2 else 2356)
                            send_qa({"op": "look", "dyaw_mrad": turn})
                        else:
                            stall_streak = 0
                        st_check = st_cur
                        last_check_t = now
            finally:
                if hwnd:
                    _post_w_key(hwnd, False)
                if sock is not None:
                    try:
                        sock.close()
                    except OSError:
                        pass
                if proc.poll() is None:
                    if not hwnd:
                        hwnd = _find_window_for_pid(proc.pid)
                    if hwnd and sys.platform == "win32":
                        ctypes.windll.user32.PostMessageW(wt.HWND(hwnd), WM_CLOSE, 0, 0)
                    try:
                        proc.wait(timeout=15.0)
                    except subprocess.TimeoutExpired:
                        proc.terminate()
                        proc.wait(timeout=10.0)

    log_errs = vpl.check_startup_log(
        startup_log,
        list(vpl.DEFAULT_REQUIRED_PHASES),
        "win32",
        0,
        1,
        None,
        None,
        require_validation_layer=False,
    )
    events = vpl.parse_startup_log(startup_log)
    sw_kv = next((e["kv"] for e in events if e["phase"] == "swapchain" and e["status"] == "ok"), {})
    qt_kv = next((e["kv"] for e in events if e["phase"] == "quality_tier" and e["status"] == "ok"), {})
    ex_kv = next((e["kv"] for e in reversed(events) if e["phase"] == "exit"), {})
    assert isinstance(sw_kv, dict) and isinstance(qt_kv, dict) and isinstance(ex_kv, dict)

    report = {
        "exe": str(exe),
        "duration_s": float(args.duration_s),
        "seed": str(args.seed),
        "tier": str(qt_kv.get("tier", "")),
        "scene_width": int(qt_kv.get("scene_width", 0)),
        "scene_height": int(qt_kv.get("scene_height", 0)),
        "display_width": int(qt_kv.get("display_width", 0)),
        "display_height": int(qt_kv.get("display_height", 0)),
        "present_mode": str(sw_kv.get("present_mode", "")),
        "display_refresh_hz": int(sw_kv.get("display_refresh_hz", 0)),
        "vsync": int(sw_kv.get("vsync", 0)),
        "total_distance_m": round(total_distance_m, 3),
        "start_pos": start_pos,
        "end_pos": end_pos,
        "distinct_chunks_visited": len(visited_chunks),
        "chunk_border_crossings": int(ex_kv.get("chunk_border_crossings", 0)),
        "timeline_crossings": max(0, len(chunk_timeline) - 1),
        "chunks_visited": visited_chunks,
        "chunk_timeline": chunk_timeline,
        "total_steers": total_steers,
        "exit_code": int(ex_kv.get("exit_code", proc.returncode if proc.returncode is not None else -1)),
        "frames_rendered": int(ex_kv.get("frames_rendered", 0)),
        "frame_time_p50_ms": float(ex_kv.get("frame_time_p50_ms", 0.0)),
        "frame_time_p99_ms": float(ex_kv.get("frame_time_p99_ms", 0.0)),
        "frame_time_max_ms": float(ex_kv.get("frame_time_max_ms", 0.0)),
        "frames_over_100ms": int(ex_kv.get("frames_over_100ms", -1)),
        "chunk_cross_max_ms": float(ex_kv.get("chunk_cross_max_ms", 0.0)),
        "worst_frame_index": int(ex_kv.get("worst_frame_index", 0)),
        "worst_frame_pass": str(ex_kv.get("worst_frame_pass", "")),
        "slowest_pass": str(ex_kv.get("slowest_pass", "")),
        "exit_kv": ex_kv,
        "startup_log_errors": log_errs,
    }
    report["acceptance_errors"] = (
        evaluate_walk_report(
            report,
            min_crossings=args.min_crossings,
            max_frame_ms=args.max_frame_ms,
        )
        + log_errs
    )
    report["ok"] = len(report["acceptance_errors"]) == 0
    (out_dir / "walk_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="Scripted 60s walk perf check on unpacked Windows package.")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--exe", default="")
    parser.add_argument("--workdir", default="")
    parser.add_argument("--out-dir", default="")
    parser.add_argument("--seed", default="42")
    parser.add_argument("--width", type=int, default=1440)
    parser.add_argument("--height", type=int, default=900)
    parser.add_argument("--duration-s", type=float, default=60.0)
    parser.add_argument("--min-crossings", type=int, default=5)
    parser.add_argument("--max-frame-ms", type=float, default=100.0)
    args = parser.parse_args()
    if args.self_test:
        return run_self_test()
    if not args.exe or not args.out_dir:
        parser.error("--exe and --out-dir are required unless --self-test is passed")
    return run_walk(args)


if __name__ == "__main__":
    sys.exit(main())
