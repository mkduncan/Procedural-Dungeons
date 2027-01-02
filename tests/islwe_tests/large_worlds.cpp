#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/channels.hpp"
#include "islwe/world/flux_ledger.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using world::HydraulicEdgeModelId;

ChunkCoord3D chunk_at(const QuantizedWorldPoint& p) {
    return {floor_div(p.x_mm, kChunkExtentMm), floor_div(p.y_mm, kChunkExtentMm), floor_div(p.z_mm, kChunkExtentMm)};
}

// A small world with everything that opens and closes a passage, often several at one place. Some ends lead nowhere.
struct RandomWorld {
    std::mt19937_64 draw;
    world::World w;

    explicit RandomWorld(std::uint64_t seed) : draw(seed) { grow(); }

    std::uint64_t below(std::uint64_t n) { return draw() % n; }
    bool one_in(std::uint64_t n) { return below(n) == 0u; }
    ChunkCoord3D chunk() {
        return {static_cast<std::int64_t>(below(4u)) - 2, static_cast<std::int64_t>(below(2u)) - 1,
                static_cast<std::int64_t>(below(4u)) - 2};
    }

    void grow() {
        for (int i = 0; i < 12; ++i) {
            world::HydroChamberNode room{};
            room.chunk = chunk();
            room.water_mL = one_in(2u) ? static_cast<std::int64_t>(below(1'000'000u)) : 0;
            room.pH_q8 = static_cast<std::int32_t>(600u + below(1'200u));
            w.Hcal.chambers.push_back(room);
        }
        for (int i = 0; i < 24; ++i) {
            world::HydroConduitEdge way{};
            way.node_a = static_cast<std::uint32_t>(below(w.Hcal.chambers.size() + 1u));
            way.node_b = static_cast<std::uint32_t>(below(w.Hcal.chambers.size()));
            way.model = static_cast<HydraulicEdgeModelId>(below(5u));
            if (one_in(3u)) way.aperture_u16 = static_cast<std::uint16_t>(below(65'536u));
            const std::uint64_t number = w.Hcal.conduits.size();
            if (way.model == HydraulicEdgeModelId::SluiceGate && one_in(2u))
                w.Dcal.sluice_apertures[{0x5101CEull, number}] =
                    one_in(2u) ? std::uint16_t{0} : static_cast<std::uint16_t>(below(65'536u));
            w.Hcal.conduits.push_back(way);
        }
        for (int i = 0; i < 16; ++i) {
            world::TopologyNode node{};
            node.id = {0x0DEull, w.Gamma.nodes.size()};
            node.chunk = chunk();
            if (one_in(12u)) w.Dcal.door_states[node.id] = one_in(2u);
            w.Gamma.nodes.push_back(node);
        }
        for (int i = 0; i < 48; ++i) {
            world::TopologyEdge edge{};
            edge.from = static_cast<std::uint32_t>(below(w.Gamma.nodes.size() + 1u));
            edge.to = static_cast<std::uint32_t>(below(w.Gamma.nodes.size() + 1u));
            edge.capabilities = static_cast<std::uint16_t>(below(256u));
            edge.blocked = one_in(4u);
            edge.has_door = one_in(4u);
            edge.door_open = one_in(2u);
            if (one_in(20u)) w.Dcal.door_states[{0xD002ED6Eull, w.Gamma.edges.size()}] = one_in(2u);
            w.Gamma.edges.push_back(edge);
        }
        for (int i = 0; i < 12; ++i) {
            world::StructuralSpan roof{};
            roof.chunk = chunk();
            roof.collapsed = one_in(12u);
            roof.shoring_support_mm = static_cast<std::int32_t>(below(2'000u));
            roof.iron_corrosion_u16 = static_cast<std::int32_t>(below(49'160u));
            if (one_in(3u)) roof.iron_corrosion_u16 = 49'150;
            w.Rho.spans.push_back(roof);
        }
        for (int i = 0; i < 6; ++i) {
            world::EntityRecord thing{};
            thing.id = {0xE47ull, w.E.entities.size()};
            thing.tag = one_in(3u) ? "iron_portcullis" : "stone";
            const ChunkCoord3D c = chunk();
            thing.pos = {c.x * kChunkExtentMm + static_cast<std::int64_t>(below(kChunkExtentMm)),
                         c.y * kChunkExtentMm + 5, c.z * kChunkExtentMm + 7};
            if (one_in(2u)) w.Dcal.door_states[thing.id] = one_in(2u);
            w.E.entities.push_back(thing);
        }
        geometry::SdfEditDelta dig{};
        dig.kind = one_in(4u) ? geometry::SdfEditKind::PlaceMasonry : geometry::SdfEditKind::CarveSphere;
        dig.tick = one_in(3u) ? 0 : 6'000;
        w.Dcal.sdf_edits[chunk()].push_back(dig);
    }
};

// Stage 4 of a step, read off its rule: every gate, door, roof and digging against every passage
void passages_one_by_one(world::World& w) {
    constexpr auto kWalk = static_cast<unsigned>(world::TraversalCapability::Walk);
    constexpr auto kFluid = static_cast<unsigned>(world::TraversalCapability::Fluid);
    constexpr auto kCart = static_cast<unsigned>(world::TraversalCapability::Minecart);
    const auto set = [](world::TopologyEdge& e, unsigned which, bool on) {
        e.capabilities = static_cast<std::uint16_t>(on ? e.capabilities | which : e.capabilities & ~which);
    };
    const auto state = [](const world::TopologyEdge& e) {
        return std::tuple(e.capabilities, e.blocked, e.has_door, e.door_open);
    };
    const auto passage_at = [&](const world::TopologyEdge& e, ChunkCoord3D c) {
        return (e.from < w.Gamma.nodes.size() && w.Gamma.nodes[e.from].chunk == c) ||
               (e.to < w.Gamma.nodes.size() && w.Gamma.nodes[e.to].chunk == c);
    };
    const auto way_at = [&](const world::HydroConduitEdge& e, ChunkCoord3D c) {
        return (e.node_a < w.Hcal.chambers.size() && w.Hcal.chambers[e.node_a].chunk == c) ||
               (e.node_b < w.Hcal.chambers.size() && w.Hcal.chambers[e.node_b].chunk == c);
    };
    const auto same_ends = [&](const world::HydroConduitEdge& way, const world::TopologyEdge& e) {
        if (way.node_a >= w.Hcal.chambers.size() || way.node_b >= w.Hcal.chambers.size() ||
            e.from >= w.Gamma.nodes.size() || e.to >= w.Gamma.nodes.size())
            return false;
        const ChunkCoord3D a = w.Hcal.chambers[way.node_a].chunk, b = w.Hcal.chambers[way.node_b].chunk;
        const ChunkCoord3D c = w.Gamma.nodes[e.from].chunk, d = w.Gamma.nodes[e.to].chunk;
        return (a == c && b == d) || (a == d && b == c);
    };
    const std::vector<world::TopologyEdge> before = w.Gamma.edges;

    for (std::size_t i = 0; i < w.Hcal.conduits.size(); ++i) {
        auto& way = w.Hcal.conduits[i];
        if (way.model != HydraulicEdgeModelId::SluiceGate) continue;
        if (const auto it = w.Dcal.sluice_apertures.find({0x5101CEull, i}); it != w.Dcal.sluice_apertures.end())
            way.aperture_u16 = it->second;
        for (auto& e : w.Gamma.edges)
            if (same_ends(way, e)) set(e, kFluid, way.aperture_u16 > 0u);
    }
    for (std::size_t i = 0; i < w.Gamma.edges.size(); ++i) {
        auto& e = w.Gamma.edges[i];
        std::vector<StableId> doors{{0xD002ED6Eull, i}};
        for (const std::uint32_t end : {e.from, e.to})
            if (end < w.Gamma.nodes.size()) doors.push_back(w.Gamma.nodes[end].id);
        for (const auto& thing : w.E.entities)
            if (e.has_door && passage_at(e, chunk_at(thing.pos))) doors.push_back(thing.id);
        const auto known = std::ranges::find_if(doors, [&](StableId id) { return w.Dcal.door_states.contains(id); });
        if (known == doors.end()) continue;
        const bool open = w.Dcal.door_states.at(*known);
        e.has_door = true;
        e.door_open = open;
        e.blocked = !open;
        set(e, kWalk | kFluid, open);
        for (auto& way : w.Hcal.conduits)
            if (way.model != HydraulicEdgeModelId::SluiceGate && way.model != HydraulicEdgeModelId::DarcySeepage &&
                same_ends(way, e))
                way.aperture_u16 = open ? 65'535u : 0u;
    }
    for (const auto& roof : w.Rho.spans) {
        if (!roof.collapsed) continue;
        for (auto& e : w.Gamma.edges) {
            if (!passage_at(e, roof.chunk)) continue;
            e.blocked = true;
            set(e, kWalk | kCart, false);
        }
        for (auto& way : w.Hcal.conduits)
            if (way.model != HydraulicEdgeModelId::DarcySeepage && way_at(way, roof.chunk))
                way.aperture_u16 = std::min<std::uint16_t>(way.aperture_u16, 6'554u);
    }
    for (const auto& [chunk, edits] : w.Dcal.sdf_edits) {
        if (std::ranges::none_of(edits, [](const geometry::SdfEditDelta& e) {
                return e.tick > 0 && e.kind == geometry::SdfEditKind::CarveSphere;
            }))
            continue;
        for (auto& way : w.Hcal.conduits) {
            if (way.model != HydraulicEdgeModelId::DarcySeepage || !way_at(way, chunk)) continue;
            way.model = HydraulicEdgeModelId::SubmergedOrifice;
            way.conductance = std::max<std::int64_t>(120, way.conductance * 4);
            way.air_conductance = std::max<std::int64_t>(40, way.air_conductance);
            way.aperture_u16 = 65'535u;
        }
        for (auto& e : w.Gamma.edges) {
            if (!passage_at(e, chunk) || (e.has_door && !e.door_open)) continue;
            if (std::ranges::any_of(w.Rho.spans,
                                    [&](const auto& roof) { return roof.collapsed && passage_at(e, roof.chunk); }))
                continue;
            e.blocked = false;
            set(e, kFluid, true);
        }
    }
    if (!std::ranges::equal(before, w.Gamma.edges, {}, state, state)) ++w.N.version;
}

// The same for the rust of a step of 6,000 ticks where no rock reacts: each damp room against every roof
void rust_one_by_one(world::World& w, std::int32_t timber_lasts_mm) {
    for (const auto& room : w.Hcal.chambers) {
        if (room.water_mL <= 0) continue;
        for (auto& roof : w.Rho.spans) {
            if (roof.chunk != room.chunk) continue;
            roof.iron_corrosion_u16 = std::min(65'535, roof.iron_corrosion_u16 + (room.pH_q8 < 1'152 ? 6 : 1));
            if (roof.iron_corrosion_u16 < 49'152) continue;
            for (auto& e : w.Gamma.edges) {
                if (!e.has_door || !((e.from < w.Gamma.nodes.size() && w.Gamma.nodes[e.from].chunk == roof.chunk) ||
                                     (e.to < w.Gamma.nodes.size() && w.Gamma.nodes[e.to].chunk == roof.chunk)))
                    continue;
                if (e.door_open || !e.blocked) ++w.N.version;
                e.door_open = false;
                e.blocked = true;
            }
            for (const auto& thing : w.E.entities)
                if (chunk_at(thing.pos) == roof.chunk &&
                    (w.Dcal.door_states.contains(thing.id) || thing.tag == "iron_portcullis"))
                    w.Dcal.door_states[thing.id] = false;
            if (!roof.collapsed && roof.shoring_support_mm > timber_lasts_mm)
                roof.shoring_support_mm = std::max(timber_lasts_mm, roof.shoring_support_mm - 2);
        }
    }
}

// What the two leave behind, for a comparison
auto passages_of(const world::World& w) {
    std::vector<std::array<std::int64_t, 5>> all;
    all.reserve(w.Gamma.edges.size() + w.Hcal.conduits.size() + w.Rho.spans.size());
    for (const auto& e : w.Gamma.edges)
        all.push_back({e.capabilities, e.blocked, e.has_door, e.door_open, 0});
    for (const auto& e : w.Hcal.conduits)
        all.push_back({static_cast<std::int64_t>(e.model), e.conductance, e.air_conductance, e.aperture_u16, 1});
    for (const auto& r : w.Rho.spans)
        all.push_back({r.iron_corrosion_u16, r.shoring_support_mm, r.collapsed, 0, 2});
    return std::tuple(all, w.Dcal.door_states, w.N.version);
}

void passages_come_out_the_same() {
    std::size_t wrong = 0, wrong_rust = 0, changed = 0, rusted = 0;
    for (std::uint64_t seed = 1; seed <= 60; ++seed) {
        RandomWorld r(seed);
        for (int round = 0; round < 4; ++round) {
            world::World plain = r.w;
            const auto before = passages_of(r.w);
            passages_one_by_one(plain);
            simulation::step_passages(r.w);
            wrong += passages_of(plain) != passages_of(r.w);
            changed += passages_of(r.w) != before;

            const auto then = passages_of(r.w);
            rust_one_by_one(plain, r.w.generator() >= config::WorldGenerator::V370
                                       ? simulation::structure::timber_of_room_mm(true)
                                       : 0);
            simulation::step_acid_mine_drainage(r.w, 6'000);
            wrong_rust += passages_of(plain) != passages_of(r.w);
            rusted += passages_of(r.w) != then;

            // The lists of the step have to see what comes and what moves.
            if (round % 2 == 0) r.grow();
            r.w.Hcal.chambers[r.below(r.w.Hcal.chambers.size())].chunk = r.chunk();
            r.w.Rho.spans[r.below(r.w.Rho.spans.size())].chunk = r.chunk();
            r.w.Gamma.nodes[r.below(r.w.Gamma.nodes.size())].chunk = r.chunk();
            r.w.Gamma.edges[r.below(r.w.Gamma.edges.size())].to = 3u;
            r.w.Hcal.conduits[r.below(r.w.Hcal.conduits.size())].node_a = 5u;
        }
    }
    CHECK_MSG(wrong == 0u && changed >= 60u, "5.25 in " + std::to_string(wrong) +
                                                 " of 240 worlds a step leaves the passages in another state than its "
                                                 "rule, and it changed " +
                                                 std::to_string(changed));
    CHECK_MSG(wrong_rust == 0u && rusted >= 200u, "5.25 in " + std::to_string(wrong_rust) +
                                                      " of 240 worlds rust leaves another state than its rule, and it "
                                                      "changed " +
                                                      std::to_string(rusted));
}

// A roof is computed again when anything changed that its strength comes from.
void roofs_are_computed_again() {
    std::mt19937_64 draw(3u);
    world::World w{};
    for (int i = 0; i < 40; ++i) {
        world::StructuralSpan roof{};
        roof.chunk = {i / 2, 0, 0};
        roof.rock_unit_id = static_cast<std::uint8_t>(1 + i % 12);
        w.Rho.spans.push_back(roof);
        world::HydroChamberNode room{};
        room.chunk = {i / 2, 0, 0};
        w.Hcal.chambers.push_back(room);
    }
    w.Rho.rooms_take_falls = true;
    std::size_t wrong = 0, other = 0;
    for (int step = 0; step < 300; ++step) {
        auto& roof = w.Rho.spans[draw() % w.Rho.spans.size()];
        const auto some = [&](std::int32_t from, std::int32_t to) {
            return from + static_cast<std::int32_t>(draw() % static_cast<std::uint64_t>(to - from));
        };
        switch (draw() % 14u) {
        case 0:
            roof.rock_unit_id = static_cast<std::uint8_t>(some(1, 13));
            break;
        case 1:
            roof.gsi = some(30, 90);
            break;
        case 2:
            roof.sigma_ci_mpa = some(20, 200);
            break;
        case 3:
            roof.density_kg_m3 = some(2'000, 3'000);
            break;
        case 4:
            roof.span_mm = some(2'000, 12'000);
            break;
        case 5:
            roof.arch_thickness_mm = some(600, 3'200);
            break;
        case 6:
            roof.shoring_support_mm = some(0, 2'000);
            break;
        case 7:
            roof.column_support_mm = some(0, 2'000);
            break;
        case 8:
            roof.depth_m = some(50, 5'000);
            break;
        case 9:
            roof.principal_stress_s1_q16 = some(50'000, 90'000);
            break;
        case 10:
            roof.principal_stress_s2_q16 = some(40'000, 50'000);
            break;
        case 11:
            roof.principal_stress_s3_q16 = some(20'000, 40'000);
            break;
        case 12:
            roof.principal_stress_azimuth_q16 = some(0, 400'000);
            break;
        default:
            w.Hcal.chambers[draw() % w.Hcal.chambers.size()].water_mL = some(0, 1'000'000);
            break;
        }
        world::World fresh = w;
        fresh.Rho.checks.clear();
        std::vector<std::int64_t> before;
        before.reserve(w.Rho.spans.size());
        for (const auto& r : w.Rho.spans)
            before.push_back(r.safety_factor_q16);
        (void)simulation::structure::step_rock_mechanics(w, nullptr, 6'000);
        (void)simulation::structure::step_rock_mechanics(fresh, nullptr, 6'000);
        for (std::size_t i = 0; i < w.Rho.spans.size(); ++i) {
            const auto& a = w.Rho.spans[i];
            const auto& b = fresh.Rho.spans[i];
            wrong += a.safety_factor_q16 != b.safety_factor_q16 || a.collapsed != b.collapsed ||
                     a.rockburst_triggered != b.rockburst_triggered || a.gsi != b.gsi;
            other += step > 0 && a.safety_factor_q16 != before[i];
        }
    }
    CHECK_MSG(wrong == 0u && other >= 100u, "5.25 " + std::to_string(wrong) +
                                                " roofs keep a strength that is no longer theirs, and " +
                                                std::to_string(other) + " changed");
}

// The gate against the plainest one: receipts that are given whole, and the same as lines that name their accounts
void accounts_come_out_the_same() {
    using Key = std::tuple<StableId, tx::ConservedQuantity, std::uint32_t>;
    constexpr std::array<std::pair<tx::ConservedQuantity, std::uint32_t>, 3> kStocks{
        {{tx::ConservedQuantity::WaterMilliliters, 0u},
         {tx::ConservedQuantity::GasMicromoles, 0u},
         {tx::ConservedQuantity::GasMicromoles, 4u}}};
    std::mt19937_64 draw(2027u);
    const auto owner = [&](std::uint64_t i) { return i == 0u ? StableId{} : StableId{0xACCull, i}; };
    std::map<Key, std::int64_t> plain;
    tx::ConservationGate whole, lines;
    std::set<StableId> ids;
    std::uint64_t ordinal = 0;
    std::size_t refused = 0, wrong = 0, told_wrong = 0;
    for (std::int64_t batch = 0; batch < 400; ++batch) {
        const auto book = std::make_shared<tx::FluxBook>();
        book->world_key = {1u, 2u, 3u, 4u};
        book->tick = batch * kEnvStepTicks20Hz;
        std::vector<tx::FluxReceipt> receipts;
        std::map<Key, std::int64_t> next = plain;
        bool fits = true;
        for (std::uint64_t n = 1u + draw() % 30u; n > 0u; --n) {
            const auto [quantity, subtype] = kStocks[draw() % kStocks.size()];
            const std::uint64_t from = draw() % 2u == 0u ? 0u : 1u + draw() % 8u, to = draw() % 9u;
            if (from == to) continue;
            tx::FluxReceipt r{};
            r.transaction_id = {0x7000ull, ++ordinal};
            r.from_owner = owner(from);
            r.to_owner = owner(to);
            r.interface_id = to == 0u ? r.from_owner : r.to_owner;
            r.tick = book->tick;
            r.quantity = quantity;
            r.subtype_id = subtype;
            r.amount = static_cast<std::int64_t>(draw() % (from == 0u ? 400u : 60u));
            receipts.push_back(r);
            const auto account = [&](StableId of) {
                // Any guess may be wrong, and the account is still the right one.
                return of.is_null() ? tx::kOutsideAccount
                                    : lines.account(of, quantity, subtype, static_cast<tx::FluxAccount>(draw() % 40u));
            };
            book->lines.push_back(
                tx::FluxLine{"ISLWE/TEST/LINE", ordinal, r.amount, account(r.from_owner), account(r.to_owner), 3u, 0u});
            if (from != 0u) {
                fits = fits && next[{r.from_owner, quantity, subtype}] >= r.amount;
                next[{r.from_owner, quantity, subtype}] -= r.amount;
            }
            if (to != 0u) next[{r.to_owner, quantity, subtype}] += r.amount;
        }
        if (receipts.empty()) continue;
        if (fits) plain = next;
        refused += !fits;
        wrong += whole.commit_batch(receipts, whole.revision()).has_value() != fits;
        wrong += lines.commit_book(book).has_value() != fits;
        wrong += whole.revision() != lines.revision();
        for (std::uint64_t i = 1; i < 9u; ++i) {
            for (const auto& [quantity, subtype] : kStocks) {
                const auto it = plain.find({owner(i), quantity, subtype});
                for (const auto* gate : {&whole, &lines})
                    wrong += gate->has_balance(owner(i), quantity, subtype) != (it != plain.end()) ||
                             gate->balance(owner(i), quantity, subtype) != (it != plain.end() ? it->second : 0);
            }
        }
        // What the lines tell when somebody asks
        auto told = lines.receipts_of(*book);
        for (std::size_t i = 0; i < told.size(); ++i) {
            told_wrong += !ids.insert(told[i].transaction_id).second;
            told[i].transaction_id = receipts[i].transaction_id;
        }
        told_wrong += told != receipts;
    }
    CHECK_MSG(wrong == 0u && refused >= 20u && refused <= 350u, "5.25 the gate differs " + std::to_string(wrong) +
                                                                    " times from a plain one, which refused " +
                                                                    std::to_string(refused) + " of 400 batches");
    CHECK_MSG(told_wrong == 0u, "5.25 " + std::to_string(told_wrong) + " lines tell another receipt than was booked");
}

// A volume tells the hash of what it holds now, not of what it held before.
void volumes_tell_their_hash() {
    std::mt19937_64 draw(9u);
    const geometry::SparseChunkVolume::ProceduralEvalFn ground = [](Vec3Mm p) { return p.y - 16'000; };
    geometry::SparseChunkVolume volume;
    std::size_t wrong = 0, same = 0;
    Blake3Hash last = volume.compute_compacted_hash();
    const auto look = [&](bool other) {
        const Blake3Hash now = volume.compute_compacted_hash();
        wrong += now != volume.clone()->compute_compacted_hash();
        same += other && now == last;
        last = now;
    };
    for (int i = 0; i < 12; ++i) {
        geometry::SdfEditDelta dig{};
        dig.local_center_mm = {static_cast<std::int64_t>(draw() % 32'000u),
                               15'000 + static_cast<std::int64_t>(draw() % 2'000u),
                               static_cast<std::int64_t>(draw() % 32'000u)};
        dig.radius_mm = 900;
        volume.apply_edit(dig, ground);
        look(true);
        if (i % 3 == 2) {
            volume.compact_delta_chain();
            look(true);
        }
    }
    volume.certify_bricks(ground);
    look(false);
    volume.clear();
    look(true);
    CHECK_MSG(wrong == 0u && same == 0u, "5.25 a volume tells " + std::to_string(wrong) +
                                             " hashes of what it held before, and the same " + std::to_string(same) +
                                             " times after a change");
}

} // namespace

// 5.25 What a step keeps, so that it does not go through the whole of a large world for each passage, roof and receipt
// of it, changes nothing that it does (§4.2).
void large_worlds() {
    passages_come_out_the_same();
    roofs_are_computed_again();
    accounts_come_out_the_same();
    volumes_tell_their_hash();
}

} // namespace islwe::tests
