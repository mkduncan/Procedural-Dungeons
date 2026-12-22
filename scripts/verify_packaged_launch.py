#!/usr/bin/env python3
"""Verify packaged islwe_game startup logs, forced-failure logs, validation output, and BMP frames."""

from __future__ import annotations

import argparse
import math
import pathlib
import re
import struct
import sys
import tempfile
from typing import Dict, List, Optional, Tuple

LINE_RE = re.compile(r"^\[\+(\d+)ms\]\s+phase=([a-zA-Z0-9_.-]+)\s+status=([a-zA-Z0-9_.-]+)(?:\s+(.*))?$")
KV_RE = re.compile(r'([a-zA-Z0-9_.-]+)=("([^"]*)"|(\S+))')

DEFAULT_REQUIRED_PHASES = (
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
)

VALID_QUALITY_TIERS = ("low", "medium", "high", "ultra")
VALID_PRESENT_MODES = ("immediate", "mailbox", "fifo", "fifo_relaxed", "offscreen")

BREAKDOWN_P50_KEYS = (
    "sim_input_p50_ms",
    "sim_movement_p50_ms",
    "sim_creatures_p50_ms",
    "sim_world_p50_ms",
    "sim_audio_p50_ms",
    "render_record_p50_ms",
    "render_submit_p50_ms",
    "render_wait_display_p50_ms",
)

VALIDATION_ERROR_PATTERNS = (
    re.compile(r"\[VK_VALIDATION_ERROR\]"),
    re.compile(r"\bVUID-[A-Za-z0-9_-]+"),
    re.compile(r"UNASSIGNED-non-acquired-swapchain-image-used"),
    re.compile(r"\bVALIDATION_ERROR\b"),
)


def parse_startup_log(path: pathlib.Path) -> List[Dict[str, object]]:
    if not path.is_file():
        raise ValueError(f"startup log does not exist: {path}")
    text = path.read_text(encoding="utf-8", errors="replace")
    events: List[Dict[str, object]] = []
    for lineno, raw in enumerate(text.splitlines(), start=1):
        line = raw.strip()
        if not line:
            continue
        m = LINE_RE.match(line)
        if not m:
            raise ValueError(f"{path}:{lineno}: malformed startup log line: {raw!r}")
        ms = int(m.group(1))
        phase = m.group(2)
        status = m.group(3)
        tail = m.group(4) or ""
        kv: Dict[str, str] = {}
        for km in KV_RE.finditer(tail):
            key = km.group(1)
            val = km.group(3) if km.group(3) is not None else km.group(4)
            kv[key] = val
        events.append({"ms": ms, "phase": phase, "status": status, "kv": kv, "raw": raw})
    if not events:
        raise ValueError(f"startup log is empty: {path}")
    return events


def check_text_guards(
    stdout_path: Optional[pathlib.Path],
    stderr_path: Optional[pathlib.Path],
    forbid_validation_errors: bool,
    forbid_smoke_stdout: bool,
    expect_backend: Optional[str] = None,
) -> List[str]:
    errors: List[str] = []
    if forbid_smoke_stdout and stdout_path is not None and stdout_path.is_file():
        out = stdout_path.read_text(encoding="utf-8", errors="replace")
        if re.search(r'"mode"\s*:\s*"smoke"', out):
            errors.append(f"{stdout_path}: stdout unexpectedly contains smoke-mode JSON output")
    if expect_backend and expect_backend != "offscreen" and stderr_path is not None and stderr_path.is_file():
        err = stderr_path.read_text(encoding="utf-8", errors="replace")
        pat = re.compile(rf"^\[Procedural Dungeons\] platform_backend={re.escape(expect_backend)}(\s|$)", re.MULTILINE)
        if not pat.search(err):
            errors.append(
                f"{stderr_path}: missing '[Procedural Dungeons] platform_backend={expect_backend}' line on stderr"
            )
    if forbid_validation_errors:
        for p in (stdout_path, stderr_path):
            if p is None or not p.is_file():
                continue
            txt = p.read_text(encoding="utf-8", errors="replace")
            for pat in VALIDATION_ERROR_PATTERNS:
                m = pat.search(txt)
                if m:
                    errors.append(f"{p}: forbidden Vulkan validation error matched {pat.pattern!r}: {m.group(0)!r}")
    return errors


RAW_HANDLE_LIST_RE = re.compile(r"^(?:none|0x[0-9a-fA-F]+(?:,0x[0-9a-fA-F]+)*)$")


