#!/usr/bin/env python3
"""bmp2png.py <folder>: makes each 24-bit BMP of a folder a PNG"""
import pathlib, struct, sys, zlib
for f in sorted(pathlib.Path(sys.argv[1]).glob("*.bmp")):
    b = f.read_bytes(); off, = struct.unpack_from("<I", b, 10); w, h = struct.unpack_from("<ii", b, 18); up = h > 0; h = abs(h)
    step = (w * 3 + 3) & ~3; rows = []
    for y in range(h):
        r = bytearray(b[off + (h - 1 - y if up else y) * step:][:w * 3]); r[0::3], r[2::3] = r[2::3], r[0::3]; rows.append(b"\0" + bytes(r))
    def part(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    f.with_suffix(".png").write_bytes(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(b"".join(rows), 6)) + part(b"IEND", b"")); f.unlink()
