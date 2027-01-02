// Loads a world that a walk kept and steps it, for the time of each stage and for the hash of its state.
#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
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

// A small world with all that a step goes through: water, air in rooms and in cells, heat, frost, acid, fires, rust,
// roofs, gates and doors. It is of `3.7.0`, and goes on for 120 steps. Now and then a place becomes finer or coarser,
// a room comes, a door turns, and the ledger begins anew. Tells its state, and what a listener would hear in it.
std::string small_world_after_steps(std::uint64_t seed, JobSystem* jobs) {
    std::mt19937_64 draw(seed);
    const auto below = [&](std::int64_t n) {
        return static_cast<std::int64_t>(draw() % static_cast<std::uint64_t>(n));
    };
    const auto one_in = [&](std::int64_t n) { return below(n) == 0; };
    const Seed128 seed128 = seed128_from_u64(0x5A11ull, seed);
    world::World w = world::World::create(
        seed128, *config::resolve_rule_stack("default", seed128, config::WorldGenerator::V370));
    const auto place = [&] { return ChunkCoord3D{below(4) - 1, -1 - below(2), below(3) - 1}; };
    const auto add_room = [&] {
        world::HydroChamberNode room{};
        room.id = {0x5A12ull, w.Hcal.chambers.size()};
        room.chunk = place();
        room.floor_y_mm = below(3'000);
        room.ceil_y_mm = room.floor_y_mm + 4'000;
        room.capacity_mL = 2'000'000 + below(400'000'000);
        room.water_mL = one_in(3) ? 0 : below(room.capacity_mL);
        room.pH_q8 = static_cast<std::int32_t>(600 + below(1'300));
        room.temperature_mK = static_cast<std::int32_t>(262'000 + below(40'000));
        room.wall_temperature_mK = one_in(3) ? room.temperature_mK : static_cast<std::int32_t>(262'000 + below(40'000));
        room.exposes_sulfide = one_in(2);
        room.exposes_coal = one_in(3);
        room.sealed = one_in(4);
        room.vented = !room.sealed;
        room.silt_turbidity_q16 = static_cast<std::int32_t>(below(90'000));
        room.scent_intensity_q16 = static_cast<std::int32_t>(below(65'536));
        room.ice_mass_mg = one_in(3) ? below(900'000'000) : 0;
        for (auto& zone : room.gas_umol)
            zone = {below(9'000'000), below(40'000'000), below(900'000), one_in(3) ? below(5'000'000) : 0,
                    0,                below(50'000),     0,              one_in(4) ? below(20'000) : 0};
        w.Hcal.chambers.push_back(room);
        world::TopologyNode node{};
        node.id = {0x5A13ull, w.Gamma.nodes.size()};
        node.chunk = room.chunk;
        w.Gamma.nodes.push_back(node);
        world::StructuralSpan roof{};
        roof.id = {0x5A14ull, w.Rho.spans.size()};
        roof.chunk = one_in(4) ? place() : room.chunk;
        roof.span_mm = static_cast<std::int32_t>(3'000 + below(12'000));
        roof.arch_thickness_mm = static_cast<std::int32_t>(500 + below(2'500));
        roof.depth_m = static_cast<std::int32_t>(100 + below(2'000));
        roof.shoring_support_mm = static_cast<std::int32_t>(below(2'000));
        roof.iron_corrosion_u16 = static_cast<std::int32_t>(one_in(3) ? 49'120 : below(49'000));
        w.Rho.spans.push_back(roof);
        const auto other = [&](std::size_t n) { return static_cast<std::uint32_t>(below(static_cast<std::int64_t>(n))); };
        for (int i = 0; i < 2; ++i) {
            world::HydroConduitEdge way{};
            way.node_a = static_cast<std::uint32_t>(w.Hcal.chambers.size() - 1u);
            way.node_b = other(w.Hcal.chambers.size());
            way.model = static_cast<world::HydraulicEdgeModelId>(below(5));
            way.crest_y_mm = below(2'500);
            way.conductance = below(40'000);
            way.air_conductance = below(400);
            way.aperture_u16 = static_cast<std::uint16_t>(one_in(2) ? 65'535 : below(65'536));
            w.Hcal.conduits.push_back(way);
            world::TopologyEdge edge{};
            edge.from = other(w.Gamma.nodes.size());
            edge.to = other(w.Gamma.nodes.size());
            edge.has_door = edge.door_open = one_in(3);
            if (edge.has_door && one_in(2)) w.Dcal.door_states[{0xD002ED6Eull, w.Gamma.edges.size()}] = one_in(2);
            w.Gamma.edges.push_back(edge);
        }
    };
    for (int i = 0; i < 18; ++i)
        add_room();
    for (const std::uint32_t with_cells : {0u, 7u})
        (void)simulation::enable_spatial_gas_grid(w, w.Hcal.chambers[with_cells].chunk, with_cells);
    for (std::uint32_t i = 0; i < 4u; ++i) {
        world::ActiveFire fire{};
        fire.id = {0x5A15ull, i};
        fire.chamber_index = i * 4u;
        fire.gas_zone = static_cast<std::uint8_t>(below(3));
        fire.fuel_g = 500 + below(4'000);
        fire.active = true;
        w.Rho.fires.push_back(fire);
    }
    for (int i = 0; i < 8; ++i) {
        const ChunkCoord3D heard_at = place();
        w.Psi.chunks[heard_at].chunk = heard_at;
    }
    for (int step = 0; step < 120; ++step) {
        if (step % 10 == 0) {
            simulation::transition_region_tier(w, place(), static_cast<world::RealizationTier>(below(5)));
            if (step % 30 == 0) add_room();
            if (step == 60) w.flux_gate = tx::ConservationGate{};
            if (!w.Dcal.door_states.empty()) w.Dcal.door_states.begin()->second = one_in(2);
        }
        simulation::step_world_tick(w, kEnvStepTicks20Hz, jobs);
    }
    const std::string state = hex_encode(w.compute_authoritative_hash()).substr(0u, 32u);
    std::vector<std::uint8_t> told;
    const auto tell = [&](std::int64_t value) {
        for (int i = 0; i < 64; i += 8)
            told.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> i));
    };
    for (const auto& [chunk, psi] : w.Psi.chunks) {
        tell(std::llround(static_cast<double>(psi.wind_speed_mps) * 1.0e3));
        tell(std::llround(static_cast<double>(psi.wind_whistle_hz)));
        tell(psi.blast_overpressure_Pa);
    }
    for (const auto& [chunk, budget] : w.L.chunks)
        tell(static_cast<std::int64_t>(budget.sim_tier));
    return state + " " + hex_encode(blake3_hash(told)).substr(0u, 16u);
}

} // namespace

int main(int argc, char** argv) {
    const std::string path = argv[1];
    if (path == "pins") {
        JobSystem four(4u);
        for (std::uint64_t seed = 1; seed <= 40; ++seed)
            for (JobSystem* j : {static_cast<JobSystem*>(nullptr), &four})
                std::printf("SMALL %d %s\n", static_cast<int>(seed), small_world_after_steps(seed, j).c_str());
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
    std::printf("GRIDS gas %zu of %zu, flood %zu of %zu, fires %zu\n", gas, w.Hcal.gas_grids.size(), flood,
                w.Hcal.surge_grids.size(), w.Rho.fires.size());
    // How much of the grids a step changes
    for (int round = 0; round < 3; ++round) {
        const auto water = w.Hcal.surge_grids;
        const auto air = w.Hcal.gas_grids;
        simulation::step_world_tick(w, kEnvStepTicks20Hz, &jobs, &t);
        for (const auto& [c, g] : w.Hcal.surge_grids) {
            const auto it = water.find(c);
            if (!g.active || it == water.end()) continue;
            int wet = 0, other = 0, moves = 0, rows = 0, rows_moving = 0;
            for (std::size_t z = 0; z < 32u; ++z) {
                bool any = false, moved = false;
                for (std::size_t x = 0; x < 32u; ++x) {
                    const std::size_t i = z * 32u + x;
                    const bool changed = g.water_mL[i] != it->second.water_mL[i] || g.hu_mm2_s[i] != it->second.hu_mm2_s[i] ||
                                         g.hv_mm2_s[i] != it->second.hv_mm2_s[i];
                    wet += g.water_mL[i] > 0 ? 1 : 0;
                    other += changed ? 1 : 0;
                    moves += (g.hu_mm2_s[i] | g.hv_mm2_s[i]) != 0 ? 1 : 0;
                    any = any || g.water_mL[i] > 0;
                    moved = moved || changed;
                }
                rows += any ? 1 : 0;
                rows_moving += moved ? 1 : 0;
            }
            std::printf("WATER %d at %lld,%lld,%lld: wet %d changed %d moving %d rows %d changed %d\n", round,
                        static_cast<long long>(c.x), static_cast<long long>(c.y), static_cast<long long>(c.z), wet, other, moves,
                        rows, rows_moving);
        }
        for (const auto& [c, g] : w.Hcal.gas_grids) {
            const auto it = air.find(c);
            if (!g.active || it == air.end()) continue;
            std::printf("AIR %d at %lld,%lld,%lld draft %d %d:", round, static_cast<long long>(c.x), static_cast<long long>(c.y),
                        static_cast<long long>(c.z), g.draft_vx_mm_s, g.draft_vz_mm_s);
            for (std::size_t s = 0; s < 8u; ++s) {
                int some = 0, changed = 0;
                for (std::size_t i = 0; i < g.gas_umol.size(); ++i) {
                    some += g.gas_umol[i][s] != 0 ? 1 : 0;
                    changed += g.gas_umol[i][s] != it->second.gas_umol[i][s] ? 1 : 0;
                }
                std::printf(" %d/%d", changed, some);
            }
            int warm = 0;
            for (std::size_t i = 0; i < g.thermal_mJ.size(); ++i)
                warm += g.thermal_mJ[i] != it->second.thermal_mJ[i] ? 1 : 0;
            std::printf(" heat %d\n", warm);
        }
    }
    const double per = 1.0 / (1000.0 * steps);
    std::printf("STEP %.0f us:", static_cast<double>(whole) * per);
    for (std::size_t i = 0; i < t.stage_us.size(); ++i)
        std::printf(" stage%zu %.0f", i + 1, static_cast<double>(t.stage_us[i]) * per);
    std::printf(" hash %.0f\n", static_cast<double>(t.determinism_hash_us) * per);
    return 0;
}
