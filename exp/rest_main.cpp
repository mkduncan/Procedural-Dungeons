// Loads a world that a walk kept and steps it, for the time of each stage and for the hash of its state.
#include "islwe/core/job_system.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>

#include <atomic>
using namespace islwe;
namespace islwe::simulation { extern std::atomic<std::uint64_t> g_moves[64], g_flows[64], g_sub[4]; }

namespace {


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
        for (std::uint64_t seed = 1; seed <= 4; ++seed)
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
    const int steps = argc > 2 ? std::atoi(argv[2]) : 100;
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
    ChunkCoord3D here{};
    for (const auto& e : w.E.entities)
        if (e.kind == world::EntityKind::Player)
            here = {floor_div(e.pos.x_mm, kChunkExtentMm), floor_div(e.pos.y_mm, kChunkExtentMm),
                    floor_div(e.pos.z_mm, kChunkExtentMm)};
    const auto away = [&](ChunkCoord3D c) {
        return std::max({std::llabs(c.x - here.x), std::llabs(c.y - here.y), std::llabs(c.z - here.z)});
    };
    std::map<std::string, std::uint64_t> n;
    for (int i = 1; i <= steps; ++i) {
        const auto rooms = w.Hcal.chambers;
        const auto ways = w.Hcal.conduits;
        const auto spans = w.Rho.spans;
        const auto edges = w.Gamma.edges;
        const auto gas = w.Hcal.gas_grids;
        const auto surge = w.Hcal.surge_grids;
        simulation::step_world_tick(w, kEnvStepTicks20Hz, &jobs, nullptr);
        for (const auto& [c, g] : w.Hcal.gas_grids) {
            const auto it = gas.find(c);
            if (it == gas.end()) { ++n["gas grid new"]; continue; }
            const auto& o = it->second;
            ++n["gas grids"];
            if (g.active) ++n["gas grids active"];
            if (g.draft_vx_mm_s != 0 || g.draft_vz_mm_s != 0) ++n["gas grids with draft"];
            if (o.draft_vx_mm_s != g.draft_vx_mm_s || o.draft_vz_mm_s != g.draft_vz_mm_s) ++n["gas draft changed"];
            bool any = o.thermal_mJ != g.thermal_mJ;
            if (any) ++n["gas heat changed"];
            std::uint64_t cells = 0;
            std::array<bool, 8> sp{}, there{};
            for (std::size_t i = 0; i < g.gas_umol.size(); ++i) {
                cells += o.gas_umol[i] != g.gas_umol[i];
                for (std::size_t s = 0; s < 8u; ++s) {
                    sp[s] = sp[s] || o.gas_umol[i][s] != g.gas_umol[i][s];
                    there[s] = there[s] || g.gas_umol[i][s] > 0;
                }
            }
            n["gas cells changed"] += cells;
            for (std::size_t s = 0; s < 8u; ++s) {
                if (sp[s]) ++n["gas species changed " + std::to_string(s)];
                if (there[s]) ++n["gas species there " + std::to_string(s)];
            }
            if (any || cells) ++n["gas grids changed"];
        }
        for (const auto& [c, g] : w.Hcal.surge_grids) {
            const auto it = surge.find(c);
            if (it == surge.end()) { ++n["flood grid new"]; continue; }
            const auto& o = it->second;
            ++n["flood grids"];
            if (g.active) ++n["flood grids active"];
            if (o.water_mL != g.water_mL) ++n["flood water changed"];
            if (o.hu_mm2_s != g.hu_mm2_s || o.hv_mm2_s != g.hv_mm2_s) ++n["flood speed changed"];
            for (std::size_t i = 0; i < g.water_mL.size(); ++i) {
                if (g.water_mL[i] > 0) ++n["flood wet cells"];
                if (g.hu_mm2_s[i] != 0 || g.hv_mm2_s[i] != 0) ++n["flood moving cells"];
                if (o.water_mL[i] != g.water_mL[i]) ++n["flood cells changed"];
            }
        }
        for (std::size_t r = 0; r < rooms.size(); ++r) {
            const auto &a = rooms[r], &b = w.Hcal.chambers[r];
            const std::string where = away(b.chunk) > 2 ? "far " : "near ";
            ++n[where + "rooms"];
            bool any = false;
            const auto look = [&](const char* what, bool other) {
                if (other) ++n[where + "room " + what], any = true;
            };
            look("water", a.water_mL != b.water_mL);
            look("pH", a.pH_q8 != b.pH_q8);
            look("temperature", a.temperature_mK != b.temperature_mK);
            look("gas rest", a.gas_heat_rem_mJ != b.gas_heat_rem_mJ);
            look("wall", a.wall_temperature_mK != b.wall_temperature_mK);
            look("wall rest", a.wall_heat_rem_mJ != b.wall_heat_rem_mJ);
            look("pressure", a.pressure_Pa != b.pressure_Pa);
            look("silt", a.silt_turbidity_q16 != b.silt_turbidity_q16);
            look("scent", a.scent_intensity_q16 != b.scent_intensity_q16);
            look("dissolved", a.dissolved_mass_mg != b.dissolved_mass_mg);
            look("ice", a.ice_mass_mg != b.ice_mass_mg);
            look("gas", a.gas_umol != b.gas_umol);
            static const char* kGas[] = {"gas 0", "gas 1", "gas 2", "gas 3", "gas 4", "gas 5", "gas 6", "gas 7"};
            for (std::size_t s = 0; s < 8u; ++s)
                look(kGas[s], a.gas_umol[0][s] != b.gas_umol[0][s] || a.gas_umol[1][s] != b.gas_umol[1][s] ||
                                  a.gas_umol[2][s] != b.gas_umol[2][s]);
            look("changed", any);
            if (b.exposes_coal) ++n[where + "coal"];
            if (b.exposes_sulfide) ++n[where + "sulfide"];
            if (b.sealed) ++n[where + "sealed"];
            if (b.water_mL > 0) ++n[where + "wet"];
            if (b.temperature_mK != b.wall_temperature_mK) ++n[where + "warmer than its wall"];
        }
        for (std::size_t e = 0; e < ways.size(); ++e) {
            const auto& b = w.Hcal.conduits[e];
            if (b.node_a >= rooms.size() || b.node_b >= rooms.size()) continue;
            const std::string where = away(rooms[b.node_a].chunk) > 2 && away(rooms[b.node_b].chunk) > 2 ? "far " : "near ";
            ++n[where + "ways"];
            if (b.last_air_flux_mL != 0) ++n[where + "way with wind"];
            if (b.last_water_flux_mL != 0) ++n[where + "way with water"];
            if (b.last_air_flux_mL != ways[e].last_air_flux_mL) ++n[where + "way wind changed"];
            if (b.last_water_flux_mL != ways[e].last_water_flux_mL) ++n[where + "way water changed"];
            const auto &p = w.Hcal.chambers[b.node_a], &q = w.Hcal.chambers[b.node_b];
            if (p.wall_temperature_mK != q.wall_temperature_mK) ++n[where + "way walls differ"];
        }
        for (std::size_t s = 0; s < spans.size(); ++s)
            if (spans[s].iron_corrosion_u16 != w.Rho.spans[s].iron_corrosion_u16) ++n["spans rusted"];
        n["spans"] += spans.size();
        for (std::size_t e = 0; e < edges.size(); ++e)
            if (edges[e].blocked != w.Gamma.edges[e].blocked || edges[e].capabilities != w.Gamma.edges[e].capabilities)
                ++n["edges changed"];
        if (w.last_book) {
            n["lines"] += w.last_book->lines.size();
            for (const auto& l : w.last_book->lines)
                if (l.tag) ++n[std::string("line ") + l.tag];
        }
        n["regions"] += w.Rcal.regions.size();
        n["entities"] += w.E.entities.size();
        n["edit places"] += w.Dcal.sdf_edits.size();
        n["sounds"] += w.Psi.chunks.size();
        n["surfaces"] += w.M.chunks.size();
        n["fires"] += w.Rho.fires.size();
        for (const auto& f : w.Rho.fires) {
            if (!f.active || f.chamber_index >= w.Hcal.chambers.size()) continue;
            ++n["fires that burn"];
            for (const auto& [c, g] : w.Hcal.gas_grids)
                if (g.active && g.parent_chamber_idx == f.chamber_index) {
                    ++n["fires that burn in a grid"];
                    break;
                }
        }
        for (const auto& [c, all] : w.Dcal.sdf_edits)
            n["edits"] += all.size();
    }
    for (int k = 0; k < 60; ++k)
        if (const auto all = simulation::g_moves[k].load(); all > 0)
            std::printf("  moves of %d to side %d: %10.2f, with a flow %10.2f\n", k / 6, k % 6, static_cast<double>(all) / steps,
                        static_cast<double>(simulation::g_flows[k].load()) / steps);
    std::printf("  flood steps %llu, substeps %llu\n", static_cast<unsigned long long>(simulation::g_sub[0].load()),
                static_cast<unsigned long long>(simulation::g_sub[1].load()));
    for (const auto& [what, count] : n)
        std::printf("  %-32s %10.2f\n", what.c_str(), static_cast<double>(count) / steps);
    for (const auto& [c, g] : w.Hcal.gas_grids)
        std::printf("GAS %lld away, active %d\n", static_cast<long long>(away(c)), g.active);
    for (const auto& [c, g] : w.Hcal.surge_grids) {
        std::int64_t water = 0, deepest = 0, fast = 0;
        for (const auto q : g.water_mL)
            water += q, deepest = std::max(deepest, q);
        for (const auto q : g.hu_mm2_s)
            fast += q != 0;
        std::printf("FLOOD %lld away, active %d, %lld mL, %lld in one cell, %lld cells flow\n", static_cast<long long>(away(c)),
                    g.active, static_cast<long long>(water), static_cast<long long>(deepest), static_cast<long long>(fast));
    }
    // What the player dug beside the place where it was held in world 42
    if (path.find("/42/") != std::string::npos)
        for (const auto& [c, edits] : w.Dcal.sdf_edits)
            if (std::llabs(c.x + 16) <= 1 && std::llabs(c.y - 3) <= 1 && std::llabs(c.z + 2) <= 1)
                for (const auto& e : edits)
                    std::printf("DUG %lld %lld %lld: kind %d, %lld %lld %lld half %lld %lld %lld, radius %d, material %d\n",
                                static_cast<long long>(c.x), static_cast<long long>(c.y), static_cast<long long>(c.z),
                                static_cast<int>(e.kind), static_cast<long long>(e.local_center_mm.x), static_cast<long long>(e.local_center_mm.y),
                                static_cast<long long>(e.local_center_mm.z), static_cast<long long>(e.half_extents_mm.x),
                                static_cast<long long>(e.half_extents_mm.y), static_cast<long long>(e.half_extents_mm.z), e.radius_mm,
                                static_cast<int>(e.mat_id));
    return 0;
}
