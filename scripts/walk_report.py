#!/usr/bin/env python3
"""Reads the reports of `islwe_game --walk` and of `islwe_worldtool census`.

  walk_report.py table <walk.json>...         the figures side by side, as Markdown
  walk_report.py same <a.json> <b.json>       fails when two walks of one seed do not give the same figures
  walk_report.py faults <folder> <fault>...   fails when a fault that was put in on purpose (`--walk-fault`) does not
                                              show against `walk-42-first`; the folder holds one folder for each walk
  walk_report.py steady <walk.json>...        fails when a step takes more than 1.2 times as long in the last five
                                              minutes of a walk as in the first
  walk_report.py notes <walk.json> [<kind>]   what was noted, with its place
  walk_report.py keep <walk.json> <kept.json> the same report without its notes, to keep with a release
  walk_report.py png <folder>                 turns the pictures of a walk into PNG files
  walk_report.py census <census.jsonl>...     what the worlds are like, over all seeds of each file, as Markdown
  walk_report.py light <light.json>...        what the tour of lights measured (`--light-tour`), as Markdown
  walk_report.py home <walk.json>...          fails when `--walk-home` came back in fewer than eight of ten places
"""

from __future__ import annotations

import contextlib
import io
import json
import struct
import sys
import tempfile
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
    if "hung_at_the_rock" in way:
        out.append(("places where the player hangs at the rock and does not fall", str(way["hung_at_the_rock"])))
        if "did_not_get_out" in way:
            out.append(("places that the player did not get out of", str(way["did_not_get_out"])))
        out.append(("without oil for the lamp", share(way["steps_without_oil"], way["steps"]) + " of the way"))
        if "ways_home" in way:
            home = way["ways_home"]
            there = [w for w in home if w["ended"] == "arrived"]
            out.append(("ways back to a lit room without the lamp", f"{len(there)} of {len(home)}"
                        + (f", {min(w['length_dm'] for w in home) / 10:.0f} to {max(w['length_dm'] for w in home) / 10:.0f} m, "
                           f"at most {max(w['seconds'] for w in home)} s, {sum(w['flares'] for w in home)} flares, "
                           f"{sum(w['strikes'] for w in home)} strikes, {sum(w['blind_steps'] for w in home)} steps not seen"
                           if home else "")))
    if "met" in walk:
        met = walk["met"]
        out.append(("longest way without a hall 12 m wide", f"{way['longest_without_a_hall_mm'] / 1000:.0f} m; "
                    f"{way['before_the_first_hall_mm'] / 1000:.0f} m before the first"))
        out.append(("chunks entered, by kind", ", ".join(f"{k} {v}" for k, v in sorted(met.get("chunks", {}).items()))))
        out.append(("persons met", f"{met['persons']}, with {met['names']} names and {met['sentences']} sentences; "
                    f"at most {met['most_of_one_name_in_sight']} of one name in sight"))
        spaces = []
        for space, words in (("narrow", "under 4 m wide"), ("hall", "in halls"), ("between", "elsewhere")):
            e = walk["echo"][space]
            if e["looks"]:
                spaces.append(f"{e['least_milli'] / 1000:.2f} to {e['most_milli'] / 1000:.2f} s {words} ({e['looks']} times)")
        out.append(("echo", ", ".join(spaces)))
        dark = walk["lamp_off"]
        if dark["pictures"]:
            out.append(("lamp off: the darkest of the pictures", f"mean {dark['least_mean_milli'] / 1000:.1f} of 255; at least "
                        f"{dark['least_lit_share_milli'] / 10:.1f} % of the pixels not black ({dark['pictures']} pictures)"))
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
                    f"around the player {c['missing_around_the_player']}, vanished {c['vanished']}"
                    + (f"; to the west {c['missing_to_the_west']}, to the east {c['missing_to_the_east']}" if "missing_to_the_west" in c else "")))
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
        if "lights" in f:
            out.append((f"{name}: lights in the picture that come from nothing one can see",
                        f"{f['lights']['without_a_thing']} of {f['lights']['in_view']}"))
            if "appeared" in f["lights"]:
                out.append((f"{name}: lights in view that appear or vanish from one frame to the next",
                            f"{f['lights']['appeared']} appear, {f['lights']['vanished']} vanish"))
        if "looks_around" in f:
            only_drawn = ", ".join(f"{k} {v}" for k, v in sorted(f["drawn_not_solid"].items())) or "none"
            out.append((f"{name}: places solid within 6 m, where nothing is drawn", f"{f['solid_not_drawn']} ({f['looks_around']} looks)"))
            out.append((f"{name}: places drawn within 6 m, where nothing is solid", only_drawn))
        out.append((f"{name}: deaths", str(f["deaths"])))
    out.append(("roofs that fell by themselves", f"{rock['fell_when_they_joined']} when they joined, {rock['fell_later_by_themselves']} later, "
                f"of {rock['spans']}; {rock['fell_near_a_dig']} near a dig"))
    out.append(("heaps of rock in the air", f"{rock['heaps_in_the_air']} of {rock['heaps']}"))
    if "pieces_in_the_air" in rock:
        out.append(("pieces of rock that touch nothing", str(rock["pieces_in_the_air"])))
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
    if len(pace.get("step_us", [])) > 1:
        first, last, times = slower(walk)
        out.append(("a step of the world", f"{first / 1000:.1f} ms in the first five minutes, {last / 1000:.1f} ms in the "
                    f"last ({times:.2f} times as long)"))
    return out


