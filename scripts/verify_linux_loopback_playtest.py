#!/usr/bin/env python3
"""Verify 600-frame Linux interactive islwe_game playtest via LoopbackQaServer (spawn clearance + creature hit)."""

from __future__ import annotations

import argparse
import json
import math
import os
import pathlib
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


def _wrap_angle_mrad(mrad: int) -> int:
    two_pi = int(round(2.0 * math.pi * 1000.0))
    half_pi = int(round(math.pi * 1000.0))
    while mrad > half_pi:
        mrad -= two_pi
    while mrad < -half_pi:
        mrad += two_pi
    return mrad


def _sort_creatures_3d(
    creatures: List[Dict[str, object]],
    spawn_lx: int,
    spawn_ly: int,
    spawn_lz: int,
) -> List[Dict[str, object]]:
    """Sort creatures by 3D squared distance from player feet (id_lo tie-break)."""
    player_feet_y = spawn_ly - 1620
    return sorted(
        creatures,
        key=lambda c: (
            (int(c["lx_mm"]) - spawn_lx) ** 2
            + (int(c["ly_mm"]) - player_feet_y) ** 2
            + (int(c["lz_mm"]) - spawn_lz) ** 2,
            int(c["id_lo"]),
        ),
    )


def _compute_approach_point(
    tx: int,
    tz: int,
    ref_x: int,
    ref_z: int,
    standoff_mm: float = 1050.0,
    azimuth_deg: float = 0.0,
) -> tuple[int, int]:
    """Compute a horizontal approach point standoff_mm from (tx, tz), rotated by azimuth_deg."""
    vx = float(ref_x - tx)
    vz = float(ref_z - tz)
    dist_h = math.hypot(vx, vz)
    if dist_h < 100.0:
        vx = 0.0
        vz = 1.0
        dist_h = 1.0
    ux = vx / dist_h
    uz = vz / dist_h
    rad = math.radians(azimuth_deg)
    ca = math.cos(rad)
    sa = math.sin(rad)
    rx = ux * ca - uz * sa
    rz = ux * sa + uz * ca
    return (int(round(tx + rx * standoff_mm)), int(round(tz + rz * standoff_mm)))


# A swing opens 180 ms after the tap and can hit for 120 ms (CombatSwingState, 120 kHz ticks).
SWING_WINDUP_TICKS = 21_600
SWING_ACTIVE_TICKS = 14_400


def _lead_position(
    older: Dict[str, object], older_tick: int, newer: Dict[str, object], newer_tick: int, at_tick: int
) -> Dict[str, object]:
    """Where a creature seen at two ticks will be at a later tick, if it keeps its course."""
    lead = dict(newer)
    if newer_tick > older_tick:
        for axis in ("lx_mm", "ly_mm", "lz_mm"):
            moved = int(newer[axis]) - int(older[axis])
            lead[axis] = int(newer[axis]) + int(round(moved * (at_tick - newer_tick) / (newer_tick - older_tick)))
    return lead


