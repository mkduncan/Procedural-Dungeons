#!/usr/bin/env python3
"""Temporary: find out why the scripted walk's step takes longer in 3.3.2 than before PR #155.

  prepare <tree>   adds a recorded route and a count of the player's distance queries to the benchmark of a source tree
  run              runs the prepared builds in turn and prints one table

Every build walks its own route (as the benchmark does), and also every recorded route: then two builds do the same work
at the same places, and what is left between them is the cost of their code.
"""

from __future__ import annotations

import argparse
import json
import os
import statistics
import subprocess
import sys
from pathlib import Path

PATH_STEP = """
void measure_path_step(runtime::InfiniteWorldStreamer& streamer, PlayState& st) {
    static const char* const out_path = std::getenv("ISLWE_ROUTE_OUT");
    static const char* const in_path = std::getenv("ISLWE_ROUTE_IN");
    static std::ofstream out_file(out_path ? out_path : "", std::ios::trunc);
    static std::ifstream in_file(in_path ? in_path : "");
    const auto& b = streamer.authoritative_character_body();
    if (out_path) {
        out_file << b.pos.x_mm << ' ' << b.pos.y_mm << ' ' << b.pos.z_mm << ' ' << b.vel_mm_s.x << ' ' << b.vel_mm_s.y
                 << ' ' << b.vel_mm_s.z << ' ' << static_cast<int>(b.mode) << ' ' << b.stamina_ticks << ' '
                 << b.pulmonary_o2_ticks << ' ' << b.eye_offset_mm << ' ' << (b.grounded ? 1 : 0) << ' '
                 << std::bit_cast<std::uint32_t>(st.lx) << ' ' << std::bit_cast<std::uint32_t>(st.ly) << ' '
                 << std::bit_cast<std::uint32_t>(st.lz) << '\\n';
    }
    if (in_path) {
        QuantizedWorldPoint pos{};
        Vec3Mm vel{};
        int mode = 0, grounded = 0;
        std::int32_t stamina = 0, o2 = 0, eye = 0;
        std::uint32_t lx = 0u, ly = 0u, lz = 0u;
        if (!(in_file >> pos.x_mm >> pos.y_mm >> pos.z_mm >> vel.x >> vel.y >> vel.z >> mode >> stamina >> o2 >> eye >>
              grounded >> lx >> ly >> lz)) {
            throw std::runtime_error("the recorded route is too short");
        }
        streamer.restore_authoritative_character_body(pos, vel, static_cast<std::uint8_t>(mode), stamina, o2, eye,
                                                      grounded != 0);
        st.lx = std::bit_cast<float>(lx);
        st.ly = std::bit_cast<float>(ly);
        st.lz = std::bit_cast<float>(lz);
    }
}

"""

NEW_FLOOR = """            // Halve down to the millimetre: an interpolated height would depend on ref_y, and a body that stands on
            // it would move up and down for ever.
            std::int64_t rock_y = y;
            std::int64_t void_y = y + 50LL;
            while (void_y - rock_y > 1LL) {
                const std::int64_t mid_y = rock_y + (void_y - rock_y) / 2LL;
                (sdf(Vec3Mm{x, mid_y, z}) <= 0 ? rock_y : void_y) = mid_y;
            }
            if (rock_y <= ref_y + max_up_mm) {
                best_floor = rock_y;
                break;
            }
"""
OLD_FLOOR = """            // Linear integer interpolation of zero-crossing
            const std::int64_t span = prev_d - cur_d;
            const std::int64_t frac = (span > 0) ? ((-cur_d * 50LL) / span) : 25LL;
            const std::int64_t candidate = y + frac;
            if (candidate <= ref_y + max_up_mm) {
                best_floor = candidate;
                break;
            }
"""

FIELDS = (
    "step_p50_us", "step_mean_us", "sim_mean_us", "movement_mean_us", "creatures_mean_us", "world_mean_us",
    "audio_mean_us", "render_mean_us",
)  # fmt: skip


def replace_once(text: str, old: str, new: str, what: str) -> str:
    if text.count(old) != 1:
        raise SystemExit(f"{what}: found {text.count(old)} times")
    return text.replace(old, new)


