#include "test_harness.hpp"

#include "infinite_world.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <ranges>
#include <string>
#include <vector>

namespace islwe::tests {

using runtime::ChunkArchetype;
using runtime::InfiniteWorldStreamer;

// 4.75 What can stop a body near the player is looked up once for all questions of one movement. They get the same
// distances and materials as questions that look at the whole world.
void near_bodies() {
    std::size_t rooms = 0, questions = 0, far_away = 0, at_something = 0, wrong = 0, with_bodies = 0;
    for (const std::uint64_t s : {42ull, 108ull}) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, s); // As `--seed s` in the game
        world::World w = world::World::create(seed, *config::resolve_rule_stack("default", seed));
        InfiniteWorldStreamer st(w, 1u, 0u, 1'024u);
        st.set_attached_world(&w);
        for (const ChunkArchetype kind : {ChunkArchetype::SubterraneanSettlement, ChunkArchetype::DelverMine}) {
            const auto room_at = [](std::int64_t i) { return ChunkCoord3D{i % 7 - 3, 0, i / 7 - 3}; };
            const auto all = std::views::iota(std::int64_t{0}, std::int64_t{49});
            const auto first = std::ranges::find_if(all, [&](std::int64_t i) {
                const ChunkCoord3D at = room_at(i);
                return st.ensure_plan(at.x, at.y, at.z)->archetype == kind;
            });
            if (first != all.end()) {
                const ChunkCoord3D c = room_at(*first);
                const auto plan = st.ensure_plan(c.x, c.y, c.z);
                ++rooms;
                float lx = plan->hub_lx, ly = plan->floor_ly + 1.9f, lz = plan->hub_lz;
                st.teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, true, true);
                const Vec3Mm corner{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
                // What is near is kept only when the rooms around have all their dripstones. A question makes those.
                for (std::int64_t n = 0; n < 27; ++n)
                    (void)st.eval_collision_sdf_mm({corner.x + (n % 3 - 1) * kChunkExtentMm + kChunkExtentMm / 2,
                                                    corner.y + (n / 3 % 3 - 1) * kChunkExtentMm + kChunkExtentMm / 2,
                                                    corner.z + (n / 9 - 1) * kChunkExtentMm + kChunkExtentMm / 2});
                std::vector<Vec3Mm> places;
                for (std::size_t k = 0; k < plan->prop_colliders.size(); k += 7u) {
                    const auto& solid = plan->prop_colliders[k];
                    places.push_back({corner.x + solid.local_mm.x + solid.half_extents_mm.x + 300,
                                      corner.y + solid.local_mm.y, corner.z + solid.local_mm.z});
                }
                for (const auto& e : w.E.population.inhabitants)
                    if (e.active) places.push_back({e.pos_mm.x + 700, e.pos_mm.y + 400, e.pos_mm.z});
                for (const auto& pp : w.E.population.things)
                    if (pp.active) places.push_back({pp.body.pos_mm.x, pp.body.pos_mm.y + 200, pp.body.pos_mm.z + 600});
                std::erase_if(places, [&](Vec3Mm p) {
                    return floor_div(p.x, kChunkExtentMm) != c.x || floor_div(p.y, kChunkExtentMm) != c.y ||
                           floor_div(p.z, kChunkExtentMm) != c.z;
                });
                std::uint32_t dice = 1u;
                const auto up_to_mm = [&](std::int64_t most) {
                    dice = dice * 1'664'525u + 1'013'904'223u;
                    return static_cast<std::int64_t>(dice >> 8u) % (2 * most + 1) - most;
                };
                for (std::size_t k = 0; k < places.size(); k += places.size() / 60u + 1u) {
                    InfiniteWorldStreamer::CollisionSurroundings around;
                    around.may_use_prepared = true;
                    around.for_one_movement = true;
                    for (int q = 0; q < 40; ++q) {
                        const std::int64_t most = q == 0 ? 0 : q < 25 ? 900 : q < 33 ? 3'600 : 7'000;
                        const Vec3Mm p{places[k].x + up_to_mm(most), places[k].y + up_to_mm(most),
                                       places[k].z + up_to_mm(most)};
                        std::uint16_t material = 0u, material_alone = 0u;
                        bool climb = false, climb_alone = false;
                        const std::int64_t mm = st.eval_collision_sdf_mm(p, around, &material, &climb);
                        const std::int64_t alone_mm = st.eval_collision_sdf_mm(p, &material_alone, &climb_alone);
                        ++questions;
                        far_away += !around.near || std::abs(p.x - around.near->middle_mm.x) > 3'000;
                        const auto rock_mm = static_cast<std::int64_t>(st.eval_world_sdf_global_mm(p) * 1'000.0f);
                        at_something += alone_mm < rock_mm - 5;
                        wrong += mm != alone_mm || climb != climb_alone || (mm <= 0 && material != material_alone);
                    }
                    with_bodies += around.near && !around.near->inhabitants.empty() && !around.near->things.empty();
                }
            }
        }
    }
    const std::string text = "4.75 " + std::to_string(questions) + " questions in " + std::to_string(rooms) +
                             " rooms, " + std::to_string(at_something) + " of them nearer to something than to rock, " +
                             std::to_string(far_away) + " far from the first, and " + std::to_string(with_bodies) +
                             " movements among creatures and things: " + std::to_string(wrong) + " differ";
    std::cout << "[INFO] " << text << "\n";
    CHECK_MSG(rooms >= 3u && at_something * 3u >= questions && far_away > 0u && far_away * 3u <= questions &&
                  with_bodies >= 5u && wrong == 0u,
              text);
}

} // namespace islwe::tests