def slower(walk: dict) -> tuple[int, int, float]:
    """How long a step takes in the first five minutes of a walk and in the last, and how many times as long that is."""
    first, last = walk["pace"]["step_us"][0], walk["pace"]["step_us"][-1]
    return first, last, last / max(first, 1)


def steady(paths: list[str]) -> int:
    """After an hour a step may take 1.2 times as long as at the start (docs/walk/README.md)."""
    wrong = 0
    for path in paths:
        first, last, times = slower(load(path))
        wrong += times > 1.2
        print(f"{'OK' if times <= 1.2 else 'SLOWER'}: {path}: {first} us for a step in the first five minutes, {last} in the last, {times:.2f} times as long")
    return 1 if wrong else 0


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
    """All but what follows the clock: how soon a mesh is there in the part at its pace, and how bright a lamp flickers.
    Lamps that flicker and plants that sway follow the clock too, and can move a pixel over a limit: ten of them in a
    walk of an hour (1.4 thousand million pixels) are no difference."""
    x, y = load(a), load(b)
    figures = []
    for walk in (x, y):
        kept = {k: walk[k] for k in ("seed", "fault", "way", "rock", "settled", "met", "echo", "lamp_off") if k in walk}
        kept["lamp_off"] = {k: v for k, v in walk.get("lamp_off", {}).items() if k != "least_mean_milli"}
        kept["paced"] = {"deaths": walk["paced"]["deaths"], "bodies": walk["paced"]["bodies"]}
        figures.append(flat(kept))
    def differs(k: str) -> bool:
        one, other = figures[0].get(k), figures[1].get(k)
        if k.endswith(("clear_pixels", "lines_through_rock")) and isinstance(one, int) and isinstance(other, int):
            return abs(one - other) > 10
        return one != other

    wrong = [k for k in sorted(set(figures[0]) | set(figures[1])) if differs(k)]
    for k in wrong:
        print(f"differs: {k}: {figures[0].get(k)} and {figures[1].get(k)}")
    print(f"{len(figures[0]) - len(wrong)} figures are the same, {len(wrong)} are not")
    return 1 if wrong else 0