def evaluate_playtest_report(
    report: Dict[str, object], min_frames: int = 600, require_fast_start: bool = False
) -> List[str]:
    """Validate spawn clearance, live creature hammer hit, mid-run BMP, frame count, and clean exit."""
    errors: List[str] = []

    spawn = report.get("spawn")
    if not isinstance(spawn, dict):
        errors.append("missing spawn telemetry")
    else:
        for key in ("cx", "cy", "cz"):
            if int(spawn.get(key, -999)) != 0:
                errors.append(f"spawn: expected {key}=0, got {spawn.get(key)!r}")
        for key in ("sdf_low_mm", "sdf_mid_mm", "sdf_chest_mm", "sdf_head_mm"):
            val = int(spawn.get(key, -999999))
            if val < 280:
                errors.append(f"spawn: {key}={val} < 280 (clipped into solid rock)")
        sup = int(spawn.get("sdf_support_mm", 999999))
        if sup > 50:
            errors.append(f"spawn: sdf_support_mm={sup} > 50 (missing floor support)")
        if int(spawn.get("hp", 0)) <= 0:
            errors.append(f"spawn: expected hp > 0, got {spawn.get('hp')!r}")

    combat = report.get("combat")
    if not isinstance(combat, dict):
        errors.append("missing combat telemetry")
    else:
        if int(combat.get("creatures_found", 0)) < 1:
            errors.append("combat: no active creatures found in starting chunk")
        hp_before = int(combat.get("hp_before_milli", 0))
        hp_after = int(combat.get("hp_after_milli", hp_before))
        active_after = combat.get("active_after")
        if not (hp_after < hp_before or active_after is False):
            errors.append(
                f"combat: creature HP did not drop (before={hp_before}, after={hp_after}, active_after={active_after!r})"
            )
        if int(combat.get("melee_hits_total", 0)) < 1:
            errors.append(f"combat: expected melee_hits_total >= 1, got {combat.get('melee_hits_total')!r}")

    bmp = report.get("mid_bmp")
    if not isinstance(bmp, dict):
        errors.append("missing mid_bmp telemetry")
    else:
        luma = float(bmp.get("mean_luma", 0.0))
        nb = float(bmp.get("non_black_frac", 0.0))
        if not math.isfinite(luma) or luma < 8.0:
            errors.append(f"mid_bmp: mean_luma={luma:.2f} < 8.0")
        if not math.isfinite(nb) or nb < 0.05:
            errors.append(f"mid_bmp: non_black_frac={nb:.4f} < 0.05")

    run = report.get("run")
    if not isinstance(run, dict):
        errors.append("missing run telemetry")
    else:
        if int(run.get("exit_code", -1)) != 0:
            errors.append(f"run: expected exit_code=0, got {run.get('exit_code')!r}")
        if int(run.get("frames_rendered", 0)) < min_frames:
            errors.append(f"run: frames_rendered={run.get('frames_rendered')!r} < {min_frames}")
        if run.get("startup_log_errors"):
            errors.append(f"run: startup_log_errors={run.get('startup_log_errors')!r}")
        if require_fast_start:
            if int(run.get("fast_start", 0)) != 1:
                errors.append(f"run: expected fast_start=1, got {run.get('fast_start')!r}")
            if int(run.get("fast_start_forced", 0)) != 1:
                errors.append(f"run: expected fast_start_forced=1, got {run.get('fast_start_forced')!r}")

    return errors


def _make_passing_report() -> Dict[str, object]:
    return {
        "spawn": {
            "cx": 0,
            "cy": 0,
            "cz": 0,
            "hp": 100,
            "sdf_low_mm": 640,
            "sdf_mid_mm": 980,
            "sdf_chest_mm": 1240,
            "sdf_head_mm": 1410,
            "sdf_support_mm": 0,
        },
        "combat": {
            "creatures_found": 1,
            "target_id_lo": 42,
            "target_name": "Troglomorphic Cave Cricket",
            "hp_before_milli": 50000,
            "hp_after_milli": 0,
            "active_after": False,
            "melee_hits_total": 1,
        },
        "mid_bmp": {
            "width": 1440,
            "height": 900,
            "mean_luma": 120.5,
            "non_black_frac": 0.99,
        },
        "run": {
            "exit_code": 0,
            "frames_rendered": 605,
            "startup_log_errors": [],
        },
    }


