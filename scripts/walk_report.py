#!/usr/bin/env python3
"""Reads the reports of `islwe_game --walk`.

  walk_report.py table <walk.json>...         the figures side by side, as Markdown
  walk_report.py same <a.json> <b.json>       fails when two walks of one seed do not give the same figures
  walk_report.py counted <sound.json> <faulty.json> <figure> <least>
                                              fails when a fault that was put in on purpose does not show
  walk_report.py notes <walk.json> [<kind>]   what was noted, with its place
  walk_report.py png <folder>                 turns the pictures of a walk into PNG files
"""

from __future__ import annotations

import json
import struct
import sys
import zlib
from pathlib import Path


def load(path: str) -> dict:
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def flat(value: object, prefix: str = "") -> dict[str, object]:
    if isinstance(value, dict):
        out: dict[str, object] = {}
        for k, v in value.items():
            out.update(flat(v, f"{prefix}{k}."))
        return out
    return {prefix[:-1]: value}


def share(part: float, whole: float) -> str:
    return f"{100.0 * part / whole:.2f} %" if whole else "-"


def memory_growth(walk: dict, first: int, last: int) -> float:
    """MiB for each minute between two steps"""
    points = [(m["step"], m["mib"]) for m in walk["memory"] if first <= m["step"] <= last]
    if len(points) < 2:
        return 0.0
    return (points[-1][1] - points[0][1]) / ((points[-1][0] - points[0][0]) / 1200.0)


def rows(walk: dict) -> list[tuple[str, str]]:
    out: list[tuple[str, str]] = []
    way, rock = walk["way"], walk["rock"]
    out.append(("way", f"{way['length_mm'] / 1000:.0f} m in {way['steps'] / 1200:.0f} min, {way['chunks']} chunks, "
                f"{way['farthest_from_start_mm'] / 1000:.0f} m from the start, {way['digs']} digs, "
                f"{way['goals_given_up']} of {way['goals'] + way['goals_given_up']} goals given up"))
    for name in ("paced", "settled"):
        f = walk[name]
        if not f["steps"]:
            continue
        c, p, b = f["chunks"], f["pictures"], f["bodies"]
        out.append((f"{name}: frames with a chunk missing in view",
                    f"{c['frames_with_a_missing_chunk']} of {f['frames']} ({share(c['frames_with_a_missing_chunk'], f['frames'])}); "
                    f"longest gap {c['longest_gap_frames']} frames"))
        out.append((f"{name}: chunks missing, by reason",
                    f"upload {c['missing_waits_for_upload']}, in work {c['missing_in_work']}, not asked for {c['missing_not_asked_for']}; "
                    f"around the player {c['missing_around_the_player']}, vanished {c['vanished']}"))
        out.append((f"{name}: clear pixels", f"{p['clear_pixels']} in {p['with_clear_pixels']} of {p['pictures']} pictures, at most "
                    f"{p['most_clear_pixels']} ({share(p['most_clear_pixels'], p['pixels'] / max(p['pictures'], 1))})"))
        out.append((f"{name}: lines of sight that go through rock", f"{p['lines_through_rock']} of {p['lines_of_sight']}"))
        out.append((f"{name}: farthest rock, drawn and seen",
                    f"{p['farthest_drawn_mm'] / 1000:.0f} m, {p['farthest_seen_mm'] / 1000:.0f} m"))
        out.append((f"{name}: front of a body more than 10 degrees off its way",
                    f"{b['front_differs_over_10_degrees']} of {b['steps']} steps ({share(b['front_differs_over_10_degrees'], b['steps'])}), "
                    f"shape unknown {b['unknown_shape']}"))
        ways = ", ".join(f"{w} {share(b['wrong_to'][w], b['steps_to'][w])}" for w in ("n", "ne", "e", "se", "s", "sw", "w", "nw"))
        out.append((f"{name}: the same by way", ways))
        out.append((f"{name}: jumps of bodies between frames", f"{b['frames_with_a_jump']} of {b['frames']}"))
        through = ", ".join(f"{k} {v}" for k, v in sorted(f["walked_through"].items())) or "none"
        out.append((f"{name}: places where one walks through something drawn", through))
        out.append((f"{name}: places where nothing drawn stops one", str(f["stopped_by_nothing_drawn"])))
        out.append((f"{name}: deaths", str(f["deaths"])))
    out.append(("roofs that fell by themselves", f"{rock['fell_when_they_joined']} when they joined, {rock['fell_later_by_themselves']} later, "
                f"of {rock['spans']}; {rock['fell_near_a_dig']} near a dig"))
    out.append(("heaps of rock in the air", f"{rock['heaps_in_the_air']} of {rock['heaps']}"))
    things = ", ".join(f"{k} {v}" for k, v in sorted(rock["things_in_the_air"].items())) or "none"
    out.append(("things in the air", things))
    out.append(("drawn parts in the air", f"{rock['drawn_parts_in_the_air']} in {rock['chunks_looked_at_for_parts']} chunks"))
    if walk["memory"]:
        last = walk["memory"][-1]
        out.append(("memory", f"{walk['memory'][0]['mib']} MiB at first, {last['mib']} MiB at the end, "
                    f"{memory_growth(walk, 6000, last['step']):.1f} MiB a minute after the first five"))
    pace = walk["pace"]
    steps, seconds = pace["paced_steps"], pace["paced_seconds_milli"] / 1000
    out.append(("pace", f"{steps / 20:.0f} s of the game took {seconds:.0f} s; first complete view after "
                f"{pace['first_complete_view_frames']} frames, {pace['first_complete_view_ms'] / 1000:.1f} s"))
    return out


