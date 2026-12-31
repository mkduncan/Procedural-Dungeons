#include "infinite_world_internal.hpp"
#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>
#include <set>

namespace islwe::runtime {

using namespace detail;

// =============================================================================
// Hyper-Realistic 6-Mode Physical Controller:
//   Walk / Crouch / Crawl / Ladder-Rope Climb + Mantle / Buoyant Swim / Siphon Dive
//   + Solid Prop Collisions + Hard-Surface Fall Trauma + Quadratic Water Plunge Drag.
// =============================================================================
void InfiniteWorldStreamer::apply_player_damage(FpsControllerState& ctrl, float dmg_hp, std::string_view cause,
                                                std::optional<HitSource> source) {
    if (ctrl.free_fly || ctrl.is_dead || dmg_hp <= 0.0f) return;
    if (attached_world_) {
        // Scale hazard damage by GameplayConfig::hazard_lethality_u16 (32768 == 1.0x, 0 == off, AP1-C3, AP1-D4)
        const math::FixedRatioQ16_16 lethality_scale{
            static_cast<std::int64_t>(attached_world_->Omega.rules.gameplay.hazard_lethality_u16) * 2LL};
        const float scale_f = static_cast<float>(lethality_scale.raw) / static_cast<float>(math::kOneQ16);
        dmg_hp *= scale_f;
        if (dmg_hp <= 0.0f) return;
    }
    ctrl.health_hp = std::max(0.0f, ctrl.health_hp - dmg_hp);
    ctrl.regen_delay_s = 4.5f;
    ctrl.damage_flash_s = std::min(1.0f, ctrl.damage_flash_s + std::clamp(dmg_hp / 26.0f, 0.22f, 0.95f));
    if (source) {
        // In place of the mark that has the least time left
        *std::min_element(ctrl.hit_marks.begin(), ctrl.hit_marks.end(), [](const HitMark& a, const HitMark& b) {
            return a.left_s < b.left_s;
        }) = HitMark{*source, HitMark::kShownS};
    }
    if (ctrl.health_hp <= 0.0f) {
        ctrl.health_hp = 0.0f;
        ctrl.is_dead = true;
        ctrl.just_died_this_frame = true;
        ctrl.death_timer_s = 1.55f;
        ++ctrl.death_count;
        ctrl.last_death_cause = std::string(cause);
        ctrl.vx = 0.0f;
        ctrl.vz = 0.0f;
    }
}

void InfiniteWorldStreamer::respawn_player(float& lx_m, float& ly_m, float& lz_m, FpsControllerState& ctrl,
                                           bool synchronous_fill) {
    bool use_bc = false;
    ChunkCoord3D bc_chunk{};
    Vec3Mm bc_mm{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        use_bc = has_breadcrumb_;
        bc_chunk = breadcrumb_chunk_;
        bc_mm = breadcrumb_mm_;
    }

    if (use_bc) {
        flush_streaming();
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            origin_chunk_ = bc_chunk;
            evict_distant_entities_locked();
        }
        lx_m = static_cast<float>(bc_mm.x - bc_chunk.x * kChunkExtentMm) * 0.001f;
        const float foot_ly = static_cast<float>(bc_mm.y - bc_chunk.y * kChunkExtentMm) * 0.001f - 0.30f;
        lz_m = static_cast<float>(bc_mm.z - bc_chunk.z * kChunkExtentMm) * 0.001f;
        ly_m = foot_ly + 1.68f;
        update_player(lx_m, ly_m, lz_m, 0.0f, 0.0f, 0.0f, synchronous_fill);
    } else {
        teleport_to_chunk(0, 0, 0, lx_m, ly_m, lz_m, synchronous_fill);
    }

    ctrl.health_hp = ctrl.max_health_hp;
    ctrl.regen_delay_s = 0.0f;
    ctrl.damage_flash_s = 0.0f;
    ctrl.hit_marks = {};
    ctrl.breath_o2_s = 45.0f;
    ctrl.stamina = 100.0f;
    ctrl.body_temp_mK = 310'150;
    ctrl.body_temp_rem_uK = 0;
    ctrl.body_temp_c = 37.0f;
    ctrl.wetness = 0.0f;
    ctrl.lantern_sway_x = 0.0f;
    ctrl.lantern_sway_vx = 0.0f;
    ctrl.lantern_sway_y = 0.0f;
    ctrl.lantern_sway_vy = 0.0f;
    ctrl.vx = 0.0f;
    ctrl.vy = 0.0f;
    ctrl.vz = 0.0f;
    ctrl.eye_height_m = 1.68f;
    ctrl.camera_dip_m = 0.0f;
    ctrl.camera_dip_vel = 0.0f;
    ctrl.camera_roll_rad = 0.0f;
    ctrl.stagger_timer_s = 0.0f;
    ctrl.crouching = false;
    ctrl.crawling = false;
    ctrl.climbing = false;
    ctrl.swimming = false;
    ctrl.diving = false;
    ctrl.lantern_lit = true;
    ctrl.is_dead = false;
    ctrl.death_timer_s = 0.0f;
    ctrl.just_respawned_this_frame = true;
    ctrl.pending_melee_strike = false;
    ctrl.pending_strike_hit_delivered = false;
    ctrl.queued_melee_swing = false;
    ctrl.pending_strike_had_target = false;
    ctrl.has_completed_melee_result = false;
    ctrl.completed_melee_hit_enemy = false;
    ctrl.completed_melee_defeated_enemy = false;
    ctrl.completed_melee_report.clear();

    // Reset authoritative millimetre character body on respawn
    auth_char_body_.stamina_ticks = 1'200'000;
    auth_char_body_.pulmonary_o2_ticks = 5'400'000;
    auth_char_body_.silt_turbidity_q16 = 0;
    auth_char_body_.vel_mm_s = Vec3Mm{};
    auth_char_body_.mantling = false;
    auth_char_body_.mode = physics::LocomotionMode::Stand;
    auth_body_synced_ = false;

    // Give brief spawn-safety grace window against nearby predators
    const Vec3Mm player_mm = chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m);
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& e : population().inhabitants) {
            const float edx = static_cast<float>(e.pos_mm.x - player_mm.x) * 0.001f;
            const float edz = static_cast<float>(e.pos_mm.z - player_mm.z) * 0.001f;
            if (e.active && e.kind == InteractiveKind::HostilePredator && det_hypot_f(edx, edz) < 9.5f) {
                e.alert_hold_s = 0.0f;
                e.alerted_sight = false;
                e.alerted_sound = false;
                e.windup_s = 0.0f;
                e.attack_cooldown_s = 2.5f;
            }
        }
    }

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, 0.0f, true);
    if (is_breadcrumb_beacon_active()) {
        const Vec3Mm p_mm{origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                          origin_chunk_.y * kChunkExtentMm +
                              static_cast<std::int64_t>(std::llround((ly_m - ctrl.eye_height_m + 0.30f) * 1000.0)),
                          origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))};
        (void)recompute_beacon_path(p_mm);
    }
}

void InfiniteWorldStreamer::sync_authoritative_body_from_local(float lx_m, float ly_m, float lz_m,
                                                               const FpsControllerState& ctrl) {
    const ChunkCoord3D cur_origin = origin_chunk();
    const float cur_fy_in = ly_m - ctrl.eye_height_m;
    const Vec3Mm in_feet_mm = chunk_local_f_to_mm(cur_origin, lx_m, cur_fy_in, lz_m);
    auth_char_body_.pos = QuantizedWorldPoint{in_feet_mm.x, in_feet_mm.y, in_feet_mm.z};
    auth_char_body_.vel_mm_s = Vec3Mm{static_cast<std::int64_t>(std::llround(static_cast<double>(ctrl.vx) * 1000.0)),
                                      static_cast<std::int64_t>(std::llround(static_cast<double>(ctrl.vy) * 1000.0)),
                                      static_cast<std::int64_t>(std::llround(static_cast<double>(ctrl.vz) * 1000.0))};
    auth_char_body_.grounded = ctrl.grounded;
    auth_char_body_.stamina_ticks = std::clamp<std::int32_t>(
        static_cast<std::int32_t>(std::llround(static_cast<double>(ctrl.stamina) * 12000.0)), 0, 1'200'000);
    auth_char_body_.pulmonary_o2_ticks = std::clamp<std::int32_t>(
        static_cast<std::int32_t>(std::llround(static_cast<double>(ctrl.breath_o2_s) * 120000.0)), 0, 5'400'000);
    auth_char_body_.push_mm_s = Vec3Mm{};
    auth_char_body_.mantling = false;
    auth_char_body_.mode = ctrl.free_fly ? physics::LocomotionMode::Fly : physics::LocomotionMode::Stand;
    last_synced_auth_feet_mm_ = in_feet_mm;
    auth_body_synced_ = true;
}

