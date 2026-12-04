#include "islwe/physics/physics.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>

namespace islwe::physics {

namespace {

inline constexpr std::int64_t kFloorNotFoundMm = std::numeric_limits<std::int64_t>::min() / 2;

inline bool has_clearance(const PhysicsWorld::SdfMmFn& sdf, Vec3Mm feet_mm, std::int32_t height_mm, std::int32_t radius_mm) {
    if (!sdf) return true;
    // Check ankles, waist, and crown inside open void (sdf < -radius_mm/2)
    const std::int64_t d_low  = sdf(Vec3Mm{feet_mm.x, feet_mm.y + 350, feet_mm.z});
    const std::int64_t d_mid  = sdf(Vec3Mm{feet_mm.x, feet_mm.y + height_mm / 2, feet_mm.z});
    const std::int64_t d_head = sdf(Vec3Mm{feet_mm.x, feet_mm.y + height_mm - 120, feet_mm.z});
    const std::int64_t margin = -(radius_mm / 2);
    return (d_low <= margin) && (d_mid <= margin) && (d_head <= margin);
}

inline std::int64_t find_floor_y_mm(const PhysicsWorld::SdfMmFn& sdf, std::int64_t x, std::int64_t ref_y, std::int64_t z,
                                    std::int64_t max_up_mm, std::int64_t max_down_mm)
{
    if (!sdf) return kFloorNotFoundMm;
    std::int64_t best_floor = kFloorNotFoundMm;
    // Start inside open void above ref_y and march down in 50 mm steps to locate solid rock (d >= 0)
    const std::int64_t start_y = ref_y + max_up_mm;
    const std::int64_t end_y = ref_y - max_down_mm;
    std::int64_t prev_d = sdf(Vec3Mm{x, start_y, z});
    for (std::int64_t y = start_y - 50; y >= end_y; y -= 50) {
        const std::int64_t cur_d = sdf(Vec3Mm{x, y, z});
        if (prev_d < 0 && cur_d >= 0) {
            // Linear integer interpolation of zero-crossing
            const std::int64_t span = cur_d - prev_d;
            const std::int64_t frac = (span > 0) ? ((cur_d * 50LL) / span) : 25LL;
            best_floor = y + frac;
            break;
        }
        prev_d = cur_d;
    }
    return best_floor;
}

} // namespace

void PhysicsWorld::move_character(CharacterBody& body,
                                  const MoveInput& input,
                                  const EnvironmentProbe& env,
                                  const SdfMmFn& sdf_mm_fn,
                                  std::int32_t dt_ms)
{
    if (dt_ms <= 0) return;
    body.mantled_this_step = false;
    body.silt_plume_triggered = false;

    const std::int64_t water_depth_mm = (env.water_y_mm > kFloorNotFoundMm / 2)
        ? (env.water_y_mm - body.pos.y_mm)
        : 0LL;

    // 1. Mode Selection & Clearance Validation (§11.1)
    if (input.want_fly) {
        body.mode = LocomotionMode::Fly;
        body.height_mm = 1800;
        body.eye_offset_mm = 1720;
        body.breathing_gas_zone = 1;
    } else if (water_depth_mm > 1150LL && (input.want_dive || body.mode == LocomotionMode::SubmergedDive)) {
        body.mode = LocomotionMode::SubmergedDive;
        body.height_mm = 900;
        body.eye_offset_mm = 500;
        body.breathing_gas_zone = 0;
    } else if (water_depth_mm > 1150LL) {
        body.mode = LocomotionMode::Swim;
        body.height_mm = 1200;
        body.eye_offset_mm = 1100;
        body.breathing_gas_zone = 1;
    } else if (input.want_climb && (env.near_ladder_or_rope || (env.rock_mohs_q16 >= 196'608LL && body.stamina_ms > 0))) {
        body.mode = LocomotionMode::Climb;
        body.height_mm = 1700;
        body.eye_offset_mm = 1550;
        body.breathing_gas_zone = 1;
    } else if (input.want_crawl) {
        body.mode = LocomotionMode::Crawl;
        body.height_mm = 680;
        body.eye_offset_mm = 520;
        body.breathing_gas_zone = 0; // Crawling samples Zone 0 (Floor Sump) directly! (§8.2, §11.1)
    } else if (input.want_crouch) {
        if (body.mode == LocomotionMode::Crawl &&
            !has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm}, 1200, body.radius_mm)) {
            body.mode = LocomotionMode::Crawl;
            body.height_mm = 680;
            body.eye_offset_mm = 520;
            body.breathing_gas_zone = 0;
        } else {
            body.mode = LocomotionMode::Crouch;
            body.height_mm = 1200;
            body.eye_offset_mm = 1100;
            body.breathing_gas_zone = 1;
        }
    } else {
        // Uncrouching / standing checks ceiling SDF clearance first (§11.1)
        const Vec3Mm feet{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm};
        if (has_clearance(sdf_mm_fn, feet, 1800, body.radius_mm)) {
            body.mode = LocomotionMode::Stand;
            body.height_mm = 1800;
            body.eye_offset_mm = 1720;
            body.breathing_gas_zone = 1;
        } else if (has_clearance(sdf_mm_fn, feet, 1200, body.radius_mm)) {
            body.mode = LocomotionMode::Crouch;
            body.height_mm = 1200;
            body.eye_offset_mm = 1100;
            body.breathing_gas_zone = 1;
        } else {
            body.mode = LocomotionMode::Crawl;
            body.height_mm = 680;
            body.eye_offset_mm = 520;
            body.breathing_gas_zone = 0;
        }
    }

    // 2. Determine target speed & acoustic footstep level
    std::int64_t speed_mm_s = 3200;
    body.footstep_db = 44;
    switch (body.mode) {
    case LocomotionMode::Stand:
        speed_mm_s = input.sprint ? 5400 : 3200;
        body.footstep_db = input.sprint ? 54 : 44;
        break;
    case LocomotionMode::Crouch:
        speed_mm_s = 1850;
        body.footstep_db = 32; // -12 dB stealth (§11.1)
        break;
    case LocomotionMode::Crawl:
        speed_mm_s = 950;
        body.footstep_db = 26;
        break;
    case LocomotionMode::Climb:
        speed_mm_s = 1400;
        body.footstep_db = 38;
        if (!env.near_ladder_or_rope) {
            body.stamina_ms = std::max<std::int32_t>(0, body.stamina_ms - dt_ms);
        }
        break;
    case LocomotionMode::Swim:
        speed_mm_s = 2200;
        body.footstep_db = 48;
        break;
    case LocomotionMode::SubmergedDive:
        speed_mm_s = input.sprint ? 2400 : 1550;
        body.footstep_db = 22;
        break;
    case LocomotionMode::Fly:
        speed_mm_s = input.sprint ? 14000 : 7500;
        body.footstep_db = 0;
        break;
    }

    // 3. Pulmonary O2 & Silt-Out Turbidity Plume (§11.1)
    if (body.mode == LocomotionMode::SubmergedDive) {
        if (env.in_sealed_air_bell && env.air_bell_o2_permille >= 140) {
            body.pulmonary_o2_ms = 45'000;
        } else {
            body.pulmonary_o2_ms = std::max<std::int32_t>(0, body.pulmonary_o2_ms - dt_ms);
        }
        const std::int64_t fl = find_floor_y_mm(sdf_mm_fn, body.pos.x_mm, body.pos.y_mm, body.pos.z_mm, 200, 1000);
        const bool near_floor = (fl > kFloorNotFoundMm / 2) && ((body.pos.y_mm - fl) <= 650LL);
        if (near_floor && env.over_sediment_floor && (input.sprint || input.jump_or_kick)) {
            // Raises underwater exponential fog density from 0.08 (5243) to 1.85 (121242)
            body.silt_turbidity_q16 = 121'242;
            body.silt_plume_triggered = true;
        }
    } else {
        body.pulmonary_o2_ms = std::min<std::int32_t>(45'000, body.pulmonary_o2_ms + dt_ms * 4);
    }

    // Silt settles gradually over 25,000 ticks (~4.64 Q16/ms)
    if (body.silt_turbidity_q16 > 0 && !body.silt_plume_triggered) {
        const std::int32_t settle = std::max<std::int32_t>(1, (116'000 * dt_ms) / 25'000);
        body.silt_turbidity_q16 = std::max<std::int32_t>(0, body.silt_turbidity_q16 - settle);
    }

    // 4. Displacement with independent X/Z sliding + 450 mm step-up + Mantle vaulting
    std::int64_t vx = math::mul_q16(speed_mm_s, input.wish_dir_x_q16);
    std::int64_t vy = math::mul_q16(speed_mm_s, input.wish_dir_y_q16);
    std::int64_t vz = math::mul_q16(speed_mm_s, input.wish_dir_z_q16);

    if (body.mode == LocomotionMode::Swim || body.mode == LocomotionMode::SubmergedDive) {
        vx += env.water_current_mm_s.x;
        vz += env.water_current_mm_s.z;
    }

    const std::int64_t dx = (vx * dt_ms) / 1000LL;
    const std::int64_t dy = (vy * dt_ms) / 1000LL;
    const std::int64_t dz = (vz * dt_ms) / 1000LL;

    if (body.mode == LocomotionMode::Fly) {
        body.pos.x_mm += dx;
        body.pos.y_mm += dy;
        body.pos.z_mm += dz;
        body.vel_mm_s = Vec3Mm{vx, vy, vz};
        body.grounded = false;
        return;
    }

    auto try_horizontal_axis = [&](std::int64_t& coord, std::int64_t delta, bool is_x) {
        if (delta == 0) return;
        const std::int64_t nx = is_x ? (body.pos.x_mm + delta) : body.pos.x_mm;
        const std::int64_t nz = is_x ? body.pos.z_mm : (body.pos.z_mm + delta);
        if (has_clearance(sdf_mm_fn, Vec3Mm{nx, body.pos.y_mm, nz}, body.height_mm, body.radius_mm)) {
            coord += delta;
            return;
        }
        // Step-up check up to 450 mm (§11.1)
        const std::int64_t fl = find_floor_y_mm(sdf_mm_fn, nx, body.pos.y_mm, nz, 450, 100);
        if (fl > kFloorNotFoundMm / 2 && fl >= body.pos.y_mm && (fl - body.pos.y_mm) <= 450LL &&
            has_clearance(sdf_mm_fn, Vec3Mm{nx, fl, nz}, body.height_mm, body.radius_mm))
        {
            coord += delta;
            body.pos.y_mm = fl;
            body.grounded = true;
            return;
        }
        // Mantle check while climbing if ledge <= 1350 mm above feet (§11.1)
        if (body.mode == LocomotionMode::Climb) {
            const std::int64_t ledge = find_floor_y_mm(sdf_mm_fn, nx, body.pos.y_mm, nz, 1350, 50);
            if (ledge > kFloorNotFoundMm / 2 && ledge > body.pos.y_mm && (ledge - body.pos.y_mm) <= 1350LL &&
                has_clearance(sdf_mm_fn, Vec3Mm{nx, ledge, nz}, 1200, body.radius_mm))
            {
                coord += delta;
                body.pos.y_mm = ledge;
                body.mode = LocomotionMode::Stand;
                body.mantled_this_step = true;
                body.grounded = true;
            }
        }
    };

    try_horizontal_axis(body.pos.x_mm, dx, true);
    try_horizontal_axis(body.pos.z_mm, dz, false);

    // 5. Vertical kinematics
    if (body.mode == LocomotionMode::Climb) {
        const std::int64_t next_y = body.pos.y_mm + dy;
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, next_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
            body.pos.y_mm = next_y;
        }
        body.grounded = false;
    } else if (body.mode == LocomotionMode::Swim) {
        // Archimedes buoyancy holds eye +280 mm above water_y_mm (§11.1)
        const std::int64_t target_feet = env.water_y_mm + 280LL - body.eye_offset_mm;
        const std::int64_t diff = target_feet - body.pos.y_mm;
        const std::int64_t step_y = std::clamp<std::int64_t>(diff, -120LL, 120LL);
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, body.pos.y_mm + step_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
            body.pos.y_mm += step_y;
        }
        body.grounded = false;
    } else if (body.mode == LocomotionMode::SubmergedDive) {
        const std::int64_t next_y = body.pos.y_mm + dy;
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, next_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
            body.pos.y_mm = next_y;
        }
        body.grounded = false;
    } else {
        // Gravity + authoritative floor snap (initialized strictly to INT64_MIN/2)
        if (body.grounded && input.jump_or_kick && body.mode == LocomotionMode::Stand) {
            body.vel_mm_s.y = 4800;
            body.grounded = false;
        } else {
            body.vel_mm_s.y = std::max<std::int64_t>(-22'000LL, body.vel_mm_s.y - (9'810LL * dt_ms) / 1000LL);
        }
        const std::int64_t cand_y = body.pos.y_mm + (body.vel_mm_s.y * dt_ms) / 1000LL;
        const std::int64_t fl = find_floor_y_mm(sdf_mm_fn, body.pos.x_mm, body.pos.y_mm, body.pos.z_mm, 450, 2400);
        if (fl > kFloorNotFoundMm / 2 && cand_y <= fl && body.vel_mm_s.y <= 0) {
            body.pos.y_mm = fl;
            body.vel_mm_s.y = 0;
            body.grounded = true;
        } else {
            if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, cand_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
                body.pos.y_mm = cand_y;
            } else {
                body.vel_mm_s.y = 0;
            }
            body.grounded = false;
        }
    }

    body.vel_mm_s.x = vx;
    body.vel_mm_s.z = vz;
}

