#include "islwe/simulation/living_world.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <set>

namespace islwe::simulation {

namespace {

// §10.2 Exact 12 Troglomorphic Species Catalog
inline const std::array<SpeciesDef, 12> kSpecies = {{
    {0,  "species.chemo_mat",          0,   1'000, 0, 4, false},
    {1,  "species.abyssal_lithotroph", 0,     800, 4, 5, false},
    {2,  "species.glow_fungus",        0,  25'000, 0, 3, false},
    {3,  "species.mycelial_cord",      0,  15'000, 1, 3, false},
    {4,  "species.cave_isopod",        1,   1'800, 0, 3, false},
    {5,  "species.cave_cricket",       1,   3'200, 0, 2, false},
    {6,  "species.blind_cavefish",     1,  18'000, 1, 3, true },
    {7,  "species.vent_tubeworm",      1, 140'000, 3, 5, true },
    {8,  "species.snare_glowworm",     2,   4'500, 0, 2, true },
    {9,  "species.cave_salamander",    2,  42'000, 0, 3, true },
    {10, "species.cave_bat",           2,  28'000, 0, 1, false},
    {11, "species.echo_stalker",       2, 950'000, 2, 4, true },
}};

// §10.3 Exact 18 Reference Goods Catalog
inline const std::array<GoodDef, 18> kGoods = {{
    {0,  "good.water",             4, 1000},
    {1,  "good.organic_substrate", 6,  500},
    {2,  "good.rations",          12,  500},
    {3,  "good.timber",           14, 4000},
    {4,  "good.wood_scrap",        2,  500},
    {5,  "good.coal_lump",        16, 2000},
    {6,  "good.ore_lump",         20, 3000},
    {7,  "good.slag",              2,  500},
    {8,  "good.iron_ingot",       52, 2000},
    {9,  "good.steel_ingot",      90, 2000},
    {10, "good.lamp_oil",         24,  500},
    {11, "good.tools",            80, 2500},
    {12, "good.broken_tool",      15, 2500},
    {13, "good.climb_piton",      35,  500},
    {14, "good.rope_coil",        38, 1000},
    {15, "good.sulfur_salt",      28,  500},
    {16, "good.medicine",         65,  250},
    {17, "good.crystal_shard",    95,  500},
}};

// §10.3 Exact 12 Gram-Balanced Production Recipes
inline const std::array<RecipeDef, 12> kRecipes = {{
    {0,  "recipe.cultivate_rations",    {{{0,1},{1,2},{0,0}}}, 2, {{{2,3},{0,0}}},  1,  500,    0, 40'000},
    {1,  "recipe.compost_substrate",    {{{4,2},{0,1},{0,0}}}, 2, {{{1,4},{0,0}}},  1,    0,    0, 20'000},
    {2,  "recipe.smelt_iron",           {{{6,2},{5,1},{0,0}}}, 2, {{{8,2},{7,6}}},  2,    0, 1000, 30'000},
    {3,  "recipe.smelt_iron_charcoal",  {{{6,2},{3,1},{0,0}}}, 2, {{{8,1},{7,12}}}, 2, 1000, 1000, 35'000},
    {4,  "recipe.refine_steel",         {{{8,1},{5,1},{0,0}}}, 2, {{{9,1},{7,2}}},  2,    0, 1000, 35'000},
    {5,  "recipe.forge_tools",          {{{8,1},{3,1},{0,0}}}, 2, {{{11,2},{4,2}}}, 2,    0,    0, 25'000},
    {6,  "recipe.forge_pitons",         {{{9,1},{0,0},{0,0}}}, 1, {{{13,4},{0,0}}}, 1,    0,    0, 18'000},
    {7,  "recipe.braid_rope",           {{{1,3},{0,0},{0,0}}}, 1, {{{14,1},{4,1}}}, 2,    0,    0, 16'000},
    {8,  "recipe.press_lamp_oil",       {{{2,2},{0,0},{0,0}}}, 1, {{{10,1},{1,1}}}, 2,    0,    0, 20'000},
    {9,  "recipe.extract_sulfur",       {{{6,1},{0,0},{0,0}}}, 1, {{{15,2},{7,4}}}, 2,    0,    0, 24'000},
    {10, "recipe.brew_medicine",        {{{2,1},{15,1},{17,1}}},3,{{{16,4},{7,1}}}, 2,    0,    0, 32'000},
    {11, "recipe.salvage_broken_tool",  {{{12,1},{0,0},{0,0}}},1, {{{8,1},{4,1}}},  2,    0,    0, 12'000},
}};

inline std::int64_t sum_hold_goods_g(const world::HoldStockpile& h) noexcept {
    std::int64_t g = 0;
    for (std::size_t i = 0; i < 18; ++i) g += h.goods_units[i] * kGoods[i].unit_mass_g;
    return g;
}

} // namespace

const std::array<SpeciesDef, 12>& species_catalog() noexcept { return kSpecies; }
const std::array<GoodDef, 18>& goods_catalog() noexcept { return kGoods; }
const std::array<RecipeDef, 12>& recipes_catalog() noexcept { return kRecipes; }

bool verify_recipe_gram_balance(const RecipeDef& r,
                                std::int64_t* inputs_g_out,
                                std::int64_t* outputs_plus_sinks_g_out) noexcept
{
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
    // Route conserved H2O vapor (1 g == 1 mL) and CO2 exhaust (1 g CO2 = 22,727 umol) into Hcal!
    w.Hcal.conserved_vapor_sink_mL += r.hcal_h2o_sink_g;
    w.Hcal.conserved_co2_sink_g += r.hcal_co2_sink_g;
    if (!w.Hcal.chambers.empty() && r.hcal_co2_sink_g > 0) {
        w.Hcal.chambers[0].gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CO2)] += r.hcal_co2_sink_g * 22'727LL;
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
    static constexpr std::array<world::CultureId, 3> kCultures = {
        world::CultureId::Delver, world::CultureId::Deepfolk, world::CultureId::Wardens
    };
    static constexpr std::array<ChunkCoord3D, 3> kHoldChunks = {{
        {0, 0, 0}, {1, 0, 0}, {0, 0, -1}
    }};

    for (std::size_t i = 0; i < 3; ++i) {
        const auto plan = generation::constructed::plan_settlement(
            w.Omega.world_key, kHoldChunks[i], Vec3Mm{kHoldChunks[i].x * kChunkExtentMm, 0, kHoldChunks[i].z * kChunkExtentMm},
            kCultures[i], w.A);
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
        auto ch = generation::hydrology::make_hydro_chamber(
            w.Omega.world_key, kHoldChunks[i], 8'000LL, 20'000LL, 6'000LL, 16'384LL, (i == 2), geo);
        w.Hcal.chambers.push_back(ch);

        // Create monitored Hoek-Brown roof span
        const auto& ru = generation::geology::rock_unit_by_id(geo.rock_id);
        world::StructuralSpan sp{};
        sp.id = derive_stable_id(w.Omega.world_key, "ISLWE/SPAN", w.Omega.master_seed, static_cast<std::uint32_t>(i));
        sp.chunk = kHoldChunks[i];
        sp.center_mm = Vec3Mm{kHoldChunks[i].x * kChunkExtentMm + 16'384, 18'000, kHoldChunks[i].z * kChunkExtentMm + 16'384};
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

        // Create sunlight-free troglomorphic RegionEcology (ZERO solar!)
        world::RegionEcology eco{};
        eco.region_chunk = kHoldChunks[i];
        eco.e_sulfide_iron = 180'000;
        eco.e_serpentinization_h2 = 45'000;
        eco.e_radiolysis = 22'000;
        eco.e_detritus = 95'000;
        eco.biomass_mg = {450'000, 120'000, 380'000, 260'000, 54'000, 48'000, 72'000, 42'000, 18'000, 21'000, 28'000, 9'500};
        w.Lambda.regions[kHoldChunks[i]] = eco;
    }

    // Link hold chambers hydraulically
    w.Hcal.conduits.push_back(world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 11'000, 160, 65535, 120, 0, 0});
    w.Hcal.conduits.push_back(world::HydroConduitEdge{1, 2, world::HydraulicEdgeModelId::SluiceGate, 10'500, 140, 32768, 90, 0, 0});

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
        npc.pos = QuantizedWorldPoint{kHoldChunks[i].x * kChunkExtentMm + 16'384, 12'000, kHoldChunks[i].z * kChunkExtentMm + 16'384};
        npc.faction_id = w.Sigma.factions[i].id;
        npc.credits = 400;
        w.E.entities.push_back(npc);
    }

    // 3. Simulate causal epochs across all 10 WorldEventTypes (0..9) (§10.1)
    const std::int64_t ticks_per_year = 31'536'000'000LL;
    const std::int64_t epoch_step = (static_cast<std::int64_t>(years) * ticks_per_year) / 12LL;
    std::int64_t hist_tick = -static_cast<std::int64_t>(years) * ticks_per_year;

    const StableId f0 = w.Sigma.factions[0].id;
    const StableId f1 = w.Sigma.factions[1].id;
    const StableId f2 = w.Sigma.factions[2].id;
    const ObjectId npc0 = w.E.entities[1].id;
    const ObjectId npc1 = w.E.entities[2].id;

    // Emit every single WorldEventType (0..9) causally
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::ExpeditionFounded, f0, StableId{}, {0,0,0}, {16384,12000,16384}, "First survey shaft sunk at Khar-Dum");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::OreVeinDiscovered, f0, StableId{}, {1,0,0}, {49152,10000,16384}, "Rich chalcopyrite contact skarn struck east");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::MineExcavated, f0, StableId{}, {1,0,0}, {49152,8000,16384}, "Counterweight hoist and timbered drifts driven");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::SettlementFounded, f1, StableId{}, {0,0,-1}, {16384,12000,-16384}, "Deepfolk cistern & mycelial terrace chartered");

    // Unique historical artifact with unbroken single-custodian ProvenanceRecord
    const ObjectId art_id = derive_stable_id(w.Omega.world_key, "ISLWE/ARTIFACT", w.Omega.master_seed, 0u);
    const std::uint64_t ev_forge = w.Theta.append_event(
        WorldTime{hist_tick += epoch_step}, world::WorldEventType::ArtifactForged, f0, art_id, {0,0,0}, {16384,12000,16384},
        "Gyroscopic brass survey transit forged at hydraulic forge");
    const std::uint64_t ev_xfer = w.Theta.append_event(
        WorldTime{hist_tick += epoch_step}, world::WorldEventType::CustodyTransferred, npc0, art_id, {1,0,0}, {49152,12000,16384},
        "Survey transit entrusted to eastern mining expedition");
    world::ProvenanceRecord art{};
    art.artifact_id = art_id;
    art.name = "Brass Transit of Khar-Dum";
    art.forged_at = WorldTime{hist_tick - epoch_step};
    art.current_custodian = npc1;
    art.current_chunk = {1, 0, 0};
    art.current_pos_mm = {49152, 12000, 16384};
    art.event_chain = {ev_forge, ev_xfer};
    w.Theta.artifacts.push_back(art);

    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::TreatyOrTrade, f0, f1, {0,0,0}, {16384,12000,16384}, "Iron-for-oil subterranean caravan compact ratified");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::SiegeOrSkirmish, f2, f0, {0,0,-1}, {16384,12000,-16384}, "Skirmish at Deepgate sluice bastion");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::AquiferFlood, StableId{}, f0, {0,-1,0}, {16384,-16000,16384}, "Lower epiphreatic siphon breached during deep crosscut");
    w.Theta.append_event(WorldTime{hist_tick += epoch_step}, world::WorldEventType::RoofCollapse, StableId{}, f0, {1,0,0}, {49152,12000,16384}, "East drift shale roof caved; drift sealed by talus");

    // Project retrospective archaeology into Dcal & M (§10.1)
    w.M.chunks[{0, -1, 0}].wetness_u16 = 60000u; // Flood mineral watermark
    w.M.chunks[{1, 0, 0}].soot_u16 = 28000u;     // Blast soot fan
    w.Dcal.chalk_blazes.push_back(world::ChalkBlaze{
        derive_stable_id(w.Omega.world_key, "ISLWE/BLAZE", w.Omega.master_seed, 0u),
        {1, 0, 0}, {14000, 12500, 16000}, "UNSTABLE", -1000
    });

    // 4. Populate subjective NPC Knowledge in Kappa (strictly distinct from objective Theta!) (§1.3, §10.4)
    // NPC0 holds an OUTDATED belief that East Drift (1,0,0) is still open and uncollapsed (Kappa != Theta!).
    auto& k0 = w.Kappa.agent_knowledge[npc0];
    k0.agent_id = npc0;
    k0.visited_chunks = {{0, 0, 0}, {0, 0, -1}, {1, 0, 0}};
    k0.beliefs.push_back(world::BeliefRecord{
        art_id, {0, 0, 0}, "East drift open; Brass Transit stored in Khar-Dum vault",
        52000, WorldTime{-epoch_step * 4}, true // Stale! Objective Theta moved artifact to (1,0,0) and collapsed East drift!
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

void step_ecology(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0) return;
    // Zero solar photosynthesis; E_in = sulfide_iron + serpentinization_H2 + radiolysis + detritus (§10.2)
    for (auto& [cc, reg] : w.Lambda.regions) {
        const std::int64_t e_in = reg.e_sulfide_iron + reg.e_serpentinization_h2 + reg.e_radiolysis + reg.e_detritus;
        const std::int64_t prod_gain = (e_in * dt_ms) / 100'000LL;

        // Trophic 0 producers (indices 0..3) grow from geochemical/detrital flux
        for (int i = 0; i < 4; ++i) {
            const std::int64_t cap = std::max<std::int64_t>(50'000LL, e_in * 4LL);
            reg.biomass_mg[i] = std::min(cap, std::max<std::int64_t>(0LL, reg.biomass_mg[i] + prod_gain / 4));
        }

        // Trophic 1 grazers (indices 4..7) consume Trophic 0 with trophic transfer efficiency eta <= 0.15
        std::int64_t t0_sum = reg.biomass_mg[0] + reg.biomass_mg[1] + reg.biomass_mg[2] + reg.biomass_mg[3];
        const std::int64_t graze_total = std::min(t0_sum / 100LL, (t0_sum * dt_ms) / 500'000LL);
        if (graze_total > 0) {
            // Deduct from T0
            std::int64_t rem = graze_total;
            for (int i = 0; i < 4 && rem > 0; ++i) {
                const std::int64_t take = std::min(reg.biomass_mg[i], rem / (4 - i) + 1);
                reg.biomass_mg[i] -= take;
                rem -= take;
            }
            // Convert with exact eta = 15% (15 / 100 <= 0.15) into T1
            const std::int64_t t1_gain = ((graze_total - rem) * 15LL) / 100LL;
            for (int i = 4; i < 8; ++i) {
                reg.biomass_mg[i] = std::max<std::int64_t>(0LL, reg.biomass_mg[i] + t1_gain / 4);
            }
        }

        // Trophic 2 predators (indices 8..11) consume Trophic 1 with eta <= 0.15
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
    }
}

void step_economy(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0) return;
    // Advance physical caravans in real travel ticks (zero instantaneous stock teleportation!) (§10.3)
    for (auto it = w.Xi.caravans.begin(); it != w.Xi.caravans.end(); ) {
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
    // Scales strictly with local illuminance on target; dousing lantern (0 millilux) -> 0.0 m visual detection for sighted agents!
    // Blind troglomorphic predators never use sight (unaffected by lantern dousing).
    if (!q.observer_is_blind_troglomorph && q.target_illuminance_millilux > 0) {
        // Range ~ 2.5m * sqrt(lux) capped at 40m
        const std::int64_t sq = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(q.target_illuminance_millilux)));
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
    for (std::int32_t v = dist_m; v > 1; v >>= 1) ++log2_d;
    const std::int32_t atten_db = log2_d * 6 + (q.portal_bends * 9) / 2 + q.closed_doors * 18;
    r.received_sound_db = q.emitted_sound_db - atten_db;
    const std::int32_t hearing_threshold = q.observer_is_blind_troglomorph ? 14 : 22;
    r.detected_by_hearing = (r.received_sound_db >= hearing_threshold);

    // 3. Advected Olfaction along Hcal barometric/chimney wind edges
    r.detected_by_scent = q.downwind_from_target && (q.wind_flux_mL > 10 || q.wind_flux_mL < -10) && (q.distance_mm <= 24'000);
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

            // Spawn physical Rescue Party entity provisioned with pitons (13), rope (14), medicine (16), intact safety lamp
            world::EntityRecord rescuer{};
            rescuer.id = derive_stable_id(w.Omega.world_key, "ISLWE/RESCUER",
                                          std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(&rescue.charter_id), sizeof(StableId)), 0u);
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
        // Strictly derived from subjective Kappa_a — NEVER reads Theta directly! (§1.3, §10.4)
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
        for (std::int64_t m : it->second.biomass_mg) bio += m;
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
    std::set<ObjectId> seen_ids;
    for (const auto& a : w.Theta.artifacts) {
        if (a.artifact_id.is_null() || a.current_custodian.is_null()) return false;
        if (!seen_ids.insert(a.artifact_id).second) return false; // Duplicate artifact forbidden!
        if (a.event_chain.empty()) return false;
    }
    return true;
}

void step_world_tick(world::World& w, std::int32_t dt_ms) {
    ScopedDeterministicFp fp_guard;
    w.Omega.now.ticks += dt_ms;
    step_hydrology(w, dt_ms);
    step_flash_flood_grids(w, dt_ms);
    step_acid_mine_drainage(w, dt_ms);
    step_three_zone_gases_and_wind(w, dt_ms);
    (void)step_fire_and_deflagration(w, dt_ms);
    (void)structure::step_rock_mechanics(w);
    step_ecology(w, dt_ms);
    step_economy(w, dt_ms);
    (void)step_expeditions_and_rescues(w);
}

void ClockSession::set_replay_log(std::vector<RecordedCommand> log) {
    replay_log_ = std::move(log);
    replay_cursor_ = 0;
}

std::uint32_t ClockSession::advance_real_time(world::World& w, std::int32_t elapsed_ms) {
    accumulator_ms_ += std::max<std::int32_t>(0, elapsed_ms);
    std::uint32_t steps = 0;
    while (accumulator_ms_ >= fixed_step_ms_) {
        step_world_tick(w, fixed_step_ms_);
        accumulator_ms_ -= fixed_step_ms_;
        ++steps;
        ++total_steps_;
    }
    return steps;
}

void ClockSession::advance_turn(world::World& w, std::int32_t turn_ms) {
    const std::int32_t total = std::max<std::int32_t>(fixed_step_ms_, turn_ms);
    std::int32_t rem = total;
    while (rem > 0) {
        const std::int32_t dt = std::min(rem, fixed_step_ms_);
        step_world_tick(w, dt);
        rem -= dt;
        ++total_steps_;
    }
}

std::uint32_t ClockSession::advance_replay_to(world::World& w, WorldTime target_tick) {
    std::uint32_t steps = 0;
    while (w.Omega.now.ticks < target_tick.ticks) {
        while (replay_cursor_ < replay_log_.size() && replay_log_[replay_cursor_].at_tick.ticks <= w.Omega.now.ticks) {
            const auto& cmd = replay_log_[replay_cursor_++];
            if (cmd.command_type == "craft" && cmd.arg0 >= 0 && cmd.arg1 >= 0) {
                (void)execute_recipe(w, static_cast<std::size_t>(cmd.arg0), static_cast<std::uint8_t>(cmd.arg1));
            }
        }
        const std::int32_t dt = static_cast<std::int32_t>(std::min<std::int64_t>(fixed_step_ms_, target_tick.ticks - w.Omega.now.ticks));
        step_world_tick(w, dt);
        ++steps;
        ++total_steps_;
    }
    return steps;
}

} // namespace islwe::simulation