def run_self_test() -> int:
    ok_rep = _make_passing_report()
    assert evaluate_playtest_report(ok_rep) == [], evaluate_playtest_report(ok_rep)

    # Clipped spawn & missing floor support
    bad_spawn = json.loads(json.dumps(ok_rep))
    bad_spawn["spawn"]["sdf_low_mm"] = 100
    bad_spawn["spawn"]["sdf_head_mm"] = -12
    bad_spawn["spawn"]["sdf_support_mm"] = 180
    errs = evaluate_playtest_report(bad_spawn)
    assert len(errs) == 3, errs

    # No creatures found, no HP drop, no melee hits
    bad_combat = json.loads(json.dumps(ok_rep))
    bad_combat["combat"]["creatures_found"] = 0
    bad_combat["combat"]["hp_after_milli"] = 50000
    bad_combat["combat"]["active_after"] = True
    bad_combat["combat"]["melee_hits_total"] = 0
    errs = evaluate_playtest_report(bad_combat)
    assert len(errs) == 3, errs

    # Blank BMP, short run, non-zero exit
    bad_run = json.loads(json.dumps(ok_rep))
    bad_run["mid_bmp"]["mean_luma"] = 0.0
    bad_run["mid_bmp"]["non_black_frac"] = 0.0
    bad_run["run"]["frames_rendered"] = 599
    bad_run["run"]["exit_code"] = 1
    errs = evaluate_playtest_report(bad_run)
    assert len(errs) == 4, errs

    # Fast-start enforcement checks
    fs_ok = json.loads(json.dumps(ok_rep))
    fs_ok["run"]["fast_start"] = 1
    fs_ok["run"]["fast_start_forced"] = 1
    assert evaluate_playtest_report(fs_ok, require_fast_start=True) == []
    assert len(evaluate_playtest_report(ok_rep, require_fast_start=True)) == 2
    fs_bad = json.loads(json.dumps(ok_rep))
    fs_bad["run"]["fast_start"] = 1
    fs_bad["run"]["fast_start_forced"] = 0
    assert len(evaluate_playtest_report(fs_bad, require_fast_start=True)) == 1

    # Pure helper checks: 3D creature sorting & rotated approach point calculation
    c_elev_offset = {"id_lo": 1, "lx_mm": 1000, "ly_mm": 5000, "lz_mm": 0}
    c_same_elev = {"id_lo": 2, "lx_mm": 2000, "ly_mm": 0, "lz_mm": 0}
    sorted_cr = _sort_creatures_3d([c_elev_offset, c_same_elev], 0, 1620, 0)
    assert int(sorted_cr[0]["id_lo"]) == 2, sorted_cr

    # Standoff from (tx=1000, tz=2000) toward ref=(1000, 4000) -> unit (0, 1)
    assert _compute_approach_point(1000, 2000, 1000, 4000, 1050.0, 0.0) == (1000, 3050)
    assert _compute_approach_point(1000, 2000, 1000, 4000, 1050.0, 90.0) == (-50, 2000)
    assert _compute_approach_point(1000, 2000, 1000, 4000, 1050.0, 180.0) == (1000, 950)
    assert _compute_approach_point(1000, 2000, 1000, 4000, 1050.0, -90.0) == (2050, 2000)
    # Coincident fallback uses (0, 1)
    assert _compute_approach_point(1000, 2000, 1020, 2020, 1050.0, 0.0) == (1000, 3050)

    # A creature that swims 100 mm per 6000 ticks is 300 mm further after 18000 more ticks
    seen_a = {"id_lo": 7, "lx_mm": 1000, "ly_mm": 50, "lz_mm": -200}
    seen_b = {"id_lo": 7, "lx_mm": 1100, "ly_mm": 50, "lz_mm": -260}
    assert _lead_position(seen_a, 6000, seen_b, 12000, 30000) == {"id_lo": 7, "lx_mm": 1400, "ly_mm": 50, "lz_mm": -440}
    assert _lead_position(seen_a, 6000, seen_b, 6000, 30000) == seen_b

    print("OK: verify_linux_loopback_playtest.py self-test passed.")
    return 0


