#include "islwe/simulation/living_world.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/generation/constraint_coordinator.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

namespace islwe::simulation {

namespace {

// §11.2 Exact 12 Troglomorphic Species Catalog
inline const std::array<SpeciesDef, 12> kSpecies = {{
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

// §11.3 Exact 18 Reference Goods Catalog
inline const std::array<GoodDef, 18> kGoods = {{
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

// §11.3 Exact 12 Gram-Balanced Production Recipes (120 kHz durations)
inline const std::array<RecipeDef, 12> kRecipes = {{
    {0, "recipe.cultivate_rations", {{{0, 1}, {1, 2}, {0, 0}}}, 2, {{{2, 3}, {0, 0}}}, 1, 500, 0, 4'800'000},
    {1, "recipe.compost_substrate", {{{4, 2}, {0, 1}, {0, 0}}}, 2, {{{1, 4}, {0, 0}}}, 1, 0, 0, 2'400'000},
    {2, "recipe.smelt_iron", {{{6, 2}, {5, 1}, {0, 0}}}, 2, {{{8, 2}, {7, 6}}}, 2, 0, 1000, 3'600'000},
    {3, "recipe.smelt_iron_charcoal", {{{6, 2}, {3, 1}, {0, 0}}}, 2, {{{8, 1}, {7, 12}}}, 2, 1000, 1000, 4'200'000},
    {4, "recipe.refine_steel", {{{8, 1}, {5, 1}, {0, 0}}}, 2, {{{9, 1}, {7, 2}}}, 2, 0, 1000, 4'200'000},
    {5, "recipe.forge_tools", {{{8, 1}, {3, 1}, {0, 0}}}, 2, {{{11, 2}, {4, 2}}}, 2, 0, 0, 3'000'000},
    {6, "recipe.forge_pitons", {{{9, 1}, {0, 0}, {0, 0}}}, 1, {{{13, 4}, {0, 0}}}, 1, 0, 0, 2'160'000},
    {7, "recipe.braid_rope", {{{1, 3}, {0, 0}, {0, 0}}}, 1, {{{14, 1}, {4, 1}}}, 2, 0, 0, 1'920'000},
    {8, "recipe.press_lamp_oil", {{{2, 2}, {0, 0}, {0, 0}}}, 1, {{{10, 1}, {1, 1}}}, 2, 0, 0, 2'400'000},
    {9, "recipe.extract_sulfur", {{{6, 1}, {0, 0}, {0, 0}}}, 1, {{{15, 2}, {7, 4}}}, 2, 0, 0, 2'880'000},
    {10, "recipe.brew_medicine", {{{2, 1}, {15, 1}, {17, 1}}}, 3, {{{16, 4}, {7, 1}}}, 2, 0, 0, 3'840'000},
    {11, "recipe.salvage_broken_tool", {{{12, 1}, {0, 0}, {0, 0}}}, 1, {{{8, 1}, {4, 1}}}, 2, 0, 0, 1'440'000},
}};

inline std::int64_t sum_hold_goods_g(const world::HoldStockpile& h) noexcept {
    std::int64_t g = 0;
    for (std::size_t i = 0; i < 18; ++i)
        g += h.goods_units[i] * kGoods[i].unit_mass_g;
    return g;
}

inline std::vector<ChunkCoord3D> build_manhattan_chunk_route(ChunkCoord3D src, ChunkCoord3D dst) {
    std::vector<ChunkCoord3D> route;
    ChunkCoord3D cur = src;
    route.push_back(cur);
    int guard = 0;
    while (cur != dst && guard < 128) {
        ++guard;
        if (cur.x != dst.x)
            cur.x += (dst.x > cur.x) ? 1 : -1;
        else if (cur.z != dst.z)
            cur.z += (dst.z > cur.z) ? 1 : -1;
        else if (cur.y != dst.y)
            cur.y += (dst.y > cur.y) ? 1 : -1;
        route.push_back(cur);
    }
    return route;
}

inline StableId hold_vapor_sink_id() noexcept {
    return StableId{0x4843414Cull, 0x5641504Full}; // "HCAL" / "VAPO"
}

inline StableId eco_biomass_owner(ChunkCoord3D cc, std::uint32_t slot) noexcept {
    const std::uint64_t h = (static_cast<std::uint64_t>(cc.x) * 0x9E3779B97F4A7C15ull) ^
                            (static_cast<std::uint64_t>(cc.y) * 0xBF58476D1CE4E5B9ull) ^
                            (static_cast<std::uint64_t>(cc.z) * 0x94D049BB133111EBull);
    return StableId{0x45434F3000000000ull ^ static_cast<std::uint64_t>(slot), h | 1ull};
}

inline StableId chunk_lock_scope_id(ChunkCoord3D cc) noexcept {
    return StableId{static_cast<std::uint64_t>(cc.x) ^ (static_cast<std::uint64_t>(cc.y) * 0x9E3779B97F4A7C15ull),
                    static_cast<std::uint64_t>(cc.z) ^ 0x4C4F434Bull};
}

inline bool is_hard_locked(const world::World& w, std::string_view fact_key, StableId scope_id) noexcept {
    for (const auto& lk : w.H.locks) {
        if (lk.strength != world::LockStrength::Hard || lk.fact_key != fact_key || lk.canonical_value_json != "true") {
            continue;
        }
        if (lk.scope_id.is_null() || lk.scope_id == scope_id) return true;
    }
    return false;
}

inline void ensure_good_balance_seeded(world::World& w, StableId owner_id, std::uint8_t good_id,
                                       std::int64_t current_units) {
    if (owner_id.is_null() || good_id >= 18u) return;
    if (!w.flux_gate.has_balance(owner_id, tx::ConservedQuantity::GoodGrams, good_id)) {
        const std::int64_t grams = std::max<std::int64_t>(0LL, current_units) * kGoods[good_id].unit_mass_g;
        if (!w.flux_gate.set_balance(owner_id, tx::ConservedQuantity::GoodGrams, good_id, grams).has_value()) {
            return;
        }
    }
}

inline void ensure_zero_balance_seeded(world::World& w, StableId owner_id, tx::ConservedQuantity qty,
                                       std::uint32_t subtype_id, std::int64_t current_amount = 0LL) {
    if (owner_id.is_null()) return;
    if (!w.flux_gate.has_balance(owner_id, qty, subtype_id)) {
        if (!w.flux_gate.set_balance(owner_id, qty, subtype_id, std::max<std::int64_t>(0LL, current_amount))
                 .has_value()) {
            return;
        }
    }
}

inline StableId make_flux_tx(world::World& w, std::string_view tag, StableId scope_id) {
    std::array<std::uint8_t, 16> scope{};
    encode_stable_id_le(scope.data(), scope_id);
    return derive_stable_id_v3(w.Omega.world_key, tag, 11u, scope, w.next_flux_tx_ordinal++);
}

inline void commit_or_append_flux(world::World& w, std::vector<tx::FluxReceipt>& batch,
                                  std::vector<tx::FluxReceipt>* out_flux) {
    if (batch.empty()) return;
    if (out_flux != nullptr) {
        out_flux->insert(out_flux->end(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
        return;
    }
    if (w.flux_gate.commit_batch(batch, w.flux_gate.revision(), 0u).has_value()) {
        if (auto upgx = tx::serialize_upgx_batch(batch)) {
            w.last_upgx_batch = std::move(*upgx);
        }
    }
}

// Moves dripping water into a chamber and books it. The transaction id does not take a number from
// next_flux_tx_ordinal, because that is part of the world hash: recorded replays keep their hashes.
inline void drip_into_chamber(world::World& w, std::uint32_t dst_idx, StableId from_id, std::int64_t& from_mL,
                              std::int64_t drip_mL) {
    auto& dst = w.Hcal.chambers[dst_idx];
    const StableId dst_id = hydro_chamber_flux_owner(w, dst_idx);
    ensure_zero_balance_seeded(w, from_id, tx::ConservedQuantity::WaterMilliliters, 0u, from_mL);
    ensure_zero_balance_seeded(w, dst_id, tx::ConservedQuantity::WaterMilliliters, 0u, dst.water_mL);
    std::array<std::uint8_t, 32> scope{};
    encode_stable_id_le(scope.data(), dst_id);
    encode_i64_le(scope.data() + 16, w.Omega.now.ticks);
    encode_i64_le(scope.data() + 24, dst.water_mL); // Loading a save can repeat a drip in the same tick
    std::vector<tx::FluxReceipt> receipts{
        tx::FluxReceipt{derive_stable_id(w.Omega.world_key, "ISLWE/FLUX/DRIP", scope, 0u), dst_id, from_id, dst_id,
                        w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, drip_mL}};
    from_mL -= drip_mL;
    dst.water_mL += drip_mL;
    commit_or_append_flux(w, receipts, nullptr);
}

inline void credit_recipe_completion(world::World& w, std::size_t hold_index, const RecipeDef& r,
                                     std::vector<tx::FluxReceipt>* out_flux, StableId escrowed_job_id) {
    if (hold_index < w.Xi.holds.size()) {
        auto& h = w.Xi.holds[hold_index];
        std::vector<tx::FluxReceipt> receipts;
        const bool from_job = !escrowed_job_id.is_null();
        if (from_job) {
            for (std::uint8_t i = 0; i < r.input_count; ++i) {
                const auto gid = r.inputs[i].good_id;
                const std::int64_t g = r.inputs[i].count * kGoods[gid].unit_mass_g;
                ensure_zero_balance_seeded(w, escrowed_job_id, tx::ConservedQuantity::GoodGrams, gid, g);
                receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/RECIPE-IN", escrowed_job_id), h.hold_id,
                                                   escrowed_job_id, StableId{}, w.Omega.now.ticks,
                                                   tx::ConservedQuantity::GoodGrams, gid, g});
            }
        }
        for (std::uint8_t i = 0; i < r.output_count; ++i) {
            const auto gid = r.outputs[i].good_id;
            ensure_good_balance_seeded(w, h.hold_id, gid, h.goods_units[gid]);
            h.goods_units[gid] += r.outputs[i].count;
            const std::int64_t g = r.outputs[i].count * kGoods[gid].unit_mass_g;
            receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/RECIPE-OUT", h.hold_id), h.hold_id,
                                               StableId{}, h.hold_id, w.Omega.now.ticks,
                                               tx::ConservedQuantity::GoodGrams, gid, g});
        }
        // Route conserved H2O vapor (1 g == 1 mL) and CO2 exhaust (1 g CO2 = 22,727 umol) into crafting hold's chamber
        // (AP4-B7).
        if (r.hcal_h2o_sink_g > 0) {
            ensure_zero_balance_seeded(w, hold_vapor_sink_id(), tx::ConservedQuantity::WaterMilliliters, 0u,
                                       w.Hcal.conserved_vapor_sink_mL);
            w.Hcal.conserved_vapor_sink_mL += r.hcal_h2o_sink_g;
            receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/RECIPE-H2O", h.hold_id), h.hold_id,
                                               StableId{}, hold_vapor_sink_id(), w.Omega.now.ticks,
                                               tx::ConservedQuantity::WaterMilliliters, 0u, r.hcal_h2o_sink_g});
        }
        w.Hcal.conserved_co2_sink_g += r.hcal_co2_sink_g;
        if (!w.Hcal.chambers.empty() && r.hcal_co2_sink_g > 0) {
            std::size_t target_ch = (hold_index < w.Hcal.chambers.size()) ? hold_index : 0u;
            for (std::size_t ci = 0; ci < w.Hcal.chambers.size(); ++ci) {
                if (w.Hcal.chambers[ci].chunk == h.chunk) {
                    target_ch = ci;
                    break;
                }
            }
            const auto co2_idx = static_cast<std::size_t>(world::GasSpecies::CO2);
            const std::int64_t co2_umol = r.hcal_co2_sink_g * 22'727LL;
            const auto& target_ch_ref = w.Hcal.chambers[target_ch];
            const StableId ch_id = hydro_chamber_flux_owner(w, static_cast<std::uint32_t>(target_ch));
            const std::int64_t ch_co2_pre = std::max<std::int64_t>(0LL, target_ch_ref.gas_umol[0][co2_idx]) +
                                            std::max<std::int64_t>(0LL, target_ch_ref.gas_umol[1][co2_idx]) +
                                            std::max<std::int64_t>(0LL, target_ch_ref.gas_umol[2][co2_idx]);
            ensure_zero_balance_seeded(w, ch_id, tx::ConservedQuantity::GasMicromoles,
                                       static_cast<std::uint32_t>(co2_idx), ch_co2_pre);
            w.Hcal.chambers[target_ch].gas_umol[0][co2_idx] += co2_umol;
            receipts.push_back(tx::FluxReceipt{
                make_flux_tx(w, "ISLWE/FLUX/RECIPE-CO2", h.hold_id), h.hold_id, StableId{}, ch_id, w.Omega.now.ticks,
                tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(co2_idx), co2_umol});
        }
        ++w.Xi.total_crafted_recipes;
        commit_or_append_flux(w, receipts, out_flux);
    }
}

} // namespace

const std::array<SpeciesDef, 12>& species_catalog() noexcept {
    return kSpecies;
}
const std::array<GoodDef, 18>& goods_catalog() noexcept {
    return kGoods;
}
const std::array<RecipeDef, 12>& recipes_catalog() noexcept {
    return kRecipes;
}

bool verify_recipe_gram_balance(const RecipeDef& r, std::int64_t* inputs_g_out,
                                std::int64_t* outputs_plus_sinks_g_out) noexcept {
    std::int64_t in_g = 0;
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        in_g += r.inputs[i].count * kGoods[r.inputs[i].good_id].unit_mass_g;
    }
    std::int64_t out_g = r.hcal_h2o_sink_g + r.hcal_co2_sink_g;
    for (std::uint8_t i = 0; i < r.output_count; ++i) {
        out_g += r.outputs[i].count * kGoods[r.outputs[i].good_id].unit_mass_g;
    }
    if (inputs_g_out) *inputs_g_out = in_g;
    if (outputs_plus_sinks_g_out) *outputs_plus_sinks_g_out = out_g;
    return (in_g > 0) && (in_g == out_g);
}

bool execute_recipe(world::World& w, std::size_t hold_index, std::uint8_t recipe_id) {
    if (hold_index >= w.Xi.holds.size() || recipe_id >= kRecipes.size()) return false;
    const RecipeDef& r = kRecipes[recipe_id];
    auto& h = w.Xi.holds[hold_index];

    // Check inputs available
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        if (h.goods_units[r.inputs[i].good_id] < r.inputs[i].count) return false;
    }
    std::vector<tx::FluxReceipt> in_receipts;
    // Deduct inputs
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        const auto gid = r.inputs[i].good_id;
        ensure_good_balance_seeded(w, h.hold_id, gid, h.goods_units[gid]);
        h.goods_units[gid] -= r.inputs[i].count;
        const std::int64_t g = r.inputs[i].count * kGoods[gid].unit_mass_g;
        in_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/CRAFT-IN", h.hold_id), h.hold_id, h.hold_id,
                                              StableId{}, w.Omega.now.ticks, tx::ConservedQuantity::GoodGrams, gid, g});
    }
    commit_or_append_flux(w, in_receipts, nullptr);
    credit_recipe_completion(w, hold_index, r, nullptr, StableId{});
    return true;
}

bool queue_recipe_job(world::World& w, std::size_t hold_index, std::uint8_t recipe_id) {
    if (hold_index >= w.Xi.holds.size() || recipe_id >= kRecipes.size()) return false;
    const RecipeDef& r = kRecipes[recipe_id];
    auto& h = w.Xi.holds[hold_index];
    std::int64_t in_g = 0;
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        if (h.goods_units[r.inputs[i].good_id] < r.inputs[i].count) return false;
        in_g += r.inputs[i].count * kGoods[r.inputs[i].good_id].unit_mass_g;
    }
    std::array<std::uint8_t, 16> scope{};
    encode_stable_id_le(scope.data(), h.hold_id);
    world::ActiveRecipeJob job{};
    job.job_id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/RECIPE-JOB", 12u, scope,
                                     static_cast<std::uint64_t>(w.Xi.total_crafted_recipes) +
                                         static_cast<std::uint64_t>(w.Xi.active_jobs.size()) + 1ull,
                                     &w.id_registry);
    std::vector<tx::FluxReceipt> receipts;
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        const auto gid = r.inputs[i].good_id;
        ensure_good_balance_seeded(w, h.hold_id, gid, h.goods_units[gid]);
        ensure_zero_balance_seeded(w, job.job_id, tx::ConservedQuantity::GoodGrams, gid, 0LL);
        h.goods_units[gid] -= r.inputs[i].count;
        const std::int64_t g = r.inputs[i].count * kGoods[gid].unit_mass_g;
        receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/JOB-ESCROW", job.job_id), h.hold_id, h.hold_id,
                                           job.job_id, w.Omega.now.ticks, tx::ConservedQuantity::GoodGrams, gid, g});
    }
    commit_or_append_flux(w, receipts, nullptr);
    job.hold_index = hold_index;
    job.recipe_id = recipe_id;
    job.remaining_ticks = r.duration_ticks;
    job.committed_input_mass_g = in_g;
    w.Xi.active_jobs.push_back(job);
    return true;
}

bool dispatch_trade_caravan(world::World& w, std::size_t from_hold_idx, std::size_t to_hold_idx, std::uint8_t good_id,
                            std::int64_t units, std::vector<tx::FluxReceipt>* out_flux) {
    if (from_hold_idx >= w.Xi.holds.size() || to_hold_idx >= w.Xi.holds.size() || from_hold_idx == to_hold_idx ||
        good_id >= 18u || units <= 0) {
        return false;
    }
    auto& src = w.Xi.holds[from_hold_idx];
    const auto& dst = w.Xi.holds[to_hold_idx];
    if (src.goods_units[good_id] < units) return false;

    std::array<std::uint8_t, 16> scope{};
    encode_stable_id_le(scope.data(), src.hold_id);
    const ObjectId cid =
        derive_stable_id_v3(w.Omega.world_key, "ISLWE/CARAVAN", 13u, scope, w.next_flux_tx_ordinal++, &w.id_registry);
    ensure_good_balance_seeded(w, src.hold_id, good_id, src.goods_units[good_id]);
    ensure_zero_balance_seeded(w, cid, tx::ConservedQuantity::GoodGrams, good_id, 0LL);
    src.goods_units[good_id] -= units;
    const std::int64_t cargo_g = units * kGoods[good_id].unit_mass_g;
    std::vector<tx::FluxReceipt> receipts = {tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/CARAVAN-LOAD", cid),
                                                             src.hold_id, src.hold_id, cid, w.Omega.now.ticks,
                                                             tx::ConservedQuantity::GoodGrams, good_id, cargo_g}};
    commit_or_append_flux(w, receipts, out_flux);

    auto route = build_manhattan_chunk_route(src.chunk, dst.chunk);
    const std::int64_t hops = std::max<std::int64_t>(1LL, static_cast<std::int64_t>(route.size()) - 1LL);

    world::ActiveCaravan cv{};
    cv.caravan_id = cid;
    cv.from_hold = src.hold_id;
    cv.to_hold = dst.hold_id;
    cv.good_id = good_id;
    cv.units = units;
    cv.remaining_ticks = hops * kWorldTicksPerSecond;
    cv.current_chunk = src.chunk;
    cv.route = std::move(route);
    cv.route_index = 0u;
    cv.returning = false;
    w.Xi.caravans.push_back(std::move(cv));

    world::EntityRecord ce{};
    ce.id = cid;
    ce.kind = world::EntityKind::Caravan;
    ce.tag = "trade_caravan";
    ce.pos = QuantizedWorldPoint{src.chunk.x * kChunkExtentMm + 16'384, src.chunk.y * kChunkExtentMm + 12'000,
                                 src.chunk.z * kChunkExtentMm + 16'384};
    ce.safety_lamp_intact = true;
    if (!w.E.spawn(std::move(ce)).has_value()) {
        return false;
    }
    return true;
}

std::int64_t total_economy_mass_g(const world::World& w) noexcept {
    std::int64_t m = w.Hcal.conserved_vapor_sink_mL + w.Hcal.conserved_co2_sink_g;
    for (const auto& h : w.Xi.holds)
        m += sum_hold_goods_g(h);
    for (const auto& cv : w.Xi.caravans) {
        if (cv.good_id < 18u) m += cv.units * kGoods[cv.good_id].unit_mass_g;
    }
    for (const auto& jb : w.Xi.active_jobs)
        m += jb.committed_input_mass_g;
    for (const auto& e : w.E.entities) {
        for (std::size_t g = 0; g < 18u; ++g) {
            m += e.inventory_units[g] * kGoods[g].unit_mass_g;
        }
    }
    return m;
}

void emit_rumor(world::World& w, StableId origin_agent, StableId origin_faction, StableId target_faction,
                ChunkCoord3D origin_chunk, ChunkCoord3D target_chunk, std::string claim) {
    const std::int64_t dist = std::llabs(target_chunk.x - origin_chunk.x) +
                              std::llabs(target_chunk.y - origin_chunk.y) + std::llabs(target_chunk.z - origin_chunk.z);
    world::RumorPacket pkt{};
    pkt.origin_agent = origin_agent;
    pkt.origin_faction = origin_faction;
    pkt.target_faction = target_faction;
    pkt.claim = std::move(claim);
    pkt.chunk = origin_chunk;
    pkt.target_chunk = target_chunk;
    pkt.hops = 0;
    pkt.transit_ticks_remaining = std::max<std::int64_t>(1LL, dist) * 60'000LL; // Finite physical travel time (500 ms)
    pkt.confidence_q16 = 65536;
    pkt.emitted_at = w.Omega.now;
    w.Kappa.in_flight_rumors.push_back(std::move(pkt));
}

void step_epistemic_rumors(world::World& w, std::int64_t dt_ticks) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Kappa.in_flight_rumors.empty()) return;
    for (auto it = w.Kappa.in_flight_rumors.begin(); it != w.Kappa.in_flight_rumors.end();) {
        it->transit_ticks_remaining -= dt_ticks;
        if (it->transit_ticks_remaining <= 0) {
            const std::int32_t next_hops = it->hops + 1;
            const std::int32_t next_conf = std::max<std::int32_t>(16384, it->confidence_q16 - 8192 * next_hops);
            const bool distorted = (next_hops >= 2);
            const world::BeliefRecord br{it->origin_agent, it->chunk, it->claim, next_conf, w.Omega.now, distorted};
            if (!it->target_faction.is_null()) {
                auto& fk = w.Kappa.faction_knowledge[it->target_faction];
                fk.agent_id = it->target_faction;
                fk.beliefs.push_back(br);
                if (std::find(fk.visited_chunks.begin(), fk.visited_chunks.end(), it->chunk) ==
                    fk.visited_chunks.end()) {
                    fk.visited_chunks.push_back(it->chunk);
                }
                for (const auto& ent : w.E.entities) {
                    if (ent.kind == world::EntityKind::Npc && ent.faction_id == it->target_faction) {
                        auto& ak = w.Kappa.agent_knowledge[ent.id];
                        ak.agent_id = ent.id;
                        ak.beliefs.push_back(br);
                    }
                }
            }
            it = w.Kappa.in_flight_rumors.erase(it);
        } else {
            ++it;
        }
    }
}

