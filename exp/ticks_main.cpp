// Loads a world that a walk kept and steps it, for the time of each stage and for the hash of its state.
#include "islwe/core/job_system.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace islwe;

namespace {

std::uint64_t now_ns() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

// Five places with air in cells and five with water, most beside each other, after thirty steps
world::World grids_after_steps(std::uint64_t seed, JobSystem* jobs) {
    std::mt19937_64 draw(seed);
    const auto some = [&](std::int64_t from, std::int64_t to) {
        return from + static_cast<std::int64_t>(draw() % static_cast<std::uint64_t>(to - from));
    };
    world::World w{};
    constexpr std::array<ChunkCoord3D, 5> kPlaces{{{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0}, {3, 0, 0}}};
    for (std::uint32_t i = 0; i < kPlaces.size(); ++i) {
        world::HydroChamberNode room{};
        room.id = {0x200ull, i};
        room.chunk = kPlaces[i];
        room.capacity_mL = 2'000'000'000;
        w.Hcal.chambers.push_back(room);

        auto& air = w.Hcal.gas_grids[kPlaces[i]];
        air.chunk = kPlaces[i];
        air.parent_chamber_idx = i;
        air.active = i != 2u || seed % 2u == 0u;
        air.draft_vx_mm_s = static_cast<std::int32_t>(i == 4u ? 0 : some(-900, 900));
        air.draft_vz_mm_s = static_cast<std::int32_t>(i == 4u ? 0 : some(-9'000, 9'000));
        for (std::size_t cell = 0; cell < air.gas_umol.size(); ++cell) {
            for (std::size_t s = 0; s < 8u; ++s)
                if (s < 2u || draw() % 8u < i) air.gas_umol[cell][s] = some(0, s < 2u ? 700'000'000 : 90'000);
            air.thermal_mJ[cell] = some(0, 9'000'000'000);
            if (seed % 5u == 0u && i == 1u) { // More than a double is used for
                for (std::int64_t& umol : air.gas_umol[cell])
                    umol *= 100'000;
                air.thermal_mJ[cell] *= 100'000;
            }
        }

        auto& flood = w.Hcal.surge_grids[kPlaces[i]];
        flood.chunk = kPlaces[i];
        flood.target_sump_node = i;
        flood.active = i == 0u || i == 4u;
        for (std::size_t z = 0; z < 32u; ++z)
            for (std::size_t x = 0; x < 32u; ++x) {
                const std::size_t cell = z * 32u + x;
                flood.floor_mm[cell] = static_cast<std::int32_t>(some(0, 60) + (x > 20u ? 900 : 0));
                if (!flood.active || (x + z) % 7u < 2u) continue;
                if (seed % 2u == 0u && (x / 5u + z / 3u) % 4u != 0u) continue; // A few pools, and dry ground
                flood.water_mL[cell] = some(0, z < 8u ? 4'000'000 : 60'000);
                flood.hu_mm2_s[cell] = some(-2'000'000, 2'000'000);
                flood.hv_mm2_s[cell] = some(-2'000'000, 2'000'000);
            }
    }
    for (int step = 0; step < 30; ++step) {
        simulation::step_flash_flood_grids(w, 6'000, jobs);
        simulation::step_spatial_gas_grids(w, 6'000, jobs);
        w.Omega.now.ticks += 6'000;
    }
    return w;
}

} // namespace

int main(int argc, char** argv) {
    const std::string path = argv[1];
    if (path == "pins") {
        JobSystem four(4u);
        for (std::uint64_t seed = 1; seed <= 40; ++seed)
            for (JobSystem* j : {static_cast<JobSystem*>(nullptr), &four}) {
                const world::World g = grids_after_steps(seed, j);
                std::printf("PIN %d ", static_cast<int>(seed));
                for (const auto b : g.compute_authoritative_hash())
                    std::printf("%02x", b);
                std::size_t wet = 0, flows = 0;
                for (const auto& [c, f] : g.Hcal.surge_grids) {
                    wet += f.active ? 1u : 0u;
                    for (const auto q : f.hu_mm2_s)
                        flows += q != 0 ? 1u : 0u;
                }
                std::printf(" %llu wet %zu flows %zu\n", static_cast<unsigned long long>(g.next_flux_tx_ordinal), wet, flows);
            }
        return 0;
    }
    const int steps = argc > 2 ? std::atoi(argv[2]) : 400;
    // How much memory is gone through between two steps, as the rest of a frame does
    std::vector<std::uint64_t> other(argc > 4 ? static_cast<std::size_t>(std::atoi(argv[4])) << 17u : 0u, 1u);
    std::uint64_t sum = 0;
    const unsigned threads = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1u;
    auto sc = persistence::SaveContainer::open_existing(path);
    if (!sc) return std::printf("NOT OPENED %s\n", sc.error().message.c_str()), 1;
    auto loaded = sc->load_world_snapshot();
    if (!loaded) return std::printf("NOT LOADED %s\n", loaded.error().message.c_str()), 1;
    world::World& w = *loaded;
    w.Rho.rooms_take_falls = true;
    // The topology is not in a save: a node for each room, two in each way between, and an edge through each
    std::map<ChunkCoord3D, std::uint32_t> node_of;
    for (const auto& c : w.Hcal.chambers) {
        if (!node_of.try_emplace(c.chunk, static_cast<std::uint32_t>(w.Gamma.nodes.size())).second) continue;
        w.Gamma.nodes.push_back(world::TopologyNode{c.id, c.chunk, {}, 2400, 0u});
    }
    for (std::size_t i = 0; i < w.Hcal.conduits.size(); ++i) {
        const auto& cd = w.Hcal.conduits[i];
        if (cd.node_a >= w.Hcal.chambers.size() || cd.node_b >= w.Hcal.chambers.size()) continue;
        std::uint32_t last = node_of.at(w.Hcal.chambers[cd.node_a].chunk);
        for (std::uint32_t k = 0; k < 2u; ++k) {
            world::TopologyEdge e{};
            e.from = last;
            e.to = static_cast<std::uint32_t>(w.Gamma.nodes.size());
            if (k == 1u) {
                e.to = node_of.at(w.Hcal.chambers[cd.node_b].chunk);
            } else {
                w.Gamma.nodes.push_back(world::TopologyNode{StableId{0x7E57ull, i}, w.Hcal.chambers[cd.node_a].chunk,
                                                            {}, 2400, 1u});
            }
            e.has_door = i % 16u == 0u && k == 1u;
            e.door_open = e.has_door;
            w.Gamma.edges.push_back(e);
            last = e.to;
        }
    }
    std::printf("WORLD %s: rooms %zu ways %zu nodes %zu edges %zu doors %zu\n", path.c_str(), w.Hcal.chambers.size(),
                w.Hcal.conduits.size(), w.Gamma.nodes.size(), w.Gamma.edges.size(), w.Dcal.door_states.size());
    JobSystem jobs(threads);
    simulation::TickStageTimings t{};
    t.now_us = &now_ns;
    std::uint64_t whole = 0;
    for (int i = 1; i <= steps; ++i) {
        for (std::size_t k = 0; k < other.size(); k += 8u)
            sum += ++other[k];
        const std::uint64_t t0 = now_ns();
        simulation::step_world_tick(w, kEnvStepTicks20Hz, &jobs, &t);
        whole += now_ns() - t0;
        if (i % 100 != 0) continue;
        const auto h = w.compute_authoritative_hash();
        std::printf("HASH %d %02x%02x%02x%02x%02x%02x%02x%02x\n", i, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
    }
    std::size_t gas = 0, flood = 0;
    for (const auto& [c, g] : w.Hcal.gas_grids)
        gas += g.active ? 1u : 0u;
    for (const auto& [c, g] : w.Hcal.surge_grids)
        flood += g.active ? 1u : 0u;
    std::printf("GRIDS gas %zu of %zu, flood %zu of %zu, fires %zu\n", gas, w.Hcal.gas_grids.size(), flood,
                w.Hcal.surge_grids.size(), w.Rho.fires.size());
    const double per = 1.0 / (1000.0 * steps);
    std::printf("STEP %.0f us:", static_cast<double>(whole) * per);
    for (std::size_t i = 0; i < t.stage_us.size(); ++i)
        std::printf(" stage%zu %.0f", i + 1, static_cast<double>(t.stage_us[i]) * per);
    std::printf(" hash %.0f (%llu)\n", static_cast<double>(t.determinism_hash_us) * per, static_cast<unsigned long long>(sum % 10u));
    return 0;
}
