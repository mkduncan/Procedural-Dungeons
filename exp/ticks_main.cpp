// Loads a world that a walk kept and steps it, for the time of each stage and for the hash of its state.
#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/job_system.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"

#include <algorithm>
#include <iterator>
#include <initializer_list>
#include <array>
#include <span>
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
                // Water of up to 16 m, which breaks out, and of up to 100 m, for which more than a double is used
                const std::int64_t deeper = seed == 6u ? 4 : seed == 7u ? 25 : 1;
                for (std::int64_t* const q : {&flood.water_mL[cell], &flood.hu_mm2_s[cell], &flood.hv_mm2_s[cell]})
                    *q *= deeper;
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
    world::World w =
        world::World::create(seed128, *config::resolve_rule_stack("default", seed128, config::WorldGenerator::V370));
    const auto place = [&] { return ChunkCoord3D{below(4) - 1, -1 - below(2), below(3) - 1}; };
    const auto add_room = [&] {
        world::HydroChamberNode room{};
        room.id = {0x5A12ull, w.Hcal.chambers.size()};
        room.chunk = place();
        room.floor_y_mm = below(3'000);
        room.ceil_y_mm = room.floor_y_mm + 4'000;
        room.capacity_mL = one_in(5) ? 100'000'000'000 + below(200'000'000'000) : 2'000'000 + below(400'000'000);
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
            zone = {below(9'000'000),
                    below(40'000'000),
                    below(900'000),
                    one_in(3) ? below(5'000'000) : 0,
                    0,
                    below(50'000),
                    0,
                    one_in(4) ? below(20'000) : 0};
        if (one_in(3)) // Nearly the same air from the floor to the roof
            for (std::size_t s = 0; s < 8u; ++s)
                for (const std::size_t zone : {1u, 2u})
                    room.gas_umol[zone][s] = room.gas_umol[0][s] > 0 ? room.gas_umol[0][s] + below(70) : 0;
        w.Hcal.chambers.push_back(room);
        const auto crust = static_cast<std::uint16_t>(64'000 + below(1'000));
        if (const auto [rock, is_new] = w.M.chunks.try_emplace(room.chunk); is_new) { // No crust ever gets less
            rock->second.chunk = room.chunk;
            rock->second.yellowboy_ochre_u16 = rock->second.soot_u16 = crust;
        }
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
        const auto other = [&](std::size_t n) {
            return static_cast<std::uint32_t>(below(static_cast<std::int64_t>(n)));
        };
        for (int i = 0; i < 2; ++i) {
            world::HydroConduitEdge way{};
            way.node_a = static_cast<std::uint32_t>(w.Hcal.chambers.size() - 1u);
            way.node_b = other(w.Hcal.chambers.size());
            way.model = static_cast<world::HydraulicEdgeModelId>(below(5));
            way.crest_y_mm = below(2'500);
            way.conductance = below(40'000);
            way.air_conductance = one_in(3) ? below(60'000) : below(400);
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
    // Small rooms whose water stands within three mm of that of their neighbour, some of them nearly full
    for (int i = 0; i < 8; ++i) {
        const auto first = static_cast<std::uint32_t>(w.Hcal.chambers.size());
        const std::int64_t level_mm = one_in(2) ? 3'395 + below(10) : 500 + below(3'000);
        for (const std::int64_t higher_mm : {std::int64_t{0}, 1 + below(3)}) {
            add_room();
            auto& room = w.Hcal.chambers.back();
            room.floor_y_mm = 1'000;
            room.ceil_y_mm = 5'000;
            room.capacity_mL = (2'000'000 + below(6'000'000)) * (one_in(3) ? 50 : 1);
            room.water_mL = (level_mm + higher_mm) * room.capacity_mL / 4'000 + 300;
            room.sealed = false;
            room.vented = true;
        }
        world::HydroConduitEdge way{};
        way.node_a = first;
        way.node_b = first + 1u;
        way.model = world::HydraulicEdgeModelId::SubmergedOrifice;
        way.conductance = 1'000 + below(20'000);
        way.aperture_u16 = 65'535;
        w.Hcal.conduits.push_back(way);
    }
    // Water that falls through two gates into the same room, which is finer for a while
    const auto upper = static_cast<std::uint32_t>(w.Hcal.chambers.size());
    for (const std::int64_t floor_mm : {9'000, 0}) {
        add_room();
        auto& room = w.Hcal.chambers.back();
        room.floor_y_mm = floor_mm;
        room.ceil_y_mm = floor_mm + 4'000;
        room.capacity_mL = 400'000'000;
        room.water_mL = floor_mm > 0 ? 380'000'000 : 20'000'000;
    }
    const ChunkCoord3D below_the_gates = w.Hcal.chambers[upper + 1u].chunk;
    for (const std::uint16_t aperture : {std::uint16_t{0}, std::uint16_t{65'535}}) {
        world::HydroConduitEdge gate{};
        gate.node_a = upper;
        gate.node_b = upper + 1u;
        gate.model = world::HydraulicEdgeModelId::SluiceGate;
        gate.conductance = 2'000;
        gate.aperture_u16 = aperture;
        w.Hcal.conduits.push_back(gate);
    }
    w.Gamma.edges.push_back(world::TopologyEdge{.from = upper, .to = upper + 1u});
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
    std::vector<std::uint8_t> told;
    const auto tell = [&](std::int64_t value) {
        for (int i = 0; i < 64; i += 8)
            told.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> i));
    };
    std::size_t from = 0u;
    int step_now = 0;
    const auto part = [&](const char* name) {
        if (seed <= 3u && jobs == nullptr)
            std::printf("PART %d %03d %s %zu %s\n", static_cast<int>(seed), step_now, name, told.size() - from,
                        hex_encode(blake3_hash(std::span(told).subspan(from))).substr(0u, 12u).c_str());
        from = told.size();
    };
    const auto tell_id = [&](StableId id) {
        tell(static_cast<std::int64_t>(id.hi));
        tell(static_cast<std::int64_t>(id.lo));
    };
    for (int step = 0; step < 120; ++step) {
        if (step == 42) simulation::transition_region_tier(w, below_the_gates, world::RealizationTier::R4);
        if (step == 72) simulation::transition_region_tier(w, below_the_gates, world::RealizationTier::R1);
        if (step % 10 == 0) {
            simulation::transition_region_tier(w, place(), static_cast<world::RealizationTier>(below(5)));
            if (step % 30 == 0) add_room();
            if (step == 60) w.flux_gate = tx::ConservationGate{};
            if (!w.Dcal.door_states.empty()) w.Dcal.door_states.begin()->second = one_in(2);
        }
        simulation::step_world_tick(w, kEnvStepTicks20Hz, jobs);
        std::ranges::copy(w.compute_authoritative_hash(), std::back_inserter(told));
        step_now = step;
        part("hash");
        for (const auto& [chunk, psi] : w.Psi.chunks) {
            tell(std::llround(static_cast<double>(psi.wind_speed_mps) * 1.0e3));
            tell(std::llround(static_cast<double>(psi.wind_whistle_hz)));
            tell(psi.blast_overpressure_Pa);
        }
        part("psi");
        for (const auto& [chunk, budget] : w.L.chunks)
            tell(static_cast<std::int64_t>(budget.sim_tier));
        part("tiers");
        for (const auto& [chunk, rock] : w.M.chunks) {
            tell(rock.yellowboy_ochre_u16);
            tell(rock.soot_u16);
        }
        part("crusts");
        for (const auto& edge : w.Gamma.edges)
            tell(edge.capabilities);
        part("edges");
        if (seed == 1u && jobs == nullptr && step < 3)
            for (const tx::FluxReceipt& r : w.flux_gate.committed_receipts_of(w.Omega.now.ticks - kEnvStepTicks20Hz))
                std::printf("LINE %d %016llx %016llx %016llx %lld\n", step,
                            static_cast<unsigned long long>(r.transaction_id.hi),
                            static_cast<unsigned long long>(r.from_owner.hi),
                            static_cast<unsigned long long>(r.to_owner.hi), static_cast<long long>(r.amount));
        for (const tx::FluxReceipt& r : w.flux_gate.committed_receipts_of(w.Omega.now.ticks - kEnvStepTicks20Hz)) {
            tell_id(r.transaction_id);
            tell_id(r.from_owner);
            tell_id(r.to_owner);
            tell(r.amount);
        }
        part("receipts");
    }
    return hex_encode(w.compute_authoritative_hash()).substr(0u, 16u) + " " +
           hex_encode(blake3_hash(told)).substr(0u, 32u);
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
    const double per = 1.0 / (1000.0 * steps);
    std::printf("STEP %.0f us:", static_cast<double>(whole) * per);
    for (std::size_t i = 0; i < t.stage_us.size(); ++i)
        std::printf(" stage%zu %.0f", i + 1, static_cast<double>(t.stage_us[i]) * per);
    std::printf(" hash %.0f\n", static_cast<double>(t.determinism_hash_us) * per);
    return 0;
}
