#include "islwe/simulation/living_world.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>
#include <sstream>

namespace islwe::simulation {

namespace {

// §10.2 Exact 12 Troglomorphic Species Catalog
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

// §10.3 Exact 18 Reference Goods Catalog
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

// §10.3 Exact 12 Gram-Balanced Production Recipes
inline const std::array<RecipeDef, 12> kRecipes = {{
    {0, "recipe.cultivate_rations", {{{0, 1}, {1, 2}, {0, 0}}}, 2, {{{2, 3}, {0, 0}}}, 1, 500, 0, 40'000},
    {1, "recipe.compost_substrate", {{{4, 2}, {0, 1}, {0, 0}}}, 2, {{{1, 4}, {0, 0}}}, 1, 0, 0, 20'000},
    {2, "recipe.smelt_iron", {{{6, 2}, {5, 1}, {0, 0}}}, 2, {{{8, 2}, {7, 6}}}, 2, 0, 1000, 30'000},
    {3, "recipe.smelt_iron_charcoal", {{{6, 2}, {3, 1}, {0, 0}}}, 2, {{{8, 1}, {7, 12}}}, 2, 1000, 1000, 35'000},
    {4, "recipe.refine_steel", {{{8, 1}, {5, 1}, {0, 0}}}, 2, {{{9, 1}, {7, 2}}}, 2, 0, 1000, 35'000},
    {5, "recipe.forge_tools", {{{8, 1}, {3, 1}, {0, 0}}}, 2, {{{11, 2}, {4, 2}}}, 2, 0, 0, 25'000},
    {6, "recipe.forge_pitons", {{{9, 1}, {0, 0}, {0, 0}}}, 1, {{{13, 4}, {0, 0}}}, 1, 0, 0, 18'000},
    {7, "recipe.braid_rope", {{{1, 3}, {0, 0}, {0, 0}}}, 1, {{{14, 1}, {4, 1}}}, 2, 0, 0, 16'000},
    {8, "recipe.press_lamp_oil", {{{2, 2}, {0, 0}, {0, 0}}}, 1, {{{10, 1}, {1, 1}}}, 2, 0, 0, 20'000},
    {9, "recipe.extract_sulfur", {{{6, 1}, {0, 0}, {0, 0}}}, 1, {{{15, 2}, {7, 4}}}, 2, 0, 0, 24'000},
    {10, "recipe.brew_medicine", {{{2, 1}, {15, 1}, {17, 1}}}, 3, {{{16, 4}, {7, 1}}}, 2, 0, 0, 32'000},
    {11, "recipe.salvage_broken_tool", {{{12, 1}, {0, 0}, {0, 0}}}, 1, {{{8, 1}, {4, 1}}}, 2, 0, 0, 12'000},
}};

inline std::int64_t sum_hold_goods_g(const world::HoldStockpile& h) noexcept {
    std::int64_t g = 0;
    for (std::size_t i = 0; i < 18; ++i)
        g += h.goods_units[i] * kGoods[i].unit_mass_g;
    return g;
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
    // Deduct inputs
    for (std::uint8_t i = 0; i < r.input_count; ++i) {
        h.goods_units[r.inputs[i].good_id] -= r.inputs[i].count;
    }
    // Produce outputs
    for (std::uint8_t i = 0; i < r.output_count; ++i) {
        h.goods_units[r.outputs[i].good_id] += r.outputs[i].count;
    }
    // Route conserved H2O vapor (1 g == 1 mL) and CO2 exhaust (1 g CO2 = 22,727 umol) into the crafting hold's chamber (AP4-B7).
    w.Hcal.conserved_vapor_sink_mL += r.hcal_h2o_sink_g;
    w.Hcal.conserved_co2_sink_g += r.hcal_co2_sink_g;
    if (!w.Hcal.chambers.empty() && r.hcal_co2_sink_g > 0) {
        std::size_t target_ch = (hold_index < w.Hcal.chambers.size()) ? hold_index : 0u;
        for (std::size_t ci = 0; ci < w.Hcal.chambers.size(); ++ci) {
            if (w.Hcal.chambers[ci].chunk == h.chunk) {
                target_ch = ci;
                break;
            }
        }
        w.Hcal.chambers[target_ch].gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CO2)] +=
            r.hcal_co2_sink_g * 22'727LL;
    }
    ++w.Xi.total_crafted_recipes;
    return true;
}

void run_world_genesis(world::World& w, std::uint32_t history_years) {
    ScopedDeterministicFp fp_guard;
    const std::uint32_t years = std::clamp<std::uint32_t>(history_years, 100u, 500u);
    auto st = derive_philox_stream(w.Omega.world_key, "ISLWE/GENESIS/HISTORY", w.Omega.master_seed, 0u);

    generation::geology::GeologyContext gctx{};
    gctx.world_key = w.Omega.world_key;
    gctx.geothermal_bias_mK_per_m = w.Omega.rules.identity.geothermal_bias_mK_per_m;

    // 1. Seed 3 cultural factions & holds (§10.4)
    static constexpr std::array<world::CultureId, 3> kCultures = {world::CultureId::Delver, world::CultureId::Deepfolk,
                                                                  world::CultureId::Wardens};
    static constexpr std::array<ChunkCoord3D, 3> kHoldChunks = {{{0, 0, 0}, {1, 0, 0}, {0, 0, -1}}};

    for (std::size_t i = 0; i < 3; ++i) {
        const auto plan = generation::constructed::plan_settlement(
            w.Omega.world_key, kHoldChunks[i],
            Vec3Mm{kHoldChunks[i].x * kChunkExtentMm, 0, kHoldChunks[i].z * kChunkExtentMm}, kCultures[i], w.A);
        world::FactionRecord f{};
        f.id = derive_stable_id(w.Omega.world_key, "ISLWE/FACTION", w.Omega.master_seed, static_cast<std::uint32_t>(i));
        f.name = plan.name + " Guild";
        f.culture = kCultures[i];
        f.home_hold = plan.hold_id;
        w.Sigma.factions.push_back(f);

        world::HoldStockpile hs{};
        hs.hold_id = plan.hold_id;
        hs.chunk = kHoldChunks[i];
        hs.name = plan.name;
        hs.credits = 5'000;
        // Initial physical supplies
        hs.goods_units = {20, 20, 15, 12, 10, 15, 16, 4, 8, 4, 10, 6, 4, 10, 8, 8, 6, 4};
        w.Xi.holds.push_back(hs);

        // Create conserved HydroChamberNode for each hold
        auto wp = chunk_to_world_center(MacroCoord{}, kHoldChunks[i]);
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        auto ch = generation::hydrology::make_hydro_chamber(w.Omega.world_key, kHoldChunks[i], 8'000LL, 20'000LL,
                                                            6'000LL, 16'384LL, (i == 2), geo);
        w.Hcal.chambers.push_back(ch);

        // Create monitored Hoek-Brown roof span
        const auto& ru = generation::geology::rock_unit_by_id(geo.rock_id);
        world::StructuralSpan sp{};
        sp.id = derive_stable_id(w.Omega.world_key, "ISLWE/SPAN", w.Omega.master_seed, static_cast<std::uint32_t>(i));
        sp.chunk = kHoldChunks[i];
        sp.center_mm =
            Vec3Mm{kHoldChunks[i].x * kChunkExtentMm + 16'384, 18'000, kHoldChunks[i].z * kChunkExtentMm + 16'384};
        sp.rock_unit_id = geo.rock_id;
        sp.gsi = geo.effective_gsi;
        sp.sigma_ci_mpa = ru.sigma_ci_mpa;
        sp.density_kg_m3 = ru.density_kg_m3;
        sp.span_mm = 6'400;
        sp.arch_thickness_mm = 2'400;
        sp.shoring_support_mm = 800;
        sp.depth_m = 160 + static_cast<std::int32_t>(i) * 80;
        sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
        w.Rho.spans.push_back(sp);

        // Create sunlight-free troglomorphic RegionEcology (ZERO solar)
        world::RegionEcology eco{};
        eco.region_chunk = kHoldChunks[i];
        eco.e_sulfide_iron = 180'000;
        eco.e_serpentinization_h2 = 45'000;
        eco.e_radiolysis = 22'000;
        eco.e_detritus = 95'000;
        eco.biomass_mg = {450'000, 120'000, 380'000, 260'000, 54'000, 48'000,
                          72'000,  42'000,  18'000,  21'000,  28'000, 9'500};
        w.Lambda.regions[kHoldChunks[i]] = eco;
    }

    // Link hold chambers hydraulically
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 11'000, 160, 65535, 120, 0, 0});
    w.Hcal.conduits.push_back(
        world::HydroConduitEdge{1, 2, world::HydraulicEdgeModelId::SluiceGate, 10'500, 140, 32768, 90, 0, 0});

    // 2. Seed initial entities: Player + 3 NPC surveyors/archivers
    {
        world::EntityRecord player{};
        player.id = derive_stable_id(w.Omega.world_key, "ISLWE/ENTITY/PLAYER", w.Omega.master_seed, 0u);
        player.kind = world::EntityKind::Player;
        player.tag = "player";
        player.pos = QuantizedWorldPoint{16'384, 12'000, 16'384};
        player.credits = 250;
        player.inventory_units[10] = 2; // lamp_oil
        player.inventory_units[13] = 4; // climb_piton
        player.inventory_units[14] = 2; // rope_coil
        w.E.entities.push_back(player);
    }
    for (std::uint32_t i = 0; i < 3; ++i) {
        world::EntityRecord npc{};
        npc.id = derive_stable_id(w.Omega.world_key, "ISLWE/ENTITY/NPC", w.Omega.master_seed, i);
        npc.kind = world::EntityKind::Npc;
        npc.tag = (i == 0) ? "surveyor" : ((i == 1) ? "miner_captain" : "archivist");
        npc.pos = QuantizedWorldPoint{kHoldChunks[i].x * kChunkExtentMm + 16'384, 12'000,
                                      kHoldChunks[i].z * kChunkExtentMm + 16'384};
        npc.faction_id = w.Sigma.factions[i].id;
        npc.credits = 400;
        w.E.entities.push_back(npc);
    }

    // 3. Simulate causal epochs across all 10 WorldEventTypes (0.9) (§10.1)
    const std::int64_t ticks_per_year = 31'536'000'000LL;
    const std::int64_t epoch_step = (static_cast<std::int64_t>(years) * ticks_per_year) / 12LL;
    std::int64_t hist_tick = -static_cast<std::int64_t>(years) * ticks_per_year;

    const StableId f0 = w.Sigma.factions[0].id;
    const StableId f1 = w.Sigma.factions[1].id;
    const StableId f2 = w.Sigma.factions[2].id;
    const ObjectId npc0 = w.E.entities[1].id;
    const ObjectId npc1 = w.E.entities[2].id;

    // Emit every single WorldEventType (0.9) causally
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::ExpeditionFounded, f0, StableId{},
                         {0, 0, 0}, {16384, 12000, 16384}, "First survey shaft sunk at Khar-Dum");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::OreVeinDiscovered, f0, StableId{},
                         {1, 0, 0}, {49152, 10000, 16384}, "Rich chalcopyrite contact skarn struck east");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::MineExcavated, f0, StableId{},
                         {1, 0, 0}, {49152, 8000, 16384}, "Counterweight hoist and timbered drifts driven");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::SettlementFounded, f1, StableId{},
                         {0, 0, -1}, {16384, 12000, -16384}, "Deepfolk cistern & mycelial terrace chartered");

    // Unique historical artifact with unbroken single-custodian ProvenanceRecord
    const ObjectId art_id = derive_stable_id(w.Omega.world_key, "ISLWE/ARTIFACT", w.Omega.master_seed, 0u);
    const std::uint64_t ev_forge = w.Theta.append_event(
        WorldTime{hist_tick += epoch_step}, world::WorldEventType::ArtifactForged, f0, art_id, {0, 0, 0},
        {16384, 12000, 16384}, "Gyroscopic brass survey transit forged at hydraulic forge");
    const std::uint64_t ev_xfer = w.Theta.append_event(
        WorldTime{hist_tick += epoch_step}, world::WorldEventType::CustodyTransferred, npc0, art_id, {1, 0, 0},
        {49152, 12000, 16384}, "Survey transit entrusted to eastern mining expedition");
    world::ProvenanceRecord art{};
    art.artifact_id = art_id;
    art.name = "Brass Transit of Khar-Dum";
    art.forged_at = WorldTime{hist_tick - epoch_step};
    art.current_custodian = npc1;
    art.current_chunk = {1, 0, 0};
    art.current_pos_mm = {49152, 12000, 16384};
    art.event_chain = {ev_forge, ev_xfer};
    w.Theta.artifacts.push_back(art);

    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::TreatyOrTrade, f0, f1, {0, 0, 0},
                         {16384, 12000, 16384}, "Iron-for-oil subterranean caravan compact ratified");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::SiegeOrSkirmish, f2, f0, {0, 0, -1},
                         {16384, 12000, -16384}, "Skirmish at Deepgate sluice bastion");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::AquiferFlood, StableId{}, f0,
                         {0, -1, 0}, {16384, -16000, 16384}, "Lower epiphreatic siphon breached during deep crosscut");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::RoofCollapse, StableId{}, f0,
                         {1, 0, 0}, {49152, 12000, 16384}, "East drift shale roof caved; drift sealed by talus");

    // Project retrospective archaeology into Dcal & M (§10.1)
    w.M.chunks[{0, -1, 0}].wetness_u16 = 60000u; // Flood mineral watermark
    w.M.chunks[{1, 0, 0}].soot_u16 = 28000u;     // Blast soot fan
    w.Dcal.chalk_blazes.push_back(
        world::ChalkBlaze{derive_stable_id(w.Omega.world_key, "ISLWE/BLAZE", w.Omega.master_seed, 0u),
                          {1, 0, 0},
                          {14000, 12500, 16000},
                          "UNSTABLE",
                          -1000});

    // 4. Populate subjective NPC Knowledge in Kappa (strictly distinct from objective Theta) (§1.3, §10.4)
    // NPC0 holds an OUTDATED belief that East Drift (1,0,0) is still open and uncollapsed (Kappa != Theta).
    auto& k0 = w.Kappa.agent_knowledge[npc0];
    k0.agent_id = npc0;
    k0.visited_chunks = {{0, 0, 0}, {0, 0, -1}, {1, 0, 0}};
    k0.beliefs.push_back(world::BeliefRecord{
        art_id,
        {0, 0, 0},
        "East drift open; Brass Transit stored in Khar-Dum vault",
        52000,
        WorldTime{-epoch_step * 4},
        true // Stale. Objective Theta moved artifact to (1,0,0) and collapsed East drift.
    });
    k0.maps.push_back(author_npc_parchment_map(w, npc0));

    // Seed an active survey expedition in Sigma
    world::ExpeditionCharter ex{};
    ex.charter_id = derive_stable_id(w.Omega.world_key, "ISLWE/EXPEDITION", w.Omega.master_seed, 0u);
    ex.hold_id = w.Xi.holds[0].hold_id;
    ex.members = {npc1};
    ex.filed_route = {{0, 0, 0}, {1, 0, 0}, {1, -1, 0}};
    ex.departed_at = WorldTime{0};
    ex.expected_return = WorldTime{600'000};
    ex.grace_ticks = 120'000;
    w.Sigma.expeditions.push_back(ex);

    // Initialize Rcal conserved stock summaries at R4 for origin holds
    for (std::size_t i = 0; i < 3; ++i) {
        transition_region_tier(w, kHoldChunks[i], world::RealizationTier::R4);
    }

    (void)st;
}

void step_ecology(world::World& w, std::int32_t dt_ms, JobSystem* jobs) {
    if (dt_ms <= 0 || w.Lambda.regions.empty()) return;
    // Zero solar photosynthesis; E_in = sulfide_iron + serpentinization_H2 + radiolysis + detritus (§10.2)
    std::vector<world::RegionEcology*> regs;
    regs.reserve(w.Lambda.regions.size());
    for (auto& [cc, reg] : w.Lambda.regions) {
        (void)cc;
        regs.push_back(&reg);
    }

    auto update_region = [dt_ms, &regs](std::size_t idx) {
        auto& reg = *regs[idx];
        const std::int64_t e_in = reg.e_sulfide_iron + reg.e_serpentinization_h2 + reg.e_radiolysis + reg.e_detritus;
        const std::int64_t prod_gain = (e_in * dt_ms) / 100'000LL;

        // Trophic 0 producers (indices 0.3) grow from geochemical/detrital flux
        for (int i = 0; i < 4; ++i) {
            const std::int64_t cap = std::max<std::int64_t>(50'000LL, e_in * 4LL);
            reg.biomass_mg[i] = std::min(cap, std::max<std::int64_t>(0LL, reg.biomass_mg[i] + prod_gain / 4));
        }

        // Trophic 1 grazers (indices 4.7) consume Trophic 0 with trophic transfer efficiency eta <= 0.15
        std::int64_t t0_sum = reg.biomass_mg[0] + reg.biomass_mg[1] + reg.biomass_mg[2] + reg.biomass_mg[3];
        const std::int64_t graze_total = std::min(t0_sum / 100LL, (t0_sum * dt_ms) / 500'000LL);
        if (graze_total > 0) {
            std::int64_t rem = graze_total;
            for (int i = 0; i < 4 && rem > 0; ++i) {
                const std::int64_t take = std::min(reg.biomass_mg[i], rem / (4 - i) + 1);
                reg.biomass_mg[i] -= take;
                rem -= take;
            }
            const std::int64_t t1_gain = ((graze_total - rem) * 15LL) / 100LL;
            for (int i = 4; i < 8; ++i) {
                reg.biomass_mg[i] = std::max<std::int64_t>(0LL, reg.biomass_mg[i] + t1_gain / 4);
            }
        }

        // Trophic 2 predators (indices 8.11) consume Trophic 1 with eta <= 0.15
        std::int64_t t1_sum = reg.biomass_mg[4] + reg.biomass_mg[5] + reg.biomass_mg[6] + reg.biomass_mg[7];
        const std::int64_t pred_total = std::min(t1_sum / 100LL, (t1_sum * dt_ms) / 600'000LL);
        if (pred_total > 0) {
            std::int64_t rem = pred_total;
            for (int i = 4; i < 8 && rem > 0; ++i) {
                const std::int64_t take = std::min(reg.biomass_mg[i], rem / (8 - i) + 1);
                reg.biomass_mg[i] -= take;
                rem -= take;
            }
            const std::int64_t t2_gain = ((pred_total - rem) * 15LL) / 100LL;
            for (int i = 8; i < 12; ++i) {
                reg.biomass_mg[i] = std::max<std::int64_t>(0LL, reg.biomass_mg[i] + t2_gain / 4);
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && regs.size() >= 2u) {
        jobs->parallel_for_deterministic(regs.size(), update_region);
    } else {
        for (std::size_t i = 0; i < regs.size(); ++i)
            update_region(i);
    }
}

void step_economy(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0) return;
    // Advance physical caravans in real travel ticks (zero instantaneous stock teleportation) (§10.3)
    for (auto it = w.Xi.caravans.begin(); it != w.Xi.caravans.end();) {
        it->remaining_ticks -= dt_ms;
        if (it->remaining_ticks <= 0) {
            // Deliver cargo physically to destination hold
            for (auto& h : w.Xi.holds) {
                if (h.hold_id == it->to_hold && it->good_id < 18u) {
                    h.goods_units[it->good_id] += it->units;
                    break;
                }
            }
            it = w.Xi.caravans.erase(it);
        } else {
            ++it;
        }
    }
}

SensoryResult evaluate_sensory_detection(const SensoryQuery& q) noexcept {
    SensoryResult r{};

    // 1. Photonic Sight (§10.4):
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

    // 2. Topological Hearing (§10.4 & §14.2):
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

std::uint32_t step_expeditions_and_rescues(world::World& w) {
    if (!w.Omega.rules.gameplay.enable_rescue_expeditions) return 0u;
    std::uint32_t dispatched = 0u;
    std::vector<world::ExpeditionCharter> new_rescues;

    for (auto& ex : w.Sigma.expeditions) {
        if (ex.returned || ex.rescue_dispatched) continue;
        if (ex.trapped && w.Omega.now.ticks > ex.expected_return.ticks + ex.grace_ticks) {
            // Automatically commission a Rescue Expedition carrying safety lamp, pitons, rope, medicine (§10.4)
            ex.rescue_dispatched = true;
            world::ExpeditionCharter rescue{};
            rescue.charter_id = derive_stable_id(
                w.Omega.world_key, "ISLWE/RESCUE",
                std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(&ex.charter_id), sizeof(StableId)),
                static_cast<std::uint32_t>(w.Sigma.expeditions.size() + new_rescues.size()));
            rescue.hold_id = ex.hold_id;
            rescue.filed_route = ex.filed_route;
            rescue.departed_at = w.Omega.now;
            rescue.expected_return = WorldTime{w.Omega.now.ticks + 300'000};
            ex.rescue_charter_id = rescue.charter_id;

            // Spawn physical Rescue Party entity provisioned with pitons (13), rope (14), medicine (16), intact safety
            // lamp
            world::EntityRecord rescuer{};
            rescuer.id =
                derive_stable_id(w.Omega.world_key, "ISLWE/RESCUER",
                                 std::span<const std::uint8_t>(
                                     reinterpret_cast<const std::uint8_t*>(&rescue.charter_id), sizeof(StableId)),
                                 0u);
            rescuer.kind = world::EntityKind::Npc;
            rescuer.tag = "rescue_expedition";
            rescuer.safety_lamp_intact = true;
            rescuer.inventory_units[13] = 4; // climb_piton
            rescuer.inventory_units[14] = 2; // rope_coil
            rescuer.inventory_units[16] = 4; // medicine
            w.E.entities.push_back(rescuer);
            rescue.members.push_back(rescuer.id);

            new_rescues.push_back(std::move(rescue));
            ++dispatched;
        }
    }

    for (auto& nr : new_rescues) {
        w.Sigma.expeditions.push_back(std::move(nr));
    }
    return dispatched;
}

world::ParchmentMapItem author_npc_parchment_map(world::World& w, ObjectId npc_id) {
    world::ParchmentMapItem map{};
    map.author_id = npc_id;
    map.authored_at = w.Omega.now;
    map.map_id = derive_stable_id(
        w.Omega.world_key, "ISLWE/PARCHMENT-MAP",
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(&npc_id), sizeof(ObjectId)),
        static_cast<std::uint32_t>(w.Omega.now.ticks & 0xFFFFFFFFLL));

    auto it = w.Kappa.agent_knowledge.find(npc_id);
    if (it != w.Kappa.agent_knowledge.end()) {
        // Strictly derived from subjective Kappa_a — NEVER reads Theta directly. (§1.3, §10.4)
        map.known_chunks = it->second.visited_chunks;
        for (const auto& b : it->second.beliefs) {
            map.annotations.push_back(b.claim);
            if (b.stale_or_distorted) map.contains_outdated_drift = true;
        }
    }
    return map;
}

void transition_region_tier(world::World& w, ChunkCoord3D region, world::RealizationTier target_tier) {
    auto& rec = w.Rcal.regions[region];
    rec.region_chunk = region;
    rec.tier = target_tier;

    // Recompute exact conserved stocks for this region across Hcal, Lambda, Xi, Theta
    std::int64_t water = 0;
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.chunk == region) water += ch.water_mL;
    }
    std::int64_t bio = 0;
    if (auto it = w.Lambda.regions.find(region); it != w.Lambda.regions.end()) {
        for (std::int64_t m : it->second.biomass_mg)
            bio += m;
    }
    std::int64_t goods_g = 0;
    std::int64_t credits = 0;
    for (const auto& h : w.Xi.holds) {
        if (h.chunk == region) {
            goods_g += sum_hold_goods_g(h);
            credits += h.credits;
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
    }
    return true;
}

void step_world_tick(world::World& w, std::int32_t dt_ms, JobSystem* jobs) {
    ScopedDeterministicFp fp_guard;
    w.Omega.now.ticks += dt_ms;
    step_hydrology(w, dt_ms);
    step_flash_flood_grids(w, dt_ms, jobs);
    step_acid_mine_drainage(w, dt_ms, jobs);
    step_three_zone_gases_and_wind(w, dt_ms, jobs);
    step_spatial_gas_grids(w, dt_ms, jobs);
    (void)step_fire_and_deflagration(w, dt_ms);
    (void)structure::step_rock_mechanics(w, jobs);
    step_ecology(w, dt_ms, jobs);
    step_economy(w, dt_ms);
    (void)step_expeditions_and_rescues(w);
}

void apply_recorded_command(world::World& w, const RecordedCommand& cmd) {
    if (cmd.command_type == "craft") {
        if (cmd.arg0 >= 0 && cmd.arg1 >= 0) {
            (void)execute_recipe(w, static_cast<std::size_t>(cmd.arg0), static_cast<std::uint8_t>(cmd.arg1));
        }
    } else if (cmd.command_type == "sluice") {
        if (cmd.arg0 >= 0 && static_cast<std::size_t>(cmd.arg0) < w.Hcal.conduits.size()) {
            auto& edge = w.Hcal.conduits[static_cast<std::size_t>(cmd.arg0)];
            const std::uint16_t prev_ap = edge.aperture_u16;
            const auto ap = static_cast<std::uint16_t>(std::clamp<std::int64_t>(cmd.arg1, 0LL, 65535LL));
            edge.aperture_u16 = ap;
            w.Dcal.sluice_apertures[StableId{0x5101CEull, static_cast<std::uint64_t>(cmd.arg0)}] = ap;
            // Opening a sluice gate with water head difference triggers a conserved FlashFloodGrid surge (AP4-A1)
            if (ap > prev_ap && edge.node_a < w.Hcal.chambers.size() && edge.node_b < w.Hcal.chambers.size()) {
                const auto& ca = w.Hcal.chambers[edge.node_a];
                const auto& cb = w.Hcal.chambers[edge.node_b];
                auto level_mm = [](const world::HydroChamberNode& c) noexcept -> std::int64_t {
                    if (c.capacity_mL <= 0) return c.floor_y_mm;
                    const std::int64_t h = std::max<std::int64_t>(1000LL, c.ceil_y_mm - c.floor_y_mm);
                    const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, c.water_mL)),
                                                        static_cast<std::uint64_t>(h));
                    return c.floor_y_mm +
                           std::min(h, static_cast<std::int64_t>(
                                           wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(c.capacity_mL))).lo));
                };
                const std::int64_t dh = level_mm(ca) - level_mm(cb);
                if (dh > 350LL || dh < -350LL) {
                    const std::uint32_t donor_i = (dh > 0) ? edge.node_a : edge.node_b;
                    const std::uint32_t recv_i = (dh > 0) ? edge.node_b : edge.node_a;
                    const std::int64_t surge_mL = std::min<std::int64_t>(w.Hcal.chambers[donor_i].water_mL / 10LL, 250'000LL);
                    if (surge_mL > 0) {
                        (void)inject_flash_flood_surge(w, donor_i, w.Hcal.chambers[recv_i].chunk, 16, 16, surge_mL, recv_i);
                    }
                }
            }
        }
    } else if (cmd.command_type == "excavate") {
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
            const std::int64_t dist_c = std::max(
                {std::llabs(ch.chunk.x - cmd.chunk.x), std::llabs(ch.chunk.y - cmd.chunk.y), std::llabs(ch.chunk.z - cmd.chunk.z)});
            if (dist_c > 1) continue;
            const std::int64_t h_span = std::max<std::int64_t>(1000LL, ch.ceil_y_mm - ch.floor_y_mm);
            const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(ch.water_mL), static_cast<std::uint64_t>(h_span));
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
        const std::uint32_t parent_ch =
            (cmd.arg0 >= 0 && static_cast<std::size_t>(cmd.arg0) < w.Hcal.chambers.size())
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
            w.E.entities.push_back(world::EntityRecord{StableId{1, 1}, world::EntityKind::Player, "player"});
            p_ent = &w.E.entities.back();
        }
        p_ent->pos = QuantizedWorldPoint{cmd.arg0, cmd.arg1, cmd.arg2};
        p_ent->posture = static_cast<std::uint8_t>(cmd.arg3 & 0xFF);
        p_ent->lantern_lit = ((cmd.arg3 >> 8) & 1LL) != 0;
        const std::int64_t hp_packed = (cmd.arg3 >> 16);
        if (hp_packed > 0) {
            p_ent->health_hp = static_cast<std::int32_t>(std::clamp<std::int64_t>(hp_packed, 0LL, 100LL));
        }
    } else if (cmd.command_type == "surge") {
        if (cmd.arg0 >= 0) {
            (void)inject_flash_flood_surge(w, static_cast<std::uint32_t>(cmd.arg0), cmd.chunk,
                                           static_cast<int>(cmd.arg1), static_cast<int>(cmd.arg2), cmd.arg3, 0u);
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
        if (anchor_kind != 0u) {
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
                anc.kind = (anchor_kind == 1u) ? "settlement" : ((anchor_kind == 2u) ? "dungeon" : "mine");
                anc.bounds = AabbMm{Vec3Mm{c.x * kChunkExtentMm + 2000LL, c.y * kChunkExtentMm + 2000LL,
                                           c.z * kChunkExtentMm + 2000LL},
                                    Vec3Mm{(c.x + 1) * kChunkExtentMm - 2000LL, (c.y + 1) * kChunkExtentMm - 2000LL,
                                           (c.z + 1) * kChunkExtentMm - 2000LL}};
                anc.priority = (anchor_kind == 1u) ? 200u : 120u;
                (void)w.A.try_reserve(anc);
            }
        }
        generation::geology::GeologyContext gctx{};
        gctx.world_key = w.Omega.world_key;
        gctx.geothermal_bias_mK_per_m = w.Omega.rules.identity.geothermal_bias_mK_per_m;
        gctx.karst_solubility_scale_u16 = w.Omega.rules.identity.karst_solubility_scale_u16;
        gctx.ore_richness_u16 = w.Omega.rules.identity.ore_richness_u16;
        auto wp = chunk_to_world_center(MacroCoord{}, c);
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        const std::uint64_t a2 = static_cast<std::uint64_t>(cmd.arg2);
        const std::int64_t rad_mm = std::clamp<std::int64_t>(static_cast<std::int64_t>(a2 & 0xFFFFFFFFull), 4000LL, 14000LL);
        const std::int32_t span_mm =
            static_cast<std::int32_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>((a2 >> 32u) & 0xFFFFFFFFull), 5200LL, 9200LL));
        const bool has_water = ((flags >> 6u) & 1u) != 0u;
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
            const std::int64_t ceil_mm = std::max(floor_mm + 4500LL, cmd.arg1);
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
            sp.arch_thickness_mm = 2'400;
            sp.shoring_support_mm = is_delver_mine ? 1'200 : 600;
            const std::int64_t depth_mm = std::max<std::int64_t>(0LL, -sp.center_mm.y);
            sp.depth_m = static_cast<std::int32_t>(std::max<std::int64_t>(80LL, depth_mm / 1000LL));
            sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
            w.Rho.spans.push_back(sp);
        }

        // Register active fault strain tracker when chunk intersects a dipping fault damage zone (§6.3, AP3-A1)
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
                bf.temperature_mK = 880'000;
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
    } else if (cmd.command_type == "silt_disturb") {
        const std::int32_t target_q16 = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 121'242LL));
        for (auto& ch : w.Hcal.chambers) {
            if (ch.chunk == cmd.chunk) {
                ch.silt_turbidity_q16 = std::max(ch.silt_turbidity_q16, target_q16);
                break;
            }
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
    } else if (cmd.command_type == "shore") {
        const std::int32_t add_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg0 > 0 ? cmd.arg0 : 1200LL, 100LL, 3200LL));
        for (auto& sp : w.Rho.spans) {
            if (sp.chunk == cmd.chunk) {
                const std::int64_t sf_before = structure::compute_hoek_brown_sf_q16(sp);
                sp.shoring_support_mm = std::min<std::int32_t>(std::max(0, sp.span_mm - 500), sp.shoring_support_mm + add_mm);
                std::int64_t sf_after = structure::compute_hoek_brown_sf_q16(sp);
                while (sf_after < sf_before + 39'322LL && sp.shoring_support_mm + 300 < sp.span_mm - 500) {
                    sp.shoring_support_mm += 300;
                    sf_after = structure::compute_hoek_brown_sf_q16(sp);
                }
                sp.safety_factor_q16 = sf_after;
                break;
            }
        }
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
        w.Dcal.guidelines.push_back(
            world::GuidelineAnchor{gid, start_mm, end_mm, static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3, 0LL, 100'000LL))});
    } else if (cmd.command_type == "collapse_pair") {
        const std::int32_t rad_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg3 > 0 ? cmd.arg3 : 1650LL, 256LL, 4000LL));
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
        // Record accurate gyroscopic transit survey measurement into subjective epistemic channel Kappa (§9.3.2, AP3-A8)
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
        // Apply joined CalciteColumn roof support into Rho and active stalactite tip drips into Psi & Hcal (§7.4, AP3-A10)
        const std::int32_t col_support_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg0, 0LL, 4000LL));
        const std::int32_t drip_tips = static_cast<std::int32_t>(std::clamp<std::int64_t>(cmd.arg1, 0LL, 32LL));
        if (col_support_mm > 0) {
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == cmd.chunk) {
                    sp.shoring_support_mm =
                        std::min<std::int32_t>(std::max(0, sp.span_mm - 500), std::max(sp.shoring_support_mm, col_support_mm));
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
            world::HydroChamberNode* dst = nullptr;
            world::HydroChamberNode* above = nullptr;
            for (auto& ch : w.Hcal.chambers) {
                if (ch.chunk == cmd.chunk) dst = &ch;
                if (ch.chunk == ChunkCoord3D{cmd.chunk.x, cmd.chunk.y + 1, cmd.chunk.z}) above = &ch;
            }
            if (dst && dst->water_mL + drip_mL <= dst->capacity_mL) {
                if (above && above->water_mL >= drip_mL) {
                    above->water_mL -= drip_mL;
                    dst->water_mL += drip_mL;
                } else if (w.Hcal.conserved_vapor_sink_mL >= drip_mL) {
                    w.Hcal.conserved_vapor_sink_mL -= drip_mL;
                    dst->water_mL += drip_mL;
                }
            }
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

std::uint32_t ClockSession::advance_real_time_with_callback(world::World& w, std::int32_t elapsed_ms,
                                                            const std::function<void(std::int32_t)>& pre_step_cb,
                                                            JobSystem* jobs, std::uint32_t max_steps_per_call) {
    const std::int32_t clamped_elapsed = std::max<std::int32_t>(0, elapsed_ms);
    const std::int64_t cap_ms = static_cast<std::int64_t>(std::max(1u, max_steps_per_call)) *
                                static_cast<std::int64_t>(fixed_step_ms_);
    accumulator_ms_ = static_cast<std::int32_t>(
        std::min<std::int64_t>(static_cast<std::int64_t>(accumulator_ms_) + clamped_elapsed, cap_ms));
    std::uint32_t steps = 0;
    while (accumulator_ms_ >= fixed_step_ms_ && steps < max_steps_per_call) {
        if (pre_step_cb) pre_step_cb(fixed_step_ms_);
        step_world_tick(w, fixed_step_ms_, jobs);
        accumulator_ms_ -= fixed_step_ms_;
        ++steps;
        ++total_steps_;
    }
    return steps;
}

std::uint32_t ClockSession::advance_real_time(world::World& w, std::int32_t elapsed_ms, JobSystem* jobs,
                                              std::uint32_t max_steps_per_call) {
    return advance_real_time_with_callback(w, elapsed_ms, {}, jobs, max_steps_per_call);
}

void ClockSession::advance_turn(world::World& w, std::int32_t turn_ms, JobSystem* jobs) {
    const std::int32_t total = std::max<std::int32_t>(fixed_step_ms_, turn_ms);
    std::int32_t rem = total;
    while (rem > 0) {
        const std::int32_t dt = std::min(rem, fixed_step_ms_);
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
        const std::int32_t dt =
            static_cast<std::int32_t>(std::min<std::int64_t>(fixed_step_ms_, target_tick.ticks - w.Omega.now.ticks));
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
    payload["format"] = "ISLWE-REPLAY-V2";
    payload["master_seed_hex"] = hex_encode(master_seed);
    payload["preset_id"] = preset_id;
    payload["history_years"] = static_cast<std::int64_t>(history_years);
    payload["fixed_step_ms"] = static_cast<std::int64_t>(fixed_step_ms);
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

Result<ReplaySession> ReplaySession::from_json_verified(std::string_view json_text) {
    auto parsed = parse_json(json_text);
    if (!parsed) return std::unexpected(parsed.error());
    if (!parsed->is_object()) {
        return std::unexpected(
            Error{FailureKind::SchemaFailure, "replay root must be JSON object", "ReplaySession::from_json_verified"});
    }
    const auto& root = parsed->as_object();
    auto it_pay = root.find("payload");
    auto it_sig = root.find("session_blake3");
    if (it_pay == root.end() || !it_pay->second.is_object() || it_sig == root.end() || !it_sig->second.is_string()) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "missing replay payload or session_blake3",
                                     "ReplaySession::from_json_verified"});
    }

    const std::string canonical_payload = it_pay->second.to_canonical_json();
    const Blake3Hash actual_sig = blake3_hash(canonical_payload);
    auto exp_sig_bytes = hex_decode(it_sig->second.as_string());
    if (!exp_sig_bytes || exp_sig_bytes->size() != 32u ||
        !std::equal(actual_sig.begin(), actual_sig.end(), exp_sig_bytes->begin())) {
        return std::unexpected(Error{FailureKind::ChecksumFailure, "replay session_blake3 integrity check failed",
                                     "ReplaySession::from_json_verified"});
    }

    const auto& p = it_pay->second.as_object();
    auto it_fmt = p.find("format");
    if (it_fmt == p.end() || !it_fmt->second.is_string() || it_fmt->second.as_string() != "ISLWE-REPLAY-V2") {
        return std::unexpected(Error{FailureKind::SchemaFailure, "unsupported replay format version",
                                     "ReplaySession::from_json_verified"});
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
            Error{FailureKind::SchemaFailure, "missing master_seed_hex", "ReplaySession::from_json_verified"});
    }
    auto seed_bytes = hex_decode(it_seed->second.as_string());
    if (!seed_bytes || seed_bytes->size() != 16u) {
        return std::unexpected(
            Error{FailureKind::SchemaFailure, "invalid master_seed_hex", "ReplaySession::from_json_verified"});
    }
    std::copy(seed_bytes->begin(), seed_bytes->end(), s.master_seed.begin());

    auto it_preset = p.find("preset_id");
    if (it_preset != p.end()) {
        if (!it_preset->second.is_string()) {
            return std::unexpected(
                Error{FailureKind::SchemaFailure, "preset_id must be a string", "ReplaySession::from_json_verified"});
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
            return std::unexpected(Error{FailureKind::SchemaFailure, std::string(key) + " must be an integer",
                                         "ReplaySession::from_json_verified"});
        }
        const std::int64_t v = it->second.as_int();
        if (v < lo || v > hi) {
            return std::unexpected(Error{FailureKind::ParserBoundFailure, std::string(key) + " out of allowed bounds",
                                         "ReplaySession::from_json_verified"});
        }
        out_val = v;
        return true;
    };

    static constexpr std::int64_t kMaxReplayEndTick = 86'400'000LL; // 24 h of simulated ticks (1 tick = 1 ms)
    static constexpr std::int64_t kMaxReplaySteps = 1'000'000LL;
    static constexpr std::size_t kMaxReplayCommands = 100'000u;
    static constexpr std::size_t kMaxReplayCheckpoints = 10'000u;

    std::int64_t hist_v = 200, step_v = 50, end_v = 0;
    if (auto r = read_bounded_int("history_years", 200, 1, 5000, hist_v); !r) return std::unexpected(r.error());
    if (auto r = read_bounded_int("fixed_step_ms", 50, 1, 10000, step_v); !r) return std::unexpected(r.error());
    if (auto r = read_bounded_int("end_tick", 0, 0, kMaxReplayEndTick, end_v); !r) return std::unexpected(r.error());
    if (end_v / step_v > kMaxReplaySteps) {
        return std::unexpected(Error{FailureKind::ParserBoundFailure,
                                     "replay step count (end_tick / fixed_step_ms) exceeds limit",
                                     "ReplaySession::from_json_verified"});
    }
    s.history_years = static_cast<std::uint32_t>(hist_v);
    s.fixed_step_ms = static_cast<std::int32_t>(step_v);
    s.end_tick = WorldTime{end_v};

    if (!decode_hash32("identity_hash", s.identity_hash) || !decode_hash32("gameplay_hash", s.gameplay_hash) ||
        !decode_hash32("expected_final_hash", s.expected_final_hash)) {
        return std::unexpected(Error{FailureKind::SchemaFailure, "invalid replay verification hashes",
                                     "ReplaySession::from_json_verified"});
    }

    if (auto it_cmds = p.find("commands"); it_cmds != p.end()) {
        if (!it_cmds->second.is_array()) {
            return std::unexpected(
                Error{FailureKind::SchemaFailure, "commands must be an array", "ReplaySession::from_json_verified"});
        }
        const auto& arr = it_cmds->second.as_array();
        if (arr.size() > kMaxReplayCommands) {
            return std::unexpected(Error{FailureKind::ParserBoundFailure, "replay commands exceed limit",
                                         "ReplaySession::from_json_verified"});
        }
        s.commands.reserve(arr.size());
        for (const auto& item : arr) {
            if (!item.is_object()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "replay command entry must be object",
                                             "ReplaySession::from_json_verified"});
            }
            const auto& co = item.as_object();
            RecordedCommand rc{};
            auto it_t = co.find("at_tick");
            if (it_t != co.end() && !it_t->second.is_int()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "command at_tick must be int",
                                             "ReplaySession::from_json_verified"});
            }
            const std::int64_t cmd_tick = (it_t != co.end()) ? it_t->second.as_int(0) : 0;
            if (cmd_tick < 0 || cmd_tick > s.end_tick.ticks) {
                return std::unexpected(Error{FailureKind::ParserBoundFailure, "command at_tick out of range",
                                             "ReplaySession::from_json_verified"});
            }
            rc.at_tick = WorldTime{cmd_tick};
            auto it_ty = co.find("type");
            if (it_ty == co.end() || !it_ty->second.is_string() || it_ty->second.as_string().empty()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "command type must be non-empty string",
                                             "ReplaySession::from_json_verified"});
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
                    return std::unexpected(Error{FailureKind::SchemaFailure, "command tag must be string",
                                                 "ReplaySession::from_json_verified"});
                }
                rc.tag = it_tag->second.as_string();
            }
            s.commands.push_back(std::move(rc));
        }
    }
    if (auto it_cps = p.find("checkpoints"); it_cps != p.end()) {
        if (!it_cps->second.is_array()) {
            return std::unexpected(Error{FailureKind::SchemaFailure, "checkpoints must be an array",
                                         "ReplaySession::from_json_verified"});
        }
        const auto& carr = it_cps->second.as_array();
        if (carr.size() > kMaxReplayCheckpoints) {
            return std::unexpected(Error{FailureKind::ParserBoundFailure, "replay checkpoints exceed limit",
                                         "ReplaySession::from_json_verified"});
        }
        s.checkpoints.reserve(carr.size());
        for (const auto& item : carr) {
            if (!item.is_object()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "replay checkpoint entry must be object",
                                             "ReplaySession::from_json_verified"});
            }
            const auto& cpo = item.as_object();
            auto it_h = cpo.find("state_hash");
            if (it_h == cpo.end() || !it_h->second.is_string()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "invalid replay checkpoint hash",
                                             "ReplaySession::from_json_verified"});
            }
            auto hb = hex_decode(it_h->second.as_string());
            if (!hb || hb->size() != 32u) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "invalid replay checkpoint hash length",
                                             "ReplaySession::from_json_verified"});
            }
            auto it_ct = cpo.find("at_tick");
            if (it_ct != cpo.end() && !it_ct->second.is_int()) {
                return std::unexpected(Error{FailureKind::SchemaFailure, "checkpoint at_tick must be int",
                                             "ReplaySession::from_json_verified"});
            }
            const std::int64_t cp_tick = (it_ct != cpo.end()) ? it_ct->second.as_int(0) : 0;
            if (cp_tick < 0 || cp_tick > s.end_tick.ticks) {
                return std::unexpected(Error{FailureKind::ParserBoundFailure, "checkpoint at_tick out of range",
                                             "ReplaySession::from_json_verified"});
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
        return std::unexpected(Error{FailureKind::InputValidationFailure,
                                     "failed to open replay file: " + path.string(), "ReplaySession::load_from_file"});
    }
    const auto sz = ifs.tellg();
    const ParserLimits limits{};
    if (sz < 0 || static_cast<std::uint64_t>(sz) > limits.max_json_bytes) {
        return std::unexpected(Error{FailureKind::ParserBoundFailure,
                                     "replay file exceeds max_json_bytes limit", "ReplaySession::load_from_file"});
    }
    std::string text(static_cast<std::size_t>(sz), '\0');
    ifs.seekg(0, std::ios::beg);
    if (!text.empty() && !ifs.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return std::unexpected(Error{FailureKind::InternalInvariantFailure, "failed to read replay file",
                                     "ReplaySession::load_from_file"});
    }
    return from_json_verified(text);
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

    ClockSession clock(ClockDriverKind::Replay, session.fixed_step_ms);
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
