#!/usr/bin/env python3
"""Takes the eight pictures of a release, from the same places each time.

  walk_pictures.py <islwe_game> <folder>

The places are the middles of eight chunks. A new kind of world has other rock there, and the picture shows it.
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

from capture_screenshots import bmp24_to_png

# Name, seed, chunk, the way one looks in degrees from the north over the east, and more options
PLACES: list[tuple[str, int, str, int, list[str]]] = [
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
            command = [str(game), "--play", "--offscreen", "--seed", str(seed), "--chunk3", chunk, "--yaw-deg", str(yaw),
                       "--pitch-deg", "-3", "--width", "1280", "--height", "720", "--frames", "6",
                       "--capture-time", "2.5", "--quality", "high", "--screenshot", str(bmp), *more]
            subprocess.run(command, check=True, stdout=subprocess.DEVNULL, timeout=600)
            bmp24_to_png(bmp, folder / f"{name}.png")
            print(f"{name}: seed {seed}, chunk {chunk}, {yaw} degrees")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