bool schedule_hold_expedition(world::World& w, std::size_t hold_index, std::vector<ChunkCoord3D> route,
                              std::int64_t duration_ticks) {
    if (hold_index >= w.Xi.holds.size() || route.empty() || duration_ticks <= 0) return false;
    const auto& hold = w.Xi.holds[hold_index];
    std::array<std::uint8_t, 16> scope{};
    encode_stable_id_le(scope.data(), hold.hold_id);
    world::ExpeditionCharter ex{};
    ex.charter_id = derive_stable_id(w.Omega.world_key, "ISLWE/EXPEDITION", scope,
                                     static_cast<std::uint32_t>(w.Sigma.expeditions.size() + 1u));
    ex.hold_id = hold.hold_id;
    ex.filed_route = std::move(route);
    ex.departed_at = w.Omega.now;
    ex.expected_return = WorldTime{w.Omega.now.ticks + duration_ticks};
    ex.grace_ticks = std::max<std::int64_t>(600'000LL, duration_ticks / 4LL);
    for (const auto& ent : w.E.entities) {
        if (ent.kind == world::EntityKind::Npc) {
            bool matches_faction = false;
            for (const auto& f : w.Sigma.factions) {
                if (f.id == ent.faction_id && f.home_hold == hold.hold_id) {
                    matches_faction = true;
                    break;
                }
            }
            if (matches_faction) {
                ex.members.push_back(ent.id);
                break;
            }
        }
    }
    w.Sigma.expeditions.push_back(std::move(ex));
    return true;
}

void sync_world_flux_gate(world::World& w) {
    for (std::uint32_t ci = 0u; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
        const auto& ch = w.Hcal.chambers[ci];
        const StableId ch_oid = hydro_chamber_flux_owner(w, ci);
        if (!ch_oid.is_null() && !w.flux_gate.has_balance(ch_oid, tx::ConservedQuantity::WaterMilliliters, 0u)) {
            if (!w.flux_gate
                     .set_balance(ch_oid, tx::ConservedQuantity::WaterMilliliters, 0u,
                                  std::max<std::int64_t>(0LL, ch.water_mL))
                     .has_value()) {
                continue;
            }
        }
        if (!ch_oid.is_null() && ch.dissolved_mass_mg > 0LL) {
            ensure_zero_balance_seeded(w, ch_oid, tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd,
                                       ch.dissolved_mass_mg);
        }
        if (!ch_oid.is_null() && ch.ice_mass_mg > 0LL) {
            ensure_zero_balance_seeded(w, ch_oid, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce,
                                       ch.ice_mass_mg);
        }
        if (!ch_oid.is_null()) {
            const auto co2_idx = static_cast<std::size_t>(world::GasSpecies::CO2);
            if (!w.flux_gate.has_balance(ch_oid, tx::ConservedQuantity::GasMicromoles,
                                         static_cast<std::uint32_t>(co2_idx))) {
                const std::int64_t ch_co2_tot = std::max<std::int64_t>(0LL, ch.gas_umol[0][co2_idx]) +
                                                std::max<std::int64_t>(0LL, ch.gas_umol[1][co2_idx]) +
                                                std::max<std::int64_t>(0LL, ch.gas_umol[2][co2_idx]);
                if (!w.flux_gate
                         .set_balance(ch_oid, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(co2_idx),
                                      ch_co2_tot)
                         .has_value()) {
                    continue;
                }
            }
        }
    }
    for (const auto& [cc, sg] : w.Hcal.surge_grids) {
        std::int64_t sg_mL = 0LL;
        for (std::int64_t cell_mL : sg.water_mL)
            sg_mL += std::max<std::int64_t>(0LL, cell_mL);
        ensure_zero_balance_seeded(w, surge_grid_flux_owner(cc), tx::ConservedQuantity::WaterMilliliters, 0u, sg_mL);
    }
    for (const auto& [cc, reg] : w.Lambda.regions) {
        for (std::uint32_t s = 0u; s < 12u; ++s) {
            ensure_zero_balance_seeded(w, eco_biomass_owner(cc, s), tx::ConservedQuantity::BiomassMg, 0u,
                                       reg.biomass_mg[s]);
        }
        ensure_zero_balance_seeded(w, eco_biomass_owner(cc, 12u), tx::ConservedQuantity::BiomassMg, 0u,
                                   reg.detritus_respiration_sink_mg);
    }
    for (const auto& h : w.Xi.holds) {
        for (std::uint8_t g = 0u; g < 18u; ++g) {
            ensure_good_balance_seeded(w, h.hold_id, g, h.goods_units[g]);
        }
    }
}

void compact_closed_history_stubs(world::World& w, std::size_t keep_recent_events) {
    if (w.Theta.events.size() <= keep_recent_events) return;
    const std::size_t end_idx = w.Theta.events.size() - keep_recent_events;
    std::uint64_t already_covered_seq = 0u;
    for (const auto& s : w.Theta.event_stubs) {
        already_covered_seq = std::max(already_covered_seq, s.original_event_seq);
    }
    const auto& last_covered = w.Theta.events[end_idx - 1u];
    if (last_covered.sequence <= already_covered_seq) return;

    std::vector<std::uint8_t> digest_buf;
    std::vector<std::uint64_t> parent_seqs;
    for (std::size_t i = 0u; i < end_idx; ++i) {
        const auto& ev = w.Theta.events[i];
        if (ev.sequence <= already_covered_seq) continue;
        append_u64_le(digest_buf, ev.sequence);
        append_i64_le(digest_buf, ev.timestamp.ticks);
        digest_buf.push_back(static_cast<std::uint8_t>(ev.type));
        if (parent_seqs.size() < 4u) parent_seqs.push_back(ev.sequence);
    }
    world::EventStub stub{};
    stub.world_id = w.Omega.world_id;
    stub.branch_id = w.Omega.branch_id;
    stub.original_event_seq = last_covered.sequence;
    stub.event_type = static_cast<std::uint16_t>(last_covered.type);
    stub.reserved = 0u;
    stub.semantic_tick_v3 = last_covered.timestamp.ticks;
    stub.scope_id = !last_covered.actor_id.is_null() ? last_covered.actor_id : w.Omega.world_id;
    std::array<std::uint8_t, 16> s_scope{};
    encode_u64_le(s_scope.data(), last_covered.sequence);
    stub.summary_anchor_id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/THETA/STUB", 14u, s_scope,
                                                 static_cast<std::uint64_t>(w.Theta.event_stubs.size()));
    stub.compacted_range_blake3 = blake3_hash(digest_buf);
    stub.parent_event_seqs = std::move(parent_seqs);
    for (const auto& art : w.Theta.artifacts) {
        if (!art.artifact_id.is_null()) stub.live_object_ids.push_back(art.artifact_id);
    }
    w.Theta.event_stubs.push_back(std::move(stub));
}

void refresh_fidelity_channel(world::World& w) {
    const auto hbudget = hardware_tier_budget(w.Omega.rules.presentation.hardware_tier);
    w.L.active_geometry_budget = static_cast<std::uint32_t>(hbudget.vram_soft_cap_mib);
    w.L.active_sim_budget = static_cast<std::uint32_t>(std::max<std::size_t>(1u, w.E.soa.size()));
    w.L.chunks.clear();
    for (const auto& [rc, rrec] : w.Rcal.regions) {
        const std::uint8_t lod =
            (rrec.tier == world::RealizationTier::R4) ? 0u : ((rrec.tier == world::RealizationTier::R3) ? 1u : 2u);
        const std::uint32_t prio = 100u + static_cast<std::uint32_t>(rrec.tier) * 100u;
        w.L.chunks[rc] = world::ChunkFidelityBudget{rc, lod, rrec.tier, prio};
    }
}

