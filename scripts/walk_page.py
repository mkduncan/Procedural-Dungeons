#!/usr/bin/env python3
"""Keeps the figures of each release in docs/walk/ and puts them into its page.

  walk_page.py keep <version> <folder of walks> <census.jsonl> [<folder of other walks>]
      Keeps the walks in 42, 777 and 2026 (`walk-<world>-first/walk.json`) without their notes, and what the census says,
      in docs/walk/<version>/. The other walks give the memory, where the long ones did not run on the release itself.
  walk_page.py write    puts the figures of all kept releases into docs/walk/README.md
  walk_page.py check    fails when the page does not show what is kept

docs/walk/<version>/release.json is written by hand: `from_the_code` holds what no instrument measures, `runs` says how the
figures came about, and `pictures` holds words for a picture that differ from PLACES.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import walk_report as report

FOLDER = Path(__file__).resolve().parent.parent / "docs" / "walk"
WORLDS = (42, 777, 2026)
PLACES = {
    "1-start-42": "World 42, where one begins",
    "2-start-777": "World 777, where one begins",
    "3-start-2026": "World 2026, where one begins",
    "4-dungeon": "World 42, a dungeon",
    "5-mine": "World 42, a mine",
    "6-cavern": "World 42, a natural cavern",
    "7-cavern-lamp-off": "The same place with the lamp off",
    "8-great-cavern": "World 42, in the nearest great cavern",
}


def spread(values: list[float], unit: str = "", digits: int = 0) -> str:
    low, high = f"{min(values):.{digits}f}", f"{max(values):.{digits}f}"
    return f"{low}{unit}" if low == high else f"{low} to {high}{unit}"


class Release:
    def __init__(self, folder: Path) -> None:
        self.version = folder.name
        self.walks = [report.load(str(folder / f"walk-{world}.json")) for world in WORLDS]
        self.census = report.load(str(folder / "census.json"))
        self.by_hand = report.load(str(folder / "release.json"))

    def rows(self) -> list[tuple[str, str]]:
        walks, worlds = self.walks, self.census["rows"]

        def both(walk: dict, *path: str) -> int:
            """A figure over the paced and the settled part"""
            total = 0
            for part in ("paced", "settled"):
                at = walk[part]
                for name in path:
                    at = at[name]
                total += at
            return total

        def each(figure) -> str:  # type: ignore[no-untyped-def]
            return "; ".join(str(figure(w)) for w in walks)

        dark = [w["lamp_off"] for w in walks if w["lamp_off"]["pictures"]]
        echo = [e[k] / 1000 for w in walks for e in w["echo"].values() if e["looks"] for k in ("least_milli", "most_milli")]
        ends = [w["memory"][-1] for w in walks]
        built = "; ".join(f"{k} {worlds[k + 's'].split('at most ')[1].split(';')[0]}" for k in ("dungeon", "mine", "settlement") if k + "s" in worlds)
        out = [
            ("Parts of the world that are solid rock", worlds["blocks that are solid rock"]),
            ("Longest way without a chamber 12 m wide",
             f"{worlds['longest way without a chamber 12 m wide']} in all worlds of the census; "
             f"{spread([w['way']['longest_without_a_hall_mm'] / 1000 for w in walks], ' m')} on the walk"),
            ("Heights of floors", f"{worlds['floor within 0.75 m of that height']} of all floor lies within 0.75 m of one height in its part, "
             f"{worlds['commonest height of a floor in its block']} over its lower edge"),
            ("Farthest rock in the picture", spread([w["settled"]["pictures"]["farthest_seen_mm"] / 1000 for w in walks], " m")
             if all("farthest_seen_mm" in w["settled"]["pictures"] for w in walks) else "to be measured again"),
            ("Light with the lamp off", f"the darkest picture has {spread([d['least_mean_milli'] / 1000 for d in dark])} of 255 on average, and "
             f"{min(d['least_lit_share_milli'] for d in dark) / 10:.1f} % of it is not black" if dark else "-"),
            ("Nearest great cavern", worlds["nearest great cavern"]),
            ("Largest dungeon, mine and settlement in one part of the world", built),
            ("Persons, their names and their sentences",
             f"{spread([w['met']['persons'] for w in walks])} met on the walk, with {spread([w['met']['names'] for w in walks])} names and "
             f"{spread([w['met']['sentences'] for w in walks])} sentences; in all worlds of the census together "
             f"{worlds['different names and sentences, in all worlds together']}"),
            ("Echo, in narrow passages and in halls", spread(echo, " s", 2)),
            ("Bodies that do not look where they go",
             spread([100 * both(w, "bodies", "front_differs_over_10_degrees") / both(w, "bodies", "steps") for w in walks], " % of their steps", 1)),
            ("Bodies that jump between two frames",
             spread([100 * both(w, "bodies", "frames_with_a_jump") / both(w, "bodies", "frames") for w in walks], " % of their frames", 1)),
            ("Frames with a part of the world missing in view, in the first 630 s",
             spread([100 * w["paced"]["chunks"]["frames_with_a_missing_chunk"] / w["paced"]["frames"] for w in walks], " %", 1)),
            ("Frames without the part around the player, in the first 630 s", each(lambda w: w["paced"]["chunks"]["missing_around_the_player"])),
            ("Pictures with a hole in the world, of one pixel or more",
             f"{each(lambda w: both(w, 'pictures', 'with_clear_pixels'))} of {walks[0]['paced']['pictures']['pictures'] + walks[0]['settled']['pictures']['pictures']}; "
             "the largest hole takes " + each(lambda w: f"{100 * max(w[p]['pictures']['most_clear_pixels'] for p in ('paced', 'settled')) / (1280 * 720):.0f} %") + " of its picture"),
            ("Roofs that fall as soon as they are there", each(lambda w: f"{w['rock']['fell_when_they_joined']} of {w['rock']['spans']}")),
            ("Heaps of rock that hang in the air", each(lambda w: f"{w['rock']['heaps_in_the_air']} of {w['rock']['heaps']}")),
            ("Things in the air", each(lambda w: sum(w["rock"]["things_in_the_air"].values()))),
            ("Places where one walks through something drawn", each(lambda w: sum(w["paced"]["walked_through"].values()) + sum(w["settled"]["walked_through"].values()))),
            ("Places where nothing drawn stops one", each(lambda w: both(w, "stopped_by_nothing_drawn"))),
            ("Memory", f"{spread([e['mib'] for e in ends], ' MiB')} after {spread([e['step'] / 1200 for e in ends])} minutes, "
             f"{spread([report.memory_growth(w, 6000, e['step']) for w, e in zip(walks, ends)])} MiB more each minute"),
        ]
        return out + [(k, f"{v} *(from the code)*") for k, v in self.by_hand.get("from_the_code", {}).items()]


def side_by_side(head: str, names: list[str], columns: list[dict[str, str]]) -> str:
    lines = [f"| {head} | " + " | ".join(names) + " |", "|---|" + "---|" * len(columns)]
    lines += [f"| {k} | " + " | ".join(c.get(k, "-") for c in columns) + " |" for k in dict.fromkeys(k for c in columns for k in c)]
    return "\n".join(lines)


def parts(folder: Path) -> dict[str, str]:
    """What stands between the marks of the page"""
    versions = sorted((p.parent for p in folder.glob("*/release.json")), key=lambda p: [int(n) for n in p.name.split(".")])
    releases = [Release(p) for p in versions]
    names = [r.version for r in releases]
    newest = releases[-1]
    shown = releases[-2:]
    pictures = ["| | " + " | ".join(r.version for r in shown) + " |", "|---|" + "---|" * len(shown)]
    for place, words in PLACES.items():
        cells = []
        for r in shown:
            own = r.by_hand.get("pictures", {}).get(place, words)
            cells.append(f"![{own}]({r.version}/{place}.jpg)" + (f"<br>{own}" if own != words else ""))
        pictures.append(f"| {words} | " + " | ".join(cells) + " |")
    return {
        "figures": side_by_side("What a player meets", names, [dict(r.rows()) for r in releases]),
        "walks": side_by_side(f"{newest.version}, by world", [str(w) for w in WORLDS], [dict(report.rows(w)) for w in newest.walks]),
        "census": side_by_side("What the worlds are like", names, [r.census["rows"] for r in releases]),
        "runs": "\n".join(f"- **{r.version}:** {r.by_hand['runs']}" for r in releases),
        "pictures": "\n".join(pictures),
    }


def filled(page: str, between: dict[str, str]) -> str:
    for name, text in between.items():
        first, last = f"<!-- {name} -->\n", f"<!-- end of {name} -->"
        before, _, rest = page.partition(first)
        _, found, after = rest.partition(last)
        if not found:
            raise SystemExit(f"walk_page.py: the page has no marks for {name}")
        page = f"{before}{first}{text}\n{last}{after}"
    return page


def keep(version: str, walks: Path, census: Path, others: Path | None) -> int:
    to = FOLDER / version
    to.mkdir(parents=True, exist_ok=True)
    for world in WORLDS:
        kept = to / f"walk-{world}.json"
        report.keep(str(walks / f"walk-{world}-first" / "walk.json"), str(kept))
        if others:
            walk = report.load(str(kept))
            walk["memory"] = report.load(str(others / f"walk-{world}-first" / "walk.json"))["memory"]
            kept.write_bytes((json.dumps(walk, indent=1, sort_keys=True) + "\n").encode())
    with census.open(encoding="utf-8") as f:
        worlds = [json.loads(line) for line in f if line.strip()]
    (to / "census.json").write_bytes((json.dumps({"rows": dict(report.census_rows(worlds))}, indent=1) + "\n").encode())
    return 0


def main(argv: list[str]) -> int:
    if len(argv) in (5, 6) and argv[1] == "keep":
        return keep(argv[2], Path(argv[3]), Path(argv[4]), Path(argv[5]) if len(argv) == 6 else None)
    if argv[1:] not in (["write"], ["check"]):
        print(__doc__, file=sys.stderr)
        return 2
    page = FOLDER / "README.md"
    now = page.read_bytes().decode("utf-8")
    right = filled(now, parts(FOLDER))
    if argv[1] == "write":
        page.write_bytes(right.encode())
    elif now.replace("\r\n", "\n") != right.replace("\r\n", "\n"):
        print("docs/walk/README.md does not show the figures that are kept beside it: run `python scripts/walk_page.py write`", file=sys.stderr)
        return 1
    print("OK: docs/walk/README.md shows the figures of every release that is kept.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