# Which figure a fault raises, and by how much at least in five minutes. A name that ends in a dot is a group of figures.
FAULTS = {
    "turned-bodies": (("settled.bodies.wrong_to.n", "settled.bodies.wrong_to.s"), 200),
    "jumping-bodies": (("settled.bodies.frames_with_a_jump",), 10_000),
    "missing-chunk": (("settled.chunks.missing_around_the_player",), 60),
    "weak-roofs": (("rock.fell_when_they_joined", "rock.fell_later_by_themselves"), 20),
    "stone-in-air": (("rock.small_pieces_in_the_air", "rock.heaps_in_the_air"), 2),  # In the mesh, or in the rock
    "paper-wall": (("settled.walked_through.", "settled.drawn_not_solid."), 2),
    "undrawn-wall": (("settled.solid_not_drawn",), 5),
    "light-in-air": (("settled.lights.without_a_thing",), 20),
}


def faults(folder: str, names: list[str]) -> int:
    def value(name: str, figures: tuple[str, ...]) -> int:
        f = flat(load(str(Path(folder) / f"walk-42-{name}" / "walk.json")))
        return sum(int(v) for k, v in f.items() if any(k == g or (g[-1] == "." and k.startswith(g)) for g in figures))  # type: ignore[call-overload]

    missed = 0
    for fault in names:
        figures, least = FAULTS[fault]
        sound, faulty = value("first", figures), value(fault, figures)
        seen = faulty - sound >= least
        missed += not seen
        print(f"{'OK' if seen else 'NOT COUNTED'}: {fault}: {' + '.join(figures)}: {sound} without it, {faulty} with it")
    return 1 if missed else 0


def keep(path: str, kept: str) -> int:
    walk = {k: v for k, v in load(path).items() if k not in ("notes", "notes_of_a_kind")}
    Path(kept).write_bytes((json.dumps(walk, indent=1, sort_keys=True) + "\n").encode())
    return 0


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


def spread(values: list[float], unit: str = "", digits: int = 0) -> str:
    """The middle of the seeds, and the least and the most"""
    v = sorted(values)
    return f"{v[len(v) // 2]:.{digits}f}{unit} ({v[0]:.{digits}f} to {v[-1]:.{digits}f})" if v else "-"