void run_world_genesis(world::World& w, std::uint32_t history_years) {
    ScopedDeterministicFp fp_guard;
    const std::uint32_t years = std::clamp<std::uint32_t>(history_years, 100u, 500u);
    w.Omega.genesis_age = GeologicAgeYears{static_cast<std::int64_t>(years)};
    const std::span<const std::uint8_t, 16> seed_scope(w.Omega.master_seed.data(), 16u);
    auto st = derive_philox_stream(w.Omega.world_key, "ISLWE/GENESIS/HISTORY", w.Omega.master_seed, 0u);

    generation::geology::GeologyContext gctx{};
    gctx.world_key = w.Omega.world_key;
    gctx.geothermal_bias_mK_per_m = w.Omega.rules.identity.geothermal_bias_mK_per_m;
    gctx.karst_solubility_scale_u16 = w.Omega.rules.identity.karst_solubility_scale_u16;
    gctx.ore_richness_u16 = w.Omega.rules.identity.ore_richness_u16;

    // 1. Causally site 3 cultural holds from geology/hydrology + Philox stream (AP1-C1, AP4-C1, AP4-A9)
    // Hold 0 anchors player origin (0,0,0); Holds 1 & 2 are selected causally from surrounding ore/water/rock sites.
    const auto& cprofiles = world::reference_cultures();
    std::array<ChunkCoord3D, 3> hold_chunks = {{{0, 0, 0}, {1, 0, 0}, {0, 0, -1}}};
    {
        std::vector<ChunkCoord3D> candidates;
        for (std::int64_t cz = -2; cz <= 2; ++cz) {
            for (std::int64_t cx = -2; cx <= 2; ++cx) {
                if (cx == 0 && cz == 0) continue;
                candidates.push_back(ChunkCoord3D{cx, 0, cz});
            }
        }
        auto pick_best_site = [&](bool prefer_ore, ChunkCoord3D forbid) -> ChunkCoord3D {
            ChunkCoord3D best = prefer_ore ? ChunkCoord3D{1, 0, 0} : ChunkCoord3D{0, 0, -1};
            std::int64_t best_score = -1'000'000LL;
            for (const auto& cc : candidates) {
                if (cc == forbid) continue;
                auto wp = chunk_to_world_center(MacroCoord{}, cc);
                const WorldPosition wp_val = wp ? *wp : WorldPosition{};
                const auto geo = generation::geology::sample_geology(gctx, wp_val);
                const auto cave = generation::speleogenesis::sample_cave(gctx, wp_val, geo);
                const auto hyd = generation::hydrology::sample_hydrology(gctx, wp_val, geo, cave);
                const auto wb = philox4x32_10(st.counter, st.key);
                increment_philox_counter(st.counter);
                std::int64_t score =
                    static_cast<std::int64_t>(geo.effective_gsi) * 10LL + static_cast<std::int64_t>(wb[0] % 350u);
                if (prefer_ore && geo.ore.present) score += 600LL;
                if (!prefer_ore && (hyd.has_river_channel || hyd.has_standing_water)) score += 600LL;
                if (score > best_score) {
                    best_score = score;
                    best = cc;
                }
            }
            return best;
        };
        hold_chunks[1] = pick_best_site(true, ChunkCoord3D{0, 0, 0});
        hold_chunks[2] = pick_best_site(false, hold_chunks[1]);
    }

    std::array<generation::constructed::CityPlanV3, 3> hold_city_plans{};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& cprof = cprofiles[i];
        const ChunkCoord3D hc = hold_chunks[i];
        const auto wp = chunk_to_world_center(MacroCoord{}, hc);
        const WorldPosition wp_val = wp ? *wp : WorldPosition{};
        const auto geo = generation::geology::sample_geology(gctx, wp_val);
        const auto cave = generation::speleogenesis::sample_cave(gctx, wp_val, geo);
        const auto hyd = generation::hydrology::sample_hydrology(gctx, wp_val, geo, cave);
        const std::int64_t ox_mm = hc.x * kChunkExtentMm;
        const std::int64_t oy_mm = hc.y * kChunkExtentMm;
        const std::int64_t oz_mm = hc.z * kChunkExtentMm;
        const bool hold_has_river = hyd.has_river_channel || (i == 0);
        const std::int32_t hold_river_w = hyd.has_river_channel ? hyd.river_width_mm : 3'200;
        generation::constructed::SettlementGrowthContext sctx{};
        sctx.district_envelope_mm = AabbMm{Vec3Mm{ox_mm + 2'800LL, oy_mm + 8'600LL, oz_mm + 2'800LL},
                                           Vec3Mm{ox_mm + 29'968LL, oy_mm + 19'800LL, oz_mm + 29'968LL}};
        sctx.walk_nodes_mm.push_back(Vec3Mm{ox_mm + 16'384LL, oy_mm + 8'600LL, oz_mm + 16'384LL});
        if (hold_has_river) {
            sctx.river_arcs_mm.push_back(Vec3Mm{ox_mm + 8'000LL, oy_mm + 8'600LL, oz_mm + 16'384LL});
            sctx.river_arcs_mm.push_back(Vec3Mm{ox_mm + 16'384LL, oy_mm + 8'600LL, oz_mm + 16'384LL});
            sctx.river_arcs_mm.push_back(Vec3Mm{ox_mm + 24'768LL, oy_mm + 8'600LL, oz_mm + 16'384LL});
        }
        sctx.enable_terracing = true;
        const auto plan = generation::constructed::grow_settlement_epochs(
            w.Omega.world_key, w.Omega.world_id, hc, Vec3Mm{ox_mm, oy_mm, oz_mm}, cprof.id, w.A, 8u, hold_has_river,
            hold_river_w, Vec3Mm{65536, 0, 0}, &sctx);
        hold_city_plans[i] = plan;

        {
            using namespace generation::constructed;
            GrammarSiteContext gsite{};
            gsite.world_key = w.Omega.world_key;
            gsite.world_id = w.Omega.world_id;
            gsite.chunk = hc;
            gsite.origin_mm = Vec3Mm{hc.x * kChunkExtentMm + 16'384LL, hc.y * kChunkExtentMm + 22'000LL,
                                     hc.z * kChunkExtentMm + 16'384LL};
            gsite.culture = cprof.id;
            gsite.depth_regime = geo.regime;
            gsite.rock_id = static_cast<std::uint8_t>(std::clamp<std::int32_t>(geo.rock_id, 1, 12));
            gsite.rock_gsi = std::max<std::int32_t>(56, geo.effective_gsi);
            gsite.slope_q16 = 12'000;
            gsite.water_state = (hyd.has_river_channel || i == 2u) ? 0x02u : 0x01u;
            gsite.has_ventilation = true;
            gsite.tech_tier = 3u;
            gsite.epoch = static_cast<std::uint64_t>(i + 1u);
            const CulturalProgramKind prog =
                (i == 1u) ? CulturalProgramKind::MiningColony
                          : ((i == 2u) ? CulturalProgramKind::AqueductLock : CulturalProgramKind::SubterraneanHold);
            auto gr = expand_attributed_grammar(gsite, prog, builtin_motif_catalog(), w.H, w.A,
                                                static_cast<std::uint64_t>(w.Omega.now.ticks),
                                                static_cast<std::uint64_t>(w.Omega.now.ticks), SolveBudget{});
            if (gr.has_value()) {
                (void)commit_constraint_proposals(gr->constraint_report, w, false);
                if (!gr->nodes.empty()) {
                    const auto& catalog = builtin_motif_catalog();
                    const MotifDefinition* root_def = &catalog[0];
                    for (const auto& def : catalog) {
                        if (def.id == gr->nodes[0].motif.motif_id) {
                            root_def = &def;
                            break;
                        }
                    }
                    const HistoricalMotifEvent hev =
                        (i == 1u) ? HistoricalMotifEvent::Abandonment
                                  : ((i == 2u) ? HistoricalMotifEvent::Flood : HistoricalMotifEvent::SettlementGrowth);
                    (void)apply_historical_motif_event(gr->nodes[0].motif, *root_def, hev,
                                                       static_cast<std::uint64_t>(i + 2u), &w, hc);
                }
            }
        }

        world::FactionRecord f{};
        f.id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/FACTION", 3u, seed_scope, static_cast<std::uint64_t>(i),
                                   &w.id_registry);
        f.name = plan.name + " " + std::string(cprof.guild_suffix);
        f.culture = cprof.id;
        f.home_hold = plan.hold_id;
        f.relation_to_player = static_cast<std::int32_t>(
                                   math::sigmoid_u16(static_cast<std::int64_t>(geo.effective_gsi - 50) * 1024LL) >> 8) -
                               128;
        w.Sigma.factions.push_back(f);

        const auto sw = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);

        world::HoldStockpile hs{};
        hs.hold_id = plan.hold_id;
        hs.chunk = hc;
        hs.name = plan.name;
        hs.credits = 4'200 + static_cast<std::int64_t>(sw[0] % 1'800u);
        hs.goods_units = {20, 20, 15, 12, 10, 15, 16, 4, 8, 4, 10, 6, 4, 10, 8, 8, 6, 4};
        // Culture specialization surplus drives causal trade caravans (AP4-A9, AP4-C3)
        hs.goods_units[cprof.primary_trade_good] += 8 + static_cast<std::int64_t>(sw[1] % 7u);
        hs.goods_units[cprof.secondary_trade_good] += 4 + static_cast<std::int64_t>(sw[2] % 5u);
        w.Xi.holds.push_back(hs);

        auto ch = generation::hydrology::make_hydro_chamber(w.Omega.world_key, hc, 8'000LL, 20'000LL, 6'000LL, 16'384LL,
                                                            (i == 2), geo);
        w.Hcal.chambers.push_back(ch);

        const auto& ru = generation::geology::rock_unit_by_id(geo.rock_id);
        world::StructuralSpan sp{};
        sp.id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/SPAN", 4u, seed_scope, static_cast<std::uint64_t>(i),
                                    &w.id_registry);
        sp.chunk = hc;
        sp.center_mm =
            Vec3Mm{hc.x * kChunkExtentMm + 16'384, hc.y * kChunkExtentMm + 18'000, hc.z * kChunkExtentMm + 16'384};
        sp.rock_unit_id = geo.rock_id;
        sp.gsi = geo.effective_gsi;
        sp.sigma_ci_mpa = ru.sigma_ci_mpa;
        sp.density_kg_m3 = ru.density_kg_m3;
        sp.span_mm = 6'400;
        sp.arch_thickness_mm = std::clamp<std::int32_t>(
            std::min<std::int32_t>(2'400 + (geo.stratum_thickness_mm - 24'000) / 20, geo.stratum_thickness_mm), 600,
            3'200);
        sp.shoring_support_mm = 800;
        sp.depth_m = 160 + static_cast<std::int32_t>(i) * 80;
        sp.principal_stress_s1_q16 = geo.province.stress.sigma_1_q16;
        sp.principal_stress_s2_q16 = geo.province.stress.sigma_2_q16;
        sp.principal_stress_s3_q16 = geo.province.stress.sigma_3_q16;
        sp.principal_stress_azimuth_q16 = geo.province.stress.azimuth_q16;
        sp.span_azimuth_q16 =
            static_cast<std::int32_t>((static_cast<std::int64_t>(geo.province.fabric_axis) * math::kPiQ16) / 3LL);
        sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
        w.Rho.spans.push_back(sp);

        // Sunlight-free troglomorphic RegionEcology scaled by local geochemistry (ZERO solar)
        world::RegionEcology eco{};
        eco.region_chunk = hc;
        eco.e_sulfide_iron = geo.ore.present ? 240'000 : 160'000;
        eco.e_serpentinization_h2 = 45'000 + static_cast<std::int64_t>(sw[3] % 20'000u);
        eco.e_radiolysis = 22'000;
        eco.e_detritus = hyd.has_river_channel ? 120'000 : 85'000;
        eco.biomass_mg = {450'000, 0, 380'000, 0, 54'000, 48'000, 0, 0, 18'000, 21'000, 28'000, 0};
        w.Lambda.regions[hc] = eco;

        auto& fk = w.Kappa.faction_knowledge[f.id];
        fk.agent_id = f.id;
        fk.visited_chunks.push_back(hc);
    }

    // Add deep karst sump chamber at (0,-1,0) so all 4 HydraulicEdgeModelId conduit models are instantiated (AP4-D2)
    {
        const ChunkCoord3D sump_c{0, -1, 0};
        auto wp_s = chunk_to_world_center(MacroCoord{}, sump_c);
        const auto geo_s = generation::geology::sample_geology(gctx, wp_s ? *wp_s : WorldPosition{});
        auto ch_s = generation::hydrology::make_hydro_chamber(w.Omega.world_key, sump_c, -24'000LL, -12'000LL, 6'500LL,
                                                              42'000LL, true, geo_s);
        w.Hcal.chambers.push_back(ch_s);
    }

    // Instantiate all 5 canonical hydraulic conduit models (§8.1, AP4-D2):
    // 0: FreeSurfaceWeir (0 <-> 1), 1: SluiceGate (1 <-> 2), 2: SubmergedOrifice (0 <-> 3), 3: PressurizedPipe (2 <->
    // 3), 4: DarcySeepage (1 <-> 3)
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 11'000, 160, 65535, 120, 0, 0});
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{1, 2, world::HydraulicEdgeModelId::SluiceGate, 10'500, 140, 32768, 90, 0, 0});
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{0, 3, world::HydraulicEdgeModelId::SubmergedOrifice, -14'000, 110, 65535, 40, 0, 0});
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{2, 3, world::HydraulicEdgeModelId::PressurizedPipe, -18'000, 95, 65535, 25, 0, 0});
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{1, 3, world::HydraulicEdgeModelId::DarcySeepage, -16'000, 35, 65535, 0, 0, 0});

    // 2. Seed initial entities: Player + 3 cultural NPCs
    {
        world::EntityRecord player{};
        player.id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/ENTITY/PLAYER", 5u, seed_scope, 0ull, &w.id_registry);
        player.kind = world::EntityKind::Player;
        player.tag = "player";
        player.pos = QuantizedWorldPoint{16'384, 12'000, 16'384};
        player.credits = 250;
        player.inventory_units[10] = 2;
        player.inventory_units[13] = 4;
        player.inventory_units[14] = 2;
        if (!w.E.spawn(std::move(player)).has_value()) {
            return;
        }
    }
    for (std::uint32_t i = 0; i < 3; ++i) {
        world::EntityRecord npc{};
        npc.id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/ENTITY/NPC", 6u, seed_scope,
                                     static_cast<std::uint64_t>(i), &w.id_registry);
        npc.kind = world::EntityKind::Npc;
        npc.tag = (i == 0) ? "surveyor" : ((i == 1) ? "miner_captain" : "archivist");
        npc.pos =
            QuantizedWorldPoint{hold_chunks[i].x * kChunkExtentMm + 16'384, hold_chunks[i].y * kChunkExtentMm + 12'000,
                                hold_chunks[i].z * kChunkExtentMm + 16'384};
        npc.faction_id = w.Sigma.factions[i].id;
        npc.credits = 400;
        if (!w.E.spawn(std::move(npc)).has_value()) {
            return;
        }
    }

    // 3. Causal Epochal Simulation proportional to history_years (100..500 yr) using Philox + geology (AP1-C1, AP4-C1)
    const std::int64_t ticks_per_year = 31'536'000'000LL;
    const std::uint32_t num_epochs = std::clamp<std::uint32_t>(years / 15u, 8u, 36u);
    const std::int64_t epoch_step =
        (static_cast<std::int64_t>(years) * ticks_per_year) / static_cast<std::int64_t>(num_epochs + 6u);
    std::int64_t hist_tick = -static_cast<std::int64_t>(years) * ticks_per_year;

    const StableId f0 = w.Sigma.factions[0].id;
    const StableId f1 = w.Sigma.factions[1].id;
    const StableId f2 = w.Sigma.factions[2].id;
    const ObjectId npc0 = w.E.entities[1].id;
    const ObjectId npc1 = w.E.entities[2].id;
    const ObjectId npc2 = w.E.entities[3].id;

    auto chunk_center_mm = [](ChunkCoord3D cc, std::int64_t ly_mm = 12'000LL) noexcept -> Vec3Mm {
        return Vec3Mm{cc.x * kChunkExtentMm + 16'384LL, cc.y * kChunkExtentMm + ly_mm,
                      cc.z * kChunkExtentMm + 16'384LL};
    };

    auto carve_stele_for_event = [&](std::uint64_t seq, ChunkCoord3D cc, std::string text) {
        std::array<std::uint8_t, 16> sb{};
        encode_u64_le(sb.data(), seq);
        encode_u64_le(sb.data() + 8, static_cast<std::uint64_t>(cc.x ^ cc.z));
        world::CarvedStele stele{};
        stele.id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/STELE", 7u, sb,
                                       static_cast<std::uint64_t>(w.Dcal.stelae.size()), &w.id_registry);
        stele.chunk = cc;
        stele.local_mm = Vec3Mm{12'000LL + static_cast<std::int64_t>((w.Dcal.stelae.size() % 4u) * 2'200LL), 10'600LL,
                                12'000LL + static_cast<std::int64_t>((w.Dcal.stelae.size() / 4u) * 2'200LL)};
        stele.event_seq = seq;
        stele.inscription = std::move(text);
        w.Dcal.stelae.push_back(std::move(stele));
    };

    // Founding phase (causal sequence: Expedition -> Ore Strike -> Mine -> Settlement -> Forged Artifact -> Custody
    // Transfer)
    std::array<bool, 12> seen_type{};
    auto record_ev = [&](world::WorldEventType tp, StableId actor, StableId target, ChunkCoord3D cc, Vec3Mm pos,
                         std::string summary) -> std::uint64_t {
        hist_tick += epoch_step;
        if (static_cast<std::size_t>(tp) < seen_type.size()) seen_type[static_cast<std::size_t>(tp)] = true;
        return w.Theta.append_event(WorldTime{hist_tick}, tp, actor, target, cc, pos, std::move(summary));
    };

    (void)record_ev(world::WorldEventType::ExpeditionFounded, f0, StableId{}, hold_chunks[0],
                    chunk_center_mm(hold_chunks[0]),
                    "Survey shaft sunk by " + w.Sigma.factions[0].name + " at " + w.Xi.holds[0].name);
    (void)record_ev(world::WorldEventType::OreVeinDiscovered, f1, StableId{}, hold_chunks[1],
                    chunk_center_mm(hold_chunks[1], 10'000LL),
                    "Ore seam struck by " + w.Sigma.factions[1].name + " at " + w.Xi.holds[1].name);
    (void)record_ev(world::WorldEventType::MineExcavated, f1, StableId{}, hold_chunks[1],
                    chunk_center_mm(hold_chunks[1], 8'000LL),
                    "Timbered drifts and counterweight hoist driven at " + w.Xi.holds[1].name);
    (void)record_ev(world::WorldEventType::SettlementFounded, f2, StableId{}, hold_chunks[2],
                    chunk_center_mm(hold_chunks[2]),
                    w.Sigma.factions[2].name + " chartered permanent cistern hold at " + w.Xi.holds[2].name);
    {
        const std::int64_t sub_step = std::max<std::int64_t>(1LL, epoch_step / 32LL);
        std::int64_t sub_idx = 0;
        for (std::size_t hi = 0; hi < 3u; ++hi) {
            for (const auto& ev : hold_city_plans[hi].growth_events) {
                const std::int64_t sub_tick = hist_tick + (sub_idx + 1LL) * sub_step;
                ++sub_idx;
                if (sub_tick < 0) {
                    (void)w.Theta.append_event(WorldTime{sub_tick}, world::WorldEventType::SettlementFounded,
                                               w.Sigma.factions[hi].id, ev.plot_id, hold_chunks[hi], ev.site_mm,
                                               hold_city_plans[hi].name + " epoch " + std::to_string(ev.epoch_index) +
                                                   " district " + ev.action);
                }
            }
        }
    }

    const ObjectId art_id =
        derive_stable_id_v3(w.Omega.world_key, "ISLWE/ARTIFACT", 8u, seed_scope, 0ull, &w.id_registry);
    const std::uint64_t ev_forge =
        record_ev(world::WorldEventType::ArtifactForged, f0, art_id, hold_chunks[0], chunk_center_mm(hold_chunks[0]),
                  "Gyroscopic brass survey transit forged at " + w.Xi.holds[0].name + " hydraulic forge");
    const std::int64_t forged_tick = hist_tick;
    const std::uint64_t ev_xfer = record_ev(world::WorldEventType::CustodyTransferred, npc0, art_id, hold_chunks[1],
                                            chunk_center_mm(hold_chunks[1]),
                                            "Survey transit entrusted to " + w.Xi.holds[1].name + " mining expedition");

    world::ProvenanceRecord art{};
    art.artifact_id = art_id;
    art.name = "Brass Transit of " + w.Xi.holds[0].name;
    art.forged_at = WorldTime{forged_tick};
    art.current_custodian = npc1;
    art.current_chunk = hold_chunks[1];
    art.current_pos_mm = chunk_center_mm(hold_chunks[1]);
    art.event_chain = {ev_forge, ev_xfer};
    w.Theta.artifacts.push_back(art);

    // Dynamic causal epochs proportional to history_years (varying event counts, treaties, sieges, floods, collapses)
    for (std::uint32_t ep = 0; ep < num_epochs; ++ep) {
        const auto bw = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const std::size_t h_idx = uniform_int(3u, st.counter, st.key);
        const std::size_t h_other = (h_idx + 1u + (bw[1] & 1u)) % 3u;
        const ChunkCoord3D hc = hold_chunks[h_idx];
        const std::uint32_t roll = bw[0] % 100u;

        // Guarantee remaining unobserved canonical event types occur causally before the epoch loop ends
        std::uint32_t ev_kind = 0u;
        if (ep + 4u >= num_epochs && !seen_type[static_cast<std::size_t>(world::WorldEventType::TreatyOrTrade)]) {
            ev_kind = 0u;
        } else if (ep + 3u >= num_epochs &&
                   !seen_type[static_cast<std::size_t>(world::WorldEventType::SiegeOrSkirmish)]) {
            ev_kind = 1u;
        } else if (ep + 2u >= num_epochs && !seen_type[static_cast<std::size_t>(world::WorldEventType::AquiferFlood)]) {
            ev_kind = 2u;
        } else if (ep + 1u >= num_epochs && !seen_type[static_cast<std::size_t>(world::WorldEventType::RoofCollapse)]) {
            ev_kind = 3u;
        } else if (roll < 32u) {
            ev_kind = 0u; // TreatyOrTrade
        } else if (roll < 56u) {
            ev_kind = 1u; // SiegeOrSkirmish
        } else if (roll < 74u) {
            ev_kind = 2u; // AquiferFlood
        } else if (roll < 90u) {
            ev_kind = 3u; // RoofCollapse
        } else {
            ev_kind = 4u; // CustodyTransferred
        }

        const std::int64_t yr_ago = std::max<std::int64_t>(1LL, (-hist_tick) / ticks_per_year);
        if (ev_kind == 0u) {
            const std::string desc = w.Sigma.factions[h_idx].name + " ratified caravan compact with " +
                                     w.Sigma.factions[h_other].name + " (-" + std::to_string(yr_ago) + " yr)";
            const std::uint64_t seq = record_ev(world::WorldEventType::TreatyOrTrade, w.Sigma.factions[h_idx].id,
                                                w.Sigma.factions[h_other].id, hc, chunk_center_mm(hc), desc);
            carve_stele_for_event(seq, hc, "TREATY STELE: " + desc);
        } else if (ev_kind == 1u) {
            const std::string desc = w.Sigma.factions[h_idx].name + " skirmished with " +
                                     w.Sigma.factions[h_other].name + " at " + w.Xi.holds[h_other].name + " sluice (-" +
                                     std::to_string(yr_ago) + " yr)";
            const std::uint64_t seq = record_ev(world::WorldEventType::SiegeOrSkirmish, w.Sigma.factions[h_idx].id,
                                                w.Sigma.factions[h_other].id, hold_chunks[h_other],
                                                chunk_center_mm(hold_chunks[h_other]), desc);
            carve_stele_for_event(seq, hold_chunks[h_other], "BATTLE STELE: " + desc);
            if (hold_city_plans[h_other].reoccupation_count == 0u &&
                w.Sigma.factions[h_idx].culture != hold_city_plans[h_other].culture) {
                if (generation::constructed::reoccupy_settlement_epoch(hold_city_plans[h_other], w.Omega.world_key,
                                                                       w.Sigma.factions[h_idx].culture,
                                                                       static_cast<std::uint64_t>(ep) + 9ull) &&
                    (hist_tick + 1LL < 0)) {
                    (void)w.Theta.append_event(WorldTime{hist_tick + 1LL}, world::WorldEventType::SettlementFounded,
                                               w.Sigma.factions[h_idx].id, hold_city_plans[h_other].hold_id,
                                               hold_chunks[h_other], chunk_center_mm(hold_chunks[h_other]),
                                               hold_city_plans[h_other].name + " district reoccupied");
                }
            }
            // Project retrospective archaeology: soot fan + masonry barricade into M & Dcal (AP4-A6)
            w.M.chunks[hold_chunks[h_other]].chunk = hold_chunks[h_other];
            w.M.chunks[hold_chunks[h_other]].soot_u16 = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(65535u, w.M.chunks[hold_chunks[h_other]].soot_u16 + 24'000u));
            if (w.Dcal.sdf_edits[hold_chunks[h_other]].size() < 4u) {
                w.Dcal.sdf_edits[hold_chunks[h_other]].push_back(
                    geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus, Vec3Mm{15'000, 10'800, 14'200},
                                           Vec3Mm{}, 750, 1, 0, hist_tick});
            }
        } else if (ev_kind == 2u) {
            const ChunkCoord3D flood_c{hc.x, -1, hc.z};
            (void)record_ev(world::WorldEventType::AquiferFlood, StableId{}, w.Sigma.factions[h_idx].id, flood_c,
                            chunk_center_mm(flood_c, -16'000LL),
                            "Epiphreatic siphon breached below " + w.Xi.holds[h_idx].name);
            w.M.chunks[flood_c].chunk = flood_c;
            w.M.chunks[flood_c].wetness_u16 = 60'000u;
        } else if (ev_kind == 3u) {
            (void)record_ev(world::WorldEventType::RoofCollapse, StableId{}, w.Sigma.factions[h_idx].id, hc,
                            chunk_center_mm(hc), "Shale crown caved in " + w.Xi.holds[h_idx].name + " drift");
            w.M.chunks[hc].chunk = hc;
            w.M.chunks[hc].soot_u16 =
                static_cast<std::uint16_t>(std::min<std::uint32_t>(65535u, w.M.chunks[hc].soot_u16 + 14'000u));
            if (w.Dcal.sdf_edits[hc].size() < 4u) {
                w.Dcal.sdf_edits[hc].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                                      Vec3Mm{20'000, 16'500, 18'000}, Vec3Mm{}, 950, 0,
                                                                      0, hist_tick});
                w.Dcal.sdf_edits[hc].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus,
                                                                      Vec3Mm{20'000, 10'800, 18'000}, Vec3Mm{}, 950, 0,
                                                                      0, hist_tick});
            }
            w.Dcal.chalk_blazes.push_back(
                world::ChalkBlaze{derive_stable_id(w.Omega.world_key, "ISLWE/BLAZE", w.Omega.master_seed,
                                                   static_cast<std::uint32_t>(w.Dcal.chalk_blazes.size())),
                                  hc, Vec3Mm{14'000, 12'500, 16'000}, "UNSTABLE", hist_tick});
        } else {
            // Transfer artifact custody between real NPC custodians (using math::bernoulli with UnitRatioU16, AP1-D4)
            const auto b_chk = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            const ObjectId next_cust = math::bernoulli(math::UnitRatioU16{32768}, b_chk) ? npc2 : npc1;
            const std::size_t dst_hold = (next_cust == npc2) ? 2u : 1u;
            const std::uint64_t seq =
                record_ev(world::WorldEventType::CustodyTransferred, w.Theta.artifacts[0].current_custodian, art_id,
                          hold_chunks[dst_hold], chunk_center_mm(hold_chunks[dst_hold]),
                          "Brass Transit transferred to " + w.Xi.holds[dst_hold].name);
            w.Theta.artifacts[0].current_custodian = next_cust;
            w.Theta.artifacts[0].current_chunk = hold_chunks[dst_hold];
            w.Theta.artifacts[0].current_pos_mm = chunk_center_mm(hold_chunks[dst_hold]);
            w.Theta.artifacts[0].event_chain.push_back(seq);
        }
    }

    // 4. Populate subjective NPC Knowledge in Kappa (strictly distinct from objective Theta) (§1.1, §11.4)
    auto& k0 = w.Kappa.agent_knowledge[npc0];
    k0.agent_id = npc0;
    k0.visited_chunks = {hold_chunks[0], hold_chunks[1], hold_chunks[2]};
    k0.beliefs.push_back(world::BeliefRecord{
        art_id, hold_chunks[0],
        "East drift open; " + w.Theta.artifacts[0].name + " stored in " + w.Xi.holds[0].name + " vault",
        static_cast<std::int32_t>(math::sigmoid_u16(98304LL)), WorldTime{-epoch_step * 4}, true});
    k0.maps.push_back(author_npc_parchment_map(w, npc0));

    // Seed an initial finite-speed rumor in flight between Faction 0 and Faction 2 (AP1-A1)
    emit_rumor(w, npc0, f0, f2, hold_chunks[0], hold_chunks[2],
               "Surveyors report unstable crown and rich veins near " + w.Xi.holds[1].name);

    // Seed an active survey expedition in Sigma
    world::ExpeditionCharter ex{};
    ex.charter_id = derive_stable_id_v3(w.Omega.world_key, "ISLWE/EXPEDITION", 9u, seed_scope, 0ull, &w.id_registry);
    ex.hold_id = w.Xi.holds[0].hold_id;
    ex.members = {npc1};
    ex.filed_route = {hold_chunks[0], hold_chunks[1], ChunkCoord3D{hold_chunks[1].x, -1, hold_chunks[1].z}};
    ex.departed_at = WorldTime{0};
    ex.expected_return = WorldTime{600'000};
    ex.grace_ticks = 120'000;
    w.Sigma.expeditions.push_back(ex);

    // Initialize Rcal conserved stock summaries: player's starting hold chunk at R4 (active), remote holds at R3
    for (std::size_t i = 0; i < 3; ++i) {
        transition_region_tier(w, hold_chunks[i], (i == 0) ? world::RealizationTier::R4 : world::RealizationTier::R3);
    }

    // Seed macro Gamma topology skeleton via exact 256-bit SoS 3D Bowyer-Watson Delaunay (§3.6)
    std::vector<math::DelaunayVertex3D> dverts;
    for (std::size_t i = 0; i < w.Rho.spans.size(); ++i) {
        dverts.push_back(math::DelaunayVertex3D{w.Rho.spans[i].center_mm, w.Rho.spans[i].id});
        w.Gamma.nodes.push_back(
            world::TopologyNode{w.Rho.spans[i].id, w.Rho.spans[i].chunk, w.Rho.spans[i].center_mm, 2400, 0u});
    }
    if (w.Hcal.chambers.size() >= 4u) {
        const auto& sump = w.Hcal.chambers[3];
        const Vec3Mm sump_pos{sump.chunk.x * kChunkExtentMm + 16'384LL, sump.chunk.y * kChunkExtentMm - 18'000LL,
                              sump.chunk.z * kChunkExtentMm + 16'384LL};
        dverts.push_back(math::DelaunayVertex3D{sump_pos, sump.id});
        w.Gamma.nodes.push_back(world::TopologyNode{sump.id, sump.chunk, sump_pos, 2400, 2u});
    }
    if (dverts.size() >= 4u) {
        const auto tets = math::delaunay_tetrahedralize_3d(dverts);
        std::set<std::pair<std::uint32_t, std::uint32_t>> seen_edges;
        for (const auto& tet : tets) {
            for (std::size_t a = 0u; a < 4u; ++a) {
                for (std::size_t b = a + 1u; b < 4u; ++b) {
                    const std::uint32_t u = std::min(tet.v[a], tet.v[b]);
                    const std::uint32_t v = std::max(tet.v[a], tet.v[b]);
                    if (seen_edges.insert({u, v}).second) {
                        const Vec3Mm dpos{dverts[v].pos.x - dverts[u].pos.x, dverts[v].pos.y - dverts[u].pos.y,
                                          dverts[v].pos.z - dverts[u].pos.z};
                        const std::uint64_t dist2 =
                            static_cast<std::uint64_t>(dpos.x * dpos.x + dpos.y * dpos.y + dpos.z * dpos.z);
                        const std::int32_t len_mm = static_cast<std::int32_t>(
                            std::min<std::uint64_t>(static_cast<std::uint64_t>(INT32_MAX), isqrt64(dist2)));
                        w.Gamma.edges.push_back(world::TopologyEdge{
                            u, v, len_mm, 2000, 2400, static_cast<std::uint16_t>(world::TraversalCapability::Walk),
                            false, false, true});
                    }
                }
            }
        }
        w.N.cached_portal_edges = w.Gamma.edges.size();
    }

    // Seed authoritative Channel H founding metadata lock, Channel T recurring multi-rate tasks,
    // Theta.event_stubs, ConservationGate balances, and Channel L fidelity budgets (§4.1, §4.2).
    if (!w.Xi.holds.empty()) {
        const StableId lock_id =
            derive_stable_id_v3(w.Omega.world_key, "ISLWE/LOCK/FOUNDING", 15u, seed_scope, 0ull, &w.id_registry);
        (void)w.H.add_lock(world::ConstraintLock{lock_id, chunk_lock_scope_id(hold_chunks[0]),
                                                 world::LockStrength::Hard, "hold.founding.site",
                                                 "{\"protected\":false}", w.Omega.now});
    }
    (void)w.T.schedule(WorldTime{240'000}, 1u, 10u, w.Omega.world_id, 1u, 1ull);
    (void)w.T.schedule(WorldTime{600'000}, 2u, 20u, w.Omega.world_id, 2u, 2ull);
    compact_closed_history_stubs(w, 6u);
    sync_world_flux_gate(w);
    refresh_fidelity_channel(w);
}

void step_ecology(world::World& w, std::int32_t dt_ticks, JobSystem* jobs, std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Lambda.regions.empty()) return;
    // Zero solar photosynthesis; exact integer biomass ledger + DepthRegime filtering + bounded predators (AP1-B14,
    // AP4-A7, AP4-E8)
    const std::size_t n_regs = w.Lambda.regions.size();
    std::array<world::RegionEcology*, 8> stack_regs{};
    std::vector<world::RegionEcology*> heap_regs;
    world::RegionEcology** regs = stack_regs.data();
    if (n_regs > stack_regs.size()) {
        heap_regs.resize(n_regs);
        regs = heap_regs.data();
    }
    {
        std::size_t ri = 0u;
        for (auto& [cc, reg] : w.Lambda.regions) {
            (void)cc;
            regs[ri++] = &reg;
        }
    }

    struct EcoFluxScratch {
        ChunkCoord3D chunk{};
        std::array<std::int64_t, 12> pre_biomass{};
        std::int64_t pre_detritus{0};
        std::array<std::int64_t, 4> prod_t0{};
        std::int64_t prod_detritus{0};
        std::array<std::int64_t, 4> graze_taken_t0{};
        std::array<std::int64_t, 4> graze_added_t1{};
        std::int64_t graze_detritus{0};
        std::array<std::int64_t, 4> pred_taken_t1{};
        std::array<std::int64_t, 4> pred_added_t2{};
        std::int64_t pred_detritus{0};
        std::array<std::int64_t, 12> mort_to_detritus{};
    };
    std::array<EcoFluxScratch, 8> stack_scratches{};
    std::vector<EcoFluxScratch> heap_scratches;
    EcoFluxScratch* scratches = stack_scratches.data();
    if (n_regs > stack_scratches.size()) {
        heap_scratches.resize(n_regs);
        scratches = heap_scratches.data();
    }

    auto update_region = [dt_ticks, regs, scratches](std::size_t idx) {
        auto& reg = *regs[idx];
        auto& sc = scratches[idx];
        sc.chunk = reg.region_chunk;
        sc.pre_biomass = reg.biomass_mg;
        sc.pre_detritus = reg.detritus_respiration_sink_mg;

        const std::uint8_t regime =
            static_cast<std::uint8_t>(generation::geology::depth_regime_from_y_mm(reg.region_chunk.y * kChunkExtentMm));
        auto is_eligible = [regime](int s) noexcept -> bool {
            return regime >= kSpecies[static_cast<std::size_t>(s)].min_regime &&
                   regime <= kSpecies[static_cast<std::size_t>(s)].max_regime;
        };

        const std::int64_t e_in = reg.e_sulfide_iron + reg.e_serpentinization_h2 + reg.e_radiolysis + reg.e_detritus;
        const std::int64_t prod_gain = (e_in > 0) ? ((e_in * dt_ticks) / 12'000'000LL) : 0LL;

        // 1. Trophic 0 producers (indices 0..3): grow strictly in eligible DepthRegimes; overflow/remainder -> detritus
        // sink
        if (prod_gain > 0) {
            reg.cumulative_geochem_input_mg += prod_gain;
            int elig_t0 = 0;
            for (int i = 0; i < 4; ++i)
                if (is_eligible(i)) ++elig_t0;
            std::int64_t added_t0 = 0;
            if (elig_t0 > 0) {
                const std::int64_t share = prod_gain / elig_t0;
                const std::int64_t cap = std::max<std::int64_t>(50'000LL, e_in * 4LL);
                for (std::size_t i = 0; i < 4u; ++i) {
                    if (!is_eligible(static_cast<int>(i))) continue;
                    const std::int64_t room = std::max<std::int64_t>(0LL, cap - reg.biomass_mg[i]);
                    const std::int64_t add = std::min(share, room);
                    reg.biomass_mg[i] += add;
                    sc.prod_t0[i] = add;
                    added_t0 += add;
                }
            }
            const std::int64_t overflow_det = prod_gain - added_t0;
            reg.detritus_respiration_sink_mg += overflow_det;
            sc.prod_detritus = overflow_det;
        }

        // 2. Trophic 1 grazers (indices 4..7) consume Trophic 0 with trophic efficiency eta <= 0.15
        std::int64_t t0_sum = reg.biomass_mg[0] + reg.biomass_mg[1] + reg.biomass_mg[2] + reg.biomass_mg[3];
        int elig_t1 = 0;
        for (int i = 4; i < 8; ++i)
            if (is_eligible(i)) ++elig_t1;
        const std::int64_t graze_total =
            (elig_t1 > 0 && t0_sum > 0) ? std::min(t0_sum / 100LL, (t0_sum * dt_ticks) / 60'000'000LL) : 0LL;
        if (graze_total > 0) {
            std::int64_t rem = graze_total;
            for (std::size_t i = 0; i < 4u && rem > 0; ++i) {
                const std::int64_t take = std::min(reg.biomass_mg[i], rem / static_cast<std::int64_t>(4u - i) + 1);
                reg.biomass_mg[i] -= take;
                sc.graze_taken_t0[i] = take;
                rem -= take;
            }
            const std::int64_t actual_grazed = graze_total - rem;
            const std::int64_t t1_gain = (actual_grazed * 15LL) / 100LL;
            const std::int64_t per_t1 = t1_gain / elig_t1;
            std::int64_t added_t1 = 0;
            for (std::size_t i = 4u; i < 8u; ++i) {
                if (!is_eligible(static_cast<int>(i))) continue;
                reg.biomass_mg[i] += per_t1;
                sc.graze_added_t1[i - 4u] = per_t1;
                added_t1 += per_t1;
            }
            const std::int64_t gr_det = actual_grazed - added_t1;
            reg.detritus_respiration_sink_mg += gr_det;
            sc.graze_detritus = gr_det;
        }

        // 3. Trophic 2 predators (indices 8..11) consume Trophic 1 with eta <= 0.15
        std::int64_t t1_sum = reg.biomass_mg[4] + reg.biomass_mg[5] + reg.biomass_mg[6] + reg.biomass_mg[7];
        int elig_t2 = 0;
        for (int i = 8; i < 12; ++i)
            if (is_eligible(i)) ++elig_t2;
        const std::int64_t pred_total =
            (elig_t2 > 0 && t1_sum > 0) ? std::min(t1_sum / 100LL, (t1_sum * dt_ticks) / 72'000'000LL) : 0LL;
        if (pred_total > 0) {
            std::int64_t rem = pred_total;
            for (std::size_t i = 4u; i < 8u && rem > 0; ++i) {
                const std::int64_t take = std::min(reg.biomass_mg[i], rem / static_cast<std::int64_t>(8u - i) + 1);
                reg.biomass_mg[i] -= take;
                sc.pred_taken_t1[i - 4u] = take;
                rem -= take;
            }
            const std::int64_t actual_pred = pred_total - rem;
            const std::int64_t t2_gain = (actual_pred * 15LL) / 100LL;
            const std::int64_t per_t2 = t2_gain / elig_t2;
            std::int64_t added_t2 = 0;
            for (std::size_t i = 8u; i < 12u; ++i) {
                if (!is_eligible(static_cast<int>(i))) continue;
                reg.biomass_mg[i] += per_t2;
                sc.pred_added_t2[i - 8u] = per_t2;
                added_t2 += per_t2;
            }
            const std::int64_t pr_det = actual_pred - added_t2;
            reg.detritus_respiration_sink_mg += pr_det;
            sc.pred_detritus = pr_det;
        }

        // 4. Basal metabolic respiration/mortality & out-of-regime die-off (bounds predator biomass, conserves exact
        // mg)
        for (std::size_t s = 0; s < 12u; ++s) {
            if (reg.biomass_mg[s] <= 0) continue;
            std::int64_t mort = 0;
            if (!is_eligible(static_cast<int>(s))) {
                mort = std::max<std::int64_t>(1LL, (reg.biomass_mg[s] * dt_ticks) / 12'000'000LL);
            } else if (s >= 8u) {
                // Predators experience proportional basal respiration so steady-state biomass stays strictly bounded
                mort = (reg.biomass_mg[s] * dt_ticks) / 48'000'000LL;
            } else if (s >= 4u) {
                mort = (reg.biomass_mg[s] * dt_ticks) / 144'000'000LL;
            }
            mort = std::min(reg.biomass_mg[s], mort);
            if (mort > 0) {
                reg.biomass_mg[s] -= mort;
                reg.detritus_respiration_sink_mg += mort;
                sc.mort_to_detritus[s] = mort;
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && n_regs >= 64u) {
        jobs->parallel_for_deterministic(n_regs, update_region);
    } else {
        for (std::size_t i = 0; i < n_regs; ++i)
            update_region(i);
    }

    // Emit conserved Lambda BiomassMg FluxReceipts in canonical sorted region order (§4.2)
    std::vector<tx::FluxReceipt> local_receipts;
    std::vector<tx::FluxReceipt>& eco_receipts = (out_flux != nullptr) ? *out_flux : local_receipts;
    eco_receipts.reserve(eco_receipts.size() + n_regs * 24u);
    for (std::size_t ri = 0; ri < n_regs; ++ri) {
        const auto& sc = scratches[ri];
        const StableId det_id = eco_biomass_owner(sc.chunk, 12u);
        const StableId pool_id = eco_biomass_owner(sc.chunk, 13u);
        bool any_flow = (sc.prod_detritus > 0 || sc.graze_detritus > 0 || sc.pred_detritus > 0);
        for (std::size_t i = 0; i < 4u && !any_flow; ++i) {
            if (sc.prod_t0[i] > 0 || sc.graze_taken_t0[i] > 0 || sc.graze_added_t1[i] > 0 || sc.pred_taken_t1[i] > 0 ||
                sc.pred_added_t2[i] > 0) {
                any_flow = true;
            }
        }
        for (std::size_t s = 0; s < 12u && !any_flow; ++s) {
            if (sc.mort_to_detritus[s] > 0) any_flow = true;
        }
        if (!any_flow) continue;

        for (std::uint32_t s = 0u; s < 12u; ++s) {
            ensure_zero_balance_seeded(w, eco_biomass_owner(sc.chunk, s), tx::ConservedQuantity::BiomassMg, 0u,
                                       sc.pre_biomass[s]);
        }
        ensure_zero_balance_seeded(w, det_id, tx::ConservedQuantity::BiomassMg, 0u, sc.pre_detritus);
        ensure_zero_balance_seeded(w, pool_id, tx::ConservedQuantity::BiomassMg, 0u, 0LL);

        for (std::uint32_t i = 0u; i < 4u; ++i) {
            if (sc.prod_t0[i] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, i);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-PROD", sp_id), sp_id, StableId{},
                                                       sp_id, w.Omega.now.ticks, tx::ConservedQuantity::BiomassMg, 0u,
                                                       sc.prod_t0[i]});
            }
        }
        if (sc.prod_detritus > 0) {
            eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-PROD-DET", det_id), det_id,
                                                   StableId{}, det_id, w.Omega.now.ticks,
                                                   tx::ConservedQuantity::BiomassMg, 0u, sc.prod_detritus});
        }
        for (std::uint32_t i = 0u; i < 4u; ++i) {
            if (sc.graze_taken_t0[i] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, i);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-GRAZE-IN", sp_id), pool_id,
                                                       sp_id, pool_id, w.Omega.now.ticks,
                                                       tx::ConservedQuantity::BiomassMg, 0u, sc.graze_taken_t0[i]});
            }
        }
        for (std::uint32_t i = 0u; i < 4u; ++i) {
            if (sc.graze_added_t1[i] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, 4u + i);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-GRAZE-OUT", sp_id), sp_id,
                                                       pool_id, sp_id, w.Omega.now.ticks,
                                                       tx::ConservedQuantity::BiomassMg, 0u, sc.graze_added_t1[i]});
            }
        }
        if (sc.graze_detritus > 0) {
            eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-GRAZE-DET", det_id), det_id, pool_id,
                                                   det_id, w.Omega.now.ticks, tx::ConservedQuantity::BiomassMg, 0u,
                                                   sc.graze_detritus});
        }
        for (std::uint32_t i = 0u; i < 4u; ++i) {
            if (sc.pred_taken_t1[i] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, 4u + i);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-PRED-IN", sp_id), pool_id, sp_id,
                                                       pool_id, w.Omega.now.ticks, tx::ConservedQuantity::BiomassMg, 0u,
                                                       sc.pred_taken_t1[i]});
            }
        }
        for (std::uint32_t i = 0u; i < 4u; ++i) {
            if (sc.pred_added_t2[i] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, 8u + i);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-PRED-OUT", sp_id), sp_id,
                                                       pool_id, sp_id, w.Omega.now.ticks,
                                                       tx::ConservedQuantity::BiomassMg, 0u, sc.pred_added_t2[i]});
            }
        }
        if (sc.pred_detritus > 0) {
            eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-PRED-DET", det_id), det_id, pool_id,
                                                   det_id, w.Omega.now.ticks, tx::ConservedQuantity::BiomassMg, 0u,
                                                   sc.pred_detritus});
        }
        for (std::uint32_t s = 0u; s < 12u; ++s) {
            if (sc.mort_to_detritus[s] > 0) {
                const StableId sp_id = eco_biomass_owner(sc.chunk, s);
                eco_receipts.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/ECO-MORT", sp_id), det_id, sp_id,
                                                       det_id, w.Omega.now.ticks, tx::ConservedQuantity::BiomassMg, 0u,
                                                       sc.mort_to_detritus[s]});
            }
        }
    }
    if (out_flux == nullptr) {
        commit_or_append_flux(w, local_receipts, nullptr);
    }
}

void step_economy(world::World& w, std::int32_t dt_ticks, std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0) return;

    // 1. Advance queued duration_ticks recipe jobs conserving 100% mass across Xi + Hcal (AP4-A8)
    for (auto it = w.Xi.active_jobs.begin(); it != w.Xi.active_jobs.end();) {
        it->remaining_ticks -= dt_ticks;
        if (it->remaining_ticks <= 0) {
            if (it->recipe_id < kRecipes.size()) {
                credit_recipe_completion(w, it->hold_index, kRecipes[it->recipe_id], out_flux, it->job_id);
            }
            it = w.Xi.active_jobs.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Causally dispatch physical trade caravans between holds with culture primary-good surplus/deficit (AP4-C3)
    if (w.Xi.holds.size() >= 2u && w.Xi.caravans.size() < 4u && (w.Omega.now.ticks % 240'000LL) == 0LL) {
        for (std::size_t src_i = 0; src_i < w.Xi.holds.size() && w.Xi.caravans.size() < 4u; ++src_i) {
            world::CultureId cult = world::CultureId::Delver;
            for (const auto& f : w.Sigma.factions) {
                if (f.home_hold == w.Xi.holds[src_i].hold_id) {
                    cult = f.culture;
                    break;
                }
            }
            const std::uint8_t good_id = world::culture_profile(cult).primary_trade_good;
            if (w.Xi.holds[src_i].goods_units[good_id] >= 14) {
                for (std::size_t dst_i = 0; dst_i < w.Xi.holds.size(); ++dst_i) {
                    if (dst_i == src_i) continue;
                    if (w.Xi.holds[dst_i].goods_units[good_id] < 8) {
                        (void)dispatch_trade_caravan(w, src_i, dst_i, good_id, 2, out_flux);
                        break;
                    }
                }
            }
        }
    }

    // 3. Advance physical caravans step-by-step along route chunks; return cargo if destination is missing (AP4-C3)
    std::vector<tx::FluxReceipt> delivery_receipts;
    for (auto it = w.Xi.caravans.begin(); it != w.Xi.caravans.end();) {
        it->remaining_ticks -= dt_ticks;
        if (!it->route.empty()) {
            const std::size_t max_idx = it->route.size() - 1u;
            const std::int64_t total_t =
                std::max<std::int64_t>(kWorldTicksPerSecond, static_cast<std::int64_t>(max_idx) * kWorldTicksPerSecond);
            const std::int64_t elapsed = std::clamp<std::int64_t>(total_t - it->remaining_ticks, 0LL, total_t);
            const std::size_t step_idx = std::min<std::size_t>(
                max_idx, static_cast<std::size_t>((elapsed * static_cast<std::int64_t>(max_idx)) / total_t));
            it->route_index = step_idx;
            it->current_chunk = it->route[step_idx];
            if (auto* cent = w.E.find_mut(it->caravan_id)) {
                cent->pos = QuantizedWorldPoint{it->current_chunk.x * kChunkExtentMm + 16'384,
                                                it->current_chunk.y * kChunkExtentMm + 12'000,
                                                it->current_chunk.z * kChunkExtentMm + 16'384};
            } else {
                for (auto& ent : w.E.entities) {
                    if (ent.id == it->caravan_id) {
                        ent.pos = QuantizedWorldPoint{it->current_chunk.x * kChunkExtentMm + 16'384,
                                                      it->current_chunk.y * kChunkExtentMm + 12'000,
                                                      it->current_chunk.z * kChunkExtentMm + 16'384};
                        break;
                    }
                }
            }
        }
        if (it->remaining_ticks <= 0) {
            const StableId target_id = it->returning ? it->from_hold : it->to_hold;
            bool delivered = false;
            for (auto& h : w.Xi.holds) {
                if (h.hold_id == target_id && it->good_id < 18u) {
                    const std::int64_t cargo_g = it->units * kGoods[it->good_id].unit_mass_g;
                    ensure_good_balance_seeded(w, h.hold_id, it->good_id, h.goods_units[it->good_id]);
                    ensure_zero_balance_seeded(w, it->caravan_id, tx::ConservedQuantity::GoodGrams, it->good_id,
                                               cargo_g);
                    h.goods_units[it->good_id] += it->units;
                    delivery_receipts.push_back(tx::FluxReceipt{
                        make_flux_tx(w, "ISLWE/FLUX/CARAVAN-DELIV", h.hold_id), h.hold_id, it->caravan_id, h.hold_id,
                        w.Omega.now.ticks, tx::ConservedQuantity::GoodGrams, it->good_id, cargo_g});
                    delivered = true;
                    break;
                }
            }
            if (!delivered && !it->returning) {
                // Destination hold missing/destroyed -> reverse route and return cargo to origin (0 mass lost!)
                it->returning = true;
                std::reverse(it->route.begin(), it->route.end());
                it->route_index = 0u;
                const std::int64_t hops =
                    std::max<std::int64_t>(1LL, static_cast<std::int64_t>(it->route.size()) - 1LL);
                it->remaining_ticks = hops * kWorldTicksPerSecond;
                ++it;
                continue;
            }
            // Remove transient caravan entity upon delivery via maintained EntityChannel index
            if (!w.E.despawn(it->caravan_id)) {
                w.E.entities.erase(std::remove_if(w.E.entities.begin(), w.E.entities.end(),
                                                  [&](const world::EntityRecord& e) { return e.id == it->caravan_id; }),
                                   w.E.entities.end());
                w.E.sync_from_entities();
            }
            it = w.Xi.caravans.erase(it);
        } else {
            ++it;
        }
    }
    commit_or_append_flux(w, delivery_receipts, out_flux);
}

SensoryResult evaluate_sensory_detection(const SensoryQuery& q) noexcept {
    SensoryResult r{};

    // 1. Photonic Sight (§11.4):
    // Scales strictly with local illuminance on target; dousing lantern (0 millilux) -> 0.0 m visual detection for
    // sighted agents. Blind troglomorphic predators never use sight (unaffected by lantern dousing).
    if (!q.observer_is_blind_troglomorph && q.target_illuminance_millilux > 0) {
        // Range ~ 2.5m * sqrt(lux) capped at 40m
        const std::int64_t sq =
            static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(q.target_illuminance_millilux)));
        r.max_sight_range_mm = static_cast<std::int32_t>(std::min<std::int64_t>(40'000LL, sq * 120LL));
        r.detected_by_sight = (q.distance_mm <= r.max_sight_range_mm) && (q.closed_doors == 0);
    } else {
        r.max_sight_range_mm = 0;
        r.detected_by_sight = false;
    }

    // 2. Topological Hearing (§11.4 & §15.2):
    // L_dB = L0 - 20*log10(max(1m, d)) - 4.5*bends - 18.0*closed_doors (exact integer approx)
    const std::int32_t dist_m = std::max<std::int32_t>(1, q.distance_mm / 1000);
    // Integer 20*log10(d): log2(d) * 6 dB
    std::int32_t log2_d = 0;
    for (std::int32_t v = dist_m; v > 1; v >>= 1)
        ++log2_d;
    const std::int32_t atten_db = log2_d * 6 + (q.portal_bends * 9) / 2 + q.closed_doors * 18;
    r.received_sound_db = q.emitted_sound_db - atten_db;
    const std::int32_t hearing_threshold = q.observer_is_blind_troglomorph ? 14 : 22;
    r.detected_by_hearing = (r.received_sound_db >= hearing_threshold);

    // 3. Advected Olfaction along Hcal barometric/chimney wind edges
    r.detected_by_scent =
        q.downwind_from_target && (q.wind_flux_mL > 10 || q.wind_flux_mL < -10) && (q.distance_mm <= 24'000);
    return r;
}

namespace {

std::uint32_t step_expeditions_and_rescues_at(world::World& w, WorldTime eval_now) {
    ScopedDeterministicFp fp_guard;
    if (!w.Omega.rules.gameplay.enable_rescue_expeditions) return 0u;
    std::uint32_t dispatched = 0u;
    std::vector<world::ExpeditionCharter> new_rescues;

    auto find_hold_by_id = [&](StableId hid) -> world::HoldStockpile* {
        for (auto& h : w.Xi.holds) {
            if (h.hold_id == hid) return &h;
        }
        return nullptr;
    };

    auto chunk_is_hazardous = [&](ChunkCoord3D cc) -> bool {
        for (const auto& sp : w.Rho.spans) {
            if (sp.chunk == cc && sp.collapsed) return true;
        }
        for (const auto& ch : w.Hcal.chambers) {
            if (ch.chunk == cc && ch.capacity_mL > 0 && ch.water_mL * 100LL >= ch.capacity_mL * 85LL) return true;
        }
        return false;
    };

    for (auto& ex : w.Sigma.expeditions) {
        if (ex.returned) continue;

        // Move active expedition members along filed_route chunks (AP4-C7)
        if (!ex.filed_route.empty()) {
            const std::int64_t span_t = std::max<std::int64_t>(1LL, ex.expected_return.ticks - ex.departed_at.ticks);
            const std::int64_t elap = std::clamp<std::int64_t>(eval_now.ticks - ex.departed_at.ticks, 0LL, span_t);
            const std::size_t max_ri = ex.filed_route.size() - 1u;
            const std::size_t ri = std::min<std::size_t>(
                max_ri, static_cast<std::size_t>((elap * static_cast<std::int64_t>(max_ri)) / span_t));
            const ChunkCoord3D cur_c = ex.filed_route[ri];
            const QuantizedWorldPoint next_pos{cur_c.x * kChunkExtentMm + 16'384, cur_c.y * kChunkExtentMm + 12'000,
                                               cur_c.z * kChunkExtentMm + 16'384};
            for (const auto& mid : ex.members) {
                if (auto* ent = w.E.find_mut(mid)) {
                    ent->pos = next_pos;
                } else {
                    for (auto& e : w.E.entities) {
                        if (e.id == mid) {
                            e.pos = next_pos;
                            break;
                        }
                    }
                }
            }
            // Causally mark expedition trapped if any route chunk collapsed or flooded (AP4-C7)
            if (!ex.trapped) {
                for (const auto& rc : ex.filed_route) {
                    if (chunk_is_hazardous(rc)) {
                        ex.trapped = true;
                        break;
                    }
                }
            }
        }

        // Complete non-trapped expedition or rescue expedition upon reaching expected_return
        if (!ex.trapped && eval_now.ticks >= ex.expected_return.ticks) {
            ex.returned = true;
            // If this was a rescue party, return unused provisions to hold & mark rescued charter returned
            auto* hold = find_hold_by_id(ex.hold_id);
            for (const auto& mid : ex.members) {
                world::EntityRecord* found_ent = w.E.find_mut(mid);
                if (!found_ent) {
                    for (auto& e : w.E.entities) {
                        if (e.id == mid) {
                            found_ent = &e;
                            break;
                        }
                    }
                }
                if (found_ent && found_ent->tag == "rescue_expedition") {
                    if (hold) {
                        for (std::size_t g = 0; g < 18u; ++g) {
                            hold->goods_units[g] += found_ent->inventory_units[g];
                            found_ent->inventory_units[g] = 0;
                        }
                    }
                }
            }
            for (auto& other : w.Sigma.expeditions) {
                if (other.rescue_charter_id == ex.charter_id && !other.returned) {
                    other.trapped = false;
                    other.returned = true;
                }
            }
            continue;
        }

        if (ex.rescue_dispatched) continue;
        if (ex.trapped && eval_now.ticks >= ex.expected_return.ticks + ex.grace_ticks) {
            // Automatically commission a Rescue Expedition funded strictly from commissioning hold stock (AP1-B9,
            // AP4-C7)
            ex.rescue_dispatched = true;
            std::array<std::uint8_t, 16> cid_buf{};
            encode_stable_id_le(cid_buf.data(), ex.charter_id);
            world::ExpeditionCharter rescue{};
            rescue.charter_id =
                derive_stable_id(w.Omega.world_key, "ISLWE/RESCUE", cid_buf,
                                 static_cast<std::uint32_t>(w.Sigma.expeditions.size() + new_rescues.size()));
            rescue.hold_id = ex.hold_id;
            rescue.filed_route = ex.filed_route;
            rescue.departed_at = eval_now;
            rescue.expected_return = WorldTime{eval_now.ticks + 36'000'000LL};
            ex.rescue_charter_id = rescue.charter_id;

            std::array<std::uint8_t, 16> rid_buf{};
            encode_stable_id_le(rid_buf.data(), rescue.charter_id);
            world::EntityRecord rescuer{};
            rescuer.id = derive_stable_id(w.Omega.world_key, "ISLWE/RESCUER", rid_buf, 0u);
            rescuer.kind = world::EntityKind::Npc;
            rescuer.tag = "rescue_expedition";
            rescuer.safety_lamp_intact = true;
            // Physically deduct rescue supplies from commissioning hold (ZERO free item creation!)
            if (auto* hold = find_hold_by_id(ex.hold_id)) {
                auto take_good = [&](std::size_t gid, std::int64_t want) {
                    const std::int64_t take = std::min(hold->goods_units[gid], want);
                    hold->goods_units[gid] -= take;
                    rescuer.inventory_units[gid] += take;
                };
                take_good(13u, 4); // climb_piton
                take_good(14u, 2); // rope_coil
                take_good(16u, 4); // medicine
                rescuer.pos = QuantizedWorldPoint{hold->chunk.x * kChunkExtentMm + 16'384,
                                                  hold->chunk.y * kChunkExtentMm + 12'000,
                                                  hold->chunk.z * kChunkExtentMm + 16'384};
            }
            const ObjectId rescuer_id = rescuer.id;
            if (w.E.spawn(std::move(rescuer)).has_value()) {
                rescue.members.push_back(rescuer_id);
            }

            new_rescues.push_back(std::move(rescue));
            ++dispatched;
        }
    }

    for (auto& nr : new_rescues) {
        w.Sigma.expeditions.push_back(std::move(nr));
    }
    return dispatched;
}

} // namespace

std::uint32_t step_expeditions_and_rescues(world::World& w) {
    return step_expeditions_and_rescues_at(w, w.Omega.now);
}

world::ParchmentMapItem author_npc_parchment_map(world::World& w, ObjectId npc_id) {
    world::ParchmentMapItem map{};
    map.author_id = npc_id;
    map.authored_at = w.Omega.now;
    std::array<std::uint8_t, 16> nid_buf{};
    encode_stable_id_le(nid_buf.data(), npc_id);
    map.map_id = derive_stable_id(w.Omega.world_key, "ISLWE/PARCHMENT-MAP", nid_buf,
                                  static_cast<std::uint32_t>(w.Omega.now.ticks & 0xFFFFFFFFLL));

    auto it = w.Kappa.agent_knowledge.find(npc_id);
    if (it != w.Kappa.agent_knowledge.end()) {
        // Strictly derived from subjective Kappa_a + observed Dcal chalk blazes — NEVER reads Theta directly (§1.1,
        // AP4-C8)
        map.known_chunks = it->second.visited_chunks;
        for (const auto& b : it->second.beliefs) {
            map.annotations.push_back(b.claim);
            if (b.stale_or_distorted) map.contains_outdated_drift = true;
        }
        for (const auto& cb : w.Dcal.chalk_blazes) {
            if (std::find(map.known_chunks.begin(), map.known_chunks.end(), cb.chunk) != map.known_chunks.end()) {
                map.annotations.push_back("Blaze [" + cb.symbol + "] at (" + std::to_string(cb.chunk.x) + "," +
                                          std::to_string(cb.chunk.y) + "," + std::to_string(cb.chunk.z) + ")");
            }
        }
    }
    return map;
}

void transition_region_tier(world::World& w, ChunkCoord3D region, world::RealizationTier target_tier) {
    auto& rec = w.Rcal.regions[region];
    rec.region_chunk = region;
    rec.tier = target_tier;

    // 1. Real R4 <-> R0..R3 grid demotion/promotion conserving exact integer water & gas moles (AP1-C4, AP4-C2)
    std::uint32_t region_ch_idx = 0xFFFFFFFFu;
    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
        if (w.Hcal.chambers[ci].chunk == region) {
            region_ch_idx = ci;
            break;
        }
    }

    std::vector<tx::FluxReceipt> demote_flux;
    if (target_tier == world::RealizationTier::R4) {
        if (region_ch_idx != 0xFFFFFFFFu && w.Hcal.gas_grids.find(region) == w.Hcal.gas_grids.end()) {
            (void)enable_spatial_gas_grid(w, region, region_ch_idx, 0, 0);
        }
    } else {
        // Demote FlashFloodGrid -> return 100% of cell water_mL to parent chamber (exact 1 mL conservation)
        if (auto sit = w.Hcal.surge_grids.find(region); sit != w.Hcal.surge_grids.end()) {
            std::int64_t grid_water = 0;
            for (std::int64_t cm : sit->second.water_mL)
                grid_water += cm;
            const std::uint32_t dst_idx = (sit->second.target_sump_node < w.Hcal.chambers.size())
                                              ? sit->second.target_sump_node
                                              : ((region_ch_idx < w.Hcal.chambers.size()) ? region_ch_idx : 0u);
            if (dst_idx < w.Hcal.chambers.size()) {
                if (grid_water > 0) {
                    const StableId sg_id = surge_grid_flux_owner(region);
                    const StableId dst_id = hydro_chamber_flux_owner(w, dst_idx);
                    ensure_zero_balance_seeded(w, sg_id, tx::ConservedQuantity::WaterMilliliters, 0u, grid_water);
                    ensure_zero_balance_seeded(w, dst_id, tx::ConservedQuantity::WaterMilliliters, 0u,
                                               w.Hcal.chambers[dst_idx].water_mL);
                    demote_flux.push_back(tx::FluxReceipt{make_flux_tx(w, "ISLWE/FLUX/R4-WATER", dst_id), dst_id, sg_id,
                                                          dst_id, w.Omega.now.ticks,
                                                          tx::ConservedQuantity::WaterMilliliters, 0u, grid_water});
                }
                w.Hcal.chambers[dst_idx].water_mL += grid_water;
            }
            w.Hcal.surge_grids.erase(sit);
        }
        // Demote SpatialGasGrid -> collapse 16x3x16 cells back into parent 3-zone chamber (exact 1 umol & 1 mJ
        // conservation)
        if (auto git = w.Hcal.gas_grids.find(region); git != w.Hcal.gas_grids.end()) {
            const std::uint32_t pidx = (git->second.parent_chamber_idx < w.Hcal.chambers.size())
                                           ? git->second.parent_chamber_idx
                                           : region_ch_idx;
            bool has_other_grid = false;
            if (pidx < w.Hcal.chambers.size()) {
                std::array<std::array<std::int64_t, 8>, 3> layer_sums{};
                for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
                    for (int z = 0; z < world::SpatialGasGrid::kDimZ; ++z) {
                        for (int x = 0; x < world::SpatialGasGrid::kDimX; ++x) {
                            const auto& cell = git->second.gas_umol[world::SpatialGasGrid::cell_index(x, y, z)];
                            for (int s = 0; s < 8; ++s) {
                                layer_sums[static_cast<std::size_t>(y)][static_cast<std::size_t>(s)] +=
                                    cell[static_cast<std::size_t>(s)];
                            }
                        }
                    }
                }
                std::int64_t grid_heat = 0LL;
                for (std::int64_t q : git->second.thermal_mJ) {
                    if (q > 0LL) grid_heat += q;
                }
                const StableId gg_id = gas_grid_flux_owner(region);
                const StableId ch_id = hydro_chamber_flux_owner(w, pidx);
                for (int s = 0; s < 8; ++s) {
                    const auto us = static_cast<std::size_t>(s);
                    const std::int64_t s_tot = layer_sums[0][us] + layer_sums[1][us] + layer_sums[2][us];
                    if (s_tot > 0 && !ch_id.is_null()) {
                        const std::int64_t ch_pre_s =
                            std::max<std::int64_t>(0LL, w.Hcal.chambers[pidx].gas_umol[0][us]) +
                            std::max<std::int64_t>(0LL, w.Hcal.chambers[pidx].gas_umol[1][us]) +
                            std::max<std::int64_t>(0LL, w.Hcal.chambers[pidx].gas_umol[2][us]);
                        ensure_zero_balance_seeded(w, gg_id, tx::ConservedQuantity::GasMicromoles,
                                                   static_cast<std::uint32_t>(s), s_tot);
                        ensure_zero_balance_seeded(w, ch_id, tx::ConservedQuantity::GasMicromoles,
                                                   static_cast<std::uint32_t>(s), ch_pre_s);
                        demote_flux.push_back(tx::FluxReceipt{
                            make_flux_tx(w, "ISLWE/FLUX/R4-GAS", ch_id), ch_id, gg_id, ch_id, w.Omega.now.ticks,
                            tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s), s_tot});
                    }
                }
                for (int y = 0; y < 3; ++y) {
                    for (int s = 0; s < 8; ++s) {
                        w.Hcal.chambers[pidx].gas_umol[static_cast<std::size_t>(y)][static_cast<std::size_t>(s)] +=
                            layer_sums[static_cast<std::size_t>(y)][static_cast<std::size_t>(s)];
                    }
                }
                auto other_it = w.Hcal.gas_grids.end();
                for (auto it = w.Hcal.gas_grids.begin(); it != w.Hcal.gas_grids.end(); ++it) {
                    if (it != git && it->second.active && it->second.parent_chamber_idx == pidx) {
                        other_it = it;
                        has_other_grid = true;
                        break;
                    }
                }
                if (grid_heat > 0LL) {
                    if (other_it != w.Hcal.gas_grids.end()) {
                        std::int64_t pre_other_heat = 0LL;
                        for (std::int64_t q : other_it->second.thermal_mJ) {
                            if (q > 0LL) pre_other_heat += q;
                        }
                        constexpr std::int64_t kCells = static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
                        const std::int64_t per = grid_heat / kCells;
                        const std::int64_t rem = grid_heat - per * kCells;
                        if (per > 0LL) {
                            for (std::int64_t& q : other_it->second.thermal_mJ)
                                q += per;
                        }
                        other_it->second.thermal_mJ[0] += rem;
                        const StableId other_id = gas_grid_flux_owner(other_it->first);
                        ensure_zero_balance_seeded(w, gg_id, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                                   grid_heat);
                        ensure_zero_balance_seeded(w, other_id, tx::ConservedQuantity::EnergyMilliJ,
                                                   kEnergySubtypeThermal, pre_other_heat);
                        demote_flux.push_back(tx::FluxReceipt{
                            make_flux_tx(w, "ISLWE/FLUX/R4-HEAT", other_id), other_id, gg_id, other_id,
                            w.Omega.now.ticks, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, grid_heat});
                    } else if (!ch_id.is_null()) {
                        auto& ch = w.Hcal.chambers[pidx];
                        const std::int64_t cap = chamber_gas_heat_capacity_mJ_per_mK(ch);
                        const std::int64_t t_clamped =
                            std::clamp<std::int64_t>(floor_div(grid_heat, cap), 1'000LL, 5'000'000LL);
                        ch.temperature_mK = static_cast<std::int32_t>(t_clamped);
                        ch.gas_heat_rem_mJ = std::clamp<std::int64_t>(grid_heat - cap * t_clamped, 0LL, cap - 1LL);
                        ensure_zero_balance_seeded(w, gg_id, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                                   grid_heat);
                        ensure_zero_balance_seeded(w, ch_id, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                                   0LL);
                        demote_flux.push_back(tx::FluxReceipt{
                            make_flux_tx(w, "ISLWE/FLUX/R4-HEAT", ch_id), ch_id, gg_id, ch_id, w.Omega.now.ticks,
                            tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, grid_heat});
                    }
                }
            }
            w.Hcal.gas_grids.erase(git);
            if (pidx < w.Hcal.chambers.size() && has_other_grid) {
                std::int64_t sum_q = 0LL;
                for (const auto& [cc, gg] : w.Hcal.gas_grids) {
                    (void)cc;
                    if (!gg.active || gg.parent_chamber_idx != pidx) continue;
                    for (std::int64_t q : gg.thermal_mJ) {
                        if (q > 0LL) sum_q += q;
                    }
                }
                if (sum_q > 0LL) {
                    auto& ch = w.Hcal.chambers[pidx];
                    const std::int64_t cap = chamber_gas_heat_capacity_mJ_per_mK(ch);
                    ch.temperature_mK = static_cast<std::int32_t>(
                        std::clamp<std::int64_t>(floor_div(sum_q, cap), 1'000LL, 5'000'000LL));
                    ch.gas_heat_rem_mJ = floor_mod(sum_q, cap);
                }
            }
        }
        commit_or_append_flux(w, demote_flux, nullptr);
        // Demote R3 -> R2/R1/R0: freeze fine 3D velocities on non-player entities in region while conserving stocks
        if (target_tier <= world::RealizationTier::R2) {
            for (auto& ent : w.E.entities) {
                if (ent.kind == world::EntityKind::Player) continue;
                const ChunkCoord3D ec{floor_div(ent.pos.x_mm, kChunkExtentMm), floor_div(ent.pos.y_mm, kChunkExtentMm),
                                      floor_div(ent.pos.z_mm, kChunkExtentMm)};
                if (ec == region) ent.vel_mm_s = Vec3Mm{};
            }
        }
        // Demote to R0: drop per-region derivable caches only (never authoritative state)
        if (target_tier == world::RealizationTier::R0) {
            w.Gcal.chunk_cache.erase(region);
            w.Phi.chunks.erase(region);
            w.M.chunks.erase(region);
            w.Psi.chunks.erase(region);
            w.S.chunks.erase(region);
        }
    }

    // 2. Recompute exact conserved stocks for this region across Hcal, Lambda, Xi, Theta
    std::int64_t water = 0;
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.chunk == region) water += ch.water_mL;
    }
    if (auto sit = w.Hcal.surge_grids.find(region); sit != w.Hcal.surge_grids.end()) {
        for (std::int64_t cm : sit->second.water_mL)
            water += cm;
    }
    std::int64_t bio = 0;
    if (auto it = w.Lambda.regions.find(region); it != w.Lambda.regions.end()) {
        for (std::int64_t m : it->second.biomass_mg)
            bio += m;
    }
    std::int64_t goods_g = 0;
    std::int64_t credits = 0;
    for (std::size_t hi = 0; hi < w.Xi.holds.size(); ++hi) {
        const auto& h = w.Xi.holds[hi];
        if (h.chunk == region) {
            goods_g += sum_hold_goods_g(h);
            credits += h.credits;
            for (const auto& jb : w.Xi.active_jobs) {
                if (jb.hold_index == hi) goods_g += jb.committed_input_mass_g;
            }
        }
    }
    for (const auto& cv : w.Xi.caravans) {
        if (cv.current_chunk == region && cv.good_id < 18u) {
            goods_g += cv.units * kGoods[cv.good_id].unit_mass_g;
        }
    }
    std::uint32_t arts = 0;
    for (const auto& a : w.Theta.artifacts) {
        if (a.current_chunk == region) ++arts;
    }

    rec.stock_water_mL = water;
    rec.stock_biomass_mg = bio;
    rec.stock_goods_g = goods_g;
    rec.stock_credits = credits;
    rec.artifact_count = arts;
    refresh_fidelity_channel(w);
}

bool verify_single_custodian_artifacts(const world::World& w) noexcept {
    const auto& arts = w.Theta.artifacts;
    for (std::size_t i = 0; i < arts.size(); ++i) {
        const auto& a = arts[i];
        if (a.artifact_id.is_null() || a.current_custodian.is_null()) return false;
        if (a.event_chain.empty()) return false;
        for (std::size_t j = 0; j < i; ++j) {
            if (arts[j].artifact_id == a.artifact_id) return false; // Duplicate artifact forbidden.
        }
        // Verify every event sequence in event_chain exists in Theta in strictly increasing order and starts with
        // ArtifactForged
        std::uint64_t prev_seq = 0;
        for (std::size_t k = 0; k < a.event_chain.size(); ++k) {
            const std::uint64_t seq = a.event_chain[k];
            if (seq == 0 || (k > 0 && seq <= prev_seq)) return false;
            prev_seq = seq;
            const world::WorldEvent* found = nullptr;
            for (const auto& ev : w.Theta.events) {
                if (ev.sequence == seq) {
                    found = &ev;
                    break;
                }
            }
            if (!found) return false;
            if (k == 0 && (found->type != world::WorldEventType::ArtifactForged || found->target_id != a.artifact_id)) {
                return false;
            }
        }
    }
    return true;
}

void step_world_tick(world::World& w, std::int64_t dt_ticks, JobSystem* jobs, TickStageTimings* stage_timings) {
    const auto now_fn = (stage_timings != nullptr) ? stage_timings->now_us : nullptr;
    auto stamp = [now_fn]() noexcept -> std::uint64_t { return (now_fn != nullptr) ? now_fn() : 0u; };
    auto record_stage = [stage_timings, now_fn](std::size_t idx, std::uint64_t t_start, std::uint64_t t_end) noexcept {
        if (now_fn != nullptr && t_end >= t_start) {
            stage_timings->stage_us[idx] += (t_end - t_start);
        }
    };
    ScopedDeterministicFp fp_guard;
#if defined(ISLWE_BUILD_DETERMINISM)
    if (!is_deterministic_fp_env_active()) {
        std::fprintf(stderr, "ISLWE_BUILD_DETERMINISM: non-deterministic FP state in step_world_tick\n");
        std::abort();
    }
#endif
    const world::WorldSnapshotHeader snap = w.snapshot_header();
    const WorldTime next_now = advance_world_time(snap.tick, WorldDuration{dt_ticks});
    const std::int32_t step_i32 = static_cast<std::int32_t>(std::clamp<std::int64_t>(dt_ticks, 0LL, 120'000'000LL));
    std::size_t pre_sdf_edits = 0u;
    for (const auto& [cc, vec] : w.Dcal.sdf_edits) {
        (void)cc;
        pre_sdf_edits += vec.size();
    }

    // Stage 1: Intake quantized due ScheduledEvents from Channel T (§4.2)
    std::uint64_t st_t0 = stamp();
    if (dt_ticks > 0LL) {
        const auto due_events = w.T.pop_due(next_now);
        for (const auto& ev : due_events) {
            if (ev.owner_id == w.Omega.world_id && ev.action_id == 1u) {
                (void)w.T.schedule(WorldTime{ev.due_tick.ticks + 240'000LL}, ev.phase, ev.priority, ev.owner_id,
                                   ev.action_id, ev.ordinal + 1ull);
            } else if (ev.owner_id == w.Omega.world_id && ev.action_id == 2u) {
                compact_closed_history_stubs(w, 6u);
                (void)w.T.schedule(WorldTime{ev.due_tick.ticks + 600'000LL}, ev.phase, ev.priority, ev.owner_id,
                                   ev.action_id, ev.ordinal + 1ull);
            }
        }
    }
    std::uint64_t st_t1 = stamp();
    record_stage(0u, st_t0, st_t1);

    // Stage 2: Sync EntityChannel SoA tables (Jolt R4 step attaches in Phase 5/7)
    for (std::size_t i = 0u; i < w.E.entities.size(); ++i) {
        w.E.sync_soa_at(i);
    }
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(1u, st_t0, st_t1);

    // Stage 3: Hoek-Brown / Voussoir structural evaluation BEFORE Hcal (§4.2)
    std::vector<world::StateProposal> tick_proposals;
    (void)structure::step_rock_mechanics(w, jobs, step_i32, &tick_proposals);
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(2u, st_t0, st_t1);

    // Stage 4: Portal / sluice / door / collapse / breach conductance update -> Hcal & Gamma_G (§4.2, 4.2-R1e)
    {
        constexpr std::uint16_t kCapWalk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
        constexpr std::uint16_t kCapFluid = static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
        constexpr std::uint16_t kCapMinecart = static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
        const std::size_t n_ch = w.Hcal.chambers.size();
        const std::size_t n_gn = w.Gamma.nodes.size();

        // Every change of a passage gives Gamma_N a new version, so that routes see it (§12.3).
        bool passages_changed = false;
        auto set_passage = [&](world::TopologyEdge& ge, bool blocked, std::uint16_t capabilities) noexcept {
            passages_changed = passages_changed || ge.blocked != blocked || ge.capabilities != capabilities;
            ge.blocked = blocked;
            ge.capabilities = capabilities;
        };
        auto edge_touches_chunk = [&](const world::TopologyEdge& ge, ChunkCoord3D cc) noexcept -> bool {
            return (ge.from < n_gn && w.Gamma.nodes[ge.from].chunk == cc) ||
                   (ge.to < n_gn && w.Gamma.nodes[ge.to].chunk == cc);
        };
        auto conduit_touches_chunk = [&](const world::HydroConduitEdge& cd, ChunkCoord3D cc) noexcept -> bool {
            return (cd.node_a < n_ch && w.Hcal.chambers[cd.node_a].chunk == cc) ||
                   (cd.node_b < n_ch && w.Hcal.chambers[cd.node_b].chunk == cc);
        };
        auto conduit_matches_gamma = [&](const world::HydroConduitEdge& cd,
                                         const world::TopologyEdge& ge) noexcept -> bool {
            if (cd.node_a >= n_ch || cd.node_b >= n_ch || ge.from >= n_gn || ge.to >= n_gn) return false;
            const ChunkCoord3D ca = w.Hcal.chambers[cd.node_a].chunk;
            const ChunkCoord3D cb = w.Hcal.chambers[cd.node_b].chunk;
            const ChunkCoord3D ga = w.Gamma.nodes[ge.from].chunk;
            const ChunkCoord3D gb = w.Gamma.nodes[ge.to].chunk;
            return (ca == ga && cb == gb) || (ca == gb && cb == ga);
        };

        // 4a. Sync Dcal.sluice_apertures -> Hcal.conduits & matching Gamma_G Fluid capability bit
        for (std::size_t ei = 0u; ei < w.Hcal.conduits.size(); ++ei) {
            auto& edge = w.Hcal.conduits[ei];
            if (edge.model == world::HydraulicEdgeModelId::SluiceGate) {
                const StableId sid{0x5101CEull, static_cast<std::uint64_t>(ei)};
                if (auto it = w.Dcal.sluice_apertures.find(sid); it != w.Dcal.sluice_apertures.end()) {
                    edge.aperture_u16 = it->second;
                }
                for (auto& ge : w.Gamma.edges) {
                    if (!conduit_matches_gamma(edge, ge)) continue;
                    if (edge.aperture_u16 > 0u) {
                        set_passage(ge, ge.blocked, static_cast<std::uint16_t>(ge.capabilities | kCapFluid));
                    } else {
                        set_passage(ge, ge.blocked, static_cast<std::uint16_t>(ge.capabilities & ~kCapFluid));
                    }
                }
            }
        }

        // 4b. Sync Dcal.door_states -> Gamma_G edges & non-sluice/non-Darcy Hcal.conduits
        if (!w.Dcal.door_states.empty()) {
            for (std::size_t gi = 0u; gi < w.Gamma.edges.size(); ++gi) {
                auto& ge = w.Gamma.edges[gi];
                bool matched = false;
                bool open_val = ge.door_open;
                const StableId edge_door_id{0xD002ED6Eull, static_cast<std::uint64_t>(gi)};
                if (auto it = w.Dcal.door_states.find(edge_door_id); it != w.Dcal.door_states.end()) {
                    matched = true;
                    open_val = it->second;
                }
                if (!matched && ge.from < n_gn) {
                    if (auto it = w.Dcal.door_states.find(w.Gamma.nodes[ge.from].id); it != w.Dcal.door_states.end()) {
                        matched = true;
                        open_val = it->second;
                    }
                }
                if (!matched && ge.to < n_gn) {
                    if (auto it = w.Dcal.door_states.find(w.Gamma.nodes[ge.to].id); it != w.Dcal.door_states.end()) {
                        matched = true;
                        open_val = it->second;
                    }
                }
                if (!matched && ge.has_door) {
                    for (const auto& ent : w.E.entities) {
                        auto it = w.Dcal.door_states.find(ent.id);
                        if (it == w.Dcal.door_states.end()) continue;
                        const ChunkCoord3D ec{floor_div(ent.pos.x_mm, kChunkExtentMm),
                                              floor_div(ent.pos.y_mm, kChunkExtentMm),
                                              floor_div(ent.pos.z_mm, kChunkExtentMm)};
                        if (edge_touches_chunk(ge, ec)) {
                            matched = true;
                            open_val = it->second;
                            break;
                        }
                    }
                }
                if (!matched) continue;
                passages_changed = passages_changed || !ge.has_door || ge.door_open != open_val;
                ge.has_door = true;
                ge.door_open = open_val;
                if (open_val) {
                    set_passage(ge, false, static_cast<std::uint16_t>(ge.capabilities | kCapWalk | kCapFluid));
                } else {
                    set_passage(ge, true, static_cast<std::uint16_t>(ge.capabilities & ~(kCapWalk | kCapFluid)));
                }
                for (auto& cd : w.Hcal.conduits) {
                    if (cd.model == world::HydraulicEdgeModelId::SluiceGate ||
                        cd.model == world::HydraulicEdgeModelId::DarcySeepage) {
                        continue;
                    }
                    if (conduit_matches_gamma(cd, ge)) {
                        cd.aperture_u16 = open_val ? 65535u : 0u;
                    }
                }
            }
        }

        // 4c. Collapsed Rho.spans block incident Gamma_G edges & choke incident non-Darcy Hcal.conduits
        for (const auto& sp : w.Rho.spans) {
            if (!sp.collapsed) continue;
            for (auto& ge : w.Gamma.edges) {
                if (!edge_touches_chunk(ge, sp.chunk)) continue;
                set_passage(ge, true, static_cast<std::uint16_t>(ge.capabilities & ~(kCapWalk | kCapMinecart)));
            }
            for (auto& cd : w.Hcal.conduits) {
                if (cd.model == world::HydraulicEdgeModelId::DarcySeepage) continue;
                if (conduit_touches_chunk(cd, sp.chunk)) {
                    cd.aperture_u16 = std::min<std::uint16_t>(cd.aperture_u16, 6'554u); // ~10% residual seepage opening
                }
            }
        }

        // 4d. Live mining breaches (Dcal.sdf_edits with tick > 0) breach DarcySeepage & open Gamma_G fluid links
        for (const auto& [cc, edits] : w.Dcal.sdf_edits) {
            bool has_live_carve = false;
            for (const auto& ed : edits) {
                if (ed.tick <= 0) continue;
                if (ed.kind == geometry::SdfEditKind::CarveSphere || ed.kind == geometry::SdfEditKind::CarveBox) {
                    has_live_carve = true;
                    break;
                }
            }
            if (!has_live_carve) continue;
            for (auto& cd : w.Hcal.conduits) {
                if (cd.model == world::HydraulicEdgeModelId::DarcySeepage && conduit_touches_chunk(cd, cc)) {
                    cd.model = world::HydraulicEdgeModelId::SubmergedOrifice;
                    cd.conductance = std::max<std::int64_t>(120LL, cd.conductance * 4LL);
                    cd.air_conductance = std::max<std::int64_t>(40LL, cd.air_conductance);
                    cd.aperture_u16 = 65535u;
                }
            }
            for (auto& ge : w.Gamma.edges) {
                if (!edge_touches_chunk(ge, cc)) continue;
                if (ge.has_door && !ge.door_open) continue;
                bool chunk_collapsed = false;
                for (const auto& sp : w.Rho.spans) {
                    if (sp.collapsed && edge_touches_chunk(ge, sp.chunk)) {
                        chunk_collapsed = true;
                        break;
                    }
                }
                if (chunk_collapsed) continue;
                set_passage(ge, false, static_cast<std::uint16_t>(ge.capabilities | kCapFluid));
            }
        }
        if (passages_changed) ++w.N.version;
    }
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(3u, st_t0, st_t1);

    // Stage 5: Coupled HydroGraph + FlashFloodGrid (F0-F2 authoritative hydrology) -> Hcal + FluxReceipts
    std::vector<tx::FluxReceipt> tick_flux;
    step_hydrology(w, step_i32, &tick_flux);
    step_flash_flood_grids(w, step_i32, jobs, &tick_flux);
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(4u, st_t0, st_t1);

    // Stage 6: Coupled AMD / freeze-thaw / 3-zone & SpatialGasGrid buoyancy / fire-deflagration / wall conduction
    step_acid_mine_drainage(w, step_i32, jobs, &tick_flux);
    step_freeze_thaw_phase_coupling(w, step_i32, jobs, &tick_flux);
    step_three_zone_gases_and_wind(w, step_i32, jobs, &tick_flux);
    step_spatial_gas_grids(w, step_i32, jobs, &tick_flux);
    (void)step_fire_and_deflagration(w, step_i32, &tick_flux);
    step_thermal_conduction(w, step_i32, jobs, &tick_flux);
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(5u, st_t0, st_t1);

    // Stage 7: Ecology (Lambda), Economy (Xi) -> FluxReceipts, Epistemic Rumors (Kappa), Expeditions (Sigma)
    step_ecology(w, step_i32, jobs, &tick_flux);
    step_economy(w, step_i32, &tick_flux);
    step_epistemic_rumors(w, dt_ticks);
    (void)step_expeditions_and_rescues_at(w, next_now);
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(6u, st_t0, st_t1);

    // Stage 8: Cross-subsystem proposal barrier + UPGX/FluxReceipt zero-sum gate -> Atomic Epoch Publish (§4.2)
    w.Rho.last_tick_accepted_proposals = 0u;
    w.Rho.last_tick_rejected_proposals = 0u;
    if (!tick_proposals.empty()) {
        const auto resolved = world::resolve_proposals_deterministic(std::move(tick_proposals));
        w.Rho.last_tick_accepted_proposals = static_cast<std::uint64_t>(resolved.accepted.size());
        w.Rho.last_tick_rejected_proposals = static_cast<std::uint64_t>(resolved.rejected.size());
        structure::apply_accepted_roof_collapse_proposals(w, resolved.accepted, nullptr, /*bump_epochs=*/false);
    }
    if (!tick_flux.empty()) {
        const auto gate_res = w.flux_gate.commit_batch(tick_flux, w.flux_gate.revision(), 0u);
        auto upgx_res = tx::serialize_upgx_batch(tick_flux);
#if defined(ISLWE_BUILD_DETERMINISM)
        if (!gate_res.has_value() || !upgx_res.has_value()) {
            std::fprintf(stderr, "ISLWE_BUILD_DETERMINISM: Stage-8 ConservationGate/UPGX failure: %s\n",
                         !gate_res ? gate_res.error().message.c_str() : upgx_res.error().message.c_str());
            if (!gate_res.has_value()) {
                for (const auto& r : tick_flux) {
                    if (r.from_owner.is_null()) continue;
                    const std::int64_t bal = w.flux_gate.balance(r.from_owner, r.quantity, r.subtype_id);
                    if (bal < r.amount) {
                        std::fprintf(stderr,
                                     "  first insufficient receipt: qty=%u subtype=%u from_owner=%016llx:%016llx "
                                     "amount=%lld balance=%lld\n",
                                     static_cast<unsigned>(r.quantity), static_cast<unsigned>(r.subtype_id),
                                     static_cast<unsigned long long>(r.from_owner.hi),
                                     static_cast<unsigned long long>(r.from_owner.lo), static_cast<long long>(r.amount),
                                     static_cast<long long>(bal));
                        break;
                    }
                }
            }
            std::abort();
        }
#endif
        if (gate_res.has_value() && upgx_res.has_value()) {
            w.last_upgx_batch = std::move(*upgx_res);
        }
    }

    w.Omega.now = next_now;
    ++w.Omega.snapshot.world_rev;
    ++w.Omega.snapshot.env_epoch;
    ++w.Omega.snapshot.phys_epoch;
    w.Omega.snapshot.tick = w.Omega.now;

    std::size_t post_sdf_edits = 0u;
    for (const auto& [cc, vec] : w.Dcal.sdf_edits) {
        (void)cc;
        post_sdf_edits += vec.size();
    }
    if (post_sdf_edits != pre_sdf_edits) {
        ++w.Omega.snapshot.geom_rev;
        ++w.N.version;
    }
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(7u, st_t0, st_t1);

    // Stage 9: Derived fidelity & cache refresh
    refresh_fidelity_channel(w);
    st_t0 = st_t1;
    st_t1 = stamp();
    record_stage(8u, st_t0, st_t1);
#if defined(ISLWE_BUILD_DETERMINISM)
    if ((w.Omega.now.ticks % (kEnvStepTicks20Hz * 20LL)) == 0LL) {
        const std::uint64_t th0 = stamp();
        const auto h1 = w.compute_authoritative_hash();
        const auto h2 = w.compute_authoritative_hash();
        const std::uint64_t th1 = stamp();
        if (now_fn != nullptr) {
            if (th1 >= th0) stage_timings->determinism_hash_us += (th1 - th0);
            ++stage_timings->determinism_hash_calls;
        }
        if (h1 != h2) {
            std::fprintf(stderr, "ISLWE_BUILD_DETERMINISM: unstable authoritative hash in step_world_tick\n");
            std::abort();
        }
    }
#endif
}

void apply_recorded_command(world::World& w, const RecordedCommand& cmd) {
    if (cmd.command_type == "craft") {
        if (cmd.arg0 >= 0 && cmd.arg1 >= 0) {
            (void)execute_recipe(w, static_cast<std::size_t>(cmd.arg0), static_cast<std::uint8_t>(cmd.arg1));
        }
    } else if (cmd.command_type == "sluice") {
        if (cmd.arg0 >= 0 && static_cast<std::size_t>(cmd.arg0) < w.Hcal.conduits.size()) {
            const StableId sluice_id{0x5101CEull, static_cast<std::uint64_t>(cmd.arg0)};
            if (is_hard_locked(w, "sluice.locked", sluice_id)) return;
            auto& edge = w.Hcal.conduits[static_cast<std::size_t>(cmd.arg0)];
            const std::uint16_t prev_ap = edge.aperture_u16;
            const auto ap = static_cast<std::uint16_t>(std::clamp<std::int64_t>(cmd.arg1, 0LL, 65535LL));
            edge.aperture_u16 = ap;
            w.Dcal.sluice_apertures[sluice_id] = ap;
            // Opening a sluice gate with water head difference triggers a conserved FlashFloodGrid surge (AP4-A1)
            if (ap > prev_ap && edge.node_a < w.Hcal.chambers.size() && edge.node_b < w.Hcal.chambers.size()) {
                const auto& ca = w.Hcal.chambers[edge.node_a];
                const auto& cb = w.Hcal.chambers[edge.node_b];
                auto level_mm = [](const world::HydroChamberNode& c) noexcept -> std::int64_t {
                    if (c.capacity_mL <= 0) return c.floor_y_mm;
                    const std::int64_t h = std::max<std::int64_t>(1000LL, c.ceil_y_mm - c.floor_y_mm);
                    const WideInt128 num =
                        wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, c.water_mL)),
                                     static_cast<std::uint64_t>(h));
                    return c.floor_y_mm +
                           std::min(h,
                                    static_cast<std::int64_t>(
                                        wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(c.capacity_mL))).lo));
                };
                const std::int64_t dh = level_mm(ca) - level_mm(cb);
                if (dh > 350LL || dh < -350LL) {
                    const std::uint32_t donor_i = (dh > 0) ? edge.node_a : edge.node_b;
                    const std::uint32_t recv_i = (dh > 0) ? edge.node_b : edge.node_a;
                    const std::int64_t surge_mL =
                        std::min<std::int64_t>(w.Hcal.chambers[donor_i].water_mL / 10LL, 250'000LL);
                    if (surge_mL > 0) {
                        (void)inject_flash_flood_surge(w, donor_i, w.Hcal.chambers[recv_i].chunk, 16, 16, surge_mL,
                                                       recv_i);
                    }
                }
            }
        }
    } else if (cmd.command_type == "excavate") {
        if (is_hard_locked(w, "chunk.excavation.locked", chunk_lock_scope_id(cmd.chunk))) return;
        const std::int32_t rad_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3 > 0 ? cmd.arg3 : 1200LL, 128LL, 8000LL));
        w.Dcal.sdf_edits[cmd.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                                     Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2}, Vec3Mm{},
                                                                     rad_mm, 0, 0, w.Omega.now.ticks});
        structure::degrade_span_from_excavation(w, cmd.chunk, rad_mm);
        // If excavation breaches adjacent water-filled chamber with dh > 0.35 m, inject conserved surge (AP4-A1)
        const std::int64_t breach_y_mm = cmd.chunk.y * kChunkExtentMm + cmd.arg1;
        for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
            const auto& ch = w.Hcal.chambers[ci];
            if (ch.water_mL <= 0 || ch.capacity_mL <= 0) continue;
            const std::int64_t dist_c =
                std::max({std::llabs(ch.chunk.x - cmd.chunk.x), std::llabs(ch.chunk.y - cmd.chunk.y),
                          std::llabs(ch.chunk.z - cmd.chunk.z)});
            if (dist_c > 1) continue;
            const std::int64_t h_span = std::max<std::int64_t>(1000LL, ch.ceil_y_mm - ch.floor_y_mm);
            const WideInt128 num =
                wide_mul_u64(static_cast<std::uint64_t>(ch.water_mL), static_cast<std::uint64_t>(h_span));
            const std::int64_t wy_mm =
                ch.floor_y_mm +
                std::min(h_span, static_cast<std::int64_t>(
                                     wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(ch.capacity_mL))).lo));
            if (wy_mm - breach_y_mm > 350LL) {
                const std::int64_t surge_mL = std::min<std::int64_t>(ch.water_mL / 16LL, 180'000LL);
                if (surge_mL > 0) {
                    const int gx = std::clamp(static_cast<int>(cmd.arg0 / 1024LL), 0, 31);
                    const int gz = std::clamp(static_cast<int>(cmd.arg2 / 1024LL), 0, 31);
                    (void)inject_flash_flood_surge(w, ci, cmd.chunk, gx, gz, surge_mL, ci);
                    break;
                }
            }
        }
    } else if (cmd.command_type == "set_tier") {
        const auto tier = static_cast<world::RealizationTier>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 4LL));
        transition_region_tier(w, cmd.chunk, tier);
    } else if (cmd.command_type == "enable_grids") {
        const std::uint32_t parent_ch = (cmd.arg0 >= 0 && static_cast<std::size_t>(cmd.arg0) < w.Hcal.chambers.size())
                                            ? static_cast<std::uint32_t>(cmd.arg0)
                                            : 0u;
        (void)enable_spatial_gas_grid(w, cmd.chunk, parent_ch, static_cast<std::int32_t>(cmd.arg1),
                                      static_cast<std::int32_t>(cmd.arg2));
        if (cmd.arg3 != 0) {
            (void)enable_coupled_surge_grid(w, cmd.chunk, parent_ch);
        }
    } else if (cmd.command_type == "blaze") {
        const StableId bid = derive_stable_id(w.Omega.world_key, "ISLWE/REPLAY/BLAZE", w.Omega.master_seed,
                                              static_cast<std::uint32_t>(w.Dcal.chalk_blazes.size() + 1u));
        w.Dcal.chalk_blazes.push_back(world::ChalkBlaze{bid, cmd.chunk, Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2},
                                                        cmd.tag.empty() ? std::string("ARROW_N") : cmd.tag,
                                                        w.Omega.now.ticks});
    } else if (cmd.command_type == "player_state") {
        world::EntityRecord* p_ent = nullptr;
        for (auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                p_ent = &ent;
                break;
            }
        }
        if (!p_ent) {
            if (w.E.spawn(world::EntityRecord{StableId{1, 1}, world::EntityKind::Player, "player"}).has_value()) {
                p_ent = w.E.find_mut(StableId{1, 1});
            }
        }
        if (p_ent) {
            p_ent->pos = QuantizedWorldPoint{cmd.arg0, cmd.arg1, cmd.arg2};
            p_ent->posture = static_cast<std::uint8_t>(cmd.arg3 & 0xFF);
            p_ent->lantern_lit = ((cmd.arg3 >> 8) & 1LL) != 0;
            const std::int64_t hp_packed = (cmd.arg3 >> 16);
            if (hp_packed > 0) {
                p_ent->health_hp = static_cast<std::int32_t>(std::clamp<std::int64_t>(hp_packed, 0LL, 100LL));
            }
            w.E.sync_from_entities();
        }
    } else if (cmd.command_type == "surge") {
        if (cmd.arg0 >= 0) {
            const std::uint32_t donor_idx = static_cast<std::uint32_t>(cmd.arg0);
            std::uint32_t sump_idx = donor_idx;
            if (auto sit = w.Hcal.surge_grids.find(cmd.chunk);
                sit != w.Hcal.surge_grids.end() && sit->second.target_sump_node < w.Hcal.chambers.size()) {
                sump_idx = sit->second.target_sump_node;
            } else {
                for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
                    if (w.Hcal.chambers[ci].chunk == cmd.chunk) {
                        sump_idx = ci;
                        break;
                    }
                }
            }
            (void)inject_flash_flood_surge(w, donor_idx, cmd.chunk, static_cast<int>(cmd.arg1),
                                           static_cast<int>(cmd.arg2), cmd.arg3, sump_idx);
        }
    } else if (cmd.command_type == "aquifer_flood") {
        if (cmd.arg0 >= 0 && cmd.arg1 >= 0) {
            (void)trigger_aquifer_flood(w, static_cast<std::uint32_t>(cmd.arg0), cmd.chunk, cmd.arg2,
                                        static_cast<std::uint32_t>(cmd.arg1));
        }
    } else if (cmd.command_type == "trap_expedition") {
        if (cmd.arg0 >= 0 && static_cast<std::size_t>(cmd.arg0) < w.Sigma.expeditions.size()) {
            w.Sigma.expeditions[static_cast<std::size_t>(cmd.arg0)].trapped = true;
        }
    } else if (cmd.command_type == "sync_chunk") {
        const ChunkCoord3D c = cmd.chunk;
        auto chunk_scope_bytes = [](ChunkCoord3D nc) noexcept -> std::array<std::uint8_t, 24> {
            std::array<std::uint8_t, 24> buf{};
            encode_u64_le(buf.data() + 0, static_cast<std::uint64_t>(nc.x));
            encode_u64_le(buf.data() + 8, static_cast<std::uint64_t>(nc.y));
            encode_u64_le(buf.data() + 16, static_cast<std::uint64_t>(nc.z));
            return buf;
        };
        const auto scope = chunk_scope_bytes(c);
        const std::uint64_t flags = static_cast<std::uint64_t>(cmd.arg3);
        const std::uint32_t anchor_kind = static_cast<std::uint32_t>((flags >> 11u) & 3u);
        generation::geology::GeologyContext gctx{};
        gctx.world_key = w.Omega.world_key;
        gctx.geothermal_bias_mK_per_m = w.Omega.rules.identity.geothermal_bias_mK_per_m;
        gctx.karst_solubility_scale_u16 = w.Omega.rules.identity.karst_solubility_scale_u16;
        gctx.ore_richness_u16 = w.Omega.rules.identity.ore_richness_u16;
        auto wp = chunk_to_world_center(MacroCoord{}, c);
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        const bool has_water = ((flags >> 6u) & 1u) != 0u;
        const bool has_grammar_flag = ((flags >> 14u) & 1u) != 0u;
        const auto grammar_hev = static_cast<generation::constructed::HistoricalMotifEvent>(
            std::min<std::uint64_t>((flags >> 15u) & 0x7ull, 5ull));
        const auto grammar_culture =
            static_cast<world::CultureId>(std::min<std::uint64_t>((flags >> 18u) & 0x3ull, 2ull));
        auto run_sync_grammar = [&](generation::constructed::CulturalProgramKind prog) {
            if (!has_grammar_flag) return;
            using namespace generation::constructed;
            GrammarSiteContext gsite{};
            gsite.world_key = w.Omega.world_key;
            gsite.world_id = w.Omega.world_id;
            gsite.chunk = c;
            gsite.origin_mm = Vec3Mm{c.x * kChunkExtentMm + 16'384LL, c.y * kChunkExtentMm + 22'000LL,
                                     c.z * kChunkExtentMm + 16'384LL};
            gsite.culture = grammar_culture;
            gsite.depth_regime =
                static_cast<generation::geology::DepthRegime>(std::clamp<int>(static_cast<int>(geo.regime), 0, 5));
            gsite.rock_id = static_cast<std::uint8_t>(std::clamp<std::int32_t>(geo.rock_id, 1, 12));
            gsite.rock_gsi = std::clamp<std::int32_t>(geo.effective_gsi, 15, 90);
            gsite.slope_q16 = 12'000;
            gsite.water_state = has_water ? 0x02u : 0x01u;
            gsite.has_ventilation = true;
            gsite.tech_tier = 3u;
            gsite.epoch = 1u;
            auto gr = expand_attributed_grammar(gsite, prog, builtin_motif_catalog(), w.H, w.A, 1u, 1u, SolveBudget{});
            if (gr.has_value()) {
                (void)commit_constraint_proposals(gr->constraint_report, w, false);
                if (!gr->nodes.empty()) {
                    const auto& catalog = builtin_motif_catalog();
                    const MotifDefinition* root_def = &catalog[0];
                    for (const auto& def : catalog) {
                        if (def.id == gr->nodes[0].motif.motif_id) {
                            root_def = &def;
                            break;
                        }
                    }
                    (void)apply_historical_motif_event(gr->nodes[0].motif, *root_def, grammar_hev, gsite.epoch + 1u, &w,
                                                       c);
                }
            }
        };
        if (anchor_kind == 1u) {
            // Reserve all terraced CityPlanV3 district anchors directly into authoritative World::A (§10.3)
            const StableId plot0_id = derive_stable_id(w.Omega.world_key, "ISLWE/SETTLEMENT/PLOT", scope, 0u);
            bool settlement_present = false;
            for (const auto& a : w.A.anchors) {
                if (a.id == plot0_id) {
                    settlement_present = true;
                    break;
                }
            }
            if (!settlement_present) {
                const std::int64_t ox = c.x * kChunkExtentMm;
                const std::int64_t oy = c.y * kChunkExtentMm;
                const std::int64_t oz = c.z * kChunkExtentMm;
                const bool has_w = ((flags >> 6u) & 1u) != 0u;
                const bool e_open = ((flags >> 1u) & 1u) != 0u;
                const bool w_open = ((flags >> 0u) & 1u) != 0u;
                const Vec3Mm rdir = (w_open && e_open) ? Vec3Mm{65536, 0, 0} : Vec3Mm{0, 0, 65536};
                const std::int64_t base_floor_mm = (cmd.arg0 > oy) ? cmd.arg0 : (oy + 8'600LL);
                generation::constructed::SettlementGrowthContext gctx_s{};
                gctx_s.district_envelope_mm = AabbMm{Vec3Mm{ox + 4'200LL, base_floor_mm, oz + 4'200LL},
                                                     Vec3Mm{ox + 28'568LL, base_floor_mm + 9'600LL, oz + 28'568LL}};
                gctx_s.enable_terracing = true;
                const auto city = generation::constructed::grow_settlement_epochs(
                    w.Omega.world_key, w.Omega.world_id, c, Vec3Mm{ox, oy, oz}, world::CultureId::Delver, w.A, 8u,
                    has_w, has_w ? 4'500 : 0, rdir, &gctx_s);
                (void)city;
                run_sync_grammar(generation::constructed::CulturalProgramKind::SubterraneanHold);
            }
        } else if (anchor_kind != 0u) {
            const StableId aid = derive_stable_id(w.Omega.world_key, "ANCHOR_CHUNK", scope, 0u);
            bool present = false;
            for (const auto& a : w.A.anchors) {
                if (a.id == aid) {
                    present = true;
                    break;
                }
            }
            if (!present) {
                world::SpatialAnchor anc{};
                anc.id = aid;
                anc.kind = (anchor_kind == 2u) ? "dungeon" : "mine";
                anc.bounds = AabbMm{
                    Vec3Mm{c.x * kChunkExtentMm + 2000LL, c.y * kChunkExtentMm + 2000LL, c.z * kChunkExtentMm + 2000LL},
                    Vec3Mm{(c.x + 1) * kChunkExtentMm - 2000LL, c.y * kChunkExtentMm + 18'000LL,
                           (c.z + 1) * kChunkExtentMm - 2000LL}};
                anc.priority = 120u;
                (void)w.A.try_reserve(anc);

                const auto prog =
                    (anchor_kind == 2u)
                        ? ((geo.effective_gsi >= 55) ? generation::constructed::CulturalProgramKind::WardenFortress
                                                     : generation::constructed::CulturalProgramKind::BurialCatacomb)
                        : generation::constructed::CulturalProgramKind::MiningColony;
                run_sync_grammar(prog);
            }
        }
        const std::uint64_t a2 = static_cast<std::uint64_t>(cmd.arg2);
        const std::int64_t rad_mm =
            std::clamp<std::int64_t>(static_cast<std::int64_t>(a2 & 0xFFFFFFFFull), 4000LL, 14000LL);
        const std::int32_t span_mm = static_cast<std::int32_t>(
            std::clamp<std::int64_t>(static_cast<std::int64_t>((a2 >> 32u) & 0xFFFFFFFFull), 5200LL, 9200LL));
        const bool is_sealed_siphon = ((flags >> 7u) & 1u) != 0u;
        const bool gas_hazard = ((flags >> 8u) & 1u) != 0u;
        const bool is_delver_mine = ((flags >> 9u) & 1u) != 0u;
        const bool has_brazier_fire = ((flags >> 10u) & 1u) != 0u;

        std::uint32_t ch_idx = 0xFFFFFFFFu;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++i) {
            if (w.Hcal.chambers[i].chunk == c) {
                ch_idx = i;
                break;
            }
        }
        if (ch_idx == 0xFFFFFFFFu) {
            const std::int64_t floor_mm = cmd.arg0;
            const std::int64_t ceil_mm = std::max<std::int64_t>(floor_mm + 4500LL, cmd.arg1);
            const std::int64_t fill_q16 = has_water ? 24576LL : 0LL;
            auto ch = generation::hydrology::make_hydro_chamber(w.Omega.world_key, c, floor_mm, ceil_mm, rad_mm,
                                                                fill_q16, is_sealed_siphon, geo);
            if (gas_hazard || is_delver_mine) {
                const std::int64_t z0_tot = ch.gas_umol[0][0] + ch.gas_umol[0][1] + ch.gas_umol[0][2];
                const std::int64_t z2_tot = ch.gas_umol[2][0] + ch.gas_umol[2][1] + ch.gas_umol[2][2];
                if (gas_hazard) {
                    const std::int64_t o2_drop = (z0_tot * 88LL) / 1000LL;
                    ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] = std::max<std::int64_t>(
                        0LL, ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] - o2_drop);
                    ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CO2)] += (z0_tot * 58LL) / 1000LL;
                    ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] += (z2_tot * 64LL) / 1000LL;
                    ch.gas_umol[1][static_cast<std::size_t>(world::GasSpecies::CH4)] += (z2_tot * 24LL) / 1000LL;
                } else {
                    ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CO2)] += (z0_tot * 18LL) / 1000LL;
                    ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] += (z2_tot * 26LL) / 1000LL;
                    ch.gas_umol[1][static_cast<std::size_t>(world::GasSpecies::CH4)] += (z2_tot * 11LL) / 1000LL;
                }
            }
            ch_idx = static_cast<std::uint32_t>(w.Hcal.chambers.size());
            w.Hcal.chambers.push_back(ch);

            const std::array<ChunkCoord3D, 6> nb_coords = {{{c.x - 1, c.y, c.z},
                                                            {c.x + 1, c.y, c.z},
                                                            {c.x, c.y - 1, c.z},
                                                            {c.x, c.y + 1, c.z},
                                                            {c.x, c.y, c.z - 1},
                                                            {c.x, c.y, c.z + 1}}};
            for (std::size_t pi = 0; pi < 6u; ++pi) {
                if (((flags >> pi) & 1u) == 0u) continue;
                const ChunkCoord3D nb_c = nb_coords[pi];
                for (std::uint32_t j = 0; j < ch_idx; ++j) {
                    if (w.Hcal.chambers[j].chunk != nb_c) continue;
                    bool dup = false;
                    for (const auto& cd : w.Hcal.conduits) {
                        if ((cd.node_a == ch_idx && cd.node_b == j) || (cd.node_a == j && cd.node_b == ch_idx)) {
                            dup = true;
                            break;
                        }
                    }
                    if (!dup) {
                        world::HydroConduitEdge edge{};
                        edge.node_a = j;
                        edge.node_b = ch_idx;
                        edge.model = (has_water && w.Hcal.chambers[j].water_mL > 0)
                                         ? world::HydraulicEdgeModelId::SluiceGate
                                         : world::HydraulicEdgeModelId::FreeSurfaceWeir;
                        edge.crest_y_mm = std::max(w.Hcal.chambers[j].floor_y_mm, ch.floor_y_mm) + 400LL;
                        edge.conductance = 160;
                        edge.aperture_u16 = (edge.model == world::HydraulicEdgeModelId::SluiceGate) ? 32768u : 65535u;
                        edge.air_conductance = 110;
                        w.Hcal.conduits.push_back(edge);
                    }
                    break;
                }
            }
        }

        bool has_span = false;
        for (const auto& sp : w.Rho.spans) {
            if (sp.chunk == c) {
                has_span = true;
                break;
            }
        }
        if (!has_span) {
            const auto& ru = generation::geology::rock_unit_by_id(geo.rock_id);
            world::StructuralSpan sp{};
            sp.id = derive_stable_id(w.Omega.world_key, "RHO_SPAN", scope, 0u);
            sp.chunk = c;
            const std::int64_t hub_lx_mm = static_cast<std::int64_t>((flags >> 29u) & 0xFFFFu) * 10LL;
            const std::int64_t hub_lz_mm = static_cast<std::int64_t>((flags >> 45u) & 0xFFFFu) * 10LL;
            sp.center_mm = Vec3Mm{c.x * kChunkExtentMm + (hub_lx_mm > 0 ? hub_lx_mm : 16384LL), cmd.arg0 + 4000LL,
                                  c.z * kChunkExtentMm + (hub_lz_mm > 0 ? hub_lz_mm : 16384LL)};
            sp.rock_unit_id = geo.rock_id;
            sp.gsi = geo.effective_gsi;
            sp.sigma_ci_mpa = ru.sigma_ci_mpa;
            sp.density_kg_m3 = ru.density_kg_m3;
            sp.span_mm = span_mm;
            sp.arch_thickness_mm = std::clamp<std::int32_t>(
                std::min<std::int32_t>(2'400 + (geo.stratum_thickness_mm - 24'000) / 20, geo.stratum_thickness_mm), 600,
                3'200);
            sp.shoring_support_mm = is_delver_mine ? 1'200 : 600;
            const std::int64_t depth_mm = std::max<std::int64_t>(0LL, -sp.center_mm.y);
            sp.depth_m = static_cast<std::int32_t>(std::max<std::int64_t>(80LL, depth_mm / 1000LL));
            sp.principal_stress_s1_q16 = geo.province.stress.sigma_1_q16;
            sp.principal_stress_s2_q16 = geo.province.stress.sigma_2_q16;
            sp.principal_stress_s3_q16 = geo.province.stress.sigma_3_q16;
            sp.principal_stress_azimuth_q16 = geo.province.stress.azimuth_q16;
            sp.span_azimuth_q16 =
                static_cast<std::int32_t>((static_cast<std::int64_t>(geo.province.fabric_axis) * math::kPiQ16) / 3LL);
            sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
            w.Rho.spans.push_back(sp);
        }

        // Register active fault strain tracker when chunk intersects a dipping fault damage zone (§5.3, AP3-A1)
        if (geo.fault.present && geo.fault.in_damage_zone) {
            bool has_fs = false;
            for (const auto& fs : w.Rho.fault_strains) {
                if (fs.fault_id == geo.fault.fault_id) {
                    has_fs = true;
                    break;
                }
            }
            if (!has_fs) {
                world::FaultStrainState fs{};
                fs.fault_id = geo.fault.fault_id;
                fs.chunk = c;
                fs.accumulated_strain_q16 = 0;
                fs.threshold_q16 = 65536LL;
                fs.last_tremor_tick = -1;
                w.Rho.fault_strains.push_back(fs);
            }
        }

        if (has_brazier_fire && ch_idx < w.Hcal.chambers.size()) {
            const StableId fid = derive_stable_id(w.Omega.world_key, "RHO_BRAZIER", scope, 0u);
            bool has_fire = false;
            for (const auto& f : w.Rho.fires) {
                if (f.id == fid) {
                    has_fire = true;
                    break;
                }
            }
            if (!has_fire) {
                world::ActiveFire bf{};
                bf.id = fid;
                bf.chamber_index = ch_idx;
                bf.gas_zone = 1u;
                bf.fuel_g = 240'000;
                bf.temperature_mK = 740'000; // Contained iron floor brazier (< 900 K, never burns roof shoring, 2.7)
                bf.shielded_safety_lamp = false;
                bf.active = true;
                w.Rho.fires.push_back(bf);
            }
        }
    } else if (cmd.command_type == "player_lamp") {
        if (!w.Hcal.chambers.empty()) {
            std::uint32_t ch_idx = 0u;
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++i) {
                if (w.Hcal.chambers[i].chunk == cmd.chunk) {
                    ch_idx = i;
                    break;
                }
            }
            constexpr StableId kPlayerLampFireId{0xDA710001ull, 1ull};
            world::ActiveFire* lf = nullptr;
            for (auto& f : w.Rho.fires) {
                if (f.id == kPlayerLampFireId) {
                    lf = &f;
                    break;
                }
            }
            if (!lf) {
                w.Rho.fires.push_back(world::ActiveFire{});
                lf = &w.Rho.fires.back();
                lf->id = kPlayerLampFireId;
            }
            lf->chamber_index = ch_idx;
            lf->gas_zone = static_cast<std::uint8_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 2LL));
            lf->fuel_g = std::max<std::int64_t>(0LL, cmd.arg1);
            lf->temperature_mK = 860'000;
            lf->shielded_safety_lamp = (cmd.arg2 != 0);
            lf->active = (cmd.arg3 != 0);
        }
    } else if (cmd.command_type == "creature_belief") {
        // Where a creature believes the player to be after its senses found something (§11.4): one record per creature
        ObjectId player_id{1ull, 1ull};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        const ObjectId who{static_cast<std::uint64_t>(cmd.arg0), static_cast<std::uint64_t>(cmd.arg1)};
        auto& ak = w.Kappa.agent_knowledge[who];
        ak.agent_id = who;
        auto it = std::find_if(ak.beliefs.begin(), ak.beliefs.end(),
                               [&](const world::BeliefRecord& b) { return b.subject_id == player_id; });
        if (it == ak.beliefs.end()) it = ak.beliefs.insert(ak.beliefs.end(), world::BeliefRecord{});
        it->subject_id = player_id;
        it->believed_chunk = cmd.chunk;
        it->claim = cmd.tag;
        it->confidence_q16 = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg2, 0LL, 65'536LL));
        it->last_updated = w.Omega.now;
        it->stale_or_distorted = false;
    } else if (cmd.command_type == "silt_disturb") {
        const std::int32_t target_q16 = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 121'242LL));
        if (target_q16 > 0) {
            for (auto& ch : w.Hcal.chambers) {
                if (ch.chunk == cmd.chunk) {
                    ch.silt_turbidity_q16 = std::max(ch.silt_turbidity_q16, target_q16);
                    break;
                }
            }
        }
        const std::uint32_t ochre_add = static_cast<std::uint32_t>(std::clamp<std::int64_t>(cmd.arg1, 0LL, 65535LL));
        if (ochre_add > 0u) {
            auto& m_patch = w.M.chunks[cmd.chunk];
            m_patch.chunk = cmd.chunk;
            m_patch.yellowboy_ochre_u16 = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(m_patch.yellowboy_ochre_u16) + ochre_add));
        }
    } else if (cmd.command_type == "ignite_fire") {
        if (!w.Hcal.chambers.empty()) {
            std::uint32_t ch_idx = 0u;
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++i) {
                if (w.Hcal.chambers[i].chunk == cmd.chunk) {
                    ch_idx = i;
                    break;
                }
            }
            world::ActiveFire fl{};
            fl.id = StableId{0xF1A4E000ull, static_cast<std::uint64_t>(w.Rho.fires.size() + 1u)};
            fl.chamber_index = ch_idx;
            fl.gas_zone = static_cast<std::uint8_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 2LL));
            fl.fuel_g = std::max<std::int64_t>(1LL, cmd.arg1);
            fl.temperature_mK = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg2, 650'000LL, 2'400'000LL));
            fl.shielded_safety_lamp = false;
            fl.active = true;
            w.Rho.fires.push_back(fl);
            if (cmd.arg3 != 0) {
                (void)step_fire_and_deflagration(w, 50);
            }
        }
    } else if (cmd.command_type == "place_shoring" || cmd.command_type == "shore") {
        const bool is_v3_shoring = (cmd.command_type == "place_shoring");
        const std::int64_t raw_sup = is_v3_shoring ? cmd.arg3 : cmd.arg0;
        const std::int32_t add_mm = static_cast<std::int32_t>(
            std::clamp<std::int64_t>(raw_sup > 0 ? raw_sup : 1200LL, 100LL, is_v3_shoring ? 4000LL : 3200LL));
        Vec3Mm fallback_center{cmd.chunk.x * kChunkExtentMm + 16'384LL, cmd.chunk.y * kChunkExtentMm + 10'600LL,
                               cmd.chunk.z * kChunkExtentMm + 16'384LL};
        for (auto& sp : w.Rho.spans) {
            if (sp.chunk == cmd.chunk) {
                fallback_center = sp.center_mm;
                const std::int64_t sf_before = structure::compute_hoek_brown_sf_q16(sp);
                sp.shoring_support_mm =
                    std::min<std::int32_t>(std::max(0, sp.span_mm - 500), sp.shoring_support_mm + add_mm);
                std::int64_t sf_after = structure::compute_hoek_brown_sf_q16(sp);
                while (sf_after < sf_before + 39'322LL && sp.shoring_support_mm + 300 < sp.span_mm - 500) {
                    sp.shoring_support_mm += 300;
                    sf_after = structure::compute_hoek_brown_sf_q16(sp);
                }
                sp.safety_factor_q16 = sf_after;
                break;
            }
        }
        // Explicitly record player-placed timber shoring posts in Dcal (never infer from genesis/mine Rho.spans; N1)
        Vec3Mm base_mm{fallback_center.x, fallback_center.y - 3800LL, fallback_center.z};
        if (is_v3_shoring) {
            base_mm = Vec3Mm{cmd.chunk.x * kChunkExtentMm + cmd.arg0, cmd.chunk.y * kChunkExtentMm + cmd.arg1,
                             cmd.chunk.z * kChunkExtentMm + cmd.arg2};
        } else {
            const bool has_explicit_pos = (cmd.arg1 != 0 || cmd.arg2 != 0 || cmd.arg3 != 0 || !cmd.tag.empty());
            if (has_explicit_pos) {
                base_mm = Vec3Mm{cmd.arg1, cmd.arg2, cmd.arg3};
            }
        }
        std::int64_t ceil_y_mm = base_mm.y + 4400LL;
        if (!is_v3_shoring && !cmd.tag.empty()) {
            std::int64_t parsed = ceil_y_mm;
            auto [ptr, ec] = std::from_chars(cmd.tag.data(), cmd.tag.data() + cmd.tag.size(), parsed);
            if (ec == std::errc{} && ptr == cmd.tag.data() + cmd.tag.size()) {
                ceil_y_mm = parsed;
            }
        }
        if (w.Dcal.shoring_posts.size() >= 64u) w.Dcal.shoring_posts.erase(w.Dcal.shoring_posts.begin());
        const StableId pid = derive_stable_id(w.Omega.world_key, "ISLWE/SHORING", w.Omega.master_seed,
                                              static_cast<std::uint32_t>(w.Dcal.shoring_posts.size() + 1u));
        w.Dcal.shoring_posts.push_back(world::ShoringPostRecord{pid, cmd.chunk, base_mm, ceil_y_mm});
    } else if (cmd.command_type == "door") {
        const StableId did{static_cast<std::uint64_t>(cmd.arg0), static_cast<std::uint64_t>(cmd.arg1)};
        w.Dcal.door_states[did] = (cmd.arg2 != 0);
    } else if (cmd.command_type == "guideline") {
        Vec3Mm start_mm{cmd.arg0, cmd.arg1, cmd.arg2};
        const Vec3Mm end_mm{cmd.arg0, cmd.arg1, cmd.arg2};
        if (!cmd.tag.empty()) {
            const std::size_t c1 = cmd.tag.find(',');
            const std::size_t c2 = (c1 != std::string::npos) ? cmd.tag.find(',', c1 + 1u) : std::string::npos;
            if (c1 != std::string::npos && c2 != std::string::npos) {
                std::int64_t sx = start_mm.x, sy = start_mm.y, sz = start_mm.z;
                (void)std::from_chars(cmd.tag.data(), cmd.tag.data() + c1, sx);
                (void)std::from_chars(cmd.tag.data() + c1 + 1u, cmd.tag.data() + c2, sy);
                (void)std::from_chars(cmd.tag.data() + c2 + 1u, cmd.tag.data() + cmd.tag.size(), sz);
                start_mm = Vec3Mm{sx, sy, sz};
            }
        }
        const StableId gid = derive_stable_id(w.Omega.world_key, "ISLWE/GUIDELINE", w.Omega.master_seed,
                                              static_cast<std::uint32_t>(w.Dcal.guidelines.size() + 1u));
        w.Dcal.guidelines.push_back(world::GuidelineAnchor{
            gid, start_mm, end_mm, static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3, 0LL, 100'000LL))});
    } else if (cmd.command_type == "collapse_breakout") {
        const std::int32_t rad_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3 > 0 ? cmd.arg3 : 1650LL, 1LL, 8000LL));
        w.Dcal.sdf_edits[cmd.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                                     Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2}, Vec3Mm{},
                                                                     rad_mm, 0, 0, w.Omega.now.ticks});
        for (auto& sp : w.Rho.spans) {
            if (sp.chunk == cmd.chunk && !sp.collapsed) {
                sp.collapsed = true;
                w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, cmd.chunk,
                                     Vec3Mm{cmd.chunk.x * kChunkExtentMm + cmd.arg0,
                                            cmd.chunk.y * kChunkExtentMm + cmd.arg1,
                                            cmd.chunk.z * kChunkExtentMm + cmd.arg2},
                                     "Over-excavation Hoek-Brown roof collapse");
                break;
            }
        }
        if (!cmd.tag.empty()) {
            std::array<std::int64_t, 15> vals{};
            std::uint64_t id_hi = 0ull, id_lo = 0ull;
            std::size_t pos = 0u;
            bool ok = true;
            for (std::size_t fi = 0u; fi < 15u; ++fi) {
                const std::size_t comma = cmd.tag.find(',', pos);
                const std::size_t end = (comma == std::string::npos) ? cmd.tag.size() : comma;
                if (fi < 14u && comma == std::string::npos) {
                    ok = false;
                    break;
                }
                if (fi == 14u && comma != std::string::npos) {
                    ok = false;
                    break;
                }
                const char* beg = cmd.tag.data() + pos;
                const char* fin = cmd.tag.data() + end;
                if (fi == 0u) {
                    auto [ptr, ec] = std::from_chars(beg, fin, id_hi);
                    if (ec != std::errc{} || ptr != fin) {
                        ok = false;
                        break;
                    }
                } else if (fi == 1u) {
                    auto [ptr, ec] = std::from_chars(beg, fin, id_lo);
                    if (ec != std::errc{} || ptr != fin) {
                        ok = false;
                        break;
                    }
                } else {
                    auto [ptr, ec] = std::from_chars(beg, fin, vals[fi]);
                    if (ec != std::errc{} || ptr != fin) {
                        ok = false;
                        break;
                    }
                }
                pos = end + 1u;
            }
            if (ok && vals[2] < vals[5] && vals[3] < vals[6] && vals[4] < vals[7] && vals[11] >= 100LL &&
                vals[11] <= 20'000LL && vals[12] >= 2LL && vals[12] <= 24LL && vals[13] >= 0LL &&
                (vals[14] == 0LL || vals[14] == 1LL)) {
                world::PendingCollapseDebris pc{};
                pc.collapse_id = StableId{id_hi, id_lo};
                pc.chunk = cmd.chunk;
                pc.detached_slab_mm = AabbMm{Vec3Mm{vals[2], vals[3], vals[4]}, Vec3Mm{vals[5], vals[6], vals[7]}};
                pc.floor_target_mm = Vec3Mm{vals[8], vals[9], vals[10]};
                pc.breakout_local_mm = Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2};
                pc.breakout_radius_mm = rad_mm;
                pc.density_kg_m3 = static_cast<std::int32_t>(vals[11]);
                pc.requested_shards = static_cast<std::uint32_t>(vals[12]);
                pc.spawn_tick = vals[13];
                pc.is_rockburst = (vals[14] != 0LL);
                const bool exists = std::any_of(
                    w.Rho.pending_collapses.begin(), w.Rho.pending_collapses.end(),
                    [&pc](const world::PendingCollapseDebris& e) { return e.collapse_id == pc.collapse_id; });
                if (!exists) {
                    if (w.Rho.pending_collapses.size() >= 64u) {
                        w.Rho.pending_collapses.erase(w.Rho.pending_collapses.begin());
                    }
                    w.Rho.pending_collapses.push_back(pc);
                }
            }
        }
    } else if (cmd.command_type == "collapse_talus") {
        const std::int32_t rad_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3 > 0 ? cmd.arg3 : 1650LL, 1LL, 8000LL));
        w.Dcal.sdf_edits[cmd.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus,
                                                                     Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2}, Vec3Mm{},
                                                                     rad_mm, 0, 0, w.Omega.now.ticks});
        if (!cmd.tag.empty()) {
            const std::size_t comma = cmd.tag.find(',');
            if (comma != std::string::npos) {
                std::uint64_t id_hi = 0ull, id_lo = 0ull;
                auto r1 = std::from_chars(cmd.tag.data(), cmd.tag.data() + comma, id_hi);
                auto r2 = std::from_chars(cmd.tag.data() + comma + 1u, cmd.tag.data() + cmd.tag.size(), id_lo);
                if (r1.ec == std::errc{} && r1.ptr == cmd.tag.data() + comma && r2.ec == std::errc{} &&
                    r2.ptr == cmd.tag.data() + cmd.tag.size()) {
                    const StableId target_id{id_hi, id_lo};
                    std::erase_if(w.Rho.pending_collapses, [target_id](const world::PendingCollapseDebris& pc) {
                        return pc.collapse_id == target_id;
                    });
                }
            }
        } else {
            for (auto it = w.Rho.pending_collapses.begin(); it != w.Rho.pending_collapses.end(); ++it) {
                if (it->chunk == cmd.chunk) {
                    w.Rho.pending_collapses.erase(it);
                    break;
                }
            }
        }
    } else if (cmd.command_type == "collapse_pair") {
        const std::int32_t rad_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3 > 0 ? cmd.arg3 : 1650LL, 256LL, 4000LL));
        std::int64_t floor_y = 0LL;
        if (!cmd.tag.empty()) {
            (void)std::from_chars(cmd.tag.data(), cmd.tag.data() + cmd.tag.size(), floor_y);
        }
        w.Dcal.sdf_edits[cmd.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                                     Vec3Mm{cmd.arg0, cmd.arg1, cmd.arg2}, Vec3Mm{},
                                                                     rad_mm, 0, 0, w.Omega.now.ticks});
        w.Dcal.sdf_edits[cmd.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus,
                                                                     Vec3Mm{cmd.arg0, floor_y, cmd.arg2}, Vec3Mm{},
                                                                     rad_mm, 0, 0, w.Omega.now.ticks});
        for (auto& sp : w.Rho.spans) {
            if (sp.chunk == cmd.chunk && !sp.collapsed) {
                sp.collapsed = true;
                w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, cmd.chunk,
                                     Vec3Mm{cmd.chunk.x * kChunkExtentMm + cmd.arg0,
                                            cmd.chunk.y * kChunkExtentMm + cmd.arg1,
                                            cmd.chunk.z * kChunkExtentMm + cmd.arg2},
                                     "Over-excavation Hoek-Brown roof collapse");
                break;
            }
        }
    } else if (cmd.command_type == "pickup_good") {
        if (!w.Xi.holds.empty() && cmd.arg0 >= 0 && cmd.arg0 < 18 && cmd.arg1 > 0) {
            w.Xi.holds[0].goods_units[static_cast<std::size_t>(cmd.arg0)] += cmd.arg1;
        }
    } else if (cmd.command_type == "transit_survey") {
        // Record accurate gyroscopic transit survey measurement into subjective epistemic channel Kappa (§12.3,
        // AP3-A8)
        ObjectId player_id{1ull, 1ull};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        auto& ak = w.Kappa.agent_knowledge[player_id];
        ak.agent_id = player_id;
        if (std::find(ak.visited_chunks.begin(), ak.visited_chunks.end(), cmd.chunk) == ak.visited_chunks.end()) {
            ak.visited_chunks.push_back(cmd.chunk);
        }
        std::array<std::uint8_t, 24> cscope{};
        encode_i64_le(cscope.data() + 0, cmd.chunk.x);
        encode_i64_le(cscope.data() + 8, cmd.chunk.y);
        encode_i64_le(cscope.data() + 16, cmd.chunk.z);
        const StableId subj = derive_stable_id(w.Omega.world_key, "ISLWE/KAPPA/TRANSIT", cscope,
                                               static_cast<std::uint32_t>(ak.beliefs.size() + 1u));
        ak.beliefs.push_back(world::BeliefRecord{
            subj, cmd.chunk, cmd.tag.empty() ? std::string("Gyroscopic transit chunk survey") : cmd.tag, 65536,
            w.Omega.now, false});
    } else if (cmd.command_type == "speleothem_sync") {
        // Apply joined CalciteColumn & MegaCavern arch roof support into Rho and active stalactite tip drips into Psi
        // & Hcal (§6.1, §6.3, AP3-A10)
        const std::int32_t col_support_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 12'000LL));
        const std::int32_t drip_tips = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg1, 0LL, 32LL));
        if (col_support_mm > 0) {
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == cmd.chunk) {
                    sp.column_support_mm = std::min<std::int32_t>(std::max(0, sp.span_mm - 500),
                                                                  std::max(sp.column_support_mm, col_support_mm));
                    sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
                    break;
                }
            }
        }
        if (drip_tips > 0) {
            auto& psi = w.Psi.chunks[cmd.chunk];
            psi.chunk = cmd.chunk;
            psi.last_drip_rate_hz = static_cast<float>(drip_tips) * 0.25f;
            // Conserved drip transfer: condense from conserved_vapor_sink_mL or overlying chamber (c.y + 1) -> c
            const std::int64_t drip_mL = static_cast<std::int64_t>(drip_tips) * 5LL;
            auto& chambers = w.Hcal.chambers;
            const std::uint32_t n_ch = static_cast<std::uint32_t>(chambers.size());
            std::uint32_t dst = n_ch;
            std::uint32_t above = n_ch;
            for (std::uint32_t ci = 0u; ci < n_ch; ++ci) {
                if (chambers[ci].chunk == cmd.chunk) dst = ci;
                if (chambers[ci].chunk == ChunkCoord3D{cmd.chunk.x, cmd.chunk.y + 1, cmd.chunk.z}) above = ci;
            }
            if (dst < n_ch && chambers[dst].water_mL + drip_mL <= chambers[dst].capacity_mL) {
                if (above < n_ch && chambers[above].water_mL >= drip_mL) {
                    drip_into_chamber(w, dst, hydro_chamber_flux_owner(w, above), chambers[above].water_mL, drip_mL);
                } else if (w.Hcal.conserved_vapor_sink_mL >= drip_mL) {
                    drip_into_chamber(w, dst, hold_vapor_sink_id(), w.Hcal.conserved_vapor_sink_mL, drip_mL);
                }
            }
        }
    } else if (cmd.command_type == "acquire_map") {
        // Persist a subjective Kappa_a parchment map into the player's AgentKnowledge (AP4-C8, 2.11)
        ObjectId player_id{1ull, 1ull};
        ObjectId chunk_npc_id{};
        ObjectId first_npc_id{};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) player_id = ent.id;
            if (ent.kind == world::EntityKind::Npc) {
                if (first_npc_id.is_null()) first_npc_id = ent.id;
                const ChunkCoord3D ec{floor_div(ent.pos.x_mm, kChunkExtentMm), floor_div(ent.pos.y_mm, kChunkExtentMm),
                                      floor_div(ent.pos.z_mm, kChunkExtentMm)};
                if (ec == cmd.chunk && chunk_npc_id.is_null()) chunk_npc_id = ent.id;
            }
        }
        const ObjectId fallback_author = !chunk_npc_id.is_null() ? chunk_npc_id : first_npc_id;
        const ObjectId src_id = (cmd.arg0 != 0 || cmd.arg1 != 0) ? ObjectId{static_cast<std::uint64_t>(cmd.arg0),
                                                                            static_cast<std::uint64_t>(cmd.arg1)}
                                                                 : fallback_author;
        auto pm = author_npc_parchment_map(w, src_id);
        if (pm.known_chunks.empty()) pm.known_chunks.push_back(cmd.chunk);
        if (!cmd.tag.empty()) pm.annotations.push_back(cmd.tag);
        auto& pak = w.Kappa.agent_knowledge[player_id];
        pak.agent_id = player_id;
        pak.maps.push_back(std::move(pm));
    } else if (cmd.command_type == "entity_state") {
        // Persist streamer entity collection/defeat state with real entity coordinates into World::E (AP2-D24, N12)
        const ObjectId eid{static_cast<std::uint64_t>(cmd.arg0), static_cast<std::uint64_t>(cmd.arg1)};
        std::string label = cmd.tag.empty() ? std::string("collected") : cmd.tag;
        bool has_real_pos = false;
        QuantizedWorldPoint real_pos{};
        if (const std::size_t at_pos = label.find('@'); at_pos != std::string::npos) {
            const std::string_view coords(label.data() + at_pos + 1u, label.size() - at_pos - 1u);
            const std::size_t c1 = coords.find(',');
            const std::size_t c2 = (c1 != std::string_view::npos) ? coords.find(',', c1 + 1u) : std::string_view::npos;
            if (c1 != std::string_view::npos && c2 != std::string_view::npos) {
                std::int64_t px = 0, py = 0, pz = 0;
                auto r1 = std::from_chars(coords.data(), coords.data() + c1, px);
                auto r2 = std::from_chars(coords.data() + c1 + 1u, coords.data() + c2, py);
                auto r3 = std::from_chars(coords.data() + c2 + 1u, coords.data() + coords.size(), pz);
                if (r1.ec == std::errc{} && r2.ec == std::errc{} && r3.ec == std::errc{}) {
                    real_pos = QuantizedWorldPoint{px, py, pz};
                    has_real_pos = true;
                }
            }
            label.resize(at_pos);
            if (label.empty()) label = "collected";
        }
        world::EntityRecord* found = w.E.find_mut(eid);
        if (!found) {
            for (auto& ent : w.E.entities) {
                if (ent.id == eid) {
                    found = &ent;
                    break;
                }
            }
        }
        if (!found) {
            world::EntityRecord rec{};
            rec.id = eid;
            rec.kind = (cmd.arg2 == 0) ? world::EntityKind::Item : world::EntityKind::Fauna;
            rec.tag = label;
            rec.pos = has_real_pos ? real_pos
                                   : QuantizedWorldPoint{cmd.chunk.x * kChunkExtentMm, cmd.chunk.y * kChunkExtentMm,
                                                         cmd.chunk.z * kChunkExtentMm};
            rec.health_hp = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3, 0LL, 1000LL));
            if (!w.E.spawn(std::move(rec)).has_value()) {
                return;
            }
        } else {
            found->tag = label;
            if (has_real_pos) found->pos = real_pos;
            found->health_hp = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3, 0LL, 1000LL));
            w.E.sync_from_entities();
        }
    } else if (cmd.command_type == "breadcrumb") {
        // Persist checkpoint breadcrumb position in player's subjective Kappa channel (AP2-D24)
        ObjectId player_id{1ull, 1ull};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        auto& pak = w.Kappa.agent_knowledge[player_id];
        pak.agent_id = player_id;
        constexpr StableId kBreadcrumbSubj{0xB4EAD001ull, 1ull};
        const std::string coord_claim =
            std::to_string(cmd.arg0) + "," + std::to_string(cmd.arg1) + "," + std::to_string(cmd.arg2);
        bool updated = false;
        for (auto& bl : pak.beliefs) {
            if (bl.subject_id == kBreadcrumbSubj) {
                bl.believed_chunk = cmd.chunk;
                bl.claim = coord_claim;
                bl.confidence_q16 = 65536;
                bl.last_updated = w.Omega.now;
                bl.stale_or_distorted = false;
                updated = true;
                break;
            }
        }
        if (!updated) {
            pak.beliefs.push_back(
                world::BeliefRecord{kBreadcrumbSubj, cmd.chunk, coord_claim, 65536, w.Omega.now, false});
        }
        if (std::find(pak.visited_chunks.begin(), pak.visited_chunks.end(), cmd.chunk) == pak.visited_chunks.end()) {
            pak.visited_chunks.push_back(cmd.chunk);
        }
    } else if (cmd.command_type == "explore_chunk") {
        // Persist explored chunk & real traversed position into authoritative player-only Kappa (AP2-D24, N2)
        ObjectId player_id{1ull, 1ull};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        auto& pak = w.Kappa.agent_knowledge[player_id];
        pak.agent_id = player_id;
        const bool is_new_chunk =
            (std::find(pak.visited_chunks.begin(), pak.visited_chunks.end(), cmd.chunk) == pak.visited_chunks.end());
        if (is_new_chunk) {
            pak.visited_chunks.push_back(cmd.chunk);
        }
        if (cmd.arg0 != 0 || cmd.arg1 != 0 || cmd.arg2 != 0) {
            constexpr std::uint64_t kExploredPosHi = 0xE7C00001ull;
            const std::string pos_claim = "explored_pos:" + std::to_string(cmd.arg0) + "," + std::to_string(cmd.arg1) +
                                          "," + std::to_string(cmd.arg2);
            bool updated = false;
            for (auto& bl : pak.beliefs) {
                if (bl.subject_id.hi == kExploredPosHi && bl.believed_chunk == cmd.chunk) {
                    bl.claim = pos_claim;
                    bl.last_updated = w.Omega.now;
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                pak.beliefs.push_back(
                    world::BeliefRecord{StableId{kExploredPosHi, static_cast<std::uint64_t>(pak.visited_chunks.size())},
                                        cmd.chunk, pos_claim, 65536, w.Omega.now, false});
            }
        }
    } else if (cmd.command_type == "hammer_tap") {
        std::int64_t arch_mm = 1800LL;
        std::int64_t sf_q16 = 131072LL;
        for (const auto& sp : w.Rho.spans) {
            if (sp.chunk == cmd.chunk) {
                arch_mm = std::max<std::int64_t>(200LL, sp.arch_thickness_mm);
                sf_q16 = sp.safety_factor_q16;
                break;
            }
        }
        const std::uint64_t mag = static_cast<std::uint64_t>(cmd.arg0 >= 0 ? cmd.arg0 : -cmd.arg0) +
                                  static_cast<std::uint64_t>(cmd.arg1 >= 0 ? cmd.arg1 : -cmd.arg1) +
                                  static_cast<std::uint64_t>(cmd.arg2 >= 0 ? cmd.arg2 : -cmd.arg2);
        const std::int64_t echo_mm =
            850LL + static_cast<std::int64_t>((mag + static_cast<std::uint64_t>(arch_mm)) % 3500ull);
        const std::int64_t drum_q16 =
            (arch_mm < 1000LL || sf_q16 < 81'920LL)
                ? 163'840LL
                : (65'536LL + static_cast<std::int64_t>((static_cast<std::uint64_t>(cmd.arg3) & 255ull) * 128ull));
        auto& ac = w.Psi.chunks[cmd.chunk];
        ac.chunk = cmd.chunk;
        ac.last_echo_delay_s = static_cast<float>(echo_mm) / 343000.0f;
        ac.last_drumminess_ratio = static_cast<float>(drum_q16) / 65536.0f;

        StableId player_id{1, 1};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        auto& pak = w.Kappa.agent_knowledge[player_id];
        pak.agent_id = player_id;
        constexpr std::uint64_t kHammerTapHi = 0x48414D4Dull;
        const std::string tap_claim = "hammer_tap:" + std::to_string(echo_mm) + ":" + std::to_string(drum_q16);
        bool updated = false;
        for (auto& bl : pak.beliefs) {
            if (bl.subject_id.hi == kHammerTapHi && bl.believed_chunk == cmd.chunk) {
                bl.claim = tap_claim;
                bl.last_updated = w.Omega.now;
                updated = true;
                break;
            }
        }
        if (!updated) {
            pak.beliefs.push_back(
                world::BeliefRecord{StableId{kHammerTapHi, static_cast<std::uint64_t>(pak.beliefs.size() + 1u)},
                                    cmd.chunk, tap_claim, 65536, w.Omega.now, false});
        }
    } else if (cmd.command_type == "toggle_beacon") {
        StableId player_id{1, 1};
        for (const auto& ent : w.E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
        auto& pak = w.Kappa.agent_knowledge[player_id];
        pak.agent_id = player_id;
        constexpr StableId kBeaconId{0xBEAC0001ull, 1ull};
        const std::string beacon_claim = (cmd.arg0 != 0)
                                             ? ("beacon:on:hops=" + std::to_string(pak.visited_chunks.size()))
                                             : std::string("beacon:off");
        bool updated = false;
        for (auto& bl : pak.beliefs) {
            if (bl.subject_id == kBeaconId) {
                bl.believed_chunk = cmd.chunk;
                bl.claim = beacon_claim;
                bl.last_updated = w.Omega.now;
                updated = true;
                break;
            }
        }
        if (!updated) {
            pak.beliefs.push_back(world::BeliefRecord{kBeaconId, cmd.chunk, beacon_claim, 65536, w.Omega.now, false});
        }
    } else if (cmd.command_type == "encounter_event") {
        // Deterministically record §6.2 / ALG-ENCOUNTER-NWAY-v3 Intersect junction events into Theta (§11.4)
        const StableId winner_id{static_cast<std::uint64_t>(cmd.arg0), static_cast<std::uint64_t>(cmd.arg1)};
        const StableId loser_id{static_cast<std::uint64_t>(cmd.arg2), static_cast<std::uint64_t>(cmd.arg3)};
        world::WorldEventType et = world::WorldEventType::RoofCollapse;
        Vec3Mm pos_mm{cmd.chunk.x * kChunkExtentMm + 16'384LL, cmd.chunk.y * kChunkExtentMm + 12'000LL,
                      cmd.chunk.z * kChunkExtentMm + 16'384LL};
        if (!cmd.tag.empty()) {
            const std::size_t c1 = cmd.tag.find(',');
            const std::size_t c2 = (c1 != std::string::npos) ? cmd.tag.find(',', c1 + 1u) : std::string::npos;
            const std::size_t c3 = (c2 != std::string::npos) ? cmd.tag.find(',', c2 + 1u) : std::string::npos;
            if (c1 != std::string::npos && c2 != std::string::npos && c3 != std::string::npos) {
                std::uint32_t et_raw = static_cast<std::uint32_t>(world::WorldEventType::RoofCollapse);
                std::int64_t px = pos_mm.x, py = pos_mm.y, pz = pos_mm.z;
                auto r0 = std::from_chars(cmd.tag.data(), cmd.tag.data() + c1, et_raw);
                auto r1 = std::from_chars(cmd.tag.data() + c1 + 1u, cmd.tag.data() + c2, px);
                auto r2 = std::from_chars(cmd.tag.data() + c2 + 1u, cmd.tag.data() + c3, py);
                auto r3 = std::from_chars(cmd.tag.data() + c3 + 1u, cmd.tag.data() + cmd.tag.size(), pz);
                if (r0.ec == std::errc{} && r0.ptr == cmd.tag.data() + c1 && r1.ec == std::errc{} &&
                    r1.ptr == cmd.tag.data() + c2 && r2.ec == std::errc{} && r2.ptr == cmd.tag.data() + c3 &&
                    r3.ec == std::errc{} && r3.ptr == cmd.tag.data() + cmd.tag.size()) {
                    et = static_cast<world::WorldEventType>(std::min<std::uint32_t>(
                        et_raw, static_cast<std::uint32_t>(world::WorldEventType::FiredampBlast)));
                    pos_mm = Vec3Mm{px, py, pz};
                }
            }
        }
        bool ev_exists = false;
        for (const auto& ev : w.Theta.events) {
            if (ev.actor_id == winner_id && ev.target_id == loser_id && ev.location_chunk == cmd.chunk) {
                ev_exists = true;
                break;
            }
        }
        if (!ev_exists) {
            (void)w.Theta.append_event(w.Omega.now, et, winner_id, loser_id, cmd.chunk, pos_mm,
                                       "ALG-ENCOUNTER-NWAY-v3 Intersect junction");
        }
    }
}

void ClockSession::set_replay_log(std::vector<RecordedCommand> log) {
    replay_log_ = std::move(log);
    replay_cursor_ = 0;
}

void ClockSession::record_and_apply(world::World& w, RecordedCommand cmd) {
    cmd.at_tick = w.Omega.now;
    apply_recorded_command(w, cmd);
    replay_log_.push_back(std::move(cmd));
    ++replay_cursor_;
}

std::uint32_t ClockSession::advance_real_time_with_callback(world::World& w, std::int64_t elapsed_ticks,
                                                            const std::function<void(std::int32_t)>& pre_step_cb,
                                                            JobSystem* jobs, std::uint32_t max_steps_per_call) {
    const std::int64_t clamped_elapsed = std::max<std::int64_t>(0LL, elapsed_ticks);
    const std::int64_t cap_ticks =
        static_cast<std::int64_t>(std::max(1u, max_steps_per_call)) * static_cast<std::int64_t>(fixed_step_ticks_);
    accumulator_ticks_ = std::min<std::int64_t>(accumulator_ticks_ + clamped_elapsed, cap_ticks);
    std::uint32_t steps = 0;
    while (accumulator_ticks_ >= fixed_step_ticks_ && steps < max_steps_per_call) {
        if (pre_step_cb) pre_step_cb(fixed_step_ticks_);
        step_world_tick(w, fixed_step_ticks_, jobs);
        accumulator_ticks_ -= fixed_step_ticks_;
        ++steps;
        ++total_steps_;
    }
    return steps;
}

std::uint32_t ClockSession::advance_real_time(world::World& w, std::int64_t elapsed_ticks, JobSystem* jobs,
                                              std::uint32_t max_steps_per_call) {
    return advance_real_time_with_callback(w, elapsed_ticks, {}, jobs, max_steps_per_call);
}

void ClockSession::advance_turn(world::World& w, std::int64_t turn_ticks, JobSystem* jobs) {
    const std::int64_t total = std::max<std::int64_t>(fixed_step_ticks_, turn_ticks);
    std::int64_t rem = total;
    while (rem > 0) {
        const std::int64_t dt = std::min<std::int64_t>(rem, fixed_step_ticks_);
        step_world_tick(w, dt, jobs);
        rem -= dt;
        ++total_steps_;
    }
}

std::uint32_t ClockSession::advance_replay_to(world::World& w, WorldTime target_tick, JobSystem* jobs) {
    std::uint32_t steps = 0;
    while (w.Omega.now.ticks < target_tick.ticks) {
        while (replay_cursor_ < replay_log_.size() && replay_log_[replay_cursor_].at_tick.ticks <= w.Omega.now.ticks) {
            apply_recorded_command(w, replay_log_[replay_cursor_++]);
        }
        const std::int64_t dt = std::min<std::int64_t>(fixed_step_ticks_, target_tick.ticks - w.Omega.now.ticks);
        step_world_tick(w, dt, jobs);
        ++steps;
        ++total_steps_;
    }
    while (replay_cursor_ < replay_log_.size() && replay_log_[replay_cursor_].at_tick.ticks <= w.Omega.now.ticks) {
        apply_recorded_command(w, replay_log_[replay_cursor_++]);
    }
    return steps;
}

std::string ReplaySession::to_canonical_json_checksummed(Blake3Hash* out_session_hash) const {
    JsonValue payload = JsonValue::object();
    payload["format"] = "ISLWE-REPLAY-V3";
    payload["master_seed_hex"] = hex_encode(master_seed);
    payload["preset_id"] = preset_id;
    payload["history_years"] = static_cast<std::int64_t>(history_years);
    payload["fixed_step_ticks"] = static_cast<std::int64_t>(fixed_step_ticks);
    payload["end_tick"] = end_tick.ticks;
    payload["identity_hash"] = hex_encode(identity_hash);
    payload["gameplay_hash"] = hex_encode(gameplay_hash);
    payload["expected_final_hash"] = hex_encode(expected_final_hash);

    JsonValue cmds = JsonValue::array();
    auto& arr = cmds.mutable_array();
    arr.reserve(commands.size());
    for (const auto& c : commands) {
        JsonValue jc = JsonValue::object();
        jc["at_tick"] = c.at_tick.ticks;
        jc["type"] = c.command_type;
        jc["arg0"] = c.arg0;
        jc["arg1"] = c.arg1;
        jc["arg2"] = c.arg2;
        jc["arg3"] = c.arg3;
        jc["cx"] = c.chunk.x;
        jc["cy"] = c.chunk.y;
        jc["cz"] = c.chunk.z;
        if (!c.tag.empty()) jc["tag"] = c.tag;
        arr.push_back(std::move(jc));
    }
    payload["commands"] = std::move(cmds);

    if (!checkpoints.empty()) {
        JsonValue cps = JsonValue::array();
        auto& carr = cps.mutable_array();
        carr.reserve(checkpoints.size());
        for (const auto& cp : checkpoints) {
            JsonValue jcp = JsonValue::object();
            jcp["at_tick"] = cp.at_tick.ticks;
            jcp["state_hash"] = hex_encode(cp.state_hash);
            carr.push_back(std::move(jcp));
        }
        payload["checkpoints"] = std::move(cps);
    }

    const std::string canonical_payload = payload.to_canonical_json();
    const Blake3Hash checksum = blake3_hash(canonical_payload);
    if (out_session_hash) *out_session_hash = checksum;

    JsonValue env = JsonValue::object();
    env["payload"] = std::move(payload);
    env["session_blake3"] = hex_encode(checksum);
    return env.to_canonical_json();
}

Result<ReplaySession> ReplaySession::from_json_verified(std::string_view json_text, const ParserLimits& limits) {
    auto parsed = parse_json(json_text, limits);
    if (!parsed) return std::unexpected(parsed.error());
    if (!parsed->is_object()) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified", "replay root must be JSON object"});
    }
    const auto& root = parsed->as_object();
    auto it_pay = root.find("payload");
    auto it_sig = root.find("session_blake3");
    if (it_pay == root.end() || !it_pay->second.is_object() || it_sig == root.end() || !it_sig->second.is_string()) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "missing replay payload or session_blake3"});
    }

    const std::string canonical_payload = it_pay->second.to_canonical_json();
    const Blake3Hash actual_sig = blake3_hash(canonical_payload);
    auto exp_sig_bytes = hex_decode(it_sig->second.as_string());
    if (!exp_sig_bytes || exp_sig_bytes->size() != 32u ||
        !std::equal(actual_sig.begin(), actual_sig.end(), exp_sig_bytes->begin())) {
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "ReplaySession::from_json_verified",
                                     "replay session_blake3 integrity check failed"});
    }

    const auto& p = it_pay->second.as_object();
    auto it_fmt = p.find("format");
    if (it_fmt == p.end() || !it_fmt->second.is_string()) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "unsupported replay format version"});
    }
    const std::string& fmt = it_fmt->second.as_string();
    const bool is_v3 = (fmt == "ISLWE-REPLAY-V3");
    const bool is_v2 = (fmt == "ISLWE-REPLAY-V2");
    if (!is_v3 && !is_v2) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "unsupported replay format version"});
    }

    auto decode_hash32 = [&](const char* key, Blake3Hash& dst) -> bool {
        auto it = p.find(key);
        if (it == p.end() || !it->second.is_string()) return false;
        auto b = hex_decode(it->second.as_string());
        if (!b || b->size() != 32u) return false;
        std::copy(b->begin(), b->end(), dst.begin());
        return true;
    };

    ReplaySession s{};
    auto it_seed = p.find("master_seed_hex");
    if (it_seed == p.end() || !it_seed->second.is_string()) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified", "missing master_seed_hex"});
    }
    const std::string& seed_hex = it_seed->second.as_string();
    const bool seed_lower_hex = (seed_hex.size() == 32u) && std::all_of(seed_hex.begin(), seed_hex.end(), [](char c) {
                                    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                                });
    if (!seed_lower_hex) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "invalid master_seed_hex (must be 32 lowercase hex chars)"});
    }
    auto seed_bytes = hex_decode(seed_hex);
    if (!seed_bytes || seed_bytes->size() != 16u) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "invalid master_seed_hex (must be 32 lowercase hex chars)"});
    }
    std::copy(seed_bytes->begin(), seed_bytes->end(), s.master_seed.begin());

    auto it_preset = p.find("preset_id");
    if (it_preset != p.end()) {
        if (!it_preset->second.is_string()) {
            return std::unexpected(
                Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified", "preset_id must be a string"});
        }
        s.preset_id = it_preset->second.as_string();
    } else {
        s.preset_id = "default";
    }

    auto read_bounded_int = [&](const char* key, std::int64_t def, std::int64_t lo, std::int64_t hi,
                                std::int64_t& out_val) -> Result<bool> {
        auto it = p.find(key);
        if (it == p.end()) {
            out_val = def;
            return true;
        }
        if (!it->second.is_int()) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                         std::string(key) + " must be an integer"});
        }
        const std::int64_t v = it->second.as_int();
        if (v < lo || v > hi) {
            return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::from_json_verified",
                                         std::string(key) + " out of allowed bounds"});
        }
        out_val = v;
        return true;
    };

    static constexpr std::int64_t kMaxReplayEndTick = 10'368'000'000LL; // 24 h at 120 kHz
    static constexpr std::int64_t kMaxReplaySteps = 1'000'000LL;
    static constexpr std::size_t kMaxReplayCommands = 100'000u;
    static constexpr std::size_t kMaxReplayCheckpoints = 10'000u;

    std::int64_t hist_v = 200;
    std::int64_t step_v = kEnvStepTicks20Hz;
    std::int64_t end_v = 0;
    if (auto r = read_bounded_int("history_years", 200, 1, 5000, hist_v); !r) return std::unexpected(r.error());
    if (is_v3) {
        if (auto r = read_bounded_int("fixed_step_ticks", kEnvStepTicks20Hz, 120, 1'200'000, step_v); !r)
            return std::unexpected(r.error());
        if (auto r = read_bounded_int("end_tick", 0, 0, kMaxReplayEndTick, end_v); !r)
            return std::unexpected(r.error());
    } else {
        std::int64_t step_ms = 50, end_ms = 0;
        if (auto r = read_bounded_int("fixed_step_ms", 50, 1, 10000, step_ms); !r) return std::unexpected(r.error());
        if (auto r = read_bounded_int("end_tick", 0, 0, 86'400'000LL, end_ms); !r) return std::unexpected(r.error());
        if (!checked_mul_i64(step_ms, kTicksPerMillisecond, &step_v) ||
            !checked_mul_i64(end_ms, kTicksPerMillisecond, &end_v)) {
            return std::unexpected(Error{FailureKind::Overflow, "ReplaySession::from_json_verified",
                                         "V2->V3 replay timestamp multiplication overflow"});
        }
    }
    if (end_v / step_v > kMaxReplaySteps) {
        return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::from_json_verified",
                                     "replay step count (end_tick / fixed_step_ticks) exceeds limit"});
    }
    s.history_years = static_cast<std::uint32_t>(hist_v);
    s.fixed_step_ticks = static_cast<std::int32_t>(step_v);
    s.end_tick = WorldTime{end_v};

    if (!decode_hash32("identity_hash", s.identity_hash) || !decode_hash32("gameplay_hash", s.gameplay_hash) ||
        !decode_hash32("expected_final_hash", s.expected_final_hash)) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                     "invalid replay verification hashes"});
    }

    if (auto it_cmds = p.find("commands"); it_cmds != p.end()) {
        if (!it_cmds->second.is_array()) {
            return std::unexpected(
                Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified", "commands must be an array"});
        }
        const auto& arr = it_cmds->second.as_array();
        if (arr.size() > kMaxReplayCommands) {
            return std::unexpected(
                Error{FailureKind::ParserBound, "ReplaySession::from_json_verified", "replay commands exceed limit"});
        }
        s.commands.reserve(arr.size());
        for (const auto& item : arr) {
            if (!item.is_object()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "replay command entry must be object"});
            }
            const auto& co = item.as_object();
            RecordedCommand rc{};
            auto it_t = co.find("at_tick");
            if (it_t != co.end() && !it_t->second.is_int()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "command at_tick must be int"});
            }
            const std::int64_t raw_cmd_tick = (it_t != co.end()) ? it_t->second.as_int(0) : 0;
            if (raw_cmd_tick < 0 ||
                raw_cmd_tick > (is_v3 ? s.end_tick.ticks : (s.end_tick.ticks / kTicksPerMillisecond))) {
                return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::from_json_verified",
                                             "command at_tick out of range"});
            }
            std::int64_t cmd_tick = raw_cmd_tick;
            if (!is_v3 && !checked_mul_i64(raw_cmd_tick, kTicksPerMillisecond, &cmd_tick)) {
                return std::unexpected(Error{FailureKind::Overflow, "ReplaySession::from_json_verified",
                                             "V2->V3 command at_tick overflow"});
            }
            rc.at_tick = WorldTime{cmd_tick};
            auto it_ty = co.find("type");
            if (it_ty == co.end() || !it_ty->second.is_string() || it_ty->second.as_string().empty()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "command type must be non-empty string"});
            }
            rc.command_type = it_ty->second.as_string();
            rc.arg0 = co.count("arg0") ? co.at("arg0").as_int(0) : 0;
            rc.arg1 = co.count("arg1") ? co.at("arg1").as_int(0) : 0;
            rc.arg2 = co.count("arg2") ? co.at("arg2").as_int(0) : 0;
            rc.arg3 = co.count("arg3") ? co.at("arg3").as_int(0) : 0;
            rc.chunk.x = co.count("cx") ? co.at("cx").as_int(0) : 0;
            rc.chunk.y = co.count("cy") ? co.at("cy").as_int(0) : 0;
            rc.chunk.z = co.count("cz") ? co.at("cz").as_int(0) : 0;
            if (auto it_tag = co.find("tag"); it_tag != co.end()) {
                if (!it_tag->second.is_string()) {
                    return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                                 "command tag must be string"});
                }
                rc.tag = it_tag->second.as_string();
            }
            s.commands.push_back(std::move(rc));
        }
    }
    if (auto it_cps = p.find("checkpoints"); it_cps != p.end()) {
        if (!it_cps->second.is_array()) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                         "checkpoints must be an array"});
        }
        const auto& carr = it_cps->second.as_array();
        if (carr.size() > kMaxReplayCheckpoints) {
            return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::from_json_verified",
                                         "replay checkpoints exceed limit"});
        }
        s.checkpoints.reserve(carr.size());
        for (const auto& item : carr) {
            if (!item.is_object()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "replay checkpoint entry must be object"});
            }
            const auto& cpo = item.as_object();
            auto it_h = cpo.find("state_hash");
            if (it_h == cpo.end() || !it_h->second.is_string()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "invalid replay checkpoint hash"});
            }
            auto hb = hex_decode(it_h->second.as_string());
            if (!hb || hb->size() != 32u) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "invalid replay checkpoint hash length"});
            }
            auto it_ct = cpo.find("at_tick");
            if (it_ct != cpo.end() && !it_ct->second.is_int()) {
                return std::unexpected(Error{FailureKind::SchemaMismatch, "ReplaySession::from_json_verified",
                                             "checkpoint at_tick must be int"});
            }
            const std::int64_t raw_cp_tick = (it_ct != cpo.end()) ? it_ct->second.as_int(0) : 0;
            if (raw_cp_tick < 0 ||
                raw_cp_tick > (is_v3 ? s.end_tick.ticks : (s.end_tick.ticks / kTicksPerMillisecond))) {
                return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::from_json_verified",
                                             "checkpoint at_tick out of range"});
            }
            std::int64_t cp_tick = raw_cp_tick;
            if (!is_v3 && !checked_mul_i64(raw_cp_tick, kTicksPerMillisecond, &cp_tick)) {
                return std::unexpected(Error{FailureKind::Overflow, "ReplaySession::from_json_verified",
                                             "V2->V3 checkpoint at_tick overflow"});
            }
            ReplayCheckpoint cp{};
            cp.at_tick = WorldTime{cp_tick};
            std::copy(hb->begin(), hb->end(), cp.state_hash.begin());
            s.checkpoints.push_back(cp);
        }
    }
    return Result<ReplaySession>(std::in_place, std::move(s));
}