def _pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _run_live_playtest(
    exe: pathlib.Path,
    workdir: pathlib.Path,
    startup_log: pathlib.Path,
    out_dir: pathlib.Path,
    target_frames: int,
    seed: str,
    force_fast_start: bool = False,
) -> int:
    out_dir.mkdir(parents=True, exist_ok=True)
    startup_log.parent.mkdir(parents=True, exist_ok=True)
    if startup_log.exists():
        startup_log.unlink()

    stdout_path = out_dir / "playtest_stdout.log"
    stderr_path = out_dir / "playtest_stderr.log"
    mid_bmp = out_dir / "playtest_mid.bmp"
    if mid_bmp.exists():
        mid_bmp.unlink()

    port = _pick_free_port()
    report: Dict[str, object] = {}

    with tempfile.TemporaryDirectory(prefix="islwe-playtest-home-") as tmp_home:
        env = os.environ.copy()
        env["HOME"] = tmp_home
        env["XDG_DATA_HOME"] = str(pathlib.Path(tmp_home) / ".local" / "share")
        env["XDG_CONFIG_HOME"] = str(pathlib.Path(tmp_home) / ".config")
        if sys.platform == "win32":
            env["LOCALAPPDATA"] = tmp_home
            env["APPDATA"] = tmp_home
        env["ISLWE_VK_VALIDATION"] = "0"
        env["ISLWE_NO_MESSAGEBOX"] = "1"
        env["ISLWE_STARTUP_LOG"] = str(startup_log)
        env.setdefault("LP_NUM_THREADS", "4")

        cmd = [
            str(exe),
            "--seed",
            seed,
            "--input-listen",
            str(port),
            "--startup-log",
            str(startup_log),
            "--no-messagebox",
        ]
        if force_fast_start:
            cmd.append("--force-fast-start")

        with open(stdout_path, "wb") as fout, open(stderr_path, "wb") as ferr:
            proc = subprocess.Popen(
                cmd,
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

                def send_qa(cmd: Dict[str, object]) -> Dict[str, object]:
                    assert sock is not None
                    sock.sendall((json.dumps(cmd) + "\n").encode("utf-8"))
                    while b"\n" not in recv_buf:
                        chunk = sock.recv(8192)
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

                def wait_frames(delta: int = 1, timeout_s: float = 30.0) -> Dict[str, object]:
                    cur = send_qa({"op": "status"})
                    goal = int(cur["frame"]) + delta
                    t_end = time.monotonic() + timeout_s
                    while int(cur["frame"]) < goal:
                        if time.monotonic() > t_end:
                            raise RuntimeError(f"Timed out waiting for frame {goal} (at {cur['frame']})")
                        if proc.poll() is not None:
                            raise RuntimeError(f"islwe_game exited early with rc={proc.poll()}")
                        time.sleep(0.05)
                        cur = send_qa({"op": "status"})
                    return cur

                # 1. Spawn clearance check BEFORE any movement
                spawn_st = wait_frames(1)
                report["spawn"] = {
                    "cx": int(spawn_st["cx"]),
                    "cy": int(spawn_st["cy"]),
                    "cz": int(spawn_st["cz"]),
                    "lx_mm": int(spawn_st["lx_mm"]),
                    "ly_mm": int(spawn_st["ly_mm"]),
                    "lz_mm": int(spawn_st["lz_mm"]),
                    "hp": int(spawn_st["hp"]),
                    "entities": int(spawn_st["entities"]),
                    "sdf_low_mm": int(spawn_st["sdf_low_mm"]),
                    "sdf_mid_mm": int(spawn_st["sdf_mid_mm"]),
                    "sdf_chest_mm": int(spawn_st["sdf_chest_mm"]),
                    "sdf_head_mm": int(spawn_st["sdf_head_mm"]),
                    "sdf_support_mm": int(spawn_st["sdf_support_mm"]),
                }

                # 2. Discover a live creature in (0,0,0) and land a hammer hit on it
                cr_rep = send_qa({"op": "creatures"})
                cr_list = cr_rep.get("creatures", [])
                if not isinstance(cr_list, list):
                    cr_list = []
                combat: Dict[str, object] = {
                    "creatures_found": len(cr_list),
                    "target_id_lo": None,
                    "target_name": "",
                    "hp_before_milli": 0,
                    "hp_after_milli": 0,
                    "active_after": True,
                    "melee_hits_total": int(spawn_st.get("melee_hits_total", 0)),
                    "defeated_predators": int(spawn_st.get("defeated_predators", 0)),
                    "swings_sent": 0,
                    "pending_windups": 0,
                    "azimuth_switches": 0,
                    "target_pos_mm": None,
                    "player_pos_mm": [
                        int(spawn_st["lx_mm"]),
                        int(spawn_st["ly_mm"]),
                        int(spawn_st["lz_mm"]),
                    ],
                }
                if cr_list:
                    spawn_lx = int(spawn_st["lx_mm"])
                    spawn_ly = int(spawn_st["ly_mm"])
                    spawn_lz = int(spawn_st["lz_mm"])
                    cr_list_sorted = _sort_creatures_3d(cr_list, spawn_lx, spawn_ly, spawn_lz)

                    azimuths = (0.0, 90.0, 180.0, -90.0)
                    total_swings = 0
                    total_pending_windups = 0
                    total_az_switches = 0
                    start_frame = int(spawn_st["frame"])
                    landed_hit = False

                    def aim_at(ent: Dict[str, object], allow_move: bool = True, azimuth_deg: float = 0.0) -> Dict[str, object]:
                        st_now = send_qa({"op": "status"})
                        tx = int(ent["lx_mm"])
                        ty = int(ent["ly_mm"])
                        tz = int(ent["lz_mm"])
                        px_cur = int(st_now["lx_mm"])
                        py_cur = int(st_now["ly_mm"])
                        pz_cur = int(st_now["lz_mm"])
                        dist_h = math.hypot(px_cur - tx, pz_cur - tz)
                        dy_eye = (ty + 1620) - py_cur
                        if allow_move and (dist_h > 1400.0 or azimuth_deg != 0.0 or abs(dy_eye) > 900):
                            if dist_h >= 100.0:
                                ref_x, ref_z = px_cur, pz_cur
                            else:
                                ref_x, ref_z = spawn_lx, spawn_lz
                            target_px, target_pz = _compute_approach_point(tx, tz, ref_x, ref_z, 1050.0, azimuth_deg)
                            send_qa(
                                {
                                    "op": "move",
                                    "dx": target_px - px_cur,
                                    "dy": dy_eye if abs(dy_eye) > 900 else 0,
                                    "dz": target_pz - pz_cur,
                                }
                            )
                            st_now = send_qa({"op": "status"})
                        # Note: st_now["ly_mm"] is already eye height (*ctx.ly * 1000).
                        adx = float(tx - int(st_now["lx_mm"]))
                        ady = float((ty + 300) - int(st_now["ly_mm"]))
                        adz = float(tz - int(st_now["lz_mm"]))
                        horiz = max(1.0, math.hypot(adx, adz))
                        want_yaw = int(round(math.atan2(adx, -adz) * 1000.0))
                        want_pitch = max(-1420, min(1420, int(round(math.atan2(ady, horiz) * 1000.0))))
                        dyaw = _wrap_angle_mrad(want_yaw - int(st_now["yaw_mrad"]))
                        dpitch = want_pitch - int(st_now["pitch_mrad"])
                        return send_qa({"op": "look", "dyaw_mrad": dyaw, "dpitch_mrad": dpitch})

                    for target in cr_list_sorted[:4]:
                        t_id_lo = int(target["id_lo"])
                        hp_before = int(target["hp_milli"])
                        combat["target_id_lo"] = t_id_lo
                        combat["target_name"] = str(target["name"])
                        combat["hp_before_milli"] = hp_before
                        combat["hp_after_milli"] = hp_before
                        combat["active_after"] = bool(target["active"])
                        combat["target_pos_mm"] = [int(target["lx_mm"]), int(target["ly_mm"]), int(target["lz_mm"])]

                        last_tick = 0

                        def query_tracked(tracked_id: int = t_id_lo) -> Optional[Dict[str, object]]:
                            nonlocal last_tick
                            tr = send_qa({"op": "creatures", "track_id_lo": tracked_id})
                            last_tick = int(tr["tick"])
                            for item in tr.get("creatures", []):
                                if int(item["id_lo"]) == tracked_id:
                                    combat["hp_after_milli"] = int(item["hp_milli"])
                                    combat["active_after"] = bool(item["active"])
                                    combat["target_pos_mm"] = [int(item["lx_mm"]), int(item["ly_mm"]), int(item["lz_mm"])]
                                    return item
                            return None

                        def was_hit(ent: Dict[str, object]) -> bool:
                            return not bool(ent["active"]) or int(ent["hp_milli"]) < hp_before

                        az_idx = 0
                        cand_windups = 0
                        cur_ent: Optional[Dict[str, object]] = target
                        while cur_ent is not None and not landed_hit:
                            if int(send_qa({"op": "status"})["frame"]) - start_frame > 240:
                                break
                            # Step up to the creature and wait until the player stands
                            aim_at(cur_ent, allow_move=True, azimuth_deg=azimuths[az_idx % len(azimuths)])
                            st_prev = wait_frames(1)
                            for _ in range(8):
                                st_now = wait_frames(1)
                                settled = abs(int(st_now["ly_mm"]) - int(st_prev["ly_mm"])) <= 5
                                st_prev = st_now
                                if settled:
                                    break
                            combat["player_pos_mm"] = [int(st_prev["lx_mm"]), int(st_prev["ly_mm"]), int(st_prev["lz_mm"])]

                            # Creatures swim about 2.4 m/s, so a blow at the place where one was seen can miss. Watch the
                            # creature, aim at where it is for the tap, then at where it will be when the swing lands.
                            seen_a = query_tracked()
                            tick_a = last_tick
                            seen_b = query_tracked()
                            tick_b = last_tick
                            if seen_a is None or seen_b is None:
                                break
                            aim_at(_lead_position(seen_a, tick_a, seen_b, tick_b, 2 * tick_b - tick_a), allow_move=False)
                            ham_rep = send_qa({"op": "hammer_tap"})
                            tap_tick = int(ham_rep["tick"])
                            total_swings += 1
                            if ham_rep.get("pending_windup"):
                                total_pending_windups += 1
                                cand_windups += 1
                                strike_tick = tap_tick + SWING_WINDUP_TICKS + SWING_ACTIVE_TICKS // 2
                                aim_at(_lead_position(seen_a, tick_a, seen_b, tick_b, strike_tick), allow_move=False)
                                swing_end_tick = tap_tick + SWING_WINDUP_TICKS + SWING_ACTIVE_TICKS
                                while int(wait_frames(1)["tick"]) <= swing_end_tick:
                                    pass
                            elif not ham_rep.get("hit_enemy"):
                                az_idx += 1
                                total_az_switches += 1
                            cur_ent = query_tracked()
                            landed_hit = cur_ent is not None and was_hit(cur_ent)
                            if az_idx >= len(azimuths) and cand_windups == 0:
                                break
                        if landed_hit:
                            break
                    st_post = send_qa({"op": "status"})
                    combat["melee_hits_total"] = int(st_post.get("melee_hits_total", 0))
                    combat["defeated_predators"] = int(st_post.get("defeated_predators", 0))
                    combat["swings_sent"] = total_swings
                    combat["pending_windups"] = total_pending_windups
                    combat["azimuth_switches"] = total_az_switches
                    combat["player_pos_mm"] = [
                        int(st_post["lx_mm"]),
                        int(st_post["ly_mm"]),
                        int(st_post["lz_mm"]),
                    ]
                report["combat"] = combat

                # 3. Capture and validate mid-run BMP
                send_qa({"op": "screenshot", "path": str(mid_bmp)})
                wait_frames(1)
                t_bmp = time.monotonic() + 10.0
                while not mid_bmp.is_file() and time.monotonic() < t_bmp:
                    time.sleep(0.05)
                bmp_errs = vpl.check_bmp(mid_bmp)
                if bmp_errs:
                    raise RuntimeError("Mid-run BMP check failed: " + "; ".join(bmp_errs))
                bw, bh, bluma, bnb = vpl.analyze_bmp(mid_bmp)
                report["mid_bmp"] = {
                    "width": bw,
                    "height": bh,
                    "mean_luma": round(bluma, 2),
                    "non_black_frac": round(bnb, 4),
                }

                # 4. Continue driving gentle look/status ticks until target frame count
                t_end = time.monotonic() + 300.0
                sign = 1
                cur_st = send_qa({"op": "status"})
                while int(cur_st["frame"]) < target_frames:
                    if time.monotonic() > t_end:
                        raise RuntimeError(f"Timed out reaching frame {target_frames} (at {cur_st['frame']})")
                    if proc.poll() is not None:
                        raise RuntimeError(f"islwe_game exited early at frame {cur_st['frame']} rc={proc.poll()}")
                    cur_st = send_qa({"op": "look", "dyaw_mrad": 25 * sign, "dpitch_mrad": 0})
                    sign = -sign
                    time.sleep(0.05)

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
                    rc = proc.wait(timeout=20.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    rc = proc.wait(timeout=5.0)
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

    log_errs = vpl.check_startup_log(
        startup_log,
        required_phases=[
            "start",
            "window",
            "vulkan_instance",
            "vulkan_device",
            "swapchain",
            "quality_tier",
            "loading_screen",
            "first_chunk",
            "first_frame",
            "exit",
        ],
        expect_backend="xcb" if sys.platform != "win32" else "win32",
        expect_exit_code=0,
        min_frames=target_frames,
        exact_frames=None,
        max_window_ms=None,
        expect_tier="low",
    )
    log_errs.extend(
        vpl.check_text_guards(
            stdout_path,
            stderr_path,
            forbid_validation_errors=False,
            forbid_smoke_stdout=True,
        )
    )
    entries = vpl.parse_startup_log(startup_log)
    fc_entries = [e for e in entries if e.get("phase") == "first_chunk" and e.get("status") == "ok"]
    fc_kv = fc_entries[-1].get("kv", {}) if fc_entries else {}
    if not isinstance(fc_kv, dict):
        fc_kv = {}
    exit_entries = [e for e in entries if e.get("phase") == "exit"]
    exit_kv = exit_entries[-1].get("kv", {}) if exit_entries else {}
    if not isinstance(exit_kv, dict):
        exit_kv = {}
    frames_rendered = int(exit_kv.get("frames_rendered", 0))
    exit_code = int(exit_kv.get("exit_code", proc.returncode if proc.returncode is not None else -1))
    report["run"] = {
        "exit_code": exit_code,
        "frames_rendered": frames_rendered,
        "startup_log_errors": log_errs,
        "fast_start": int(fc_kv.get("fast_start", 0)),
        "fast_start_forced": int(fc_kv.get("forced", 0)),
    }
    print(json.dumps(report, indent=2))
    errors = evaluate_playtest_report(report, min_frames=target_frames, require_fast_start=force_fast_start)
    if errors:
        for err in errors:
            print(f"FAIL: {err}", file=sys.stderr)
        return 1
    print(f"OK: Linux {target_frames}-frame loopback playtest passed (spawn clear, creature hit confirmed).")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify Linux interactive islwe_game playtest via LoopbackQaServer.")
    ap.add_argument("--self-test", action="store_true", help="Run offline evaluator self-tests.")
    ap.add_argument("--exe", type=pathlib.Path, help="Path to unpacked islwe_game binary.")
    ap.add_argument("--workdir", type=pathlib.Path, help="Working directory for islwe_game.")
    ap.add_argument("--startup-log", type=pathlib.Path, help="Startup log path.")
    ap.add_argument("--out-dir", type=pathlib.Path, help="Output directory for logs and BMP.")
    ap.add_argument("--frames", type=int, default=600, help="Minimum frame count to drive (default: 600).")
    ap.add_argument("--seed", type=str, default="42", help="World seed (default: 42).")
    ap.add_argument(
        "--force-fast-start",
        action="store_true",
        help="Pass --force-fast-start and assert fast_start=1 forced=1 in startup.log.",
    )
    args = ap.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if not (args.exe and args.workdir and args.startup_log and args.out_dir):
        ap.error("--exe, --workdir, --startup-log, and --out-dir are required unless --self-test is given")
    return _run_live_playtest(
        args.exe,
        args.workdir,
        args.startup_log,
        args.out_dir,
        args.frames,
        args.seed,
        force_fast_start=args.force_fast_start,
    )


if __name__ == "__main__":
    raise SystemExit(main())