def prepare(tree: Path, old_floor: bool) -> None:
    main_cpp = tree / "apps/islwe_game/main.cpp"
    text = main_cpp.read_text(encoding="utf-8")
    head, bench = text.split("int run_play_loop_bench(const tools::CliArgs& args) {", 1)
    move = "                f_sim_movement_us += elapsed_since(mv_t0);\n"
    at = bench.index(move) + len(move)
    bench = bench[:at] + "                measure_path_step(streamer, st);\n" + bench[at:]
    means = "    const auto mean_us = [](const std::vector<std::uint64_t>& v) {\n"
    means += "        std::uint64_t sum = 0u;\n        for (const auto x : v) sum += x;\n"
    means += "        return static_cast<std::int64_t>(sum / std::max<std::size_t>(1u, v.size()));\n    };\n"
    for name, vec in (
        ("step", "step_us_samples"), ("sim", "sim_us_samples"), ("movement", "sim_movement_us_samples"),
        ("creatures", "sim_creatures_us_samples"), ("world", "sim_world_us_samples"),
        ("audio", "sim_audio_us_samples"), ("render", "render_record_us_samples"),
    ):  # fmt: skip
        means += f'    out["{name}_mean_us"] = mean_us({vec});\n'
    means += '    out["player_distance_queries"] = static_cast<std::int64_t>(runtime::g_measure_player_queries);\n'
    anchor = '    out["step_p50_us"] ='
    at = bench.index(anchor)
    bench = bench[:at] + means + bench[at:]
    head = replace_once(head, "#include <fstream>\n", "#include <bit>\n#include <fstream>\n#include <stdexcept>\n", "include")
    main_cpp.write_text(
        head + PATH_STEP.lstrip("\n") + "int run_play_loop_bench(const tools::CliArgs& args) {" + bench,
        encoding="utf-8", newline="\n",
    )  # fmt: skip

    header = tree / "libs/L8_runtime/include/infinite_world.hpp"
    text = header.read_text(encoding="utf-8")
    ns = "namespace islwe::runtime {\n"
    at = text.index(ns) + len(ns)
    header.write_text(text[:at] + "\ninline std::uint64_t g_measure_player_queries = 0u;\n" + text[at:], encoding="utf-8", newline="\n")

    player = tree / "libs/L8_runtime/src/infinite_world_physics.cpp"
    text = player.read_text(encoding="utf-8")
    line = "    auto auth_sdf = [&](Vec3Mm p_mm) -> std::int64_t {\n"
    player.write_text(
        replace_once(text, line, line + "        ++g_measure_player_queries;\n", "auth_sdf"), encoding="utf-8", newline="\n"
    )
    if old_floor:
        physics = tree / "libs/L4_physics/src/physics.cpp"
        text = physics.read_text(encoding="utf-8")
        physics.write_text(replace_once(text, NEW_FLOOR, OLD_FLOOR, "floor search"), encoding="utf-8", newline="\n")


def bench(binary: Path, route_out: Path | None = None, route_in: Path | None = None) -> dict:
    env = dict(os.environ)
    if route_out:
        env["ISLWE_ROUTE_OUT"] = str(route_out)
    if route_in:
        env["ISLWE_ROUTE_IN"] = str(route_in)
    cmd = [str(binary), "--play-loop-bench", "--frames", "600", "--seed", "42", "--tier", "low", "--threads", "4"]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False, env=env)
    if res.returncode != 0:
        raise SystemExit(f"{binary} failed ({res.returncode}): {res.stdout}\n{res.stderr}")
    return json.loads(res.stdout.strip().splitlines()[-1])


def run(builds: list[tuple[str, Path]], routes_of: list[str], rounds: int, json_out: Path) -> int:
    routes: dict[str, Path] = {}
    for name in routes_of:
        routes[name] = Path(f"route_{name}.txt").resolve()
        bench(dict(builds)[name], route_out=routes[name])
    cases = [(b, "own") for b, _ in builds] + [(b, r) for r in routes for b, _ in builds]
    results: dict[tuple[str, str], list[dict]] = {c: [] for c in cases}
    for n in range(rounds):
        for case in cases if n % 2 == 0 else reversed(cases):
            b, r = case
            results[case].append(bench(dict(builds)[b], route_in=routes.get(r)))
    print("Medians of", rounds, "runs in turn; times in microseconds per 20 Hz step")
    print("| route | build | " + " | ".join(f.removesuffix("_us") for f in FIELDS) + " | step p50 min..max | queries | digest |")
    print("|---|---|" + "---|" * (len(FIELDS) + 3))
    for (b, r), runs in sorted(results.items(), key=lambda kv: kv[0][1] != "own"):
        med = [statistics.median(x[f] for x in runs) for f in FIELDS]
        p50 = [x["step_p50_us"] for x in runs]
        digests = {x["state_digest"][:12] for x in runs}
        queries = {x["player_distance_queries"] for x in runs}
        print(f"| {r} | {b} | " + " | ".join(f"{m:.0f}" for m in med) + f" | {min(p50)}..{max(p50)} | {sorted(queries)} | {sorted(digests)} |")
    json_out.write_text(
        json.dumps([{"build": b, "route": r, "runs": runs} for (b, r), runs in results.items()], indent=1) + "\n",
        encoding="utf-8",
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("prepare")
    p.add_argument("tree", type=Path)
    p.add_argument("--old-floor", action="store_true")
    r = sub.add_parser("run")
    r.add_argument("--build", action="append", required=True, help="name=path of islwe_game")
    r.add_argument("--route-of", action="append", default=[])
    r.add_argument("--rounds", type=int, default=10)
    r.add_argument("--json-out", type=Path, required=True)
    args = ap.parse_args()
    if args.cmd == "prepare":
        prepare(args.tree, args.old_floor)
        return 0
    builds = [(b.split("=", 1)[0], Path(b.split("=", 1)[1]).resolve()) for b in args.build]
    return run(builds, args.route_of, args.rounds, args.json_out)


if __name__ == "__main__":
    sys.exit(main())
