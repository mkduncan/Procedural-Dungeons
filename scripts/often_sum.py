"""Adds up the lines of often2.py: most worlds must have been saved, and every save must go on alike."""
import re
import sys

worlds = [0, 0, 0, 0, 0]
for path in sys.argv[1:]:
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"\[OFTEN\] seed \d+: (\d+) saves.*; (\d+) taken up, (\d+) the same moment, (\d+) took the same", line)
            if m:
                worlds = [worlds[0] + 1] + [a + int(b) for a, b in zip(worlds[1:], m.groups())]
print("[SUM] worlds, saves, taken up, same moment, same steps:", *worlds)
sys.exit(0 if worlds[0] >= 12 and worlds[1] == worlds[2] == worlds[3] == worlds[4] >= 2000 else 1)