void PhysicsWorld::step_combat_swing(CombatSwingState& state, WorldTime now, bool trigger_swing) noexcept {
    if (state.phase == CombatPhase::Idle) {
        if (trigger_swing) {
            state.phase = CombatPhase::Windup;
            state.phase_start = now;
        }
        return;
    }
    const std::int64_t elapsed = now.ticks - state.phase_start.ticks;
    if (state.phase == CombatPhase::Windup && elapsed >= state.windup_ms) {
        state.phase = CombatPhase::ActiveArc;
        state.phase_start = now;
    } else if (state.phase == CombatPhase::ActiveArc && elapsed >= state.active_ms) {
        state.phase = CombatPhase::Recovery;
        state.phase_start = now;
    } else if (state.phase == CombatPhase::Recovery && elapsed >= state.recovery_ms) {
        state.phase = CombatPhase::Idle;
    }
}

EcholocationProbeResult PhysicsWorld::survey_hammer_echolocation_probe(
    Vec3Mm origin_mm,
    Vec3Mm dir_q16,
    const SdfMmFn& sdf_mm_fn,
    std::int64_t max_range_mm)
{
    EcholocationProbeResult res{};
    if (!sdf_mm_fn) return res;

    // 1. March through open void (d < 0) to locate first solid rock face (d >= 0)
    std::int64_t dist = 0;
    bool hit = false;
    while (dist < max_range_mm) {
        const Vec3Mm p{
            origin_mm.x + math::mul_q16(dir_q16.x, dist),
            origin_mm.y + math::mul_q16(dir_q16.y, dist),
            origin_mm.z + math::mul_q16(dir_q16.z, dist)
        };
        const std::int64_t d = sdf_mm_fn(p);
        if (d >= 0) {
            hit = true;
            break;
        }
        dist += std::max<std::int64_t>(80LL, -d);
    }

    res.hit_surface = hit;
    res.distance_mm = dist;
    if (!hit) return res;

    // 2. Probe behind the rock face up to 2,200 mm to detect SecretHollowVault / adjacent cave (< 1.8 m) (§11.2, §14.1)
    for (std::int64_t thick = 100; thick <= 2200; thick += 100) {
        const std::int64_t total = dist + thick;
        const Vec3Mm pb{
            origin_mm.x + math::mul_q16(dir_q16.x, total),
            origin_mm.y + math::mul_q16(dir_q16.y, total),
            origin_mm.z + math::mul_q16(dir_q16.z, total)
        };
        if (sdf_mm_fn(pb) < 0) {
            res.hollow_behind_wall = (thick < 1800);
            res.wall_thickness_mm = thick;
            if (res.hollow_behind_wall) {
                res.drumminess_pitch_ratio = std::max(0.42f, static_cast<float>(thick) / 1800.0f);
            }
            break;
        }
    }
    return res;
}

} // namespace islwe::physics
