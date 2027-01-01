#!/usr/bin/env python3
"""Experiment, never merged: the memory of a packaged game each minute. memory_30.py <package> <stand|walk> <minutes> <out>"""
import argparse, ctypes, pathlib, sys, tempfile, time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import verify_packaged_quit_save as qs
from verify_packaged_expeditions import Game


def memory_mb(pid: int) -> tuple:
    """(in the machine's memory, of its own)"""
    if sys.platform != "win32":
        s = {l.split(":")[0]: int(l.split()[1]) // 1024 for l in pathlib.Path(f"/proc/{pid}/status").read_text().splitlines() if "kB" in l}
        return s["VmRSS"], s["RssAnon"]

    class Counters(ctypes.Structure):
        _fields_ = [("cb", ctypes.c_ulong), ("faults", ctypes.c_ulong)] + [(n, ctypes.c_size_t) for n in
                    ("peak", "working_set", "qpp", "qp", "qpnp", "qnp", "pagefile", "peak_pagefile", "private")]
    k = ctypes.WinDLL("kernel32")
    k.OpenProcess.restype = ctypes.c_void_p
    k.K32GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong]
    h, c = k.OpenProcess(0x1000 | 0x0010, False, pid), Counters()
    c.cb = ctypes.sizeof(c)
    k.K32GetProcessMemoryInfo(h, ctypes.byref(c), c.cb)
    k.CloseHandle(ctypes.c_void_p(h))
    return c.working_set >> 20, c.private >> 20


def main() -> int:
    package, mode, minutes, out = pathlib.Path(sys.argv[1]), sys.argv[2], int(sys.argv[3]), pathlib.Path(sys.argv[4])
    out.mkdir(parents=True, exist_ok=True)
    exe = next(p for p in package.rglob("islwe_game*") if p.stem == "islwe_game" and p.suffix in ("", ".exe"))
    args = argparse.Namespace(exe=str(exe), workdir=str(package), out_dir=str(out), seed=42, force_fast_start=True)
    with tempfile.TemporaryDirectory() as td, Game(args, pathlib.Path(td), mode, ["--new", "--seed", "42"]) as g:
        g.wait_for_play()
        begin = last = time.monotonic()
        first = g.status()
        prev, far, rooms, deaths, minute, rows = qs._pose_dict(first), 0.0, set(), 0, 0, []
        while minute <= minutes:
            now = time.monotonic()
            st = g.status()
            if st.get("menu_open") or int(st.get("hp", 1)) <= 0:
                deaths += 1
                g.keys.set_w(False)
                g.keys.tap_enter()
                time.sleep(1.0)
            elif mode == "walk":
                g.keys.set_w(True)
                if now - last >= 0.75:
                    pose = qs._pose_dict(st)
                    step = qs._dist_3d_m(prev, pose)
                    far += step
                    rooms.add((st["cx"], st["cy"], st["cz"]))
                    if step < 0.35:
                        g.qa.send({"op": "look", "dyaw_mrad": 900, "dpitch_mrad": 0})
                    prev, last = pose, now
            if now >= begin + 60 * minute:
                used, own = memory_mb(g.proc.pid)
                rows.append((used, own))
                print(f"MEMORY {mode} minute {minute:2d}: {used} MB, own {own} MB, world {int(st['tick']) / 120000:.1f} s, "
                      f"frame {st['frame']}, walked {far:.0f} m in {len(rooms)} rooms, menus {deaths}", flush=True)
                minute += 1
            time.sleep(0.2)
        code = g.close_normally()
    used = [r[0] for r in rows]
    own = [r[1] for r in rows]
    if minutes > 5:
        print(f"RESULT {mode}: after minute 5 it grew by {used[-1] - used[5]} MB, own {own[-1] - own[5]} MB, "
              f"most {max(used[5:]) - used[5]} MB, own {max(own[5:]) - own[5]} MB; exit {code}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
