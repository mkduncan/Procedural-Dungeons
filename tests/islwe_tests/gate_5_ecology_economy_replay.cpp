#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <iostream>
#include <string>

namespace islwe::tests {

// =============================================================================
// GATE 5: 12-Species Ecology, 18-Good / 12-Recipe Gram Balance, Epistemic, R0<->R4
// =============================================================================
void gate_5_ecology_economy_epistemic_realization() {
    std::cout << "[Gate 5] 12-Species Ecology, 18-Good/12-Recipe Gram Balance & Epistemic Separation...\n";

    const Seed128 seed = seed128_from_u64(0x55AA55AA11223344ull, 0x77889900AABBCCDDull);
    const auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    simulation::run_world_genesis(w, 250u);

    CHECK(!w.Theta.events.empty());
    CHECK(!w.Theta.artifacts.empty());
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.1 12-Species Sunlight-Free Ecology
    CHECK(simulation::species_catalog().size() == 12u);
    for (int i = 0; i < 40; ++i)
        simulation::step_ecology(w, 1000);
    for (const auto& [cc, reg] : w.Lambda.regions) {
        (void)cc;
        for (std::int64_t b : reg.biomass_mg)
            CHECK(b >= 0);
    }

    // 5.2 Exact Integer Gram Equality across ALL 12 Recipes + Live execute_recipe Conservation.
    CHECK(simulation::goods_catalog().size() == 18u);
    const auto& recipes = simulation::recipes_catalog();
    CHECK(recipes.size() == 12u);
    for (const auto& r : recipes) {
        std::int64_t in_g = 0, out_g = 0;
        const bool ok = simulation::verify_recipe_gram_balance(r, &in_g, &out_g);
        CHECK_MSG(ok && in_g == out_g && in_g > 0,
                  std::string(r.recipe_id) + " in=" + std::to_string(in_g) + " out=" + std::to_string(out_g));
    }

    // Live execution conservation test across all 12 recipes
    CHECK(!w.Xi.holds.empty());
    auto& hold = w.Xi.holds[0];
    for (std::size_t g = 0; g < 18u; ++g)
        hold.goods_units[g] = 100;
    auto total_system_mass_g = [&]() -> std::int64_t {
        std::int64_t m = w.Hcal.conserved_vapor_sink_mL + w.Hcal.conserved_co2_sink_g;
        const auto& goods = simulation::goods_catalog();
        for (std::size_t g = 0; g < 18u; ++g) {
            m += hold.goods_units[g] * goods[g].unit_mass_g;
        }
        return m;
    };
    const std::int64_t mass_before = total_system_mass_g();
    for (std::uint8_t rid = 0; rid < 12u; ++rid) {
        CHECK(simulation::execute_recipe(w, 0u, rid));
        CHECK_MSG(total_system_mass_g() == mass_before, "mass drift after recipe " + std::to_string(rid));
    }

    // 5.3 Single-custodian artifact invariance across R0 <-> R4 transitions
    const ChunkCoord3D reg_c{0, 0, 0};
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R4);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R2);
    CHECK(simulation::verify_single_custodian_artifacts(w));
    simulation::transition_region_tier(w, reg_c, world::RealizationTier::R0);
    CHECK(simulation::verify_single_custodian_artifacts(w));

    // 5.4 Overdue Expedition Rescue Dispatch
    world::ExpeditionCharter overdue{};
    overdue.charter_id = StableId{9001, 1};
    overdue.hold_id = hold.hold_id;
    overdue.filed_route = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, ChunkCoord3D{1, -1, 0}};
    overdue.departed_at = WorldTime{0};
    overdue.expected_return = WorldTime{1000};
    overdue.grace_ticks = 500;
    overdue.trapped = true;
    w.Sigma.expeditions.push_back(overdue);
    w.Omega.now.ticks = 5000; // Past expected_return + grace_ticks.
    const std::uint32_t rescues = simulation::step_expeditions_and_rescues(w);
    CHECK(rescues >= 1u);

    // 5.5 Tri-Modal Sensory AI (Zero Omniscience: lantern doused -> 0 m sight)
    simulation::SensoryQuery dark_q{};
    dark_q.observer_is_blind_troglomorph = false;
    dark_q.target_illuminance_millilux = 0; // Pitch black.
    dark_q.distance_mm = 2000;
    dark_q.emitted_sound_db = 10;
    const auto dark_res = simulation::evaluate_sensory_detection(dark_q);
    CHECK(!dark_res.detected_by_sight && dark_res.max_sight_range_mm == 0);

    simulation::SensoryQuery blind_q = dark_q;
    blind_q.observer_is_blind_troglomorph = true;
    blind_q.emitted_sound_db = 58;
    const auto blind_res = simulation::evaluate_sensory_detection(blind_q);
    CHECK(!blind_res.detected_by_sight && blind_res.detected_by_hearing);

    // 5.6 Strict Epistemic Separation (Kappa != Theta)
    const ObjectId npc_id{777, 1};
    auto& ak = w.Kappa.agent_knowledge[npc_id];
    ak.agent_id = npc_id;
    ak.visited_chunks = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}};
    ak.beliefs.push_back(world::BeliefRecord{w.Theta.artifacts[0].artifact_id, ChunkCoord3D{1, 0, 0},
                                             "Artifact still in old vault", 50000, WorldTime{100}, true});
    // Objective Theta moves artifact to (5, -2, 3), while NPC's Kappa stays stale.
    w.Theta.artifacts[0].current_chunk = ChunkCoord3D{5, -2, 3};
    const auto map_item = simulation::author_npc_parchment_map(w, npc_id);
    CHECK(map_item.contains_outdated_drift);
    CHECK(map_item.known_chunks.size() == 2u);

    // 5.7 BLAKE3-Checksummed Deterministic Session Replay V2 (ISLWE-REPLAY-V2) & Tamper Rejection (§10.5, §18)
    {
        const Seed128 rseed = seed128_from_u64(0x9988776655443322ull, 0x1122334455667788ull);
        const auto rrules = *config::resolve_rule_stack("default", rseed);
        world::World rw = world::World::create(rseed, rrules);
        simulation::run_world_genesis(rw, rrules.identity.history_years);

        simulation::ClockSession recorder(simulation::ClockDriverKind::RealTime, 50);
        std::vector<simulation::ReplayCheckpoint> cps;
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "craft", 0, 0, 0, 0, {}, ""});
        recorder.advance_real_time(rw, 150);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "sluice", 0, 32768, 0, 0, {}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 150);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "excavate", 16000, 12000, 16000, 800,
                                                                  ChunkCoord3D{0, 0, 0}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 100);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "blaze", 16384, 11200, 15000, 0,
                                                                  ChunkCoord3D{0, 0, 0}, "GAS"});
        recorder.record_and_apply(rw,
                                  simulation::RecordedCommand{rw.Omega.now, "player_state", 16384, 12320, 15200,
                                                              (92LL << 16) | (1LL << 8), ChunkCoord3D{0, 0, 0}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 200);

        simulation::ReplaySession sess{};
        sess.master_seed = rseed;
        sess.preset_id = "default";
        sess.history_years = rrules.identity.history_years;
        sess.fixed_step_ms = 50;
        sess.end_tick = rw.Omega.now;
        sess.identity_hash = rrules.identity_hash;
        sess.gameplay_hash = rrules.gameplay_hash;
        sess.expected_final_hash = rw.compute_authoritative_hash();
        sess.commands = recorder.recorded_log();
        sess.checkpoints = cps;

        Blake3Hash digest{};
        const std::string checksummed_json = sess.to_canonical_json_checksummed(&digest);
        const auto parsed_sess = simulation::ReplaySession::from_json_verified(checksummed_json);
        CHECK(parsed_sess.has_value());
        const auto vr = simulation::run_verified_replay(*parsed_sess);
        CHECK(vr.ok && vr.commands_applied == 5u && vr.checkpoints_verified == 3u &&
              vr.actual_final_hash == sess.expected_final_hash);

        // Adversarial tamper test: alter payload without updating session_blake3 -> MUST reject with ChecksumFailure.
        std::string tampered = checksummed_json;
        const auto pos = tampered.find("\"GAS\"");
        CHECK(pos != std::string::npos);
        tampered[pos + 1] = 'X';
        const auto bad_parse = simulation::ReplaySession::from_json_verified(tampered);
        CHECK(!bad_parse.has_value() && bad_parse.error().kind == FailureKind::ChecksumFailure);

        // Intermediate checkpoint divergence rejection: corrupt checkpoint[1] hash -> MUST fail closed.
        simulation::ReplaySession bad_cp = sess;
        bad_cp.checkpoints[1].state_hash[0] ^= 0xFFu;
        const auto vr_cp = simulation::run_verified_replay(bad_cp);
        CHECK(!vr_cp.ok && vr_cp.checkpoints_verified == 1u);

        // Rule-hash mismatch rejection: corrupt identity_hash -> run_verified_replay MUST fail closed.
        simulation::ReplaySession mismatched = sess;
        mismatched.identity_hash[0] ^= 0xFFu;
        const auto vr_mismatch = simulation::run_verified_replay(mismatched);
        CHECK(!vr_mismatch.ok);
    }

    // 5.5 Parallel Simulation Determinism (1T == 4T Bit-Identical) & StateProposal Conflict Resolution (§3.3, §4.4)
    {
        auto build_multi_world = [&]() -> world::World {
            world::World wm = world::World::create(seed, rs);
            simulation::run_world_genesis(wm, 200u);
            for (std::int64_t cx = 0; cx < 3; ++cx) {
                (void)simulation::enable_coupled_surge_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u);
                (void)simulation::enable_spatial_gas_grid(wm, ChunkCoord3D{cx, 0, 0}, 0u, 420, -160);
            }
            (void)simulation::inject_flash_flood_surge(wm, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 6'000'000LL, 0u);
            // Populate >= 16 chambers, spans, and ecology regions so ALL 6 parallelized phases fan out on 4T.
            for (std::int64_t k = 0; k < 18; ++k) {
                world::HydroChamberNode ch = wm.Hcal.chambers[0];
                ch.id = StableId{8000ull + static_cast<std::uint64_t>(k), 1};
                ch.chunk = ChunkCoord3D{k, 0, 1};
                ch.exposes_sulfide = ((k & 1) == 0);
                wm.Hcal.chambers.push_back(ch);

                world::StructuralSpan sp{};
                sp.id = StableId{9000ull + static_cast<std::uint64_t>(k), 1};
                sp.chunk = ChunkCoord3D{k, -1, 0};
                sp.rock_unit_id = 3u;
                sp.gsi = (k == 0) ? 32 : 68;
                sp.sigma_ci_mpa = (k == 0) ? 20 : 85;
                sp.density_kg_m3 = 2450;
                sp.span_mm = (k == 0) ? 19'000 : 7'000;
                sp.arch_thickness_mm = (k == 0) ? 550 : 2'600;
                sp.depth_m = 420;
                wm.Rho.spans.push_back(sp);

                if (!wm.Lambda.regions.empty()) {
                    world::RegionEcology reg = wm.Lambda.regions.begin()->second;
                    reg.region_chunk = ChunkCoord3D{k, -1, 1};
                    wm.Lambda.regions[reg.region_chunk] = reg;
                }
            }
            return wm;
        };

        world::World w1 = build_multi_world();
        world::World w4 = build_multi_world();
        JobSystem pool4(4u);
        for (int t = 0; t < 30; ++t) {
            simulation::step_world_tick(w1, 50, nullptr);
            simulation::step_world_tick(w4, 50, &pool4);
        }
        CHECK_MSG(w1.compute_authoritative_hash() == w4.compute_authoritative_hash(),
                  "Parallel 4T step_world_tick diverged from 1T single-threaded hash!");

        // Direct StateProposal deterministic conflict resolution (order-invariant priority DESC + AABB exclusivity)
        world::StateProposal p_hi{};
        p_hi.proposer_id = StableId{1, 1};
        p_hi.priority = 200u;
        p_hi.sequence = 1u;
        p_hi.conflict_aabb = AabbMm{{0, 0, 0}, {1000, 1000, 1000}};
        p_hi.exclusive_spatial = true;
        p_hi.payload_tag = "roof_a";

        world::StateProposal p_lo{};
        p_lo.proposer_id = StableId{2, 1};
        p_lo.priority = 100u;
        p_lo.sequence = 2u;
        p_lo.conflict_aabb = AabbMm{{500, 500, 500}, {1500, 1500, 1500}};
        p_lo.exclusive_spatial = true;
        p_lo.payload_tag = "roof_b";

        world::StateProposal p_ok{};
        p_ok.proposer_id = StableId{3, 1};
        p_ok.priority = 150u;
        p_ok.sequence = 3u;
        p_ok.conflict_aabb = AabbMm{{3000, 0, 0}, {4000, 1000, 1000}};
        p_ok.exclusive_spatial = true;
        p_ok.payload_tag = "roof_c";

        std::vector<world::StateProposal> order_a{p_lo, p_ok, p_hi};
        std::vector<world::StateProposal> order_b{p_hi, p_lo, p_ok};
        const auto res_a = world::resolve_proposals_deterministic(order_a);
        const auto res_b = world::resolve_proposals_deterministic(order_b);
        CHECK(res_a.accepted.size() == 2u && res_a.rejected.size() == 1u);
        CHECK(res_a.accepted[0].proposer_id == p_hi.proposer_id && res_a.accepted[1].proposer_id == p_ok.proposer_id);
        CHECK(res_a.rejected[0].proposer_id == p_lo.proposer_id);
        CHECK(res_a.accepted.size() == res_b.accepted.size() && res_a.rejected.size() == res_b.rejected.size());
        CHECK(res_a.accepted[0].proposer_id == res_b.accepted[0].proposer_id);

        // Non-exclusive proposal overlapping accepted exclusive spatial AABB must be rejected (AP2-B10)
        world::StateProposal p_non_excl{};
        p_non_excl.proposer_id = StableId{4, 1};
        p_non_excl.priority = 120u;
        p_non_excl.sequence = 1u;
        p_non_excl.conflict_aabb = AabbMm{{200, 200, 200}, {800, 800, 800}};
        p_non_excl.exclusive_spatial = false;
        p_non_excl.payload_tag = "overlap_non_excl";
        const auto res_ne = world::resolve_proposals_deterministic({p_non_excl, p_hi});
        CHECK(res_ne.accepted.size() == 1u && res_ne.accepted[0].proposer_id == p_hi.proposer_id);
        CHECK(res_ne.rejected.size() == 1u && res_ne.rejected[0].proposer_id == p_non_excl.proposer_id);
    }

    // 5.10 Fixed 20 Hz Timestep Invariance across 30 / 60 / 144 FPS Schedules + Catch-up Cap (Part A §3, AP1-B3)
    {
        auto flat_floor_sdf = [](Vec3Mm p) noexcept -> std::int64_t { return -p.y; };
        struct FpsRunResult {
            std::int64_t end_ticks{0};
            std::uint64_t total_steps{0};
            Blake3Hash world_hash{};
            QuantizedWorldPoint char_pos{};
            Vec3Mm char_vel{};
        };
        auto run_at_fps = [&](int fps) -> FpsRunResult {
            world::World wf = world::World::create(seed, rs);
            simulation::run_world_genesis(wf, 50u);
            simulation::ClockSession clk(simulation::ClockDriverKind::RealTime, 50);

            physics::CharacterBody ch{};
            ch.pos = QuantizedWorldPoint{2000, 0, 2000};
            ch.grounded = true;
            physics::MoveInput in{};
            in.wish_dir_x_q16 = 65536;
            in.sprint = true;
            physics::EnvironmentProbe env{};

            // Simulate exact 1,000,000 us (1.0 second) at the given render FPS with sub-ms remainder carry
            const std::uint64_t total_target_us = 1'000'000u;
            const std::uint64_t frame_us = total_target_us / static_cast<std::uint64_t>(fps);
            std::uint64_t elapsed_total_us = 0u;
            std::uint64_t rem_us = 0u;
            while (elapsed_total_us < total_target_us) {
                const std::uint64_t step_us = std::min(frame_us, total_target_us - elapsed_total_us);
                elapsed_total_us += step_us;
                const std::uint64_t tot_us = step_us + rem_us;
                const std::int32_t el_ms = static_cast<std::int32_t>(tot_us / 1000u);
                rem_us = tot_us % 1000u;

                (void)clk.advance_real_time_with_callback(
                    wf, el_ms,
                    [&](std::int32_t dt_ms) {
                        physics::PhysicsWorld::move_character(ch, in, env, flat_floor_sdf, dt_ms);
                    },
                    nullptr, 5u);
            }
            return FpsRunResult{wf.Omega.now.ticks, clk.total_steps(), wf.compute_authoritative_hash(), ch.pos,
                                ch.vel_mm_s};
        };

        const auto r30 = run_at_fps(30);
        const auto r60 = run_at_fps(60);
        const auto r144 = run_at_fps(144);
        CHECK(r30.end_ticks == 1000 && r30.total_steps == 20u);
        CHECK(r60.end_ticks == 1000 && r60.total_steps == 20u);
        CHECK(r144.end_ticks == 1000 && r144.total_steps == 20u);
        CHECK_MSG(r30.world_hash == r60.world_hash && r60.world_hash == r144.world_hash,
                  "Authoritative world hash differed between 30/60/144 FPS schedules!");
        CHECK_MSG(r30.char_pos == r60.char_pos && r60.char_pos == r144.char_pos,
                  "Character position differed between 30/60/144 FPS schedules!");
        CHECK(r30.char_pos.x_mm > 5000); // Actually moved forward
        CHECK(r30.char_vel == r60.char_vel && r60.char_vel == r144.char_vel);

        // Spiral-of-death catch-up cap: 5,000 ms stall executes at most 5 fixed steps and clears backlog
        world::World wcap = world::World::create(seed, rs);
        simulation::ClockSession cap_clk(simulation::ClockDriverKind::RealTime, 50);
        const std::uint32_t ran_steps = cap_clk.advance_real_time(wcap, 5000, nullptr, 5u);
        CHECK(ran_steps == 5u && cap_clk.total_steps() == 5u && cap_clk.accumulator_ms() == 0);
        CHECK(cap_clk.interpolation_alpha() == 0.0f);
    }

    // 5.8 Commit E: Recipe CO2 routed to crafting hold's chamber (AP4-B7) & Replay set_tier/enable_grids/sync_chunk parity (AP8-B3)
    {
        world::World wc = world::World::create(seed, rs);
        simulation::run_world_genesis(wc, 100u);
        CHECK(wc.Xi.holds.size() >= 2u && wc.Hcal.chambers.size() >= 2u);
        const std::int64_t ch0_co2_before = wc.Hcal.chambers[0].gas_umol[0][2];
        const std::int64_t ch1_co2_before = wc.Hcal.chambers[1].gas_umol[0][2];
        // Recipe #2 (smelt_iron) emits 1000 g CO2; execute in hold 1 -> must vent to chamber 1, NOT chamber 0!
        CHECK(simulation::execute_recipe(wc, 1u, 2u));
        CHECK_MSG(wc.Hcal.chambers[0].gas_umol[0][2] == ch0_co2_before,
                  "Recipe CO2 from hold 1 leaked into chamber 0 (AP4-B7)");
        CHECK_MSG(wc.Hcal.chambers[1].gas_umol[0][2] > ch1_co2_before,
                  "Recipe CO2 from hold 1 was not routed to hold 1's chamber (AP4-B7)");

        // Replay session with set_tier + enable_grids + sync_chunk + craft + shore reproduces bit-identical hash (AP8-B3)
        world::World w_rec = world::World::create(seed, rs);
        simulation::run_world_genesis(w_rec, 100u);
        simulation::ClockSession rclk(simulation::ClockDriverKind::RealTime, 50);
        rclk.record_and_apply(w_rec, simulation::RecordedCommand{{}, "set_tier", 4, 0, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(w_rec, simulation::RecordedCommand{{}, "enable_grids", 0, 320, -140, 1, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(w_rec, simulation::RecordedCommand{{}, "shore", 1200, 0, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.record_and_apply(w_rec, simulation::RecordedCommand{{}, "craft", 0, 8, 0, 0, ChunkCoord3D{0, 0, 0}, {}});
        rclk.advance_real_time(w_rec, 250);
        simulation::ReplaySession s_e{};
        s_e.master_seed = seed;
        s_e.preset_id = "default";
        s_e.history_years = 100u;
        s_e.fixed_step_ms = 50;
        s_e.end_tick = w_rec.Omega.now;
        s_e.identity_hash = rs.identity_hash;
        s_e.gameplay_hash = rs.gameplay_hash;
        s_e.expected_final_hash = w_rec.compute_authoritative_hash();
        s_e.commands = rclk.recorded_log();
        const auto vr_e = simulation::run_verified_replay(s_e);
        CHECK_MSG(vr_e.ok && vr_e.actual_final_hash == s_e.expected_final_hash,
                  "Replay with set_tier/enable_grids/shore/craft failed bit-identity: " + vr_e.error);
    }
}

} // namespace islwe::tests
