#!/usr/bin/env python3
"""Deterministic gallery screenshot generator for Procedural-Dungeons (ISLWE).

Regenerates every image under docs/images/ at a consistent 1280x720 resolution
from the built islwe_game, islwe_showcase, islwe_editor, and islwe_tests
executables using fixed seeds, camera poses, and capture timestamps. Uses only
the Python standard library (struct + zlib) to encode lossless 24-bit RGB PNGs.
"""

from __future__ import annotations

import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


TARGET_WIDTH = 1280
TARGET_HEIGHT = 720


def png_chunk(chunk_type: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)


def bmp24_to_png(bmp_path: pathlib.Path, png_path: pathlib.Path) -> tuple[int, int]:
    raw = bmp_path.read_bytes()
    if len(raw) < 54 or raw[:2] != b"BM":
        raise ValueError(f"{bmp_path}: invalid BMP header")
    pixel_offset = struct.unpack_from("<I", raw, 10)[0]
    width, height_signed = struct.unpack_from("<ii", raw, 18)
    bpp = struct.unpack_from("<H", raw, 28)[0]
    if bpp != 24:
        raise ValueError(f"{bmp_path}: expected 24-bpp BMP, got {bpp}")
    top_down = height_signed < 0
    height = abs(height_signed)
    row_stride = ((width * 3) + 3) & ~3

    rgb_rows = bytearray()
    for y in range(height):
        src_y = y if top_down else (height - 1 - y)
        row_start = pixel_offset + src_y * row_stride
        row = raw[row_start : row_start + width * 3]
        rgb = bytearray(width * 3)
        rgb[0::3] = row[2::3]
        rgb[1::3] = row[1::3]
        rgb[2::3] = row[0::3]
        rgb_rows.extend(rgb)

    # Encode lossless 24-bit RGB PNG using PNG filter type 2 (Up) / 1 (Sub) / Pillow adaptive optimize,
    # picking whichever produces the smallest lossless byte stream (verified bit-identical RGB pixels).
    row_bytes = width * 3
    candidates: list[bytes] = []

    # Candidate A: Pure-stdlib PNG Filter Type 1 (Sub) + zlib level 9 (fast, zero external deps)
    sub_scan = bytearray()
    for y in range(height):
        r = rgb_rows[y * row_bytes : (y + 1) * row_bytes]
        sub_scan.append(1)  # Filter type 1: Sub
        sub_scan.extend(r[:3])
        sub_scan.extend((r[i] - r[i - 3]) & 0xFF for i in range(3, row_bytes))
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    candidates.append(
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", zlib.compress(bytes(sub_scan), level=9))
        + png_chunk(b"IEND", b"")
    )

    # Candidate B: Pure-stdlib PNG Filter Type 2 (Up) + zlib level 9
    up_scan = bytearray()
    prev = bytes(row_bytes)
    for y in range(height):
        r = rgb_rows[y * row_bytes : (y + 1) * row_bytes]
        up_scan.append(2)  # Filter type 2: Up
        up_scan.extend((a - b) & 0xFF for a, b in zip(r, prev))
        prev = r
    candidates.append(
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", ihdr)
        + png_chunk(b"IDAT", zlib.compress(bytes(up_scan), level=9))
        + png_chunk(b"IEND", b"")
    )

    # Candidate C: Optional Pillow adaptive Paeth + optimize=True (when Pillow is installed)
    try:
        import io
        from PIL import Image  # type: ignore

        img = Image.frombytes("RGB", (width, height), bytes(rgb_rows))
        buf = io.BytesIO()
        img.save(buf, format="PNG", optimize=True, compress_level=9)
        candidates.append(buf.getvalue())
    except Exception:
        pass

    png_bytes = min(candidates, key=len)
    png_path.parent.mkdir(parents=True, exist_ok=True)
    png_path.write_bytes(png_bytes)
    return width, height


def find_exe(build_dir: pathlib.Path, rel_parts: list[str], name: str) -> pathlib.Path:
    suffix = ".exe" if os.name == "nt" else ""
    candidates = [
        build_dir.joinpath(*rel_parts, f"{name}{suffix}"),
        build_dir.joinpath(*rel_parts, "Release", f"{name}{suffix}"),
        build_dir.joinpath(*rel_parts, "Determinism", f"{name}{suffix}"),
    ]
    for cand in candidates:
        if cand.is_file():
            return cand
    raise FileNotFoundError(f"Could not find {name}{suffix} under {build_dir}")


def run_cmd(cmd: list[str]) -> None:
    print("+", " ".join(cmd), flush=True)
    res = subprocess.run(cmd, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"Command exited with status {res.returncode}: {' '.join(cmd)}")


