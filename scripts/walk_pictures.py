#!/usr/bin/env python3
"""Takes the eight pictures of a release, from the same places each time.

  walk_pictures.py <islwe_game> <folder>

The places are the middles of parts of three worlds. A new kind of world has other rock there, and the picture shows it.
Needs Pillow (`python3-pil`).
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image  # type: ignore

# Name, seed, chunk, the way one looks in degrees from the north over the east, and more options of the game
PLACES: list[tuple[str, int, str, int, list[str]]] = [
    ("1-start-42", 42, "0 0 0", 90, []),
    ("2-start-777", 777, "0 0 0", 180, []),
    ("3-start-2026", 2026, "0 0 0", 0, []),
    ("4-dungeon", 42, "-1 0 0", 90, []),
    ("5-mine", 42, "0 0 -2", 270, []),
    ("6-cavern", 42, "0 0 -1", 180, []),
    ("7-cavern-lamp-off", 42, "0 0 -1", 180, ["--lamp-off"]),
    ("8-great-cavern", 42, "-30 56 101", 270, []),
]


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    game, folder = Path(argv[1]).resolve(), Path(argv[2])
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        for name, seed, chunk, yaw, more in PLACES:
            bmp = Path(temp) / f"{name}.bmp"
            command = [str(game), "--play", "--offscreen", "--seed", str(seed), "--chunk3", *chunk.split(), "--yaw-deg", str(yaw),
                       "--pitch-deg", "-3", "--width", "1280", "--height", "720", "--frames", "6",
                       "--capture-time", "2.5", "--quality", "high", "--screenshot", str(bmp), *more]
            subprocess.run(command, check=True, stdout=subprocess.DEVNULL, timeout=600)
            Image.open(bmp).convert("RGB").save(folder / f"{name}.jpg", quality=88, subsampling=0, optimize=True)
            print(f"{name}: seed {seed}, chunk {chunk}, {yaw} degrees")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