def census_rows(worlds: list[dict]) -> list[tuple[str, str]]:
    def each(f) -> list[float]:  # type: ignore[no-untyped-def]
        return [f(w) for w in worlds]

    out = [("worlds", f"{len(worlds)}, {worlds[0]['blocks']} blocks around the start of each")]
    blocks = sum(w["blocks"] for w in worlds)
    solid = sum(w["solid_blocks"] for w in worlds)
    out.append(("blocks that are solid rock", f"{solid} of {blocks} ({share(solid, blocks)})"))
    out.append(("open share of the rock", spread(each(lambda w: w["open_share_milli"] / 10), " %", 1)))
    out.append(("open space that is under water", spread(each(lambda w: w["under_water_share_milli"] / 10), " %", 1)))
    out.append(("commonest height of a floor in its block", spread(each(lambda w: w["floors"]["commonest_height_mm"] / 1000), " m", 1)))
    out.append(("floor within 0.75 m of that height", spread(each(lambda w: w["floors"]["share_there_milli"] / 10), " %")))
    names = (("to_05", "to 5"), ("to_15", "to 15"), ("to_30", "to 30"), ("to_45", "to 45"), ("steeper", "steeper"))
    out.append(("slopes of the floor, in degrees",
                ", ".join(f"{words} {sum(w['slopes_milli'][k] for w in worlds) / len(worlds) / 10:.0f} %" for k, words in names)))
    out.append(("longest way without a chamber 12 m wide", spread(each(lambda w: w["longest_way_without_chamber_mm"] / 1000), " m")))
    out.append(("way from a floor to the nearest chamber, on average",
                spread([w["way_to_a_chamber_mm"]["mean"] / 1000 for w in worlds if w["way_to_a_chamber_mm"]["mean"] >= 0], " m", 1)))
    chambers = sum(w["blocks_with_chamber"] for w in worlds)
    out.append(("blocks with a chamber", f"{chambers} of {blocks} ({share(chambers, blocks)})"))
    kinds: dict[str, int] = {}
    for w in worlds:
        for k, n in w["kinds"].items():
            kinds[k] = kinds.get(k, 0) + n
    out.append(("kinds of blocks", ", ".join(f"{k} {share(n, blocks)}" for k, n in sorted(kinds.items(), key=lambda kn: -kn[1]))))
    away = [w["nearest_great_cavern"] for w in worlds if "away_mm" in w["nearest_great_cavern"]]
    without = f"; none within 27 regions in {len(worlds) - len(away)} worlds" if len(away) < len(worlds) else ""
    out.append(("nearest great cavern", f"{spread([c['away_mm'] / 1000 for c in away], ' m')}, "
                f"{spread([abs(c['up_mm']) / 1000 for c in away], ' m')} up or down{without}"))
    for kind in ("dungeon", "mine", "settlement"):
        places = [p for w in worlds for p in w["built_places"] if p["kind"] == kind]
        if not places:
            continue
        largest = max(places, key=lambda p: max(p["east_mm"], p["south_mm"]))
        one = max((p for p in places if p["blocks"] == 1), key=lambda p: max(p["east_mm"], p["south_mm"]), default=None)
        size = lambda p: f"{p['east_mm'] / 1000:.0f} x {p['south_mm'] / 1000:.0f} m, {p['up_mm'] / 1000:.0f} m high"
        out.append((f"{kind}s", f"{len(places) / len(worlds):.0f} in each world; in one block at most {size(one) if one else '-'}; "
                    f"with its neighbours at most {size(largest)}, in {largest['blocks']} blocks"))
    if all("light" in w for w in worlds):
        out.append(("floor that no light reaches", spread(each(lambda w: w["light"]["floors_out_of_reach_milli"] / 10), " %")))
        unlit = {}
        for w in worlds:
            for kind, n in w["light"]["blocks"].items():
                have = unlit.setdefault(kind, [0, 0])
                have[0] += n["without_a_light"]
                have[1] += n["all"]
        out.append(("blocks without a light of their own, by kind", ", ".join(f"{k} {share(*n)}" for k, n in sorted(unlit.items()))))
    out.append(("persons", spread(each(lambda w: w["persons"]))))
    out.append(("different names and sentences, in all worlds together",
                f"{len({n for w in worlds for n in w['names']})} and {len({s for w in worlds for s in w['sentences']})}"))
    return out


def census(paths: list[str]) -> int:
    columns = []
    for p in paths:
        with open(p, encoding="utf-8") as f:
            columns.append([json.loads(line) for line in f if line.strip()])
    tables = [dict(census_rows(worlds)) for worlds in columns]
    print("| What the worlds are like | " + " | ".join(w[0].get("version", "-") for w in columns) + " |")
    print("|---|" + "---|" * len(columns))
    for name in dict.fromkeys(name for t in tables for name in t):
        print(f"| {name} | " + " | ".join(t.get(name, "-") for t in tables) + " |")
    return 0