def check_startup_log(
    path: pathlib.Path,
    required_phases: List[str],
    expect_backend: Optional[str],
    expect_exit_code: int,
    min_frames: Optional[int],
    exact_frames: Optional[int],
    max_window_ms: Optional[int],
    require_validation_layer: bool = False,
    min_raw_abs_packets: Optional[int] = None,
    min_raw_rel_packets: Optional[int] = None,
    require_raw_device_handles: bool = False,
    min_max_look_delta_rad: Optional[float] = None,
    max_max_look_delta_rad: Optional[float] = None,
    expect_tier: Optional[str] = None,
    min_loading_progress_steps: int = 3,
    expect_scene_width: Optional[int] = None,
    expect_scene_height: Optional[int] = None,
) -> List[str]:
    errors: List[str] = []
    try:
        events = parse_startup_log(path)
    except ValueError as exc:
        return [str(exc)]

    by_phase: Dict[str, List[Dict[str, object]]] = {}
    for ev in events:
        by_phase.setdefault(str(ev["phase"]), []).append(ev)

    for phase in required_phases:
        if phase not in by_phase:
            errors.append(f"{path}: missing required phase={phase}")
            continue
        statuses = [str(e["status"]) for e in by_phase[phase]]
        if not any(s == "ok" for s in statuses):
            errors.append(f"{path}: phase={phase} has no status=ok entry (saw {statuses})")

    if expect_backend:
        win_events = by_phase.get("window", [])
        backends = [str(e["kv"].get("backend", "")) for e in win_events]  # type: ignore[union-attr]
        if expect_backend not in backends:
            errors.append(f"{path}: expected window backend={expect_backend}, got {backends}")

    if require_validation_layer:
        inst_ok = [e for e in by_phase.get("vulkan_instance", []) if e["status"] == "ok"]
        if not inst_ok:
            errors.append(f"{path}: cannot check require_validation_layer without vulkan_instance ok event")
        else:
            ikv = inst_ok[0]["kv"]
            assert isinstance(ikv, dict)
            try:
                layer_cnt = int(str(ikv.get("layers", "0")))
            except ValueError:
                layer_cnt = 0
            if layer_cnt < 1:
                errors.append(f"{path}: expected vulkan_instance layers>=1 when validation required, got {layer_cnt}")

    dev_ok = [e for e in by_phase.get("vulkan_device", []) if e["status"] == "ok"]
    if dev_ok:
        dkv = dev_ok[0]["kv"]
        assert isinstance(dkv, dict)
        if not dkv.get("device"):
            errors.append(f"{path}: phase=vulkan_device missing non-empty device= key")
        if "driver" not in dkv and "driver_info" not in dkv:
            errors.append(f"{path}: phase=vulkan_device missing driver=/driver_info= key")
        if "index" not in dkv or not str(dkv.get("index", "")).isdigit():
            errors.append(f"{path}: phase=vulkan_device missing numeric index= key")
        if not dkv.get("selection"):
            errors.append(f"{path}: phase=vulkan_device missing non-empty selection= key")
        enum_ok = [e for e in by_phase.get("vulkan_device_enum", []) if e["status"] == "ok"]
        if not enum_ok:
            errors.append(f"{path}: missing phase=vulkan_device_enum status=ok entries")
        else:
            for ee in enum_ok:
                ekv = ee["kv"]
                assert isinstance(ekv, dict)
                if "index" not in ekv or not str(ekv.get("index", "")).isdigit():
                    errors.append(f"{path}: phase=vulkan_device_enum missing numeric index= key")
                if not ekv.get("device"):
                    errors.append(f"{path}: phase=vulkan_device_enum missing non-empty device= key")

    sw_ok = [e for e in by_phase.get("swapchain", []) if e["status"] == "ok"]
    if sw_ok:
        skv = sw_ok[0]["kv"]
        assert isinstance(skv, dict)
        pm = str(skv.get("present_mode", ""))
        if pm not in VALID_PRESENT_MODES:
            errors.append(
                f"{path}: phase=swapchain invalid/missing present_mode={pm!r} (expected {VALID_PRESENT_MODES})"
            )
        raw_hz = skv.get("display_refresh_hz")
        if raw_hz is None or not str(raw_hz).isdigit():
            errors.append(
                f"{path}: phase=swapchain invalid/missing display_refresh_hz={raw_hz!r} (expected non-negative integer)"
            )

    qt_ok = [e for e in by_phase.get("quality_tier", []) if e["status"] == "ok"]
    if qt_ok:
        qkv = qt_ok[0]["kv"]
        assert isinstance(qkv, dict)
        got_tier = str(qkv.get("tier", ""))
        if got_tier not in VALID_QUALITY_TIERS:
            errors.append(f"{path}: phase=quality_tier invalid/missing tier={got_tier!r} (expected {VALID_QUALITY_TIERS})")
        elif expect_tier and got_tier != expect_tier:
            errors.append(f"{path}: expected quality_tier tier={expect_tier}, got {got_tier!r}")
        if expect_scene_width is not None:
            raw_sw = qkv.get("scene_width")
            if raw_sw is None:
                errors.append(f"{path}: phase=quality_tier missing scene_width= key")
            else:
                try:
                    sw = int(str(raw_sw))
                except ValueError:
                    errors.append(f"{path}: phase=quality_tier invalid scene_width={raw_sw!r}")
                else:
                    if sw != expect_scene_width:
                        errors.append(
                            f"{path}: expected quality_tier scene_width={expect_scene_width}, got {sw}"
                        )
        if expect_scene_height is not None:
            raw_sh = qkv.get("scene_height")
            if raw_sh is None:
                errors.append(f"{path}: phase=quality_tier missing scene_height= key")
            else:
                try:
                    sh = int(str(raw_sh))
                except ValueError:
                    errors.append(f"{path}: phase=quality_tier invalid scene_height={raw_sh!r}")
                else:
                    if sh != expect_scene_height:
                        errors.append(
                            f"{path}: expected quality_tier scene_height={expect_scene_height}, got {sh}"
                        )

    if "loading_screen" in required_phases and min_loading_progress_steps > 0:
        first_frame_idx = len(events)
        for idx, ev in enumerate(events):
            if ev["phase"] == "first_frame" and ev["status"] == "ok":
                first_frame_idx = idx
                break
        prog_vals: List[int] = []
        for ev in events[:first_frame_idx]:
            if ev["phase"] != "loading_screen" or ev["status"] != "ok":
                continue
            lkv = ev["kv"]
            assert isinstance(lkv, dict)
            raw_prog = lkv.get("progress")
            if raw_prog is None:
                errors.append(f"{path}: phase=loading_screen before first_frame missing progress= key")
                continue
            try:
                pv = int(str(raw_prog))
            except ValueError:
                errors.append(f"{path}: phase=loading_screen invalid progress={raw_prog!r}")
                continue
            if pv < 0 or pv > 100:
                errors.append(f"{path}: phase=loading_screen progress={pv} out of range [0, 100]")
                continue
            prog_vals.append(pv)
        if len(prog_vals) < min_loading_progress_steps:
            errors.append(
                f"{path}: found {len(prog_vals)} loading_screen progress line(s) before first_frame, "
                f"expected >= {min_loading_progress_steps}"
            )
        for i in range(1, len(prog_vals)):
            if prog_vals[i] <= prog_vals[i - 1]:
                errors.append(f"{path}: loading_screen progress not strictly increasing: {prog_vals}")
                break

    if max_window_ms is not None:
        win_events = [e for e in by_phase.get("window", []) if e["status"] == "ok"]
        if not win_events:
            errors.append(f"{path}: cannot check max_window_ms without window ok event")
        else:
            win_ms = int(win_events[0]["ms"])  # type: ignore[arg-type]
            if win_ms > max_window_ms:
                errors.append(f"{path}: window opened at {win_ms}ms, exceeding limit {max_window_ms}ms")

    exit_events = by_phase.get("exit", [])
    if exit_events:
        last_exit = exit_events[-1]
        kv = last_exit["kv"]
        assert isinstance(kv, dict)
        if "exit_code" not in kv:
            errors.append(f"{path}: exit phase missing exit_code")
        else:
            got_rc = int(kv["exit_code"])
            if got_rc != expect_exit_code:
                errors.append(f"{path}: expected exit_code={expect_exit_code}, got {got_rc}")
        frames: Optional[int] = None
        if "frames_rendered" not in kv:
            errors.append(f"{path}: exit phase missing frames_rendered")
        else:
            frames = int(kv["frames_rendered"])
            if min_frames is not None and frames < min_frames:
                errors.append(f"{path}: frames_rendered={frames} < min_frames={min_frames}")
            if exact_frames is not None and frames != exact_frames:
                errors.append(f"{path}: frames_rendered={frames} != exact_frames={exact_frames}")
        parsed_ft: Dict[str, float] = {}
        for ft_key in ("frame_time_p50_ms", "frame_time_p99_ms"):
            if ft_key not in kv:
                errors.append(f"{path}: exit phase missing {ft_key}")
                continue
            try:
                ft_val = float(kv[ft_key])
            except ValueError:
                errors.append(f"{path}: exit phase invalid {ft_key}={kv[ft_key]!r}")
                continue
            if not math.isfinite(ft_val) or ft_val < 0.0:
                errors.append(f"{path}: exit phase invalid {ft_key}={ft_val!r}")
                continue
            if frames is not None and frames > 0 and ft_val <= 0.0:
                errors.append(f"{path}: exit phase {ft_key}={ft_val:.3f} must be > 0 when frames_rendered={frames}")
            parsed_ft[ft_key] = ft_val
        if "frame_time_p50_ms" in parsed_ft and "frame_time_p99_ms" in parsed_ft:
            if parsed_ft["frame_time_p99_ms"] + 1e-9 < parsed_ft["frame_time_p50_ms"]:
                errors.append(
                    f"{path}: exit phase frame_time_p99_ms={parsed_ft['frame_time_p99_ms']:.3f} "
                    f"< frame_time_p50_ms={parsed_ft['frame_time_p50_ms']:.3f}"
                )
        if expect_exit_code == 0:
            if "frame_time_max_ms" not in kv:
                errors.append(f"{path}: exit phase missing frame_time_max_ms")
            else:
                try:
                    max_val = float(kv["frame_time_max_ms"])
                except ValueError:
                    errors.append(f"{path}: exit phase invalid frame_time_max_ms={kv['frame_time_max_ms']!r}")
                else:
                    if not math.isfinite(max_val) or max_val < 0.0:
                        errors.append(f"{path}: exit phase invalid frame_time_max_ms={max_val!r}")
                    elif frames is not None and frames > 0 and max_val <= 0.0:
                        errors.append(
                            f"{path}: exit phase frame_time_max_ms={max_val:.3f} must be > 0 when frames_rendered={frames}"
                        )
                    elif "frame_time_p99_ms" in parsed_ft and max_val + 1e-9 < parsed_ft["frame_time_p99_ms"]:
                        errors.append(
                            f"{path}: exit phase frame_time_max_ms={max_val:.3f} "
                            f"< frame_time_p99_ms={parsed_ft['frame_time_p99_ms']:.3f}"
                        )
            if "frames_over_100ms" not in kv:
                errors.append(f"{path}: exit phase missing frames_over_100ms")
            else:
                try:
                    over_val = int(kv["frames_over_100ms"])
                except ValueError:
                    errors.append(f"{path}: exit phase invalid frames_over_100ms={kv['frames_over_100ms']!r}")
                else:
                    if over_val < 0:
                        errors.append(f"{path}: exit phase frames_over_100ms={over_val} < 0")
            if "sim_steps_20hz" not in kv:
                errors.append(f"{path}: exit phase missing sim_steps_20hz")
            else:
                try:
                    steps_val = int(kv["sim_steps_20hz"])
                except ValueError:
                    errors.append(f"{path}: exit phase invalid sim_steps_20hz={kv['sim_steps_20hz']!r}")
                else:
                    if steps_val < 0:
                        errors.append(f"{path}: exit phase sim_steps_20hz={steps_val} < 0")
            for bd_key in BREAKDOWN_P50_KEYS:
                if bd_key not in kv:
                    errors.append(f"{path}: exit phase missing {bd_key}")
                    continue
                try:
                    bd_val = float(kv[bd_key])
                except ValueError:
                    errors.append(f"{path}: exit phase invalid {bd_key}={kv[bd_key]!r}")
                    continue
                if not math.isfinite(bd_val) or bd_val < 0.0:
                    errors.append(f"{path}: exit phase invalid {bd_key}={bd_val!r}")
        if "raw_abs_packets" not in kv:
            errors.append(f"{path}: exit phase missing raw_abs_packets")
        else:
            try:
                abs_pkts = int(kv["raw_abs_packets"])
            except ValueError:
                errors.append(f"{path}: exit phase invalid raw_abs_packets={kv['raw_abs_packets']!r}")
            else:
                if abs_pkts < 0:
                    errors.append(f"{path}: exit phase raw_abs_packets={abs_pkts} < 0")
                if min_raw_abs_packets is not None and abs_pkts < min_raw_abs_packets:
                    errors.append(f"{path}: raw_abs_packets={abs_pkts} < min_raw_abs_packets={min_raw_abs_packets}")
        if "raw_rel_packets" not in kv:
            errors.append(f"{path}: exit phase missing raw_rel_packets")
        else:
            try:
                rel_pkts = int(kv["raw_rel_packets"])
            except ValueError:
                errors.append(f"{path}: exit phase invalid raw_rel_packets={kv['raw_rel_packets']!r}")
            else:
                if rel_pkts < 0:
                    errors.append(f"{path}: exit phase raw_rel_packets={rel_pkts} < 0")
                if min_raw_rel_packets is not None and rel_pkts < min_raw_rel_packets:
                    errors.append(f"{path}: raw_rel_packets={rel_pkts} < min_raw_rel_packets={min_raw_rel_packets}")
        if "raw_device_handles" not in kv:
            errors.append(f"{path}: exit phase missing raw_device_handles")
        else:
            handles = str(kv["raw_device_handles"])
            if not handles or not RAW_HANDLE_LIST_RE.match(handles):
                errors.append(f"{path}: exit phase invalid raw_device_handles={handles!r}")
            elif require_raw_device_handles and handles == "none":
                errors.append(f"{path}: exit phase raw_device_handles='none' but real device handle required")
        if "max_look_delta_rad" not in kv:
            errors.append(f"{path}: exit phase missing max_look_delta_rad")
        else:
            try:
                max_look = float(kv["max_look_delta_rad"])
            except ValueError:
                errors.append(f"{path}: exit phase invalid max_look_delta_rad={kv['max_look_delta_rad']!r}")
            else:
                if not math.isfinite(max_look) or max_look < 0.0:
                    errors.append(f"{path}: exit phase invalid max_look_delta_rad={max_look!r}")
                if min_max_look_delta_rad is not None and max_look < min_max_look_delta_rad:
                    errors.append(
                        f"{path}: max_look_delta_rad={max_look:.4f} < min_max_look_delta_rad={min_max_look_delta_rad:.4f}"
                    )
                if max_max_look_delta_rad is not None and max_look > max_max_look_delta_rad:
                    errors.append(
                        f"{path}: max_look_delta_rad={max_look:.4f} > max_max_look_delta_rad={max_max_look_delta_rad:.4f}"
                    )

    return errors


