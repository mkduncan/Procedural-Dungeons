#!/usr/bin/env python3
"""Undo one part in the checked-out tree, for the proof that its test fails without it."""

import sys
from pathlib import Path

HIER = "libs/L4_navigation/src/hier_graph.cpp"
PLANNING = "libs/L8_runtime/src/infinite_world_planning.cpp"
ENTITIES = "libs/L8_runtime/src/infinite_world_entities.cpp"
VOLUME = "libs/L4_navigation/src/navigation.cpp"
TREE_H = "libs/L4_navigation/include/islwe/navigation/navigation.hpp"
SOUND = "libs/L8_runtime/src/infinite_world_sound.cpp"
GAS = "libs/L5_simulation/src/hydro_gas_fire.cpp"
PERC = "libs/L5_simulation/src/perception.cpp"
TREE = "libs/L4_navigation/src/sparse_volume_tree.cpp"

# part: (file, text, replacement)
UNDO = {
    "tie": (HIER, "return c > o.c;", "return c < o.c;"),
    "shaft-cost": (HIER, "kShaftStep = 14", "kShaftStep = 10"),
    "closed-gate": (HIER, " || (e.has_door && !e.door_open)", ""),
    "intended-route": (HIER, "!e.realized || ", ""),
    "macro-level": (HIER, "cluster_of(q.goal, kRegionChunks)) > 1;", "cluster_of(q.goal, kRegionChunks)) > 99;"),
    "join-order": (PLANNING, "(pi == 5u) ? np.get() : nullptr", "nullptr"),
    "lever": (PLANNING, "            e.door_open = open;\n", ""),
    "way-round": (ENTITIES, "if (!astar.found && corridor.size() >= 3u", "if (false && corridor.size() >= 3u"),
    "nearest-place": (ENTITIES, "if (astar.waypoints_mm.size() >= 2u) {", "if (astar.found && astar.waypoints_mm.size() >= 2u) {"),
    "no-follow": (ENTITIES, "if (!in_medium(e.pos_mm)) wish = {0.0f, swims ? -speed : speed, 0.0f};", "if (!in_medium(e.pos_mm)) wish = {0.0f, 0.0f, 0.0f};"),
    "crawl": (VOLUME, "kCrawlHeightMm = 680LL", "kCrawlHeightMm = 600LL"),
    "corner": (VOLUME, "if (axes > 1 && cuts_corner(cur.c, dx, dy, dz)) continue;", "if (axes > 9 && cuts_corner(cur.c, dx, dy, dz)) continue;"),
    "fly-in-water": (VOLUME, "    const bool uses_volume =", "    if (can_fly) water_y_mm = -1'000'000'000LL;\n    const bool uses_volume ="),
    "fish-on-land": (VOLUME, "if (!swimming && !can_fly && !can_walk && !can_crawl && !can_climb)", "if (false)"),
    "volume-tie": (VOLUME, "return c > o.c;", "return c < o.c;"),
    "octree-bound": (TREE, "steepness_ * ((extent_mm * 887) / 1024 + 1)", "std::int64_t{0}"),
    "no-octree": (TREE_H, "constexpr int kMaxUniformLevel = 3;", "constexpr int kMaxUniformLevel = 0;"),
    "fish-still": (ENTITIES, "                step_swimmer_or_flyer(e, *home_p, spd);\n", ""),
    "see-through-rock": (ENTITIES, "q, [&](Vec3Mm p) { return fast_collision_sdf_mm(p, e.id); }, last_perception_.work);", "q, [&](Vec3Mm) -> std::int64_t { return 5'000; }, last_perception_.work);"),
    "see-in-dark": (ENTITIES, "q.target_mlx = blind ? 0 : player_lit_mlx();", "q.target_mlx = simulation::kOwnLampMlx + 0 * player_lit_mlx();"),
    "bite-through-wall": (ENTITIES, "jaw_mm, player_body_mm, [&](Vec3Mm p) { return fast_collision_sdf_mm(p, e.id); },", "jaw_mm, player_body_mm, [&](Vec3Mm) -> std::int64_t { return 5'000; },"),
    "knows-place": (ENTITIES, "const float tdx = static_cast<float>(e.last_target_mm.x - e.pos_mm.x) * 0.001f;", "e.last_target_mm = player_mm;\n                    const float tdx = static_cast<float>(e.last_target_mm.x - e.pos_mm.x) * 0.001f;"),
    "hear-through-rock": (ENTITIES, "return std::llround(static_cast<double>(fast_terrain_sdf_m(p)) * 1000.0);", "return std::max<std::int64_t>(5'000, p.x - p.x);"),
    "rooms-apart": (SOUND, "if (twin >= 0 &&", "if (twin >= 9'999 &&"),
    "gate-silent": (SOUND, "shut = rooms.count(south) != 0u && gate_shut(south);", "shut = rooms.count(south) > 99u && gate_shut(south);"),
    "no-bend-loss": (PERC, "45 * way.bends", "0 * way.bends"),
    "smell-adds-up": (GAS, "recv.scent_intensity_q16 += static_cast<std::int32_t>(came);", "recv.scent_intensity_q16 = std::min<std::int32_t>(65536, recv.scent_intensity_q16 + donor.scent_intensity_q16 / 8 + static_cast<std::int32_t>(0 * came));"),
    "smell-upwind": (PERC, "const bool into_b = c.last_air_flux_mL > 0;", "const bool into_b = c.last_air_flux_mL < 0;"),
    "smell-unused": (ENTITIES, "(e.scent_hold_s > 0.0f) ? e.scent_goal_mm : patrol_mm", "(e.scent_hold_s > 99.0f) ? e.scent_goal_mm : patrol_mm"),
    "as-before": ("libs/L5_simulation/src/living_world.cpp", "        bool passages_changed = false;", "        bool passages_changed = false; // As before"),
    "animals-early": (ENTITIES, "&& !volume_route_used && room_joined) {", "&& !volume_route_used && (room_joined || dt > 0.0f)) {"),
    "shared-accounts": ('libs/L5_simulation/include/islwe/simulation/hydro_gas_fire.hpp', 'static_cast<std::uint64_t>(cc.x) * 0x9E3779B97F4A7C15ull +\n                              static_cast<std::uint64_t>(cc.y) * 0xBF58476D1CE4E5B9ull +\n                              static_cast<std::uint64_t>(cc.z) * 0x94D049BB133111EBull};', '((static_cast<std::uint64_t>(cc.x) * 0x9E3779B97F4A7C15ull) ^\n                              (static_cast<std::uint64_t>(cc.y) * 0xBF58476D1CE4E5B9ull) ^\n                              (static_cast<std::uint64_t>(cc.z) * 0x94D049BB133111EBull)) | 1ull};'),
    "gate-in-room": ('libs/L8_runtime/src/infinite_world_sound.cpp', 'leg.through_gate && gate_shut(c)', 'false && gate_shut(c)'),
    "gate-at-source": ('libs/L8_runtime/src/infinite_world_entities.cpp', 'simulation::gates_between(player_mm, at, shut_gates) > 0', 'simulation::gates_between(player_mm, at, shut_gates) > 99'),
    "gate-at-listener": ('libs/L5_simulation/src/perception.cpp', 'gates_between(q.ear_mm, at, q.shut_gates) > 0', 'gates_between(q.ear_mm, at, q.shut_gates) > 99'),
    "steps-over": ('libs/L5_simulation/src/perception.cpp', 'std::max<std::int64_t>(1, room / 2)', 'std::max<std::int64_t>(100, room / 2)'),
    "scent-stays": ('libs/L8_runtime/src/infinite_world_meshing.cpp', '        e.scent_goal_mm = shift_mm(e.scent_goal_mm);\n', ''),
    "gates-as-one": ('libs/L5_simulation/src/perception.cpp', 'straight.closed_doors = gates_between(q.source_mm, q.ear_mm, q.shut_gates);', 'straight.closed_doors = std::min(1, gates_between(q.source_mm, q.ear_mm, q.shut_gates));'),
    "web-forgotten": ('libs/L8_runtime/src/infinite_world_entities.cpp', 'recent_web_step && (e.subtype == 2u || e.subtype == 3u)', '(recent_web_step && ctrl.stepped_mycelium_this_frame) && (e.subtype == 2u || e.subtype == 3u)'),
    "lamp-order": ('libs/L5_simulation/src/perception.cpp', 'std::tie(a.light->id, a.light->at_mm) < std::tie(b.light->id, b.light->at_mm)', 'a.light->id < b.light->id'),
    "lamps-behind": ('libs/L5_simulation/src/perception.cpp', '        if (!clear_line(at_mm, edge, distance_mm, work)) continue;', '        if (!clear_line(at_mm, edge, distance_mm, work)) { ++lit_by; continue; }'),
    "through-rock": (ENTITIES, "if (fits && stays) {", "if (fits || stays || !fits) {"),
}

path, old, new = UNDO[sys.argv[1]]
text = Path(path).read_text(encoding="utf-8")
assert text.count(old) == 1, (sys.argv[1], text.count(old))
Path(path).write_text(text.replace(old, new), encoding="utf-8")
