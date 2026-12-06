#include "test_harness.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"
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
    for (int i = 0; i < 40; ++i) simulation::step_ecology(w, 1000);
    for (const auto& [cc, reg] : w.Lambda.regions) {
        (void)cc;
        for (std::int64_t b : reg.biomass_mg) CHECK(b >= 0);
    }

    // 5.2 Exact Integer Gram Equality across ALL 12 Recipes + Live execute_recipe Conservation!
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
    for (std::size_t g = 0; g < 18u; ++g) hold.goods_units[g] = 100;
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
    w.Omega.now.ticks = 5000; // Past expected_return + grace_ticks!
    const std::uint32_t rescues = simulation::step_expeditions_and_rescues(w);
    CHECK(rescues >= 1u);

    // 5.5 Tri-Modal Sensory AI (Zero Omniscience: lantern doused -> 0 m sight)
    simulation::SensoryQuery dark_q{};
    dark_q.observer_is_blind_troglomorph = false;
    dark_q.target_illuminance_millilux = 0; // Pitch black!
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
    ak.beliefs.push_back(world::BeliefRecord{
        w.Theta.artifacts[0].artifact_id, ChunkCoord3D{1, 0, 0}, "Artifact still in old vault", 50000, WorldTime{100}, true
    });
    // Objective Theta moves artifact to (5, -2, 3), while NPC's Kappa stays stale!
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
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "excavate", 16000, 12000, 16000, 800, ChunkCoord3D{0, 0, 0}, ""});
        cps.push_back(simulation::ReplayCheckpoint{rw.Omega.now, rw.compute_authoritative_hash()});
        recorder.advance_real_time(rw, 100);
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "blaze", 16384, 11200, 15000, 0, ChunkCoord3D{0, 0, 0}, "GAS"});
        recorder.record_and_apply(rw, simulation::RecordedCommand{rw.Omega.now, "player_state", 16384, 12320, 15200, (92LL << 16) | (1LL << 8), ChunkCoord3D{0, 0, 0}, ""});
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
        CHECK(vr.ok && vr.commands_applied == 5u && vr.checkpoints_verified == 3u && vr.actual_final_hash == sess.expected_final_hash);

        // Adversarial tamper test: alter payload without updating session_blake3 -> MUST reject with ChecksumFailure!
        std::string tampered = checksummed_json;
        const auto pos = tampered.find("\"GAS\"");
        CHECK(pos != std::string::npos);
        tampered[pos + 1] = 'X';
        const auto bad_parse = simulation::ReplaySession::from_json_verified(tampered);
        CHECK(!bad_parse.has_value() && bad_parse.error().kind == FailureKind::ChecksumFailure);

        // Intermediate checkpoint divergence rejection: corrupt checkpoint[1] hash -> MUST fail closed!
        simulation::ReplaySession bad_cp = sess;
        bad_cp.checkpoints[1].state_hash[0] ^= 0xFFu;
        const auto vr_cp = simulation::run_verified_replay(bad_cp);
        CHECK(!vr_cp.ok && vr_cp.checkpoints_verified == 1u);

        // Rule-hash mismatch rejection: corrupt identity_hash -> run_verified_replay MUST fail closed!
        simulation::ReplaySession mismatched = sess;
        mismatched.identity_hash[0] ^= 0xFFu;
        const auto vr_mismatch = simulation::run_verified_replay(mismatched);
        CHECK(!vr_mismatch.ok);
    }
}


} // namespace islwe::tests
