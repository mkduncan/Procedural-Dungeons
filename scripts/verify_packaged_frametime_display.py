#!/usr/bin/env python3
"""Verify the packaged islwe_game on-screen frame-time display over >= 600 frames."""

from __future__ import annotations

import argparse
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

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_launch as vpl  # noqa: E402

P50_TEXT_RE = re.compile(r"\bP50\s+([0-9]+(?:\.[0-9]+)?)\s*ms\b")


def resolve_package_game_exe(package_dir: pathlib.Path) -> pathlib.Path:
    """Resolve bin/islwe_game(.exe) to an absolute path so relative --package-dir works with subprocess cwd."""
    bin_dir = (package_dir / "bin").resolve()
    exe_name = "islwe_game.exe" if sys.platform == "win32" else "islwe_game"
    return bin_dir / exe_name


def parse_displayed_p50_ms(line1: str) -> Optional[float]:
    """Extract the displayed P50 millisecond value from the overlay's primary HUD line."""
    m = P50_TEXT_RE.search(line1 or "")
    if not m:
        return None
    val = float(m.group(1))
    return val if math.isfinite(val) else None


def evaluate_frametime_display_report(
    report: Dict[str, object],
    max_rel_err: float = 0.05,
    min_frames: int = 600,
) -> List[str]:
    """Validate toggle behavior, BMP pixel diff, frame count, clean exit, and <=5% P50 agreement."""
    errors: List[str] = []

    if int(report.get("exit_code", -1)) != 0:
        errors.append(f"expected exit_code=0, got {report.get('exit_code')!r}")

    frames = int(report.get("frames_rendered", 0))
    if frames < min_frames:
        errors.append(f"frames_rendered={frames} < {min_frames}")

    if report.get("overlay_visible_when_on") is not True:
        errors.append(f"expected overlay_visible_when_on=True, got {report.get('overlay_visible_when_on')!r}")

    if report.get("overlay_visible_when_off") is not False:
        errors.append(f"expected overlay_visible_when_off=False, got {report.get('overlay_visible_when_off')!r}")

    changed_px = int(report.get("overlay_region_changed_pixels", 0))
    if changed_px < 50:
        errors.append(f"overlay_region_changed_pixels={changed_px} < 50")

    exit_p50 = float(report.get("exit_log_p50_ms", 0.0))
    overlay_p50 = float(report.get("overlay_p50_ms", 0.0))
    if not (math.isfinite(exit_p50) and exit_p50 > 0.0):
        errors.append(f"invalid exit_log_p50_ms={exit_p50!r}")
    if not (math.isfinite(overlay_p50) and overlay_p50 > 0.0):
        errors.append(f"invalid overlay_p50_ms={overlay_p50!r}")

    overlay_text = str(report.get("overlay_text", ""))
    parsed_text_p50 = parse_displayed_p50_ms(overlay_text)
    if parsed_text_p50 is None or parsed_text_p50 <= 0.0:
        errors.append(f"could not parse positive P50 ms from overlay_text={overlay_text!r}")
    elif math.isfinite(overlay_p50) and overlay_p50 > 0.0:
        if abs(parsed_text_p50 - overlay_p50) > 0.15:
            errors.append(
                f"displayed text P50 ({parsed_text_p50:.2f} ms) differs from overlay_p50_ms ({overlay_p50:.3f} ms) by > 0.15 ms"
            )

    if math.isfinite(exit_p50) and exit_p50 > 0.0 and math.isfinite(overlay_p50) and overlay_p50 > 0.0:
        rel_err = abs(overlay_p50 - exit_p50) / exit_p50
        if rel_err > max_rel_err:
            errors.append(
                f"overlay_p50_ms ({overlay_p50:.3f} ms) vs exit_log_p50_ms ({exit_p50:.3f} ms) "
                f"relative error {rel_err * 100.0:.2f}% > {max_rel_err * 100.0:.2f}%"
            )

    if math.isfinite(exit_p50) and exit_p50 > 0.0 and parsed_text_p50 is not None and parsed_text_p50 > 0.0:
        text_rel_err = abs(parsed_text_p50 - exit_p50) / exit_p50
        if text_rel_err > max_rel_err:
            errors.append(
                f"displayed text P50 ({parsed_text_p50:.2f} ms) vs exit_log_p50_ms ({exit_p50:.3f} ms) "
                f"relative error {text_rel_err * 100.0:.2f}% > {max_rel_err * 100.0:.2f}%"
            )

    log_errs = report.get("startup_log_errors", [])
    if log_errs:
        errors.append(f"startup_log_errors={log_errs!r}")

    return errors


