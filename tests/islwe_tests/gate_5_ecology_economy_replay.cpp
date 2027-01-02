#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/geometry/manifold_adapter.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/physics/jolt_adapter.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/perception.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

// Creatures in live worlds around the player. These worlds are built and stepped here, and not in Gate 3, which has
// less time to spare under the sanitizers.
void live_creatures() {
    // 5.1b Fish, salamanders and bats of three worlds: they travel, and never enter rock or leave their element
    {
        std::array<std::size_t, 5> animals{}, travelled{};
        std::size_t in_rock = 0, out_of_element = 0, placed = 0, bends = 0;
        std::size_t wheels = 0, rock_after = 0, hanging = 0;
        constexpr std::array<std::pair<std::uint64_t, ChunkCoord3D>, 3> kWetChunks = {{
            {42ull, {-2, 0, 1}},
            {108ull, {-1, 0, -1}},
            {777ull, {0, 0, 0}},
        }};
        for (const auto& [world_seed, wet] : kWetChunks) {
            runtime::InfiniteWorldStreamer st_j(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
            CHECK_MSG(st_j.ensure_plan(wet.x, wet.y, wet.z)->has_water,
                      "5.1b: no water in the named chunk of seed " + std::to_string(world_seed));
            float jx = 16.384f, jy = 12.4f, jz = 16.384f;
            st_j.teleport_to_chunk(wet.x, wet.y, wet.z, jx, jy, jz, false);
            st_j.flush_streaming();
            for (const auto& e : st_j.snapshot_entities()) {
                const bool near_wet = std::max({std::llabs(e.home_chunk.x - wet.x), std::llabs(e.home_chunk.y - wet.y),
                                                std::llabs(e.home_chunk.z - wet.z)}) <= 1;
                if (near_wet && e.kind == runtime::InteractiveKind::FaunaCreature &&
                    (e.subtype == 0u || e.subtype == 1u || e.subtype == 4u)) {
                    ++placed; // Or left out
                }
            }
            std::map<StableId, Vec3Mm> first;
            std::map<StableId, std::int64_t> farthest;
            runtime::FpsControllerState still{};
            for (int step = 0; step < 300; ++step) {
                st_j.step_living_entities(jx, jy, jz, still, 0.05f);
                if (step % 10 != 0) continue;
                for (const auto& e : st_j.snapshot_entities()) {
                    if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature) continue;
                    if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                    if (std::max({std::llabs(e.home_chunk.x - wet.x), std::llabs(e.home_chunk.y - wet.y),
                                  std::llabs(e.home_chunk.z - wet.z)}) > 1) {
                        continue;
                    }
                    const Vec3Mm at = first.try_emplace(e.id, e.pos_mm).first->second;
                    const std::int64_t gone = std::max(
                        {std::llabs(e.pos_mm.x - at.x), std::llabs(e.pos_mm.y - at.y), std::llabs(e.pos_mm.z - at.z)});
                    farthest[e.id] = std::max(farthest[e.id], gone);
                    if (st_j.eval_world_sdf_global_mm(e.pos_mm) <= 0.0f) ++in_rock;
                    if (e.nav_waypoints_mm.size() >= 2u) ++bends;
                    const auto home = st_j.ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
                    const std::int64_t surface_mm =
                        e.home_chunk.y * kChunkExtentMm + std::llround(static_cast<double>(home->water_ly) * 1000.0);
                    if (home->has_water && (e.subtype == 4u) != (e.pos_mm.y > surface_mm)) ++out_of_element;
                    if (step == 290) {
                        ++animals[e.subtype];
                        if (farthest[e.id] >= 1'500) ++travelled[e.subtype];
                    }
                }
            }
            // In two of the worlds, the wheels nearby raise the water by 460 mm, then lower it to 340 mm below its
            // first level, while the animals are on their way: they follow the water down as far as the bed lets them
            for (int turn = 0; turn < 2 && world_seed != 777ull; ++turn) {
                for (const auto& e : st_j.snapshot_entities()) {
                    if (!e.active || e.kind != runtime::InteractiveKind::SluiceWheel || e.home_chunk != wet) continue;
                    const float wx = static_cast<float>(e.pos_mm.x - wet.x * kChunkExtentMm) * 0.001f;
                    const float wy = static_cast<float>(e.pos_mm.y - wet.y * kChunkExtentMm) * 0.001f;
                    const float wz = static_cast<float>(e.pos_mm.z - wet.z * kChunkExtentMm) * 0.001f;
                    const auto pulled = st_j.try_interact(wx, wy + 0.65f, wz - 1.2f, 0.0f, -0.3f, 0.95f, &still);
                    if (pulled.triggered && pulled.water_changed) ++wheels;
                    break;
                }
                for (int step = 0; step < (turn == 0 ? 60 : 240); ++step) {
                    st_j.step_living_entities(jx, jy, jz, still, 0.05f);
                    for (const auto& e : st_j.snapshot_entities()) {
                        if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature || e.home_chunk != wet)
                            continue;
                        if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                        if (st_j.eval_world_sdf_global_mm(e.pos_mm) <= 0.0f) ++rock_after;
                        if (step != 239 || e.subtype == 4u) continue;
                        const auto home = st_j.ensure_plan(wet.x, wet.y, wet.z);
                        const bool dry = e.pos_mm.y > st_j.effective_chunk_water_mm(*home);
                        const Vec3Mm under{e.pos_mm.x, e.pos_mm.y - 100, e.pos_mm.z};
                        if (dry && st_j.eval_collision_sdf_mm(under) > 200) ++hanging;
                    }
                }
            }
        }
        CHECK_MSG(wheels >= 2u && rock_after == 0u && hanging == 0u,
                  "5.1b: " + std::to_string(wheels) + " turns of a wheel, in rock " + std::to_string(rock_after) +
                      ", above the water " + std::to_string(hanging));
        std::cout << "[INFO] 5.1b " << wheels << " turns of a wheel, in rock " << rock_after << ", above the water "
                  << hanging << "\n";
        const std::string seen_j =
            "fish " + std::to_string(travelled[0]) + "/" + std::to_string(animals[0]) + ", salamanders " +
            std::to_string(travelled[1]) + "/" + std::to_string(animals[1]) + ", bats " + std::to_string(travelled[4]) +
            "/" + std::to_string(animals[4]) + " travelled 1.5 m; in rock " + std::to_string(in_rock) +
            ", out of element " + std::to_string(out_of_element) + "; " +
            std::to_string(animals[0] + animals[1] + animals[4]) + " of " + std::to_string(placed) +
            " have room, on a route in " + std::to_string(bends) + " looks";
        CHECK_MSG(in_rock == 0u && out_of_element == 0u, "5.1b: " + seen_j);
        CHECK_MSG(bends > 0u && (animals[0] + animals[1] + animals[4]) * 10u >= placed * 9u, "5.1b: " + seen_j);
        for (const std::size_t kind : {std::size_t{0}, std::size_t{1}, std::size_t{4}})
            CHECK_MSG(animals[kind] >= 5u && travelled[kind] * 2u >= animals[kind], "5.1b: " + seen_j);
        std::cout << "[INFO] 5.1b " << seen_j << "\n";

        // An animal sets out only when its room has joined the world, as creatures on foot do
        const Seed128 seed_w = seed128_from_u64(42ull, 0ull);
        const auto rules_w = config::resolve_rule_stack("default", seed_w);
        CHECK(rules_w.has_value());
        world::World ww = world::World::create(seed_w, *rules_w);
        runtime::InfiniteWorldStreamer st_w(seed_w, 1u, 16u, 320u);
        st_w.set_attached_world(&ww);
        constexpr ChunkCoord3D kWet{-2, 0, 1};
        float wjx = 16.384f, wjy = 12.4f, wjz = 16.384f;
        st_w.teleport_to_chunk(kWet.x, kWet.y, kWet.z, wjx, wjy, wjz, false);
        st_w.flush_streaming();
        st_w.sync_chunk_to_world(ww, kWet);
        std::array<std::size_t, 2> outside_routes{}, outside_animals{};
        runtime::FpsControllerState waits{};
        for (std::size_t joined = 0; joined < 2u; ++joined) {
            for (int step = 0; step < 60; ++step)
                st_w.step_living_entities(wjx, wjy, wjz, waits, 0.05f);
            for (const auto& e : st_w.snapshot_entities()) {
                if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature || e.home_chunk == kWet) continue;
                if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                if (std::max({std::llabs(e.home_chunk.x - kWet.x), std::llabs(e.home_chunk.y - kWet.y),
                              std::llabs(e.home_chunk.z - kWet.z)}) > 1) {
                    continue;
                }
                ++outside_animals[joined];
                if (!e.nav_waypoints_mm.empty()) ++outside_routes[joined];
            }
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dz = -1; dz <= 1; ++dz)
                        st_w.sync_chunk_to_world(ww, ChunkCoord3D{kWet.x + dx, kWet.y + dy, kWet.z + dz});
                }
            }
        }
        const std::string waited = std::to_string(outside_routes[0]) + " of " + std::to_string(outside_animals[0]) +
                                   " animals on a way before their rooms join, " + std::to_string(outside_routes[1]) +
                                   " of " + std::to_string(outside_animals[1]) + " after it";
        CHECK_MSG(outside_animals[0] >= 10u && outside_routes[0] == 0u && outside_routes[1] >= 5u, "5.1b: " + waited);
        std::cout << "[INFO] 5.1b " << waited << "\n";
        st_w.set_attached_world(nullptr);
    }

    // 5.5e What companions and sighted predators see of the player (§11.4) is what a finely sampled line says, in
    // both directions. Without the player's own lamp the light of the place decides how far.
    {
        std::size_t seen = 0, hidden = 0, grazing = 0, wrongly_seen = 0, missed = 0;
        std::size_t lit = 0, lit_missed = 0, too_dark = 0, seen_in_dark = 0, pitch_dark = 0;
        std::size_t most_lines = 0, most_samples = 0, observers = 0;
        for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
            runtime::InfiniteWorldStreamer st_l(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
            float llx = 16.384f, lly = 12.4f, llz = 16.384f;
            st_l.teleport_to_chunk(0, 0, 0, llx, lly, llz, false);
            st_l.flush_streaming();
            std::vector<StableId> watchers;
            for (const auto& e : st_l.snapshot_entities()) {
                if (!e.active || std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y),
                                           std::llabs(e.home_chunk.z)}) > 1) {
                    continue;
                }
                if (e.kind == runtime::InteractiveKind::NpcExplorer ||
                    (e.kind == runtime::InteractiveKind::HostilePredator && e.subtype != 0u)) {
                    watchers.push_back(e.id);
                }
            }
            observers += watchers.size();
            // Four places with the own lamp and two without it for each watcher, one step each
            for (std::size_t k = 0; k < watchers.size() * 6u; ++k) {
                const StableId id = watchers[k % watchers.size()];
                const bool lamp = k / watchers.size() < 4u;
                const auto before = st_l.snapshot_entities();
                const auto it = std::find_if(before.begin(), before.end(), [&](const auto& e) { return e.id == id; });
                if (it == before.end()) continue;
                const bool npc = it->kind == runtime::InteractiveKind::NpcExplorer;
                const float turn = 2.399963f * static_cast<float>(k);
                const float away = 2.0f + (npc ? 4.4f : 6.4f) * static_cast<float>((k * 7u) % 10u) * 0.1f;
                const Vec3Mm eye{it->pos_mm.x + std::llround(static_cast<double>(std::cos(turn) * away) * 1000.0),
                                 it->pos_mm.y + 1'680,
                                 it->pos_mm.z + std::llround(static_cast<double>(std::sin(turn) * away) * 1000.0)};
                const Vec3Mm body{eye.x, eye.y - 840, eye.z};
                const Vec3Mm from{it->pos_mm.x, it->pos_mm.y + it->half_h_mm * 17 / 10, it->pos_mm.z};
                if (st_l.eval_collision_sdf_mm(eye) <= 0 || st_l.eval_collision_sdf_mm(body) <= 0) continue;
                // 2: clear with 60 mm to spare, 0: through at least 300 mm of rock, 1: between the two
                auto line = [&](Vec3Mm to) {
                    std::int64_t least = 1'000'000, in_rock_mm = 0;
                    const std::int64_t parts = 1'600;
                    const std::int64_t part_mm = std::llround(static_cast<double>(away) * 1000.0) / parts + 1;
                    for (std::int64_t i = 0; i <= parts; i += 6) {
                        const Vec3Mm at{from.x + (to.x - from.x) * i / parts, from.y + (to.y - from.y) * i / parts,
                                        from.z + (to.z - from.z) * i / parts};
                        const std::int64_t d = st_l.eval_collision_sdf_mm(at, nullptr, nullptr, id);
                        least = std::min(least, d);
                        if (d <= 0) in_rock_mm += 6 * part_mm;
                    }
                    return (least > 60) ? 2 : ((in_rock_mm >= 300) ? 0 : 1);
                };
                const std::array<int, 2> clear = {line(eye), line(body)};
                const int truth = std::max(clear[0], clear[1]);
                runtime::FpsControllerState quiet{};
                quiet.lantern_lit = lamp;
                st_l.step_living_entities(static_cast<float>(eye.x) * 0.001f, static_cast<float>(eye.y) * 0.001f,
                                          static_cast<float>(eye.z) * 0.001f, quiet, 0.05f);
                most_lines = std::max(most_lines, st_l.last_perception().work.lines);
                most_samples = std::max(most_samples, st_l.last_perception().work.distance_samples);
                bool sees = false;
                for (const auto& e : st_l.snapshot_entities()) {
                    if (e.id == id) sees = e.alerted_sight && (npc || e.alert_hold_s > 3.19f);
                }
                if (lamp) {
                    if (truth == 1) ++grazing;
                    if (truth == 2) ++(sees ? seen : missed);
                    if (truth == 0) ++(sees ? wrongly_seen : hidden);
                    continue;
                }
                const std::int64_t mlx = st_l.last_perception().player_mlx;
                const std::int64_t range = simulation::sight_range_mm(mlx, 120);
                auto spare_mm = [&](Vec3Mm to) {
                    const std::int64_t x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
                    return range -
                           static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(x * x + y * y + z * z)));
                };
                const std::array<std::int64_t, 2> spare = {spare_mm(eye), spare_mm(body)};
                if (mlx == 0) ++pitch_dark;
                if ((clear[0] == 2 && spare[0] > 100) || (clear[1] == 2 && spare[1] > 100)) ++(sees ? lit : lit_missed);
                if (spare[0] < -100 && spare[1] < -100) {
                    if (sees) ++seen_in_dark;
                    if (truth == 2) ++too_dark;
                }
            }
        }
        const std::string seen_l =
            std::to_string(seen) + " seen, " + std::to_string(missed) + " missed, " + std::to_string(hidden) +
            " hidden, " + std::to_string(wrongly_seen) + " seen through rock, " + std::to_string(grazing) +
            " grazing; without a lamp " + std::to_string(lit) + " seen, " + std::to_string(lit_missed) + " missed, " +
            std::to_string(too_dark) + " in the open but too dark, " + std::to_string(seen_in_dark) +
            " seen in the dark, " + std::to_string(pitch_dark) + " without any light; " + std::to_string(observers) +
            " watchers, at most " + std::to_string(most_lines) + " lines and " + std::to_string(most_samples) +
            " questions in a step";
        CHECK_MSG(missed == 0u && wrongly_seen == 0u && lit_missed == 0u && seen_in_dark == 0u, "5.5e: " + seen_l);
        CHECK_MSG(seen >= 20u && hidden >= 5u && lit >= 20u && too_dark >= 20u, "5.5e: " + seen_l);
        CHECK_MSG(most_lines <= 80u, "5.5e: " + seen_l);
        std::cout << "[INFO] 5.5e " << seen_l << "\n";
    }

    // 5.5f Predators of five worlds, the player behind rock in the dark, one blow of the hammer at a time (§11.4)
    {
        std::size_t round_bends = 0, unheard = 0, straight = 0, listeners = 0;
        std::size_t most_lines_n = 0, most_samples_n = 0, most_steps_n = 0;
        for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
            runtime::InfiniteWorldStreamer st_n(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
            float nlx = 16.384f, nly = 12.4f, nlz = 16.384f;
            st_n.teleport_to_chunk(0, 0, 0, nlx, nly, nlz, false);
            st_n.flush_streaming();
            auto step_at = [&](Vec3Mm eye, bool blow) {
                runtime::FpsControllerState ctrl{};
                ctrl.lantern_lit = false;
                ctrl.hammer_swing_phase = blow ? 0.9f : 0.0f;
                st_n.step_living_entities(static_cast<float>(eye.x) * 0.001f, static_cast<float>(eye.y) * 0.001f,
                                          static_cast<float>(eye.z) * 0.001f, ctrl, 0.05f);
                most_lines_n = std::max(most_lines_n, st_n.last_perception().work.lines);
                most_samples_n = std::max(most_samples_n, st_n.last_perception().work.distance_samples);
                most_steps_n = std::max(most_steps_n, st_n.last_perception().work.path_steps);
            };
            for (int step = 0; step < 30; ++step) // Each room is measured once
                step_at(Vec3Mm{16'384, 12'400, 16'384}, false);
            std::vector<StableId> hunters;
            for (const auto& e : st_n.snapshot_entities()) {
                if (e.active && e.kind == runtime::InteractiveKind::HostilePredator &&
                    std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y), std::llabs(e.home_chunk.z)}) <=
                        1) {
                    hunters.push_back(e.id);
                }
            }
            listeners += hunters.size();
            for (std::size_t k = 0; k < hunters.size() * 12u; ++k) {
                const StableId id = hunters[k % hunters.size()];
                auto find_one = [&] {
                    for (const auto& e : st_n.snapshot_entities())
                        if (e.id == id) return e;
                    return runtime::WorldInteractiveEntity{};
                };
                const auto before = find_one();
                const double turn = 2.399963 * static_cast<double>(k);
                const double away = 5'000.0 + 1'100.0 * static_cast<double>((k * 7u) % 10u);
                const Vec3Mm eye{before.pos_mm.x + std::llround(std::cos(turn) * away), before.pos_mm.y + 1'680,
                                 before.pos_mm.z + std::llround(std::sin(turn) * away)};
                const Vec3Mm ear{before.pos_mm.x, before.pos_mm.y + before.half_h_mm * 17 / 10, before.pos_mm.z};
                if (st_n.eval_collision_sdf_mm(eye) <= 0) continue;
                std::int64_t in_rock_mm = 0;
                for (std::int64_t i = 0; i <= 300; ++i) {
                    const Vec3Mm at{ear.x + (eye.x - ear.x) * i / 300, ear.y + (eye.y - ear.y) * i / 300,
                                    ear.z + (eye.z - ear.z) * i / 300};
                    if (st_n.eval_world_sdf_global_mm(at) <= 0) in_rock_mm += std::llround(away) / 300;
                }
                if (in_rock_mm < 300) continue;
                step_at(eye, true);
                const auto after = find_one();
                if (after.alert_hold_s < 3.19f) {
                    ++unheard;
                } else if (std::llabs(after.last_target_mm.x - eye.x) <= 1 &&
                           std::llabs(after.last_target_mm.z - eye.z) <= 1) {
                    ++straight;
                } else {
                    ++round_bends;
                }
            }
        }
        const std::string heard_n = std::to_string(round_bends) + " blows heard round a bend, " +
                                    std::to_string(unheard) + " not heard, " + std::to_string(straight) +
                                    " straight through rock; " + std::to_string(listeners) + " predators, at most " +
                                    std::to_string(most_lines_n) + " lines, " + std::to_string(most_samples_n) +
                                    " questions and " + std::to_string(most_steps_n) + " steps of the search in a step";
        CHECK_MSG(straight == 0u && round_bends >= 5u && round_bends >= 4u * unheard, "5.5f: " + heard_n);
        CHECK_MSG(most_lines_n <= 200u && most_samples_n <= 5'000u && most_steps_n <= 10'000u, "5.5f: " + heard_n);
        std::cout << "[INFO] 5.5f " << heard_n << "\n";
    }

    // 5.5g A shut portcullis and a step on the web of cords (§11.4), in the rooms around the start of one world
    {
        const Seed128 seed_g = seed128_from_u64(42ull, 0ull);
        std::vector<ChunkCoord3D> gated_rooms, web_rooms;
        {
            runtime::InfiniteWorldStreamer st_p(seed_g, 1u, 16u, 320u);
            for (std::int64_t x = -3; x <= 3; ++x) {
                for (std::int64_t z = -3; z <= 3; ++z) {
                    const auto plan = st_p.ensure_plan(x, 0, z);
                    if (plan->has_portcullis_gate) gated_rooms.push_back(plan->coord);
                    if (!plan->mycelial_webs.empty()) web_rooms.push_back(plan->coord);
                }
            }
        }
        auto find_in = [](const runtime::InfiniteWorldStreamer& st, StableId id) {
            for (const auto& e : st.snapshot_entities())
                if (e.id == id) return e;
            return runtime::WorldInteractiveEntity{};
        };
        auto local_step = [](runtime::InfiniteWorldStreamer& st, ChunkCoord3D c, Vec3Mm eye,
                             runtime::FpsControllerState& ctrl) {
            st.step_living_entities(static_cast<float>(eye.x - c.x * kChunkExtentMm) * 0.001f,
                                    static_cast<float>(eye.y - c.y * kChunkExtentMm) * 0.001f,
                                    static_cast<float>(eye.z - c.z * kChunkExtentMm) * 0.001f, ctrl, 0.05f);
        };
        auto head = [](const runtime::WorldInteractiveEntity& e) {
            return Vec3Mm{e.pos_mm.x, e.pos_mm.y + e.half_h_mm * 17 / 10, e.pos_mm.z};
        };

        // The player stands in the passage before the gate. One step, 15 dB louder than it has to be on the straight
        // line: enough for a bend and a longer way, but the gate takes 18 dB, and every short way goes through it.
        std::size_t behind = 0;
        std::array<std::size_t, 2> heard_gate{};
        std::string who;
        for (std::size_t n = 0; n < std::min<std::size_t>(gated_rooms.size(), 5u); ++n) {
            const ChunkCoord3D c = gated_rooms[n];
            runtime::InfiniteWorldStreamer st_g(seed_g, 1u, 16u, 320u);
            float glx = 16.384f, gly = 12.4f, glz = 16.384f;
            st_g.teleport_to_chunk(c.x, c.y, c.z, glx, gly, glz, false);
            st_g.flush_streaming();
            const auto plan = st_g.ensure_plan(c.x, c.y, c.z);
            Vec3Mm eye{c.x * kChunkExtentMm + std::llround(static_cast<double>(plan->portal_n_u) * 1000.0),
                       c.y * kChunkExtentMm + std::llround(static_cast<double>(plan->floor_ly) * 1000.0),
                       c.z * kChunkExtentMm + 1'500};
            std::int64_t below_floor_mm = 0; // The passage climbs to its mouth
            for (std::int64_t up = 0; up <= 6'000; up += 100)
                if (st_g.eval_collision_sdf_mm(Vec3Mm{eye.x, eye.y + up, eye.z}) <= 0 && up == below_floor_mm)
                    below_floor_mm += 100;
            eye.y += below_floor_mm + 1'600;
            runtime::FpsControllerState quiet{};
            quiet.lantern_lit = false;
            for (int step = 0; step < 30; ++step) // Each room is measured once
                local_step(st_g, c, eye, quiet);
            std::vector<StableId> listeners;
            for (const auto& e : st_g.snapshot_entities()) {
                if (!e.active || !(e.home_chunk == c)) continue;
                if (e.kind == runtime::InteractiveKind::HostilePredator ||
                    e.kind == runtime::InteractiveKind::FaunaCreature) {
                    listeners.push_back(e.id);
                }
            }
            for (const bool open : {false, true}) {
                st_g.set_portcullis_open_state(c, open);
                for (const StableId id : listeners) {
                    const auto before = find_in(st_g, id);
                    const Vec3Mm ear = head(before);
                    const std::int64_t x = ear.x - eye.x, y = ear.y - eye.y, z = ear.z - eye.z;
                    const auto away_mm =
                        static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(x * x + y * y + z * z)));
                    if (before.alert_hold_s > 0.0f || away_mm > 17'000 || std::llabs(y) > 4'000) continue;
                    if (before.pos_mm.z < c.z * kChunkExtentMm + 4'000) continue; // Some fly out of their room
                    const bool blind = before.kind == runtime::InteractiveKind::HostilePredator ? before.subtype == 0u
                                                                                                : before.subtype <= 2u;
                    if (!open) ++behind;
                    runtime::FpsControllerState loud = quiet;
                    loud.footstep_this_frame = true;
                    loud.footstep_db =
                        (blind ? 14 : 22) + 15 -
                        simulation::sound_level_ddb({0, 0, 0, 0}, simulation::SoundWay{away_mm, 0, 0}) / 10;
                    local_step(st_g, c, eye, loud);
                    for (int step = 0; step < 3; ++step)
                        local_step(st_g, c, eye, quiet);
                    const auto after = find_in(st_g, id);
                    if (after.alert_hold_s <= 0.0f || !after.alerted_sound) continue;
                    ++heard_gate[open ? 1u : 0u];
                    if (!open) {
                        who += " [room " + std::to_string(c.x) + " " + std::to_string(c.z) + ", kind " +
                               std::to_string(static_cast<int>(before.kind)) + "." + std::to_string(before.subtype) +
                               ", " + std::to_string(away_mm) + " mm away, at " +
                               std::to_string(before.pos_mm.x - c.x * kChunkExtentMm) + " " +
                               std::to_string(before.pos_mm.z - c.z * kChunkExtentMm) + "]";
                    }
                }
            }
        }
        const std::string gates = std::to_string(gated_rooms.size()) + " rooms with a gate, " + std::to_string(behind) +
                                  " listeners behind it: " + std::to_string(heard_gate[0]) +
                                  " hear the step while it is shut, " + std::to_string(heard_gate[1]) +
                                  " once it is open" + who;
        CHECK_MSG(behind >= 4u && heard_gate[0] == 0u && heard_gate[1] >= 2u, "5.5g: " + gates);

        // One step on the web, too quiet to be heard: every animal of the web that has a clear line feels it, in
        // whichever of four steps it listens
        std::size_t near_web = 0, felt = 0;
        std::array<std::size_t, 4> by_turn{};
        for (std::size_t n = 0; n < std::min<std::size_t>(web_rooms.size(), 12u); ++n) {
            const ChunkCoord3D c = web_rooms[n];
            runtime::InfiniteWorldStreamer st_g(seed_g, 1u, 16u, 320u);
            float glx = 16.384f, gly = 12.4f, glz = 16.384f;
            st_g.teleport_to_chunk(c.x, c.y, c.z, glx, gly, glz, false);
            st_g.flush_streaming();
            const auto plan = st_g.ensure_plan(c.x, c.y, c.z);
            const auto& web = plan->mycelial_webs.front();
            const Vec3Mm eye{c.x * kChunkExtentMm + std::llround(static_cast<double>(web[0]) * 1000.0),
                             c.y * kChunkExtentMm + std::llround(static_cast<double>(web[1]) * 1000.0) + 1'680,
                             c.z * kChunkExtentMm + std::llround(static_cast<double>(web[2]) * 1000.0)};
            std::vector<StableId> feelers;
            for (const auto& e : st_g.snapshot_entities()) {
                if (!e.active || !(e.home_chunk == c) || e.kind != runtime::InteractiveKind::FaunaCreature) continue;
                if (e.subtype != 2u && e.subtype != 3u) continue;
                const Vec3Mm ear = head(e);
                std::int64_t least = 1'000'000;
                for (std::int64_t i = 0; i <= 200; ++i) {
                    const Vec3Mm at{ear.x + (eye.x - ear.x) * i / 200, ear.y + (eye.y - ear.y) * i / 200,
                                    ear.z + (eye.z - ear.z) * i / 200};
                    least = std::min<std::int64_t>(least, st_g.eval_collision_sdf_mm(at, nullptr, nullptr, e.id));
                }
                if (least < 200) continue;
                feelers.push_back(e.id);
                ++by_turn[e.id.lo % 4u];
            }
            runtime::FpsControllerState quiet{};
            quiet.lantern_lit = false;
            runtime::FpsControllerState on_web = quiet;
            on_web.stepped_mycelium_this_frame = true;
            local_step(st_g, c, eye, on_web);
            for (int step = 0; step < 3; ++step)
                local_step(st_g, c, eye, quiet);
            near_web += feelers.size();
            for (const StableId id : feelers)
                if (find_in(st_g, id).alert_hold_s > 0.0f) ++felt;
        }
        const auto turns = static_cast<std::size_t>(
            std::count_if(by_turn.begin(), by_turn.end(), [](std::size_t animals) { return animals > 0u; }));
        const std::string webs = std::to_string(web_rooms.size()) + " rooms with a web, " + std::to_string(felt) +
                                 " of " + std::to_string(near_web) + " animals feel one step, in " +
                                 std::to_string(turns) + " of 4 turns";
        CHECK_MSG(near_web >= 4u && felt == near_web && turns >= 2u, "5.5g: " + webs);
        std::cout << "[INFO] 5.5g " << gates << "; " << webs << "\n";
    }

    // 5.5h Chasing predator reacts to the lamp only when it sees the lit player (2.6 m/s seen+lit, else 4.4 m/s;
    // blind stalker stays at 4.2 m/s, §11.4).
    {
        const Seed128 seed_h = seed128_from_u64(42ull, 0ull);
        constexpr ChunkCoord3D kLurkerChunk{-1, 0, 0};  // Pinned sighted Abyssal Rock-Lurker (subtype 1, same as 3.32g)
        constexpr ChunkCoord3D kStalkerChunk{0, 0, -1}; // Pinned blind Echo Stalker (subtype 0, same as 3.16B)

        auto find_pred = [](const runtime::InfiniteWorldStreamer& st, ChunkCoord3D c, std::uint8_t sub,
                            runtime::WorldInteractiveEntity& out) -> bool {
            for (const auto& e : st.snapshot_entities()) {
                if (e.active && e.home_chunk == c && e.kind == runtime::InteractiveKind::HostilePredator &&
                    e.subtype == sub) {
                    out = e;
                    return true;
                }
            }
            return false;
        };

        // Measure peak chase speed of the sighted lurker in three situations:
        // (0) lamp lit + clear line of sight -> ~2.6 m/s
        // (1) lamp lit + masonry wall placed after sighting -> does not see light -> ~4.4 m/s
        // (2) lamp out + alerted by loud sound -> ~4.4 m/s
        std::array<float, 3> lurker_peak{};
        for (int mode = 0; mode < 3; ++mode) {
            runtime::InfiniteWorldStreamer st_h(seed_h, 1u, 0u, 320u);
            float hlx = 16.384f, hly = 12.4f, hlz = 16.384f;
            st_h.teleport_to_chunk(kLurkerChunk.x, kLurkerChunk.y, kLurkerChunk.z, hlx, hly, hlz, false);
            st_h.flush_streaming();
            runtime::WorldInteractiveEntity lk{};
            CHECK_MSG(find_pred(st_h, kLurkerChunk, 1u, lk), "5.5h: expected sighted predator in (-1,0,0)");
            const auto plan = st_h.ensure_plan(kLurkerChunk.x, kLurkerChunk.y, kLurkerChunk.z);
            const float px = plan->hub_lx - 0.6f;
            const float py = plan->floor_ly + 1.68f;
            const float pz = plan->hub_lz - 0.6f;
            runtime::FpsControllerState ctrl{};
            ctrl.lantern_lit = (mode != 2);
            if (mode == 2) {
                ctrl.footstep_this_frame = true;
                ctrl.footstep_db = 64;
            }
            st_h.step_living_entities(px, py, pz, ctrl, 0.05f);
            ctrl.footstep_this_frame = false;
            if (mode == 1) {
                // Place a masonry wall 1.5 m in front of the player (leaving player in open void while blocking both
                // head and body from the lurker's sight) so the lurker chases toward last_target_mm without seeing
                // light.
                const float lkx = static_cast<float>(lk.pos_mm.x - kLurkerChunk.x * kChunkExtentMm) * 0.001f;
                const float lkz = static_cast<float>(lk.pos_mm.z - kLurkerChunk.z * kChunkExtentMm) * 0.001f;
                const float vx = lkx - px, vz = lkz - pz;
                const float vd = std::max(std::hypot(vx, vz), 1e-3f);
                const float wx = px + (vx / vd) * 1.5f;
                const float wz = pz + (vz / vd) * 1.5f;
                geometry::SdfEditDelta wall{};
                wall.kind = geometry::SdfEditKind::PlaceMasonry;
                wall.local_center_mm = Vec3Mm{std::llround(static_cast<double>(wx) * 1000.0),
                                              std::llround(static_cast<double>(plan->floor_ly + 1.6f) * 1000.0),
                                              std::llround(static_cast<double>(wz) * 1000.0)};
                wall.half_extents_mm = Vec3Mm{1'000LL, 2'400LL, 1'000LL};
                wall.mat_id = 1u;
                wall.tick = 100LL * kTicksPerMillisecond;
                st_h.apply_chunk_edit(kLurkerChunk, wall);
            }
            float peak = 0.0f;
            for (int step = 0; step < 12; ++step) {
                st_h.step_living_entities(px, py, pz, ctrl, 0.05f);
                runtime::WorldInteractiveEntity cur{};
                if (find_pred(st_h, kLurkerChunk, 1u, cur) && step >= 4) {
                    peak = std::max(peak, std::hypot(float{cur.vx}, float{cur.vz}));
                }
            }
            lurker_peak[static_cast<std::size_t>(mode)] = peak;
        }
        CHECK_MSG(lurker_peak[0] >= 2.1f && lurker_peak[0] <= 2.9f,
                  "5.5h: sighted predator seeing lit lamp must chase at ~2.6 m/s (got " +
                      std::to_string(lurker_peak[0]) + ")");
        CHECK_MSG(lurker_peak[1] >= 3.7f && lurker_peak[1] >= lurker_peak[0] + 1.0f,
                  "5.5h: sighted predator not seeing lit lamp behind wall must chase at ~4.4 m/s (got " +
                      std::to_string(lurker_peak[1]) + " vs seen " + std::to_string(lurker_peak[0]) + ")");
        CHECK_MSG(lurker_peak[2] >= 3.7f, "5.5h: sighted predator with lamp out must chase at ~4.4 m/s (got " +
                                              std::to_string(lurker_peak[2]) + ")");

        // Blind echo stalker stays at 4.2 m/s whether lamp is lit or out
        std::array<float, 2> stalker_peak{};
        for (int lit = 0; lit < 2; ++lit) {
            runtime::InfiniteWorldStreamer st_b(seed_h, 1u, 0u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_b.teleport_to_chunk(kStalkerChunk.x, kStalkerChunk.y, kStalkerChunk.z, blx, bly, blz, false);
            st_b.flush_streaming();
            runtime::WorldInteractiveEntity sk{};
            CHECK_MSG(find_pred(st_b, kStalkerChunk, 0u, sk), "5.5h: expected blind stalker in (0,0,-1)");
            const auto plan = st_b.ensure_plan(kStalkerChunk.x, kStalkerChunk.y, kStalkerChunk.z);
            const float px = plan->hub_lx + 3.8f;
            const float py = plan->floor_ly + 1.68f;
            const float pz = plan->hub_lz + 3.8f;
            runtime::FpsControllerState ctrl{};
            ctrl.lantern_lit = (lit == 1);
            ctrl.footstep_this_frame = true;
            ctrl.footstep_db = 64;
            st_b.step_living_entities(px, py, pz, ctrl, 0.05f);
            ctrl.footstep_this_frame = false;
            float peak = 0.0f;
            for (int step = 0; step < 12; ++step) {
                st_b.step_living_entities(px, py, pz, ctrl, 0.05f);
                runtime::WorldInteractiveEntity cur{};
                if (find_pred(st_b, kStalkerChunk, 0u, cur) && step >= 4) {
                    peak = std::max(peak, std::hypot(float{cur.vx}, float{cur.vz}));
                }
            }
            stalker_peak[static_cast<std::size_t>(lit)] = peak;
        }
        CHECK_MSG(stalker_peak[0] >= 3.6f && stalker_peak[1] >= 3.6f &&
                      std::fabs(stalker_peak[0] - stalker_peak[1]) < 0.05f,
                  "5.5h: blind stalker chase speed must ignore lamp (unlit=" + std::to_string(stalker_peak[0]) +
                      " lit=" + std::to_string(stalker_peak[1]) + ")");
        std::cout << "[INFO] 5.5h chase speeds: seen+lit=" << lurker_peak[0] << " wall+lit=" << lurker_peak[1]
                  << " dark=" << lurker_peak[2] << " stalker=" << stalker_peak[0] << "/" << stalker_peak[1] << "\n";
    }

    // 5.5i Sighted predator is dazzled by a flare within 6.5 m only when the line to the flare is clear (§11.4).
    {
        const Seed128 seed_i = seed128_from_u64(42ull, 0ull);
        constexpr ChunkCoord3D kLurkerChunk{-1, 0, 0};
        auto find_lurker = [&](const runtime::InfiniteWorldStreamer& st, runtime::WorldInteractiveEntity& out) -> bool {
            for (const auto& e : st.snapshot_entities()) {
                if (e.active && e.home_chunk == kLurkerChunk && e.kind == runtime::InteractiveKind::HostilePredator &&
                    e.subtype == 1u) {
                    out = e;
                    return true;
                }
            }
            return false;
        };

        // Run twice: once with clear line to a flare 2.2 m west of the lurker, once with a masonry wall blocking it.
        // Place a lit player inside the open hub (hub + (2.0, -1.5)) so the lurker's sightline to the player clears
        // the wall: when dazzled it flees east (+X) away from the flare instead of chasing; when the flare is behind
        // the wall it chases the player across the open hub (-X, -Z).
        std::array<std::int64_t, 2> move_x_mm{};
        std::array<std::int64_t, 2> approach_mm{};
        for (int walled = 0; walled < 2; ++walled) {
            runtime::InfiniteWorldStreamer st_i(seed_i, 1u, 0u, 320u);
            float ilx = 16.384f, ily = 12.4f, ilz = 16.384f;
            st_i.teleport_to_chunk(kLurkerChunk.x, kLurkerChunk.y, kLurkerChunk.z, ilx, ily, ilz, false);
            st_i.flush_streaming();
            runtime::WorldInteractiveEntity lk0{};
            CHECK_MSG(find_lurker(st_i, lk0), "5.5i: expected sighted predator in (-1,0,0)");
            const auto plan = st_i.ensure_plan(kLurkerChunk.x, kLurkerChunk.y, kLurkerChunk.z);
            const float lkx = static_cast<float>(lk0.pos_mm.x - kLurkerChunk.x * kChunkExtentMm) * 0.001f;
            const float lky = static_cast<float>(lk0.pos_mm.y - kLurkerChunk.y * kChunkExtentMm) * 0.001f;
            const float lkz = static_cast<float>(lk0.pos_mm.z - kLurkerChunk.z * kChunkExtentMm) * 0.001f;
            if (walled == 1) {
                geometry::SdfEditDelta wall{};
                wall.kind = geometry::SdfEditKind::PlaceMasonry;
                wall.local_center_mm = Vec3Mm{std::llround(static_cast<double>(lkx - 1.1f) * 1000.0),
                                              std::llround(static_cast<double>(lky + 1.5f) * 1000.0),
                                              std::llround(static_cast<double>(lkz) * 1000.0)};
                wall.half_extents_mm = Vec3Mm{200LL, 2'400LL, 1'200LL};
                wall.mat_id = 1u;
                wall.tick = 100LL * kTicksPerMillisecond;
                st_i.apply_chunk_edit(kLurkerChunk, wall);
            }
            // Drop flare straight down 2.2 m west of lurker (toward hub) so it stays at x = lkx - 2.2 m
            st_i.throw_flare_or_stone(lkx - 2.2f, lky + 1.1f, lkz, 0.0f, -1.0f, 0.0f, true);
            const float px = plan->hub_lx + 2.0f;
            const float py = plan->floor_ly + 1.68f;
            const float pz = plan->hub_lz - 1.5f;
            const Vec3Mm player_mm{kLurkerChunk.x * kChunkExtentMm + std::llround(static_cast<double>(px) * 1000.0),
                                   kLurkerChunk.y * kChunkExtentMm + std::llround(static_cast<double>(py) * 1000.0),
                                   kLurkerChunk.z * kChunkExtentMm + std::llround(static_cast<double>(pz) * 1000.0)};
            const auto hdist_mm = [&](Vec3Mm a) -> std::int64_t {
                const std::int64_t dx = a.x - player_mm.x;
                const std::int64_t dz = a.z - player_mm.z;
                return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz)));
            };
            const std::int64_t d0 = hdist_mm(lk0.pos_mm);
            runtime::FpsControllerState ctrl{};
            ctrl.lantern_lit = true;
            for (int step = 0; step < 16; ++step) {
                st_i.step_living_entities(px, py, pz, ctrl, 0.05f);
            }
            runtime::WorldInteractiveEntity lk1{};
            CHECK(find_lurker(st_i, lk1));
            move_x_mm[static_cast<std::size_t>(walled)] = lk1.pos_mm.x - lk0.pos_mm.x;
            approach_mm[static_cast<std::size_t>(walled)] = d0 - hdist_mm(lk1.pos_mm);
        }
        CHECK_MSG(move_x_mm[0] > 150LL && approach_mm[0] <= 100LL,
                  "5.5i: clear-line flare within 6.5 m must dazzle predator away from flare (dx=" +
                      std::to_string(move_x_mm[0]) + " approach=" + std::to_string(approach_mm[0]) + " mm)");
        CHECK_MSG(approach_mm[1] >= 1'000LL,
                  "5.5i: flare behind masonry wall must not dazzle predator from chasing player (walled dx=" +
                      std::to_string(move_x_mm[1]) + " approach=" + std::to_string(approach_mm[1]) + " mm)");
        std::cout << "[INFO] 5.5i flare dazzle: clear dx=" << move_x_mm[0] << " approach=" << approach_mm[0]
                  << "; walled dx=" << move_x_mm[1] << " approach=" << approach_mm[1] << " mm\n";
    }

    // 5.5j Blind echo stalker mimics speech within 24 m only when an open-air sound way reaches the player (§11.4).
    {
        const Seed128 seed_j = seed128_from_u64(42ull, 0ull);
        constexpr ChunkCoord3D kStalkerChunk{0, 0, -1};

        auto run_mimic = [&](bool sealed) -> std::size_t {
            runtime::InfiniteWorldStreamer st_j(seed_j, 1u, 0u, 320u);
            float jlx = 16.384f, jly = 12.4f, jlz = 16.384f;
            st_j.teleport_to_chunk(kStalkerChunk.x, kStalkerChunk.y, kStalkerChunk.z, jlx, jly, jlz, false);
            st_j.flush_streaming();
            const auto plan = st_j.ensure_plan(kStalkerChunk.x, kStalkerChunk.y, kStalkerChunk.z);
            const float px = plan->hub_lx + 3.5f;
            const float py = plan->floor_ly + 1.68f;
            const float pz = plan->hub_lz + 3.5f;
            if (sealed) {
                // Seal the player inside a 6-sided masonry enclosure so no open-air sound path exists
                const Vec3Mm c_mm{std::llround(static_cast<double>(px) * 1000.0),
                                  std::llround(static_cast<double>(py) * 1000.0),
                                  std::llround(static_cast<double>(pz) * 1000.0)};
                const std::array<std::pair<Vec3Mm, Vec3Mm>, 6> walls = {{
                    {{c_mm.x - 900LL, c_mm.y, c_mm.z}, {200LL, 1'200LL, 1'200LL}},
                    {{c_mm.x + 900LL, c_mm.y, c_mm.z}, {200LL, 1'200LL, 1'200LL}},
                    {{c_mm.x, c_mm.y, c_mm.z - 900LL}, {1'200LL, 1'200LL, 200LL}},
                    {{c_mm.x, c_mm.y, c_mm.z + 900LL}, {1'200LL, 1'200LL, 200LL}},
                    {{c_mm.x, c_mm.y - 900LL, c_mm.z}, {1'200LL, 200LL, 1'200LL}},
                    {{c_mm.x, c_mm.y + 900LL, c_mm.z}, {1'200LL, 200LL, 1'200LL}},
                }};
                std::int64_t t = 100LL * kTicksPerMillisecond;
                for (const auto& [ctr, he] : walls) {
                    geometry::SdfEditDelta w{};
                    w.kind = geometry::SdfEditKind::PlaceMasonry;
                    w.local_center_mm = ctr;
                    w.half_extents_mm = he;
                    w.mat_id = 1u;
                    w.tick = t;
                    t += kTicksPerMillisecond;
                    st_j.apply_chunk_edit(kStalkerChunk, w);
                }
            }
            runtime::FpsControllerState quiet{};
            quiet.lantern_lit = false;
            std::size_t spoke = 0u;
            for (int step = 0; step < 70; ++step) {
                runtime::LivingWorldAudioEvents ev{};
                st_j.step_living_entities(px, py, pz, quiet, 0.05f, nullptr, nullptr, &ev);
                if (!ev.predator_mimic_speech.empty()) ++spoke;
            }
            return spoke;
        };

        const std::size_t spoke_open = run_mimic(false);
        const std::size_t spoke_sealed = run_mimic(true);
        CHECK_MSG(spoke_open >= 1u && spoke_sealed == 0u,
                  "5.5j: blind stalker must speak on open air (" + std::to_string(spoke_open) +
                      ") and never through sealed rock (" + std::to_string(spoke_sealed) + ")");
        std::cout << "[INFO] 5.5j blind stalker mimicry: open=" << spoke_open << " sealed=" << spoke_sealed << "\n";
    }
}

} // namespace