def check_failure_log(
    path: pathlib.Path,
    stderr_path: Optional[pathlib.Path],
    expect_error_phase: Optional[str],
    expect_error_message: Optional[str] = None,
) -> List[str]:
    errors: List[str] = []
    try:
        events = parse_startup_log(path)
    except ValueError as exc:
        return [str(exc)]

    start_ok = any(e["phase"] == "start" and e["status"] == "ok" for e in events)
    if not start_ok:
        errors.append(f"{path}: failure log missing phase=start status=ok")

    non_exit_errors = [e for e in events if e["phase"] != "exit" and e["status"] == "error"]
    if not non_exit_errors:
        errors.append(f"{path}: failure log has no non-exit phase with status=error")
    elif expect_error_phase and not any(e["phase"] == expect_error_phase for e in non_exit_errors):
        got_phases = [str(e["phase"]) for e in non_exit_errors]
        errors.append(f"{path}: expected error phase={expect_error_phase}, got {got_phases}")
    else:
        if not any("error" in e["kv"] and str(e["kv"]["error"]) for e in non_exit_errors):  # type: ignore[operator,index]
            errors.append(f"{path}: error phase missing non-empty error= detail")
        dialog_msgs = [str(e["kv"].get("dialog_message", "")) for e in non_exit_errors if e["kv"].get("dialog_message")]  # type: ignore[union-attr]
        if not dialog_msgs:
            errors.append(f"{path}: error phase missing non-empty dialog_message= detail")
        elif expect_error_message:
            needle = expect_error_message.lower()
            if not any(needle in dm.lower() for dm in dialog_msgs):
                errors.append(
                    f"{path}: dialog_message missing expected text {expect_error_message!r} (got {dialog_msgs!r})"
                )

    exit_events = [e for e in events if e["phase"] == "exit"]
    if not exit_events:
        errors.append(f"{path}: failure log missing phase=exit")
    else:
        last_exit = exit_events[-1]
        kv = last_exit["kv"]
        assert isinstance(kv, dict)
        if last_exit["status"] != "error":
            errors.append(f"{path}: failure log exit status should be 'error', got {last_exit['status']!r}")
        if "exit_code" not in kv or int(kv["exit_code"]) == 0:
            errors.append(f"{path}: failure log exit_code must be non-zero, got {kv.get('exit_code')!r}")
        if "frames_rendered" not in kv or int(kv["frames_rendered"]) != 0:
            errors.append(f"{path}: failure log expected frames_rendered=0, got {kv.get('frames_rendered')!r}")

    if stderr_path is not None and stderr_path.is_file():
        err_txt = stderr_path.read_text(encoding="utf-8", errors="replace")
        if "Fatal startup error" not in err_txt and "fatal:" not in err_txt.lower():
            errors.append(f"{stderr_path}: expected fatal startup error diagnostic on stderr")
        if expect_error_message and expect_error_message.lower() not in err_txt.lower():
            errors.append(f"{stderr_path}: stderr missing expected text {expect_error_message!r}")

    return errors


