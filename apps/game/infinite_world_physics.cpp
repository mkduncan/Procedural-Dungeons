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
void InfiniteWorldStreamer::apply_player_damage(FpsControllerState& ctrl, float dmg_hp, std::string_view cause) {
    if (ctrl.free_fly || ctrl.is_dead || dmg_hp <= 0.0f) return;
    ctrl.health_hp = std::max(0.0f, ctrl.health_hp - dmg_hp);
    ctrl.regen_delay_s = 4.5f;
    ctrl.damage_flash_s = std::min(1.0f, ctrl.damage_flash_s + std::clamp(dmg_hp / 26.0f, 0.22f, 0.95f));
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

void InfiniteWorldStreamer::respawn_player(float& lx_m, float& ly_m, float& lz_m,
                                           FpsControllerState& ctrl,
                                           bool synchronous_fill)
{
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
        origin_chunk_ = bc_chunk;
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
    ctrl.breath_o2_s = 45.0f;
    ctrl.stamina = 100.0f;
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

    // Give brief spawn-safety grace window against nearby predators
    const float pgx = static_cast<float>(origin_chunk_.x) * kChunkM + lx_m;
    const float pgz = static_cast<float>(origin_chunk_.z) * kChunkM + lz_m;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& e : entities_) {
            if (e.active && e.kind == InteractiveKind::HostilePredator &&
                std::hypot(e.gx - pgx, e.gz - pgz) < 9.5f) {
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
        const Vec3Mm p_mm{
            origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
            origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((ly_m - ctrl.eye_height_m + 0.30f) * 1000.0)),
            origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
        };
        (void)recompute_beacon_path(p_mm);
    }
}