def light_rows(tour: dict) -> list[tuple[str, str]]:
    def points(p: dict) -> str:
        return (f"{p['lit']} of {p['points']} lit ({share(p['lit'], p['points'])}), light {p['mean_micro'] / 1e6:.6f} on average, "
                f"{p['most_micro'] / 1e6:.4f} at most")

    def turned(t: dict) -> str:
        first, last, took = t["made_out_at_once"], t["made_out_in_the_end"], t["took_s"]
        return (f"{first['mean_micro'] / 1e4:.0f} % of what has light can be made out at once, {last['mean_micro'] / 1e4:.0f} % "
                f"({last['least_micro'] / 1e4:.0f} % at least) after {took['mean_micro'] / 1e6:.1f} s ({took['most_micro'] / 1e6:.1f} s at most)")

    places, border, still = tour["places"], tour["both_sides_of_a_border"], tour["in_a_second"]
    rows = [
        ("places looked at without lamp", f"{places['dark']} out of the reach of each light, {places['behind_rock']} behind rock, {places['lit']} in the light"),
        ("points that no light reaches", points(tour["out_of_reach"])),
        ("points behind half a metre of rock or more, from each light in reach", points(tour["behind_rock"])),
        ("points that a light can reach", points(tour["in_reach"])),
        ("lights in the pictures that come from nothing one can see", f"{tour['lights']['without_a_thing']} of {tour['lights']['in_view']}"),
        ("the same wall from both sides of a border between chunks", f"{border['mean_micro'] / 1e4:.1f} % apart on average, "
         f"{border['most_micro'] / 1e4:.1f} % at most ({border['places']} places)"),
        ("change of the light within a second, while nothing moves", f"{still['most_micro'] / 1e4:.1f} % at most ({still['places']} places)"),
    ]
    for key, name in (("turned_from_the_light", "from a fire or a lamp to the dark side of the room"), ("turned_to_the_light", "and back")):
        if key in tour:
            rows.append((name, turned(tour[key])))
    return rows


def light(paths: list[str]) -> int:
    tours = [load(p) for p in paths]
    columns = [dict(light_rows(t)) for t in tours]
    print("| Light, before exposure and tone curve | " + " | ".join(f"{int.from_bytes(bytes.fromhex(t['seed'])[8:], 'little')} ({t['version']})" for t in tours) + " |")
    print("|---|" + "---|" * len(tours))
    for name in columns[0]:
        print(f"| {name} | " + " | ".join(c[name] for c in columns) + " |")
    return 0


def home(paths: list[str]) -> int:
    """Whether somebody without a lamp comes back to a lit room in eight of ten places, in each world."""
    lost = 0
    for path in paths:
        ways = load(path)["way"]["ways_home"]
        there = sum(1 for w in ways if w["ended"] == "arrived")
        good = len(ways) >= 10 and 10 * there >= 8 * len(ways)
        lost += not good
        print(f"{'OK' if good else 'FAIL'}: {path}: back in {there} of {len(ways)} places")
        for w in ways:
            print(f"    {w['length_dm'] / 10:.0f} m from {w['from_m']}: {w['ended']} after {w['seconds']} s, {w['flares']} flares, "
                  f"{w['strikes']} strikes, {w['blind_steps']} steps that it did not see")
    return 1 if lost else 0