def analyze_bmp(path: pathlib.Path) -> Tuple[int, int, float, float]:
    if not path.is_file():
        raise ValueError(f"BMP file does not exist: {path}")
    data = path.read_bytes()
    if len(data) < 54:
        raise ValueError(f"{path}: BMP too small ({len(data)} bytes)")
    if data[0:2] != b"BM":
        raise ValueError(f"{path}: invalid BMP signature {data[0:2]!r}")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    if dib_size < 40:
        raise ValueError(f"{path}: unsupported DIB header size {dib_size}")
    width = struct.unpack_from("<i", data, 18)[0]
    height = struct.unpack_from("<i", data, 22)[0]
    planes = struct.unpack_from("<H", data, 26)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    compression = struct.unpack_from("<I", data, 30)[0]
    if planes != 1:
        raise ValueError(f"{path}: unsupported BMP planes={planes}")
    if bpp not in (24, 32):
        raise ValueError(f"{path}: unsupported BMP bpp={bpp} (expected 24 or 32)")
    if compression not in (0, 3):
        raise ValueError(f"{path}: unsupported BMP compression={compression} (expected BI_RGB or BI_BITFIELDS)")
    abs_w = abs(width)
    abs_h = abs(height)
    if abs_w <= 0 or abs_h <= 0:
        raise ValueError(f"{path}: invalid BMP dimensions {width}x{height}")

    bytes_per_px = bpp // 8
    row_stride = ((abs_w * bytes_per_px + 3) // 4) * 4
    needed = pixel_offset + row_stride * abs_h
    if len(data) < needed:
        raise ValueError(f"{path}: truncated BMP pixel buffer ({len(data)} < {needed})")

    luma_sum = 0.0
    non_black = 0
    total_px = abs_w * abs_h
    for y in range(abs_h):
        row_start = pixel_offset + y * row_stride
        row = data[row_start : row_start + abs_w * bytes_per_px]
        for x in range(abs_w):
            off = x * bytes_per_px
            b = row[off]
            g = row[off + 1]
            r = row[off + 2]
            luma_sum += 0.2126 * r + 0.7152 * g + 0.0722 * b
            if r + g + b > 12:
                non_black += 1

    return abs_w, abs_h, luma_sum / total_px, non_black / total_px


def check_bmp(path: pathlib.Path, min_luma: float = 8.0, min_non_black: float = 0.05) -> List[str]:
    try:
        w, h, mean_luma, non_black_frac = analyze_bmp(path)
    except ValueError as exc:
        return [str(exc)]
    errors: List[str] = []
    if w < 64 or h < 64:
        errors.append(f"{path}: BMP dimensions too small ({w}x{h})")
    if mean_luma < min_luma:
        errors.append(f"{path}: BMP mean_luma={mean_luma:.2f} < {min_luma:.2f} (looks blank/black)")
    if non_black_frac < min_non_black:
        errors.append(f"{path}: BMP non_black_frac={non_black_frac:.4f} < {min_non_black:.4f}")
    print(f"OK BMP {path.name}: {w}x{h} mean_luma={mean_luma:.2f} non_black_frac={non_black_frac:.4f}")
    return errors


def _write_test_bmp(path: pathlib.Path, w: int, h: int, bgr: Tuple[int, int, int], bpp: int = 24) -> None:
    bytes_per_px = bpp // 8
    row_stride = ((w * bytes_per_px + 3) // 4) * 4
    px = bytearray(row_stride * h)
    b, g, r = bgr
    for y in range(h):
        for x in range(w):
            off = y * row_stride + x * bytes_per_px
            px[off] = b
            px[off + 1] = g
            px[off + 2] = r
            if bytes_per_px == 4:
                px[off + 3] = 255
    file_size = 54 + len(px)
    hdr = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, 54)
    dib = struct.pack("<IiiHHIIiiII", 40, w, h, 1, bpp, 0, len(px), 2835, 2835, 0, 0)
    path.write_bytes(hdr + dib + bytes(px))


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as td:
        d = pathlib.Path(td)

        # Valid startup log
        ok_log = d / "ok.log"
        ok_log.write_text(
            "\n".join(
                [
                    '[+0ms] phase=start status=ok version=3.2.2 mode=play seed=0001',
                    '[+80ms] phase=window status=ok backend=win32 width=1440 height=900 dpi_scale=1.00',
                    '[+150ms] phase=vulkan_instance status=ok api=1.3 validation_requested=1 layers=1',
                    '[+230ms] phase=vulkan_device_enum status=ok index=0 device="llvmpipe" type=cpu api=1.3.0 software=1 queue=1 swapchain=1 vk13=1 eligible=1',
                    '[+240ms] phase=vulkan_device status=ok index=0 selection=auto_ranked device="llvmpipe" driver="Mesa" driver_info="26.3.2"',
                    '[+300ms] phase=swapchain status=ok images=3 present_mode=fifo display_refresh_hz=60',
                    '[+310ms] phase=quality_tier status=ok tier=low source=auto_device device_type=cpu software=1 render_scale_q8=172 scene_width=968 scene_height=605 display_width=1440 display_height=900',
                    '[+350ms] phase=loading_screen status=ok stage=world_genesis progress=15',
                    '[+600ms] phase=loading_screen status=ok stage=audio_banks progress=40',
                    '[+800ms] phase=loading_screen status=ok stage=pbr_atlas progress=85',
                    '[+900ms] phase=first_chunk status=ok chunk=(0,0,0) archetype="Ancient Dungeon"',
                    '[+1200ms] phase=first_frame status=ok frame=1 frames_rendered=1',
                    '[+4000ms] phase=exit status=ok exit_code=0 frames_rendered=120 frame_time_p50_ms=16.250 frame_time_p99_ms=28.500 frame_time_max_ms=34.000 frames_over_100ms=0 chunk_border_crossings=0 chunk_cross_max_ms=0.000 worst_frame_index=17 worst_frame_pass="render_wait_display" sim_steps_20hz=100 sim_input_p50_ms=0.250 sim_movement_p50_ms=0.400 sim_creatures_p50_ms=0.500 sim_world_p50_ms=1.100 sim_audio_p50_ms=0.200 render_record_p50_ms=2.500 render_submit_p50_ms=0.300 render_wait_display_p50_ms=8.000 raw_abs_packets=0 raw_rel_packets=0 raw_device_handles="none" max_look_delta_rad=0.0000 reason="normal_exit"',
                ]
            )
            + "\n",
            encoding="utf-8",
        )
        assert check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True) == []
        assert check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True, expect_tier="low") == []
        assert check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True, expect_tier="low", expect_scene_width=968, expect_scene_height=605) == []
        assert len(check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True, expect_scene_width=1440, expect_scene_height=900)) == 2
        assert len(check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True, expect_tier="high")) == 1
        bad_tier_log = d / "bad_tier.log"
        bad_tier_log.write_text(ok_log.read_text(encoding="utf-8").replace("tier=low", "tier=potato"), encoding="utf-8")
        assert len(check_startup_log(bad_tier_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1
        bad_pm_log = d / "bad_pm.log"
        bad_pm_log.write_text(ok_log.read_text(encoding="utf-8").replace("present_mode=fifo", "present_mode=bogus"), encoding="utf-8")
        assert len(check_startup_log(bad_pm_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1
        no_pm_log = d / "no_pm.log"
        no_pm_log.write_text(ok_log.read_text(encoding="utf-8").replace(" present_mode=fifo", ""), encoding="utf-8")
        assert len(check_startup_log(no_pm_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1
        bad_hz_log = d / "bad_hz.log"
        bad_hz_log.write_text(ok_log.read_text(encoding="utf-8").replace("display_refresh_hz=60", "display_refresh_hz=-1"), encoding="utf-8")
        assert len(check_startup_log(bad_hz_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1
        no_hz_log = d / "no_hz.log"
        no_hz_log.write_text(ok_log.read_text(encoding="utf-8").replace(" display_refresh_hz=60", ""), encoding="utf-8")
        assert len(check_startup_log(no_hz_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1
        no_tier_log = d / "no_tier.log"
        no_tier_log.write_text(
            "\n".join(ln for ln in ok_log.read_text(encoding="utf-8").splitlines() if "phase=quality_tier" not in ln) + "\n",
            encoding="utf-8",
        )
        assert len(check_startup_log(no_tier_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1

        # Loading progress negative checks
        two_prog_log = d / "two_prog.log"
        two_prog_log.write_text(
            "\n".join(ln for ln in ok_log.read_text(encoding="utf-8").splitlines() if "progress=85" not in ln) + "\n",
            encoding="utf-8",
        )
        assert check_startup_log(two_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        flat_prog_log = d / "flat_prog.log"
        flat_prog_log.write_text(
            ok_log.read_text(encoding="utf-8").replace("progress=85", "progress=40"), encoding="utf-8"
        )
        assert check_startup_log(flat_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        dec_prog_log = d / "dec_prog.log"
        dec_prog_log.write_text(
            ok_log.read_text(encoding="utf-8").replace("progress=40", "progress=65").replace("progress=85", "progress=40"),
            encoding="utf-8",
        )
        assert check_startup_log(dec_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        late_prog_lines = [ln for ln in ok_log.read_text(encoding="utf-8").splitlines() if "progress=85" not in ln]
        ff_idx = next(i for i, ln in enumerate(late_prog_lines) if "phase=first_frame" in ln)
        late_prog_lines.insert(ff_idx + 1, '[+1300ms] phase=loading_screen status=ok stage=late progress=85')
        late_prog_log = d / "late_prog.log"
        late_prog_log.write_text("\n".join(late_prog_lines) + "\n", encoding="utf-8")
        assert check_startup_log(late_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        miss_prog_log = d / "miss_prog.log"
        miss_prog_log.write_text(
            ok_log.read_text(encoding="utf-8").replace(" progress=40", ""), encoding="utf-8"
        )
        assert check_startup_log(miss_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        oor_prog_log = d / "oor_prog.log"
        oor_prog_log.write_text(
            ok_log.read_text(encoding="utf-8").replace("progress=85", "progress=105"), encoding="utf-8"
        )
        assert check_startup_log(oor_prog_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)

        # Missing validation layer count must fail when required
        no_layer_log = d / "nolayer.log"
        no_layer_log.write_text(
            ok_log.read_text(encoding="utf-8").replace("layers=1", "layers=0"),
            encoding="utf-8",
        )
        assert len(check_startup_log(no_layer_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True)) == 1

        # Missing device/driver keys in vulkan_device must fail
        no_drv_log = d / "nodrv.log"
        no_drv_log.write_text(
            ok_log.read_text(encoding="utf-8").replace(
                'device="llvmpipe" driver="Mesa" driver_info="26.3.2"', 'name="llvmpipe"'
            ),
            encoding="utf-8",
        )
        assert len(check_startup_log(no_drv_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000)) == 2

        # Missing vulkan_device_enum must fail
        no_enum_log = d / "no_enum.log"
        no_enum_log.write_text(
            "\n".join(ln for ln in ok_log.read_text(encoding="utf-8").splitlines() if "phase=vulkan_device_enum" not in ln) + "\n",
            encoding="utf-8",
        )
        assert any("vulkan_device_enum" in e for e in check_startup_log(no_enum_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000))

        # Missing phase & wrong backend & wrong frame count & too-slow window
        errs = check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES) + ["missing"], "xcb", 0, 200, 99, 50)
        assert len(errs) == 5, errs

        # Missing or invalid raw-input or frame-time fields on exit line must fail
        for field_tok, bad_val in (
            ('frame_time_p50_ms=16.250 ', ""),
            ('frame_time_p99_ms=28.500 ', ""),
            ('frame_time_p50_ms=16.250', 'frame_time_p50_ms=0.000'),
            ('frame_time_p99_ms=28.500', 'frame_time_p99_ms=0.000'),
            ('frame_time_p99_ms=28.500', 'frame_time_p99_ms=10.000'),
            ('frame_time_max_ms=34.000 ', ""),
            ('frame_time_max_ms=34.000', 'frame_time_max_ms=20.000'),
            ('frame_time_max_ms=34.000', 'frame_time_max_ms=nan'),
            ('frames_over_100ms=0 ', ""),
            ('frames_over_100ms=0', 'frames_over_100ms=-1'),
            ('frame_time_p50_ms=16.250', 'frame_time_p50_ms=nan'),
            ('sim_steps_20hz=100 ', ""),
            ('sim_steps_20hz=100', 'sim_steps_20hz=-1'),
            ('sim_world_p50_ms=1.100 ', ""),
            ('sim_world_p50_ms=1.100', 'sim_world_p50_ms=-0.500'),
            ('render_wait_display_p50_ms=8.000', 'render_wait_display_p50_ms=nan'),
            ('raw_abs_packets=0 ', ""),
            ('raw_abs_packets=0', 'raw_abs_packets=-1'),
            ('raw_rel_packets=0 ', ""),
            ('raw_device_handles="none" ', ""),
            ('raw_device_handles="none"', 'raw_device_handles="not_a_handle"'),
            ('max_look_delta_rad=0.0000 ', ""),
            ('max_look_delta_rad=0.0000', 'max_look_delta_rad=nan'),
        ):
            bad_raw_log = d / "bad_raw.log"
            bad_raw_log.write_text(ok_log.read_text(encoding="utf-8").replace(field_tok, bad_val), encoding="utf-8")
            rerrs = check_startup_log(bad_raw_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000)
            assert rerrs, f"Expected failure when replacing {field_tok!r} -> {bad_val!r}"

        # Optional min/require raw-input flags enforce thresholds
        raw_ok_log = d / "raw_ok.log"
        raw_ok_log.write_text(
            ok_log.read_text(encoding="utf-8").replace(
                'raw_abs_packets=0 raw_rel_packets=0 raw_device_handles="none" max_look_delta_rad=0.0000',
                'raw_abs_packets=8 raw_rel_packets=5 raw_device_handles="0x0" max_look_delta_rad=0.2236',
            ),
            encoding="utf-8",
        )
        assert (
            check_startup_log(
                raw_ok_log,
                list(DEFAULT_REQUIRED_PHASES),
                "win32",
                0,
                1,
                120,
                2000,
                True,
                min_raw_abs_packets=7,
                min_raw_rel_packets=5,
                require_raw_device_handles=True,
                min_max_look_delta_rad=0.01,
                max_max_look_delta_rad=0.5,
            )
            == []
        )
        assert len(check_startup_log(ok_log, list(DEFAULT_REQUIRED_PHASES), "win32", 0, 1, 120, 2000, True, 7, 5, True, 0.01, 0.5)) == 4

        # Valid failure log
        fail_log = d / "fail.log"
        fail_log.write_text(
            "\n".join(
                [
                    "[+0ms] phase=start status=ok version=3.2.2 mode=play seed=0001",
                    "[+20ms] phase=window status=ok backend=win32 width=1440 height=900 dpi_scale=1.00",
                    '[+40ms] phase=vulkan_instance status=error error="vkCreateInstance failed (VkResult=-9)" dialog_message="No Vulkan driver was found on this system. Details: vkCreateInstance failed (VkResult=-9)"',
                    '[+42ms] phase=exit status=error exit_code=1 frames_rendered=0 reason="vkCreateInstance failed (VkResult=-9)"',
                ]
            )
            + "\n",
            encoding="utf-8",
        )
        err_txt = d / "fail.stderr"
        err_txt.write_text(
            "[islwe_game] Fatal startup error (vulkan_instance): No Vulkan driver was found on this system.\n",
            encoding="utf-8",
        )
        assert check_failure_log(fail_log, err_txt, "vulkan_instance") == []
        assert check_failure_log(fail_log, err_txt, "vulkan_instance", "No Vulkan driver was found") == []
        assert len(check_failure_log(fail_log, err_txt, "vulkan_instance", "driver version is too old")) == 2
        no_dm_log = d / "fail_no_dm.log"
        no_dm_log.write_text(
            fail_log.read_text(encoding="utf-8").replace(
                ' dialog_message="No Vulkan driver was found on this system. Details: vkCreateInstance failed (VkResult=-9)"',
                "",
            ),
            encoding="utf-8",
        )
        assert len(check_failure_log(no_dm_log, err_txt, "vulkan_instance")) == 1
        bad_err_txt = d / "fail_bad.stderr"
        bad_err_txt.write_text("[islwe_game] Fatal startup error (vulkan_instance): generic error\n", encoding="utf-8")
        assert len(check_failure_log(fail_log, bad_err_txt, "vulkan_instance", "No Vulkan driver was found")) == 1

        # Ok log must NOT pass failure check
        assert check_failure_log(ok_log, None, None)

        # Validation error & smoke stdout guards
        bad_out = d / "out.log"
        bad_out.write_text('{"mode":"smoke","ok":true}\n', encoding="utf-8")
        bad_err = d / "err.log"
        bad_err.write_text("[VK_VALIDATION_ERROR] VUID-vkQueueSubmit2-semaphore-03868\n", encoding="utf-8")
        gerrs = check_text_guards(bad_out, bad_err, True, True)
        assert len(gerrs) == 3, gerrs

        clean_out = d / "clean.out"
        clean_out.write_text("", encoding="utf-8")
        clean_err = d / "clean.err"
        clean_err.write_text("[Procedural Dungeons] platform_backend=win32 dpi_scale=1\n", encoding="utf-8")
        assert check_text_guards(clean_out, clean_err, True, True, "win32") == []
        # Wrong backend line on stderr must fail
        assert len(check_text_guards(clean_out, clean_err, True, True, "xcb")) == 1
        # Empty stderr must fail when backend is expected
        empty_err = d / "empty.err"
        empty_err.write_text("", encoding="utf-8")
        assert len(check_text_guards(clean_out, empty_err, True, True, "win32")) == 1

        # BMP checks (valid 24bpp, valid 32bpp, black 24bpp)
        good24 = d / "good24.bmp"
        _write_test_bmp(good24, 64, 64, (80, 120, 160), bpp=24)
        assert check_bmp(good24) == []
        good32 = d / "good32.bmp"
        _write_test_bmp(good32, 64, 64, (90, 90, 90), bpp=32)
        assert check_bmp(good32) == []
        black24 = d / "black24.bmp"
        _write_test_bmp(black24, 64, 64, (1, 1, 1), bpp=24)
        assert len(check_bmp(black24)) == 2

    print("OK: verify_packaged_launch.py self-test passed.")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify packaged islwe_game startup logs and screenshots.")
    ap.add_argument("--self-test", action="store_true", help="Run internal unit tests and exit")
    ap.add_argument("--check-log", type=pathlib.Path, help="Verify a successful startup.log")
    ap.add_argument("--check-failure-log", type=pathlib.Path, help="Verify a forced-failure startup.log")
    ap.add_argument("--stderr-log", type=pathlib.Path, help="Optional stderr capture file")
    ap.add_argument("--stdout-log", type=pathlib.Path, help="Optional stdout capture file")
    ap.add_argument("--check-bmp", type=pathlib.Path, help="Verify a captured BMP screenshot is non-black")
    ap.add_argument("--expect-backend", type=str, help="Expected window backend (win32, xcb, wayland, offscreen)")
    ap.add_argument("--expect-exit-code", type=int, default=0, help="Expected exit code in startup.log")
    ap.add_argument("--expect-error-phase", type=str, help="Expected non-exit error phase for --check-failure-log")
    ap.add_argument(
        "--expect-error-message",
        type=str,
        help="Expected case-insensitive substring in dialog_message= and stderr for --check-failure-log",
    )
    ap.add_argument("--min-frames", type=int, help="Minimum frames_rendered in exit line")
    ap.add_argument("--exact-frames", type=int, help="Exact frames_rendered in exit line")
    ap.add_argument("--max-window-ms", type=int, help="Maximum allowed timestamp (ms) for phase=window status=ok")
    ap.add_argument("--require-phases", type=str, help="Comma-separated list of required phases")
    ap.add_argument("--forbid-validation-errors", action="store_true", help="Fail on Vulkan validation errors")
    ap.add_argument(
        "--require-validation-layer",
        action="store_true",
        help="Require phase=vulkan_instance status=ok to report layers>=1",
    )
    ap.add_argument("--forbid-smoke-stdout", action="store_true", help='Fail if stdout contains "mode":"smoke"')
    ap.add_argument("--min-raw-abs-packets", type=int, help="Minimum raw_abs_packets on exit line")
    ap.add_argument("--min-raw-rel-packets", type=int, help="Minimum raw_rel_packets on exit line")
    ap.add_argument(
        "--require-raw-device-handles", action="store_true", help="Fail if raw_device_handles on exit line is 'none'"
    )
    ap.add_argument("--min-max-look-delta-rad", type=float, help="Minimum max_look_delta_rad on exit line")
    ap.add_argument("--max-max-look-delta-rad", type=float, help="Maximum max_look_delta_rad on exit line")
    ap.add_argument(
        "--expect-tier",
        type=str,
        choices=VALID_QUALITY_TIERS,
        help="Expected quality tier in phase=quality_tier status=ok",
    )
    ap.add_argument("--expect-scene-width", type=int, help="Expected scene_width in phase=quality_tier status=ok")
    ap.add_argument("--expect-scene-height", type=int, help="Expected scene_height in phase=quality_tier status=ok")
    args = ap.parse_args(argv)

    if args.self_test:
        return run_self_test()

    if not args.check_log and not args.check_failure_log and not args.check_bmp:
        ap.error("Specify at least one of --self-test, --check-log, --check-failure-log, or --check-bmp")

    errors: List[str] = []
    if args.check_log:
        req = (
            [p.strip() for p in args.require_phases.split(",") if p.strip()]
            if args.require_phases
            else list(DEFAULT_REQUIRED_PHASES)
        )
        errors.extend(
            check_startup_log(
                args.check_log,
                req,
                args.expect_backend,
                args.expect_exit_code,
                args.min_frames,
                args.exact_frames,
                args.max_window_ms,
                args.require_validation_layer,
                args.min_raw_abs_packets,
                args.min_raw_rel_packets,
                args.require_raw_device_handles,
                args.min_max_look_delta_rad,
                args.max_max_look_delta_rad,
                args.expect_tier,
                expect_scene_width=args.expect_scene_width,
                expect_scene_height=args.expect_scene_height,
            )
        )
    if args.check_failure_log:
        errors.extend(
            check_failure_log(
                args.check_failure_log, args.stderr_log, args.expect_error_phase, args.expect_error_message
            )
        )
    if args.stdout_log or args.stderr_log:
        backend_guard = args.expect_backend if args.check_log else None
        errors.extend(
            check_text_guards(
                args.stdout_log,
                args.stderr_log,
                args.forbid_validation_errors,
                args.forbid_smoke_stdout,
                backend_guard,
            )
        )
    if args.check_bmp:
        errors.extend(check_bmp(args.check_bmp))

    if errors:
        for e in errors:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1
    print("OK: packaged launch verification passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