void InfiniteWorldStreamer::step_fps_controller(float& lx_m, float& ly_m, float& lz_m, FpsControllerState& ctrl,
                                                float wish_x, float wish_z, float fly_y, bool sprint, bool jump,
                                                bool crouch, bool crawl, float dt_s, float look_pitch_rad,
                                                float look_yaw_rad, Vec3Mm surge_drag_mN) {
    ScopedDeterministicFp fp_guard;
#if defined(ISLWE_BUILD_DETERMINISM)
    if (!is_deterministic_fp_env_active()) {
        std::fprintf(stderr, "ISLWE_BUILD_DETERMINISM: non-deterministic FP state in step_fps_controller\n");
        std::abort();
    }
#endif
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    ctrl.landed_this_frame = false;
    ctrl.impact_speed_mps = 0.0f;
    ctrl.impact_energy_joules = 0.0f;
    ctrl.entered_water_this_frame = false;
    ctrl.water_entry_speed_mps = 0.0f;
    ctrl.exited_water_this_frame = false;
    ctrl.footstep_this_frame = false;
    ctrl.stepped_mycelium_this_frame = false;
    ctrl.just_died_this_frame = false;
    ctrl.just_respawned_this_frame = false;

    if (ctrl.regen_delay_s > 0.0f) ctrl.regen_delay_s = std::max(0.0f, ctrl.regen_delay_s - dt);
    if (ctrl.damage_flash_s > 0.0f) ctrl.damage_flash_s = std::max(0.0f, ctrl.damage_flash_s - dt * 2.2f);
    for (HitMark& mark : ctrl.hit_marks)
        mark.left_s = std::max(0.0f, mark.left_s - dt);

    // Handle fallen/dead state -> brief collapse then automatic respawn at Checkpoint.
    if (ctrl.is_dead) {
        ctrl.eye_height_m += (0.38f - ctrl.eye_height_m) * std::min(1.0f, dt * 8.0f);
        ctrl.camera_roll_rad += (0.36f - ctrl.camera_roll_rad) * std::min(1.0f, dt * 6.0f);
        ctrl.vx = 0.0f;
        ctrl.vz = 0.0f;
        ctrl.death_timer_s -= dt;
        if (ctrl.death_timer_s <= 0.0f) {
            respawn_player(lx_m, ly_m, lz_m, ctrl, true);
        }
        return;
    }

    // Advance authoritative Windup -> ActiveArc -> Recovery combat clock driven by Omega.now (§12.2, AP5-B7)
    const std::int32_t dt_ms = std::clamp(static_cast<std::int32_t>(std::lround(dt * 1000.0f)), 1, 50);
    if (attached_world_ != nullptr) {
        ctrl.combat_clock_ms = attached_world_->Omega.now.ticks / kTicksPerMillisecond;
    } else {
        ctrl.combat_clock_ms += dt_ms;
    }
    const WorldTime combat_now{attached_world_ ? attached_world_->Omega.now.ticks
                                               : (ctrl.combat_clock_ms * kTicksPerMillisecond)};
    physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, combat_now, false);
    if (ctrl.hammer_combat_state.phase == physics::CombatPhase::Idle && ctrl.queued_melee_swing) {
        ctrl.queued_melee_swing = false;
        ctrl.hammer_swing_phase = 1.0f;
        ctrl.pending_melee_strike = true;
        ctrl.pending_strike_hit_delivered = false;
        ctrl.pending_strike_had_target = false;
        physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, combat_now, true);
    }
    if (ctrl.hammer_combat_state.phase == physics::CombatPhase::ActiveArc && ctrl.pending_melee_strike &&
        !ctrl.pending_strike_hit_delivered) {
        float sdx = ctrl.pending_strike_dx;
        float sdy = ctrl.pending_strike_dy;
        float sdz = ctrl.pending_strike_dz;
        if (look_pitch_rad != 0.0f || look_yaw_rad != 0.0f) {
            sdx = det_sin_f(look_yaw_rad) * det_cos_f(look_pitch_rad);
            sdy = det_sin_f(look_pitch_rad);
            sdz = -det_cos_f(look_yaw_rad) * det_cos_f(look_pitch_rad);
        }
        const auto hr = strike_survey_hammer(lx_m, ly_m, lz_m, sdx, sdy, sdz, false, ctrl, true);
        if (hr.hit_enemy || hr.hit_prop) {
            ctrl.pending_strike_hit_delivered = true;
            ctrl.pending_melee_strike = false;
            ctrl.pending_strike_had_target = false;
            ctrl.has_completed_melee_result = true;
            ctrl.completed_melee_hit_enemy = hr.hit_enemy;
            ctrl.completed_melee_defeated_enemy = hr.defeated_enemy;
            ctrl.completed_melee_report = hr.report;
        }
    } else if (ctrl.hammer_combat_state.phase == physics::CombatPhase::Idle ||
               ctrl.hammer_combat_state.phase == physics::CombatPhase::Recovery) {
        if (ctrl.pending_strike_had_target && !ctrl.pending_strike_hit_delivered) {
            ctrl.has_completed_melee_result = true;
            ctrl.completed_melee_hit_enemy = false;
            ctrl.completed_melee_defeated_enemy = false;
            ctrl.completed_melee_report = "[COMBAT] Survey Hammer swing missed.";
        }
        ctrl.pending_melee_strike = false;
        ctrl.pending_strike_hit_delivered = false;
        ctrl.pending_strike_had_target = false;
    }
    if (ctrl.hammer_swing_phase > 0.0f) {
        ctrl.hammer_swing_phase = std::max(0.0f, ctrl.hammer_swing_phase - dt * 2.6f);
    }
    if (ctrl.stagger_timer_s > 0.0f) {
        ctrl.stagger_timer_s = std::max(0.0f, ctrl.stagger_timer_s - dt);
    }

    // Critically-damped landing & wading camera compression spring
    const float k_spring = 110.0f, c_damp = 19.5f;
    const float spring_acc = -k_spring * ctrl.camera_dip_m - c_damp * ctrl.camera_dip_vel;
    ctrl.camera_dip_vel += spring_acc * dt;
    ctrl.camera_dip_m = std::clamp(ctrl.camera_dip_m + ctrl.camera_dip_vel * dt, -0.35f, 0.55f);
    ctrl.camera_roll_rad *= std::max(0.0f, 1.0f - dt * 6.5f);

    // Initialize authoritative millimetre CharacterBody ONCE after spawn/teleport/respawn;
    // never let floating-point eye drift re-seed or hijack authoritative integer physics (1.5, AP2-D24).
    const ChunkCoord3D cur_origin = origin_chunk();
    if (!auth_body_synced_) {
        sync_authoritative_body_from_local(lx_m, ly_m, lz_m, ctrl);
    }

    if (ctrl.free_fly) {
        physics::MoveInput fly_in{};
        fly_in.want_fly = true;
        fly_in.sprint = sprint;
        const float wlen = det_hypot_f(wish_x, wish_z);
        const float nwx = (wlen > 1.0f) ? (wish_x / wlen) : wish_x;
        const float nwz = (wlen > 1.0f) ? (wish_z / wlen) : wish_z;
        fly_in.wish_dir_x_q16 = static_cast<std::int32_t>(std::llround(std::clamp(nwx, -1.0f, 1.0f) * 65536.0f));
        fly_in.wish_dir_y_q16 = static_cast<std::int32_t>(std::llround(std::clamp(fly_y, -1.0f, 1.0f) * 65536.0f));
        fly_in.wish_dir_z_q16 = static_cast<std::int32_t>(std::llround(std::clamp(nwz, -1.0f, 1.0f) * 65536.0f));
        physics::EnvironmentProbe empty_env{};
        physics::PhysicsWorld::move_character(auth_char_body_, fly_in, empty_env, nullptr, dt_ms);
        const auto olp = mm_to_chunk_local_f(
            Vec3Mm{auth_char_body_.pos.x_mm, auth_char_body_.pos.y_mm, auth_char_body_.pos.z_mm}, cur_origin);
        lx_m = olp[0];
        ly_m = olp[1] + ctrl.eye_height_m;
        lz_m = olp[2];
        last_synced_auth_feet_mm_ =
            Vec3Mm{auth_char_body_.pos.x_mm, auth_char_body_.pos.y_mm, auth_char_body_.pos.z_mm};
        ctrl.vx = static_cast<float>(auth_char_body_.vel_mm_s.x) * 0.001f;
        ctrl.vy = static_cast<float>(auth_char_body_.vel_mm_s.y) * 0.001f;
        ctrl.vz = static_cast<float>(auth_char_body_.vel_mm_s.z) * 0.001f;
        ctrl.grounded = ctrl.climbing = ctrl.swimming = ctrl.diving = false;
        ctrl.footstep_db = 0;
        return;
    }

    // Evaluate water surface & chunk plan at player's exact authoritative chunk
    const std::int64_t g_y_cur_mm = auth_char_body_.pos.y_mm + 500LL;
    const std::int64_t cur_cy = floor_div(g_y_cur_mm, kChunkExtentMm);
    const ChunkCoord3D phys_chunk{cur_origin.x, cur_cy, cur_origin.z};
    const auto cp = ensure_plan(phys_chunk.x, phys_chunk.y, phys_chunk.z);
    const std::int64_t eff_wy_mm = effective_chunk_water_mm(*cp);
    const float local_wy =
        cp->has_water ? (static_cast<float>(eff_wy_mm - cur_origin.y * kChunkExtentMm) * 0.001f) : -10000.0f;

    const float fy_pre = static_cast<float>(auth_char_body_.pos.y_mm - cur_origin.y * kChunkExtentMm) * 0.001f;
    const float fx_pre = static_cast<float>(auth_char_body_.pos.x_mm - cur_origin.x * kChunkExtentMm) * 0.001f;
    const float fz_pre = static_cast<float>(auth_char_body_.pos.z_mm - cur_origin.z * kChunkExtentMm) * 0.001f;

    // Probe climbable aids: ladders, anchored guideline ropes, mine hoists, and rough rock wall slope (§12.1, AP5-A5)
    bool near_ladder = false;
    (void)eval_local_collision_sdf(fx_pre, fy_pre + 0.85f, fz_pre, nullptr, &near_ladder);
    bool near_rope = false;
    bool near_hoist = false;
    {
        const Vec3Mm p_mm{auth_char_body_.pos.x_mm, auth_char_body_.pos.y_mm + 850LL, auth_char_body_.pos.z_mm};
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& ga : guideline_anchors_) {
            const float dx = static_cast<float>(ga.pos_mm.x - p_mm.x) * 0.001f;
            const float dy = static_cast<float>(ga.pos_mm.y - p_mm.y) * 0.001f;
            const float dz = static_cast<float>(ga.pos_mm.z - p_mm.z) * 0.001f;
            if (dx * dx + dy * dy + dz * dz < 1.35f * 1.35f) {
                near_rope = true;
                break;
            }
        }
        for (const auto& e : population().inhabitants) {
            if (!e.active || e.kind != InteractiveKind::HoistLift) continue;
            const float dx = static_cast<float>(e.pos_mm.x - p_mm.x) * 0.001f;
            const float dy = static_cast<float>(e.pos_mm.y - p_mm.y) * 0.001f;
            const float dz = static_cast<float>(e.pos_mm.z - p_mm.z) * 0.001f;
            if (dx * dx + dy * dy + dz * dz < 1.75f * 1.75f) {
                near_hoist = true;
                break;
            }
        }
    }

    const float wish_len = det_hypot_f(wish_x, wish_z);
    const float ux_w = (wish_len > 1e-4f) ? (wish_x / wish_len) : det_sin_f(look_yaw_rad);
    const float uz_w = (wish_len > 1e-4f) ? (wish_z / wish_len) : -det_cos_f(look_yaw_rad);

    // Measure facing wall slope for rough-rock climbing (Mohs >= 3.0 && slope in [65..92] deg)
    std::int32_t wall_slope_deg = 0;
    const float d_ahead = eval_local_collision_sdf(fx_pre + ux_w * 0.60f, fy_pre + 1.0f, fz_pre + uz_w * 0.60f);
    if (d_ahead < 0.45f) {
        const auto wn = eval_local_collision_grad(fx_pre + ux_w * 0.60f, fy_pre + 1.0f, fz_pre + uz_w * 0.60f);
        const float horiz_n = det_hypot_f(wn[0], wn[2]);
        const float slope_rad = det_atan2_f(horiz_n, wn[1]);
        wall_slope_deg =
            std::clamp<std::int32_t>(static_cast<std::int32_t>(std::lround(slope_rad * (180.0f / kPiF))), 0, 180);
    }

    // Build authoritative EnvironmentProbe including millrace / river / FlashFloodGrid surge currents
    physics::EnvironmentProbe eprobe{};
    if (cp->has_water) {
        eprobe.water_y_mm = eff_wy_mm;
    }
    if (cp->archetype == ChunkArchetype::SubterraneanSettlement && std::fabs(fz_pre - cp->hub_lz) < 2.25f) {
        eprobe.water_current_mm_s.x = 1350;
    } else if (cp->has_water && (cp->portal_e || cp->portal_s)) {
        eprobe.water_current_mm_s.x = cp->portal_e ? 380 : 0;
        eprobe.water_current_mm_s.z = cp->portal_s ? 320 : 0;
    }
    if (cp->has_water) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (const auto tit = sluice_target_deltas_.find(phys_chunk); tit != sluice_target_deltas_.end()) {
            const auto wit = sluice_water_deltas_.find(phys_chunk);
            const float cur_d = (wit != sluice_water_deltas_.end()) ? wit->second : 0.0f;
            const float err = tit->second - cur_d;
            if (std::fabs(err) > 0.004f) {
                const std::int64_t dir_s = (err > 0.0f) ? 1LL : -1LL;
                eprobe.water_current_mm_s.x += dir_s * 850LL;
                eprobe.water_current_mm_s.z += dir_s * 650LL;
            }
        }
    }
    if (surge_drag_mN.x != 0 || surge_drag_mN.z != 0) {
        eprobe.water_current_mm_s.x += std::clamp<std::int64_t>((surge_drag_mN.x * dt_ms) / 78'000LL, -6000LL, 6000LL);
        eprobe.water_current_mm_s.z += std::clamp<std::int64_t>((surge_drag_mN.z * dt_ms) / 78'000LL, -6000LL, 6000LL);
    }
    eprobe.near_ladder = near_ladder;
    eprobe.near_rope = near_rope;
    eprobe.near_hoist = near_hoist;
    eprobe.near_ladder_or_rope = near_ladder || near_rope || near_hoist;
    eprobe.rock_mohs_q16 = generation::geology::rock_unit_by_id(cp->geo.rock_id).mohs_q16;
    eprobe.wall_slope_deg = wall_slope_deg;
    eprobe.over_sediment_floor = cp->has_water;
    eprobe.body_temp_mK = ctrl.body_temp_mK;
    eprobe.enable_silt_out = attached_world_ ? attached_world_->Omega.rules.gameplay.enable_silt_out : true;
    {
        std::uint16_t probe_mat = ctrl.footstep_mat_id;
        const std::int64_t d_fl = eval_collision_sdf_mm(
            Vec3Mm{auth_char_body_.pos.x_mm, auth_char_body_.pos.y_mm - 120LL, auth_char_body_.pos.z_mm}, &probe_mat,
            nullptr);
        const std::uint16_t eff_floor_mat = (d_fl <= 120LL) ? probe_mat : ctrl.footstep_mat_id;
        if (eff_floor_mat == 12u) {
            eprobe.surface_friction_mu_q16 = generation::geology::glacial_ice_constants().friction_mu_q16;
        }
    }

    // Sample air-bell / chamber O2 directly from authoritative Hcal (SpatialGasGrid at R4, else HydroChamberNode)
    // (AP4-D1, 2.1)
    std::int32_t ch_o2_permille = cp->gas_hazard ? 120 : 209;
    std::size_t active_ch_idx = SIZE_MAX;
    if (attached_world_ != nullptr) {
        for (std::size_t ci = 0; ci < attached_world_->Hcal.chambers.size(); ++ci) {
            if (attached_world_->Hcal.chambers[ci].chunk == phys_chunk) {
                active_ch_idx = ci;
                break;
            }
        }
        if (auto git = attached_world_->Hcal.gas_grids.find(phys_chunk);
            git != attached_world_->Hcal.gas_grids.end() && git->second.active) {
            const auto lr = simulation::sample_spatial_gas_lamp(git->second, fx_pre, 1u, fz_pre);
            ch_o2_permille = lr.o2_permille;
        } else if (active_ch_idx != SIZE_MAX) {
            const auto lr = simulation::evaluate_safety_lamp(attached_world_->Hcal.chambers[active_ch_idx], 1u);
            ch_o2_permille = lr.o2_permille;
        }
    }
    const bool head_in_air_bell = cp->has_water &&
                                  eval_local_sdf(fx_pre, fy_pre + ctrl.eye_height_m + 0.18f, fz_pre) > 0.22f &&
                                  (fy_pre + ctrl.eye_height_m >= local_wy - 0.05f);
    eprobe.in_sealed_air_bell = head_in_air_bell;
    eprobe.air_bell_o2_permille = ch_o2_permille;

    // Add active FlashFloodGrid shallow-water velocity ON TOP OF river/millrace + surge_drag_mN (never wiping
    // them, 2.4)
    if (attached_world_ != nullptr) {
        if (auto sit = attached_world_->Hcal.surge_grids.find(phys_chunk);
            sit != attached_world_->Hcal.surge_grids.end() && sit->second.active) {
            const auto& sg = sit->second;
            const std::int64_t lx_c_mm = auth_char_body_.pos.x_mm - phys_chunk.x * kChunkExtentMm;
            const std::int64_t lz_c_mm = auth_char_body_.pos.z_mm - phys_chunk.z * kChunkExtentMm;
            const int gx = std::clamp(static_cast<int>(floor_div(lx_c_mm, 1024LL)), 0, 31);
            const int gz = std::clamp(static_cast<int>(floor_div(lz_c_mm, 1024LL)), 0, 31);
            const std::size_t idx = static_cast<std::size_t>(gz) * 32u + static_cast<std::size_t>(gx);
            const std::int64_t cell_mL = sg.water_mL[idx];
            const std::int64_t h_um = simulation::surge_volume_mL_to_h_um(cell_mL);
            if (h_um > 1'000LL) {
                if (sg.hu_mm2_s[idx] != 0LL || sg.hv_mm2_s[idx] != 0LL) {
                    const WideInt128 wx = wide_mul_i64(sg.hu_mm2_s[idx], 1'000LL);
                    const WideInt128 wz = wide_mul_i64(sg.hv_mm2_s[idx], 1'000LL);
                    const WideInt128 h_den = wide_from_u64(static_cast<std::uint64_t>(h_um));
                    const bool nx = wide_is_neg(wx);
                    const bool nz = wide_is_neg(wz);
                    const std::int64_t vx = static_cast<std::int64_t>(wide_div_u(nx ? wide_neg(wx) : wx, h_den).lo);
                    const std::int64_t vz = static_cast<std::int64_t>(wide_div_u(nz ? wide_neg(wz) : wz, h_den).lo);
                    eprobe.water_current_mm_s.x += std::clamp<std::int64_t>(nx ? -vx : vx, -12'000LL, 12'000LL);
                    eprobe.water_current_mm_s.z += std::clamp<std::int64_t>(nz ? -vz : vz, -12'000LL, 12'000LL);
                } else {
                    const std::int64_t depth_mm = std::max<std::int64_t>(50LL, h_um / 1'000LL);
                    const std::int64_t net_fx =
                        static_cast<std::int64_t>(sg.flux_e_mL[idx]) - static_cast<std::int64_t>(sg.flux_w_mL[idx]);
                    const std::int64_t net_fz =
                        static_cast<std::int64_t>(sg.flux_s_mL[idx]) - static_cast<std::int64_t>(sg.flux_n_mL[idx]);
                    eprobe.water_current_mm_s.x +=
                        std::clamp<std::int64_t>((net_fx * 20LL) / depth_mm, -12'000LL, 12'000LL);
                    eprobe.water_current_mm_s.z +=
                        std::clamp<std::int64_t>((net_fz * 20LL) / depth_mm, -12'000LL, 12'000LL);
                }
            }
        }
    }
    eprobe.water_current_mm_s.x = std::clamp<std::int64_t>(eprobe.water_current_mm_s.x, -12'000LL, 12'000LL);
    eprobe.water_current_mm_s.z = std::clamp<std::int64_t>(eprobe.water_current_mm_s.z, -12'000LL, 12'000LL);

    // Build authoritative MoveInput (with stagger & wade scaling)
    const float stagger_mult = (ctrl.stagger_timer_s > 0.0f) ? 0.38f : 1.0f;
    const std::int64_t water_depth_pre_mm = cp->has_water ? (eff_wy_mm - auth_char_body_.pos.y_mm) : 0LL;
    const bool deep_water = (water_depth_pre_mm > 1150LL);
    const bool want_climb_now =
        (eprobe.near_ladder_or_rope && !deep_water && (wish_len > 0.1f || jump || std::fabs(fly_y) > 0.1f)) ||
        (!deep_water && jump && d_ahead < 0.45f && wall_slope_deg >= 65 && wall_slope_deg <= 92 &&
         eprobe.rock_mohs_q16 >= 196'608LL && auth_char_body_.stamina_ticks > 0);
    const bool want_dive_now =
        deep_water && (crouch || crawl || fly_y < -0.1f || (wish_len > 0.1f && look_pitch_rad < -0.35f) ||
                       (auth_char_body_.mode == physics::LocomotionMode::SubmergedDive && !jump && fly_y <= 0.05f &&
                        look_pitch_rad < 0.25f));

    float eff_wish_y = fly_y;
    if (want_climb_now && std::fabs(eff_wish_y) < 0.1f) {
        if (jump)
            eff_wish_y = 1.0f;
        else if (crouch || crawl)
            eff_wish_y = -1.0f;
        else if (wish_len > 0.1f)
            eff_wish_y = (look_pitch_rad < -0.25f) ? -1.0f : 1.0f;
    } else if (want_dive_now && std::fabs(eff_wish_y) < 0.1f) {
        if (crouch || crawl)
            eff_wish_y = -0.85f;
        else if (jump)
            eff_wish_y = 0.85f;
        else if (wish_len > 0.1f)
            eff_wish_y = det_sin_f(look_pitch_rad);
    }

    const float scale_w = (wish_len > 1.0f) ? (stagger_mult / wish_len) : stagger_mult;
    physics::MoveInput minp{};
    minp.wish_dir_x_q16 = static_cast<std::int32_t>(std::llround(std::clamp(wish_x * scale_w, -1.0f, 1.0f) * 65536.0f));
    minp.wish_dir_y_q16 = static_cast<std::int32_t>(std::llround(std::clamp(eff_wish_y, -1.0f, 1.0f) * 65536.0f));
    minp.wish_dir_z_q16 = static_cast<std::int32_t>(std::llround(std::clamp(wish_z * scale_w, -1.0f, 1.0f) * 65536.0f));
    minp.sprint = sprint;
    minp.want_crouch = crouch;
    minp.want_crawl = crawl;
    minp.want_climb = want_climb_now;
    minp.want_dive = want_dive_now;
    minp.want_fly = false;
    minp.jump_or_kick = jump;

    const bool was_in_water = ctrl.in_water;
    const std::int64_t pre_vy_mm_s = auth_char_body_.vel_mm_s.y;

    // Step authoritative millimetre 6-mode character controller with exact integer-mm + binary64 collision SDF (§1.2,
    // §12.1, 1.6)
    std::uint16_t last_floor_mat = ctrl.footstep_mat_id;
    CollisionSurroundings around;
    around.may_use_prepared = true;
    auto auth_sdf = [&](Vec3Mm p_mm) -> std::int64_t {
        std::uint16_t m = 0u;
        const std::int64_t d_mm = eval_collision_sdf_mm(p_mm, around, &m, nullptr, {});
        if (d_mm <= 0LL) last_floor_mat = m;
        return d_mm;
    };
    physics::PhysicsWorld::move_character(auth_char_body_, minp, eprobe, auth_sdf, dt_ms);

    // Keep the body clear of diagonal props and columns, in pure integer mm (2.20)
    physics::PhysicsWorld::push_sideways_out_of_rock(auth_char_body_, auth_sdf);

    last_synced_auth_feet_mm_ = Vec3Mm{auth_char_body_.pos.x_mm, auth_char_body_.pos.y_mm, auth_char_body_.pos.z_mm};

    const float fx = static_cast<float>(auth_char_body_.pos.x_mm - cur_origin.x * kChunkExtentMm) * 0.001f;
    const float fy = static_cast<float>(auth_char_body_.pos.y_mm - cur_origin.y * kChunkExtentMm) * 0.001f;
    const float fz = static_cast<float>(auth_char_body_.pos.z_mm - cur_origin.z * kChunkExtentMm) * 0.001f;

    ctrl.vx = static_cast<float>(auth_char_body_.vel_mm_s.x) * 0.001f;
    ctrl.vy = static_cast<float>(auth_char_body_.vel_mm_s.y) * 0.001f;
    ctrl.vz = static_cast<float>(auth_char_body_.vel_mm_s.z) * 0.001f;
    ctrl.grounded = auth_char_body_.grounded;
    ctrl.crouching = (auth_char_body_.mode == physics::LocomotionMode::Crouch);
    ctrl.crawling = (auth_char_body_.mode == physics::LocomotionMode::Crawl);
    ctrl.climbing = (auth_char_body_.mode == physics::LocomotionMode::Climb);
    ctrl.swimming = (auth_char_body_.mode == physics::LocomotionMode::Swim ||
                     auth_char_body_.mode == physics::LocomotionMode::SubmergedDive);
    ctrl.diving = (auth_char_body_.mode == physics::LocomotionMode::SubmergedDive);
    ctrl.footstep_db = auth_char_body_.footstep_db;
    ctrl.stamina = static_cast<float>(auth_char_body_.stamina_ticks) / 12000.0f;
    ctrl.breath_o2_s = static_cast<float>(auth_char_body_.pulmonary_o2_ticks) / 120000.0f;

    // Smooth camera eye height toward authoritative eye_offset_mm
    const float target_eye = static_cast<float>(auth_char_body_.eye_offset_mm) * 0.001f;
    ctrl.eye_height_m += (target_eye - ctrl.eye_height_m) * std::min(1.0f, dt * 14.0f);

    // Submergence, waterfall column & hydrodynamic water-entry plunge telemetry
    const float water_depth_at_feet = cp->has_water ? (local_wy - fy) : -10.0f;
    ctrl.submergence = std::clamp(water_depth_at_feet / 1.65f, 0.0f, 1.0f);
    bool in_waterfall_col = false;
    if (cp->has_water && cp->portal_down && fy < local_wy) {
        if (det_hypot_f(fx - cp->down_shaft_lx, fz - cp->down_shaft_lz) < cp->down_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    } else if (cp->portal_up) {
        const auto cp_above = ensure_plan(cur_origin.x, cur_cy + 1, cur_origin.z);
        if (cp_above->has_water && cp_above->portal_down &&
            det_hypot_f(fx - cp->up_shaft_lx, fz - cp->up_shaft_lz) < cp->up_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    }
    if (in_waterfall_col) {
        ctrl.submergence = std::max(ctrl.submergence, 0.35f);
    }
    ctrl.in_water = (ctrl.submergence > 0.08f);

    const float pre_vy_mps = static_cast<float>(pre_vy_mm_s) * 0.001f;
    if (ctrl.in_water && !was_in_water && pre_vy_mps < -2.2f) {
        ctrl.entered_water_this_frame = true;
        ctrl.water_entry_speed_mps = -pre_vy_mps;
        ctrl.camera_dip_vel += std::min(4.2f, -pre_vy_mps * 0.22f);
        ctrl.camera_roll_rad = 0.06f;
    } else if (!ctrl.in_water && was_in_water) {
        ctrl.exited_water_this_frame = true;
    }

    // Drowning hypoxia when pulmonary O2 reaches 0 during SubmergedDive
    if (ctrl.diving && auth_char_body_.pulmonary_o2_ticks <= 0) {
        apply_player_damage(ctrl, 18.0f * dt, "Submerged siphon drowning");
    }

    // Couple silt-out plume into authoritative Hcal chamber & M surface channel via RecordedCommand (AP5-A1, 2.20)
    std::int32_t eff_silt_q16 = auth_char_body_.silt_turbidity_q16;
    if (attached_world_ != nullptr && eprobe.enable_silt_out) {
        if (auth_char_body_.silt_plume_triggered) {
            const ChunkCoord3D ch_chunk = (active_ch_idx < attached_world_->Hcal.chambers.size())
                                              ? attached_world_->Hcal.chambers[active_ch_idx].chunk
                                              : phys_chunk;
            simulation::RecordedCommand scmd{};
            scmd.command_type = "silt_disturb";
            scmd.chunk = ch_chunk;
            scmd.arg0 = (active_ch_idx < attached_world_->Hcal.chambers.size()) ? 121'242LL : 0LL;
            scmd.arg1 = (ch_chunk == phys_chunk) ? 2048LL : 0LL;
            dispatch_world_command(*attached_world_, std::move(scmd));
            if (ch_chunk != phys_chunk) {
                simulation::RecordedCommand mcmd{};
                mcmd.command_type = "silt_disturb";
                mcmd.chunk = phys_chunk;
                mcmd.arg0 = 0LL;
                mcmd.arg1 = 2048LL;
                dispatch_world_command(*attached_world_, std::move(mcmd));
            }
        }
        if (active_ch_idx < attached_world_->Hcal.chambers.size()) {
            eff_silt_q16 = std::max(eff_silt_q16, attached_world_->Hcal.chambers[active_ch_idx].silt_turbidity_q16);
        }
    } else if (!eprobe.enable_silt_out) {
        eff_silt_q16 = 0;
        auth_char_body_.silt_turbidity_q16 = 0;
    }
    ctrl.dynamic_silt_turbidity = std::clamp(static_cast<float>(eff_silt_q16) / 121242.0f, 0.0f, 1.0f);

    // Fall impact telemetry & trauma from authoritative move_character landing velocity
    if (auth_char_body_.impact_speed_mm_s > 3200LL) {
        const float impact_v = static_cast<float>(auth_char_body_.impact_speed_mm_s) * 0.001f;
        ctrl.landed_this_frame = true;
        ctrl.impact_speed_mps = impact_v;
        ctrl.impact_mat_id = last_floor_mat;
        ctrl.impact_energy_joules = 0.5f * 78.0f * impact_v * impact_v;
        ctrl.camera_dip_vel += std::min(5.8f, impact_v * 0.34f);
        if (impact_v > 8.5f) {
            ctrl.stagger_timer_s = std::clamp((impact_v - 8.0f) * 0.08f, 0.20f, 0.85f);
            ctrl.camera_roll_rad = (impact_v > 13.0f) ? 0.12f : 0.06f;
        }
        if (impact_v > 10.5f && !ctrl.swimming) {
            const float dmg = (impact_v - 10.5f) * (impact_v - 10.5f) * 0.48f;
            apply_player_damage(ctrl, dmg, "Lethal fall onto subterranean rock");
        }
    }
    if (ctrl.grounded) {
        ctrl.footstep_mat_id = last_floor_mat;
    }

    // Realistic Davy Safety Lamp fungal-lipid oil consumption & Subterranean Thermoregulation (§12.1, AP5-B14)
    if (ctrl.lantern_lit && !ctrl.free_fly && !ctrl.is_dead) {
        ctrl.lamp_oil = std::max(0.0f, ctrl.lamp_oil - 0.22f * dt);
        if (ctrl.lamp_oil <= 0.0f) ctrl.lantern_lit = false;
    }

    const bool hydrothermal =
        (cp->archetype == ChunkArchetype::AbyssalVentChamber || cp->archetype == ChunkArchetype::LavaTubeGallery);
    const float air_temp_c =
        hydrothermal ? 28.5f : ((cp->archetype == ChunkArchetype::SubterraneanSettlement) ? 16.5f : 12.8f);
    const float water_temp_c = hydrothermal ? 26.0f : 9.2f;
    float radiant_kw = ctrl.lantern_lit ? 0.28f : 0.0f;
    const float ly_in_cp =
        (fy + ctrl.eye_height_m) + static_cast<float>((cur_origin.y - cur_cy) * kChunkExtentMm) * 0.001f;
    for (const auto& lp : cp->lights) {
        if (lp.r > lp.b * 1.25f) {
            const float d2 =
                (fx - lp.lx) * (fx - lp.lx) + (ly_in_cp - lp.ly) * (ly_in_cp - lp.ly) + (fz - lp.lz) * (fz - lp.lz);
            if (d2 < 36.0f) {
                radiant_kw += (lp.intensity * 1.35f) / (1.0f + 0.35f * d2);
            }
        }
    }
    if (ctrl.in_water) {
        ctrl.wetness = std::max(ctrl.wetness, std::min(100.0f, ctrl.submergence * 115.0f));
    } else {
        const float dry_rate = 1.6f + radiant_kw * 6.5f;
        ctrl.wetness = std::max(0.0f, ctrl.wetness - dry_rate * dt);
    }
    // Integrate authoritative core body temperature in integer mK + uK remainder (§1.2, §12.1)
    constexpr std::int64_t kZeroCelsiusMK = 273'150LL;
    const std::int64_t air_temp_mK =
        static_cast<std::int64_t>(std::llround(static_cast<double>(air_temp_c) * 1000.0)) + kZeroCelsiusMK;
    const std::int64_t water_temp_mK =
        static_cast<std::int64_t>(std::llround(static_cast<double>(water_temp_c) * 1000.0)) + kZeroCelsiusMK;
    const std::int64_t wind_mm_s =
        static_cast<std::int64_t>(std::llround(static_cast<double>(det_hypot_f(cp->wind_vx, cp->wind_vz)) * 1000.0));
    const std::int64_t rad_mkw = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::llround(static_cast<double>(radiant_kw) * 1000.0)), 0LL, 20'000LL);
    const std::int64_t subm_pm = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::llround(static_cast<double>(ctrl.submergence) * 1000.0)), 0LL, 1000LL);
    const std::int64_t wet_pm = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::llround(static_cast<double>(ctrl.wetness) * 10.0)), 0LL, 1000LL);
    const std::int64_t cur_body_uK =
        static_cast<std::int64_t>(ctrl.body_temp_mK) * 1000LL + static_cast<std::int64_t>(ctrl.body_temp_rem_uK);
    const std::int64_t metabolic_uK_s =
        (sprint && wish_len > 0.1f) ? 45'000LL : (wish_len > 0.1f ? 22'000LL : 12'000LL);
    const std::int64_t water_chill_uK_s =
        ctrl.in_water ? ((std::max<std::int64_t>(0LL, 297'150LL - water_temp_mK) * subm_pm * 48LL) / 10'000LL) : 0LL;
    const std::int64_t evap_chill_uK_s = (!ctrl.in_water)
                                             ? ((((wet_pm * (8'000LL + wind_mm_s * 6LL)) / 1000LL) *
                                                 std::max<std::int64_t>(0LL, 293'150LL - air_temp_mK) * 8LL) /
                                                100'000'000LL)
                                             : 0LL;
    const std::int64_t warm_recov_uK_s =
        ((310'150'000LL - cur_body_uK) * (45LL + (rad_mkw * 120LL) / 1000LL)) / 1000LL + rad_mkw * 18LL +
        metabolic_uK_s;
    const std::int64_t d_temp_uK = ((warm_recov_uK_s - water_chill_uK_s - evap_chill_uK_s) * dt_ms) / 1000LL;
    const std::int64_t next_body_uK = std::clamp<std::int64_t>(cur_body_uK + d_temp_uK, 304'650'000LL, 310'550'000LL);
    ctrl.body_temp_mK = static_cast<std::int32_t>(floor_div(next_body_uK, 1000LL));
    ctrl.body_temp_rem_uK = static_cast<std::int32_t>(floor_mod(next_body_uK, 1000LL));
    ctrl.body_temp_c = static_cast<float>(ctrl.body_temp_mK - 273'150) * 0.001f;
    // Exact 35.0 C (308,150 mK) hypothermia shivering & stamina penalty onset (§12.1, AP5-B14)
    if (ctrl.body_temp_mK < 308'150) {
        const float shiver = det_sin_f(static_cast<float>(ctrl.combat_clock_ms) * 0.035f) * 0.014f *
                             std::clamp((35.0f - ctrl.body_temp_c) * 0.5f, 0.2f, 1.0f);
        ctrl.camera_roll_rad += shiver;
    }
    if (ctrl.body_temp_mK < 306'150 && !ctrl.free_fly) {
        apply_player_damage(ctrl, (33.0f - ctrl.body_temp_c) * 2.2f * dt, "Subterranean cold-water hypothermia");
    }

    // Natural stride cadence & head-bobbing for material-specific footsteps
    const float horiz_spd = det_hypot_f(ctrl.vx, ctrl.vz);
    if ((ctrl.grounded || ctrl.climbing) && horiz_spd + std::fabs(ctrl.vy) > 0.35f) {
        const float step_dist = (ctrl.climbing ? std::fabs(ctrl.vy) : horiz_spd) * dt;
        ctrl.stride_accum_m += step_dist;
        ctrl.walk_bob_phase += step_dist * 3.2f;
        const float stride_len = ctrl.climbing ? 0.95f : (sprint ? 2.15f : (ctrl.crouching ? 1.35f : 1.75f));
        if (ctrl.stride_accum_m >= stride_len) {
            ctrl.stride_accum_m -= stride_len;
            ctrl.footstep_this_frame = true;
            ctrl.footstep_wading = ctrl.in_water && !ctrl.climbing;
            if (ctrl.climbing) ctrl.footstep_mat_id = 2u;
            for (const auto& mw : cp->mycelial_webs) {
                if (det_hypot_f(fx - mw[0], fz - mw[2]) < 1.35f) {
                    ctrl.stepped_mycelium_this_frame = true;
                    ctrl.footstep_mat_id = 6u;
                    break;
                }
            }
        }
    }

    // Slow natural health regeneration when safe, out of combat & breathing clean air
    if (!ctrl.is_dead && ctrl.health_hp < ctrl.max_health_hp && ctrl.regen_delay_s <= 0.0f &&
        ctrl.stagger_timer_s <= 0.0f && !ctrl.diving) {
        ctrl.health_hp = std::min(ctrl.max_health_hp, ctrl.health_hp + dt * 1.25f);
    }

    // 2nd-order damped physical pendulum inertia for handheld Davy Safety Lamp bail.
    {
        const float target_sx = std::clamp(
            -ctrl.view_sway_x * 0.55f + det_sin_f(ctrl.walk_bob_phase) * (horiz_spd * 0.0035f), -0.055f, 0.055f);
        const float target_sy =
            std::clamp(-ctrl.camera_dip_m * 0.28f + std::fabs(det_cos_f(ctrl.walk_bob_phase)) * (horiz_spd * 0.0028f) +
                           (ctrl.in_water ? 0.018f * ctrl.submergence : 0.0f),
                       -0.055f, 0.055f);
        ctrl.lantern_sway_vx += ((target_sx - ctrl.lantern_sway_x) * 68.0f - ctrl.lantern_sway_vx * 11.5f) * dt;
        ctrl.lantern_sway_vy += ((target_sy - ctrl.lantern_sway_y) * 68.0f - ctrl.lantern_sway_vy * 11.5f) * dt;
        ctrl.lantern_sway_x = std::clamp(ctrl.lantern_sway_x + ctrl.lantern_sway_vx * dt, -0.065f, 0.065f);
        ctrl.lantern_sway_y = std::clamp(ctrl.lantern_sway_y + ctrl.lantern_sway_vy * dt, -0.065f, 0.065f);
    }

    lx_m = fx;
    ly_m = fy + ctrl.eye_height_m;
    lz_m = fz;

    // Continuously record player's traversed & visually-observed walkable space for Epistemic Breadcrumb Navigation.
    explore_sight_timer_s_ -= dt;
    const bool do_sight = (explore_sight_timer_s_ <= 0.0f);
    if (do_sight) explore_sight_timer_s_ = 0.32f;
    if (ctrl.grounded || ctrl.climbing || ctrl.swimming || do_sight) {
        record_player_exploration(lx_m, ly_m, lz_m, ctrl, look_yaw_rad, do_sight);
    } else if (!ctrl.free_fly && !ctrl.is_dead) {
        // The world knows at once that the player fell or jumped into a room. When they look around next is in no save.
        visit_room_at(chunk_local_f_to_mm(origin_chunk_, lx_m, fy + 0.30f, lz_m));
    }
    if (is_breadcrumb_beacon_active()) {
        beacon_refresh_timer_s_ -= dt;
        if (beacon_refresh_timer_s_ <= 0.0f) {
            beacon_refresh_timer_s_ = 0.25f;
            const Vec3Mm p_mm{
                origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))};
            (void)recompute_beacon_path(p_mm);
        }
    }
}

// =============================================================================
// Epistemic Explored-Space Graph + Checkpoint Breadcrumb & Return Path Beacon
// =============================================================================
std::uint32_t InfiniteWorldStreamer::insert_explored_node(Vec3Mm pos_mm, bool climb_or_swim) {
    // 1. Reuse existing nearby explored node within 1.25 m to keep graph compact & clean
    for (std::size_t i = 0; i < explored_nodes_.size(); ++i) {
        const double dx = static_cast<double>(explored_nodes_[i].pos_mm.x - pos_mm.x);
        const double dy = static_cast<double>(explored_nodes_[i].pos_mm.y - pos_mm.y);
        const double dz = static_cast<double>(explored_nodes_[i].pos_mm.z - pos_mm.z);
        if (dx * dx + dy * dy + dz * dz < 1250.0 * 1250.0) {
            if (climb_or_swim) explored_nodes_[i].climb_or_swim = true;
            return static_cast<std::uint32_t>(i);
        }
    }

    if (explored_nodes_.size() >= 4096u) {
        return static_cast<std::uint32_t>(explored_nodes_.size() - 1u);
    }

    const auto new_idx = static_cast<std::uint32_t>(explored_nodes_.size());
    ExploredNavNode node{};
    node.pos_mm = pos_mm;
    node.climb_or_swim = climb_or_swim;
    explored_nodes_.push_back(node);

    // 2. Connect to existing explored nodes within 4.35 m ONLY when 3D line-of-sight is unobstructed by rock
    //    AND midpoint has realistic floor/climb/swim support (never bridges mid-air across open drop shafts)
    for (std::uint32_t j = 0; j < new_idx; ++j) {
        const Vec3Mm b = explored_nodes_[j].pos_mm;
        const double dx = static_cast<double>(b.x - pos_mm.x);
        const double dy = static_cast<double>(b.y - pos_mm.y);
        const double dz = static_cast<double>(b.z - pos_mm.z);
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > 4350.0 * 4350.0) continue;

        bool clear_los = true;
        for (int s = 1; s <= 4; ++s) {
            const double t = static_cast<double>(s) * 0.2;
            const Vec3Mm sample_mm{pos_mm.x + static_cast<std::int64_t>(std::llround(dx * t)),
                                   pos_mm.y + static_cast<std::int64_t>(std::llround(dy * t)) + 220LL,
                                   pos_mm.z + static_cast<std::int64_t>(std::llround(dz * t))};
            if (eval_world_sdf_global_mm(sample_mm) <= 140.0f * 0.001f) {
                clear_los = false;
                break;
            }
        }
        if (!clear_los) continue;

        if (!climb_or_swim && !explored_nodes_[j].climb_or_swim) {
            const Vec3Mm mid_mm{(pos_mm.x + b.x) / 2, (pos_mm.y + b.y) / 2, (pos_mm.z + b.z) / 2};
            bool has_floor = false;
            for (std::int64_t drop_mm = 250; drop_mm <= 1650; drop_mm += 350) {
                if (eval_world_sdf_global_mm(Vec3Mm{mid_mm.x, mid_mm.y - drop_mm, mid_mm.z}) <= 0.05f) {
                    has_floor = true;
                    break;
                }
            }
            if (!has_floor) continue;
        }

        explored_nodes_[new_idx].neighbors.push_back(j);
        explored_nodes_[j].neighbors.push_back(new_idx);
    }
    return new_idx;
}

void InfiniteWorldStreamer::visit_room_at(Vec3Mm place_mm) {
    if (attached_world_ == nullptr) return;
    const ChunkCoord3D room{floor_div(place_mm.x, kChunkExtentMm), floor_div(place_mm.y, kChunkExtentMm),
                            floor_div(place_mm.z, kChunkExtentMm)};
    // Check ONLY the player's own AgentKnowledge (never NPC agents' knowledge; N2)
    ObjectId player_id{1ull, 1ull};
    for (const auto& ent : attached_world_->E.entities) {
        if (ent.kind == world::EntityKind::Player) {
            player_id = ent.id;
            break;
        }
    }
    if (const auto known = attached_world_->Kappa.agent_knowledge.find(player_id);
        known != attached_world_->Kappa.agent_knowledge.end() &&
        std::ranges::contains(known->second.visited_chunks, room))
        return;
    dispatch_world_command(*attached_world_, simulation::RecordedCommand{
                                                 {}, "explore_chunk", place_mm.x, place_mm.y, place_mm.z, 0, room, {}});
}

void InfiniteWorldStreamer::record_player_exploration(float lx_m, float ly_m, float lz_m,
                                                      const FpsControllerState& ctrl, float cam_yaw,
                                                      bool include_sight_fan) {
    if (ctrl.free_fly || ctrl.is_dead) return;
    const float fy = ly_m - ctrl.eye_height_m;
    const Vec3Mm cur_mm{origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                        origin_chunk_.y * kChunkExtentMm +
                            static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))};
    (void)insert_explored_node(cur_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);
    visit_room_at(cur_mm);

    if (!include_sight_fan) return;

    // Cast short epistemic sight-fan rays across walkable floor actually visible to the player.
    const float max_sight_m = ctrl.lantern_lit ? 5.6f : 2.2f;
    static constexpr std::array<float, 5> kFanAngles = {-0.75f, -0.36f, 0.0f, 0.36f, 0.75f};
    for (float da : kFanAngles) {
        const float a = cam_yaw + da;
        const float rx = det_sin_f(a), rz = -det_cos_f(a);
        for (float dist : {2.5f, max_sight_m}) {
            if (dist > max_sight_m + 0.01f) continue;
            // Verify clear visual line-of-sight from player's eyes.
            if (eval_local_sdf(lx_m + rx * (dist * 0.5f), ly_m - 0.25f, lz_m + rz * (dist * 0.5f)) <= 0.18f) break;
            if (eval_local_sdf(lx_m + rx * dist, ly_m - 0.25f, lz_m + rz * dist) <= 0.22f) break;

            // Find observed walkable floor directly beneath the visible point
            const float tx = lx_m + rx * dist;
            const float tz = lz_m + rz * dist;
            for (int step = 0; step <= 11; ++step) {
                const float y_probe = (fy + 1.1f) - static_cast<float>(step) * 0.25f;
                if (y_probe < fy - 1.6f) break;
                if (eval_local_sdf(tx, y_probe, tz) <= 0.0f && eval_local_sdf(tx, y_probe + 0.55f, tz) > 0.28f) {
                    const Vec3Mm obs_mm{
                        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tx * 1000.0)),
                        origin_chunk_.y * kChunkExtentMm +
                            static_cast<std::int64_t>(std::llround((y_probe + 0.34f) * 1000.0)),
                        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tz * 1000.0))};
                    (void)insert_explored_node(obs_mm, false);
                    break;
                }
            }
        }
    }
}

BeaconStatus InfiniteWorldStreamer::recompute_beacon_path(Vec3Mm player_mm) {
    BeaconStatus st{};
    Vec3Mm goal_mm{};
    bool has_bc = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        st.active = beacon_active_;
        has_bc = has_breadcrumb_;
        goal_mm = breadcrumb_mm_;
    }
    if (!st.active || !has_bc || explored_nodes_.empty()) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = !has_bc ? "[BEACON] No Checkpoint Breadcrumb placed yet! Press K to leave a Breadcrumb first."
                             : "[BEACON] Return Path Beacon deactivated.";
        return st;
    }

    // Coarse route over the explored chunks (§12.3).
    const ChunkCoord3D start_chunk{floor_div(player_mm.x, kChunkExtentMm), floor_div(player_mm.y, kChunkExtentMm),
                                   floor_div(player_mm.z, kChunkExtentMm)};
    const ChunkCoord3D goal_chunk{floor_div(goal_mm.x, kChunkExtentMm), floor_div(goal_mm.y, kChunkExtentMm),
                                  floor_div(goal_mm.z, kChunkExtentMm)};
    std::set<ChunkCoord3D> macro_corridor_set;
    macro_corridor_set.insert(start_chunk);
    macro_corridor_set.insert(goal_chunk);
    if (start_chunk != goal_chunk) {
        std::set<ChunkCoord3D> explored_chunks;
        explored_chunks.insert(start_chunk);
        explored_chunks.insert(goal_chunk);
        for (const auto& nd : explored_nodes_) {
            explored_chunks.insert(ChunkCoord3D{floor_div(nd.pos_mm.x, kChunkExtentMm),
                                                floor_div(nd.pos_mm.y, kChunkExtentMm),
                                                floor_div(nd.pos_mm.z, kChunkExtentMm)});
        }
        // First a way that is open now, without closed gates and cave-ins. If there is none, any explored way: the fine
        // search below then follows what the player has walked.
        navigation::HierNavQuery q{};
        q.start = start_chunk;
        q.goal = goal_chunk;
        q.capability_mask = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                            static_cast<std::uint16_t>(world::TraversalCapability::Climb) |
                            static_cast<std::uint16_t>(world::TraversalCapability::Swim);
        q.allowed = [&](ChunkCoord3D cc) { return explored_chunks.count(cc) != 0u; };
        q.unknown_portal = [&](ChunkCoord3D from, int axis, int dir) { return planned_portal_mask(from, axis, dir); };
        if (attached_world_ != nullptr) refresh_route_graph(*attached_world_);
        auto macro = route_graph_.find_path(q);
        auto explored_portal_fn = [&](ChunkCoord3D from, int axis, int dir) -> std::uint16_t {
            ChunkCoord3D to = from;
            if (axis == 0)
                to.x += dir;
            else if (axis == 1)
                to.y += dir;
            else
                to.z += dir;
            if (!explored_chunks.count(from) || !explored_chunks.count(to)) return 0u;
            const auto p = ensure_plan(from.x, from.y, from.z);
            bool open = false;
            if (axis == 0)
                open = (dir > 0) ? p->portal_e : p->portal_w;
            else if (axis == 1)
                open = (dir > 0) ? p->portal_up : p->portal_down;
            else
                open = (dir > 0) ? p->portal_s : p->portal_n;
            if (!open) return std::uint16_t{0u};
            std::uint16_t mask = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
            if (axis == 1) mask |= static_cast<std::uint16_t>(world::TraversalCapability::Climb);
            if (p->has_water) mask |= static_cast<std::uint16_t>(world::TraversalCapability::Swim);
            return mask;
        };
        if (!macro.found) {
            macro = navigation::NavigationRuntime::find_macro_path_3d(start_chunk, goal_chunk, q.capability_mask,
                                                                      explored_portal_fn, 16);
        }
        if (!macro.found) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            beacon_path_mm_.clear();
            beacon_path_length_m_ = 0.0f;
            st.message = "[BEACON] No explored chunk corridor connects your position to the Checkpoint Breadcrumb!";
            return st;
        }
        // Tier 1 macro portal-graph path guides fine explored-graph search (AP5-D4)
        for (const auto& mc : macro.chunks)
            macro_corridor_set.insert(mc);
    }

    // Find nearest explored nodes to player & breadcrumb
    auto find_nearest_explored = [&](Vec3Mm target_mm, double max_dist_mm) -> int {
        int best = -1;
        double best_d2 = max_dist_mm * max_dist_mm;
        for (std::size_t i = 0; i < explored_nodes_.size(); ++i) {
            const double dx = static_cast<double>(explored_nodes_[i].pos_mm.x - target_mm.x);
            const double dy = static_cast<double>(explored_nodes_[i].pos_mm.y - target_mm.y);
            const double dz = static_cast<double>(explored_nodes_[i].pos_mm.z - target_mm.z);
            const double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = static_cast<int>(i);
            }
        }
        return best;
    };

    const int s_idx = find_nearest_explored(player_mm, 5200.0);
    const int g_idx = find_nearest_explored(goal_mm, 4000.0);
    if (s_idx < 0 || g_idx < 0) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = "[BEACON] No explored/observed route connects this area to your Breadcrumb yet!";
        return st;
    }

    // Dijkstra / A* strictly over the player's ExploredNavGraph with realistic directed return-traversability.
    const std::size_t n_nodes = explored_nodes_.size();
    std::vector<double> best_g(n_nodes, 1e18);
    std::vector<int> parent(n_nodes, -1);

    struct QNode {
        double f{};
        double g{};
        int u{};
        bool operator>(const QNode& o) const noexcept { return f > o.f; }
    };
    auto dist_mm = [](Vec3Mm a, Vec3Mm b) noexcept -> double {
        const double dx = static_cast<double>(a.x - b.x);
        const double dy = static_cast<double>(a.y - b.y);
        const double dz = static_cast<double>(a.z - b.z);
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };

    std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;
    best_g[static_cast<std::size_t>(s_idx)] = 0.0;
    pq.push(QNode{dist_mm(explored_nodes_[static_cast<std::size_t>(s_idx)].pos_mm, goal_mm), 0.0, s_idx});

    bool reached = false;
    while (!pq.empty()) {
        const QNode cur = pq.top();
        pq.pop();
        if (cur.u == g_idx) {
            reached = true;
            break;
        }
        if (cur.g > best_g[static_cast<std::size_t>(cur.u)] + 1.0) continue;

        const auto& u_node = explored_nodes_[static_cast<std::size_t>(cur.u)];
        for (std::uint32_t v_u32 : u_node.neighbors) {
            const auto& v_node = explored_nodes_[v_u32];
            const ChunkCoord3D v_chunk{floor_div(v_node.pos_mm.x, kChunkExtentMm),
                                       floor_div(v_node.pos_mm.y, kChunkExtentMm),
                                       floor_div(v_node.pos_mm.z, kChunkExtentMm)};
            const double corridor_mult = (macro_corridor_set.count(v_chunk) == 0u) ? 2.5 : 1.0;
            const double dx_m = static_cast<double>(v_node.pos_mm.x - u_node.pos_mm.x) * 0.001;
            const double dy_m = static_cast<double>(v_node.pos_mm.y - u_node.pos_mm.y) * 0.001;
            const double dz_m = static_cast<double>(v_node.pos_mm.z - u_node.pos_mm.z) * 0.001;
            const double dh_m = det_hypot_d(dx_m, dz_m);

            // Realistic retracing constraint: cannot walk straight up >1.35m of empty air without ladder/water.
            const bool can_traverse = (u_node.climb_or_swim || v_node.climb_or_swim) ||
                                      (dy_m <= 1.35 && dy_m >= -4.20 && (dy_m <= 0.52 || dy_m <= dh_m * 1.15));
            if (!can_traverse) continue;

            const double step_mm = std::sqrt(dx_m * dx_m + dy_m * dy_m + dz_m * dz_m) * 1000.0 *
                                   ((dy_m > 0.35) ? 1.18 : 1.0) * corridor_mult;
            const double ng = cur.g + step_mm;
            if (ng < best_g[v_u32]) {
                best_g[v_u32] = ng;
                parent[v_u32] = cur.u;
                pq.push(QNode{ng + dist_mm(v_node.pos_mm, goal_mm), ng, static_cast<int>(v_u32)});
            }
        }
    }

    if (!reached) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        st.message = "[BEACON] No realistic explored path back to Breadcrumb from here (unexplored gap or sheer drop)!";
        return st;
    }

    std::vector<Vec3Mm> raw_chain;
    for (int cur = g_idx; cur != -1; cur = parent[static_cast<std::size_t>(cur)]) {
        raw_chain.push_back(explored_nodes_[static_cast<std::size_t>(cur)].pos_mm);
        if (cur == s_idx) break;
    }
    std::reverse(raw_chain.begin(), raw_chain.end());
    if (dist_mm(player_mm, raw_chain.front()) > 350.0) {
        raw_chain.insert(raw_chain.begin(), player_mm);
    }
    if (dist_mm(raw_chain.back(), goal_mm) > 250.0) {
        raw_chain.push_back(goal_mm);
    }

    // String-pull short coplanar explored segments for smooth organic floor-hugging curves (never cutting walls)
    std::vector<Vec3Mm> smooth_pts;
    smooth_pts.push_back(raw_chain.front());
    std::size_t anchor = 0;
    while (anchor + 1 < raw_chain.size()) {
        std::size_t best_next = anchor + 1;
        for (std::size_t probe = anchor + 2; probe < raw_chain.size() && probe <= anchor + 5; ++probe) {
            const Vec3Mm a = raw_chain[anchor];
            const Vec3Mm b = raw_chain[probe];
            if (dist_mm(a, b) > 5200.0 || std::llabs(b.y - a.y) > 550LL) break;
            bool ok = true;
            for (int k = 1; k <= 4; ++k) {
                const double t = static_cast<double>(k) * 0.2;
                const Vec3Mm m{a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                               a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                               a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))};
                if (eval_world_sdf_global_mm(Vec3Mm{m.x, m.y + 200LL, m.z}) <= 0.18f ||
                    eval_world_sdf_global_mm(Vec3Mm{m.x, m.y - 950LL, m.z}) > 0.35f) {
                    ok = false;
                    break;
                }
            }
            if (ok) best_next = probe;
        }
        smooth_pts.push_back(raw_chain[best_next]);
        anchor = best_next;
    }

    // Subdivide into ~0.95 m glowing chevron intervals & accumulate exact return distance
    std::vector<Vec3Mm> dense_pts;
    dense_pts.reserve(smooth_pts.size() * 3u + 2u);
    dense_pts.push_back(smooth_pts.front());
    double total_m = 0.0;
    for (std::size_t i = 0; i + 1 < smooth_pts.size(); ++i) {
        const Vec3Mm a = smooth_pts[i];
        const Vec3Mm b = smooth_pts[i + 1];
        const double seg_m = dist_mm(a, b) * 0.001;
        total_m += seg_m;
        const int divs = std::clamp(static_cast<int>(std::ceil(seg_m / 0.95)), 1, 16);
        for (int k = 1; k <= divs; ++k) {
            const double t = static_cast<double>(k) / static_cast<double>(divs);
            dense_pts.push_back(
                Vec3Mm{a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                       a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                       a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))});
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        beacon_path_mm_ = dense_pts;
        beacon_path_length_m_ = static_cast<float>(total_m);
    }

    st.path_found = true;
    st.waypoint_count = dense_pts.size();
    st.path_length_m = static_cast<float>(total_m);
    char mbuf[160];
    std::snprintf(mbuf, sizeof(mbuf),
                  "[BEACON] Glowing return path active! %.1f m along explored areas back to Checkpoint Breadcrumb.",
                  st.path_length_m);
    st.message = mbuf;
    return st;
}

