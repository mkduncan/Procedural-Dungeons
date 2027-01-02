// Loads a world that a walk kept and steps it, for the time of each stage and for the hash of its state.
#include "islwe/core/job_system.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/living_world.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

using namespace islwe;

namespace {

std::uint64_t now_ns() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

} // namespace

int main(int argc, char** argv) {
    const std::string path = argv[1];
    const int steps = argc > 2 ? std::atoi(argv[2]) : 400;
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
    std::printf("GRIDS gas %zu of %zu, flood %zu of %zu, fires %zu
", gas, w.Hcal.gas_grids.size(), flood,
                w.Hcal.surge_grids.size(), w.Rho.fires.size());
    const double per = 1.0 / (1000.0 * steps);
    std::printf("STEP %.0f us:", static_cast<double>(whole) * per);
    for (std::size_t i = 0; i < t.stage_us.size(); ++i)
        std::printf(" stage%zu %.0f", i + 1, static_cast<double>(t.stage_us[i]) * per);
    std::printf(" hash %.0f\n", static_cast<double>(t.determinism_hash_us) * per);
    return 0;
}