bool ReplaySession::save_to_file(const std::filesystem::path& path, Blake3Hash* out_session_hash) const {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::string text = to_canonical_json_checksummed(out_session_hash) + "\n";
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(ofs);
}

Result<ReplaySession> ReplaySession::load_from_file(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return std::unexpected(Error{FailureKind::InputValidation, "ReplaySession::load_from_file",
                                     "failed to open replay file: " + path.string()});
    }
    const auto sz = ifs.tellg();
    const ParserLimits limits{};
    if (sz < 0 || static_cast<std::uint64_t>(sz) > limits.max_json_bytes) {
        return std::unexpected(Error{FailureKind::ParserBound, "ReplaySession::load_from_file",
                                     "replay file exceeds max_json_bytes limit"});
    }
    std::string text(static_cast<std::size_t>(sz), '\0');
    ifs.seekg(0, std::ios::beg);
    if (!text.empty() && !ifs.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return std::unexpected(
            Error{FailureKind::InternalInvariant, "ReplaySession::load_from_file", "failed to read replay file"});
    }
    return from_json_verified(text, limits);
}

ReplayVerificationResult run_verified_replay(const ReplaySession& session) {
    ScopedDeterministicFp fp_guard;
    ReplayVerificationResult out{};
    out.expected_final_hash = session.expected_final_hash;

    auto rules = config::resolve_rule_stack(session.preset_id, session.master_seed);
    if (!rules) {
        out.error = rules.error().message;
        return out;
    }
    if (rules->identity_hash != session.identity_hash) {
        out.error = "replay identity_hash mismatch against resolved preset";
        return out;
    }
    if (rules->gameplay_hash != session.gameplay_hash) {
        out.error = "replay gameplay_hash mismatch against resolved preset";
        return out;
    }

    world::World w = world::World::create(session.master_seed, *rules);
    run_world_genesis(w, session.history_years);

    ClockSession clock(ClockDriverKind::Replay, session.fixed_step_ticks);
    clock.set_replay_log(session.commands);

    std::vector<ReplayCheckpoint> sorted_cps = session.checkpoints;
    std::stable_sort(sorted_cps.begin(), sorted_cps.end(), [](const ReplayCheckpoint& a, const ReplayCheckpoint& b) {
        return a.at_tick.ticks < b.at_tick.ticks;
    });
    for (const auto& cp : sorted_cps) {
        if (cp.at_tick.ticks < w.Omega.now.ticks || cp.at_tick.ticks > session.end_tick.ticks) {
            out.error = "replay checkpoint tick out of range";
            return out;
        }
        clock.advance_replay_to(w, cp.at_tick);
        const Blake3Hash cur_h = w.compute_authoritative_hash();
        if (cur_h != cp.state_hash) {
            out.steps_executed = clock.total_steps();
            out.commands_applied = clock.commands_applied();
            out.actual_final_hash = cur_h;
            out.error = "intermediate checkpoint hash mismatch at tick " + std::to_string(cp.at_tick.ticks);
            out.final_world = std::move(w);
            return out;
        }
        ++out.checkpoints_verified;
    }

    clock.advance_replay_to(w, session.end_tick);

    out.steps_executed = clock.total_steps();
    out.commands_applied = clock.commands_applied();
    out.actual_final_hash = w.compute_authoritative_hash();
    out.ok = (out.actual_final_hash == session.expected_final_hash);
    if (!out.ok) {
        out.error = "authoritative_hash mismatch after deterministic replay";
    }
    out.final_world = std::move(w);
    return out;
}

} // namespace islwe::simulation
