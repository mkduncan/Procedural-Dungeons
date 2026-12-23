#!/usr/bin/env python3
"""Verify the packaged islwe_game guided first session using ONLY the keys named by the hints.

Session 1 (clean isolated user data dir):
  - Confirms initial guide_active == True and guide_step == "lamp".
  - Reads guide_hint_text, extracts the single [KEY] token, sends {"op": "press_key", "key": key}.
  - Never hardcodes L, H, K, or X.
  - Verifies lamp, hammer, breadcrumb, and beacon all complete cleanly, exit_code == 0,
    and settings.json persists "first_session_guide_done": true.

Session 2 (restart with the same user data dir):
  - Confirms guide_active == False and guide_complete == True, exit_code == 0.
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import re
import signal
import socket
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional

SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import verify_packaged_launch as vpl  # noqa: E402

HINT_KEY_RE = re.compile(r"\[([A-Za-z0-9]+)\]")


def resolve_package_game_exe(package_dir: pathlib.Path) -> pathlib.Path:
    """Resolve bin/islwe_game(.exe) to an absolute path so relative --package-dir works with subprocess cwd."""
    bin_dir = (package_dir / "bin").resolve()
    exe_name = "islwe_game.exe" if sys.platform == "win32" else "islwe_game"
    return bin_dir / exe_name


def extract_hint_keys(hint_text: str) -> List[str]:
    """Return every bracketed [KEY] token named verbatim in a guide hint string."""
    return HINT_KEY_RE.findall(hint_text or "")


def evaluate_guided_session_report(report: Dict[str, object]) -> List[str]:
    """Validate Session 1 completion, hint-only key provenance, persistence, and Session 2 suppression."""
    errors: List[str] = []

    if int(report.get("session1_exit_code", -1)) != 0:
        errors.append(f"expected session1_exit_code=0, got {report.get('session1_exit_code')!r}")
    if int(report.get("session2_exit_code", -1)) != 0:
        errors.append(f"expected session2_exit_code=0, got {report.get('session2_exit_code')!r}")

    if report.get("initial_guide_active") is not True:
        errors.append(f"expected initial_guide_active=True, got {report.get('initial_guide_active')!r}")
    if report.get("initial_guide_step") != "lamp":
        errors.append(f"expected initial_guide_step='lamp', got {report.get('initial_guide_step')!r}")

    for field in ("guide_lamp_done", "guide_hammer_done", "guide_beacon_done", "guide_complete", "beacon_active"):
        if report.get(field) is not True:
            errors.append(f"expected {field}=True, got {report.get(field)!r}")

    steps = report.get("pressed_steps", [])
    if not isinstance(steps, list) or not steps:
        errors.append("pressed_steps must be a non-empty list")
    else:
        for idx, item in enumerate(steps):
            if not isinstance(item, dict):
                errors.append(f"pressed_steps[{idx}] is not a dict")
                continue
            hint = str(item.get("hint", ""))
            key = str(item.get("key", ""))
            allowed = extract_hint_keys(hint)
            if not key or key not in allowed:
                errors.append(f"pressed_steps[{idx}] used key={key!r} not in hint keys {allowed!r} (hint={hint!r})")

    if report.get("settings_guide_done_persisted") is not True:
        errors.append(
            f"expected settings_guide_done_persisted=True, got {report.get('settings_guide_done_persisted')!r}"
        )

    if report.get("restart_guide_active") is not False:
        errors.append(f"expected restart_guide_active=False, got {report.get('restart_guide_active')!r}")
    if report.get("restart_guide_complete") is not True:
        errors.append(f"expected restart_guide_complete=True, got {report.get('restart_guide_complete')!r}")

    for log_key in ("session1_log_errors", "session2_log_errors"):
        log_errs = report.get(log_key, [])
        if log_errs:
            errors.append(f"{log_key}={log_errs!r}")

    return errors


def _make_passing_report() -> Dict[str, object]:
    return {
        "session1_exit_code": 0,
        "session2_exit_code": 0,
        "initial_guide_active": True,
        "initial_guide_step": "lamp",
        "guide_lamp_done": True,
        "guide_hammer_done": True,
        "guide_beacon_done": True,
        "guide_complete": True,
        "beacon_active": True,
        "pressed_steps": [
            {"step": "lamp", "hint": "Press [L] to toggle your Davy safety lamp", "key": "L"},
            {"step": "hammer", "hint": "Press [H] to strike rock with your survey hammer", "key": "H"},
            {"step": "beacon", "hint": "Press [K] to drop a breadcrumb waystone", "key": "K"},
            {"step": "beacon", "hint": "Press [X] to ignite your return beacon", "key": "X"},
        ],
        "settings_guide_done_persisted": True,
        "restart_guide_active": False,
        "restart_guide_complete": True,
        "session1_log_errors": [],
        "session2_log_errors": [],
    }


def run_self_test() -> int:
    ok_rep = _make_passing_report()
    assert evaluate_guided_session_report(ok_rep) == [], evaluate_guided_session_report(ok_rep)

    # 1. Wrong initial step
    r1 = dict(ok_rep)
    r1["initial_guide_step"] = "hammer"
    assert any("initial_guide_step" in e for e in evaluate_guided_session_report(r1))

    # 2. Lamp incomplete
    r2 = dict(ok_rep)
    r2["guide_lamp_done"] = False
    assert any("guide_lamp_done" in e for e in evaluate_guided_session_report(r2))

    # 3. Hammer incomplete
    r3 = dict(ok_rep)
    r3["guide_hammer_done"] = False
    assert any("guide_hammer_done" in e for e in evaluate_guided_session_report(r3))

    # 4. Beacon incomplete
    r4 = dict(ok_rep)
    r4["guide_beacon_done"] = False
    assert any("guide_beacon_done" in e for e in evaluate_guided_session_report(r4))

    # 5. Non-hint key pressed
    r5 = dict(ok_rep)
    r5["pressed_steps"] = [
        {"step": "lamp", "hint": "Press [L] to toggle your Davy safety lamp", "key": "Q"},
    ]
    assert any("not in hint keys" in e for e in evaluate_guided_session_report(r5))

    # 6. Guide still active on restart
    r6 = dict(ok_rep)
    r6["restart_guide_active"] = True
    assert any("restart_guide_active" in e for e in evaluate_guided_session_report(r6))

    # 7. Relative --package-dir resolves cleanly
    rel_exe = resolve_package_game_exe(pathlib.Path("relative_pkg_dir"))
    assert rel_exe.is_absolute(), f"expected absolute path, got {rel_exe}"
    expected_name = "islwe_game.exe" if sys.platform == "win32" else "islwe_game"
    assert rel_exe.name == expected_name and rel_exe.parent.name == "bin", rel_exe

    print("OK: verify_packaged_guided_session.py --self-test passed (1 positive, 6 negative, 1 relative-path checks).")
    return 0


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _close_proc(proc: subprocess.Popen[bytes]) -> None:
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


def _launch_and_connect(
    exe: pathlib.Path,
    env: Dict[str, str],
    startup_log: pathlib.Path,
    stdout_path: pathlib.Path,
    stderr_path: pathlib.Path,
    seed: str,
    port: int,
):
    fout = open(stdout_path, "wb")
    ferr = open(stderr_path, "wb")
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
        cwd=str(exe.parent),
        env=env,
        stdout=fout,
        stderr=ferr,
    )
    deadline = time.monotonic() + 90.0
    saw_first = False
    while time.monotonic() < deadline:
        if startup_log.is_file() and "phase=first_frame status=ok" in startup_log.read_text(
            encoding="utf-8", errors="replace"
        ):
            saw_first = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.1)
    if not saw_first:
        _close_proc(proc)
        fout.close()
        ferr.close()
        raise RuntimeError(f"islwe_game did not reach first_frame within 90s (rc={proc.poll()})")

    sock = socket.create_connection(("127.0.0.1", port), timeout=10.0)
    sock.settimeout(10.0)
    buf = bytearray()

    def send_qa(cmd: Dict[str, object]) -> Dict[str, object]:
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

    def wait_frames(delta: int = 3, timeout_s: float = 30.0) -> Dict[str, object]:
        cur = send_qa({"op": "status"})
        goal = int(cur["frame"]) + delta
        t_end = time.monotonic() + timeout_s
        while int(cur["frame"]) < goal:
            if time.monotonic() > t_end:
                raise RuntimeError(f"Timed out waiting for frame {goal} (at {cur['frame']})")
            time.sleep(0.03)
            cur = send_qa({"op": "status"})
        return cur

    return proc, sock, fout, ferr, send_qa, wait_frames


def _find_settings_json(iso_home: pathlib.Path) -> Optional[pathlib.Path]:
    candidates = [
        iso_home / "AppData" / "Local" / "ProceduralDungeons" / "settings.json",
        iso_home / ".local" / "share" / "procedural-dungeons" / "settings.json",
    ]
    for p in candidates:
        if p.is_file():
            return p
    return None


def _run_live(package_dir: pathlib.Path, seed: str, out_json: Optional[pathlib.Path]) -> int:
    exe = resolve_package_game_exe(package_dir)
    if not exe.is_file():
        print(f"FAIL: executable not found: {exe}", file=sys.stderr)
        return 1

    with tempfile.TemporaryDirectory(prefix="islwe-guide-") as tmp:
        tmp_path = pathlib.Path(tmp)
        iso_home = tmp_path / "home"
        iso_home.mkdir(parents=True, exist_ok=True)
        env = os.environ.copy()
        env["HOME"] = str(iso_home)
        env["LOCALAPPDATA"] = str(iso_home / "AppData" / "Local")
        env["APPDATA"] = str(iso_home / "AppData" / "Roaming")
        env["XDG_DATA_HOME"] = str(iso_home / ".local" / "share")
        env["XDG_CONFIG_HOME"] = str(iso_home / ".config")
        env["ISLWE_NO_MESSAGEBOX"] = "1"

        # Session 1: fresh new game -> drive strictly using [KEY] tokens from guide_hint_text
        log1 = tmp_path / "startup_s1.log"
        env["ISLWE_STARTUP_LOG"] = str(log1)
        pressed_steps: List[Dict[str, str]] = []
        proc1, sock1, fo1, fe1, send1, wait1 = _launch_and_connect(
            exe, env, log1, tmp_path / "s1_out.log", tmp_path / "s1_err.log", seed, _pick_free_port()
        )
        try:
            st0 = wait1(3)
            initial_guide_active = bool(st0.get("guide_active", False))
            initial_guide_step = str(st0.get("guide_step", ""))
            send1({"op": "screenshot", "path": str(tmp_path / "guide_active.bmp")})
            st_cur = wait1(2)
            for _ in range(8):
                if bool(st_cur.get("guide_complete", False)):
                    break
                hint = str(st_cur.get("guide_hint_text", ""))
                keys = extract_hint_keys(hint)
                if len(keys) != 1:
                    raise RuntimeError(f"Expected exactly 1 [KEY] token in hint {hint!r}, got {keys!r}")
                key = keys[0]
                pressed_steps.append({"step": str(st_cur.get("guide_step", "")), "hint": hint, "key": key})
                send1({"op": "press_key", "key": key})
                st_cur = wait1(3)
            send1({"op": "screenshot", "path": str(tmp_path / "guide_done.bmp")})
            st_end = wait1(2)
        finally:
            sock1.close()
            _close_proc(proc1)
            fo1.close()
            fe1.close()

        settings_path = _find_settings_json(iso_home)
        settings_guide_done_persisted = False
        if settings_path is not None:
            sdata = json.loads(settings_path.read_text(encoding="utf-8"))
            settings_guide_done_persisted = sdata.get("first_session_guide_done") is True

        s1_log_errs = vpl.check_startup_log(
            log1,
            required_phases=list(vpl.DEFAULT_REQUIRED_PHASES),
            expect_backend="win32" if sys.platform == "win32" else "xcb",
            expect_exit_code=0,
            min_frames=5,
            exact_frames=None,
            max_window_ms=None,
        )
        s1_exit_entries = [e for e in vpl.parse_startup_log(log1) if e.get("phase") == "exit"]
        s1_exit_kv = s1_exit_entries[-1].get("kv", {}) if s1_exit_entries else {}

        # Session 2: restart with SAME user data dir -> guide must stay suppressed
        log2 = tmp_path / "startup_s2.log"
        env["ISLWE_STARTUP_LOG"] = str(log2)
        proc2, sock2, fo2, fe2, _send2, wait2 = _launch_and_connect(
            exe, env, log2, tmp_path / "s2_out.log", tmp_path / "s2_err.log", seed, _pick_free_port()
        )
        try:
            st_r = wait2(3)
            restart_guide_active = bool(st_r.get("guide_active", True))
            restart_guide_complete = bool(st_r.get("guide_complete", False))
        finally:
            sock2.close()
            _close_proc(proc2)
            fo2.close()
            fe2.close()

        s2_log_errs = vpl.check_startup_log(
            log2,
            required_phases=list(vpl.DEFAULT_REQUIRED_PHASES),
            expect_backend="win32" if sys.platform == "win32" else "xcb",
            expect_exit_code=0,
            min_frames=3,
            exact_frames=None,
            max_window_ms=None,
        )
        s2_exit_entries = [e for e in vpl.parse_startup_log(log2) if e.get("phase") == "exit"]
        s2_exit_kv = s2_exit_entries[-1].get("kv", {}) if s2_exit_entries else {}

        report: Dict[str, object] = {
            "session1_exit_code": int(s1_exit_kv.get("exit_code", proc1.returncode if proc1.returncode is not None else -1)),
            "session2_exit_code": int(s2_exit_kv.get("exit_code", proc2.returncode if proc2.returncode is not None else -1)),
            "initial_guide_active": initial_guide_active,
            "initial_guide_step": initial_guide_step,
            "guide_lamp_done": bool(st_end.get("guide_lamp_done", False)),
            "guide_hammer_done": bool(st_end.get("guide_hammer_done", False)),
            "guide_beacon_done": bool(st_end.get("guide_beacon_done", False)),
            "guide_complete": bool(st_end.get("guide_complete", False)),
            "beacon_active": bool(st_end.get("beacon_active", False)),
            "pressed_steps": pressed_steps,
            "settings_guide_done_persisted": settings_guide_done_persisted,
            "restart_guide_active": restart_guide_active,
            "restart_guide_complete": restart_guide_complete,
            "session1_log_errors": s1_log_errs,
            "session2_log_errors": s2_log_errs,
        }

    errors = evaluate_guided_session_report(report)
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
    print(f"OK: packaged guided first session completed in {len(pressed_steps)} hint-only key presses.")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify packaged islwe_game guided first session.")
    ap.add_argument("--self-test", action="store_true", help="Run offline evaluator and relative-path self-tests.")
    ap.add_argument("--package-dir", type=pathlib.Path, help="Unpacked release package directory containing bin/.")
    ap.add_argument("--seed", type=str, default="42", help="World seed (default: 42).")
    ap.add_argument("--out-json", type=pathlib.Path, help="Optional output JSON report path.")
    args = ap.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if args.package_dir is None:
        ap.error("--package-dir is required unless --self-test is given")
    return _run_live(args.package_dir, args.seed, args.out_json)


if __name__ == "__main__":
    raise SystemExit(main())