// =============================================================================
// GATE 5: 12-Species Ecology, 18-Good / 12-Recipe Gram Balance, Epistemic, R0<->R4
// =============================================================================
void gate_5_ecology_economy_epistemic_realization() {
    std::cout << "[Gate 5] 12-Species Ecology, 18-Good/12-Recipe Gram Balance & Epistemic Separation...\n";

    const Seed128 seed = seed128_from_u64(0x55AA55AA11223344ull, 0x77889900AABBCCDDull);
    const auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    simulation::run_world_genesis(w, 250u);

    CHECK(!w.Theta.events.empty());
    CHECK(!w.Theta.artifacts.empty());
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.1 12-Species Sunlight-Free Ecology
    CHECK(simulation::species_catalog().size() == 12u);
    for (int i = 0; i < 40; ++i)
        simulation::step_ecology(w, 1000);
    for (const auto& [cc, reg] : w.Lambda.regions) {
        (void)cc;
        for (std::int64_t b : reg.biomass_mg)
            CHECK(b >= 0);
    }

    // 5.1b and 5.5e to 5.5g
    live_creatures();

    // 5.2 Exact Integer Gram Equality across ALL 12 Recipes + Live execute_recipe Conservation.
    CHECK(simulation::goods_catalog().size() == 18u);
    const auto& recipes = simulation::recipes_catalog();
    CHECK(recipes.size() == 12u);
    for (const auto& r : recipes) {
        std::int64_t in_g = 0, out_g = 0;
        const bool ok = simulation::verify_recipe_gram_balance(r, &in_g, &out_g);
        CHECK_MSG(ok && in_g == out_g && in_g > 0,
                  std::string(r.recipe_id) + " in=" + std::to_string(in_g) + " out=" + std::to_string(out_g));
    }

    // Live execution conservation test across all 12 recipes
    CHECK(!w.Xi.holds.empty());
    auto& hold = w.Xi.holds[0];
    for (std::size_t g = 0; g < 18u; ++g)
        hold.goods_units[g] = 100;
    auto total_system_mass_g = [&]() -> std::int64_t {
        std::int64_t m = w.Hcal.conserved_vapor_sink_mL + w.Hcal.conserved_co2_sink_g;
        const auto& goods = simulation::goods_catalog();
        for (std::size_t g = 0; g < 18u; ++g) {
            m += hold.goods_units[g] * goods[g].unit_mass_g;
        }
        return m;
    };
    const std::int64_t mass_before = total_system_mass_g();
    for (std::uint8_t rid = 0; rid < 12u; ++rid) {
        CHECK(simulation::execute_recipe(w, 0u, rid));
        CHECK_MSG(total_system_mass_g() == mass_before, "mass drift after recipe " + std::to_string(rid));
    }

    // 5.3 Single-custodian artifact invariance across R0 <-> R4 transitions
    const ChunkCoord3D reg_c{0, 0, 0};
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R4);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R2);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R0);
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.4 Overdue Expedition Rescue Dispatch
    world::ExpeditionCharter overdue{};
    overdue.charter_id = StableId{9001, 1};
    overdue.hold_id = hold.hold_id;
    overdue.filed_route = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, ChunkCoord3D{1, -1, 0}};
    overdue.departed_at = WorldTime{0};
    overdue.expected_return = WorldTime{1000};
    overdue.grace_ticks = 500;
    overdue.trapped = true;
    w.Sigma.expeditions.push_back(overdue);
    w.Omega.now.ticks = 5000; // Past expected_return + grace_ticks.
    const std::uint32_t rescues = simulation::step_expeditions_and_rescues(w);
    CHECK(rescues >= 1u);

    // 5.5 Tri-Modal Sensory AI (Zero Omniscience: lantern doused -> 0 m sight)
    CHECK(simulation::sight_range_mm(0, 120) == 0);
    {
        // In pitch black a blind hunter hears a step of 58 dB two metres away, and nothing of one who stands still
        simulation::PerceptionWork work{};
        simulation::HearingQuery q{};
        q.ear_mm = Vec3Mm{2'000, 0, 0};
        q.threshold_db = 14;
        q.source_db = simulation::footstep_bands(58);
        auto heard = [&] {
            return simulation::perceive_by_hearing(q, {}, {}, [](Vec3Mm) { return 5'000LL; }, work).has_value();
        };
        CHECK(heard());
        q.source_db = simulation::footstep_bands(10);
        CHECK(!heard());
    }

    // 5.5b ALG-PERCEPTION-VISION-v3 (§11.4)
    {
        const StableId target{7ull, 7ull};
        simulation::PerceptionWork work{};
        // A room without walls, and the same with a wall of 200 mm between x = 4,000 and 4,200
        const simulation::DistanceMmFn open = [](Vec3Mm) -> std::int64_t { return 5'000; };
        const simulation::DistanceMmFn wall = [](Vec3Mm p) -> std::int64_t { return std::llabs(p.x - 4'100) - 100; };
        const simulation::DistanceMmFn low_wall = [&](Vec3Mm p) -> std::int64_t {
            return (p.y > 1'200) ? std::max<std::int64_t>(100, std::min<std::int64_t>(5'000, p.y - 1'200)) : wall(p);
        };
        auto look = [&](std::int64_t away, std::int64_t mlx, const simulation::DistanceMmFn& cave, bool blind = false) {
            simulation::VisionQuery q{};
            q.now = WorldTime{42};
            q.target_id = target;
            q.eye_mm = Vec3Mm{0, 1'000, 0};
            q.target_mm = {Vec3Mm{away, 1'800, 0}, Vec3Mm{away, 1'000, 0}};
            q.target_mlx = mlx;
            q.blind = blind;
            return simulation::perceive_by_sight(q, cave, work);
        };
        // The own lamp shows its bearer from 8.88 m, as before; four times the light doubles the range, up to 40 m
        CHECK(simulation::sight_range_mm(simulation::kOwnLampMlx, 120) == 8'880);
        CHECK(simulation::sight_range_mm(4 * 5'476, 120) == 17'760 && simulation::sight_range_mm(5'476, 120) == 8'880);
        CHECK(simulation::sight_range_mm(1'000'000, 120) == 40'000);
        const auto seen = look(8'880, simulation::kOwnLampMlx, open);
        CHECK(seen && seen->exact && seen->sense == simulation::Sense::Sight && seen->source_id == target &&
              seen->detection_tick.ticks == 42 && (seen->place_mm == Vec3Mm{8'880, 1'000, 0}));
        CHECK(!look(8'881, simulation::kOwnLampMlx, open));
        // Without light a sighted creature sees nothing, not even at arm's length; a blind one never sees
        CHECK(!look(300, 0, open) && !look(300, simulation::kOwnLampMlx, open, true));
        // Not through rock; over a low wall it sees the head
        CHECK(!look(6'000, simulation::kOwnLampMlx, wall) && look(3'000, simulation::kOwnLampMlx, wall));
        const auto over = look(6'000, simulation::kOwnLampMlx, low_wall);
        CHECK(over && over->place_mm.y == 1'800);

        // Light falls off with the square of the distance and does not pass through rock
        const std::vector<simulation::PointLight> lamp = {{StableId{1ull, 1ull}, Vec3Mm{6'000, 1'000, 0}, 40'000}};
        CHECK(simulation::illuminance_mlx(Vec3Mm{4'000 + 4'000, 1'000, 0}, lamp, open, work) == 10'000);
        CHECK(simulation::illuminance_mlx(Vec3Mm{2'000, 1'000, 0}, lamp, open, work) == 2'500);
        CHECK(simulation::illuminance_mlx(Vec3Mm{2'000, 1'000, 0}, lamp, wall, work) == 0);
        // Of fifty lamps the four strongest count
        std::vector<simulation::PointLight> many;
        for (std::uint64_t i = 0; i < 50; ++i)
            many.push_back({StableId{1ull, i}, Vec3Mm{0, 1'000, 2'000}, 4'000 + static_cast<std::int64_t>(i)});
        simulation::PerceptionWork one_look{};
        CHECK(simulation::illuminance_mlx(Vec3Mm{0, 1'000, 0}, many, open, one_look) == 4'046 && one_look.lines == 4u);
        // Four lamps behind a wall do not hide the light of a weaker one in the open
        std::vector<simulation::PointLight> behind(4, {StableId{4ull, 0ull}, Vec3Mm{6'000, 1'000, 0}, 40'000});
        behind.push_back({StableId{4ull, 0ull}, Vec3Mm{-2'000, 1'000, 0}, 16'000});
        CHECK(simulation::illuminance_mlx(Vec3Mm{2'000, 1'000, 0}, behind, wall, work) == 1'000);
        // Of 24 equally strong lamps with one id, one is in the open: the order of the list does not matter
        std::vector<simulation::PointLight> alike(23, {StableId{4ull, 0ull}, Vec3Mm{6'000, 1'000, 0}, 40'000});
        alike.push_back({StableId{4ull, 0ull}, Vec3Mm{-2'000, 1'000, 0}, 40'000});
        std::size_t same = 0, most_lines = 0;
        for (std::size_t turn = 0; turn < alike.size(); ++turn) {
            std::rotate(alike.begin(), alike.begin() + 1, alike.end());
            simulation::PerceptionWork lamps{};
            if (simulation::illuminance_mlx(Vec3Mm{2'000, 1'000, 0}, alike, wall, lamps) == 2'500) ++same;
            most_lines = std::max(most_lines, lamps.lines);
        }
        CHECK_MSG(same == alike.size() && most_lines <= simulation::kMaxLightsTried,
                  "5.5b: " + std::to_string(same) + " of 24 orders alike, " + std::to_string(most_lines) + " lines");

        // A line never slips through a wall, however thin, from whatever distance it comes, and its work is bounded
        std::size_t slipped = 0;
        std::size_t most = 0;
        for (std::int64_t start = 0; start < 3'000; start += 7) {
            for (const std::int64_t rise : {0LL, 900LL, 2'600LL}) {
                for (const std::int64_t half : {60LL, 40LL, 1LL}) {
                    simulation::PerceptionWork line{};
                    const simulation::DistanceMmFn thin = [half](Vec3Mm p) -> std::int64_t {
                        return 2 * (std::llabs(p.x - 4'060) - half); // Twice as steep as a true distance
                    };
                    if (simulation::clear_line(Vec3Mm{start, 0, 0}, Vec3Mm{7'000, rise, 0}, thin, line)) ++slipped;
                    most = std::max(most, line.distance_samples);
                }
            }
        }
        CHECK_MSG(slipped == 0u && most <= simulation::kMaxLineSamples,
                  "5.5b: " + std::to_string(slipped) + " lines through a wall, " + std::to_string(most) + " questions");
        simulation::PerceptionWork tight{};
        const simulation::DistanceMmFn squeeze = [](Vec3Mm) -> std::int64_t { return 200; };
        CHECK(simulation::clear_line(Vec3Mm{0, 0, 0}, Vec3Mm{15'000, 0, 0}, squeeze, tight));
        CHECK(!simulation::clear_line(Vec3Mm{0, 0, 0}, Vec3Mm{40'000, 0, 0}, squeeze, tight) &&
              tight.distance_samples <= 2 * simulation::kMaxLineSamples);

        // Evidence is ranked by tick, then source, then sense
        std::vector<simulation::ObservationEvidence> ranked(4);
        ranked[0] = {WorldTime{2}, StableId{1ull, 1ull}, simulation::Sense::Sight, {}, true, 1};
        ranked[1] = {WorldTime{1}, StableId{2ull, 1ull}, simulation::Sense::Sight, {}, true, 2};
        ranked[2] = {WorldTime{1}, StableId{1ull, 1ull}, simulation::Sense::Smell, {}, true, 3};
        ranked[3] = {WorldTime{1}, StableId{1ull, 1ull}, simulation::Sense::Hearing, {}, true, 4};
        std::sort(ranked.begin(), ranked.end(), simulation::ranks_before);
        CHECK(ranked[0].confidence_q16 == 4 && ranked[1].confidence_q16 == 3 && ranked[2].confidence_q16 == 2 &&
              ranked[3].confidence_q16 == 1);

        // What a creature believes: one record, replaced by the next, on the player of the world
        world::World wb = world::World::create(seed, *config::resolve_rule_stack("determinism_reference", seed));
        simulation::run_world_genesis(wb, 10u);
        const ObjectId stalker{0x5Aull, 9ull};
        for (const std::int64_t x : {3LL, 4LL}) {
            simulation::RecordedCommand cmd{};
            cmd.command_type = "creature_belief";
            cmd.arg0 = 0x5A;
            cmd.arg1 = 9;
            cmd.arg2 = 40'000;
            cmd.chunk = ChunkCoord3D{x, 0, 1};
            cmd.tag = "player_seen";
            simulation::apply_recorded_command(wb, cmd);
        }
        const auto& known = wb.Kappa.agent_knowledge.at(stalker);
        CHECK(known.agent_id == stalker && known.beliefs.size() == 1u && known.maps.empty());
        CHECK((known.beliefs[0].believed_chunk == ChunkCoord3D{4, 0, 1}) && known.beliefs[0].claim == "player_seen" &&
              known.beliefs[0].confidence_q16 == 40'000 && known.beliefs[0].last_updated.ticks == wb.Omega.now.ticks);
    }

    // 5.5c ALG-PERCEPTION-HEARING-v3 (§11.4, §15.2)
    {
        using simulation::SoundField;
        using simulation::SoundWay;
        simulation::PerceptionWork work{};
        // Straight on, a footstep is as loud as it was before: 6 dB less for each doubling of 1 m
        for (const auto& [away_mm, db] :
             {std::pair{900LL, 44}, {1'999LL, 44}, {2'000LL, 38}, {7'999LL, 32}, {8'000LL, 26}, {17'500LL, 20}}) {
            CHECK((simulation::sound_level_ddb(simulation::footstep_bands(44), SoundWay{away_mm, 0, 0}) == db * 10));
        }
        // 4.5 dB for a bend, 18 dB for a closed door; after five bends (cut-off 1,892 Hz) the clang at 2 kHz has lost
        // 0.9 dB
        CHECK((simulation::sound_level_ddb(simulation::footstep_bands(44), SoundWay{1'000, 3, 0}) == 440 - 135));
        CHECK((simulation::sound_level_ddb(simulation::footstep_bands(44), SoundWay{1'000, 0, 1}) == 440 - 180));
        CHECK((simulation::sound_level_ddb(simulation::hammer_bands(72), SoundWay{1'000, 4, 0}) == 720 - 180));
        CHECK((simulation::sound_level_ddb(simulation::hammer_bands(72), SoundWay{1'000, 5, 0}) == 720 - 225 - 9));

        // A passage with a right angle: source at one end, listener at the other, rock between them
        const simulation::DistanceMmFn corner = [](Vec3Mm p) -> std::int64_t {
            const std::int64_t first = std::min({1'000 - std::abs(p.z), p.x + 1'000, 11'000 - p.x});
            const std::int64_t second = std::min({1'000 - std::abs(p.x - 10'000), p.z + 1'000, 9'000 - p.z});
            return std::max(first, second);
        };
        simulation::HearingQuery q{};
        q.now = WorldTime{42};
        q.source_id = StableId{7ull, 7ull};
        q.source_mm = Vec3Mm{0, 0, 0};
        q.source_db = simulation::footstep_bands(44);
        q.ear_mm = Vec3Mm{10'000, 0, 8'000};
        q.threshold_db = 14;
        SoundField way;
        const int bend = way.add_point(Vec3Mm{10'000, 0, 0});
        CHECK(!simulation::clear_line(q.source_mm, q.ear_mm, corner, work));
        CHECK((!simulation::perceive_by_hearing(q, way, {bend}, corner, work))); // Nothing has reached the bend yet
        way.spread(q.source_mm, {{bend, false}}, work);
        const auto round = simulation::perceive_by_hearing(q, way, {bend}, corner, work);
        CHECK((round && !round->exact && round->place_mm == Vec3Mm{10'000, 0, 0} &&
               round->sense == simulation::Sense::Hearing && round->source_id == q.source_id &&
               round->detection_tick.ticks == 42));
        // 18 m and one bend leave 44 - 24 - 4.5 = 15.5 dB: enough for 14 and 15, not for 16
        q.threshold_db = 15;
        CHECK((simulation::perceive_by_hearing(q, way, {bend}, corner, work).has_value()));
        q.threshold_db = 16;
        CHECK((!simulation::perceive_by_hearing(q, way, {bend}, corner, work)));
        q.threshold_db = 14;
        q.noise_db = 16; // Water in the listener's room drowns it
        CHECK((!simulation::perceive_by_hearing(q, way, {bend}, corner, work)));
        q.noise_db = 0;
        // The same place behind closed rock, and without anything in the way
        const simulation::DistanceMmFn rock = [&](Vec3Mm p) -> std::int64_t {
            return std::min(corner(p), std::abs(p.z - 4'000) - 150);
        };
        CHECK((!simulation::perceive_by_hearing(q, way, {bend}, rock, work)));
        const auto open = simulation::perceive_by_hearing(q, way, {bend}, [](Vec3Mm) { return 5'000LL; }, work);
        CHECK(open && open->exact && open->place_mm == q.source_mm);
        // A step on the web of cords: felt 20 m along the way, not through the rock
        q.source_db = simulation::footstep_bands(0);
        const auto felt = simulation::perceive_by_web(q, way, {bend}, corner, work);
        CHECK((felt && felt->place_mm == Vec3Mm{10'000, 0, 0}));
        CHECK((!simulation::perceive_by_web(q, way, {bend}, rock, work)));
        CHECK((!simulation::perceive_by_hearing(q, way, {bend}, corner, work)));

        // Closed door on the short way, open detour: the louder one counts
        SoundField two;
        const int door = two.add_point(Vec3Mm{4'000, 0, 0});
        const int by1 = two.add_point(Vec3Mm{0, 0, 6'000});
        const int by2 = two.add_point(Vec3Mm{8'000, 0, 6'000});
        two.add_leg(by1, by2, false);
        two.spread(Vec3Mm{0, 0, 0}, {{door, true}, {by1, false}}, work);
        const auto shut = two.way_through({door, false}, Vec3Mm{8'000, 0, 0}, simulation::footstep_bands(44));
        const auto detour = two.way_through({by2, false}, Vec3Mm{8'000, 0, 0}, simulation::footstep_bands(44));
        CHECK(shut && shut->closed_doors == 1 && shut->bends == 1 && shut->length_mm == 8'000);
        CHECK(detour && detour->closed_doors == 0 && detour->bends == 2 && detour->length_mm == 20'000);

        // A shut gate in one room, and a place that both sides see: the way over it passes the gate all the same,
        // wherever the gate stands on it
        const simulation::DistanceMmFn room_air = [](Vec3Mm) { return 5'000LL; };
        const std::vector<simulation::ShutGate> gate = {{Vec3Mm{4'000, 0, 0}, Vec3Mm{200, 9'000, 9'000}}};
        q.source_mm = Vec3Mm{0, 0, 0};
        q.ear_mm = Vec3Mm{8'000, 0, 0};
        for (const std::int64_t middle_x : {2'000LL, 6'000LL}) {
            SoundField hall;
            const int middle = hall.add_point(Vec3Mm{middle_x, 0, 2'000});
            hall.spread(q.source_mm, {{middle, middle_x > 4'000}}, work);
            q.source_db = simulation::footstep_bands(44);
            q.shut_gates.clear();
            CHECK((simulation::perceive_by_hearing(q, hall, {middle}, room_air, work).has_value()));
            q.shut_gates = gate;
            CHECK((!simulation::perceive_by_hearing(q, hall, {middle}, room_air, work)));
            q.source_db = simulation::hammer_bands(72);
            CHECK((simulation::perceive_by_hearing(q, hall, {middle}, room_air, work).has_value()));
        }
        // Two ways round a pillar: the shorter one is louder, until a gate shuts between it and the listener
        const simulation::DistanceMmFn pillar = [](Vec3Mm p) -> std::int64_t {
            return std::max(std::llabs(p.x - 4'000) - 200, std::llabs(p.z) - 500);
        };
        const simulation::ShutGate side_gate{Vec3Mm{6'000, 0, 500}, Vec3Mm{200, 9'000, 1'000}};
        SoundField fork;
        const int nearer = fork.add_point(Vec3Mm{4'000, 0, 1'000});
        const int farther = fork.add_point(Vec3Mm{4'000, 0, -8'000});
        fork.spread(q.source_mm, {{nearer, false}, {farther, false}}, work);
        q.source_db = simulation::footstep_bands(60);
        for (const bool shut_side : {false, true}) {
            q.shut_gates.clear();
            if (shut_side) q.shut_gates.push_back(side_gate);
            const auto found = simulation::perceive_by_hearing(q, fork, {nearer, farther}, pillar, work);
            CHECK(found && found->place_mm == fork.point(shut_side ? farther : nearer));
        }
        // Each gate on a straight line counts: a blow is heard 33 m through one, not through two
        const simulation::ShutGate first{Vec3Mm{2'000, 0, 0}, Vec3Mm{200, 9'000, 3'000}};
        const simulation::ShutGate second{Vec3Mm{34'000, 0, 0}, Vec3Mm{200, 9'000, 3'000}};
        q.source_db = simulation::hammer_bands(72);
        q.ear_mm = Vec3Mm{35'000, 0, 0};
        q.shut_gates = {first};
        CHECK((simulation::perceive_by_hearing(q, {}, {}, room_air, work).has_value()));
        q.shut_gates = {first, second};
        CHECK((!simulation::perceive_by_hearing(q, {}, {}, room_air, work)));
        // Past the side of a gate, before it, along it and against it
        auto crossed = [&](Vec3Mm a, Vec3Mm b) {
            const auto there = simulation::gates_between(a, b, q.shut_gates);
            return there == simulation::gates_between(b, a, q.shut_gates) ? there : -1;
        };
        CHECK((crossed(Vec3Mm{0, 0, 0}, Vec3Mm{4'000, 0, 5'900}) == 1));
        CHECK((crossed(Vec3Mm{0, 0, 0}, Vec3Mm{4'000, 0, 7'000}) == 0));
        CHECK(
            (crossed(Vec3Mm{0, 0, 0}, Vec3Mm{1'799, 0, 0}) == 0 && crossed(Vec3Mm{0, 0, 0}, Vec3Mm{1'800, 0, 0}) == 1));
        CHECK((crossed(Vec3Mm{2'000, 0, -5'000}, Vec3Mm{2'000, 0, 5'000}) == 1));
        CHECK((crossed(Vec3Mm{1'000, 0, -5'000}, Vec3Mm{1'000, 0, 5'000}) == 0));
        CHECK((crossed(Vec3Mm{0, 20'000, 0}, Vec3Mm{40'000, 20'000, 0}) == 0));

        // Against every way without a repeated point, in 40 random caves of nine points
        std::uint64_t state = 0x1234'5678'9ABC'DEF1ull;
        auto next = [&state](std::uint64_t below) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return static_cast<std::int64_t>(state % below);
        };
        std::size_t compared = 0, wrong = 0;
        for (int cave = 0; cave < 40; ++cave) {
            constexpr int kPoints = 9;
            SoundField field;
            std::array<Vec3Mm, kPoints> at{};
            std::array<bool, kPoints> last_closed{};
            std::array<std::array<bool, kPoints>, kPoints> leg{}, leg_closed{};
            for (int i = 0; i < kPoints; ++i) {
                at[static_cast<std::size_t>(i)] = Vec3Mm{next(24'000), next(6'000), next(24'000)};
                last_closed[static_cast<std::size_t>(i)] = next(4) == 0;
                field.add_point(at[static_cast<std::size_t>(i)]);
            }
            for (int i = 0; i < kPoints; ++i) {
                for (int j = i + 1; j < kPoints; ++j) {
                    if (next(3) != 0) continue;
                    const auto a = static_cast<std::size_t>(i), b = static_cast<std::size_t>(j);
                    leg[a][b] = leg[b][a] = true;
                    leg_closed[a][b] = leg_closed[b][a] = next(4) == 0;
                    field.add_leg(i, j, leg_closed[a][b]);
                }
            }
            const Vec3Mm source{next(24'000), 0, next(24'000)}, ear{next(24'000), 0, next(24'000)};
            const auto sound = simulation::hammer_bands(72);
            const bool first_closed = cave % 2 == 1;
            field.spread(source, {{0, false}, {1, first_closed}}, work);
            auto length = [](Vec3Mm a, Vec3Mm b) {
                const std::int64_t x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
                return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(x * x + y * y + z * z)));
            };
            std::array<std::int32_t, kPoints> best{};
            best.fill(-100'000);
            std::array<bool, kPoints> used{};
            auto walk = [&](auto& self, int i, std::int64_t len, int bends, int doors) -> void {
                const auto k = static_cast<std::size_t>(i);
                ++bends;
                const SoundWay whole{len + length(at[k], ear), bends, doors + (last_closed[k] ? 1 : 0)};
                best[k] = std::max(best[k], simulation::sound_level_ddb(sound, whole));
                used[k] = true;
                for (int j = 0; j < kPoints; ++j) {
                    const auto m = static_cast<std::size_t>(j);
                    const int then = doors + (leg_closed[k][m] ? 1 : 0);
                    if (!leg[k][m] || used[m] || bends + 4 * then > SoundField::kMaxUnits) continue;
                    if (len + length(at[k], at[m]) <= SoundField::kMaxWayMm)
                        self(self, j, len + length(at[k], at[m]), bends, then);
                }
                used[k] = false;
            };
            for (const int i : {0, 1})
                walk(walk, i, length(source, at[static_cast<std::size_t>(i)]), 0, (i == 1 && first_closed) ? 1 : 0);
            for (int i = 0; i < kPoints; ++i) {
                const auto found = field.way_through({i, last_closed[static_cast<std::size_t>(i)]}, ear, sound);
                const std::int32_t level = found ? simulation::sound_level_ddb(sound, *found) : -100'000;
                ++compared;
                if (level != best[static_cast<std::size_t>(i)]) ++wrong;
            }
        }
        CHECK_MSG(wrong == 0u && compared == 360u,
                  "5.5c: " + std::to_string(wrong) + " of " + std::to_string(compared) + " ways are not the loudest");
    }

    // 5.5d ALG-PERCEPTION-CHEMICAL-v3 (§11.4): scent goes with the air of Hcal, never against it
    {
        world::World wc = world::World::create(seed, *config::resolve_rule_stack("determinism_reference", seed));
        auto chamber = [](std::uint64_t id, ChunkCoord3D c, std::int32_t pressure) {
            world::HydroChamberNode n{};
            n.id = StableId{0x5D0Cull, id};
            n.chunk = c;
            n.floor_y_mm = -120'000LL;
            n.ceil_y_mm = -100'000LL;
            n.vented = true;
            n.sealed = false;
            n.temperature_mK = 286'000;
            n.pressure_Pa = pressure;
            return n;
        };
        constexpr ChunkCoord3D kUp{0, 0, 0}, kSource{1, 0, 0}, kDown{2, 0, 0}, kLast{3, 0, 0};
        wc.Hcal.chambers = {chamber(1, kUp, 102'600), chamber(2, kSource, 102'200), chamber(3, kDown, 101'800),
                            chamber(4, kLast, 101'400)};
        for (std::uint32_t i = 0; i < 3u; ++i)
            wc.Hcal.conduits.push_back(world::HydroConduitEdge{i, i + 1u, world::HydraulicEdgeModelId::FreeSurfaceWeir,
                                                               0LL, 0LL, 32'768u, 120LL});
        auto scent = [&](std::size_t i) { return wc.Hcal.chambers[i].scent_intensity_q16; };
        simulation::RecordedCommand smell{};
        smell.command_type = "player_scent";
        smell.chunk = kSource;
        smell.arg0 = 50'000;
        std::size_t stronger_than_source = 0;
        for (int t = 0; t < 400; ++t) {
            simulation::apply_recorded_command(wc, smell);
            // The wind of this test does not die down
            for (std::size_t i = 0; i < 4u; ++i)
                wc.Hcal.chambers[i].pressure_Pa = 102'600 - 400 * static_cast<std::int32_t>(i);
            simulation::step_three_zone_gases_and_wind(wc, 6'000);
            if (scent(2) > 50'000 || scent(3) > scent(2)) ++stronger_than_source;
        }
        CHECK(wc.Hcal.conduits[0].last_air_flux_mL > 0 && wc.Hcal.conduits[2].last_air_flux_mL > 0);
        CHECK_MSG(scent(0) == 0 && scent(2) > simulation::kScentThresholdQ16 && stronger_than_source == 0u,
                  "5.5d: scent upwind " + std::to_string(scent(0)) + ", at the source " + std::to_string(scent(1)) +
                      ", downwind " + std::to_string(scent(2)) + " and " + std::to_string(scent(3)) + "; " +
                      std::to_string(stronger_than_source) + " steps stronger than what came in");
        CHECK(!simulation::trace_scent(wc, kUp));
        const auto here = simulation::trace_scent(wc, kSource);
        CHECK(here && here->from_here && here->upwind == kSource);
        const auto down = simulation::trace_scent(wc, kDown);
        CHECK(down && !down->from_here && down->upwind == kSource && down->strength_q16 == scent(2) &&
              down->plume_id == here->plume_id);
        // With the wind turned the same smell leads nowhere: no air comes in from the source
        for (auto& c : wc.Hcal.conduits)
            c.last_air_flux_mL = -c.last_air_flux_mL;
        const auto turned = simulation::trace_scent(wc, kDown);
        CHECK(turned && !(turned->upwind == kSource));
        // Below a quarter of the scale nothing is smelled, and a room without a chamber has no smell
        wc.Hcal.chambers[2].scent_intensity_q16 = simulation::kScentThresholdQ16 - 1;
        CHECK(!simulation::trace_scent(wc, kDown));
        CHECK((!simulation::trace_scent(wc, ChunkCoord3D{9, 0, 0})));
    }

    // 5.6 Strict Epistemic Separation (Kappa != Theta)
    const ObjectId npc_id{777, 1};
    auto& ak = w.Kappa.agent_knowledge[npc_id];
    ak.agent_id = npc_id;
    ak.visited_chunks = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}};
    ak.beliefs.push_back(world::BeliefRecord{w.Theta.artifacts[0].artifact_id, ChunkCoord3D{1, 0, 0},
                                             "Artifact still in old vault", 50000, WorldTime{100}, true});
    // Objective Theta moves artifact to (5, -2, 3), while NPC's Kappa stays stale.
    w.Theta.artifacts[0].current_chunk = ChunkCoord3D{5, -2, 3};
    const auto map_item = simulation::author_npc_parchment_map(w, npc_id);
    CHECK(map_item.contains_outdated_drift);
    CHECK(map_item.known_chunks.size() == 2u);

    // 5.7 BLAKE3-Checksummed Deterministic Session Replay (ISLWE-REPLAY-V4) & Tamper Rejection (§11.4, §16.1.5)
    {
        const Seed128 rseed = seed128_from_u64(0x9988776655443322ull, 0x1122334455667788ull);
        const auto rrules = *config::resolve_rule_stack("default", rseed);
        world::World rw = world::World::create(rseed, rrules);
        simulation::run_world_genesis(rw, rrules.identity.history_years);

        simulation::ClockSession recorder(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
        std::vector<simulation::ReplayCheckpoint> cps;
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "craft", 0, 0, 0, 0, {}, ""});
        recorder.advance_real_time(rw, 150 * kTicksPerMillisecond);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "sluice", 0, 32768, 0, 0, {}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 150 * kTicksPerMillisecond);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "excavate", 16000, 12000, 16000, 800,
                                                                  ChunkCoord3D{0, 0, 0}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 100 * kTicksPerMillisecond);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "blaze", 16384, 11200, 15000, 0,
                                                                  ChunkCoord3D{0, 0, 0}, "GAS"});
        recorder.record_and_apply(rw,
                                  simulation::RecordedCommand{rw.Omega.now, "player_state", 16384, 12320, 15200,
                                                              (92LL << 16) | (1LL << 8), ChunkCoord3D{0, 0, 0}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 200 * kTicksPerMillisecond);

        simulation::ReplaySession sess{};
        sess.master_seed = rseed;
        sess.preset_id = "default";
        sess.history_years = rrules.identity.history_years;
        sess.fixed_step_ticks = kEnvStepTicks20Hz;
        sess.end_tick = rw.Omega.now;
        sess.identity_hash = rrules.identity_hash;
        sess.gameplay_hash = rrules.gameplay_hash;
        sess.expected_final_hash = rw.compute_authoritative_hash();
        sess.commands = recorder.recorded_log();
        sess.checkpoints = cps;

        Blake3Hash digest{};
        const std::string checksummed_json = sess.to_canonical_json_checksummed(&digest);
        const auto parsed_sess = simulation::ReplaySession::from_json_verified(checksummed_json);
        CHECK(parsed_sess.has_value());
        const auto vr = simulation::run_verified_replay(*parsed_sess);
        CHECK(vr.ok && vr.commands_applied == 5u && vr.checkpoints_verified == 3u &&
              vr.actual_final_hash == sess.expected_final_hash);

        // Adversarial tamper test: alter payload without updating session_blake3 -> MUST reject with ChecksumFailure.
        std::string tampered = checksummed_json;
        const auto pos = tampered.find("\"GAS\"");
        CHECK(pos != std::string::npos);
        tampered[pos + 1] = 'X';
        const auto bad_parse = simulation::ReplaySession::from_json_verified(tampered);
        CHECK(!bad_parse.has_value() && bad_parse.error().kind == FailureKind::ChecksumMismatch);

        // Intermediate checkpoint divergence rejection: corrupt checkpoint[1] hash -> MUST fail closed.
        simulation::ReplaySession bad_cp = sess;
        bad_cp.checkpoints[1].state_hash[0] ^= 0xFFu;
        const auto vr_cp = simulation::run_verified_replay(bad_cp);
        CHECK(!vr_cp.ok && vr_cp.checkpoints_verified == 1u);

        // Rule-hash mismatch rejection: corrupt identity_hash -> run_verified_replay MUST fail closed.
        simulation::ReplaySession mismatched = sess;
        mismatched.identity_hash[0] ^= 0xFFu;
        const auto vr_mismatch = simulation::run_verified_replay(mismatched);
        CHECK(!vr_mismatch.ok);
    }

    // 5.5 Parallel Simulation Determinism (1T == 4T Bit-Identical) & StateProposal Conflict Resolution (§3.3, §7.2)
    {
        auto build_multi_world = [&]() -> world::World {
            world::World wm = world::World::create(seed, rs);
            simulation::run_world_genesis(wm, 200u);
            for (std::int64_t cx = 0; cx < 3; ++cx) {
                (void)simulation::enable_coupled_surge_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u);
                (void)simulation::enable_spatial_gas_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u, 420, -160);
            }
            (void)simulation::inject_flash_flood_surge(wm, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 6'000'000LL, 0u);
            // Populate >= 16 chambers, spans, and ecology regions so ALL 6 parallelized phases fan out on 4T.
            for (std::int64_t k = 0; k < 18; ++k) {
                world::HydroChamberNode ch = wm.Hcal.chambers[0];
                ch.id = StableId{8000ull + static_cast<std::uint64_t>(k), 1};
                ch.chunk = ChunkCoord3D{k, 0, 1};
                ch.exposes_sulfide = ((k & 1) == 0);
                wm.Hcal.chambers.push_back(ch);

                world::StructuralSpan sp{};
                sp.id = StableId{9000ull + static_cast<std::uint64_t>(k), 1};
                sp.chunk = ChunkCoord3D{k, -1, 0};
                sp.rock_unit_id = 3u;
                sp.gsi = (k == 0) ? 32 : 68;
                sp.sigma_ci_mpa = (k == 0) ? 20 : 85;
                sp.density_kg_m3 = 2450;
                sp.span_mm = (k == 0) ? 19'000 : 7'000;
                sp.arch_thickness_mm = (k == 0) ? 550 : 2'600;
                sp.depth_m = 420;
                wm.Rho.spans.push_back(sp);

                if (!wm.Lambda.regions.empty()) {
                    world::RegionEcology reg = wm.Lambda.regions.begin()->second;
                    reg.region_chunk = ChunkCoord3D{k, -1, 1};
                    wm.Lambda.regions[reg.region_chunk] = reg;
                }
            }
            return wm;
        };

        world::World w1 = build_multi_world();
        world::World w4 = build_multi_world();
        JobSystem pool4(4u);
        for (int t = 0; t < 30; ++t) {
            simulation::step_world_tick(w1, kEnvStepTicks20Hz, nullptr);
            simulation::step_world_tick(w4, kEnvStepTicks20Hz, &pool4);
        }
        CHECK_MSG(w1.compute_authoritative_hash() == w4.compute_authoritative_hash(),
                  "Parallel 4T step_world_tick diverged from 1T single-threaded hash!");

        // Direct StateProposal deterministic conflict resolution (order-invariant priority DESC + AABB exclusivity)
        world::StateProposal p_hi{};
        p_hi.proposer_id = StableId{1, 1};
        p_hi.priority = 200u;
        p_hi.sequence = 1u;
        p_hi.exclusive = true;
        p_hi.conflict_aabb = AabbMm{{0, 0, 0}, {1000, 1000, 1000}};
        p_hi.payload = "roof_a";

        world::StateProposal p_lo{};
        p_lo.proposer_id = StableId{2, 1};
        p_lo.priority = 100u;
        p_lo.sequence = 2u;
        p_lo.exclusive = true;
        p_lo.conflict_aabb = AabbMm{{500, 500, 500}, {1500, 1500, 1500}};
        p_lo.payload = "roof_b";

        world::StateProposal p_ok{};
        p_ok.proposer_id = StableId{3, 1};
        p_ok.priority = 150u;
        p_ok.sequence = 3u;
        p_ok.exclusive = true;
        p_ok.conflict_aabb = AabbMm{{3000, 0, 0}, {4000, 1000, 1000}};
        p_ok.payload = "roof_c";

        std::vector<world::StateProposal> order_a{p_lo, p_ok, p_hi};
        std::vector<world::StateProposal> order_b{p_hi, p_lo, p_ok};
        const auto res_a = world::resolve_proposals_deterministic(order_a);
        const auto res_b = world::resolve_proposals_deterministic(order_b);
        CHECK(res_a.accepted.size() == 2u && res_a.rejected.size() == 1u);
        CHECK(res_a.accepted[0].proposer_id == p_hi.proposer_id && res_a.accepted[1].proposer_id == p_ok.proposer_id);
        CHECK(res_a.rejected[0].proposer_id == p_lo.proposer_id);
        CHECK(res_a.accepted.size() == res_b.accepted.size() && res_a.rejected.size() == res_b.rejected.size());
        CHECK(res_a.accepted[0].proposer_id == res_b.accepted[0].proposer_id);

        // Non-exclusive proposal overlapping accepted exclusive spatial AABB must be rejected (§4.2.1)
        world::StateProposal p_non_excl{};
        p_non_excl.proposer_id = StableId{4, 1};
        p_non_excl.priority = 120u;
        p_non_excl.sequence = 1u;
        p_non_excl.exclusive = false;
        p_non_excl.conflict_aabb = AabbMm{{200, 200, 200}, {800, 800, 800}};
        p_non_excl.payload = "overlap_non_excl";
        const auto res_ne = world::resolve_proposals_deterministic({p_non_excl, p_hi});
        CHECK(res_ne.accepted.size() == 1u && res_ne.accepted[0].proposer_id == p_hi.proposer_id);
        CHECK(res_ne.rejected.size() == 1u && res_ne.rejected[0].proposer_id == p_non_excl.proposer_id);
    }

    // 5.10 Fixed 20 Hz Timestep Invariance across 30 / 60 / 144 FPS Schedules + Catch-up Cap (Part A §3, AP1-B3)
    {
        auto flat_floor_sdf = [](Vec3Mm p) noexcept -> std::int64_t { return p.y; };
        struct FpsRunResult {
            std::int64_t end_ticks{0};
            std::uint64_t total_steps{0};
            Blake3Hash world_hash{};
            QuantizedWorldPoint char_pos{};
            Vec3Mm char_vel{};
        };
        auto run_at_fps = [&](int fps) -> FpsRunResult {
            world::World wf = world::World::create(seed, rs);
            simulation::run_world_genesis(wf, 50u);
            simulation::ClockSession clk(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);

            physics::CharacterBody ch{};
            ch.pos = QuantizedWorldPoint{2000, 0, 2000};
            ch.grounded = true;
            physics::MoveInput in{};
            in.wish_dir_x_q16 = 65536;
            in.sprint = true;
            physics::EnvironmentProbe env{};

            // Simulate exact 1,000,000 us (1.0 second) at the given render FPS with sub-ms remainder carry
            const std::uint64_t total_target_us = 1'000'000u;
            const std::uint64_t frame_us = total_target_us / static_cast<std::uint64_t>(fps);
            std::uint64_t elapsed_total_us = 0u;
            std::uint64_t rem_us = 0u;
            while (elapsed_total_us < total_target_us) {
                const std::uint64_t step_us = std::min(frame_us, total_target_us - elapsed_total_us);
                elapsed_total_us += step_us;
                const std::uint64_t tot_us = step_us + rem_us;
                const std::int32_t el_ms = static_cast<std::int32_t>(tot_us / 1000u);
                rem_us = tot_us % 1000u;

                (void)clk.advance_real_time_with_callback(
                    wf, static_cast<std::int64_t>(el_ms) * kTicksPerMillisecond,
                    [&](std::int64_t dt_ticks) {
                        physics::PhysicsWorld::move_character(
                            ch, in, env, flat_floor_sdf, static_cast<std::int32_t>(dt_ticks / kTicksPerMillisecond));
                    },
                    nullptr, 5u);
            }
            return FpsRunResult{wf.Omega.now.ticks, clk.total_steps(), wf.compute_authoritative_hash(), ch.pos,
                                ch.vel_mm_s};
        };

        const auto r30 = run_at_fps(30);
        const auto r60 = run_at_fps(60);
        const auto r144 = run_at_fps(144);
        CHECK(r30.end_ticks == kWorldTicksPerSecond && r30.total_steps == 20u);
        CHECK(r60.end_ticks == kWorldTicksPerSecond && r60.total_steps == 20u);
        CHECK(r144.end_ticks == kWorldTicksPerSecond && r144.total_steps == 20u);
        CHECK_MSG(r30.world_hash == r60.world_hash && r60.world_hash == r144.world_hash,
                  "Authoritative world hash differed between 30/60/144 FPS schedules!");
        CHECK_MSG(r30.char_pos == r60.char_pos && r60.char_pos == r144.char_pos,
                  "Character position differed between 30/60/144 FPS schedules!");
        CHECK(r30.char_pos.x_mm > 5000); // Actually moved forward
        CHECK(r30.char_vel == r60.char_vel && r60.char_vel == r144.char_vel);

        // Spiral-of-death catch-up cap: 5,000 ms stall executes at most 5 fixed steps and clears backlog
        world::World wcap = world::World::create(seed, rs);
        simulation::ClockSession cap_clk(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
        const std::uint32_t ran_steps = cap_clk.advance_real_time(wcap, 5000 * kTicksPerMillisecond, nullptr, 5u);
        CHECK(ran_steps == 5u && cap_clk.total_steps() == 5u && cap_clk.accumulator_ticks() == 0);
        CHECK(cap_clk.interpolation_alpha() == 0.0f);
    }

    // 5.8 Commit E: Recipe CO2 routed to crafting hold's chamber (AP4-B7) & Replay set_tier/enable_grids/sync_chunk
    // parity (AP8-B3)
    {
        world::World wc = world::World::create(seed, rs);
        simulation::run_world_genesis(wc, 100u);
        CHECK(wc.Xi.holds.size() >= 2u && wc.Hcal.chambers.size() >= 2u);
        const std::int64_t ch0_co2_before = wc.Hcal.chambers[0].gas_umol[0][2];
        const std::int64_t ch1_co2_before = wc.Hcal.chambers[1].gas_umol[0][2];
        // Recipe #2 (smelt_iron) emits 1000 g CO2; execute in hold 1 -> must vent to chamber 1, NOT chamber 0!
        CHECK(simulation::execute_recipe(wc, 1u, 2u));
        CHECK_MSG(wc.Hcal.chambers[0].gas_umol[0][2] == ch0_co2_before,
                  "Recipe CO2 from hold 1 leaked into chamber 0 (AP4-B7)");
        CHECK_MSG(wc.Hcal.chambers[1].gas_umol[0][2] > ch1_co2_before,
                  "Recipe CO2 from hold 1 was not routed to hold 1's chamber (AP4-B7)");

        // Replay session with set_tier + enable_grids + sync_chunk + craft + shore reproduces bit-identical hash
        // (AP8-B3)
        world::World w_rec = world::World::create(seed, rs);
        simulation::run_world_genesis(w_rec, 100u);
        simulation::ClockSession rclk(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
        rclk.record_and_apply(w_rec,
                              simulation::RecordedCommand{{}, "set_tier", 4, 0, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(
            w_rec, simulation::RecordedCommand{{}, "enable_grids", 0, 320, -140, 1, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(w_rec,
                              simulation::RecordedCommand{{}, "shore", 1200, 0, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(w_rec, simulation::RecordedCommand{{}, "craft", 0, 8, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.advance_real_time(w_rec, 250 * kTicksPerMillisecond);
        simulation::ReplaySession s_e{};
        s_e.master_seed = seed;
        s_e.preset_id = "default";
        s_e.history_years = 100u;
        s_e.fixed_step_ticks = kEnvStepTicks20Hz;
        s_e.end_tick = w_rec.Omega.now;
        s_e.identity_hash = rs.identity_hash;
        s_e.gameplay_hash = rs.gameplay_hash;
        s_e.expected_final_hash = w_rec.compute_authoritative_hash();
        s_e.commands = rclk.recorded_log();
        const auto vr_e = simulation::run_verified_replay(s_e);
        CHECK_MSG(vr_e.ok && vr_e.actual_final_hash == s_e.expected_final_hash,
                  "Replay with set_tier/enable_grids/shore/craft failed bit-identity: " + vr_e.error);
    }

    // 5.9 Commit G: Causal Genesis, Rumors, Exact Biomass Ledger, Regime Filtering, Queued Recipes, Caravans, R4
    // Demotion & Rescues Covers AP1-A1/B14/C1/C4, AP4-A6..A9/B9/C1..C3/C7/C8/D2/D4/E6/E8
    {
        // A. AP4-E6: Field-by-field literal spec table verification (12 species, 18 goods, 12 recipes, 3 reference
        // cultures)
        const auto& sp_cat = simulation::species_catalog();
        const auto& gd_cat = simulation::goods_catalog();
        const auto& rc_cat = simulation::recipes_catalog();
        const auto& cult_cat = world::reference_cultures();
        CHECK(sp_cat.size() == 12u && gd_cat.size() == 18u && rc_cat.size() == 12u && cult_cat.size() == 3u);
        {
            struct ExpSpecies {
                std::uint8_t id;
                const char* logical_id;
                std::uint8_t trophic;
                std::int64_t mass_mg;
                std::uint8_t min_r;
                std::uint8_t max_r;
                bool blind;
            };
            constexpr std::array<ExpSpecies, 12> kSpecSpecies = {{
                {0, "species.chemo_mat", 0, 1'000, 0, 4, false},
                {1, "species.abyssal_lithotroph", 0, 800, 4, 5, false},
                {2, "species.glow_fungus", 0, 25'000, 0, 3, false},
                {3, "species.mycelial_cord", 0, 15'000, 1, 3, false},
                {4, "species.cave_isopod", 1, 1'800, 0, 3, false},
                {5, "species.cave_cricket", 1, 3'200, 0, 2, false},
                {6, "species.blind_cavefish", 1, 18'000, 1, 3, true},
                {7, "species.vent_tubeworm", 1, 140'000, 3, 5, true},
                {8, "species.snare_glowworm", 2, 4'500, 0, 2, true},
                {9, "species.cave_salamander", 2, 42'000, 0, 3, true},
                {10, "species.cave_bat", 2, 28'000, 0, 1, false},
                {11, "species.echo_stalker", 2, 950'000, 2, 4, true},
            }};
            for (std::size_t i = 0; i < 12u; ++i) {
                CHECK(sp_cat[i].id == kSpecSpecies[i].id && sp_cat[i].logical_id == kSpecSpecies[i].logical_id &&
                      sp_cat[i].trophic_level == kSpecSpecies[i].trophic &&
                      sp_cat[i].adult_mass_mg == kSpecSpecies[i].mass_mg &&
                      sp_cat[i].min_regime == kSpecSpecies[i].min_r && sp_cat[i].max_regime == kSpecSpecies[i].max_r &&
                      sp_cat[i].blind_predator == kSpecSpecies[i].blind);
            }
            struct ExpGood {
                std::uint8_t id;
                const char* logical_id;
                std::int32_t credits;
                std::int32_t mass_g;
            };
            constexpr std::array<ExpGood, 18> kSpecGoods = {{
                {0, "good.water", 4, 1000},
                {1, "good.organic_substrate", 6, 500},
                {2, "good.rations", 12, 500},
                {3, "good.timber", 14, 4000},
                {4, "good.wood_scrap", 2, 500},
                {5, "good.coal_lump", 16, 2000},
                {6, "good.ore_lump", 20, 3000},
                {7, "good.slag", 2, 500},
                {8, "good.iron_ingot", 52, 2000},
                {9, "good.steel_ingot", 90, 2000},
                {10, "good.lamp_oil", 24, 500},
                {11, "good.tools", 80, 2500},
                {12, "good.broken_tool", 15, 2500},
                {13, "good.climb_piton", 35, 500},
                {14, "good.rope_coil", 38, 1000},
                {15, "good.sulfur_salt", 28, 500},
                {16, "good.medicine", 65, 250},
                {17, "good.crystal_shard", 95, 500},
            }};
            for (std::size_t i = 0; i < 18u; ++i) {
                CHECK(gd_cat[i].id == kSpecGoods[i].id && gd_cat[i].logical_id == kSpecGoods[i].logical_id &&
                      gd_cat[i].base_credits == kSpecGoods[i].credits && gd_cat[i].unit_mass_g == kSpecGoods[i].mass_g);
            }
            struct ExpRecipe {
                std::uint8_t id;
                const char* recipe_id;
                std::int64_t expected_mass_g;
                std::int32_t h2o_sink_g;
                std::int32_t co2_sink_g;
                std::int32_t duration_ticks;
            };
            constexpr std::array<ExpRecipe, 12> kSpecRecipes = {{
                {0, "recipe.cultivate_rations", 2000, 500, 0, 40'000 * 120},
                {1, "recipe.compost_substrate", 2000, 0, 0, 20'000 * 120},
                {2, "recipe.smelt_iron", 8000, 0, 1000, 30'000 * 120},
                {3, "recipe.smelt_iron_charcoal", 10000, 1000, 1000, 35'000 * 120},
                {4, "recipe.refine_steel", 4000, 0, 1000, 35'000 * 120},
                {5, "recipe.forge_tools", 6000, 0, 0, 25'000 * 120},
                {6, "recipe.forge_pitons", 2000, 0, 0, 18'000 * 120},
                {7, "recipe.braid_rope", 1500, 0, 0, 16'000 * 120},
                {8, "recipe.press_lamp_oil", 1000, 0, 0, 20'000 * 120},
                {9, "recipe.extract_sulfur", 3000, 0, 0, 24'000 * 120},
                {10, "recipe.brew_medicine", 1500, 0, 0, 32'000 * 120},
                {11, "recipe.salvage_broken_tool", 2500, 0, 0, 12'000 * 120},
            }};
            for (std::size_t i = 0; i < 12u; ++i) {
                std::int64_t in_g = 0, out_g = 0;
                CHECK(rc_cat[i].id == kSpecRecipes[i].id && rc_cat[i].recipe_id == kSpecRecipes[i].recipe_id &&
                      rc_cat[i].hcal_h2o_sink_g == kSpecRecipes[i].h2o_sink_g &&
                      rc_cat[i].hcal_co2_sink_g == kSpecRecipes[i].co2_sink_g &&
                      rc_cat[i].duration_ticks == kSpecRecipes[i].duration_ticks &&
                      simulation::verify_recipe_gram_balance(rc_cat[i], &in_g, &out_g) &&
                      in_g == kSpecRecipes[i].expected_mass_g && out_g == kSpecRecipes[i].expected_mass_g);
            }
            CHECK(cult_cat[0].id == world::CultureId::Delver && cult_cat[0].name == "Delver" &&
                  cult_cat[0].hold_names[0] == "Khar-Dum" && cult_cat[1].id == world::CultureId::Deepfolk &&
                  cult_cat[1].name == "Deepfolk" && cult_cat[1].hold_names[0] == "Sael-Vora" &&
                  cult_cat[2].id == world::CultureId::Wardens && cult_cat[2].name == "Wardens" &&
                  cult_cat[2].hold_names[0] == "Ironwatch");
        }

        // B. AP1-C1, AP4-C1, AP4-A6, AP4-A9, AP4-D2: Causal genesis varies with seed & years, instantiates all 4
        // conduits & stelae
        const Seed128 s1 = seed128_from_u64(1111ull, 2222ull);
        const Seed128 s2 = seed128_from_u64(3333ull, 4444ull);
        world::World w_short = world::World::create(s1, *config::resolve_rule_stack("default", s1));
        world::World w_long = world::World::create(s1, *config::resolve_rule_stack("default", s1));
        world::World w_other = world::World::create(s2, *config::resolve_rule_stack("default", s2));
        simulation::run_world_genesis(w_short, 100u);
        simulation::run_world_genesis(w_long, 450u);
        simulation::run_world_genesis(w_other, 250u);
        CHECK_MSG(w_long.Theta.events.size() > w_short.Theta.events.size(),
                  "history_years must causally scale genesis event count (AP4-C1)");
        CHECK_MSG(w_long.Xi.holds[1].name != w_other.Xi.holds[1].name ||
                      w_long.Xi.holds[1].chunk != w_other.Xi.holds[1].chunk ||
                      w_long.Xi.holds[2].chunk != w_other.Xi.holds[2].chunk,
                  "Distinct seeds must vary genesis hold placement/names (AP1-C1)");
        CHECK(!w_long.Dcal.stelae.empty());
        CHECK(!w_long.Dcal.sdf_edits.empty());
        std::array<bool, 5> seen_conduit{};
        for (const auto& cd : w_long.Hcal.conduits) {
            if (static_cast<std::size_t>(cd.model) < 5u) seen_conduit[static_cast<std::size_t>(cd.model)] = true;
        }
        CHECK_MSG(seen_conduit[0] && seen_conduit[1] && seen_conduit[2] && seen_conduit[3] && seen_conduit[4],
                  "run_world_genesis must instantiate all 5 HydraulicEdgeModelId conduit models (§8.1)");
        // Strict verify_single_custodian_artifacts rejects broken event_chain
        CHECK(simulation::verify_single_custodian_artifacts(w_long));
        world::World w_bad_art = w_long;
        w_bad_art.Theta.artifacts[0].event_chain.push_back(999999ull);
        CHECK(!simulation::verify_single_custodian_artifacts(w_bad_art));

        // C. AP1-A1: Finite-speed RumorPacket propagation into faction_knowledge (NOT instantaneous!)
        const StableId f0_id = w_long.Sigma.factions[0].id;
        const StableId f2_id = w_long.Sigma.factions[2].id;
        const std::size_t f2_beliefs_0 = w_long.Kappa.faction_knowledge[f2_id].beliefs.size();
        simulation::emit_rumor(w_long, w_long.E.entities[1].id, f0_id, f2_id, ChunkCoord3D{0, 0, 0},
                               ChunkCoord3D{2, 0, 1}, "Chokedamp pocket spreading in south gallery");
        simulation::step_epistemic_rumors(w_long, 12'000); // Dist=3 -> 1500 ms transit; NOT arrived yet!
        CHECK_MSG(w_long.Kappa.faction_knowledge[f2_id].beliefs.size() == f2_beliefs_0,
                  "RumorPacket arrived instantaneously instead of respecting finite transit delay (AP1-A1)");
        simulation::step_epistemic_rumors(w_long, 240'000);
        CHECK_MSG(w_long.Kappa.faction_knowledge[f2_id].beliefs.size() > f2_beliefs_0,
                  "RumorPacket failed to deliver to target faction_knowledge after transit delay (AP1-A1)");

        // D. AP1-B14, AP4-A7, AP4-E8: Exact 0-mg biomass ledger, regime filtering, zero-flux stillness & bounded
        // predators
        {
            world::World we = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            // Shallow epikarst region (regime 0): abyssal_lithotroph (idx 1, min_regime=4) must NOT grow!
            world::RegionEcology r0{};
            r0.region_chunk = ChunkCoord3D{0, 0, 0};
            r0.e_sulfide_iron = 120'000;
            r0.e_detritus = 60'000;
            r0.biomass_mg = {200'000, 10'000, 150'000, 0, 40'000, 30'000, 0, 0, 15'000, 12'000, 10'000, 0};
            // Deep cratonic region (regime 4, y = -150*32.768m = -4915m): abyssal_lithotroph (idx 1) MUST grow!
            world::RegionEcology r4{};
            r4.region_chunk = ChunkCoord3D{0, -150, 0};
            r4.e_radiolysis = 80'000;
            r4.e_serpentinization_h2 = 80'000;
            r4.biomass_mg = {50'000, 20'000, 0, 0, 0, 0, 0, 10'000, 0, 0, 0, 5'000};
            // Zero-flux barren region -> exact stillness at 0
            world::RegionEcology rz{};
            rz.region_chunk = ChunkCoord3D{5, 0, 5};
            we.Lambda.regions[r0.region_chunk] = r0;
            we.Lambda.regions[r4.region_chunk] = r4;
            we.Lambda.regions[rz.region_chunk] = rz;

            auto sum_bio = [](const world::RegionEcology& r) -> std::int64_t {
                std::int64_t s = 0;
                for (std::int64_t m : r.biomass_mg)
                    s += m;
                return s;
            };
            const std::int64_t init0 = sum_bio(r0);
            const std::int64_t init4 = sum_bio(r4);
            for (int k = 0; k < 200; ++k)
                simulation::step_ecology(we, 1000);
            const auto& out0 = we.Lambda.regions[r0.region_chunk];
            const auto& out4 = we.Lambda.regions[r4.region_chunk];
            const auto& outz = we.Lambda.regions[rz.region_chunk];

            CHECK_MSG(sum_bio(out0) + out0.detritus_respiration_sink_mg - out0.cumulative_geochem_input_mg == init0,
                      "Shallow region violated exact 0-mg biomass conservation ledger (AP1-B14)");
            CHECK_MSG(sum_bio(out4) + out4.detritus_respiration_sink_mg - out4.cumulative_geochem_input_mg == init4,
                      "Deep region violated exact 0-mg biomass conservation ledger (AP1-B14)");
            CHECK_MSG(out0.biomass_mg[1] < r0.biomass_mg[1],
                      "Out-of-regime abyssal_lithotroph grew in Epikarst regime 0 (AP4-A7)");
            CHECK_MSG(out4.biomass_mg[1] > r4.biomass_mg[1],
                      "In-regime abyssal_lithotroph failed to grow in Cratonic regime 4 (AP4-A7)");
            CHECK_MSG(sum_bio(outz) == 0 && outz.cumulative_geochem_input_mg == 0,
                      "Zero geochemical flux failed exact stillness (AP4-E8)");

            // Bounded predator biomass check over 500 further steps
            const std::int64_t pred_200 =
                out0.biomass_mg[8] + out0.biomass_mg[9] + out0.biomass_mg[10] + out0.biomass_mg[11];
            for (int k = 0; k < 500; ++k)
                simulation::step_ecology(we, 1000);
            const auto& out0_700 = we.Lambda.regions[r0.region_chunk];
            const std::int64_t pred_700 =
                out0_700.biomass_mg[8] + out0_700.biomass_mg[9] + out0_700.biomass_mg[10] + out0_700.biomass_mg[11];
            const std::int64_t t0_700 =
                out0_700.biomass_mg[0] + out0_700.biomass_mg[1] + out0_700.biomass_mg[2] + out0_700.biomass_mg[3];
            CHECK_MSG(pred_700 < t0_700 && pred_700 < pred_200 * 4LL + 200'000LL,
                      "Predator biomass grew unboundedly relative to producers (AP4-E8)");
        }

        // E. AP4-A8, AP4-C3: Queued duration_ticks recipe + moving & returning physical trade caravan (exact 0-g drift)
        {
            world::World wec = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            simulation::run_world_genesis(wec, 100u);
            const std::int64_t mass0 = simulation::total_economy_mass_g(wec);
            const std::int64_t crafted0 = wec.Xi.total_crafted_recipes;
            CHECK(simulation::queue_recipe_job(wec, 0u, 2u)); // smelt_iron, duration=30,000
            CHECK(wec.Xi.active_jobs.size() == 1u && simulation::total_economy_mass_g(wec) == mass0);
            simulation::step_economy(wec, 1'200'000);
            CHECK(wec.Xi.active_jobs.size() == 1u && wec.Xi.total_crafted_recipes == crafted0 &&
                  simulation::total_economy_mass_g(wec) == mass0);
            simulation::step_economy(wec, 3'000'000);
            CHECK(wec.Xi.active_jobs.empty() && wec.Xi.total_crafted_recipes == crafted0 + 1 &&
                  simulation::total_economy_mass_g(wec) == mass0);

            // Physical caravan moves across chunks & returns cargo if destination hold vanishes!
            const std::int64_t src_iron_before = wec.Xi.holds[0].goods_units[8];
            CHECK(simulation::dispatch_trade_caravan(wec, 0u, 1u, 8u, 3));
            CHECK(wec.Xi.caravans.size() == 1u && simulation::total_economy_mass_g(wec) == mass0);
            // Delete destination hold while caravan is in transit -> must reverse & return cargo to hold 0!
            const std::int64_t removed_hold_mass = [&]() {
                std::int64_t g = 0;
                for (std::size_t k = 0; k < 18u; ++k)
                    g += wec.Xi.holds[1].goods_units[k] * gd_cat[k].unit_mass_g;
                return g;
            }();
            wec.Xi.holds.erase(wec.Xi.holds.begin() + 1);
            for (int k = 0; k < 20 && !wec.Xi.caravans.empty(); ++k)
                simulation::step_economy(wec, 120'000);
            CHECK_MSG(wec.Xi.caravans.empty() && wec.Xi.holds[0].goods_units[8] == src_iron_before &&
                          simulation::total_economy_mass_g(wec) == mass0 - removed_hold_mass,
                      "Caravan with missing destination failed to return cargo conserving exact mass (AP4-C3)");
        }

        // F. AP1-C4, AP4-C2, 2.1: Real R0 <-> R4 promotion & demotion conserve 100% water & all 8 gas species
        // without duplication on promotion, without loss on demotion, and with unified fire/breathing gas pool!
        {
            world::World wt = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            simulation::run_world_genesis(wt, 100u);
            for (auto& ch : wt.Hcal.chambers)
                ch.exposes_coal = false;
            const ChunkCoord3D rc = wt.Hcal.chambers[0].chunk;
            // Genesis starts hold 0 at R4: verify chamber 0 holds 0 duplicate moles while its R4 grid is active,
            // then demote to R2 so we test a full clean R2 -> R4 -> R2 -> R0 cycle with zero duplication/loss!
            CHECK_MSG((wt.Hcal.chambers[0].gas_umol[0][1] + wt.Hcal.chambers[0].gas_umol[1][1] +
                       wt.Hcal.chambers[0].gas_umol[2][1]) == 0,
                      "Genesis R4 promotion left duplicate O2 moles in chamber 0 (2.1)");
            simulation::transition_region_tier(wt, rc, world::RealizationTier::R2);
            const std::int64_t w_before_all = simulation::total_hydro_water_mL(wt);
            std::array<std::int64_t, 8> gas_before_all{};
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                gas_before_all[sp] = simulation::total_world_gas_umol(wt, static_cast<world::GasSpecies>(sp));
            }
            const std::int64_t ch0_o2_before = wt.Hcal.chambers[0].gas_umol[0][1] + wt.Hcal.chambers[0].gas_umol[1][1] +
                                               wt.Hcal.chambers[0].gas_umol[2][1];
            CHECK(ch0_o2_before > 0);

            // Promote to R4: chamber 0 gas must MOVE into the spatial grid (ch0 becomes 0; total world gas unchanged!)
            simulation::transition_region_tier(wt, rc, world::RealizationTier::R4);
            CHECK(wt.Hcal.gas_grids.count(rc) == 1u);
            const std::int64_t ch0_o2_while_r4 = wt.Hcal.chambers[0].gas_umol[0][1] +
                                                 wt.Hcal.chambers[0].gas_umol[1][1] +
                                                 wt.Hcal.chambers[0].gas_umol[2][1];
            CHECK_MSG(ch0_o2_while_r4 == 0, "R4 promotion must move chamber gas to grid rather than copying it (2.1)");
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                CHECK_MSG(simulation::total_world_gas_umol(wt, static_cast<world::GasSpecies>(sp)) ==
                              gas_before_all[sp],
                          "R4 promotion duplicated or lost world gas moles (2.1)");
            }

            // Step 40 ticks at R4 with surge + wind + spatial advection; verify exact conservation across tiers!
            (void)simulation::inject_flash_flood_surge(wt, 0u, rc, 12, 12, 250'000LL, 0u);
            for (int t = 0; t < 40; ++t) {
                simulation::step_hydrology(wt, 50);
                simulation::step_flash_flood_grids(wt, 50);
                simulation::step_three_zone_gases_and_wind(wt, 50);
                simulation::step_spatial_gas_grids(wt, 50);
            }
            CHECK_MSG(simulation::total_hydro_water_mL(wt) == w_before_all, "R4 active step drifted water_mL");
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                CHECK_MSG(simulation::total_world_gas_umol(wt, static_cast<world::GasSpecies>(sp)) ==
                              gas_before_all[sp],
                          "R4 active step drifted total world gas moles (2.1)");
            }

            // Inject extra chamber-side O2 into ch0 before demoting to verify demotion ADDS (+=) rather than overwrites
            // (=)
            const std::int64_t bonus_o2 = 12'345LL;
            wt.Hcal.chambers[0].gas_umol[1][1] += bonus_o2;
            const std::int64_t o2_expected_after_demote = gas_before_all[1] + bonus_o2;

            simulation::transition_region_tier(wt, rc, world::RealizationTier::R2);
            CHECK(wt.Hcal.surge_grids.count(rc) == 0u && wt.Hcal.gas_grids.count(rc) == 0u);
            CHECK_MSG(simulation::total_hydro_water_mL(wt) == w_before_all,
                      "R4->R2 surge grid demotion lost water_mL (AP4-C2)");
            CHECK_MSG(simulation::total_world_gas_umol(wt, world::GasSpecies::O2) == o2_expected_after_demote,
                      "R4->R2 gas grid demotion overwrote chamber-side O2 instead of summing (2.1)");
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                if (sp == 1u) continue;
                CHECK_MSG(simulation::total_world_gas_umol(wt, static_cast<world::GasSpecies>(sp)) ==
                              gas_before_all[sp],
                          "R4->R2 gas grid demotion drifted non-O2 species moles (AP4-C2)");
            }

            // Unified fire + player breathing gas pool at R4: a fire in an R4 chamber MUST burn O2 from the active grid
            // so the player's safety lamp reads reduced O2 and increased CO2/CO from the same grid!
            simulation::transition_region_tier(wt, rc, world::RealizationTier::R4);
            const std::int64_t grid_o2_pre_fire = simulation::total_spatial_gas_umol(wt, world::GasSpecies::O2);
            const std::int64_t grid_co2_pre_fire = simulation::total_spatial_gas_umol(wt, world::GasSpecies::CO2);
            world::ActiveFire r4_fire{};
            r4_fire.id = derive_stable_id(wt.Omega.world_key, "TEST/R4_FIRE", s1, 1u);
            r4_fire.chamber_index = 0u;
            r4_fire.gas_zone = 1u;
            r4_fire.fuel_g = 500;
            r4_fire.temperature_mK = 800'000;
            r4_fire.shielded_safety_lamp = false;
            r4_fire.active = true;
            wt.Rho.fires.push_back(r4_fire);
            const auto frep = simulation::step_fire_and_deflagration(wt, 50);
            CHECK_MSG(frep.fires_burned >= 1u,
                      "Fire in R4-promoted chamber failed to burn from active SpatialGasGrid (2.1)");
            const std::int64_t grid_o2_post_fire = simulation::total_spatial_gas_umol(wt, world::GasSpecies::O2);
            const std::int64_t grid_co2_post_fire = simulation::total_spatial_gas_umol(wt, world::GasSpecies::CO2);
            CHECK_MSG(grid_o2_post_fire < grid_o2_pre_fire && grid_co2_post_fire > grid_co2_pre_fire,
                      "Fire in R4 chamber did not consume O2 / emit CO2 in the active SpatialGasGrid (2.1)");
            simulation::transition_region_tier(wt, rc, world::RealizationTier::R0);
            CHECK(wt.Hcal.gas_grids.empty());
        }

        // G. AP4-C7, AP4-C8, AP4-D4: Stock-deducted moving rescue expedition, Kappa_a parchment map & TurnBased
        // ClockSession
        {
            world::World wx = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            simulation::run_world_genesis(wx, 100u);
            const std::int64_t exp_mass_before = simulation::total_economy_mass_g(wx);
            const ChunkCoord3D c0 = wx.Xi.holds[0].chunk;
            const ChunkCoord3D c1 = wx.Xi.holds[1].chunk;
            CHECK(simulation::schedule_hold_expedition(wx, 0u, {c0, c1}, 10'000 * kTicksPerMillisecond));
            // Collapse span in c1 -> expedition becomes trapped causally!
            wx.Rho.spans[1].collapsed = true;
            wx.Omega.now.ticks = 30'000 * kTicksPerMillisecond;
            const std::int64_t pitons_before = wx.Xi.holds[0].goods_units[13];
            const std::uint32_t disp = simulation::step_expeditions_and_rescues(wx);
            CHECK_MSG(disp >= 1u && wx.Xi.holds[0].goods_units[13] < pitons_before &&
                          simulation::total_economy_mass_g(wx) == exp_mass_before,
                      "Rescue expedition must physically deduct supplies from hold conserving mass (AP4-C7)");

            // acquire_map command persists subjective Kappa_a parchment map & TurnBased advance_turn advances exact
            // ticks
            simulation::apply_recorded_command(
                wx, simulation::RecordedCommand{wx.Omega.now, "acquire_map", 0, 0, 0, 0, c0, "North tunnel"});
            const ObjectId pid = wx.E.entities[0].id;
            CHECK(!wx.Kappa.agent_knowledge[pid].maps.empty());
            simulation::ClockSession tclk(simulation::ClockDriverKind::TurnBased, kEnvStepTicks20Hz);
            const std::int64_t t0 = wx.Omega.now.ticks;
            tclk.advance_turn(wx, 500 * kTicksPerMillisecond);
            CHECK(wx.Omega.now.ticks == t0 + 500 * kTicksPerMillisecond && tclk.total_steps() == 10u);
        }

        // H. Commit K: Explicit Zero-Solar-Input assertion in Lambda (AP8-E7) & QA stance/sluice distinction
        // (AP7-C14..C15)
        {
            // Verify every single species in species_catalog() is strictly sunlight-free (no solar/photic species or
            // flux)
            bool all_non_photic = true;
            for (const auto& sp : simulation::species_catalog()) {
                if (sp.logical_id.find("solar") != std::string_view::npos ||
                    sp.logical_id.find("photo") != std::string_view::npos ||
                    sp.logical_id.find("sun") != std::string_view::npos) {
                    all_non_photic = false;
                }
            }
            CHECK_MSG(all_non_photic, "Solar/photic species found in sunlight-free biosphere Lambda (AP8-E7)");
            // With all 4 geochemical/detrital fluxes zeroed, NO species in any regime may grow (zero solar energy!)
            world::World w_nosun = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            world::RegionEcology reg_ns{};
            reg_ns.region_chunk = ChunkCoord3D{0, 0, 0};
            reg_ns.e_sulfide_iron = 0;
            reg_ns.e_serpentinization_h2 = 0;
            reg_ns.e_radiolysis = 0;
            reg_ns.e_detritus = 0;
            reg_ns.biomass_mg = {50'000, 10'000, 50'000, 20'000, 10'000, 10'000,
                                 5'000,  5'000,  3'000,  3'000,  2'000,  1'000};
            const std::int64_t t0_init =
                reg_ns.biomass_mg[0] + reg_ns.biomass_mg[1] + reg_ns.biomass_mg[2] + reg_ns.biomass_mg[3];
            w_nosun.Lambda.regions[reg_ns.region_chunk] = reg_ns;
            for (int i = 0; i < 40; ++i)
                simulation::step_ecology(w_nosun, static_cast<std::int32_t>(kWorldTicksPerSecond));
            const auto& ns_after = w_nosun.Lambda.regions[reg_ns.region_chunk];
            const std::int64_t t0_after =
                ns_after.biomass_mg[0] + ns_after.biomass_mg[1] + ns_after.biomass_mg[2] + ns_after.biomass_mg[3];
            CHECK_MSG(ns_after.cumulative_geochem_input_mg == 0 && t0_after <= t0_init,
                      "Zero-geochemical-flux region gained primary producer biomass (implicit solar input, AP8-E7)");

            // AP7-C14..C15: QA stance persistence & distinct toggle_nearest_sluice behavior
            world::World w_qa = world::World::create(s1, *config::resolve_rule_stack("default", s1));
            simulation::run_world_genesis(w_qa, 80u);
            runtime::InfiniteWorldStreamer qa_st(s1, 1u, 16u, 320u);
            qa_st.set_attached_world(&w_qa);
            constexpr ChunkCoord3D c_qa_fl{-1, -3, -1};
            const auto pc_qa = qa_st.ensure_plan(c_qa_fl.x, c_qa_fl.y, c_qa_fl.z);
            CHECK(pc_qa && pc_qa->archetype == runtime::ChunkArchetype::FloodedGrotto && pc_qa->has_water);
            float qlx = 16.384f, qly = 12.4f, qlz = 16.384f;
            qa_st.teleport_to_chunk(c_qa_fl.x, c_qa_fl.y, c_qa_fl.z, qlx, qly, qlz, false);
            qa_st.flush_streaming();
            const auto pg = qa_st.ensure_plan(c_qa_fl.x, c_qa_fl.y, c_qa_fl.z);
            const float wy0 = qa_st.effective_chunk_water_ly(*pg);
            std::string sl_msg;
            CHECK(qa_st.toggle_nearest_sluice(qlx, qly, qlz, &sl_msg));
            CHECK(!sl_msg.empty());
            runtime::FpsControllerState qctrl{};
            qa_st.step_living_entities(qlx, qly, qlz, qctrl, 0.25f);
            CHECK(qa_st.effective_chunk_water_ly(*pg) > wy0 + 0.01f);
            // Verify stance inputs (crouch & crawl) genuinely update posture & eye height
            qa_st.teleport_to_chunk(0, 0, 0, qlx, qly, qlz, false);
            qa_st.step_fps_controller(qlx, qly, qlz, qctrl, 0.0f, 0.0f, 0.0f, false, false, true, false, 0.05f);
            CHECK(qctrl.crouching && !qctrl.crawling && qctrl.eye_height_m < 1.30f);
            qa_st.step_fps_controller(qlx, qly, qlz, qctrl, 0.0f, 0.0f, 0.0f, false, false, false, true, 0.05f);
            CHECK(qctrl.crawling && !qctrl.crouching && qctrl.eye_height_m < 0.75f);

            // I. A-03 (1.15): 30 Hz / 60 Hz / 144 Hz real-time frame-rate invariance over 2.000 s (40 fixed 50 ms
            // ticks)
            auto run_at_fps = [&](std::uint64_t hz) {
                world::World wf = world::World::create(s1, *config::resolve_rule_stack("default", s1));
                simulation::run_world_genesis(wf, 50u);
                simulation::ClockSession clk(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
                physics::CharacterBody body{};
                body.pos = QuantizedWorldPoint{16'384, 12'000, 16'384};
                physics::EnvironmentProbe ep{};
                auto flat_floor = [](Vec3Mm p) noexcept -> std::int64_t { return p.y - 12'000LL; };
                std::uint64_t rem_us = 0u;
                std::uint64_t total_us = 0u;
                constexpr std::uint64_t kTargetUs = 2'000'000u; // Exact 2.000 s = 40 fixed 50 ms steps
                while (total_us < kTargetUs) {
                    const std::uint64_t dt_us = std::min<std::uint64_t>(1'000'000u / hz, kTargetUs - total_us);
                    total_us += dt_us;
                    const std::uint64_t acc = rem_us + dt_us;
                    const std::int32_t ms = static_cast<std::int32_t>(acc / 1000u);
                    rem_us = acc % 1000u;
                    (void)clk.advance_real_time_with_callback(
                        wf, static_cast<std::int64_t>(ms) * kTicksPerMillisecond,
                        [&](std::int64_t step_ticks) {
                            physics::MoveInput mv{};
                            mv.wish_dir_x_q16 = 65536;
                            mv.wish_dir_z_q16 = -32768;
                            mv.sprint = (clk.total_steps() % 4u) == 0u;
                            physics::PhysicsWorld::move_character(
                                body, mv, ep, flat_floor, static_cast<std::int32_t>(step_ticks / kTicksPerMillisecond));
                        },
                        nullptr, 5u);
                }
                return std::pair{wf.compute_authoritative_hash(), body};
            };
            const auto [h30, b30] = run_at_fps(30u);
            const auto [h60, b60] = run_at_fps(60u);
            const auto [h144, b144] = run_at_fps(144u);
            CHECK_MSG(h30 == h60 && h60 == h144,
                      "A-03: 30/60/144 Hz frame loops produced divergent authoritative World hashes!");
            CHECK_MSG(b30.pos == b60.pos && b60.pos == b144.pos && b30.vel_mm_s == b60.vel_mm_s &&
                          b60.vel_mm_s == b144.vel_mm_s && b30.pos.x_mm > 16'384LL,
                      "A-03: 30/60/144 Hz frame loops produced divergent CharacterBody kinematics!");
        }

        // J. A replay of an older version is refused with a message that says so: its hashes are of another kind
        for (const auto* old_format : {"ISLWE-REPLAY-V2", "ISLWE-REPLAY-V3", "ISLWE-REPLAY-V4"}) {
            JsonValue pay = JsonValue::object();
            pay["format"] = old_format;
            pay["master_seed_hex"] = hex_encode(s1);
            pay["preset_id"] = "default";
            pay["history_years"] = 200;
            pay["fixed_step_ticks"] = 6'000;
            pay["end_tick"] = 100;
            pay["identity_hash"] = hex_encode(rs.identity_hash);
            pay["gameplay_hash"] = hex_encode(rs.gameplay_hash);
            pay["expected_final_hash"] = hex_encode(Blake3Hash{});
            pay["commands"] = JsonValue::array();
            JsonValue env_j = JsonValue::object();
            env_j["payload"] = pay;
            env_j["session_blake3"] = hex_encode(blake3_hash(pay.to_canonical_json()));
            const auto read = simulation::ReplaySession::from_json_verified(env_j.to_canonical_json());
            const bool current = std::string_view(old_format) == "ISLWE-REPLAY-V4";
            CHECK_MSG(read.has_value() == current,
                      std::string("5.J: the reader of replays decides wrongly on ") + old_format);
            if (!read) {
                CHECK(read.error().kind == FailureKind::SchemaMismatch &&
                      read.error().message.find("only the version that recorded it can play it") != std::string::npos &&
                      read.error().message.find(old_format) != std::string::npos);
            }
        }

        // K. Stage 2 (Phase 2): 23-channel World, H/L/T, EventStub (124B+), FrontierContract, ActiveEntityIndex &
        // 86B FluxReceipt / 56B UPGX ConservationGate (§4.1, §4.2, §16.1.3)
        {
            const Seed128 s2_seed = seed128_from_u64(0x1517E2026ull, 2026u);
            const auto rules2 = *config::resolve_rule_stack("default", s2_seed);
            world::World w2 = world::World::create(s2_seed, rules2);

            // 1. All 23 channels accessible + BranchId seeded + L (FidelityChannel) is strictly derivable
            CHECK(!w2.Omega.branch_id.is_null());
            const Blake3Hash h_base = w2.compute_authoritative_hash();

            w2.L.active_geometry_budget = 4096u;
            w2.L.active_sim_budget = 64u;
            w2.L.chunks[ChunkCoord3D{0, 0, 0}] =
                world::ChunkFidelityBudget{ChunkCoord3D{0, 0, 0}, 2u, world::RealizationTier::R3, 99u};
            CHECK_MSG(w2.compute_authoritative_hash() == h_base,
                      "Mutating derivable FidelityChannel L must not alter authoritative world hash");

            // 2. LockChannel H (Authoritative): duplicate lock rejection & authoritative hash sensitivity
            world::ConstraintLock lk1{
                StableId{0xA1ull, 1u}, StableId{0xB1ull, 1u}, world::LockStrength::Hard, "quest.gate.sealed", "true",
                WorldTime{120'000}};
            CHECK(w2.H.add_lock(lk1));
            CHECK(!w2.H.add_lock(lk1)); // duplicate lock_id rejected
            CHECK(w2.H.find_lock(StableId{0xA1ull, 1u}) != nullptr);
            const Blake3Hash h_after_h = w2.compute_authoritative_hash();
            CHECK(h_after_h != h_base);

            // 3. TemporalChannel T (Authoritative): total order pop_due & authoritative hash sensitivity
            w2.T.schedule(WorldTime{12'000}, 2u, 10u, StableId{1u, 1u}, 5u, 2u, {0x02u});
            w2.T.schedule(WorldTime{6'000}, 1u, 20u, StableId{1u, 1u}, 3u, 1u, {0x01u});
            w2.T.schedule(WorldTime{6'000}, 0u, 30u, StableId{1u, 1u}, 4u, 0u, {0x00u});
            const Blake3Hash h_after_t = w2.compute_authoritative_hash();
            CHECK(h_after_t != h_after_h);

            // 4. EventStub (124 + 8*p + 16*l bytes), all 12 WorldEventType ordinals (0..11) & FrontierContract (§4.2.2)
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::ExpeditionFounded) == 0u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::OreVeinDiscovered) == 1u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::MineExcavated) == 2u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::SettlementFounded) == 3u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::ArtifactForged) == 4u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::CustodyTransferred) == 5u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::TreatyOrTrade) == 6u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::SiegeOrSkirmish) == 7u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::AquiferFlood) == 8u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::RoofCollapse) == 9u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::MicroTremor) == 10u);
            static_assert(static_cast<std::uint8_t>(world::WorldEventType::FiredampBlast) == 11u);
            CHECK(static_cast<std::uint8_t>(world::WorldEventType::FiredampBlast) == 11u);
            {
                const world::WorldEvent sample_ev{77ull,
                                                  WorldTime{120'000LL},
                                                  world::WorldEventType::MicroTremor,
                                                  StableId{1u, 2u},
                                                  StableId{3u, 4u},
                                                  ChunkCoord3D{1, -2, 3},
                                                  Vec3Mm{100, 200, 300},
                                                  "tremor"};
                const auto& [ev_seq, ev_ts, ev_tp, ev_act, ev_tgt, ev_cc, ev_mm, ev_sum] = sample_ev;
                CHECK(ev_seq == 77ull && ev_ts.ticks == 120'000LL && ev_tp == world::WorldEventType::MicroTremor &&
                      ev_act == (StableId{1u, 2u}) && ev_tgt == (StableId{3u, 4u}) &&
                      ev_cc == (ChunkCoord3D{1, -2, 3}) && ev_mm.z == 300 && ev_sum == "tremor");
                const auto eid = sample_ev.event_id(w2.Omega);
                CHECK(eid.world == w2.Omega.world_id && eid.branch == w2.Omega.branch_id && eid.sequence == 77ull);

                std::array<bool, 12> genesis_seen{};
                for (const auto& ev : w.Theta.events) {
                    const auto idx = static_cast<std::size_t>(ev.type);
                    CHECK(idx < 12u);
                    if (idx < 12u) genesis_seen[idx] = true;
                }
                for (std::size_t idx = 0u; idx < 10u; ++idx) {
                    CHECK(genesis_seen[idx]); // ordinals 0..9 from run_world_genesis; 10..11 in gate_4
                }
            }
            world::EventStub es{};
            es.world_id = w2.Omega.world_id;
            es.branch_id = w2.Omega.branch_id;
            es.original_event_seq = 42ull;
            es.event_type = static_cast<std::uint16_t>(world::WorldEventType::FiredampBlast);
            es.reserved = 0u;
            es.semantic_tick_v3 = 240'000LL;
            es.scope_id = StableId{0x55ull, 1u};
            es.summary_anchor_id = StableId{0x66ull, 2u};
            es.compacted_range_blake3 = blake3_hash("compact-range");
            es.parent_event_seqs = {10ull, 20ull};
            es.live_object_ids = {StableId{0x77ull, 3u}};
            const auto stub_wire = world::serialize_event_stub(es);
            CHECK_MSG(stub_wire.size() == 124u + 8u * 2u + 16u * 1u,
                      "EventStub wire encoding must equal 124 + 8*parent + 16*live bytes");
            const auto stub_rt = world::deserialize_event_stub(stub_wire);
            CHECK(stub_rt.has_value() && stub_rt->original_event_seq == 42ull &&
                  stub_rt->parent_event_seqs == es.parent_event_seqs && stub_rt->live_object_ids == es.live_object_ids);

            auto stub_bad_res = stub_wire;
            stub_bad_res[42] = 1u; // nonzero reserved
            CHECK(!world::deserialize_event_stub(stub_bad_res).has_value());
            CHECK(!world::deserialize_event_stub(std::span<const std::uint8_t>(stub_wire).first(100u)).has_value());

            w2.Theta.event_stubs.push_back(es);
            w2.Theta.frontier_contracts.push_back(world::FrontierContract{
                StableId{0x88ull, 1u}, ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, WorldTime{120'000},
                world::FrontierContractKind::TradeRoute, StableId{0x99ull, 1u}, blake3_hash("frontier"), false});
            const Blake3Hash h_after_theta = w2.compute_authoritative_hash();
            CHECK(h_after_theta != h_after_t);

            // drop_derivable_caches() clears L while preserving H, T, Theta.event_stubs, Theta.frontier_contracts
            w2.drop_derivable_caches();
            CHECK(w2.L.chunks.empty() && w2.L.active_geometry_budget == 0u && w2.H.locks.size() == 1u &&
                  w2.T.size() == 3u && w2.Theta.event_stubs.size() == 1u && w2.Theta.frontier_contracts.size() == 1u);
            CHECK(w2.compute_authoritative_hash() == h_after_theta);

            const auto popped = w2.T.pop_due(WorldTime{6'000});
            CHECK(popped.size() == 2u && popped[0].phase == 0u && popped[1].phase == 1u && w2.T.size() == 1u);

            // 5. O(1) bidirectional ActiveEntityIndex
            world::ActiveEntityIndex aidx;
            const ObjectId oid1{0xE1ull, 1u};
            const ObjectId oid2{0xE2ull, 2u};
            const auto h1 = aidx.insert(oid1);
            CHECK(h1.has_value() && aidx.find_handle(oid1) == *h1 && aidx.find_object(*h1) == oid1);
            CHECK(!aidx.insert(oid1).has_value()); // duplicate ObjectId rejected
            CHECK(aidx.remove(oid1));
            CHECK(!aidx.is_valid(*h1));
            const auto h2 = aidx.insert(oid2);
            CHECK(h2.has_value() && h2->index == h1->index && h2->generation != h1->generation);
            CHECK(!aidx.is_valid(*h1) && aidx.find_object(*h2) == oid2);

            world::EntityRecord rec1{};
            rec1.id = oid1;
            w2.E.entities.push_back(rec1);
            w2.E.active_index.rebuild_from(w2.E.entities);
            CHECK(w2.E.active_index.size() == 1u && w2.E.active_index.contains(oid1));

            // 6. 86-byte FluxReceipt & 56-byte-header UPGX framing
            const tx::FluxReceipt fr1{StableId{1u, 10u},
                                      StableId{2u, 1u},
                                      StableId{10u, 1u},
                                      StableId{20u, 1u},
                                      6'000LL,
                                      tx::ConservedQuantity::GoodGrams,
                                      3u,
                                      500LL};
            const tx::FluxReceipt fr2{StableId{1u, 11u},
                                      StableId{2u, 1u},
                                      StableId{20u, 1u},
                                      StableId{},
                                      6'000LL,
                                      tx::ConservedQuantity::GoodGrams,
                                      3u,
                                      100LL};
            const auto wire86 = tx::serialize_flux_receipt(fr1);
            CHECK(wire86.size() == 86u);
            const auto fr1_rt = tx::deserialize_flux_receipt(wire86);
            CHECK(fr1_rt.has_value() && *fr1_rt == fr1);

            // 6b. Exact 8-value ConservedQuantity (1..8), field-by-field LE wire offsets, & negative tests (§4.2-R2a)
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::MassMg) == 1u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::EnergyMilliJ) == 2u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::WaterMilliliters) == 3u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::GasMicromoles) == 4u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::GoodGrams) == 5u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::BiomassMg) == 6u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::CurrencyUnits) == 7u);
            static_assert(static_cast<std::uint16_t>(tx::ConservedQuantity::UniqueArtifactCustody) == 8u);
            CHECK(!tx::is_valid_conserved_quantity(static_cast<tx::ConservedQuantity>(0u)));
            CHECK(!tx::is_valid_conserved_quantity(static_cast<tx::ConservedQuantity>(9u)));
            for (std::uint16_t q = 1u; q <= 8u; ++q) {
                CHECK(tx::is_valid_conserved_quantity(static_cast<tx::ConservedQuantity>(q)));
            }
            {
                const tx::FluxReceipt exact_fr{StableId{0x0807060504030201ull, 0x100F0E0D0C0B0A09ull},
                                               StableId{0x1817161514131211ull, 0x201F1E1D1C1B1A19ull},
                                               StableId{0x2827262524232221ull, 0x302F2E2D2C2B2A29ull},
                                               StableId{0x3837363534333231ull, 0x403F3E3D3C3B3A39ull},
                                               static_cast<std::int64_t>(0x4847464544434241ull),
                                               tx::ConservedQuantity::UniqueArtifactCustody,
                                               0x4E4D4C4Bu,
                                               static_cast<std::int64_t>(0x565554535251504Full)};
                const auto ew = tx::serialize_flux_receipt(exact_fr);
                CHECK(ew[0u] == 0x01u && ew[7u] == 0x08u && ew[8u] == 0x09u && ew[15u] == 0x10u);
                CHECK(ew[16u] == 0x11u && ew[31u] == 0x20u && ew[32u] == 0x21u && ew[47u] == 0x30u);
                CHECK(ew[48u] == 0x31u && ew[63u] == 0x40u && ew[64u] == 0x41u && ew[71u] == 0x48u);
                CHECK(ew[72u] == 0x08u && ew[73u] == 0x00u);
                CHECK(ew[74u] == 0x4Bu && ew[77u] == 0x4Eu);
                CHECK(ew[78u] == 0x4Fu && ew[85u] == 0x56u);
                const auto exact_rt = tx::deserialize_flux_receipt(ew);
                CHECK(exact_rt.has_value() && *exact_rt == exact_fr);

                // Single-null ExternalSource / ExternalSink round-trips cleanly
                tx::FluxReceipt ext_src = fr1;
                ext_src.from_owner = StableId{};
                CHECK(tx::deserialize_flux_receipt(tx::serialize_flux_receipt(ext_src)).has_value());
                tx::FluxReceipt ext_sink = fr1;
                ext_sink.to_owner = StableId{};
                CHECK(tx::deserialize_flux_receipt(tx::serialize_flux_receipt(ext_sink)).has_value());

                // Wrong length (85 and 87 bytes)
                const std::array<std::uint8_t, 87u> long_wire{};
                const auto r85 = tx::deserialize_flux_receipt(std::span<const std::uint8_t>(wire86.data(), 85u));
                const auto r87 = tx::deserialize_flux_receipt(long_wire);
                CHECK(!r85.has_value() && r85.error().kind == FailureKind::ParserBound);
                CHECK(!r87.has_value() && r87.error().kind == FailureKind::ParserBound);

                // Invalid ConservedQuantity (0 and 9)
                for (std::uint16_t bad_q : {std::uint16_t{0u}, std::uint16_t{9u}}) {
                    auto bw = wire86;
                    encode_u16_le(bw.data() + 72u, bad_q);
                    const auto rq = tx::deserialize_flux_receipt(bw);
                    CHECK(!rq.has_value() && rq.error().kind == FailureKind::InputValidation);
                }

                // Negative amount (-1 and INT64_MIN)
                for (std::int64_t bad_amt : {std::int64_t{-1LL}, std::numeric_limits<std::int64_t>::min()}) {
                    auto bw = wire86;
                    encode_i64_le(bw.data() + 78u, bad_amt);
                    const auto ra = tx::deserialize_flux_receipt(bw);
                    CHECK(!ra.has_value() && ra.error().kind == FailureKind::InputValidation);
                }

                // Both from_owner and to_owner null must be rejected in deserialize & serialize_upgx_batch
                tx::FluxReceipt both_null = fr1;
                both_null.from_owner = StableId{};
                both_null.to_owner = StableId{};
                const auto bn_wire = tx::serialize_flux_receipt(both_null);
                const auto bn_dec = tx::deserialize_flux_receipt(bn_wire);
                CHECK(!bn_dec.has_value() && bn_dec.error().kind == FailureKind::InputValidation);
                const auto bn_enc = tx::serialize_upgx_batch(std::span<const tx::FluxReceipt>(&both_null, 1u));
                CHECK(!bn_enc.has_value() && bn_enc.error().kind == FailureKind::InputValidation);
            }

            const std::array<tx::FluxReceipt, 2> batch = {{fr1, fr2}};
            const auto upgx_res = tx::serialize_upgx_batch(batch);
            CHECK(upgx_res.has_value() && upgx_res->size() == 56u + 8u + 2u * 86u);
            CHECK(decode_u32_le(upgx_res->data()) == tx::kUpgxMagic);
            const auto upgx_rt = tx::deserialize_upgx_batch(*upgx_res);
            CHECK(upgx_rt.has_value() && upgx_rt->size() == 2u && (*upgx_rt)[0] == fr1 && (*upgx_rt)[1] == fr2);

            auto bad_flags = *upgx_res;
            bad_flags[0x0Cu] = 1u;
            const auto res_flags = tx::deserialize_upgx_batch(bad_flags);
            CHECK(!res_flags.has_value() && res_flags.error().kind == FailureKind::InputValidation);

            auto bad_hash = *upgx_res;
            bad_hash.back() ^= 0xFFu;
            const auto res_hash = tx::deserialize_upgx_batch(bad_hash);
            CHECK(!res_hash.has_value() && res_hash.error().kind == FailureKind::ChecksumMismatch);

            // 7. ConservationGate atomic commit, negative balance rejection, & zero-mutation rejection guarantees
            tx::ConservationGate gate;
            const StableId owner_a{10u, 1u};
            const StableId owner_b{20u, 1u};
            constexpr std::int64_t kMaxI64 = std::numeric_limits<std::int64_t>::max();
            CHECK(gate.set_balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u, 1000LL).has_value());
            CHECK(gate.set_balance(owner_b, tx::ConservedQuantity::GoodGrams, 3u, kMaxI64 - 550LL).has_value());
            const auto neg_set = gate.set_balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u, -1LL);
            CHECK(!neg_set.has_value() && neg_set.error().kind == FailureKind::InputValidation);
            CHECK(gate.balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u) == 1000LL);

            const auto ok_commit = gate.commit_batch(std::span<const tx::FluxReceipt>(batch), 0u, 0u);
            CHECK(ok_commit.has_value() && gate.revision() == 1u && gate.committed_receipts().size() == 2u);
            CHECK(gate.balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u) == 500LL);
            CHECK(gate.balance(owner_b, tx::ConservedQuantity::GoodGrams, 3u) == kMaxI64 - 150LL);

            const std::int64_t bal_a_snap = gate.balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u);
            const std::int64_t bal_b_snap = gate.balance(owner_b, tx::ConservedQuantity::GoodGrams, 3u);
            const auto verify_unchanged = [&]() {
                CHECK(gate.revision() == 1u && gate.committed_receipts().size() == 2u);
                CHECK(gate.balance(owner_a, tx::ConservedQuantity::GoodGrams, 3u) == bal_a_snap);
                CHECK(gate.balance(owner_b, tx::ConservedQuantity::GoodGrams, 3u) == bal_b_snap);
            };

            // Reject duplicate tx_id, nonzero flags, stale revision, insufficient balance, and i64 overflow cleanly
            const std::array<tx::FluxReceipt, 1> dup_tx = {{fr1}};
            CHECK(!gate.commit_batch(dup_tx, 1u, 0u).has_value());
            verify_unchanged();

            const tx::FluxReceipt fresh_small{StableId{1u, 12u},
                                              StableId{2u, 1u},
                                              owner_a,
                                              owner_b,
                                              12'000LL,
                                              tx::ConservedQuantity::GoodGrams,
                                              3u,
                                              100LL};
            CHECK(gate.commit_batch(std::span<const tx::FluxReceipt>(&fresh_small, 1u), 1u, 1u).error().kind ==
                  FailureKind::InputValidation);
            verify_unchanged();
            CHECK(gate.commit_batch(std::span<const tx::FluxReceipt>(&fresh_small, 1u), 0u, 0u).error().kind ==
                  FailureKind::StaleSnapshot);
            verify_unchanged();

            const tx::FluxReceipt overdraw{StableId{1u, 13u},
                                           StableId{2u, 1u},
                                           owner_a,
                                           owner_b,
                                           12'000LL,
                                           tx::ConservedQuantity::GoodGrams,
                                           3u,
                                           600LL};
            CHECK(gate.commit_batch(std::span<const tx::FluxReceipt>(&overdraw, 1u), 1u, 0u).error().kind ==
                  FailureKind::UnsatisfiableConstraint);
            verify_unchanged();

            const tx::FluxReceipt overflow_tx{StableId{1u, 14u},
                                              StableId{2u, 1u},
                                              owner_a,
                                              owner_b,
                                              12'000LL,
                                              tx::ConservedQuantity::GoodGrams,
                                              3u,
                                              200LL};
            CHECK(gate.commit_batch(std::span<const tx::FluxReceipt>(&overflow_tx, 1u), 1u, 0u).error().kind ==
                  FailureKind::Overflow);
            verify_unchanged();
        }

        // L. Part 4 (§4.1 & §4.2): 23-channel registry, V clear on drop_derivable_caches, SoA O(1) index,
        // runtime H/L/T/EventStub/FluxGate wiring, 9-step Stage-8 barrier & epochs, 5-key tie-break, and 1T==4T==8T
        {
            // 1. Verbatim §4.1 23-channel registry classifications & DeterminismClass
            CHECK(world::kChannelRegistry.size() == 23u);
            int seen_recon = 0;
            bool psi_derivable = false;
            bool all_det_nonzero = true;
            for (const auto& ch_desc : world::kChannelRegistry) {
                if (ch_desc.symbol == "Gcal" || ch_desc.symbol == "Gamma" || ch_desc.symbol == "V") {
                    CHECK(ch_desc.state_class == world::StateClass::Reconstructible);
                    ++seen_recon;
                }
                if (ch_desc.symbol == "Psi") {
                    psi_derivable = (ch_desc.state_class == world::StateClass::Derivable);
                }
                if (static_cast<std::uint8_t>(ch_desc.determinism) == 0u) all_det_nonzero = false;
            }
            CHECK(seen_recon == 3 && psi_derivable && all_det_nonzero);
            {
                using SC = world::StateClass;
                using DC = DeterminismClass;
                const std::array<world::ChannelDescriptor, 23> kExpectedChannels = {{
                    {1u, "Omega", "context", SC::Authoritative, DC::AuthoritativeBitStable},
                    {2u, "Gcal", "geology", SC::Reconstructible, DC::AuthoritativeSemantic},
                    {3u, "Gamma", "topology", SC::Reconstructible, DC::AuthoritativeSemantic},
                    {4u, "A", "anchors", SC::Authoritative, DC::AuthoritativeBitStable},
                    {5u, "H", "locks", SC::Authoritative, DC::AuthoritativeBitStable},
                    {6u, "Hcal", "hydro_atmo", SC::Authoritative, DC::AuthoritativeBitStable},
                    {7u, "V", "volumes", SC::Reconstructible, DC::DerivedCache},
                    {8u, "Dcal", "deltas", SC::Irreversible, DC::AuthoritativeBitStable},
                    {9u, "Phi", "fields", SC::Derivable, DC::DerivedCache},
                    {10u, "Rho", "mechanics", SC::Authoritative, DC::AuthoritativeBitStable},
                    {11u, "Theta", "history", SC::Irreversible, DC::AuthoritativeBitStable},
                    {12u, "Kappa", "knowledge", SC::Authoritative, DC::AuthoritativeBitStable},
                    {13u, "Lambda", "ecology", SC::Authoritative, DC::AuthoritativeBitStable},
                    {14u, "Xi", "economy", SC::Authoritative, DC::AuthoritativeBitStable},
                    {15u, "Sigma", "society", SC::Authoritative, DC::AuthoritativeBitStable},
                    {16u, "Rcal", "realization", SC::Authoritative, DC::AuthoritativeBitStable},
                    {17u, "E", "entities", SC::Authoritative, DC::AuthoritativeBitStable},
                    {18u, "L", "fidelity", SC::Derivable, DC::DerivedCache},
                    {19u, "N", "navigation", SC::Derivable, DC::DerivedCache},
                    {20u, "S", "style", SC::Derivable, DC::DerivedCache},
                    {21u, "M", "materials", SC::Derivable, DC::DerivedCache},
                    {22u, "Psi", "acoustics", SC::Derivable, DC::DerivedCache},
                    {23u, "T", "temporal", SC::Authoritative, DC::AuthoritativeBitStable},
                }};
                for (std::size_t ci = 0u; ci < 23u; ++ci) {
                    const auto& got = world::kChannelRegistry[ci];
                    const auto& exp = kExpectedChannels[ci];
                    CHECK(got.index == exp.index && got.symbol == exp.symbol && got.member_name == exp.member_name &&
                          got.state_class == exp.state_class && got.determinism == exp.determinism);
                }
            }

            // drop_derivable_caches clears V alongside Gcal/Phi/Gamma/L/N/M/Psi/S without changing hash
            const Seed128 p4_seed = seed128_from_u64(0x41424344ull, 4444u);
            const auto p4_rules = *config::resolve_rule_stack("default", p4_seed);
            world::World p4_w = world::World::create(p4_seed, p4_rules);
            simulation::run_world_genesis(p4_w, 150u);
            p4_w.V.chunks[ChunkCoord3D{0, 0, 0}] = std::make_shared<geometry::SparseChunkVolume>();
            const Blake3Hash p4_h0 = p4_w.compute_authoritative_hash();
            p4_w.drop_derivable_caches();
            CHECK(p4_w.V.chunks.empty() && p4_w.Gcal.chunk_cache.empty() && p4_w.L.chunks.empty());
            CHECK(p4_w.compute_authoritative_hash() == p4_h0);

            // drop_derivable_caches preserves compacted SBK3 bricks while dropping uncompacted V.chunks (§4.1-R1b)
            {
                auto compacted_vol = std::make_shared<geometry::SparseChunkVolume>();
                compacted_vol->compact_delta_chain();
                CHECK(compacted_vol->compaction_count() == 1u);
                p4_w.V.chunks[ChunkCoord3D{1, 0, 0}] = compacted_vol;
                p4_w.V.chunks[ChunkCoord3D{2, 0, 0}] = std::make_shared<geometry::SparseChunkVolume>();
                const Blake3Hash p4_h_comp = p4_w.compute_authoritative_hash();
                CHECK(p4_h_comp != p4_h0);
                p4_w.drop_derivable_caches();
                CHECK(p4_w.V.chunks.size() == 1u && p4_w.V.chunks.contains(ChunkCoord3D{1, 0, 0}) &&
                      !p4_w.V.chunks.contains(ChunkCoord3D{2, 0, 0}));
                CHECK(p4_w.compute_authoritative_hash() == p4_h_comp);
                p4_w.V.chunks.clear();
            }

            // 2. Runtime genesis populates H, L, T, Theta.event_stubs, E.soa + active_index, & flux_gate
            CHECK(!p4_w.H.locks.empty());
            CHECK(!p4_w.T.empty());
            CHECK(!p4_w.Theta.event_stubs.empty());
            CHECK(p4_w.E.entities.size() >= 4u && p4_w.E.soa.size() == p4_w.E.entities.size());
            CHECK(p4_w.E.active_index.size() == p4_w.E.entities.size());
            const ObjectId p4_player_id = p4_w.E.entities[0].id;
            CHECK(p4_w.E.find(p4_player_id) == &p4_w.E.entities[0]);
            simulation::refresh_fidelity_channel(p4_w);
            CHECK(!p4_w.L.chunks.empty() && p4_w.L.active_geometry_budget > 0u);

            // Dispatch caravan -> O(1) spawn in E.soa/active_index + flux receipt -> run until delivered -> O(1)
            // despawn
            const std::size_t pre_caravan_ent_n = p4_w.E.entities.size();
            const std::size_t pre_flux_n = p4_w.flux_gate.committed_receipts().size();
            CHECK(simulation::dispatch_trade_caravan(p4_w, 0u, 1u, 8u, 1LL));
            CHECK(p4_w.E.entities.size() == pre_caravan_ent_n + 1u);
            CHECK(p4_w.E.soa.size() == p4_w.E.entities.size());
            const ObjectId p4_car_id = p4_w.Xi.caravans.back().caravan_id;
            CHECK(p4_w.E.find(p4_car_id) != nullptr);
            CHECK(p4_w.flux_gate.committed_receipts().size() > pre_flux_n);

            // Hard lock in H blocks locked sluice mutation on command replay path
            world::ConstraintLock p4_sluice_lock{StableId{0x5101CE99ull, 1u},
                                                 StableId{0x5101CEull, 1ull},
                                                 world::LockStrength::Hard,
                                                 "sluice.locked",
                                                 "true",
                                                 p4_w.Omega.now};
            CHECK(p4_w.H.add_lock(p4_sluice_lock));
            const std::uint16_t ap_before_lock = p4_w.Hcal.conduits[1].aperture_u16;
            simulation::apply_recorded_command(
                p4_w, simulation::RecordedCommand{p4_w.Omega.now, "sluice", 1LL, 0LL, 0LL, 0LL, {}, ""});
            CHECK(p4_w.Hcal.conduits[1].aperture_u16 == ap_before_lock);

            // 3. Step world ticks -> T.pop_due, snapshot epochs, Stage-8 UPGX FluxReceipts, & geom_rev/N.version bump
            p4_w.T.schedule(WorldTime{p4_w.Omega.now.ticks + 6'000LL}, 0u, 1u, StableId{0x4444ull, 1u}, 99u, 1ull);
            const auto snap0 = p4_w.snapshot_header();
            const std::size_t t_pre = p4_w.T.size();
            // Force a deterministic roof collapse to verify geom_rev + N.version bump atomically at Stage 8
            p4_w.Rho.spans[0].gsi = 18;
            p4_w.Rho.spans[0].sigma_ci_mpa = 15;
            p4_w.Rho.spans[0].span_mm = 22'000;
            p4_w.Rho.spans[0].arch_thickness_mm = 400;
            p4_w.Rho.spans[0].shoring_support_mm = 0;
            const std::uint64_t n_ver0 = p4_w.N.version;
            simulation::step_world_tick(p4_w, kEnvStepTicks20Hz, nullptr);
            const auto snap1 = p4_w.snapshot_header();
            CHECK(snap1.world_rev == snap0.world_rev + 1u);
            CHECK(snap1.env_epoch == snap0.env_epoch + 1u);
            CHECK(snap1.phys_epoch == snap0.phys_epoch + 1u);
            CHECK(snap1.tick.ticks == snap0.tick.ticks + kEnvStepTicks20Hz);
            CHECK(snap1.geom_rev == snap0.geom_rev + 1u && p4_w.N.version == n_ver0 + 1u);
            CHECK(p4_w.T.size() + 1u == t_pre); // custom due event popped cleanly
            CHECK(!p4_w.upgx_of_last_batch().empty());
            const auto upgx_dec = tx::deserialize_upgx_batch(p4_w.upgx_of_last_batch());
            CHECK(upgx_dec.has_value() && !upgx_dec->empty());

            // Drive caravan to delivery and verify O(1) despawn keeps E/SoA/ActiveEntityIndex synchronized
            for (int st = 0; st < 200 && !p4_w.Xi.caravans.empty(); ++st) {
                simulation::step_world_tick(p4_w, kWorldTicksPerSecond / 2LL, nullptr);
            }
            CHECK(p4_w.Xi.caravans.empty());
            CHECK(p4_w.E.find(p4_car_id) == nullptr);
            CHECK(p4_w.E.soa.size() == p4_w.E.entities.size());
            CHECK(p4_w.E.active_index.size() == p4_w.E.entities.size());

            // 4. Strict §4.2.1 3-key resolve_proposals_deterministic sort + exclusive-only conflict resolution:
            //    (priority DESC, proposer_id ASC, sequence ASC); 3-key ties preserve input order!
            {
                world::StateProposal p_prio{StableId{99u, 1u}, StableId{1u, 1u}, 200u, 9u, false, {}, "p200"};
                world::StateProposal p_id0{StableId{10u, 1u}, StableId{99u, 9u}, 100u, 5u, false, {}, "id10_1"};
                world::StateProposal p_id1{StableId{10u, 2u}, StableId{1u, 1u}, 100u, 4u, false, {}, "id10_2"};
                world::StateProposal p_seq{StableId{10u, 1u}, StableId{1u, 1u}, 100u, 4u, false, {}, "seq4"};
                const auto ord_res = world::resolve_proposals_deterministic({p_id1, p_id0, p_prio, p_seq});
                CHECK(ord_res.accepted.size() == 4u);
                CHECK(ord_res.accepted[0].payload == "p200");
                CHECK(ord_res.accepted[1].payload == "seq4");
                CHECK(ord_res.accepted[2].payload == "id10_1");
                CHECK(ord_res.accepted[3].payload == "id10_2");

                // Exact 3-key tie must preserve input order rather than breaking ties by scope_id or payload
                world::StateProposal tie_first{StableId{10u, 1u}, StableId{20u, 2u}, 100u, 5u, false, {}, "beta"};
                world::StateProposal tie_second{StableId{10u, 1u}, StableId{20u, 1u}, 100u, 5u, false, {}, "alpha"};
                const auto tie_res = world::resolve_proposals_deterministic({tie_first, tie_second});
                CHECK(tie_res.accepted.size() == 2u && tie_res.accepted[0].payload == "beta" &&
                      tie_res.accepted[1].payload == "alpha");

                // Non-exclusive reservation must NOT block later overlapping exclusive == true proposal,
                // whereas accepted exclusive == true MUST block later overlapping proposals (§4.2.1)
                world::StateProposal hi_non_excl{
                    StableId{1u, 1u}, {}, 300u, 1u, false, AabbMm{{0, 0, 0}, {1000, 1000, 1000}}, "hi_ne"};
                world::StateProposal mid_excl{
                    StableId{2u, 1u}, {}, 200u, 1u, true, AabbMm{{200, 200, 200}, {800, 800, 800}}, "mid_ex"};
                world::StateProposal lo_blocked{
                    StableId{3u, 1u}, {}, 100u, 1u, false, AabbMm{{400, 400, 400}, {600, 600, 600}}, "lo_blk"};
                const auto excl_res = world::resolve_proposals_deterministic({lo_blocked, mid_excl, hi_non_excl});
                CHECK(excl_res.accepted.size() == 2u && excl_res.rejected.size() == 1u);
                CHECK(excl_res.accepted[0].payload == "hi_ne" && excl_res.accepted[1].payload == "mid_ex");
                CHECK(excl_res.rejected[0].payload == "lo_blk");

                // Exact 7-field §4.2.1 schema (no unspecified payload_bytes), proposer_id.hi ordering,
                // 20-element 3-key tie-stability (exclusive=false/true), empty AabbMm, & step_world_tick Rho counts
                constexpr auto has_payload_bytes = []<class T>(const T&) {
                    return requires(const T& p) { p.payload_bytes; };
                };
                CHECK(!has_payload_bytes(world::StateProposal{}));
                {
                    const auto& [sp_prop, sp_scope, sp_prio, sp_seq, sp_excl, sp_aabb, sp_pay] = p_prio;
                    CHECK(sp_prop == (StableId{99u, 1u}) && sp_scope == (StableId{1u, 1u}) && sp_prio == 200u &&
                          sp_seq == 9u && !sp_excl && !sp_aabb.empty() && sp_pay == "p200");
                }

                {
                    world::StateProposal hi_small{};
                    hi_small.proposer_id = StableId{2u, 999u};
                    hi_small.priority = 100u;
                    hi_small.sequence = 9u;
                    hi_small.payload = "hi2";
                    world::StateProposal hi_large{};
                    hi_large.proposer_id = StableId{10u, 1u};
                    hi_large.priority = 100u;
                    hi_large.sequence = 1u;
                    hi_large.payload = "hi10";
                    const auto hi_res = world::resolve_proposals_deterministic({hi_large, hi_small});
                    CHECK(hi_res.accepted.size() == 2u && hi_res.accepted[0].payload == "hi2" &&
                          hi_res.accepted[1].payload == "hi10");
                }

                for (bool is_excl : {false, true}) {
                    std::vector<world::StateProposal> ties;
                    ties.reserve(20u);
                    for (std::size_t ti = 0u; ti < 20u; ++ti) {
                        world::StateProposal tp{};
                        tp.proposer_id = StableId{42u, 7u};
                        tp.scope_id = StableId{100u - ti, ti * 3u}; // reversed to catch accidental scope_id sort
                        tp.priority = 500u;
                        tp.sequence = 11u;
                        tp.exclusive = is_excl;
                        tp.conflict_aabb = AabbMm{{0, 0, 0}, {500, 500, 500}};
                        tp.payload = "item_" + std::to_string(ti);
                        ties.push_back(std::move(tp));
                    }
                    const auto tr = world::resolve_proposals_deterministic(std::move(ties));
                    if (!is_excl) {
                        CHECK(tr.accepted.size() == 20u && tr.rejected.empty());
                        bool order_ok = (tr.accepted.size() == 20u);
                        for (std::size_t ti = 0u; ti < 20u && order_ok; ++ti) {
                            order_ok = (tr.accepted[ti].payload == "item_" + std::to_string(ti));
                        }
                        CHECK(order_ok);
                    } else {
                        CHECK(tr.accepted.size() == 1u && tr.rejected.size() == 19u &&
                              tr.accepted[0].payload == "item_0");
                        bool rej_ok = (tr.rejected.size() == 19u);
                        for (std::size_t ti = 1u; ti < 20u && rej_ok; ++ti) {
                            rej_ok = (tr.rejected[ti - 1u].payload == "item_" + std::to_string(ti));
                        }
                        CHECK(rej_ok);
                    }
                }

                {
                    const AabbMm empty_box{{100, 100, 100}, {-100, -100, -100}};
                    CHECK(empty_box.empty());
                    world::StateProposal e0{};
                    e0.proposer_id = StableId{1u, 1u};
                    e0.priority = 300u;
                    e0.exclusive = true;
                    e0.conflict_aabb = empty_box;
                    e0.payload = "e0";
                    world::StateProposal e1 = e0;
                    e1.proposer_id = StableId{2u, 1u};
                    e1.priority = 200u;
                    e1.payload = "e1";
                    world::StateProposal solid{};
                    solid.proposer_id = StableId{3u, 1u};
                    solid.priority = 100u;
                    solid.exclusive = true;
                    solid.conflict_aabb = AabbMm{{0, 0, 0}, {50, 50, 50}};
                    solid.payload = "solid";
                    const auto er = world::resolve_proposals_deterministic({e0, e1, solid});
                    CHECK(er.accepted.size() == 3u && er.rejected.empty());
                }

                {
                    world::World prop_w = world::World::create(p4_seed, p4_rules);
                    simulation::run_world_genesis(prop_w, 100u);
                    world::StructuralSpan sp_a = prop_w.Rho.spans[0];
                    sp_a.collapsed = false;
                    sp_a.gsi = 18;
                    sp_a.sigma_ci_mpa = 15;
                    sp_a.span_mm = 22'000;
                    sp_a.arch_thickness_mm = 400;
                    sp_a.shoring_support_mm = 0;
                    sp_a.id = StableId{0x1111ull, 1u};
                    world::StructuralSpan sp_b = sp_a;
                    sp_b.id = StableId{0x2222ull, 2u};
                    prop_w.Rho.spans = {sp_a, sp_b};
                    simulation::step_world_tick(prop_w, kEnvStepTicks20Hz, nullptr);
                    CHECK(prop_w.Rho.last_tick_accepted_proposals == 1u &&
                          prop_w.Rho.last_tick_rejected_proposals == 1u);

                    // Non-authoritative TickStageTimings must record all 9 stages without altering hashes
                    static std::uint64_t g_fake_clock_us = 0u;
                    g_fake_clock_us = 1000u;
                    world::World tw_a = world::World::create(p4_seed, p4_rules);
                    simulation::run_world_genesis(tw_a, 100u);
                    world::World tw_b = tw_a;
                    simulation::TickStageTimings timings{};
                    timings.now_us = []() noexcept -> std::uint64_t {
                        g_fake_clock_us += 10u;
                        return g_fake_clock_us;
                    };
                    simulation::step_world_tick(tw_a, kEnvStepTicks20Hz, nullptr, nullptr);
                    simulation::step_world_tick(tw_b, kEnvStepTicks20Hz, nullptr, &timings);
                    CHECK(tw_a.compute_authoritative_hash() == tw_b.compute_authoritative_hash());
                    bool all_stages_10 = true;
                    for (std::size_t si = 0u; si < 9u; ++si) {
                        if (timings.stage_us[si] != 10u) all_stages_10 = false;
                    }
                    CHECK(all_stages_10);
                }
            }

            // 5. Strict 1T == 4T == 8T bit-identical authoritative hashes & UPGX batch digests (§4.2, GATE-3)
            auto build_p4_world = [&]() -> world::World {
                world::World wm = world::World::create(p4_seed, p4_rules);
                simulation::run_world_genesis(wm, 200u);
                for (std::int64_t cx = 0; cx < 3; ++cx) {
                    (void)simulation::enable_coupled_surge_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u);
                    (void)simulation::enable_spatial_gas_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u, 360, -140);
                }
                (void)simulation::inject_flash_flood_surge(wm, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 4'000'000LL, 0u);
                for (std::int64_t k = 0; k < 16; ++k) {
                    world::HydroChamberNode ch = wm.Hcal.chambers[0];
                    ch.id = StableId{8500ull + static_cast<std::uint64_t>(k), 1};
                    ch.chunk = ChunkCoord3D{k, 0, 2};
                    ch.exposes_sulfide = ((k & 1) == 0);
                    wm.Hcal.chambers.push_back(ch);

                    world::StructuralSpan sp{};
                    sp.id = StableId{9500ull + static_cast<std::uint64_t>(k), 1};
                    sp.chunk = ChunkCoord3D{k, -1, 0};
                    sp.rock_unit_id = 3u;
                    sp.gsi = (k == 0) ? 30 : 68;
                    sp.sigma_ci_mpa = (k == 0) ? 18 : 85;
                    sp.density_kg_m3 = 2450;
                    sp.span_mm = (k == 0) ? 18'000 : 7'000;
                    sp.arch_thickness_mm = (k == 0) ? 500 : 2'600;
                    sp.depth_m = 420;
                    wm.Rho.spans.push_back(sp);

                    if (!wm.Lambda.regions.empty()) {
                        world::RegionEcology reg = wm.Lambda.regions.begin()->second;
                        reg.region_chunk = ChunkCoord3D{k, -1, 2};
                        wm.Lambda.regions[reg.region_chunk] = reg;
                    }
                }
                simulation::sync_world_flux_gate(wm);
                return wm;
            };

            world::World wt1 = build_p4_world();
            world::World wt4 = build_p4_world();
            world::World wt8 = build_p4_world();
            JobSystem pool4_p4(4u);
            JobSystem pool8_p4(8u);
            for (int t = 0; t < 24; ++t) {
                simulation::step_world_tick(wt1, kEnvStepTicks20Hz, nullptr);
                simulation::step_world_tick(wt4, kEnvStepTicks20Hz, &pool4_p4);
                simulation::step_world_tick(wt8, kEnvStepTicks20Hz, &pool8_p4);
            }
            const Blake3Hash h_wt1 = wt1.compute_authoritative_hash();
            const Blake3Hash h_wt4 = wt4.compute_authoritative_hash();
            const Blake3Hash h_wt8 = wt8.compute_authoritative_hash();
            CHECK_MSG(h_wt1 == h_wt4 && h_wt1 == h_wt8,
                      "Parallel 1T == 4T == 8T step_world_tick diverged on authoritative hash (§4.2)");
            CHECK(blake3_hash(wt1.upgx_of_last_batch()) == blake3_hash(wt4.upgx_of_last_batch()) &&
                  blake3_hash(wt1.upgx_of_last_batch()) == blake3_hash(wt8.upgx_of_last_batch()));

            bool saw_bio_flux = false;
            bool saw_water_flux = false;
            for (const auto& rc : wt1.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::BiomassMg) saw_bio_flux = true;
                if (rc.quantity == tx::ConservedQuantity::WaterMilliliters) saw_water_flux = true;
            }
            CHECK_MSG(saw_bio_flux && saw_water_flux,
                      "Stage-8 UPGX ledger must commit both BiomassMg and WaterMilliliters FluxReceipts (§4.2)");

            const std::int64_t water_before_demote = simulation::total_hydro_water_mL(wt1);
            const std::size_t receipts_before_demote = wt1.flux_gate.committed_receipts().size();
            simulation::transition_region_tier(wt1, ChunkCoord3D{0, 0, 0}, world::RealizationTier::R1);
            CHECK(simulation::total_hydro_water_mL(wt1) == water_before_demote);
            CHECK(wt1.flux_gate.committed_receipts().size() > receipts_before_demote);
        }

        // M. Part 16 / 11.4-R2 / 12.3-R1 / 16.1-R6: 1.2M-tick ClockSession, lowercase seed hex, & 10-cmd Replay V3
        {
            const simulation::ClockSession clk_5s(simulation::ClockDriverKind::RealTime, 600'000);
            CHECK(clk_5s.fixed_step_ticks() == 600'000);
            const simulation::ClockSession clk_10s(simulation::ClockDriverKind::RealTime, 1'200'000);
            CHECK(clk_10s.fixed_step_ticks() == 1'200'000);
            const simulation::ClockSession clk_clamped(simulation::ClockDriverKind::RealTime, 2'400'000);
            CHECK(clk_clamped.fixed_step_ticks() == 1'200'000);

            const Seed128 r_seed = seed128_from_u64(0x16161616ull, 2026u);
            const auto r_rules = *config::resolve_rule_stack("default", r_seed);
            world::World w_rec = world::World::create(r_seed, r_rules);
            simulation::run_world_genesis(w_rec, 120u);

            simulation::ClockSession clock(simulation::ClockDriverKind::RealTime, kEnvStepTicks20Hz);
            std::vector<simulation::ReplayCheckpoint> cps;
            const std::size_t shoring_before = w_rec.Dcal.shoring_posts.size();

            clock.record_and_apply(w_rec, {w_rec.Omega.now, "craft", 0, 0, 0, 0, {}, ""});
            clock.record_and_apply(
                w_rec, {w_rec.Omega.now, "player_state", 16384, 12320, 15200, (95LL << 16) | (1LL << 8) | 0LL, {}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "toggle_beacon", 1, 0, 0, 0, {0, 0, 0}, ""});
            simulation::step_world_tick(w_rec, kEnvStepTicks20Hz);
            cps.push_back(simulation::ReplayCheckpoint{w_rec.Omega.now, w_rec.compute_authoritative_hash()});
            simulation::step_world_tick(w_rec, kEnvStepTicks20Hz);

            clock.record_and_apply(w_rec, {w_rec.Omega.now, "place_shoring", 16384, 8500, 16384, 1200, {0, 0, 0}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "hammer_tap", 16384, 12320, 15200, 3, {0, 0, 0}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "excavate", 18000, 12400, 15000, 900, {0, 0, 0}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "blaze", 14800, 12600, 16000, 0, {0, 0, 0}, "ARROW_N"});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "sluice", 0, 32768, 0, 0, {}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "surge", 0, 12, 12, 200'000, {0, 0, 0}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "trap_expedition", 0, 0, 0, 0, {}, ""});
            clock.record_and_apply(w_rec, {w_rec.Omega.now, "toggle_beacon", 0, 0, 0, 0, {0, 0, 0}, ""});
            simulation::step_world_tick(w_rec, kEnvStepTicks20Hz);

            CHECK(w_rec.Dcal.shoring_posts.size() == shoring_before + 1u);
            CHECK(w_rec.Psi.chunks.count(ChunkCoord3D{0, 0, 0}) == 1u);
            CHECK(w_rec.Psi.chunks.at(ChunkCoord3D{0, 0, 0}).last_echo_delay_s > 0.0f);

            simulation::ReplaySession sess{};
            sess.master_seed = r_seed;
            sess.preset_id = "default";
            sess.history_years = 120u;
            sess.fixed_step_ticks = kEnvStepTicks20Hz;
            sess.end_tick = w_rec.Omega.now;
            sess.identity_hash = w_rec.Omega.rules.identity_hash;
            sess.gameplay_hash = w_rec.Omega.rules.gameplay_hash;
            sess.expected_final_hash = w_rec.compute_authoritative_hash();
            sess.commands = clock.recorded_log();
            sess.checkpoints = cps;

            const std::string json = sess.to_canonical_json_checksummed();
            auto parsed = simulation::ReplaySession::from_json_verified(json);
            CHECK(parsed.has_value());
            if (parsed) {
                const auto ver = simulation::run_verified_replay(*parsed);
                CHECK_MSG(ver.ok && ver.commands_applied == sess.commands.size() && ver.checkpoints_verified == 1u,
                          "10-command ISLWE-REPLAY-V4 session failed bit-identical replay verification");
            }

            // Negative: reject uppercase hex in master_seed_hex even with valid session_blake3 (§16.1.5)
            auto upper_env = parse_json(json);
            CHECK(upper_env.has_value() && upper_env->is_object());
            if (upper_env && upper_env->is_object()) {
                auto& payload_obj = (*upper_env)["payload"];
                std::string s_hex = payload_obj["master_seed_hex"].as_string();
                for (char& ch : s_hex) {
                    if (ch >= 'a' && ch <= 'f') {
                        ch = static_cast<char>(ch - 'a' + 'A');
                        break;
                    }
                }
                payload_obj["master_seed_hex"] = s_hex;
                (*upper_env)["session_blake3"] = hex_encode(blake3_hash(payload_obj.to_canonical_json()));
                const auto bad_upper = simulation::ReplaySession::from_json_verified(upper_env->to_canonical_json());
                CHECK(!bad_upper.has_value() && bad_upper.error().kind == FailureKind::SchemaMismatch);
            }

            // Negative: ReplaySession::from_json_verified bounds & ParserLimits (16.1-R14)
            {
                auto check_resigned_bound = [&](const char* field, std::int64_t bad_val) {
                    auto env = parse_json(json);
                    CHECK(env.has_value() && env->is_object());
                    if (env && env->is_object()) {
                        auto& po = (*env)["payload"];
                        po[field] = bad_val;
                        (*env)["session_blake3"] = hex_encode(blake3_hash(po.to_canonical_json()));
                        const auto r = simulation::ReplaySession::from_json_verified(env->to_canonical_json());
                        CHECK(!r.has_value() && r.error().kind == FailureKind::ParserBound);
                    }
                };
                check_resigned_bound("history_years", 0LL);
                check_resigned_bound("history_years", 5001LL);
                check_resigned_bound("fixed_step_ticks", 119LL);
                check_resigned_bound("fixed_step_ticks", 1'200'001LL);

                ParserLimits tight_bytes{};
                tight_bytes.max_json_bytes = 64u;
                const auto rb = simulation::ReplaySession::from_json_verified(json, tight_bytes);
                CHECK(!rb.has_value() && rb.error().kind == FailureKind::ParserBound);

                ParserLimits tight_depth{};
                tight_depth.max_json_depth = 1u;
                const auto rd = simulation::ReplaySession::from_json_verified(json, tight_depth);
                CHECK(!rd.has_value() && rd.error().kind == FailureKind::ParserBound);
            }

            // Negative: single-bit tampering in expected_final_hash fails closed
            auto parsed_bad = parsed;
            CHECK(parsed_bad.has_value());
            if (parsed_bad) {
                parsed_bad->expected_final_hash[0] ^= 0x01u;
                const auto ver_bad = simulation::run_verified_replay(*parsed_bad);
                CHECK(!ver_bad.ok);
            }
        }
    }

    // 5.15 PR #78 micro-dispatch >= 64 threshold guards & 1T == 4T hash parity across all 4 simulation loops
    // Rock and ecology ask other threads from 64 on. Acid, frost, air and heat of a room cost less than that since
    // 3.8.0, and never do.
    {
        JobSystem js4(4u);
        JobSystem js1(1u);

        auto make_span = [](std::int64_t i) {
            world::StructuralSpan sp{};
            sp.id = StableId{0x1501ull, static_cast<std::uint64_t>(i + 1)};
            sp.chunk = ChunkCoord3D{i, -1, 0};
            sp.center_mm = Vec3Mm{i * kChunkExtentMm + 16'384LL, -16'384LL, 16'384LL};
            sp.span_mm = 6000;
            sp.arch_thickness_mm = 1800;
            sp.depth_m = 200;
            sp.collapsed = false;
            return sp;
        };

        auto make_chamber = [](std::int64_t i) {
            world::HydroChamberNode ch{};
            ch.id = StableId{0x1502ull, static_cast<std::uint64_t>(i + 1)};
            ch.chunk = ChunkCoord3D{i, -1, 0};
            ch.exposes_sulfide = true;
            ch.exposes_coal = true;
            ch.water_mL = 50'000LL;
            ch.pH_q8 = 1894;
            ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] = 209'000LL;
            ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CH4)] = 50'000LL;
            ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CO2)] = 30'000LL;
            return ch;
        };

        auto make_region = [](std::int64_t i) {
            world::RegionEcology reg{};
            reg.region_chunk = ChunkCoord3D{i, -1, 0};
            reg.e_sulfide_iron = 1000LL;
            reg.biomass_mg[0] = 5000LL;
            reg.biomass_mg[4] = 2000LL;
            return reg;
        };

        // 1. step_rock_mechanics (w.Rho.spans >= 64u)
        {
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i)
                w63.Rho.spans.push_back(make_span(i));
            const std::uint64_t d0 = js4.parallel_dispatches();
            (void)simulation::structure::step_rock_mechanics(w63, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0, "5.15: step_rock_mechanics must stay inline for n=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i)
                w64.Rho.spans.push_back(make_span(i));
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            (void)simulation::structure::step_rock_mechanics(w64, &js4);
            (void)simulation::structure::step_rock_mechanics(w64_1t, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1 + 1u, "5.15: step_rock_mechanics must dispatch for n=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_rock_mechanics 1T vs 4T hash mismatch at n=64");
        }

        // 2. step_acid_mine_drainage (one pass over the rooms)
        {
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i)
                w63.Hcal.chambers.push_back(make_chamber(i));
            const std::uint64_t d0 = js4.parallel_dispatches();
            simulation::step_acid_mine_drainage(w63, kEnvStepTicks20Hz, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0, "5.15: step_acid_mine_drainage must stay inline for n=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i)
                w64.Hcal.chambers.push_back(make_chamber(i));
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            simulation::step_acid_mine_drainage(w64, kEnvStepTicks20Hz, &js4);
            simulation::step_acid_mine_drainage(w64_1t, kEnvStepTicks20Hz, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1, "5.15: step_acid_mine_drainage must stay inline for n=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_acid_mine_drainage 1T vs 4T hash mismatch at n=64");
        }

        // 2b. step_freeze_thaw_phase_coupling (one pass over the rooms)
        {
            auto make_ice_chamber = [&](std::int64_t i) {
                world::HydroChamberNode ch = make_chamber(i);
                ch.temperature_mK = 265'150;
                ch.water_mL = 100'000LL;
                ch.ice_mass_mg = 0LL;
                return ch;
            };
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i)
                w63.Hcal.chambers.push_back(make_ice_chamber(i));
            const std::uint64_t d0 = js4.parallel_dispatches();
            simulation::step_freeze_thaw_phase_coupling(w63, 120'000, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0,
                      "5.15: step_freeze_thaw_phase_coupling must stay inline for n=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i)
                w64.Hcal.chambers.push_back(make_ice_chamber(i));
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            simulation::step_freeze_thaw_phase_coupling(w64, 120'000, &js4);
            simulation::step_freeze_thaw_phase_coupling(w64_1t, 120'000, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1,
                      "5.15: step_freeze_thaw_phase_coupling must stay inline for n=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_freeze_thaw_phase_coupling 1T vs 4T hash mismatch at n=64");
        }

        // 3. step_three_zone_gases_and_wind (one pass over the rooms)
        {
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i)
                w63.Hcal.chambers.push_back(make_chamber(i));
            const std::uint64_t d0 = js4.parallel_dispatches();
            simulation::step_three_zone_gases_and_wind(w63, kEnvStepTicks20Hz, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0,
                      "5.15: step_three_zone_gases_and_wind must stay inline for nc=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i)
                w64.Hcal.chambers.push_back(make_chamber(i));
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            simulation::step_three_zone_gases_and_wind(w64, kEnvStepTicks20Hz, &js4);
            simulation::step_three_zone_gases_and_wind(w64_1t, kEnvStepTicks20Hz, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1,
                      "5.15: step_three_zone_gases_and_wind must stay inline for nc=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_three_zone_gases_and_wind 1T vs 4T hash mismatch at nc=64");
        }

        // 4. step_ecology (w.Lambda.regions >= 64u)
        {
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i) {
                const ChunkCoord3D cc{i, -1, 0};
                w63.Lambda.regions[cc] = make_region(i);
            }
            const std::uint64_t d0 = js4.parallel_dispatches();
            simulation::step_ecology(w63, kEnvStepTicks20Hz, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0, "5.15: step_ecology must stay inline for n_regs=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i) {
                const ChunkCoord3D cc{i, -1, 0};
                w64.Lambda.regions[cc] = make_region(i);
            }
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            simulation::step_ecology(w64, kEnvStepTicks20Hz, &js4);
            simulation::step_ecology(w64_1t, kEnvStepTicks20Hz, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1 + 1u, "5.15: step_ecology must dispatch for n_regs=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_ecology 1T vs 4T hash mismatch at n_regs=64");
        }

        // 5. step_thermal_conduction (one pass over the rooms)
        {
            auto make_warm = [&](std::int64_t i) {
                world::HydroChamberNode ch = make_chamber(i);
                ch.temperature_mK = 350'000;
                ch.wall_temperature_mK = 286'000;
                return ch;
            };
            world::World w63 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 63; ++i)
                w63.Hcal.chambers.push_back(make_warm(i));
            const std::uint64_t d0 = js4.parallel_dispatches();
            simulation::step_thermal_conduction(w63, kEnvStepTicks20Hz, &js4);
            CHECK_MSG(js4.parallel_dispatches() == d0, "5.15: step_thermal_conduction must stay inline for nc=63 < 64");

            world::World w64 = world::World::create(seed, rs);
            for (std::int64_t i = 0; i < 64; ++i)
                w64.Hcal.chambers.push_back(make_warm(i));
            world::World w64_1t = w64;
            const std::uint64_t d1 = js4.parallel_dispatches();
            simulation::step_thermal_conduction(w64, kEnvStepTicks20Hz, &js4);
            simulation::step_thermal_conduction(w64_1t, kEnvStepTicks20Hz, &js1);
            CHECK_MSG(js4.parallel_dispatches() == d1, "5.15: step_thermal_conduction must stay inline for nc=64");
            CHECK_MSG(w64.compute_authoritative_hash() == w64_1t.compute_authoritative_hash(),
                      "5.15: step_thermal_conduction 1T vs 4T hash mismatch at nc=64");
        }
    }

    // 5.16 Phase 5 PR 5A (§1.4 #4, §9.3, §9.3.2): Ring-1 JoltPhysics v5.7.0 deterministic debris &
    // PhysicsSemanticCommit
    {
        const auto jver = physics::jolt_library_version();
        CHECK_MSG(jver[0] == 5 && jver[1] == 7 && jver[2] == 0, "Expected vendored JoltPhysics v5.7.0");

        // Verify §9.3.2 canonical sort key: (tick, phase, kind, min(a,b), max(a,b), contact, local_ordinal)
        {
            std::vector<physics::PhysicsSemanticCommit> commits;
            physics::PhysicsSemanticCommit c1{};
            c1.tick = WorldTime{12'000};
            c1.phase = 3u;
            c1.kind = physics::SemanticEventKind::ImpactDamage;
            c1.a = StableId{0u, 20u};
            c1.b = StableId{0u, 10u}; // min=10, max=20
            c1.local_ordinal = 2u;

            physics::PhysicsSemanticCommit c2 = c1;
            c2.a = StableId{0u, 10u};
            c2.b = StableId{0u, 20u}; // identical unordered pair (10,20), earlier local_ordinal=1
            c2.local_ordinal = 1u;

            physics::PhysicsSemanticCommit c3 = c1;
            c3.tick = WorldTime{6'000};
            c3.local_ordinal = 9u;

            physics::PhysicsSemanticCommit c4 = c1;
            c4.kind = physics::SemanticEventKind::DebrisTalusBake;
            c4.local_ordinal = 0u;

            commits.push_back(c4);
            commits.push_back(c1);
            commits.push_back(c3);
            commits.push_back(c2);
            physics::sort_physics_semantic_commits(commits);
            CHECK(commits[0].tick.ticks == 6'000 && commits[1].local_ordinal == 1u && commits[2].local_ordinal == 2u &&
                  commits[3].kind == physics::SemanticEventKind::DebrisTalusBake);
        }

        // End-to-end Manifold Voronoi fracture -> JoltDebrisWorld fall -> ImpactDamage -> settle -> DebrisTalusBake
        auto run_jolt_fall = []() {
            const AabbMm slab{Vec3Mm{-600, 2'200, -600}, Vec3Mm{600, 2'800, 600}};
            const std::array<Vec3Mm, 4> sites{{
                Vec3Mm{-300, 2'500, -300},
                Vec3Mm{300, 2'500, -300},
                Vec3Mm{-300, 2'500, 300},
                Vec3Mm{300, 2'500, 300},
            }};
            const auto frac = geometry::manifold_voronoi_fracture_box(slab, sites, 24u);

            physics::JoltDebrisWorld jw;
            jw.add_static_box_mm(StableId{0x100ull, 1u},
                                 AabbMm{Vec3Mm{-10'000, -1'000, -10'000}, Vec3Mm{10'000, 0, 10'000}});
            for (std::size_t i = 0; i < frac.shards.size(); ++i) {
                physics::JoltShardDesc sd{};
                sd.object_id = StableId{0x200ull, static_cast<std::uint64_t>(i + 1u)};
                sd.mesh = frac.shards[i].mesh;
                sd.density_kg_m3 = 2'600;
                (void)jw.add_dynamic_shard(sd);
            }
            std::vector<physics::PhysicsSemanticCommit> all_commits;
            for (std::int64_t step_i = 1; step_i <= 140; ++step_i) {
                std::vector<physics::PhysicsSemanticCommit> step_commits;
                jw.step(WorldTime{step_i * 6'000LL}, 3u, 6'000, step_commits);
                all_commits.insert(all_commits.end(), step_commits.begin(), step_commits.end());
            }
            const Blake3Hash settled_hash = jw.compute_state_hash();
            const bool ready = jw.ready_for_talus_bake();
            const std::int64_t settled_t = jw.settled_ticks();
            const std::int64_t vol_sum = frac.shard_volume_sum_mm3;

            // Blast impulse wakes settled shards and clears settle counter
            jw.apply_blast_impulse_mm(Vec3Mm{0, 200, 0}, 5'000, 250'000);
            std::vector<physics::PhysicsSemanticCommit> post_blast;
            jw.step(WorldTime{141LL * 6'000LL}, 3u, 6'000, post_blast);
            const std::int64_t post_ke = jw.peak_kinetic_energy_mJ();
            const std::int64_t post_settled = jw.settled_ticks();
            return std::tuple{settled_hash, ready,   settled_t,    vol_sum,
                              all_commits,  post_ke, post_settled, jw.dynamic_shard_count()};
        };

        const auto [h1, ready1, st1, vol1, commits1, blast_ke1, blast_st1, n_shards1] = run_jolt_fall();
        const auto [h2, ready2, st2, vol2, commits2, blast_ke2, blast_st2, n_shards2] = run_jolt_fall();

        bool saw_impact = false;
        bool saw_bake = false;
        std::int32_t bake_vol_mL = 0;
        for (const auto& c : commits1) {
            if (c.kind == physics::SemanticEventKind::ImpactDamage &&
                c.impulse_mNs >= physics::kImpactDamageImpulseMinMNs) {
                saw_impact = true;
            }
            if (c.kind == physics::SemanticEventKind::DebrisTalusBake) {
                saw_bake = true;
                bake_vol_mL = c.magnitude_q16;
            }
        }
        CHECK_MSG(n_shards1 == 4u && ready1 && st1 >= physics::kTalusSettleTicksMin,
                  "4 Jolt fracture shards must settle below 50 mJ for >= 60,000 ticks");
        CHECK_MSG(saw_impact, "Falling Jolt rock shards must emit >= 18,000 mN*s ImpactDamage PhysicsSemanticCommit");
        CHECK_MSG(saw_bake && std::abs(static_cast<std::int64_t>(bake_vol_mL) - (vol1 / 1000LL)) <= 1LL,
                  "Settled Jolt shards must emit DebrisTalusBake with conserved shard volume in mL");
        CHECK_MSG(blast_ke1 > physics::kTalusSettleEnergyMaxMJ && blast_st1 == 0,
                  "Blast impulse must wake settled Jolt shards and reset settle timer");
        CHECK_MSG(h1 == h2 && ready1 == ready2 && st1 == st2 && vol1 == vol2 && commits1.size() == commits2.size() &&
                      blast_ke1 == blast_ke2 && blast_st1 == blast_st2 && n_shards1 == n_shards2,
                  "JoltDebrisWorld must be bit-identical across repeated runs");
    }

    // 5.17 Phase 5B (4.2-R1e): Stage-4 conductance sync across Hcal.conduits & Gamma.edges
    // (sluice aperture, door close/reopen, collapsed span choking, and live tick > 0 SDF breach).
    {
        const Seed128 s4s = seed128_from_u64(0x42041E01ull, 52u);
        const auto r4s = *config::resolve_rule_stack("determinism_reference", s4s);
        world::World w4 = world::World::create(s4s, r4s);
        const ChunkCoord3D c0{0, 0, 0}, c1{1, 0, 0};
        world::HydroChamberNode ch0{}, ch1{};
        ch0.id = StableId{0xC001ull, 1u};
        ch0.chunk = c0;
        ch0.capacity_mL = 10'000'000;
        ch0.water_mL = 1'000'000;
        ch1.id = StableId{0xC001ull, 2u};
        ch1.chunk = c1;
        ch1.capacity_mL = 10'000'000;
        ch1.water_mL = 1'000'000;
        w4.Hcal.chambers = {ch0, ch1};
        w4.Hcal.conduits = {
            world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::SluiceGate, 0, 100, 65535, 50, 0, 0},
            world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::PressurizedPipe, 0, 100, 65535, 50, 0, 0},
            world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::DarcySeepage, 0, 40, 65535, 0, 0, 0},
        };
        w4.Gamma.nodes = {
            world::TopologyNode{StableId{0x6001ull, 1u}, c0, Vec3Mm{16'000, 0, 16'000}, 2000, 0u},
            world::TopologyNode{StableId{0x6001ull, 2u}, c1, Vec3Mm{48'000, 0, 16'000}, 2000, 0u},
        };
        constexpr std::uint16_t kCapWalk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
        constexpr std::uint16_t kCapFluid = static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
        constexpr std::uint16_t kCapCart = static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
        w4.Gamma.edges = {
            world::TopologyEdge{0, 1, 32'000, 2000, 2400, static_cast<std::uint16_t>(kCapWalk | kCapFluid | kCapCart),
                                false, true, true},
        };

        // 1. Sluice aperture closed -> zeroes conduit[0] & clears Gamma Fluid bit
        w4.Dcal.sluice_apertures[StableId{0x5101CEull, 0u}] = 0u;
        simulation::step_world_tick(w4, 6'000);
        CHECK_MSG(w4.Hcal.conduits[0].aperture_u16 == 0u && (w4.Gamma.edges[0].capabilities & kCapFluid) == 0u,
                  "Stage 4 must sync closed sluice aperture to Hcal and clear Gamma_G Fluid bit");

        // 2. Door closed -> blocks Gamma edge, clears Walk/Fluid, zeroes PressurizedPipe conduit[1]
        w4.Dcal.door_states[StableId{0xD002ED6Eull, 0u}] = false;
        simulation::step_world_tick(w4, 6'000);
        CHECK_MSG(w4.Gamma.edges[0].blocked && !w4.Gamma.edges[0].door_open &&
                      (w4.Gamma.edges[0].capabilities & (kCapWalk | kCapFluid)) == 0u &&
                      w4.Hcal.conduits[1].aperture_u16 == 0u,
                  "Stage 4 must close Gamma_G door edge and zero matching Hcal conduit");

        // 3. Reopen door -> restores Walk/Fluid & conduit[1] aperture
        w4.Dcal.door_states[StableId{0xD002ED6Eull, 0u}] = true;
        simulation::step_world_tick(w4, 6'000);
        CHECK_MSG(!w4.Gamma.edges[0].blocked && w4.Gamma.edges[0].door_open &&
                      (w4.Gamma.edges[0].capabilities & (kCapWalk | kCapFluid)) == (kCapWalk | kCapFluid) &&
                      w4.Hcal.conduits[1].aperture_u16 == 65535u,
                  "Stage 4 must reopen Gamma_G door edge and restore matching Hcal conduit");

        // 4. Collapsed span -> blocks Gamma edge, clears Walk/Minecart, chokes non-Darcy conduits <= 6554
        world::StructuralSpan csp{};
        csp.id = StableId{0x59AA0001ull, 1u};
        csp.chunk = c0;
        csp.collapsed = true;
        w4.Rho.spans.push_back(csp);
        simulation::step_world_tick(w4, 6'000);
        CHECK_MSG(w4.Gamma.edges[0].blocked && (w4.Gamma.edges[0].capabilities & (kCapWalk | kCapCart)) == 0u &&
                      w4.Hcal.conduits[1].aperture_u16 <= 6'554u,
                  "Stage 4 must block collapsed Gamma_G edges and choke incident Hcal conduits");

        // 5. Live excavation (tick > 0) breaches DarcySeepage conduit[2] -> SubmergedOrifice
        w4.Dcal.sdf_edits[c1].push_back(geometry::SdfEditDelta{
            geometry::SdfEditKind::CarveSphere, Vec3Mm{16'000, 2'000, 16'000}, Vec3Mm{}, 1'500, 0, 0, 6'000LL});
        simulation::step_world_tick(w4, 6'000);
        CHECK_MSG(w4.Hcal.conduits[2].model == world::HydraulicEdgeModelId::SubmergedOrifice &&
                      w4.Hcal.conduits[2].conductance >= 160LL && w4.Hcal.conduits[2].air_conductance >= 40LL,
                  "Stage 4 must breach DarcySeepage conduit into SubmergedOrifice on live excavation");
    }

    // 5.18 SpatialGasGrid R0 <-> R4 ConservationGate accounting across shared-parent demotions,
    // re-promotion, AMD-warmed R3 -> R4 promotion, and multi-chunk walk/revisit loops.
    {
        const Seed128 seed_w = seed128_from_u64(42ull, 0u);
        const auto rules_w = *config::resolve_rule_stack("default", seed_w);
        constexpr std::uint64_t kBiomassAccount = 0x45434F3000000000ull;

        // Sub-case A: exact 0 umol gas & 0 mJ thermal conservation across shared-parent demotion + re-promotion
        world::World w_cons = world::World::create(seed_w, rules_w);
        simulation::run_world_genesis(w_cons, 120u);
        for (auto& ch : w_cons.Hcal.chambers) {
            ch.exposes_coal = false;
            ch.exposes_sulfide = false;
            ch.temperature_mK = std::max<std::int32_t>(ch.temperature_mK, 273'150);
            ch.wall_temperature_mK = std::max<std::int32_t>(ch.wall_temperature_mK, 273'150);
            ch.ice_mass_mg = 0LL;
            ch.freeze_thaw_was_frozen = false;
        }
        for (auto& [cc, gg] : w_cons.Hcal.gas_grids) {
            (void)cc;
            if (gg.parent_chamber_idx < w_cons.Hcal.chambers.size()) {
                const auto& ch = w_cons.Hcal.chambers[gg.parent_chamber_idx];
                const std::int64_t min_e = simulation::chamber_gas_heat_capacity_mJ_per_mK(ch) * 273'150LL;
                std::int64_t cur_e = 0LL;
                for (std::int64_t q : gg.thermal_mJ) {
                    if (q > 0LL) cur_e += q;
                }
                if (cur_e < min_e) {
                    const std::int64_t per = min_e / static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
                    const std::int64_t rem = min_e - per * static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
                    gg.thermal_mJ.fill(per);
                    gg.thermal_mJ[0] += rem;
                }
            }
        }
        w_cons.Rho.fires.clear();

        std::array<std::int64_t, 8> init_gas{};
        for (std::size_t s = 0u; s < 8u; ++s) {
            init_gas[s] = simulation::total_world_gas_umol(w_cons, static_cast<world::GasSpecies>(s));
        }
        const std::int64_t init_thermal = simulation::total_hydro_thermal_energy_mJ(w_cons);

        simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);

        // Enable sibling grids sharing parent_chamber_idx = 0u and spill gas + heat {0,0,0} -> {1,0,0} -> {2,0,0}
        (void)simulation::enable_spatial_gas_grid(w_cons, ChunkCoord3D{1, 0, 0}, 0u, 300, 0);
        (void)simulation::enable_spatial_gas_grid(w_cons, ChunkCoord3D{2, 0, 0}, 0u, 300, 0);
        for (int t = 0; t < 6; ++t) {
            simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);
        }

        // Demote {0,0,0} -> flush into {1,0,0}
        simulation::transition_region_tier(w_cons, ChunkCoord3D{0, 0, 0}, world::RealizationTier::R0);
        for (int t = 0; t < 3; ++t) {
            simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);
        }

        // Demote {1,0,0} (second shared-parent demotion) -> flush into {2,0,0}
        simulation::transition_region_tier(w_cons, ChunkCoord3D{1, 0, 0}, world::RealizationTier::R0);
        for (int t = 0; t < 3; ++t) {
            simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);
        }

        // Demote {2,0,0} (last active grid for pidx=0) -> return gas & heat to chambers[0]
        simulation::transition_region_tier(w_cons, ChunkCoord3D{2, 0, 0}, world::RealizationTier::R0);
        for (int t = 0; t < 3; ++t) {
            simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);
        }

        // Re-promote {0,0,0} and enable {1,0,0} (pidx=0)
        simulation::transition_region_tier(w_cons, ChunkCoord3D{0, 0, 0}, world::RealizationTier::R4);
        (void)simulation::enable_spatial_gas_grid(w_cons, ChunkCoord3D{1, 0, 0}, 0u, 300, 0);
        for (int t = 0; t < 6; ++t) {
            simulation::step_world_tick(w_cons, kEnvStepTicks20Hz);
        }

        for (std::size_t s = 0u; s < 8u; ++s) {
            CHECK_MSG(simulation::total_world_gas_umol(w_cons, static_cast<world::GasSpecies>(s)) == init_gas[s],
                      "5.18A: gas species drifted across shared-parent R4 <-> R0 demotion/re-promotion");
        }
        CHECK_MSG(simulation::total_hydro_thermal_energy_mJ(w_cons) == init_thermal,
                  "5.18A: thermal energy drifted across shared-parent R4 <-> R0 demotion/re-promotion");
        const ChunkCoord3D c000{0, 0, 0};
        CHECK_MSG(w_cons.Hcal.gas_grids.count(c000) == 1u, "5.18A: {0,0,0} gas grid must be resident after re-promo");
        if (auto it0 = w_cons.Hcal.gas_grids.find(c000); it0 != w_cons.Hcal.gas_grids.end()) {
            std::int64_t grid_o2_sum = 0LL;
            const auto o2_idx = static_cast<std::size_t>(world::GasSpecies::O2);
            for (const auto& cell : it0->second.gas_umol) {
                if (cell[o2_idx] > 0LL) grid_o2_sum += cell[o2_idx];
            }
            std::int64_t grid_heat_sum = 0LL;
            for (std::int64_t q : it0->second.thermal_mJ) {
                if (q > 0LL) grid_heat_sum += q;
            }
            const StableId gg0 = simulation::gas_grid_flux_owner(c000);
            CHECK_MSG(w_cons.flux_gate.balance(gg0, tx::ConservedQuantity::GasMicromoles,
                                               static_cast<std::uint32_t>(o2_idx)) == grid_o2_sum,
                      "5.18A: flux_gate O2 balance diverged from {0,0,0} SpatialGasGrid sum");
            CHECK_MSG(w_cons.flux_gate.balance(gg0, tx::ConservedQuantity::EnergyMilliJ,
                                               simulation::kEnergySubtypeThermal) == grid_heat_sum,
                      "5.18A: flux_gate thermal balance diverged from {0,0,0} SpatialGasGrid sum");
        }
        CHECK_MSG(w_cons.flux_gate.revision() > 0u, "5.18A: flux_gate revision must advance");

        // Sub-case B: untouched genesis + AMD-warmed R3 -> R4 promotion + 6-chunk walk/revisit determinism parity
        auto run_walk_loop = [&]() -> Blake3Hash {
            world::World wl = world::World::create(seed_w, rules_w);
            simulation::run_world_genesis(wl, 120u);
            if (wl.Hcal.chambers.size() > 1u) {
                wl.Hcal.chambers[1].exposes_sulfide = true;
                wl.Hcal.chambers[1].water_mL = std::max<std::int64_t>(wl.Hcal.chambers[1].water_mL, 500'000LL);
            }
            for (int t = 0; t < 10; ++t) {
                simulation::step_world_tick(wl, kEnvStepTicks20Hz);
            }
            if (wl.Hcal.chambers.size() > 1u) {
                simulation::transition_region_tier(wl, wl.Hcal.chambers[1].chunk, world::RealizationTier::R4);
            }
            for (int t = 0; t < 10; ++t) {
                simulation::step_world_tick(wl, kEnvStepTicks20Hz);
            }
            const std::array<ChunkCoord3D, 7> path = {{
                {0, 0, 0},
                {1, 0, 0},
                {2, 0, 0},
                {3, 0, 0},
                {4, 0, 0},
                {1, 0, 0},
                {0, 0, 0},
            }};
            for (const ChunkCoord3D& cur_c : path) {
                std::vector<ChunkCoord3D> to_demote;
                for (const auto& [gc, gg] : wl.Hcal.gas_grids) {
                    (void)gg;
                    const std::int64_t dist =
                        std::max({std::llabs(gc.x - cur_c.x), std::llabs(gc.y - cur_c.y), std::llabs(gc.z - cur_c.z)});
                    if (dist > 2) to_demote.push_back(gc);
                }
                for (const ChunkCoord3D& dc : to_demote) {
                    simulation::transition_region_tier(wl, dc, world::RealizationTier::R0);
                }
                simulation::transition_region_tier(wl, cur_c, world::RealizationTier::R4);
                if (wl.Hcal.gas_grids.find(cur_c) == wl.Hcal.gas_grids.end()) {
                    std::uint32_t parent_ch = 0u;
                    for (std::uint32_t ci = 0u; ci < static_cast<std::uint32_t>(wl.Hcal.chambers.size()); ++ci) {
                        if (wl.Hcal.chambers[ci].chunk == cur_c) {
                            parent_ch = ci;
                            break;
                        }
                    }
                    (void)simulation::enable_spatial_gas_grid(wl, cur_c, parent_ch, 240, -120);
                }
                for (int t = 0; t < 5; ++t) {
                    simulation::step_world_tick(wl, kEnvStepTicks20Hz);
                }
            }
            return wl.compute_authoritative_hash();
        };
        const Blake3Hash h1 = run_walk_loop();
        const Blake3Hash h2 = run_walk_loop();
        CHECK_MSG(h1 == h2, "5.18B: walk/revisit loop must be bit-identical across runs");

        // Sub-case C: every chunk has accounts of its own, so they fit the world after a save is loaded. A save holds
        // no balances: the first step afterwards takes them from the world, chunk by chunk.
        std::vector<StableId> owners;
        for (std::int64_t x = -6; x <= 6; ++x) {
            for (std::int64_t y = -3; y <= 3; ++y) {
                for (std::int64_t z = -6; z <= 6; ++z) {
                    owners.push_back(simulation::gas_grid_flux_owner(ChunkCoord3D{x, y, z}));
                    owners.push_back(simulation::surge_grid_flux_owner(ChunkCoord3D{x, y, z}));
                    owners.push_back(simulation::chunk_flux_owner(kBiomassAccount, ChunkCoord3D{x, y, z}));
                }
            }
        }
        const std::size_t n_owners = owners.size();
        std::sort(owners.begin(), owners.end());
        owners.erase(std::unique(owners.begin(), owners.end()), owners.end());
        CHECK_MSG(owners.size() == n_owners, "5.18C: " + std::to_string(n_owners) + " accounts have only " +
                                                 std::to_string(owners.size()) + " owners");

        world::World w_pair = world::World::create(seed_w, rules_w);
        simulation::run_world_genesis(w_pair, 120u);
        CHECK(w_pair.Hcal.chambers.size() >= 2u);
        const std::array<ChunkCoord3D, 4> mirrored = {{{-1, 0, 1}, {0, 0, 1}, {1, 0, -1}, {0, 0, -1}}};
        for (std::size_t i = 0u; i < mirrored.size(); ++i) {
            (void)simulation::enable_spatial_gas_grid(w_pair, mirrored[i], i < 2u ? 0u : 1u, 300, 0);
            auto& life = w_pair.Lambda.regions[mirrored[i]];
            life.region_chunk = mirrored[i];
            life.e_detritus = 40'000'000LL;
            life.biomass_mg.fill(1'000'000LL * static_cast<std::int64_t>(i + 1u));
        }
        for (int t = 0; t < 6; ++t) {
            simulation::step_world_tick(w_pair, kEnvStepTicks20Hz);
        }
        const auto pair_path = std::filesystem::temp_directory_path() / "islwe_gate5_accounts.islwe";
        std::error_code pair_ec;
        std::filesystem::remove(pair_path, pair_ec);
        auto pair_out = persistence::SaveContainer::create_new(pair_path, w_pair.Omega.world_id, seed_w);
        CHECK(pair_out.has_value() && pair_out->save_world_snapshot(w_pair, true).has_value());
        auto pair_in = persistence::SaveContainer::open_existing(pair_path);
        CHECK(pair_in.has_value());
        auto loaded = pair_in->load_world_snapshot();
        CHECK(loaded.has_value() && loaded->Hcal.gas_grids.size() >= mirrored.size());
        for (const int steps : {1, 40}) {
            for (int t = 0; t < steps; ++t) {
                simulation::step_world_tick(*loaded, kEnvStepTicks20Hz);
            }
            std::size_t accounts = 0u;
            std::string wrong;
            auto compare = [&](const char* what, ChunkCoord3D cc, StableId owner, tx::ConservedQuantity qty,
                               std::uint32_t subtype, std::int64_t real) {
                if (!loaded->flux_gate.has_balance(owner, qty, subtype)) return;
                ++accounts;
                const std::int64_t booked = loaded->flux_gate.balance(owner, qty, subtype);
                if (booked == real) return;
                wrong += std::string(" ") + what + std::to_string(subtype) + " (" + std::to_string(cc.x) + "," +
                         std::to_string(cc.y) + "," + std::to_string(cc.z) + ") " + std::to_string(booked) + " for " +
                         std::to_string(real);
            };
            for (const auto& [cc, gg] : loaded->Hcal.gas_grids) {
                const StableId owner = simulation::gas_grid_flux_owner(cc);
                for (std::size_t s = 0u; s < 8u; ++s) {
                    std::int64_t umol = 0LL;
                    for (const auto& cell : gg.gas_umol)
                        umol += std::max<std::int64_t>(0LL, cell[s]);
                    compare("gas", cc, owner, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s),
                            umol);
                }
                std::int64_t heat = 0LL;
                for (const std::int64_t q : gg.thermal_mJ)
                    heat += std::max<std::int64_t>(0LL, q);
                compare("heat", cc, owner, tx::ConservedQuantity::EnergyMilliJ, simulation::kEnergySubtypeThermal,
                        heat);
            }
            for (const auto& [cc, life] : loaded->Lambda.regions) {
                for (std::uint32_t s = 0u; s < 12u; ++s) {
                    compare("life", cc, simulation::chunk_flux_owner(kBiomassAccount ^ s, cc),
                            tx::ConservedQuantity::BiomassMg, 0u, life.biomass_mg[s]);
                }
            }
            CHECK_MSG(accounts >= 60u && wrong.empty(), "5.18C: after " + std::to_string(steps) + " steps " +
                                                            std::to_string(accounts) + " accounts, wrong:" + wrong);
        }
        std::filesystem::remove(pair_path, pair_ec);
    }
}

} // namespace islwe::tests
