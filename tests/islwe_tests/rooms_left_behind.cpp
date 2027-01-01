#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "play_core.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

namespace islwe::tests {

// 5.24 Only the rooms around the player are simulated in full: those that they left sleep, also when they left through
// a floor or a roof, and when an older save left them awake. Otherwise every step of a long game takes longer, and
// books more, than the one before (§4.3, §11.4).
void rooms_left_behind() {
    using world::RealizationTier;
    const Seed128 s = seed128_from_u64(0ull, 42ull);
    world::World w = world::World::create(s, *config::resolve_rule_stack("default", s));
    simulation::run_world_genesis(w, 50u);
    runtime::InfiniteWorldStreamer st(s, 2u, 0u, 256u);
    st.set_attached_world(&w);
    game::PlayCore play;

    const ChunkCoord3D saved_awake{9, 0, 9};
    simulation::transition_region_tier(w, saved_awake, RealizationTier::R4);

    // Down three floors, aside, and up again, while the rooms of the last crossing still wait for their turn
    constexpr std::array<ChunkCoord3D, 9> kWay{
        {{0, 0, 0}, {0, -1, 0}, {0, -2, 0}, {0, -3, 0}, {1, -3, 0}, {1, -2, 0}, {1, -1, 0}, {1, 0, 0}, {1, 1, 0}}};
    ChunkCoord3D before{999999, 0, 0};
    std::size_t most_grids = 0u;
    for (const ChunkCoord3D c : kWay) {
        st.sync_chunk_to_world(w, c);
        game::sync_play_tiers_and_grids(w, st, play, before, c, false, 0u);
        for (int i = 0; i < 4; ++i)
            game::drain_play_chunk_sync_queue(w, st, play, false, 0u);
        most_grids = std::max(most_grids, w.Hcal.gas_grids.size());
        before = c;
    }
    while (play.chunk_sync_queue.pending_tier_count() > 0u)
        game::drain_play_chunk_sync_queue(w, st, play, false, 0u);

    const ChunkCoord3D here = kWay.back();
    std::size_t in_full = 0u, in_full_afar = 0u, awake_afar = 0u;
    for (const auto& [c, room] : w.Rcal.regions) {
        const std::int64_t away =
            std::max({std::llabs(c.x - here.x), std::llabs(c.y - here.y), std::llabs(c.z - here.z)});
        in_full += room.tier == RealizationTier::R4;
        in_full_afar += room.tier == RealizationTier::R4 && away > 1;
        awake_afar += room.tier != RealizationTier::R0 && away > 2;
    }
    std::size_t grids_afar = 0u;
    for (const auto& [c, grid] : w.Hcal.gas_grids)
        grids_afar += std::max({std::llabs(c.x - here.x), std::llabs(c.y - here.y), std::llabs(c.z - here.z)}) > 1;
    std::cout << "[INFO] 5.24 after " << kWay.size() << " rooms " << in_full << " are simulated in full, "
              << w.Hcal.gas_grids.size() << " with the air of each cell, and " << most_grids << " at the most\n";
    CHECK_MSG(in_full == 27u && in_full_afar == 0u && awake_afar == 0u,
              "5.24 of " + std::to_string(in_full) + " rooms that are simulated in full " +
                  std::to_string(in_full_afar) + " are not beside the player, and " + std::to_string(awake_afar) +
                  " are awake farther away");
    CHECK_MSG(!w.Hcal.gas_grids.empty() && grids_afar == 0u,
              "5.24 the air of " + std::to_string(grids_afar) + " rooms far from the player is simulated by the cell");
    CHECK(w.Rcal.regions.at(saved_awake).tier == RealizationTier::R0);
}

} // namespace islwe::tests
