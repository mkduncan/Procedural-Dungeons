#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/navigation/navigation.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 4: Geology, Speleogenesis, Hydrology, 3-Zone Gas, Hoek-Brown, Dungeons, Physics, Nav
// =============================================================================
void gate_4_geology_hydro_gas_structure_dungeons() {
    std::cout << "[Gate 4] Causal Geology, Caves, Surge Hydrology, 3-Zone Gas, Hoek-Brown & Dungeons...\n";

    const Seed128 seed = seed128_from_u64(0x1020304050607080ull, 0xA1B2C3D4E5F60718ull);
    const auto wk = derive_world_key(seed);
    generation::geology::GeologyContext gctx{};
    gctx.world_key = wk;

    // 4.1 All 12 RockUnits & 6 DepthRegimes
    const auto& rocks = generation::geology::rock_unit_catalog();
    CHECK(rocks.size() == 12u);
    for (std::uint8_t id = 1; id <= 12; ++id) {
        CHECK(generation::geology::rock_unit_by_id(id).id == id);
    }
    CHECK(generation::geology::depth_regime_from_y_mm(50'000LL) == generation::geology::DepthRegime::EpikarstVadose);
    CHECK(generation::geology::depth_regime_from_y_mm(-300'000LL) ==
          generation::geology::DepthRegime::EpiphreaticKarstCoal);
    CHECK(generation::geology::depth_regime_from_y_mm(-1'000'000LL) ==
          generation::geology::DepthRegime::DeepPhreaticHypogene);
    CHECK(generation::geology::depth_regime_from_y_mm(-2'500'000LL) ==
          generation::geology::DepthRegime::MesothermalSkarn);
    CHECK(generation::geology::depth_regime_from_y_mm(-5'500'000LL) ==
          generation::geology::DepthRegime::CratonicRadiolytic);
    CHECK(generation::geology::depth_regime_from_y_mm(-8'500'000LL) ==
          generation::geology::DepthRegime::AbyssalUltramafic);

    // Verify intrusion aureole, dipping fault, and magnetite compass deflection exist across crust scan
    bool found_intr = false, found_aureole = false, found_fault = false, found_mag = false;
    for (std::int64_t cy = -90; cy <= 0; cy += 15) {
        for (std::int64_t cz = -12; cz <= 12; cz += 3) {
            for (std::int64_t cx = -12; cx <= 12; cx += 3) {
                const auto wp = chunk_to_world_center(MacroCoord{0, 0, 0}, ChunkCoord3D{cx, cy, cz});
                const auto gs = generation::geology::sample_geology(gctx, *wp);
                if (gs.intrusion.is_intrusion) found_intr = true;
                if (gs.intrusion.in_contact_aureole) found_aureole = true;
                if (gs.fault.in_damage_zone) found_fault = true;
                if (gs.magnetic_deflection_mdeg != 0) found_mag = true;
            }
        }
    }
    CHECK(found_intr && found_aureole);
    CHECK(found_fault);
    CHECK(found_mag);

    // 4.2 Piezometric Vadose -> Keyhole -> Phreatic transition across W(x, z)
    WorldPosition wp_ref{};
    const std::int64_t wt_y = generation::speleogenesis::sample_water_table_y_mm(gctx, wp_ref);
    generation::geology::GeologySample lim_geo{};
    lim_geo.rock_id = 2; // Soluble limestone
    lim_geo.effective_gsi = 72;
    auto wp_above = *offset_world_position(wp_ref, Vec3Mm{0, wt_y + 20'000LL, 0});
    auto wp_at = *offset_world_position(wp_ref, Vec3Mm{0, wt_y, 0});
    auto wp_below = *offset_world_position(wp_ref, Vec3Mm{0, wt_y - 20'000LL, 0});
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_above, lim_geo).process ==
          generation::speleogenesis::CaveProcess::VadoseKarst);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_at, lim_geo).process ==
          generation::speleogenesis::CaveProcess::EpiphreaticKeyhole);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_below, lim_geo).process ==
          generation::speleogenesis::CaveProcess::PhreaticConduit);

    // 4.3 Exact Millilitre Conservation in HydroGraph + FlashFloodGrid Surge + AMD
    auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    w.Hcal.chambers.clear();
    w.Hcal.conduits.clear();
    generation::geology::GeologySample sulf_geo{};
    sulf_geo.rock_id = 2;
    sulf_geo.ore.amd_reactive = true;
    sulf_geo.ore.emits_ch4 = true;

    auto ch0 = generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{0, 0, 0}, 10'000, 18'000, 5000, 49152, false,
                                                         sulf_geo);
    auto ch1 =
        generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{1, 0, 0}, 2'000, 10'000, 5000, 8192, true, sulf_geo);
    ch0.exposes_sulfide = true;
    ch1.exposes_sulfide = true;
    w.Hcal.chambers.push_back(ch0);
    w.Hcal.chambers.push_back(ch1);
    world::HydroConduitEdge edge{};
    edge.node_a = 0;
    edge.node_b = 1;
    edge.crest_y_mm = 11'000;
    edge.conductance = 500;
    edge.aperture_u16 = 65535;
    w.Hcal.conduits.push_back(edge);

    const std::int64_t initial_water_mL = simulation::total_hydro_water_mL(w);
    CHECK(initial_water_mL > 0);
    for (int i = 0; i < 20; ++i)
        simulation::step_hydrology(w, 50);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    CHECK(simulation::inject_flash_flood_surge(w, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 250'000LL, 1u));
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);
    for (int i = 0; i < 30; ++i)
        simulation::step_flash_flood_grids(w, 50);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    // Multi-chunk coupled FlashFloodGrid boundary spillover (0,0,0) -> (0,0,1) + Hydrodynamic Surge Drag (§8.1.4)
    {
        const ChunkCoord3D c000{0, 0, 0};
        const ChunkCoord3D c001{0, 0, 1};
        auto& g0 = simulation::enable_coupled_surge_grid(w, c000, 1u);
        auto& nb_grid = simulation::enable_coupled_surge_grid(w, c001, 1u);
        // Gently southward-graded subterranean gallery floor sloping from (0,0,0) down into (0,0,1)
        for (int z = 0; z < 32; ++z) {
            for (int x = 0; x < 32; ++x) {
                g0.floor_mm[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] = 2'000 - z * 40;
                nb_grid.floor_mm[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] = 680 - z * 20;
            }
        }
        w.Hcal.chambers[0].water_mL += 600'000LL;
        const std::int64_t mc_water_mL = simulation::total_hydro_water_mL(w);
        CHECK(simulation::inject_flash_flood_surge(w, 0u, c000, 16, 31, 500'000LL, 1u));
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL);
        simulation::step_flash_flood_grids(w, 50);
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL); // Exact 1 mL conservation across chunk seam.
        CHECK_MSG(w.Hcal.surge_grids[c001].water_mL[0u * 32u + 16u] > 0,
                  "Surge failed to spill across +Z chunk boundary into (0,0,1)");
        const Vec3Mm drag_f =
            simulation::compute_surge_drag_force_mN(w.Hcal.surge_grids[c000], 16, 31, Vec3Mm{0, 0, 0}, 5000);
        CHECK_MSG(drag_f.z > 0, "Expected positive +Z hydrodynamic surge drag force, got " + std::to_string(drag_f.z));
    }

    // Acid Mine Drainage lowers pH & corrodes iron
    const std::int32_t ph_before = w.Hcal.chambers[0].pH_q8;
    world::StructuralSpan iron_span{};
    iron_span.chunk = ChunkCoord3D{0, 0, 0};
    w.Rho.spans.push_back(iron_span);
    for (int i = 0; i < 60; ++i)
        simulation::step_acid_mine_drainage(w, 1000);
    CHECK(w.Hcal.chambers[0].pH_q8 < ph_before);
    CHECK(w.Rho.spans[0].iron_corrosion_u16 > 0);

    // 4.4 3-Zone Buoyancy Stratification (quiescent) + Turbulent Draft Mixing, Safety Lamp & Firedamp Deflagration
    w.Hcal.conduits.clear(); // Quiescent chamber: verify pure buoyancy stratification without turbulent mixing.
    auto& gc = w.Hcal.chambers[0];
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CO2)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CH4)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    const std::int64_t co2_tot_before = gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2];
    const std::int64_t co2_z0_before = gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)];
    const std::int64_t ch4_z2_before = gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)];
    for (int i = 0; i < 20; ++i)
        simulation::step_three_zone_gases_and_wind(w, 250);
    CHECK(gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] > co2_z0_before);      // CO2 sinks to floor sump
    CHECK(gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] > ch4_z2_before);      // CH4 rises to dome crown
    CHECK((gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2]) == co2_tot_before); // Exact umol conservation.

    // Safety lamp thresholds
    world::HydroChamberNode lamp_ch{};
    lamp_ch.gas_umol[1] = {760'000, 209'000, 6'000, 25'000, 0, 0, 0, 0}; // 2.5% CH4, 20.9% O2
    auto lr_halo = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_halo.methane_halo_q16 > 0 && !lr_halo.flame_dim_red && !lr_halo.explosive_envelope);

    lamp_ch.gas_umol[1] = {840'000, 150'000, 10'000, 0, 0, 0, 0, 0}; // 15.0% O2 -> dim red
    auto lr_dim = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_dim.flame_dim_red && !lr_dim.flame_extinguished);

    lamp_ch.gas_umol[1] = {880'000, 110'000, 10'000, 0, 0, 0, 0, 0}; // 11.0% O2 -> extinguished
    auto lr_ext = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_ext.flame_extinguished);

    // Shielded Davy lamp must NOT detonate 8% CH4; unshielded open flame MUST trigger firedamp deflagration.
    w.Hcal.chambers[1].gas_umol[2] = {720'000, 200'000, 0, 80'000, 0, 0, 0, 0}; // 8.0% CH4 in Zone 2
    w.Rho.fires.clear();
    world::ActiveFire shielded{};
    shielded.chamber_index = 1;
    shielded.gas_zone = 2;
    shielded.fuel_g = 500;
    shielded.shielded_safety_lamp = true;
    shielded.active = true;
    w.Rho.fires.push_back(shielded);
    auto rep_shielded = simulation::step_fire_and_deflagration(w, 50);
    CHECK(rep_shielded.firedamp_deflagrations == 0u);

    w.Rho.fires[0].shielded_safety_lamp = false;
    auto rep_boom = simulation::step_fire_and_deflagration(w, 50);
    CHECK(rep_boom.firedamp_deflagrations == 1u);

    // Multi-chamber wind gas & spore/smoke advection across conduits with exact umol conservation (§8.2.4)
    {
        world::World w_wind = world::World::create(seed, rs);
        w_wind.Hcal.chambers.clear();
        w_wind.Hcal.conduits.clear();
        world::HydroChamberNode ca{}, cb{};
        ca.capacity_mL = 2'000'000LL;
        cb.capacity_mL = 2'000'000LL;
        ca.pressure_Pa = 104'500;
        cb.pressure_Pa = 101'325;
        ca.gas_umol[1] = {750'000, 200'000, 10'000, 0, 0, 0, 0, 90'000}; // SmokeSpores tracer in chamber A
        cb.gas_umol[1] = {780'000, 209'000, 11'000, 0, 0, 0, 0, 0};
        w_wind.Hcal.chambers.push_back(ca);
        w_wind.Hcal.chambers.push_back(cb);
        world::HydroConduitEdge c_edge{};
        c_edge.node_a = 0;
        c_edge.node_b = 1;
        c_edge.air_conductance = 600;
        w_wind.Hcal.conduits.push_back(c_edge);
        auto sum_species = [&](std::size_t sp) -> std::int64_t {
            std::int64_t s = 0;
            for (const auto& ch : w_wind.Hcal.chambers)
                for (int z = 0; z < 3; ++z)
                    s += ch.gas_umol[z][sp];
            return s;
        };
        const std::int64_t smoke_tot_0 = sum_species(static_cast<std::size_t>(world::GasSpecies::SmokeSpores));
        for (int i = 0; i < 10; ++i)
            simulation::step_three_zone_gases_and_wind(w_wind, 100);
        const std::int64_t smoke_in_b = w_wind.Hcal.chambers[1].gas_umol[0][7] +
                                        w_wind.Hcal.chambers[1].gas_umol[1][7] + w_wind.Hcal.chambers[1].gas_umol[2][7];
        CHECK_MSG(smoke_in_b > 0, "Multi-chamber wind failed to advect SmokeSpores into downstream chamber");
        CHECK(sum_species(static_cast<std::size_t>(world::GasSpecies::SmokeSpores)) == smoke_tot_0);
    }

    // 4.5 Hoek-Brown Safety Factor (SF < 1.0 thin wide shale; SF > 2.0 thick limestone; deep rockburst)
    world::StructuralSpan weak_shale{};
    weak_shale.rock_unit_id = 3; // Shale
    weak_shale.gsi = 34;
    weak_shale.sigma_ci_mpa = 22;
    weak_shale.density_kg_m3 = 2450;
    weak_shale.span_mm = 18'000;
    weak_shale.arch_thickness_mm = 600;
    weak_shale.depth_m = 450;
    const std::int64_t sf_weak = simulation::structure::compute_hoek_brown_sf_q16(weak_shale);
    CHECK_MSG(sf_weak < math::kOneQ16, "weak shale SF_q16=" + std::to_string(sf_weak));

    world::StructuralSpan strong_lime{};
    strong_lime.rock_unit_id = 2; // Limestone
    strong_lime.gsi = 78;
    strong_lime.sigma_ci_mpa = 95;
    strong_lime.density_kg_m3 = 2650;
    strong_lime.span_mm = 5'000;
    strong_lime.arch_thickness_mm = 3'500;
    strong_lime.depth_m = 120;
    const std::int64_t sf_strong = simulation::structure::compute_hoek_brown_sf_q16(strong_lime);
    CHECK_MSG(sf_strong > 2 * math::kOneQ16, "strong limestone SF_q16=" + std::to_string(sf_strong));

    world::StructuralSpan deep_granite{};
    deep_granite.rock_unit_id = 1; // Brittle granite
    deep_granite.gsi = 80;
    deep_granite.sigma_ci_mpa = 150;
    deep_granite.density_kg_m3 = 2700;
    deep_granite.depth_m = 3600; // sigma_theta = 2.4 * 2700 * 9.81 * 3600 = 228 MPa > 0.45 * 150 = 67.5 MPa.
    CHECK(simulation::structure::check_deep_rockburst_risk(deep_granite));

    // 4.6 100% State-Space Non-Softlock Dungeon Verification + Adversarial Negative Softlock Detection
    for (int i = 0; i < 6; ++i) {
        const AabbMm bounds{{0, 0, 0}, {32'768, 32'768, 32'768}};
        auto dp = generation::constructed::generate_dungeon(wk, ChunkCoord3D{i, -i, 0}, bounds);
        CHECK(dp.verified_no_softlock);
        CHECK(generation::constructed::verify_no_softlock_states(dp));
        // Adversarial injection: gate the first edge behind an unplaced key bit 3 -> MUST FAIL verification.
        dp.edges[0].gated = true;
        dp.edges[0].gate_bit = 3;
        CHECK(!generation::constructed::verify_no_softlock_states(dp));
    }

    // Historical mine optimization + Settlement
    const auto mine = generation::constructed::plan_mine(gctx, ChunkCoord3D{1, 0, 0}, wp_ref);
    CHECK(!mine.blocks.empty());
    world::SpatialAnchorChannel anchors{};
    const auto settle = generation::constructed::plan_settlement(wk, ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0},
                                                                 world::CultureId::Delver, anchors);
    CHECK(!settle.plots.empty());

    // 4.7 6-Mode Millimetre Physics & 2-Tier 3D A* Navigation
    physics::CharacterBody body{};
    body.pos = QuantizedWorldPoint{16'384, 10'000, 16'384};
    auto flat_floor_sdf = [](Vec3Mm p) -> std::int64_t {
        return 10'000LL - p.y; // y < 10000 is solid (>0), y > 10000 is void (<0)
    };
    physics::MoveInput crawl_in{};
    crawl_in.want_crawl = true;
    physics::EnvironmentProbe env{};
    physics::PhysicsWorld::move_character(body, crawl_in, env, flat_floor_sdf, 50);
    CHECK(body.mode == physics::LocomotionMode::Crawl);
    CHECK(body.height_mm == 680);
    CHECK(body.breathing_gas_zone == 0u); // Floor Sump Zone 0.

    // SubmergedDive drains pulmonary O2; calm dive stays clear, kicking near sediment triggers silt-out.
    physics::MoveInput dive_in{};
    dive_in.want_dive = true;
    dive_in.wish_dir_x_q16 = 65536;
    env.water_y_mm = 16'000;
    env.over_sediment_floor = true;
    const std::int32_t o2_before = body.pulmonary_o2_ms;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.mode == physics::LocomotionMode::SubmergedDive);
    CHECK(body.pulmonary_o2_ms < o2_before);
    CHECK(body.silt_turbidity_q16 == 0); // Calm dive does not kick up silt.
    dive_in.jump_or_kick = true;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.silt_plume_triggered && body.silt_turbidity_q16 == 121'242); // Frantic kick triggers silt-out.

    // Survey hammer hollow-wall detection (< 1.8 m thin slab separating two voids)
    auto thin_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Wall spans x in [3000, 3850] (thickness 850 mm < 1800 mm)
        if (p.x < 3000) return p.x - 3000;
        if (p.x > 3850) return 3850 - p.x;
        return std::min(p.x - 3000, 3850 - p.x);
    };
    const auto echo_res = physics::PhysicsWorld::survey_hammer_echolocation_probe(Vec3Mm{0, 0, 0}, Vec3Mm{65536, 0, 0},
                                                                                  thin_wall_sdf, 12'000);
    CHECK(echo_res.hit_surface);
    CHECK(echo_res.hollow_behind_wall);
    CHECK(echo_res.drumminess_pitch_ratio < 0.99f);

    // 2-tier 3D A* Navigation across forced spanning portal lattice & local 512 mm voxel A*
    const auto portal_pred = [](ChunkCoord3D from, int axis, int dir) -> std::uint8_t {
        const std::int64_t ix = from.x + ((axis == 0 && dir > 0) ? 1 : 0);
        const std::int64_t iy = from.y + ((axis == 1 && dir > 0) ? 1 : 0);
        const std::int64_t iz = from.z + ((axis == 2 && dir > 0) ? 1 : 0);
        if (!generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) return 0u;
        return (axis == 1) ? static_cast<std::uint8_t>(world::TraversalCapability::Climb)
                           : static_cast<std::uint8_t>(world::TraversalCapability::Walk);
    };
    const std::uint8_t cap_walk = static_cast<std::uint8_t>(world::TraversalCapability::Walk);
    const std::uint8_t cap_climb = static_cast<std::uint8_t>(world::TraversalCapability::Climb);
    const std::uint8_t cap_swim = static_cast<std::uint8_t>(world::TraversalCapability::Swim);
    const std::uint8_t cap_dive = static_cast<std::uint8_t>(world::TraversalCapability::Dive);
    const std::uint8_t cap_fly = static_cast<std::uint8_t>(world::TraversalCapability::Fly);

    const auto mpath = navigation::NavigationRuntime::find_macro_path_3d(ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2},
                                                                         cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath.found && mpath.chunks.size() >= 5u);
    CHECK(mpath.chunks.front() == (ChunkCoord3D{0, 0, 0}) && mpath.chunks.back() == (ChunkCoord3D{2, -1, 2}));

    // Deterministic repeatability of macro A*
    const auto mpath_repeat = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_repeat.found && mpath_repeat.chunks == mpath.chunks && mpath_repeat.total_cost == mpath.total_cost);

    // Start == Goal trivial macro path & null predicate guard
    const auto mpath_same = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{1, -1, 0}, ChunkCoord3D{1, -1, 0}, cap_walk, portal_pred, 4);
    CHECK(mpath_same.found && mpath_same.chunks.size() == 1u && mpath_same.total_cost == 0);
    const auto mpath_null = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, cap_walk, nullptr, 4);
    CHECK(!mpath_null.found);

    // Capability filtering: Walk-only agent cannot traverse Climb-gated vertical shaft; radius bound rejects far goal
    const auto mpath_no_climb = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk, portal_pred, 8);
    CHECK(!mpath_no_climb.found);
    const auto mpath_climb_ok = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_climb_ok.found && mpath_climb_ok.chunks.size() == 2u && mpath_climb_ok.total_cost == 14);
    const auto mpath_oob = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{4, 0, 0}, cap_walk | cap_climb, portal_pred, 2);
    CHECK(!mpath_oob.found);

    // Tier 2 local 3D voxel A* (512 mm cells): wall-with-doorway detour, blocked room, underwater dive, vertical climb
    auto room_with_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Open box x in [0, 8000], y in [0, 4000], z in [0, 8000]
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) {
            return 1000LL;
        }
        // Solid dividing wall at x in [3500, 4500] except doorway at z in [5000, 6800]
        if (p.x >= 3500 && p.x <= 4500 && (p.z < 5000 || p.z > 6800)) {
            return 800LL;
        }
        return -1000LL;
    };
    const auto lpath_same = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1200, 768, 1200}, Vec3Mm{1300, 768, 1300}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_same.found && lpath_same.waypoints_mm.size() == 1u);

    const auto lpath_detour = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_detour.found && lpath_detour.waypoints_mm.size() >= 10u);
    bool passed_doorway = false;
    bool all_open_void = true;
    for (const auto& wp : lpath_detour.waypoints_mm) {
        if (room_with_wall_sdf(wp) >= -200LL) all_open_void = false;
        if (wp.x >= 3500 && wp.x <= 4500 && wp.z >= 5000 && wp.z <= 6800) passed_doorway = true;
    }
    CHECK(all_open_void && passed_doorway);

    // Completely sealed wall with no doorway must fail cleanly
    auto sealed_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) return 1000LL;
        if (p.x >= 3500 && p.x <= 4500) return 800LL;
        return -1000LL;
    };
    const auto lpath_blocked = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, sealed_wall_sdf, -1'000'000LL, 512u);
    CHECK(!lpath_blocked.found);

    // Submerged siphon conduit: water at y = 2500 mm, corridor at y = 768 mm (< water - 500 mm)
    const auto lpath_no_dive = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim, room_with_wall_sdf, 2500LL, 1024u);
    CHECK(!lpath_no_dive.found);
    const auto lpath_dive_ok = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim | cap_dive, room_with_wall_sdf, 2500LL,
        1024u);
    CHECK(lpath_dive_ok.found && lpath_dive_ok.waypoints_mm.size() >= 8u);

    // Open vertical chimney ascent: Walk-only cannot climb mid-air, Climb and Fly succeed
    auto open_chimney_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 0 || p.x >= 3000 || p.z <= 0 || p.z >= 3000 || p.y <= 0 || p.y >= 6000) return 1000LL;
        return -1000LL;
    };
    const auto lpath_no_climb = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(!lpath_no_climb.found);
    const auto lpath_climb_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk | cap_climb, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_climb_local.found && lpath_climb_local.waypoints_mm.size() >= 6u);
    const auto lpath_fly_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_fly, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_fly_local.found && lpath_fly_local.waypoints_mm.size() >= 6u);

    // 4.8 Millimetre Multi-Body Rigid-Body Stacking, XPBD Rope/Cable Tension & Telegraphed Combat State Machine (§11.2,
    // §11.3)
    {
        // A. Two 500 mm stone crates dropped onto flat SDF floor y = 10,000 mm -> exact vertical stacking equilibrium.
        std::array<physics::RigidBodyMm, 2> stack_boxes{};
        stack_boxes[0].id = 0;
        stack_boxes[0].shape = physics::RigidShapeKind::Box;
        stack_boxes[0].pos_mm = Vec3Mm{0, 10'380, 0};
        stack_boxes[0].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[0].mass_g = 12'000;
        stack_boxes[0].restitution_u16 = 0;

        stack_boxes[1].id = 1;
        stack_boxes[1].shape = physics::RigidShapeKind::Box;
        stack_boxes[1].pos_mm = Vec3Mm{0, 11'050, 0};
        stack_boxes[1].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[1].mass_g = 8'000;
        stack_boxes[1].restitution_u16 = 0;

        std::span<physics::XpbdDistanceConstraintMm> no_constraints{};
        for (int s = 0; s < 60; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(stack_boxes, no_constraints, flat_floor_sdf, 25);
        }
        CHECK_MSG(stack_boxes[0].grounded && std::llabs(stack_boxes[0].pos_mm.y - 10'250LL) <= 8LL,
                  "Lower crate y=" + std::to_string(stack_boxes[0].pos_mm.y));
        CHECK_MSG(stack_boxes[1].grounded && std::llabs(stack_boxes[1].pos_mm.y - 10'750LL) <= 12LL,
                  "Stacked upper crate y=" + std::to_string(stack_boxes[1].pos_mm.y));

        // B. Unilateral XPBD piton rope: slack when dist < rest_length_mm, taut & load-bearing at rest_length_mm.
        std::array<physics::RigidBodyMm, 1> load{};
        load[0].id = 0;
        load[0].shape = physics::RigidShapeKind::Sphere;
        load[0].pos_mm = Vec3Mm{0, 14'200, 0}; // 800 mm below anchor (slack)
        load[0].half_extents_mm = Vec3Mm{200, 200, 200};
        load[0].mass_g = 10'000;

        std::array<physics::XpbdDistanceConstraintMm, 1> rope{};
        rope[0].body_a = 0;
        rope[0].anchor_to_world = true;
        rope[0].world_anchor_mm = Vec3Mm{0, 15'000, 0};
        rope[0].rest_length_mm = 2'000;
        rope[0].compliance_mm_per_kN = 0;
        rope[0].unilateral_rope = true;

        physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        CHECK_MSG(rope[0].tension_mN == 0, "Slack unilateral rope reported non-zero tension!");

        // Now hang load directly at 2,000 mm below piton anchor under gravity -> XPBD rope arrests fall & holds T ~=
        // m*g (~98,100 mN).
        load[0].pos_mm = Vec3Mm{0, 13'000, 0};
        load[0].vel_mm_s = Vec3Mm{0, -600, 0};
        for (int s = 0; s < 20; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        }
        const std::int64_t rdx = load[0].pos_mm.x - rope[0].world_anchor_mm.x;
        const std::int64_t rdy = load[0].pos_mm.y - rope[0].world_anchor_mm.y;
        const std::int64_t rdz = load[0].pos_mm.z - rope[0].world_anchor_mm.z;
        const std::int64_t rope_dist =
            static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(rdx * rdx + rdy * rdy + rdz * rdz)));
        CHECK_MSG(rope_dist <= 2'005LL && rope[0].tension_mN > 80'000LL,
                  "XPBD rope failed to arrest hanging load! dist=" + std::to_string(rope_dist) +
                      " tension_mN=" + std::to_string(rope[0].tension_mN));

        // C. Telegraphed CombatSwingState Windup -> ActiveArc -> Recovery -> Idle
        physics::CombatSwingState swing{};
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{100}, true);
        CHECK(swing.phase == physics::CombatPhase::Windup);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{290}, false);
        CHECK(swing.phase == physics::CombatPhase::ActiveArc);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{420}, false);
        CHECK(swing.phase == physics::CombatPhase::Recovery);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{670}, false);
        CHECK(swing.phase == physics::CombatPhase::Idle);

        // D. Rotational 3D Rigid-Body Dynamics: Principal Inertia, Off-Center Torque, Q16.16 Quaternion & Rolling
        // Coupling (§11.3)
        std::array<physics::RigidBodyMm, 1> spin_box{};
        spin_box[0].id = 10;
        spin_box[0].shape = physics::RigidShapeKind::Box;
        spin_box[0].pos_mm = Vec3Mm{0, 15'000, 0};
        spin_box[0].half_extents_mm = Vec3Mm{300, 220, 260};
        spin_box[0].mass_g = 12'000;
        const Vec3Mm inertia_box = physics::PhysicsWorld::compute_principal_inertia_g_mm2(spin_box[0]);
        CHECK(inertia_box.x > 0 && inertia_box.y > 0 && inertia_box.z > 0);
        physics::PhysicsWorld::apply_impulse_at_offset_mm(spin_box[0], Vec3Mm{24'000, 0, 0}, Vec3Mm{0, 180, 120});
        CHECK(spin_box[0].vel_mm_s.x > 0);
        CHECK(spin_box[0].ang_vel_mrad_s.y != 0 || spin_box[0].ang_vel_mrad_s.z != 0);
        for (int s = 0; s < 30; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(spin_box, no_constraints, nullptr, 20);
        }
        const auto& q = spin_box[0].orient_q16;
        CHECK(q.x != 0 || q.y != 0 || q.z != 0);
        const std::uint64_t qn2 =
            static_cast<std::uint64_t>(static_cast<std::int64_t>(q.x) * q.x + static_cast<std::int64_t>(q.y) * q.y +
                                       static_cast<std::int64_t>(q.z) * q.z + static_cast<std::int64_t>(q.w) * q.w);
        const std::int64_t q_len = static_cast<std::int64_t>(isqrt64(qn2));
        CHECK_MSG(std::llabs(q_len - 65536LL) <= 8LL, "Quaternion norm drifted: " + std::to_string(q_len));
        const auto basis = physics::PhysicsWorld::quat_to_basis3(q);
        const float det = basis[0] * (basis[4] * basis[8] - basis[5] * basis[7]) -
                          basis[1] * (basis[3] * basis[8] - basis[5] * basis[6]) +
                          basis[2] * (basis[3] * basis[7] - basis[4] * basis[6]);
        CHECK(std::fabs(det - 1.0f) < 0.02f);

        // No-slip rolling sphere along flat SDF floor couples horizontal velocity into angular spin
        std::array<physics::RigidBodyMm, 1> roller{};
        roller[0].id = 11;
        roller[0].shape = physics::RigidShapeKind::Sphere;
        roller[0].pos_mm = Vec3Mm{0, 10'250, 0};
        roller[0].vel_mm_s = Vec3Mm{2'000, 0, 0};
        roller[0].half_extents_mm = Vec3Mm{250, 250, 250};
        roller[0].mass_g = 10'000;
        for (int s = 0; s < 15; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(roller, no_constraints, flat_floor_sdf, 20);
        }
        CHECK(roller[0].ang_vel_mrad_s.z != 0);
    }

    // 4.9 Spatial 3D Gas Advection-Diffusion Grid (16x3x16), Vertical Buoyancy & Exact 1 umol Conservation (§8.2)
    {
        const auto rules_g = *config::resolve_rule_stack("determinism_reference", seed);
        world::World wg = world::World::create(seed, rules_g);
        simulation::run_world_genesis(wg, 100u);
        auto& g0 = simulation::enable_spatial_gas_grid(wg, ChunkCoord3D{0, 0, 0}, 0u, 650, 0);
        auto& g1 = simulation::enable_spatial_gas_grid(wg, ChunkCoord3D{1, 0, 0}, 0u, 650, 0);
        (void)g1;
        // Inject concentrated CH4 in floor sump near East boundary + CO2 in ceiling dome
        g0.gas_umol[world::SpatialGasGrid::cell_index(15, 0, 8)][static_cast<std::size_t>(world::GasSpecies::CH4)] +=
            450'000LL;
        g0.gas_umol[world::SpatialGasGrid::cell_index(8, 2, 8)][static_cast<std::size_t>(world::GasSpecies::CO2)] +=
            450'000LL;

        const std::int64_t tot_ch4_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::CH4);
        const std::int64_t tot_co2_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::CO2);
        const std::int64_t tot_o2_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::O2);

        for (int s = 0; s < 30; ++s) {
            simulation::step_spatial_gas_grids(wg, 50);
        }

        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::CH4) == tot_ch4_0);
        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::CO2) == tot_co2_0);
        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::O2) == tot_o2_0);

        const auto& g0_after = wg.Hcal.gas_grids.at(ChunkCoord3D{0, 0, 0});
        const auto& g1_after = wg.Hcal.gas_grids.at(ChunkCoord3D{1, 0, 0});
        // Buoyancy lifted CH4 to ceiling zone 2 and sank CO2 to floor zone 0
        CHECK(g0_after.gas_umol[world::SpatialGasGrid::cell_index(15, 2, 8)]
                               [static_cast<std::size_t>(world::GasSpecies::CH4)] > 50'000LL);
        CHECK(g0_after.gas_umol[world::SpatialGasGrid::cell_index(8, 0, 8)]
                               [static_cast<std::size_t>(world::GasSpecies::CO2)] > 50'000LL);
        // Eastward draft advected CH4 across chunk boundary into (1,0,0)
        std::int64_t east_ch4 = 0;
        for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
            east_ch4 += g1_after.gas_umol[world::SpatialGasGrid::cell_index(0, y, 8)]
                                         [static_cast<std::size_t>(world::GasSpecies::CH4)];
        }
        CHECK_MSG(east_ch4 > 0, "SpatialGasGrid failed to advect CH4 eastward into neighbor chunk (1,0,0)");
        const auto lamp_ceil = simulation::sample_spatial_gas_lamp(g0_after, 31.0f, 2u, 16.5f);
        CHECK(lamp_ceil.ch4_permille > 0);
    }

    // 4.10 Commit E Physics & Simulation Conformance Verification (AP4-A1/A4/B2/B3/B4/B5/B6, AP5-A1/A5/B6/B8/B11/B14/B16)
    {
        // A. Swim eye offset +280 mm above water & dt-proportional buoyancy (AP5-B6)
        {
            auto deep_floor = [](Vec3Mm p) -> std::int64_t { return 5'000LL - p.y; };
            physics::CharacterBody sw{};
            sw.pos = QuantizedWorldPoint{0, 8'200, 0};
            physics::EnvironmentProbe ep{};
            ep.water_y_mm = 10'000LL;
            physics::MoveInput in{};
            for (int i = 0; i < 60; ++i) {
                physics::PhysicsWorld::move_character(sw, in, ep, deep_floor, 50);
            }
            const std::int64_t eye_y = sw.pos.y_mm + sw.eye_offset_mm;
            CHECK_MSG(sw.mode == physics::LocomotionMode::Swim && std::llabs(eye_y - (ep.water_y_mm + 280LL)) <= 10LL,
                      "Swim mode must stabilize eyes at water_y + 280 mm; eye_y=" + std::to_string(eye_y));
        }

        // B. Rough-rock climb (Mohs >= 3.0 & slope in [65..92] deg), stamina drain/regen & exact 35.0 C hypothermia penalty (AP5-A5, AP5-B14)
        {
            physics::CharacterBody cl{};
            cl.pos = QuantizedWorldPoint{0, 10'000, 0};
            cl.stamina_ms = 5'000;
            physics::EnvironmentProbe ep{};
            ep.rock_mohs_q16 = 327'680; // Mohs 5.0
            ep.wall_slope_deg = 80;
            ep.body_temp_mC = 37'000;
            physics::MoveInput in{};
            in.want_climb = true;
            in.wish_dir_y_q16 = 65536;
            physics::PhysicsWorld::move_character(cl, in, ep, flat_floor_sdf, 100);
            CHECK_MSG(cl.mode == physics::LocomotionMode::Climb && cl.stamina_ms < 5'000,
                      "Rough-rock climb should activate at Mohs>=3.0, slope 80 deg & drain stamina");
            // Smooth slope (45 deg) with no ladder/rope/hoist cannot climb
            ep.wall_slope_deg = 45;
            physics::PhysicsWorld::move_character(cl, in, ep, flat_floor_sdf, 100);
            CHECK_MSG(cl.mode != physics::LocomotionMode::Climb,
                      "Should not rough-rock climb on 45-degree slope without aid");
            // Hypothermia (< 35.0 C) reduces stamina recovery vs normothermia (35.0 C)
            physics::CharacterBody normo{}, hypo{};
            normo.pos = hypo.pos = QuantizedWorldPoint{0, 10'000, 0};
            normo.stamina_ms = hypo.stamina_ms = 4'000;
            physics::EnvironmentProbe ep_n{}, ep_h{};
            ep_n.body_temp_mC = 35'000;
            ep_h.body_temp_mC = 34'800;
            physics::MoveInput idle{};
            physics::PhysicsWorld::move_character(normo, idle, ep_n, flat_floor_sdf, 500);
            physics::PhysicsWorld::move_character(hypo, idle, ep_h, flat_floor_sdf, 500);
            CHECK_MSG(normo.stamina_ms > hypo.stamina_ms,
                      "Hypothermia (< 35.0 C) must reduce stamina recovery vs 35.0 C");
        }

        // C. Multi-tick smooth Mantle requiring 1800 mm standing clearance (AP5-B16)
        {
            // Step/ledge at x >= 100 mm rising from y = 10,000 mm to y = 11,100 mm (1,100 mm <= 1,350 mm), open above
            auto ledge_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t fl = (p.x >= 100LL) ? 11'100LL : 10'000LL;
                return fl - p.y;
            };
            physics::CharacterBody mb{};
            mb.pos = QuantizedWorldPoint{50, 10'000, 0};
            physics::EnvironmentProbe ep{};
            ep.near_ladder = true;
            physics::MoveInput in{};
            in.want_climb = true;
            in.wish_dir_x_q16 = 65536; // Push toward +X ledge
            physics::PhysicsWorld::move_character(mb, in, ep, ledge_sdf, 50);
            CHECK_MSG(mb.mantling && mb.pos.y_mm < 11'100LL && mb.pos.y_mm > 10'000LL,
                      "Mantle must smoothly interpolate over multiple ticks rather than teleporting");
            in.want_climb = false;
            in.wish_dir_x_q16 = 0;
            for (int i = 0; i < 6; ++i)
                physics::PhysicsWorld::move_character(mb, in, ep, ledge_sdf, 50);
            CHECK_MSG(!mb.mantling && mb.pos.y_mm >= 11'090LL && mb.pos.y_mm <= 11'110LL,
                      "Mantle must complete smoothly at exact ledge top; y=" + std::to_string(mb.pos.y_mm));

            // Low ceiling (only 1200 mm above ledge < 1800 mm required) must block mantle
            auto low_ceil_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t fl = (p.x >= 100LL) ? 11'100LL : 10'000LL;
                const std::int64_t ceil_d = (p.x >= 100LL) ? (p.y - 12'300LL) : -10'000LL;
                return std::max(fl - p.y, ceil_d);
            };
            physics::CharacterBody blocked{};
            blocked.pos = QuantizedWorldPoint{50, 10'000, 0};
            in.want_climb = true;
            in.wish_dir_x_q16 = 65536;
            physics::PhysicsWorld::move_character(blocked, in, ep, low_ceil_sdf, 50);
            CHECK_MSG(!blocked.mantling && blocked.pos.y_mm == 10'000LL,
                      "Mantle must be rejected when standing clearance above ledge is < 1800 mm");
        }

        // D. Bisected survey hammer echolocation probe <= 1 mm accuracy (AP5-B11)
        {
            // Slab from x = 1234 mm to x = 2345 mm (thickness = 1111 mm < 1800 mm)
            auto slab_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t d_front = 1234LL - p.x;
                const std::int64_t d_back = p.x - 2345LL;
                return -std::max(d_front, d_back);
            };
            const auto ep = physics::PhysicsWorld::survey_hammer_echolocation_probe(
                Vec3Mm{0, 0, 0}, Vec3Mm{65536, 0, 0}, slab_sdf, 10'000LL);
            CHECK_MSG(ep.hit_surface && std::llabs(ep.distance_mm - 1234LL) <= 1LL,
                      "Hammer probe front face distance must be bisected to <= 1 mm; got " +
                          std::to_string(ep.distance_mm));
            CHECK_MSG(ep.hollow_behind_wall && std::llabs(ep.wall_thickness_mm - 1111LL) <= 2LL,
                      "Hammer probe hollow wall thickness must be bisected to <= 2 mm; got " +
                          std::to_string(ep.wall_thickness_mm));
        }

        // E. Silt-out toggle & 25,000-tick settling + underwater fog density mapping (AP5-A1, AP5-B8)
        {
            auto silt_floor = [](Vec3Mm p) -> std::int64_t { return 9'000LL - p.y; };
            physics::CharacterBody sb{};
            sb.pos = QuantizedWorldPoint{0, 9'100, 0};
            physics::EnvironmentProbe ep{};
            ep.water_y_mm = 13'000LL;
            ep.over_sediment_floor = true;
            ep.enable_silt_out = false;
            physics::MoveInput in{};
            in.want_dive = true;
            in.sprint = true;
            in.wish_dir_x_q16 = 65536;
            physics::PhysicsWorld::move_character(sb, in, ep, silt_floor, 50);
            CHECK_MSG(sb.silt_turbidity_q16 == 0 && !sb.silt_plume_triggered,
                      "enable_silt_out=false must suppress silt turbidity");
            ep.enable_silt_out = true;
            physics::PhysicsWorld::move_character(sb, in, ep, silt_floor, 50);
            CHECK_MSG(sb.silt_turbidity_q16 == 121'242 && sb.silt_plume_triggered,
                      "enable_silt_out=true must trigger 1.85 Q16 silt plume near bottom");
            CHECK(physics::silt_turbidity_to_underwater_fog_density(0) >= 0.079f &&
                  physics::silt_turbidity_to_underwater_fog_density(0) <= 0.081f);
            CHECK(physics::silt_turbidity_to_underwater_fog_density(121'242) >= 1.84f &&
                  physics::silt_turbidity_to_underwater_fog_density(121'242) <= 1.86f);
        }

        // F. N2/O2 do NOT stratify under buoyancy; true Ideal Gas Boyle's Law; antisymmetric surface-only wind (AP4-B2/B3/B6)
        {
            const auto rules_e = *config::resolve_rule_stack("determinism_reference", seed);
            world::World we = world::World::create(seed, rules_e);
            simulation::run_world_genesis(we, 100u);
            auto& ch_e0 = we.Hcal.chambers[0];
            const std::int64_t o2_z0_init = ch_e0.gas_umol[0][1];
            const std::int64_t o2_z2_init = ch_e0.gas_umol[2][1];
            const std::int64_t n2_z0_init = ch_e0.gas_umol[0][0];
            we.Hcal.conduits.clear(); // Isolate single chamber buoyancy
            for (int t = 0; t < 40; ++t)
                simulation::step_three_zone_gases_and_wind(we, 50);
            CHECK_MSG(ch_e0.gas_umol[0][1] == o2_z0_init && ch_e0.gas_umol[2][1] == o2_z2_init &&
                          ch_e0.gas_umol[0][0] == n2_z0_init,
                      "Bulk atmospheric N2 and O2 must NOT stratify vertically under buoyancy (AP4-B2)");

            // Boyle's Law / Ideal Gas Law responds to temperature AND total moles via step_hydrology
            ch_e0.sealed = true;
            ch_e0.vented = false;
            ch_e0.temperature_mK = 286'000;
            simulation::step_hydrology(we, 50);
            const std::int32_t p_cool = ch_e0.pressure_Pa;
            ch_e0.temperature_mK = 429'000; // 1.5x absolute T -> ~1.5x P
            simulation::step_hydrology(we, 50);
            const std::int32_t p_hot = ch_e0.pressure_Pa;
            CHECK_MSG(p_hot > (p_cool * 14) / 10 && p_hot < (p_cool * 16) / 10,
                      "Sealed air bell pressure must obey ideal gas law P ~ n*R*T/V (AP4-B3)");

            // Antisymmetric chimney & surface-only barometric forcing (AP4-B6)
            world::World wa = world::World::create(seed, rules_e);
            world::World wb = world::World::create(seed, rules_e);
            simulation::run_world_genesis(wa, 50u);
            simulation::run_world_genesis(wb, 50u);
            wa.Hcal.chambers.resize(2);
            wb.Hcal.chambers.resize(2);
            wa.Hcal.chambers[0].floor_y_mm = -400'000;
            wa.Hcal.chambers[0].ceil_y_mm = -390'000;
            wa.Hcal.chambers[0].vented = true;
            wa.Hcal.chambers[0].temperature_mK = 310'000;
            wa.Hcal.chambers[1].floor_y_mm = -360'000;
            wa.Hcal.chambers[1].ceil_y_mm = -350'000;
            wa.Hcal.chambers[1].vented = true;
            wa.Hcal.chambers[1].temperature_mK = 310'000;
            wb.Hcal.chambers[0] = wa.Hcal.chambers[1];
            wb.Hcal.chambers[1] = wa.Hcal.chambers[0];
            wa.Hcal.conduits = {world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 0, 0, 65535, 200, 0, 0}};
            wb.Hcal.conduits = {world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 0, 0, 65535, 200, 0, 0}};
            simulation::step_three_zone_gases_and_wind(wa, 50);
            simulation::step_three_zone_gases_and_wind(wb, 50);
            CHECK_MSG(wa.Hcal.conduits[0].last_air_flux_mL == -wb.Hcal.conduits[0].last_air_flux_mL,
                      "Wind forcing must be strictly antisymmetric under node swap (AP4-B6)");
        }

        // G. Unshielded fire degrades shoring -> Hoek-Brown collapse with paired CarveSphere + DepositTalus (AP4-A4, AP4-B5)
        {
            const auto rules_f = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wf = world::World::create(seed, rules_f);
            simulation::run_world_genesis(wf, 100u);
            auto& sp = wf.Rho.spans[0];
            sp.gsi = 28;
            sp.sigma_ci_mpa = 22;
            sp.span_mm = 11'000;
            sp.arch_thickness_mm = 800;
            sp.shoring_support_mm = 600;
            sp.depth_m = 240;
            sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);

            world::ActiveFire f{};
            f.id = StableId{0xBAAD0001ull, 1u};
            f.chamber_index = 0u;
            f.gas_zone = 1u;
            f.fuel_g = 20'000;
            f.temperature_mK = 950'000;
            f.shielded_safety_lamp = false;
            f.active = true;
            wf.Rho.fires.push_back(f);

            const std::int32_t sh_before = sp.shoring_support_mm;
            for (int t = 0; t < 40; ++t) {
                (void)simulation::step_fire_and_deflagration(wf, 50);
                (void)simulation::structure::step_rock_mechanics(wf);
            }
            CHECK_MSG(wf.Rho.spans[0].shoring_support_mm < sh_before,
                      "Ordinary unshielded fire must burn away timber shoring (AP4-A4)");
            CHECK_MSG(wf.Rho.spans[0].collapsed,
                      "Burning timber shoring must drive marginal span to Hoek-Brown collapse");
            const auto it_ed = wf.Dcal.sdf_edits.find(wf.Rho.spans[0].chunk);
            bool has_carve = false, has_talus = false;
            if (it_ed != wf.Dcal.sdf_edits.end()) {
                for (const auto& ed : it_ed->second) {
                    if (ed.kind == geometry::SdfEditKind::CarveSphere) has_carve = true;
                    if (ed.kind == geometry::SdfEditKind::DepositTalus) has_talus = true;
                }
            }
            CHECK_MSG(has_carve && has_talus,
                      "Hoek-Brown collapse must emit paired CarveSphere + DepositTalus into Dcal (AP4-B5)");
        }

        // H. Aquifer flood trigger & virtual-pipe momentum surge conservation (AP4-A1, AP4-B4)
        {
            const auto rules_s = *config::resolve_rule_stack("determinism_reference", seed);
            world::World ws = world::World::create(seed, rules_s);
            simulation::run_world_genesis(ws, 100u);
            const std::int64_t total_w0 = simulation::total_hydro_water_mL(ws);
            const bool trig = simulation::trigger_aquifer_flood(ws, 0u, ChunkCoord3D{0, 0, 0}, 3'000'000LL, 0u);
            CHECK(trig && ws.Hcal.surge_grids.count(ChunkCoord3D{0, 0, 0}) == 1u);
            for (int t = 0; t < 20; ++t)
                simulation::step_flash_flood_grids(ws, 50);
            CHECK_MSG(simulation::total_hydro_water_mL(ws) == total_w0,
                      "Aquifer flash-flood surge must conserve world water to exact 1 mL");
            const auto& sg = ws.Hcal.surge_grids.at(ChunkCoord3D{0, 0, 0});
            std::int64_t spread_cells = 0;
            for (std::int64_t m : sg.water_mL) {
                if (m > 0) ++spread_cells;
            }
            CHECK_MSG(spread_cells >= 25,
                      "Virtual-pipe surge wave must propagate outward across cells; spread_cells=" +
                          std::to_string(spread_cells));
        }
    }
}

} // namespace islwe::tests