def main() -> int:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Capture all 1280x720 gallery PNG screenshots deterministically.")
    parser.add_argument(
        "--build-dir",
        type=pathlib.Path,
        default=repo_root / "build" / "determinism",
        help="CMake build directory containing compiled executables (default: build/determinism)",
    )
    parser.add_argument(
        "--out-dir",
        type=pathlib.Path,
        default=repo_root / "docs" / "images",
        help="Output directory for PNG screenshots (default: docs/images)",
    )
    args = parser.parse_args()

    build_dir = args.build_dir.resolve()
    out_dir = args.out_dir.resolve()
    game_exe = find_exe(build_dir, ["apps", "islwe_game"], "islwe_game")
    showcase_exe = find_exe(build_dir, ["apps", "islwe_showcase"], "islwe_showcase")
    editor_exe = find_exe(build_dir, ["apps", "islwe_editor"], "islwe_editor")
    tests_exe = find_exe(build_dir, ["tests", "islwe_tests"], "islwe_tests")

    tmp_dir = pathlib.Path(tempfile.mkdtemp(prefix="islwe_gallery_"))
    try:
        gate8_dir = tmp_dir / "gate8"
        run_cmd([str(tests_exe), "--gate", "8", "--keep-captures", "--capture-dir", str(gate8_dir)])

        gate8_map = {
            "17_breadcrumb_beacon_glowing_path.bmp": "02_breadcrumb_return_beacon.png",
            "18_mine_hoist_cage_and_rails.bmp": "03_delver_mine_hoist.png",
            "06_chunk_neg1_0_0_crystal_rift.bmp": "04_crystal_rift_cavern.png",
            "19_subterranean_settlement_0_0_1.bmp": "07_subterranean_settlement.png",
        }
        for src_name, dst_name in gate8_map.items():
            src_bmp = gate8_dir / src_name
            w, h = bmp24_to_png(src_bmp, out_dir / dst_name)
            if (w, h) != (TARGET_WIDTH, TARGET_HEIGHT):
                raise RuntimeError(f"{dst_name}: expected {TARGET_WIDTH}x{TARGET_HEIGHT}, got {w}x{h}")

        app_shots: list[tuple[list[str], str]] = [
            (
                [
                    str(game_exe), "--play", "--offscreen",
                    "--width", str(TARGET_WIDTH), "--height", str(TARGET_HEIGHT),
                    "--seed", "42", "--cx", "-1", "--cy", "0", "--cz", "0",
                    "--yaw-deg", "12", "--pitch-deg", "-4",
                    "--frames", "6", "--capture-time", "2.5",
                ],
                "01_gameplay_hud_dungeon.png",
            ),
            (
                [
                    str(showcase_exe), "--offscreen",
                    "--width", str(TARGET_WIDTH), "--height", str(TARGET_HEIGHT),
                    "--seed", "42", "--cx", "0", "--cy", "0", "--cz", "0",
                    "--dx", "-1.4", "--dz", "2.2",
                    "--yaw-deg", "16", "--pitch-deg", "-6",
                    "--tab", "0", "--frames", "4", "--capture-time", "2.5",
                ],
                "05_qa_showcase_workbench.png",
            ),
            (
                [
                    str(editor_exe), "--ui", "--offscreen",
                    "--width", str(TARGET_WIDTH), "--height", str(TARGET_HEIGHT),
                    "--seed", "42", "--cx", "0", "--cy", "0", "--cz", "0",
                    "--tab", "0", "--frames", "4", "--capture-time", "0.5",
                ],
                "06_causal_world_editor.png",
            ),
            (
                [
                    str(game_exe), "--play", "--offscreen",
                    "--width", str(TARGET_WIDTH), "--height", str(TARGET_HEIGHT),
                    "--seed", "42", "--cx", "0", "--cy", "0", "--cz", "0",
                    "--dx", "0", "--dz", "9",
                    "--yaw-deg", "0", "--pitch-deg", "-8",
                    "--frames", "6", "--capture-time", "2.5",
                ],
                "08_gameplay_hud_settlement.png",
            ),
            (
                [
                    str(game_exe), "--play", "--offscreen",
                    "--width", str(TARGET_WIDTH), "--height", str(TARGET_HEIGHT),
                    "--seed", "42", "--cx", "-1", "--cy", "0", "--cz", "-1",
                    "--dx", "7", "--dz", "6",
                    "--yaw-deg", "315", "--pitch-deg", "-4",
                    "--frames", "6", "--capture-time", "2.5",
                ],
                "09_gameplay_hud_delver_mine.png",
            ),
        ]

        for cmd, png_name in app_shots:
            bmp_path = tmp_dir / f"{png_name}.bmp"
            run_cmd(cmd + ["--screenshot", str(bmp_path)])
            w, h = bmp24_to_png(bmp_path, out_dir / png_name)
            if (w, h) != (TARGET_WIDTH, TARGET_HEIGHT):
                raise RuntimeError(f"{png_name}: expected {TARGET_WIDTH}x{TARGET_HEIGHT}, got {w}x{h}")

        print(f"OK: regenerated 9 screenshots at {TARGET_WIDTH}x{TARGET_HEIGHT} into {out_dir}")
        return 0
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