void InfiniteWorldStreamer::step_fps_controller(float& lx_m, float& ly_m, float& lz_m,
                                                FpsControllerState& ctrl,
                                                float wish_x, float wish_z, float fly_y,
                                                bool sprint, bool jump, bool crouch, bool crawl,
                                                float dt_s,
                                                float look_pitch_rad,
                                                float look_yaw_rad,
                                                Vec3Mm surge_drag_mN)
{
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

    // Advance hammer swing animation timer [0.1] + authoritative Windup -> ActiveArc -> Recovery state machine (§11.2)
    ctrl.combat_clock_ms += static_cast<std::int64_t>(std::max(1L, std::lround(dt * 1000.0f)));
    physics::PhysicsWorld::step_combat_swing(ctrl.hammer_combat_state, WorldTime{ctrl.combat_clock_ms}, false);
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

    if (ctrl.free_fly) {
        const float spd = sprint ? 16.0f : 7.5f;
        lx_m += wish_x * spd * dt;
        ly_m += fly_y * spd * dt;
        lz_m += wish_z * spd * dt;
        ctrl.vx = wish_x * spd;
        ctrl.vy = fly_y * spd;
        ctrl.vz = wish_z * spd;
        ctrl.grounded = ctrl.climbing = ctrl.swimming = ctrl.diving = false;
        return;
    }

    // Evaluate water surface in the exact chunk containing the player's current global Y.
    const double g_y_cur = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(ly_m - ctrl.eye_height_m + 0.5f);
    const std::int64_t cur_cy = floor_div(static_cast<std::int64_t>(std::llround(g_y_cur * 1000.0)), kChunkExtentMm);
    const auto cp = ensure_plan(origin_chunk_.x, cur_cy, origin_chunk_.z);
    const float eff_wy_global = effective_chunk_water_y(*cp);
    const float local_wy = cp->has_water ? (eff_wy_global - static_cast<float>(origin_chunk_.y) * kChunkM) : -10000.0f;

    // Target posture eye height with ceiling clearance check
    ctrl.crawling = crawl;
    ctrl.crouching = crouch && !crawl;
    float target_eye = ctrl.crawling ? 0.56f : (ctrl.crouching ? 1.12f : 1.68f);
    float fy = ly_m - ctrl.eye_height_m;
    if (target_eye > ctrl.eye_height_m) {
        if (eval_local_collision_sdf(lx_m, fy + target_eye + 0.15f, lz_m) > -0.20f) {
            target_eye = ctrl.eye_height_m;
        }
    }
    ctrl.eye_height_m += (target_eye - ctrl.eye_height_m) * std::min(1.0f, dt * 14.0f);

    const bool was_in_water = ctrl.in_water;
    const float water_depth_at_feet = cp->has_water ? (local_wy - fy) : -10.0f;
    ctrl.submergence = std::clamp(water_depth_at_feet / 1.65f, 0.0f, 1.0f);

    // Check if player is inside a plunging 3D waterfall shaft column (from a flooded chunk above or at a flooded hole)
    bool in_waterfall_col = false;
    const float pgx_w = static_cast<float>(origin_chunk_.x) * kChunkM + lx_m;
    const float pgz_w = static_cast<float>(origin_chunk_.z) * kChunkM + lz_m;
    if (cp->has_water && cp->portal_down && fy < local_wy) {
        if (std::hypot(pgx_w - cp->down_shaft_x, pgz_w - cp->down_shaft_z) < cp->down_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    } else if (cp->portal_up) {
        const auto cp_above = ensure_plan(origin_chunk_.x, cur_cy + 1, origin_chunk_.z);
        if (cp_above->has_water && cp_above->portal_down &&
            std::hypot(pgx_w - cp->up_shaft_x, pgz_w - cp->up_shaft_z) < cp->up_shaft_r + 0.45f) {
            in_waterfall_col = true;
        }
    }
    if (in_waterfall_col) {
        ctrl.submergence = std::max(ctrl.submergence, 0.35f);
    }
    ctrl.in_water = (ctrl.submergence > 0.08f);

    // Hydrodynamic water-entry plunge detection (e.g. falling 33m down a shaft into a Flooded Grotto)
    if (ctrl.in_water && !was_in_water && ctrl.vy < -2.2f) {
        ctrl.entered_water_this_frame = true;
        ctrl.water_entry_speed_mps = -ctrl.vy;
        ctrl.camera_dip_vel += std::min(4.2f, -ctrl.vy * 0.22f);
        ctrl.camera_roll_rad = 0.06f;
    } else if (!ctrl.in_water && was_in_water) {
        ctrl.exited_water_this_frame = true;
    }

    // Check ladder/rope climb proximity
    bool near_ladder = false;
    (void)eval_local_collision_sdf(lx_m, fy + 0.85f, lz_m, nullptr, &near_ladder);
    const float wish_len = std::sqrt(wish_x * wish_x + wish_z * wish_z);

    ctrl.swimming = (ctrl.submergence >= 0.65f);
    ctrl.diving = ctrl.swimming && ((fy + ctrl.eye_height_m) < local_wy - 0.05f || ((crouch || crawl) && water_depth_at_feet > 1.35f));

    // Pulmonary breath O2, sealed air-bell pocket replenishment, drowning hypoxia & silt-out turbidity (§11.1)
    if (ctrl.diving) {
        ctrl.breath_o2_s = std::max(0.0f, ctrl.breath_o2_s - dt);
        if (ctrl.breath_o2_s <= 0.0f) {
            apply_player_damage(ctrl, 18.0f * dt, "Submerged siphon drowning");
        }
        if (sprint && water_depth_at_feet < 2.2f && wish_len > 0.1f) {
            ctrl.dynamic_silt_turbidity = std::min(1.65f, ctrl.dynamic_silt_turbidity + dt * 0.85f);
        }
    } else if (ctrl.swimming && !cp->gas_hazard &&
               eval_local_sdf(lx_m, fy + ctrl.eye_height_m + 0.18f, lz_m) < -0.22f) {
        // Surfacing into a breathable cavern or sealed air-bell pocket replenishes pulmonary O2 (§11.1)
        ctrl.breath_o2_s = std::min(45.0f, ctrl.breath_o2_s + dt * 15.0f);
    } else {
        ctrl.breath_o2_s = std::min(45.0f, ctrl.breath_o2_s + dt * 9.0f);
    }
    ctrl.dynamic_silt_turbidity = std::max(0.0f, ctrl.dynamic_silt_turbidity - dt * 0.12f);

    // Engage vertical shaft ladder/rope climbing when touching ladder & pressing move/jump/fly_y
    ctrl.climbing = near_ladder && !ctrl.swimming && (wish_len > 0.1f || jump || std::fabs(fly_y) > 0.1f);

    // Realistic Davy Safety Lamp fungal-lipid oil consumption, Subterranean Thermoregulation & Stamina.
    if (ctrl.lantern_lit && !ctrl.free_fly && !ctrl.is_dead) {
        ctrl.lamp_oil = std::max(0.0f, ctrl.lamp_oil - 0.22f * dt);
        if (ctrl.lamp_oil <= 0.0f) ctrl.lantern_lit = false;
    }

    // Subterranean Thermoregulation: cold karst water vs radiant braziers/forges/vents (§11.1, §15.3)
    const bool hydrothermal = (cp->archetype == ChunkArchetype::AbyssalVentChamber ||
                               cp->archetype == ChunkArchetype::LavaTubeGallery);
    const float air_temp_c   = hydrothermal ? 28.5f : ((cp->archetype == ChunkArchetype::SubterraneanSettlement) ? 16.5f : 12.8f);
    const float water_temp_c = hydrothermal ? 26.0f : 9.2f;
    float radiant_kw = ctrl.lantern_lit ? 0.28f : 0.0f;
    for (const auto& lp : cp->lights) {
        if (lp.r > lp.b * 1.25f) { // Warm combustion / forge / vent thermal radiator
            const float d2 = (pgx_w - lp.gx) * (pgx_w - lp.gx) +
                             ((static_cast<float>(origin_chunk_.y) * kChunkM + ly_m) - lp.gy) *
                             ((static_cast<float>(origin_chunk_.y) * kChunkM + ly_m) - lp.gy) +
                             (pgz_w - lp.gz) * (pgz_w - lp.gz);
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
    const float wind_spd = std::hypot(cp->wind_vx, cp->wind_vz);
    const float metabolic_heat = (sprint && wish_len > 0.1f) ? 0.045f : (wish_len > 0.1f ? 0.022f : 0.012f);
    const float water_chill = ctrl.in_water ? (std::max(0.0f, 24.0f - water_temp_c) * ctrl.submergence * 0.0048f) : 0.0f;
    const float evap_chill  = (!ctrl.in_water) ? ((ctrl.wetness * 0.01f) * (0.008f + wind_spd * 0.006f) * std::max(0.0f, 20.0f - air_temp_c) * 0.08f) : 0.0f;
    const float warm_recov  = (37.0f - ctrl.body_temp_c) * (0.045f + radiant_kw * 0.12f) + radiant_kw * 0.018f + metabolic_heat;
    ctrl.body_temp_c = std::clamp(ctrl.body_temp_c + (warm_recov - water_chill - evap_chill) * dt, 31.5f, 37.4f);
    if (ctrl.body_temp_c < 33.0f && !ctrl.free_fly) {
        apply_player_damage(ctrl, (33.0f - ctrl.body_temp_c) * 2.2f * dt, "Subterranean cold-water hypothermia");
    }

    const float chill_stam_factor = (ctrl.body_temp_c < 35.2f) ? 0.62f : 1.0f;
    if (sprint && wish_len > 0.1f && !ctrl.free_fly) {
        ctrl.stamina = std::max(0.0f, ctrl.stamina - 14.0f * dt);
    } else {
        ctrl.stamina = std::min(100.0f, ctrl.stamina + 18.0f * chill_stam_factor * dt);
    }
    const bool eff_sprint = sprint && (ctrl.stamina > 4.0f);

    // Couple physical quadratic hydrodynamic river/surge drag force (§8.1.4: F = 0.5 * rho_w * Cd * A * |v_rel| * v_rel).
    if (ctrl.in_water && !ctrl.free_fly) {
        float flow_vx = 0.0f, flow_vz = 0.0f;
        if (cp->archetype == ChunkArchetype::SubterraneanSettlement && std::fabs(pgz_w - cp->hub_cz) < 2.25f) {
            flow_vx = 1.35f; // 1.35 m/s Eastward millrace driving the Undershot Cavern Waterwheel.
        } else if (cp->has_water && (cp->portal_e || cp->portal_s)) {
            flow_vx = cp->portal_e ? 0.38f : 0.0f;
            flow_vz = cp->portal_s ? 0.32f : 0.0f;
        }
        if (flow_vx != 0.0f || flow_vz != 0.0f) {
            const float rvx = flow_vx - ctrl.vx;
            const float rvz = flow_vz - ctrl.vz;
            const float rmag = std::hypot(rvx, rvz);
            const float sub_area_m2 = std::clamp(ctrl.submergence * 0.42f, 0.035f, 0.42f);
            // 0.5 * 1000 kg/m^3 * Cd(1.05) = 525.0 N / (m^2 * m^2/s^2); player mass = 78 kg
            const float k_accel = (525.0f * sub_area_m2 * rmag) / 78.0f;
            ctrl.vx += rvx * k_accel * dt;
            ctrl.vz += rvz * k_accel * dt;
        }
        // Also apply coupled authoritative FlashFloodGrid surge drag force (mN -> m/s^2 on 78 kg body) (§8.1.4)
        if (surge_drag_mN.x != 0 || surge_drag_mN.y != 0 || surge_drag_mN.z != 0) {
            constexpr float kInvMassMn = 1.0f / 78000.0f;
            ctrl.vx += std::clamp(static_cast<float>(surge_drag_mN.x) * kInvMassMn, -12.0f, 12.0f) * dt;
            ctrl.vz += std::clamp(static_cast<float>(surge_drag_mN.z) * kInvMassMn, -12.0f, 12.0f) * dt;
        }
    }

    // Stagger recovery slows horizontal speed briefly after hard impacts
    const float stagger_mult = (ctrl.stagger_timer_s > 0.0f) ? 0.38f : 1.0f;
    const float wade_drag = (ctrl.in_water && !ctrl.swimming) ? (1.0f - 0.42f * ctrl.submergence) : 1.0f;
    const float move_spd = (ctrl.swimming ? (eff_sprint ? 3.6f : 2.4f)
                          : (ctrl.crawling ? 1.6f : (ctrl.crouching ? 2.6f : (eff_sprint ? 7.2f : 4.4f))))
                          * stagger_mult * wade_drag;

    const float wx = (wish_len > 1e-4f) ? (wish_x / wish_len) * move_spd : 0.0f;
    const float wz = (wish_len > 1e-4f) ? (wish_z / wish_len) * move_spd : 0.0f;

    if (ctrl.climbing) {
        // Smooth ladder ascent/descent + top ledge mantle.
        ctrl.vx = wx * 0.45f;
        ctrl.vz = wz * 0.45f;
        float climb_dir = fly_y;
        if (std::fabs(climb_dir) < 0.1f) {
            if (jump) climb_dir = 1.0f;
            else if (crouch || crawl) climb_dir = -1.0f;
            else if (wish_len > 0.1f) climb_dir = (look_pitch_rad < -0.25f) ? -1.0f : 1.0f;
        }
        ctrl.vy = climb_dir * (sprint ? 3.8f : 2.6f);
        ctrl.grounded = false;
    } else if (ctrl.swimming) {
        // Archimedes buoyancy + quadratic hydrodynamic plunge & swim drag.
        ctrl.vx += (wx - ctrl.vx) * std::min(1.0f, dt * 5.5f);
        ctrl.vz += (wz - ctrl.vz) * std::min(1.0f, dt * 5.5f);

        // Quadratic drag rapidly & realistically cushions high-speed shaft plunges into water.
        const float drag_ay = -1.85f * ctrl.vy * std::fabs(ctrl.vy) - 3.2f * ctrl.vy;
        // Buoyancy floats player's eyes +0.28 m above water surface unless actively diving
        const float target_fy = local_wy - (ctrl.eye_height_m - 0.28f);
        float swim_ay = -9.81f + 11.4f * ctrl.submergence + drag_ay;
        if (crouch || crawl || (wish_len > 0.1f && look_pitch_rad < -0.35f)) {
            swim_ay = -6.5f + drag_ay * 0.4f; // Dive down into underwater siphon
            ctrl.diving = true;
        } else if (jump || fly_y > 0.1f) {
            swim_ay = 7.5f; // Swim strongly upward / breach surface
        } else if (!ctrl.diving) {
            swim_ay += (target_fy - fy) * 8.5f;
        }
        ctrl.vy = std::clamp(ctrl.vy + swim_ay * dt, -18.0f, 5.5f);
        ctrl.grounded = false;
    } else {
        const float accel = ctrl.grounded ? 14.0f : 4.5f;
        ctrl.vx += (wx - ctrl.vx) * std::min(1.0f, dt * accel);
        ctrl.vz += (wz - ctrl.vz) * std::min(1.0f, dt * accel);

        if (jump && ctrl.grounded) {
            ctrl.vy = 5.4f * wade_drag;
            ctrl.grounded = false;
        }
        // In shallow wading water (e.g. 0.72m cobble shoal under a waterfall shaft), apply hydrodynamic plunge drag
        // so falling 33m into 0.72m water decelerates from ~22 m/s to ~11.5 m/s before hitting the cobble bed.
        if (ctrl.in_water && ctrl.vy < -2.0f) {
            const float wade_plunge_drag = 0.65f * ctrl.submergence * ctrl.vy * std::fabs(ctrl.vy);
            ctrl.vy = std::min(0.0f, ctrl.vy - wade_plunge_drag * dt);
        }
        ctrl.vy = std::max(-26.0f, ctrl.vy - 9.81f * dt);
    }

    float fx = lx_m;
    float fz = lz_m;
    const float sub_dt = dt * 0.5f;
    const float rad = ctrl.radius_m;

    for (int sub = 0; sub < 2; ++sub) {
        const float cand_x = fx + ctrl.vx * sub_dt;
        const float cand_z = fz + ctrl.vz * sub_dt;
        const float d_waist = eval_local_collision_sdf(cand_x, fy + 0.55f, cand_z);
        // Automatic stair/ledge step-up (<= 0.55 m grounded) OR Mantle out of water/ladder onto rim (<= 1.25 m).
        if (d_waist > -rad && (ctrl.grounded || ((ctrl.climbing || ctrl.swimming) && (jump || wish_len > 0.1f)))) {
            const float max_step = (ctrl.climbing || ctrl.swimming) ? 1.15f : 0.45f;
            if (eval_local_collision_sdf(cand_x, fy + max_step + 0.65f, cand_z) < -rad) {
                fy += max_step;
            }
        }
        fx = cand_x;
        fz = cand_z;
        fy += ctrl.vy * sub_dt;

        bool hit_floor = false;
        std::uint16_t floor_mat = 0u;
        for (int iter = 0; iter < 4; ++iter) {
            std::uint16_t m_lo = 0u;
            const float d_lo = eval_local_collision_sdf(fx, fy + rad, fz, &m_lo, nullptr);
            if (d_lo > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + rad, fz);
                const float pen = d_lo + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    const float impact_v = -vn;
                    if (n[1] > 0.60f && impact_v > 3.2f) {
                        ctrl.landed_this_frame = true;
                        if (impact_v > ctrl.impact_speed_mps) {
                            ctrl.impact_speed_mps = impact_v;
                            ctrl.impact_mat_id = m_lo;
                            // Kinetic impact energy E = 0.5 * 78 kg * v^2
                            ctrl.impact_energy_joules = 0.5f * 78.0f * impact_v * impact_v;
                        }
                        ctrl.camera_dip_vel += std::min(5.8f, impact_v * 0.34f);
                        if (impact_v > 8.5f) {
                            ctrl.stagger_timer_s = std::clamp((impact_v - 8.0f) * 0.08f, 0.20f, 0.85f);
                            ctrl.camera_roll_rad = (impact_v > 13.0f) ? 0.12f : 0.06f;
                        }
                        // Realistic hard-surface fall trauma above 10.5 m/s (~5.6m free-fall onto stone; lethal at extreme heights)
                        if (impact_v > 10.5f && !ctrl.swimming) {
                            const float dmg = (impact_v - 10.5f) * (impact_v - 10.5f) * 0.48f;
                            apply_player_damage(ctrl, dmg, "Lethal fall onto subterranean rock");
                        }
                    }
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
                if (n[1] > 0.62f && !ctrl.swimming) {
                    hit_floor = true;
                    floor_mat = m_lo;
                }
            }

            const float head_h = std::max(rad * 2.0f, ctrl.eye_height_m - 0.08f);
            const float mid_h = 0.5f * (rad + head_h);
            const float d_mid = eval_local_collision_sdf(fx, fy + mid_h, fz);
            if (d_mid > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + mid_h, fz);
                const float pen = d_mid + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
            }
            const float d_hi = eval_local_collision_sdf(fx, fy + head_h, fz);
            if (d_hi > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + head_h, fz);
                const float pen = d_hi + rad;
                fx += n[0] * pen;
                fy += n[1] * pen;
                fz += n[2] * pen;
                const float vn = ctrl.vx * n[0] + ctrl.vy * n[1] + ctrl.vz * n[2];
                if (vn < 0.0f) {
                    ctrl.vx -= n[0] * vn;
                    ctrl.vy -= n[1] * vn;
                    ctrl.vz -= n[2] * vn;
                }
            }
        }

        if (!hit_floor && ctrl.grounded && !ctrl.climbing && !ctrl.swimming && ctrl.vy <= 0.1f) {
            std::uint16_t m_snap = 0u;
            const float d_below = eval_local_collision_sdf(fx, fy + rad - 0.30f, fz, &m_snap, nullptr);
            if (d_below > -rad) {
                const auto n = eval_local_collision_grad(fx, fy + rad - 0.30f, fz);
                if (n[1] > 0.65f) {
                    const float snap = std::max(0.0f, 0.30f - (d_below + rad));
                    fy -= snap;
                    ctrl.vy = 0.0f;
                    hit_floor = true;
                    floor_mat = m_snap;
                }
            }
        }
        ctrl.grounded = hit_floor;

        if (hit_floor) {
            ctrl.footstep_mat_id = floor_mat;
        }
    }

    // Natural stride cadence & head-bobbing for material-specific footsteps
    const float horiz_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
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
            // Check conductive floor mycelial cord webs (§10.2 #4: stepping transmits 20m alert wave)
            for (const auto& mw : cp->mycelial_webs) {
                if (std::hypot(pgx_w - mw[0], pgz_w - mw[2]) < 1.35f) {
                    ctrl.stepped_mycelium_this_frame = true;
                    ctrl.footstep_mat_id = 6u;
                    break;
                }
            }
        }
    }

    // Slow natural health regeneration when safe, out of combat & breathing clean air
    if (!ctrl.is_dead && ctrl.health_hp < ctrl.max_health_hp &&
        ctrl.regen_delay_s <= 0.0f && ctrl.stagger_timer_s <= 0.0f && !ctrl.diving) {
        ctrl.health_hp = std::min(ctrl.max_health_hp, ctrl.health_hp + dt * 1.25f);
    }

    // 2nd-order damped physical pendulum inertia for handheld Davy Safety Lamp bail.
    {
        const float target_sx = std::clamp(-ctrl.view_sway_x * 0.55f + std::sin(ctrl.walk_bob_phase) * (horiz_spd * 0.0035f), -0.055f, 0.055f);
        const float target_sy = std::clamp(-ctrl.camera_dip_m * 0.28f + std::abs(std::cos(ctrl.walk_bob_phase)) * (horiz_spd * 0.0028f) +
                                           (ctrl.in_water ? 0.018f * ctrl.submergence : 0.0f), -0.055f, 0.055f);
        ctrl.lantern_sway_vx += ((target_sx - ctrl.lantern_sway_x) * 68.0f - ctrl.lantern_sway_vx * 11.5f) * dt;
        ctrl.lantern_sway_vy += ((target_sy - ctrl.lantern_sway_y) * 68.0f - ctrl.lantern_sway_vy * 11.5f) * dt;
        ctrl.lantern_sway_x = std::clamp(ctrl.lantern_sway_x + ctrl.lantern_sway_vx * dt, -0.065f, 0.065f);
        ctrl.lantern_sway_y = std::clamp(ctrl.lantern_sway_y + ctrl.lantern_sway_vy * dt, -0.065f, 0.065f);
    }

    lx_m = fx;
    ly_m = fy + ctrl.eye_height_m;
    lz_m = fz;

    // Step authoritative millimetre 6-mode character controller (§11.1) to keep breathing gas zone,
    // pulmonary O2, stealth footstep dB, and silt-out turbidity synchronized with islwe_physics.
    {
        auth_char_body_.pos = QuantizedWorldPoint{
            origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
            origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(fy * 1000.0)),
            origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
        };
        auth_char_body_.vel_mm_s = Vec3Mm{
            static_cast<std::int64_t>(std::llround(ctrl.vx * 1000.0)),
            static_cast<std::int64_t>(std::llround(ctrl.vy * 1000.0)),
            static_cast<std::int64_t>(std::llround(ctrl.vz * 1000.0))
        };
        auth_char_body_.grounded = ctrl.grounded;

        physics::MoveInput minp{};
        minp.wish_dir_x_q16 = static_cast<std::int32_t>(std::llround(std::clamp(wish_x, -1.0f, 1.0f) * 65536.0f));
        minp.wish_dir_y_q16 = static_cast<std::int32_t>(std::llround(std::clamp(fly_y, -1.0f, 1.0f) * 65536.0f));
        minp.wish_dir_z_q16 = static_cast<std::int32_t>(std::llround(std::clamp(wish_z, -1.0f, 1.0f) * 65536.0f));
        minp.sprint = eff_sprint;
        minp.want_crouch = crouch;
        minp.want_crawl = crawl;
        minp.want_climb = near_ladder && ctrl.climbing;
        minp.want_dive = ctrl.diving;
        minp.want_fly = ctrl.free_fly;
        minp.jump_or_kick = jump;

        physics::EnvironmentProbe eprobe{};
        if (cp->has_water) {
            eprobe.water_y_mm = static_cast<std::int64_t>(std::llround(eff_wy_global * 1000.0));
        }
        eprobe.near_ladder_or_rope = near_ladder;
        eprobe.over_sediment_floor = cp->has_water;
        eprobe.in_sealed_air_bell = ctrl.swimming && !ctrl.diving && !cp->gas_hazard;
        eprobe.air_bell_o2_permille = cp->gas_hazard ? 120 : 209;

        const std::int32_t dt_ms = std::clamp(static_cast<std::int32_t>(std::lround(dt * 1000.0f)), 4, 50);
        auto auth_sdf = [&](Vec3Mm p_mm) -> std::int64_t {
            const float dlx = static_cast<float>(p_mm.x - origin_chunk_.x * kChunkExtentMm) * 0.001f;
            const float dly = static_cast<float>(p_mm.y - origin_chunk_.y * kChunkExtentMm) * 0.001f;
            const float dlz = static_cast<float>(p_mm.z - origin_chunk_.z * kChunkExtentMm) * 0.001f;
            return static_cast<std::int64_t>(std::llround(eval_local_collision_sdf(dlx, dly, dlz) * 1000.0f));
        };
        physics::PhysicsWorld::move_character(auth_char_body_, minp, eprobe, auth_sdf, dt_ms);
        const float auth_silt = static_cast<float>(auth_char_body_.silt_turbidity_q16) / 65536.0f;
        if (auth_silt > ctrl.dynamic_silt_turbidity) {
            ctrl.dynamic_silt_turbidity = std::min(1.65f, auth_silt);
        }
    }

    // Continuously record player's traversed & visually-observed walkable space for Epistemic Breadcrumb Navigation.
    explore_sight_timer_s_ -= dt;
    const bool do_sight = (explore_sight_timer_s_ <= 0.0f);
    if (do_sight) explore_sight_timer_s_ = 0.32f;
    if (ctrl.grounded || ctrl.climbing || ctrl.swimming || do_sight) {
        record_player_exploration(lx_m, ly_m, lz_m, ctrl, look_yaw_rad, do_sight);
    }
    if (is_breadcrumb_beacon_active()) {
        beacon_refresh_timer_s_ -= dt;
        if (beacon_refresh_timer_s_ <= 0.0f) {
            beacon_refresh_timer_s_ = 0.25f;
            const Vec3Mm p_mm{
                origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
                origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
                origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
            };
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
            const Vec3Mm sample_mm{
                pos_mm.x + static_cast<std::int64_t>(std::llround(dx * t)),
                pos_mm.y + static_cast<std::int64_t>(std::llround(dy * t)) + 220LL,
                pos_mm.z + static_cast<std::int64_t>(std::llround(dz * t))
            };
            if (eval_world_sdf_global_mm(sample_mm) >= -140.0f * 0.001f) {
                clear_los = false;
                break;
            }
        }
        if (!clear_los) continue;

        if (!climb_or_swim && !explored_nodes_[j].climb_or_swim) {
            const Vec3Mm mid_mm{(pos_mm.x + b.x) / 2, (pos_mm.y + b.y) / 2, (pos_mm.z + b.z) / 2};
            bool has_floor = false;
            for (std::int64_t drop_mm = 250; drop_mm <= 1650; drop_mm += 350) {
                if (eval_world_sdf_global_mm(Vec3Mm{mid_mm.x, mid_mm.y - drop_mm, mid_mm.z}) >= -0.05f) {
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

void InfiniteWorldStreamer::record_player_exploration(float lx_m, float ly_m, float lz_m,
                                                      const FpsControllerState& ctrl,
                                                      float cam_yaw,
                                                      bool include_sight_fan)
{
    if (ctrl.free_fly || ctrl.is_dead) return;
    const float fy = ly_m - ctrl.eye_height_m;
    const Vec3Mm cur_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    (void)insert_explored_node(cur_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);

    if (!include_sight_fan) return;

    // Cast short epistemic sight-fan rays across walkable floor actually visible to the player.
    const float max_sight_m = ctrl.lantern_lit ? 5.6f : 2.2f;
    static constexpr std::array<float, 5> kFanAngles = {-0.75f, -0.36f, 0.0f, 0.36f, 0.75f};
    for (float da : kFanAngles) {
        const float a = cam_yaw + da;
        const float rx = std::sin(a), rz = -std::cos(a);
        for (float dist : {2.5f, max_sight_m}) {
            if (dist > max_sight_m + 0.01f) continue;
            // Verify clear visual line-of-sight from player's eyes.
            if (eval_local_sdf(lx_m + rx * (dist * 0.5f), ly_m - 0.25f, lz_m + rz * (dist * 0.5f)) >= -0.18f) break;
            if (eval_local_sdf(lx_m + rx * dist,          ly_m - 0.25f, lz_m + rz * dist)          >= -0.22f) break;

            // Find observed walkable floor directly beneath the visible point
            const float tx = lx_m + rx * dist;
            const float tz = lz_m + rz * dist;
            for (int step = 0; step <= 11; ++step) {
                const float y_probe = (fy + 1.1f) - static_cast<float>(step) * 0.25f;
                if (y_probe < fy - 1.6f) break;
                if (eval_local_sdf(tx, y_probe, tz) >= 0.0f &&
                    eval_local_sdf(tx, y_probe + 0.55f, tz) < -0.28f) {
                    const Vec3Mm obs_mm{
                        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tx * 1000.0)),
                        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((y_probe + 0.34f) * 1000.0)),
                        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(tz * 1000.0))
                    };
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
        st.message = !has_bc
            ? "[BEACON] No Checkpoint Breadcrumb placed yet! Press K to leave a Breadcrumb first."
            : "[BEACON] Return Path Beacon deactivated.";
        return st;
    }

    // Tier-1 Macro Explored-Chunk Connectivity Verification via NavigationRuntime::find_macro_path_3d (§11.2).
    const ChunkCoord3D start_chunk{
        floor_div(player_mm.x, kChunkExtentMm),
        floor_div(player_mm.y, kChunkExtentMm),
        floor_div(player_mm.z, kChunkExtentMm)
    };
    const ChunkCoord3D goal_chunk{
        floor_div(goal_mm.x, kChunkExtentMm),
        floor_div(goal_mm.y, kChunkExtentMm),
        floor_div(goal_mm.z, kChunkExtentMm)
    };
    if (start_chunk != goal_chunk) {
        std::set<ChunkCoord3D> explored_chunks;
        explored_chunks.insert(start_chunk);
        explored_chunks.insert(goal_chunk);
        for (const auto& nd : explored_nodes_) {
            explored_chunks.insert(ChunkCoord3D{
                floor_div(nd.pos_mm.x, kChunkExtentMm),
                floor_div(nd.pos_mm.y, kChunkExtentMm),
                floor_div(nd.pos_mm.z, kChunkExtentMm)
            });
        }
        auto explored_portal_fn = [&](ChunkCoord3D from, int axis, int dir) -> std::uint8_t {
            ChunkCoord3D to = from;
            if (axis == 0) to.x += dir;
            else if (axis == 1) to.y += dir;
            else to.z += dir;
            if (!explored_chunks.count(from) || !explored_chunks.count(to)) return 0u;
            const auto p = ensure_plan(from.x, from.y, from.z);
            bool open = false;
            if (axis == 0) open = (dir > 0) ? p->portal_e : p->portal_w;
            else if (axis == 1) open = (dir > 0) ? p->portal_up : p->portal_down;
            else open = (dir > 0) ? p->portal_s : p->portal_n;
            if (!open) return 0u;
            std::uint8_t mask = static_cast<std::uint8_t>(world::TraversalCapability::Walk);
            if (axis == 1) mask |= static_cast<std::uint8_t>(world::TraversalCapability::Climb);
            if (p->has_water) mask |= static_cast<std::uint8_t>(world::TraversalCapability::Swim);
            return mask;
        };
        const std::uint8_t player_caps =
            static_cast<std::uint8_t>(world::TraversalCapability::Walk) |
            static_cast<std::uint8_t>(world::TraversalCapability::Climb) |
            static_cast<std::uint8_t>(world::TraversalCapability::Swim);
        const auto macro = navigation::NavigationRuntime::find_macro_path_3d(
            start_chunk, goal_chunk, player_caps, explored_portal_fn, 16);
        if (!macro.found) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            beacon_path_mm_.clear();
            beacon_path_length_m_ = 0.0f;
            st.message = "[BEACON] No explored chunk corridor connects your position to the Checkpoint Breadcrumb!";
            return st;
        }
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
            const double dx_m = static_cast<double>(v_node.pos_mm.x - u_node.pos_mm.x) * 0.001;
            const double dy_m = static_cast<double>(v_node.pos_mm.y - u_node.pos_mm.y) * 0.001;
            const double dz_m = static_cast<double>(v_node.pos_mm.z - u_node.pos_mm.z) * 0.001;
            const double dh_m = std::hypot(dx_m, dz_m);

            // Realistic retracing constraint: cannot walk straight up >1.35m of empty air without ladder/water.
            const bool can_traverse = (u_node.climb_or_swim || v_node.climb_or_swim) ||
                                      (dy_m <= 1.35 && dy_m >= -4.20 && (dy_m <= 0.52 || dy_m <= dh_m * 1.15));
            if (!can_traverse) continue;

            const double step_mm = std::sqrt(dx_m * dx_m + dy_m * dy_m + dz_m * dz_m) * 1000.0 *
                                   ((dy_m > 0.35) ? 1.18 : 1.0);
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
                const Vec3Mm m{
                    a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                    a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                    a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))
                };
                if (eval_world_sdf_global_mm(Vec3Mm{m.x, m.y + 200LL, m.z}) >= -0.18f ||
                    eval_world_sdf_global_mm(Vec3Mm{m.x, m.y - 950LL, m.z}) < -0.35f) {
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
            dense_pts.push_back(Vec3Mm{
                a.x + static_cast<std::int64_t>(std::llround(static_cast<double>(b.x - a.x) * t)),
                a.y + static_cast<std::int64_t>(std::llround(static_cast<double>(b.y - a.y) * t)),
                a.z + static_cast<std::int64_t>(std::llround(static_cast<double>(b.z - a.z) * t))
            });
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
                                                                    const FpsControllerState& ctrl,
                                                                    float cam_yaw)
{
    BreadcrumbStatus out{};
    const float fy = ly_m - (ctrl.free_fly ? 1.68f : ctrl.eye_height_m);
    const Vec3Mm g_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    const ChunkCoord3D c{
        floor_div(g_mm.x, kChunkExtentMm),
        floor_div(g_mm.y, kChunkExtentMm),
        floor_div(g_mm.z, kChunkExtentMm)
    };

    record_player_exploration(lx_m, ly_m, lz_m, ctrl, cam_yaw, true);
    (void)insert_explored_node(g_mm, ctrl.climbing || ctrl.swimming || ctrl.in_water);

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        has_breadcrumb_ = true;
        breadcrumb_chunk_ = c;
        breadcrumb_mm_ = g_mm;
    }

    if (is_breadcrumb_beacon_active()) {
        (void)recompute_beacon_path(g_mm);
    }

    out.placed = true;
    out.chunk = c;
    out.global_mm = g_mm;
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "[CHECKPOINT] Placed glowing Breadcrumb Waystone in chunk (%lld,%lld,%lld)! Press X to activate Return Beacon.",
                  static_cast<long long>(c.x), static_cast<long long>(c.y), static_cast<long long>(c.z));
    out.message = buf;
    return out;
}

BeaconStatus InfiniteWorldStreamer::set_breadcrumb_beacon_active(bool active,
                                                                 float lx_m, float ly_m, float lz_m,
                                                                 const FpsControllerState& ctrl,
                                                                 float cam_yaw)
{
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
    const Vec3Mm p_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lx_m * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((fy + 0.30f) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(lz_m * 1000.0))
    };
    return recompute_beacon_path(p_mm);
}

BeaconStatus InfiniteWorldStreamer::toggle_breadcrumb_beacon(float lx_m, float ly_m, float lz_m,
                                                             const FpsControllerState& ctrl,
                                                             float cam_yaw)
{
    return set_breadcrumb_beacon_active(!is_breadcrumb_beacon_active(), lx_m, ly_m, lz_m, ctrl, cam_yaw);
}

} // namespace islwe::runtime