BreadcrumbStatus InfiniteWorldStreamer::place_checkpoint_breadcrumb(float lx_m, float ly_m, float lz_m,
                                                                    const FpsControllerState& ctrl, float cam_yaw) {
    BreadcrumbStatus out{};
    const float fy = ly_m - (ctrl.free_fly ? 1.68f : ctrl.eye_height_m);
    const Vec3Mm g_mm{origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                      origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                      origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))};
    const ChunkCoord3D c{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                         floor_div(g_mm.z, kChunkExtentMm)};

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, cam_yaw, true);
    (void)insert_explored_node(g_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        has_breadcrumb_ = true;
        breadcrumb_chunk_ = c;
        breadcrumb_mm_ = g_mm;
    }
    if (attached_world_ != nullptr) {
        dispatch_world_command(*attached_world_,
                               simulation::RecordedCommand{{}, "breadcrumb", g_mm.x, g_mm.y, g_mm.z, 0, c, {}});
    }

    if (is_breadcrumb_beacon_active()) {
        (void)recompute_beacon_path(g_mm);
    }

    out.placed = true;
    out.chunk = c;
    out.global_mm = g_mm;
    char buf[160];
    std::snprintf(
        buf, sizeof(buf),
        "[CHECKPOINT] Placed glowing Breadcrumb Waystone in chunk (%lld,%lld,%lld)! Press X to activate Return Beacon.",
        static_cast<long long>(c.x), static_cast<long long>(c.y), static_cast<long long>(c.z));
    out.message = buf;
    return out;
}