def self_test() -> int:
    """A walk as the game writes it, in small: what differs has to be found, and a fault that does not show as well."""
    bodies = {"steps": 1000, "front_differs_over_10_degrees": 900, "unknown_shape": 0, "frames": 3000, "frames_with_a_jump": 900,
              "steps_to": dict.fromkeys(("n", "ne", "e", "se", "s", "sw", "w", "nw"), 125),
              "wrong_to": dict.fromkeys(("n", "ne", "e", "se", "s", "sw", "w", "nw"), 110)}
    part = {"steps": 2400, "frames": 7200, "deaths": 0, "stopped_by_nothing_drawn": 0, "walked_through": {}, "looks_around": 9,
            "solid_not_drawn": 0, "drawn_not_solid": {"built or grown": 2}, "bodies": bodies, "lights": {"in_view": 30, "without_a_thing": 2},
            "pictures": dict.fromkeys(("pictures", "with_clear_pixels", "clear_pixels", "most_clear_pixels", "pixels",
                                       "lines_of_sight", "lines_through_rock", "farthest_drawn_mm", "farthest_seen_mm"), 1),
            "chunks": dict.fromkeys(("frames_with_a_missing_chunk", "missing", "missing_around_the_player", "missing_waits_for_upload",
                                     "missing_in_work", "missing_not_asked_for", "vanished", "longest_gap_frames"), 0)}
    space = {"looks": 3, "least_milli": 4800, "most_milli": 4800}
    walk = {"version": "3.6.0", "seed": "26207e51010000002a00000000000000", "fault": 0, "paced": part, "settled": part,
            "way": dict.fromkeys(("steps", "length_mm", "farthest_from_start_mm", "chunks", "goals", "goals_given_up", "digs",
                                  "longest_without_a_hall_mm", "before_the_first_hall_mm", "hung_at_the_rock", "steps_without_oil"), 1),
            "met": {"persons": 1, "names": 1, "sentences": 1, "most_of_one_name_in_sight": 1, "chunks": {"NaturalCavern": 1}},
            "echo": {"narrow": space, "hall": space, "between": {"looks": 0}}, "lamp_off": {"pictures": 0},
            "rock": {**dict.fromkeys(("spans", "fell_when_they_joined", "fell_later_by_themselves", "fell_near_a_dig", "heaps",
                                      "heaps_in_the_air", "chunks_looked_at_for_parts", "drawn_parts_in_the_air", "pieces_in_the_air", "small_pieces_in_the_air"), 0), "things_in_the_air": {}},
            "memory": [{"step": 0, "mib": 160}, {"step": 1200, "mib": 200}], "notes": [], "notes_of_a_kind": {},
            "pace": {**dict.fromkeys(("paced_steps", "paced_seconds_milli", "first_complete_view_frames", "first_complete_view_ms"), 1),
                     "step_us": [5000, 7000, 6000]}}
    world = {"version": "3.6.0", "blocks": 2, "solid_blocks": 1, "open_share_milli": 140, "under_water_share_milli": 17,
             "floors": {"commonest_height_mm": 10750, "share_there_milli": 660}, "kinds": {"DelverMine": 1, "NaturalCavern": 1},
             "slopes_milli": dict.fromkeys(("to_05", "to_15", "to_30", "to_45", "steeper"), 200), "longest_way_without_chamber_mm": 9000,
             "way_to_a_chamber_mm": {"mean": 4000, "farthest": 9000}, "blocks_with_chamber": 1, "nearest_great_cavern": {"in_27_regions": 0},
             "built_places": [{"kind": "mine", "blocks": 1, "east_mm": 1, "south_mm": 2, "up_mm": 3}], "persons": 3, "names": ["A"],
             "sentences": ["B"],
             "light": {"floors_out_of_reach_milli": 250, "sources": {"fungus": 2}, "blocks": {"DelverMine": {"all": 1, "without_a_light": 1}}}}
    seen = {"points": 200, "lit": 50, "mean_micro": 1500, "most_micro": 20_000}
    apart = {"places": 2, "mean_micro": 30_000, "most_micro": 40_000}
    tour = {"version": "3.8.0", "seed": "26207e51010000002a00000000000000", "places": {"dark": 1, "behind_rock": 2, "lit": 3},
            "lights": {"in_view": 9, "without_a_thing": 4}, "out_of_reach": seen, "behind_rock": seen, "in_reach": seen,
            "both_sides_of_a_border": apart, "in_a_second": apart,
            "turned_from_the_light": {"made_out_at_once": apart, "made_out_in_the_end": {**apart, "least_micro": 20_000}, "took_s": apart}}
    with tempfile.TemporaryDirectory() as temp, contextlib.redirect_stdout(io.StringIO()) as said:
        def write(name: str, value: dict) -> str:
            file = Path(temp) / name / "walk.json"
            file.parent.mkdir(exist_ok=True)
            file.write_text(json.dumps(value), encoding="utf-8")
            return str(file)

        def changed(path: str, value: object) -> dict:
            out = json.loads(json.dumps(walk))
            at = out
            *way, last = path.split("/")
            for k in way:
                at = at[k]  # type: ignore[assignment]
            at[last] = value  # type: ignore[index]
            return out

        first = write("walk-42-first", walk)
        assert table([first]) == 0 and same(first, write("walk-42-again", walk)) == 0
        assert same(first, write("walk-42-again", changed("rock/spans", 1))) == 1, "another number of roofs passed"
        assert same(first, write("walk-42-again", changed("paced/chunks/missing", 5))) == 0, "the speed of the machine counts"
        assert same(first, write("walk-42-again", changed("settled/pictures/clear_pixels", 9))) == 0, "a flicker counts"
        assert same(first, write("walk-42-again", changed("settled/pictures/clear_pixels", 99))) == 1, "a hole passed"
        assert same(first, write("walk-42-again", changed("settled/pictures/lines_through_rock", 9))) == 0, "a plant that sways counts"
        assert same(first, write("walk-42-again", changed("settled/pictures/lines_through_rock", 99))) == 1, "a wall that one sees through passed"
        assert same(first, write("walk-42-again", changed("pace/step_us", [1, 2]))) == 0, "the speed of the machine counts"
        assert steady([first]) == 0 and "1.20 times as long" in said.getvalue()
        assert steady([first, write("walk-42-slower", changed("pace/step_us", [5000, 5000, 6001]))]) == 1, "a slow step passed"
        for fault, path, value in (
            ("turned-bodies", "settled/bodies/wrong_to/n", 900), ("jumping-bodies", "settled/bodies/frames_with_a_jump", 20_000),
            ("missing-chunk", "settled/chunks/missing_around_the_player", 180), ("weak-roofs", "rock/fell_when_they_joined", 50),
            ("stone-in-air", "rock/small_pieces_in_the_air", 4), ("paper-wall", "settled/walked_through/loose thing", 3),
            ("undrawn-wall", "settled/solid_not_drawn", 7), ("light-in-air", "settled/lights/without_a_thing", 24),
        ):
            write(f"walk-42-{fault}", changed(path, value))
        assert faults(temp, list(FAULTS)) == 0, said.getvalue()
        write("walk-42-weak-roofs", walk)
        assert faults(temp, ["weak-roofs"]) == 1, "a fault that does not show passed"
        assert keep(first, str(Path(temp) / "kept.json")) == 0 and same(first, str(Path(temp) / "kept.json")) == 0
        lines = Path(temp) / "census.jsonl"
        lines.write_text((json.dumps(world) + "\n") * 2, encoding="utf-8")
        assert census([str(lines)]) == 0 and "2 of 4 (50.00 %)" in said.getvalue() and "DelverMine 100.00 %" in said.getvalue()
        assert light([write("light", tour)]) == 0 and "50 of 200 lit (25.00 %)" in said.getvalue()
        for arrived, wanted in ((8, 0), (7, 1)):
            ways = [{"length_dm": 700, "from_m": [1, 2, 3], "ended": "arrived" if i < arrived else "too slow", "seconds": 60, "flares": 2,
                     "strikes": 5, "blind_steps": 0} for i in range(10)]
            path = write("home", {**walk, "way": {**walk["way"], "ways_home": ways}})
            assert home([path]) == wanted and table([path]) == 0
    print("OK: walk_report.py self-test passed.")
    return 0


def main(argv: list[str]) -> int:
    if argv[1:] == ["--self-test"]:
        return self_test()
    if len(argv) >= 3 and argv[1] == "table":
        return table(argv[2:])
    if len(argv) == 4 and argv[1] == "same":
        return same(argv[2], argv[3])
    if len(argv) >= 3 and argv[1] == "steady":
        return steady(argv[2:])
    if len(argv) >= 4 and argv[1] == "faults" and set(argv[3:]) <= set(FAULTS):
        return faults(argv[2], argv[3:])
    if len(argv) == 4 and argv[1] == "keep":
        return keep(argv[2], argv[3])
    if len(argv) in (3, 4) and argv[1] == "notes":
        return notes(argv[2], argv[3] if len(argv) == 4 else None)
    if len(argv) == 3 and argv[1] == "png":
        return png(argv[2])
    if len(argv) >= 3 and argv[1] == "census":
        return census(argv[2:])
    if len(argv) >= 3 and argv[1] == "light":
        return light(argv[2:])
    if len(argv) >= 3 and argv[1] == "home":
        return home(argv[2:])
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