def table(paths: list[str]) -> int:
    walks = [load(p) for p in paths]
    columns = [dict(rows(w)) for w in walks]
    names = list(dict.fromkeys(name for c in columns for name in c))
    print("| What a player meets | " + " | ".join(f"{int.from_bytes(bytes.fromhex(w['seed'])[8:], 'little')} ({w['version']})" for w in walks) + " |")
    print("|---|" + "---|" * len(walks))
    for name in names:
        print(f"| {name} | " + " | ".join(c.get(name, "-") for c in columns) + " |")
    return 0


def same(a: str, b: str) -> int:
    """All but what follows the speed of the machine: how soon a mesh is there in the part at the pace of the clock."""
    x, y = load(a), load(b)
    figures = []
    for walk in (x, y):
        kept = {k: walk[k] for k in ("seed", "fault", "way", "rock", "settled")}
        kept["paced"] = {"deaths": walk["paced"]["deaths"], "bodies": walk["paced"]["bodies"]}
        figures.append(flat(kept))
    wrong = [k for k in sorted(set(figures[0]) | set(figures[1])) if figures[0].get(k) != figures[1].get(k)]
    for k in wrong:
        print(f"differs: {k}: {figures[0].get(k)} and {figures[1].get(k)}")
    print(f"{len(figures[0]) - len(wrong)} figures are the same, {len(wrong)} are not")
    return 1 if wrong else 0


def counted(sound: str, faulty: str, figure: str, least: int) -> int:
    def value(path: str) -> int:
        f = flat(load(path))
        return sum(int(f.get(name, 0)) for name in figure.split("+"))  # type: ignore[call-overload]

    a, b = value(sound), value(faulty)
    print(f"{figure}: {a} without the fault, {b} with it")
    return 0 if b - a >= least else 1


def notes(path: str, kind: str | None) -> int:
    for n in load(path)["notes"]:
        if kind is None or n["kind"] == kind:
            print(f"{n['step']:6d} {n['kind']}: {n['what']} at ({n['x_mm'] / 1000:.2f}, {n['y_mm'] / 1000:.2f}, {n['z_mm'] / 1000:.2f})")
    return 0


def png(folder: str) -> int:
    for bmp in sorted(Path(folder).glob("*.bmp")):
        data = bmp.read_bytes()
        first, width, height = (int.from_bytes(data[at : at + 4], "little") for at in (10, 18, 22))
        line = (width * 3 + 3) // 4 * 4
        if data[:2] != b"BM" or data[28] != 24 or len(data) < first + line * height:
            print(f"{bmp}: not a screenshot of the game", file=sys.stderr)
            return 1
        lines = bytearray()
        for y in reversed(range(height)):
            row = bytearray(data[first + y * line : first + y * line + width * 3])
            row[0::3], row[2::3] = row[2::3], row[0::3]
            lines += b"\0" + row

        def chunk(tag: bytes, body: bytes) -> bytes:
            return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

        header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
        picture = chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(lines), 9)) + chunk(b"IEND", b"")
        bmp.with_suffix(".png").write_bytes(b"\x89PNG\r\n\x1a\n" + picture)
        bmp.unlink()
    return 0


def main(argv: list[str]) -> int:
    if len(argv) >= 3 and argv[1] == "table":
        return table(argv[2:])
    if len(argv) == 4 and argv[1] == "same":
        return same(argv[2], argv[3])
    if len(argv) == 6 and argv[1] == "counted":
        return counted(argv[2], argv[3], argv[4], int(argv[5]))
    if len(argv) in (3, 4) and argv[1] == "notes":
        return notes(argv[2], argv[3] if len(argv) == 4 else None)
    if len(argv) == 3 and argv[1] == "png":
        return png(argv[2])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