BeaconStatus InfiniteWorldStreamer::set_breadcrumb_beacon_active(bool active, float lx_m, float ly_m, float lz_m,
                                                                 const FpsControllerState& ctrl, float cam_yaw) {
    bool has_bc = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        has_bc = has_breadcrumb_;
        beacon_active_ = active && has_bc;
        if (!beacon_active_) {
            beacon_path_mm_.clear();
            beacon_path_length_m_ = 0.0f;
        }
    }
    if (!has_bc) {
        BeaconStatus st{};
        st.active = false;
        st.path_found = false;
        st.message = "[BEACON] Place a Checkpoint Breadcrumb (Key K) first before activating the Return Beacon!";
        return st;
    }
    if (!active) {
        BeaconStatus st{};
        st.active = false;
        st.path_found = false;
        st.message = "[BEACON] Return Path Beacon deactivated.";
        return st;
    }

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, cam_yaw, true);
    const float fy = ly_m - (ctrl.free_fly ? 1.68f : ctrl.eye_height_m);
    const Vec3Mm p_mm{origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                      origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                      origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))};
    return recompute_beacon_path(p_mm);
}

BeaconStatus InfiniteWorldStreamer::toggle_breadcrumb_beacon(float lx_m, float ly_m, float lz_m,
                                                             const FpsControllerState& ctrl, float cam_yaw) {
    return set_breadcrumb_beacon_active(!is_breadcrumb_beacon_active(), lx_m, ly_m, lz_m, ctrl, cam_yaw);
}

} // namespace islwe::runtime