def _read_bmp_rgb(path: pathlib.Path) -> Tuple[int, int, bytes]:
    data = path.read_bytes()
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError(f"not a valid BMP file: {path}")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    width, raw_h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    if width <= 0 or raw_h == 0 or bpp not in (24, 32):
        raise ValueError(f"unsupported BMP format {width}x{raw_h} {bpp}bpp: {path}")
    height = abs(raw_h)
    top_down = raw_h < 0
    bytes_per_px = bpp // 8
    row_stride = ((width * bytes_per_px + 3) // 4) * 4
    out = bytearray(width * height * 3)
    for y in range(height):
        src_y = y if top_down else (height - 1 - y)
        row_start = pixel_offset + src_y * row_stride
        dst_start = y * width * 3
        for x in range(width):
            si = row_start + x * bytes_per_px
            di = dst_start + x * 3
            if si + 3 <= len(data):
                out[di] = data[si + 2]
                out[di + 1] = data[si + 1]
                out[di + 2] = data[si]
    return width, height, bytes(out)


def _count_changed_pixels(off_bmp: pathlib.Path, on_bmp: pathlib.Path, threshold: int = 8) -> int:
    w0, h0, rgb0 = _read_bmp_rgb(off_bmp)
    w1, h1, rgb1 = _read_bmp_rgb(on_bmp)
    if (w0, h0) != (w1, h1):
        raise ValueError(f"BMP dimensions differ: {(w0, h0)} vs {(w1, h1)}")
    # Inspect strictly the right-side overlay band below the radar (avoiding camera/HUD noise elsewhere).
    x_start = max(w0 // 2, w0 - 380)
    y_start = h0 // 6
    y_end = min(h0, h0 // 2)
    changed = 0
    for y in range(y_start, y_end):
        row = y * w0 * 3
        for x in range(x_start, w0):
            i = row + x * 3
            dr = abs(rgb0[i] - rgb1[i])
            dg = abs(rgb0[i + 1] - rgb1[i + 1])
            db = abs(rgb0[i + 2] - rgb1[i + 2])
            if dr + dg + db >= threshold:
                changed += 1
    return changed


def _make_passing_report() -> Dict[str, object]:
    return {
        "exit_code": 0,
        "frames_rendered": 605,
        "overlay_visible_when_on": True,
        "overlay_visible_when_off": False,
        "overlay_region_changed_pixels": 4200,
        "exit_log_p50_ms": 20.820,
        "overlay_p50_ms": 20.810,
        "overlay_p99_ms": 22.100,
        "overlay_text": "FRAME 20.80ms | P50 20.81ms | P99 22.10ms | 48.1 FPS",
        "startup_log_errors": [],
    }


def run_self_test() -> int:
    ok_rep = _make_passing_report()
    errs = evaluate_frametime_display_report(ok_rep)
    assert errs == [], errs

    # 1. Relative error > 5%
    bad_err = dict(ok_rep)
    bad_err["overlay_p50_ms"] = 22.500
    bad_err["overlay_text"] = "FRAME 22.50ms | P50 22.50ms | P99 24.00ms | 44.4 FPS"
    assert any("relative error" in e for e in evaluate_frametime_display_report(bad_err))

    # 2. Overlay not visible when toggled ON
    bad_on = dict(ok_rep)
    bad_on["overlay_visible_when_on"] = False
    assert any("overlay_visible_when_on" in e for e in evaluate_frametime_display_report(bad_on))

    # 3. Overlay still visible when toggled OFF
    bad_off = dict(ok_rep)
    bad_off["overlay_visible_when_off"] = True
    assert any("overlay_visible_when_off" in e for e in evaluate_frametime_display_report(bad_off))

    # 4. Fewer than 600 frames rendered
    bad_frames = dict(ok_rep)
    bad_frames["frames_rendered"] = 599
    assert any("frames_rendered" in e for e in evaluate_frametime_display_report(bad_frames))

    # 5. No pixels changed between OFF and ON screenshots
    bad_px = dict(ok_rep)
    bad_px["overlay_region_changed_pixels"] = 0
    assert any("overlay_region_changed_pixels" in e for e in evaluate_frametime_display_report(bad_px))

    # 6. Non-zero exit code & missing exit P50
    bad_exit = dict(ok_rep)
    bad_exit["exit_code"] = 1
    bad_exit["exit_log_p50_ms"] = 0.0
    errs6 = evaluate_frametime_display_report(bad_exit)
    assert len(errs6) >= 2, errs6

    # 7. Relative --package-dir resolves to an absolute executable path
    rel_exe = resolve_package_game_exe(pathlib.Path("relative_pkg_dir"))
    assert rel_exe.is_absolute(), f"expected absolute path, got {rel_exe}"
    expected_name = "islwe_game.exe" if sys.platform == "win32" else "islwe_game"
    assert rel_exe.name == expected_name and rel_exe.parent.name == "bin", rel_exe

    print("OK: verify_packaged_frametime_display.py --self-test passed (1 positive, 6 negative, 1 relative-path checks).")
    return 0


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _run_live(package_dir: pathlib.Path, target_frames: int, seed: str, out_json: Optional[pathlib.Path]) -> int:
    exe = resolve_package_game_exe(package_dir)
    if not exe.is_file():
        print(f"FAIL: executable not found: {exe}", file=sys.stderr)
        return 1
    workdir = exe.parent
    port = _pick_free_port()

    with tempfile.TemporaryDirectory(prefix="islwe-ftd-") as tmp:
        tmp_path = pathlib.Path(tmp)
        startup_log = tmp_path / "startup.log"
        stdout_path = tmp_path / "stdout.log"
        stderr_path = tmp_path / "stderr.log"
        off_bmp = tmp_path / "overlay_off.bmp"
        on_bmp = tmp_path / "overlay_on.bmp"
        iso_home = tmp_path / "home"
        iso_home.mkdir(parents=True, exist_ok=True)

        env = os.environ.copy()
        env["HOME"] = str(iso_home)
        env["LOCALAPPDATA"] = str(iso_home / "AppData" / "Local")
        env["APPDATA"] = str(iso_home / "AppData" / "Roaming")
        env["XDG_DATA_HOME"] = str(iso_home / ".local" / "share")
        env["XDG_CONFIG_HOME"] = str(iso_home / ".config")
        env["ISLWE_NO_MESSAGEBOX"] = "1"
        env["ISLWE_STARTUP_LOG"] = str(startup_log)

        overlay_visible_when_off = True
        overlay_visible_when_on = False
        overlay_p50_ms = 0.0
        overlay_p99_ms = 0.0
        overlay_text = ""

        with open(stdout_path, "wb") as fout, open(stderr_path, "wb") as ferr:
            proc = subprocess.Popen(
                [
                    str(exe),
                    "--seed",
                    seed,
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
            try:
                deadline = time.monotonic() + 90.0
                saw_first_frame = False
                while time.monotonic() < deadline:
                    if startup_log.is_file() and "phase=first_frame status=ok" in startup_log.read_text(
                        encoding="utf-8", errors="replace"
                    ):
                        saw_first_frame = True
                        break
                    if proc.poll() is not None:
                        break
                    time.sleep(0.1)
                if not saw_first_frame:
                    raise RuntimeError(f"islwe_game did not reach first_frame within 90s (rc={proc.poll()})")

                sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
                sock.settimeout(10.0)
                buf = bytearray()

                def send_qa(cmd: Dict[str, object]) -> Dict[str, object]:
                    assert sock is not None
                    sock.sendall((json.dumps(cmd) + "\n").encode("utf-8"))
                    while b"\n" not in buf:
                        chunk = sock.recv(8192)
                        if not chunk:
                            raise RuntimeError("Loopback QA socket closed unexpectedly")
                        buf.extend(chunk)
                    nl = buf.index(b"\n")
                    line = bytes(buf[:nl]).decode("utf-8", errors="replace")
                    del buf[: nl + 1]
                    rep = json.loads(line)
                    if not isinstance(rep, dict) or not rep.get("ok"):
                        raise RuntimeError(f"Bad QA reply to {cmd!r}: {rep!r}")
                    return rep

                def wait_frames(delta: int = 2, timeout_s: float = 30.0) -> Dict[str, object]:
                    cur = send_qa({"op": "status"})
                    goal = int(cur["frame"]) + delta
                    t_end = time.monotonic() + timeout_s
                    while int(cur["frame"]) < goal:
                        if time.monotonic() > t_end:
                            raise RuntimeError(f"Timed out waiting for frame {goal} (at {cur['frame']})")
                        time.sleep(0.03)
                        cur = send_qa({"op": "status"})
                    return cur

                st_off = wait_frames(3)
                off_initially = bool(st_off.get("frametime_overlay_visible", True))

                st_tog_on = send_qa({"op": "toggle_frametime"})
                overlay_visible_when_on = bool(st_tog_on.get("frametime_overlay_visible", False))

                t_end = time.monotonic() + 180.0
                sign = 1
                cur_st = send_qa({"op": "status"})
                while int(cur_st["frame"]) < target_frames:
                    if time.monotonic() > t_end:
                        raise RuntimeError(f"Timed out reaching frame {target_frames} (at {cur_st['frame']})")
                    if proc.poll() is not None:
                        raise RuntimeError(f"islwe_game exited early at frame {cur_st['frame']} rc={proc.poll()}")
                    cur_st = send_qa({"op": "look", "dyaw_mrad": 15 * sign, "dpitch_mrad": 0})
                    sign = -sign
                    time.sleep(0.03)

                # Stop moving camera, wait 2 frames, capture ON screenshot and read rolling overlay snapshot.
                wait_frames(2)
                send_qa({"op": "screenshot", "path": str(on_bmp)})
                st_final = wait_frames(2)
                t_bmp = time.monotonic() + 10.0
                while not on_bmp.is_file() and time.monotonic() < t_bmp:
                    time.sleep(0.03)

                overlay_p50_ms = float(st_final.get("frametime_p50_us", 0)) * 0.001
                overlay_p99_ms = float(st_final.get("frametime_p99_us", 0)) * 0.001
                overlay_text = str(st_final.get("frametime_overlay_text", ""))

                st_tog_off = send_qa({"op": "toggle_frametime"})
                overlay_visible_when_off = off_initially or bool(st_tog_off.get("frametime_overlay_visible", True))

                # Camera stays stationary while capturing OFF screenshot for clean overlay-band pixel diff.
                wait_frames(2)
                send_qa({"op": "screenshot", "path": str(off_bmp)})
                wait_frames(2)
                t_bmp = time.monotonic() + 10.0
                while not off_bmp.is_file() and time.monotonic() < t_bmp:
                    time.sleep(0.03)

                sock.close()
                sock = None

                if sys.platform == "win32":
                    import ctypes
                    from ctypes import wintypes

                    user32 = ctypes.WinDLL("user32", use_last_error=True)
                    WM_CLOSE = 0x0010
                    WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

                    def _close_cb(hwnd: int, _lp: int) -> bool:
                        pid = wintypes.DWORD(0)
                        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
                        if pid.value == proc.pid:
                            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
                        return True

                    user32.EnumWindows(WNDENUMPROC(_close_cb), 0)
                elif hasattr(signal, "SIGTERM"):
                    proc.send_signal(signal.SIGTERM)
                else:
                    proc.terminate()
                try:
                    proc.wait(timeout=20.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5.0)
            finally:
                if sock is not None:
                    try:
                        sock.close()
                    except OSError:
                        pass
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5.0)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=5.0)

        changed_px = _count_changed_pixels(off_bmp, on_bmp) if (off_bmp.is_file() and on_bmp.is_file()) else 0
        log_errs = vpl.check_startup_log(
            startup_log,
            required_phases=list(vpl.DEFAULT_REQUIRED_PHASES),
            expect_backend="win32" if sys.platform == "win32" else "xcb",
            expect_exit_code=0,
            min_frames=target_frames,
            exact_frames=None,
            max_window_ms=None,
        )
        entries = vpl.parse_startup_log(startup_log)
        exit_entries = [e for e in entries if e.get("phase") == "exit"]
        exit_kv = exit_entries[-1].get("kv", {}) if exit_entries else {}
        if not isinstance(exit_kv, dict):
            exit_kv = {}

        report: Dict[str, object] = {
            "exit_code": int(exit_kv.get("exit_code", proc.returncode if proc.returncode is not None else -1)),
            "frames_rendered": int(exit_kv.get("frames_rendered", 0)),
            "overlay_visible_when_on": overlay_visible_when_on,
            "overlay_visible_when_off": overlay_visible_when_off,
            "overlay_region_changed_pixels": changed_px,
            "exit_log_p50_ms": float(exit_kv.get("frame_time_p50_ms", 0.0)),
            "overlay_p50_ms": overlay_p50_ms,
            "overlay_p99_ms": overlay_p99_ms,
            "overlay_text": overlay_text,
            "startup_log_errors": log_errs,
        }

    errors = evaluate_frametime_display_report(report, min_frames=target_frames)
    report["ok"] = not errors
    report["errors"] = errors
    encoded = json.dumps(report, indent=2)
    if out_json is not None:
        out_json.parent.mkdir(parents=True, exist_ok=True)
        out_json.write_text(encoded + "\n", encoding="utf-8")
    print(encoded)
    if errors:
        for err in errors:
            print(f"FAIL: {err}", file=sys.stderr)
        return 1
    print(f"OK: packaged frame-time display verified over {report['frames_rendered']} frames.")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify packaged islwe_game on-screen frame-time display.")
    ap.add_argument("--self-test", action="store_true", help="Run offline evaluator and relative-path self-tests.")
    ap.add_argument("--package-dir", type=pathlib.Path, help="Unpacked release package directory containing bin/.")
    ap.add_argument("--frames", type=int, default=600, help="Minimum frame count to drive (default: 600).")
    ap.add_argument("--seed", type=str, default="42", help="World seed (default: 42).")
    ap.add_argument("--out-json", type=pathlib.Path, help="Optional output JSON report path.")
    args = ap.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if args.package_dir is None:
        ap.error("--package-dir is required unless --self-test is given")
    return _run_live(args.package_dir, args.frames, args.seed, args.out_json)


if __name__ == "__main__":
    raise SystemExit(main())
