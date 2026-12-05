#include "islwe/physics/physics.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cstdlib>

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

void PhysicsWorld::step_rigid_bodies_and_constraints(
    std::span<RigidBodyMm> bodies,
    std::span<XpbdDistanceConstraintMm> constraints,
    const SdfMmFn& sdf_mm_fn,
    std::int32_t dt_ms,
    Vec3Mm flood_vel_mm_s,
    std::int64_t water_y_mm)
{
    if (dt_ms <= 0 || bodies.empty()) return;

    // Substep in integer microseconds for stiff XPBD cables & drift-free vertical box stacking
    constexpr int kSubsteps = 4;
    const std::int64_t sub_us = std::max<std::int64_t>(250LL, (static_cast<std::int64_t>(dt_ms) * 1000LL) / kSubsteps);

    auto is_dynamic = [](const RigidBodyMm& b) noexcept -> bool {
        return !b.kinematic && b.mass_g > 0;
    };

    auto eval_sdf_grad_q16 = [&](Vec3Mm p) -> Vec3Mm {
        constexpr std::int64_t eps = 25;
        const std::int64_t dx = sdf_mm_fn(Vec3Mm{p.x + eps, p.y, p.z}) - sdf_mm_fn(Vec3Mm{p.x - eps, p.y, p.z});
        const std::int64_t dy = sdf_mm_fn(Vec3Mm{p.x, p.y + eps, p.z}) - sdf_mm_fn(Vec3Mm{p.x, p.y - eps, p.z});
        const std::int64_t dz = sdf_mm_fn(Vec3Mm{p.x, p.y, p.z + eps}) - sdf_mm_fn(Vec3Mm{p.x, p.y, p.z - eps});
        const std::uint64_t len2 = static_cast<std::uint64_t>(dx * dx + dy * dy + dz * dz);
        const std::int64_t len = static_cast<std::int64_t>(isqrt64(len2));
        if (len <= 0) return Vec3Mm{0, 65536, 0};
        // Normal points into open void (-grad SDF, since SDF < 0 in open air and >= 0 in solid rock)
        return Vec3Mm{
            (-dx * 65536LL) / len,
            (-dy * 65536LL) / len,
            (-dz * 65536LL) / len
        };
    };

    for (auto& c : constraints) c.tension_mN = 0;

    for (int sub = 0; sub < kSubsteps; ++sub) {
        // 1. Symplectic Euler velocity update (gravity + Archimedes buoyancy + quadratic flood drag) & XPBD prediction
        for (auto& b : bodies) {
            b.prev_pos_mm = b.pos_mm;
            if (!is_dynamic(b)) {
                b.vel_mm_s = Vec3Mm{};
                continue;
            }
            b.grounded = false;

            // Gravity: -9,810 mm/s^2
            std::int64_t acc_x = 0;
            std::int64_t acc_y = -9'810LL;
            std::int64_t acc_z = 0;

            const std::int64_t hy = (b.shape == RigidShapeKind::Sphere) ? b.half_extents_mm.x : b.half_extents_mm.y;
            const std::int64_t bot_y = b.pos_mm.y - hy;
            const bool in_water = (water_y_mm > kFloorNotFoundMm / 2) && (bot_y < water_y_mm);
            if (in_water) {
                const std::int64_t span_y = std::max<std::int64_t>(2LL, hy * 2LL);
                const std::int64_t sub_mm = std::clamp<std::int64_t>(water_y_mm - bot_y, 0LL, span_y);
                // Displaced water volume (mL == g of water) for box/sphere
                const std::int64_t hx = b.half_extents_mm.x;
                const std::int64_t hz = (b.shape == RigidShapeKind::Sphere) ? hx : b.half_extents_mm.z;
                // Full box volume in mL = (2*hx * 2*hy * 2*hz) / 1000 mm^3/mL
                const std::int64_t full_vol_mL = std::max<std::int64_t>(1LL, (8LL * hx * hy * hz) / 1000LL);
                const std::int64_t disp_g = (full_vol_mL * sub_mm) / span_y;
                acc_y += (disp_g * 9'810LL) / std::max<std::int64_t>(1, b.mass_g);

                // Quadratic hydrodynamic drag F_mN = (55 * A_eff_cm2 * |dv| * dv) / 1,000,000 -> a_mm_s2 = F_mN * 1000 / mass_g
                const std::int64_t dvx = flood_vel_mm_s.x - b.vel_mm_s.x;
                const std::int64_t dvy = flood_vel_mm_s.y - b.vel_mm_s.y;
                const std::int64_t dvz = flood_vel_mm_s.z - b.vel_mm_s.z;
                const std::int64_t spd = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dvx * dvx + dvy * dvy + dvz * dvz)));
                if (spd > 0 && b.cross_section_cm2 > 0) {
                    const std::int64_t a_eff = std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(b.cross_section_cm2) * sub_mm) / span_y);
                    const std::int64_t drag_k = (55LL * a_eff * spd) / std::max<std::int64_t>(1LL, static_cast<std::int64_t>(b.mass_g) * 1000LL);
                    acc_x += drag_k * dvx;
                    acc_y += drag_k * dvy;
                    acc_z += drag_k * dvz;
                }
            } else if (flood_vel_mm_s.x != 0 || flood_vel_mm_s.y != 0 || flood_vel_mm_s.z != 0) {
                // Direct surge impulse when caller supplies active local flood velocity
                const std::int64_t dvx = flood_vel_mm_s.x - b.vel_mm_s.x;
                const std::int64_t dvz = flood_vel_mm_s.z - b.vel_mm_s.z;
                const std::int64_t spd = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dvx * dvx + dvz * dvz)));
                if (spd > 0 && b.cross_section_cm2 > 0) {
                    const std::int64_t drag_k = (55LL * static_cast<std::int64_t>(b.cross_section_cm2) * spd) /
                                                std::max<std::int64_t>(1LL, static_cast<std::int64_t>(b.mass_g) * 1000LL);
                    acc_x += drag_k * dvx;
                    acc_z += drag_k * dvz;
                }
            }

            b.vel_mm_s.x = std::clamp<std::int64_t>(b.vel_mm_s.x + (acc_x * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);
            b.vel_mm_s.y = std::clamp<std::int64_t>(b.vel_mm_s.y + (acc_y * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);
            b.vel_mm_s.z = std::clamp<std::int64_t>(b.vel_mm_s.z + (acc_z * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);

            b.pos_mm.x += (b.vel_mm_s.x * sub_us) / 1'000'000LL;
            b.pos_mm.y += (b.vel_mm_s.y * sub_us) / 1'000'000LL;
            b.pos_mm.z += (b.vel_mm_s.z * sub_us) / 1'000'000LL;
        }

        // 2. XPBD Distance Constraints + SDF Terrain Contact + Multi-Body Stacking Gauss-Seidel Solver
        for (int iter = 0; iter < 6; ++iter) {
            // 2a. XPBD rope/cable/strut distance constraints
            for (auto& c : constraints) {
                if (c.body_a >= bodies.size()) continue;
                auto& a = bodies[c.body_a];
                Vec3Mm pb = c.world_anchor_mm;
                RigidBodyMm* b_ptr = nullptr;
                if (!c.anchor_to_world) {
                    if (c.body_b >= bodies.size() || c.body_b == c.body_a) continue;
                    b_ptr = &bodies[c.body_b];
                    pb = b_ptr->pos_mm;
                }

                const std::int64_t dx = a.pos_mm.x - pb.x;
                const std::int64_t dy = a.pos_mm.y - pb.y;
                const std::int64_t dz = a.pos_mm.z - pb.z;
                const std::int64_t dist = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dy * dy + dz * dz)));
                if (dist <= 0) continue;

                const std::int64_t C_mm = dist - static_cast<std::int64_t>(c.rest_length_mm);
                if (c.unilateral_rope && C_mm <= 0) continue; // Rope is slack
                if (C_mm == 0) continue;

                // Scaled inverse masses in 1e9 / gram units for high-precision integer projection
                const std::int64_t wa = is_dynamic(a) ? std::max<std::int64_t>(1LL, 1'000'000'000LL / a.mass_g) : 0LL;
                const std::int64_t wb = (b_ptr && is_dynamic(*b_ptr)) ? std::max<std::int64_t>(1LL, 1'000'000'000LL / b_ptr->mass_g) : 0LL;
                if (wa + wb <= 0) continue;

                // XPBD compliance term alpha_tilde in matching units:
                // compliance_mm_per_kN [mm / 1e6 mN] / dt^2 [s^2] -> scaled by 1e9
                std::int64_t alpha_tilde = 0;
                if (c.compliance_mm_per_kN > 0) {
                    const std::int64_t dt2_ms2 = std::max<std::int64_t>(1LL, (sub_us * sub_us) / 1'000'000LL);
                    alpha_tilde = (static_cast<std::int64_t>(c.compliance_mm_per_kN) * 1'000'000LL) / dt2_ms2;
                }

                const std::int64_t denom = wa + wb + alpha_tilde;
                const std::int64_t corr_a_mm = (C_mm * wa) / denom;
                const std::int64_t corr_b_mm = (C_mm * wb) / denom;

                if (wa > 0) {
                    a.pos_mm.x -= (dx * corr_a_mm) / dist;
                    a.pos_mm.y -= (dy * corr_a_mm) / dist;
                    a.pos_mm.z -= (dz * corr_a_mm) / dist;
                }
                if (wb > 0 && b_ptr) {
                    b_ptr->pos_mm.x += (dx * corr_b_mm) / dist;
                    b_ptr->pos_mm.y += (dy * corr_b_mm) / dist;
                    b_ptr->pos_mm.z += (dz * corr_b_mm) / dist;
                }

                // Estimate tension in mN from projected impulse: F_mN ~= m_eff_g * |corr_mm| * 1e9 / sub_us^2
                const std::int64_t abs_C = (C_mm < 0) ? -C_mm : C_mm;
                const std::int64_t eff_mass_g = std::max<std::int64_t>(1LL, 1'000'000'000LL / denom);
                const WideInt128 t_num = wide_mul_u64(static_cast<std::uint64_t>(eff_mass_g * abs_C), 1'000'000'000ull);
                const std::uint64_t t_den = std::max<std::uint64_t>(1ull, static_cast<std::uint64_t>(sub_us * sub_us));
                const std::int64_t t_est = static_cast<std::int64_t>(wide_div_u(t_num, wide_from_u64(t_den)).lo);
                c.tension_mN = std::max(c.tension_mN, t_est);
            }

            // 2b. SDF rock collision resolution (floor + walls + ceiling)
            if (sdf_mm_fn) {
                for (auto& b : bodies) {
                    if (!is_dynamic(b)) continue;
                    const std::int64_t rx = b.half_extents_mm.x;
                    const std::int64_t ry = (b.shape == RigidShapeKind::Sphere) ? rx : b.half_extents_mm.y;
                    const std::int64_t rz = (b.shape == RigidShapeKind::Sphere) ? rx : b.half_extents_mm.z;

                    // Bottom support check first for crisp millimetre floor resting
                    const std::int64_t d_bot = sdf_mm_fn(Vec3Mm{b.pos_mm.x, b.pos_mm.y - ry, b.pos_mm.z});
                    if (d_bot > 0) {
                        const Vec3Mm n = eval_sdf_grad_q16(Vec3Mm{b.pos_mm.x, b.pos_mm.y - ry, b.pos_mm.z});
                        if (n.y > 36'000) { // Walkable/supportive rock floor
                            b.pos_mm.y += d_bot;
                            b.grounded = true;
                            // Coulomb friction damps horizontal slip proportional to normal penetration
                            const std::int64_t dx_slip = b.pos_mm.x - b.prev_pos_mm.x;
                            const std::int64_t dz_slip = b.pos_mm.z - b.prev_pos_mm.z;
                            b.pos_mm.x -= math::mul_q16(dx_slip, b.friction_u16);
                            b.pos_mm.z -= math::mul_q16(dz_slip, b.friction_u16);
                        } else {
                            b.pos_mm.x += math::mul_q16(n.x, d_bot);
                            b.pos_mm.y += math::mul_q16(n.y, d_bot);
                            b.pos_mm.z += math::mul_q16(n.z, d_bot);
                        }
                    }

                    // Lateral & crown SDF clearance
                    const std::int64_t rad_lat = std::min(rx, rz);
                    const std::int64_t d_ctr = sdf_mm_fn(b.pos_mm) + rad_lat;
                    if (d_ctr > 0) {
                        const Vec3Mm n = eval_sdf_grad_q16(b.pos_mm);
                        b.pos_mm.x += math::mul_q16(n.x, d_ctr);
                        b.pos_mm.y += math::mul_q16(n.y, d_ctr);
                        b.pos_mm.z += math::mul_q16(n.z, d_ctr);
                        if (n.y > 40'000) b.grounded = true;
                    }
                }
            }

            // 2c. Pairwise multi-body contact & vertical stacking resolution
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                for (std::size_t j = i + 1; j < bodies.size(); ++j) {
                    auto& a = bodies[i];
                    auto& b = bodies[j];
                    const bool dyn_a = is_dynamic(a);
                    const bool dyn_b = is_dynamic(b);
                    if (!dyn_a && !dyn_b) continue;

                    if (a.shape == RigidShapeKind::Sphere && b.shape == RigidShapeKind::Sphere) {
                        const std::int64_t r_sum = static_cast<std::int64_t>(a.half_extents_mm.x) + b.half_extents_mm.x;
                        const std::int64_t dx = b.pos_mm.x - a.pos_mm.x;
                        const std::int64_t dy = b.pos_mm.y - a.pos_mm.y;
                        const std::int64_t dz = b.pos_mm.z - a.pos_mm.z;
                        const std::int64_t d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 >= r_sum * r_sum) continue;
                        const std::int64_t dist = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(d2)));
                        const std::int64_t pen = r_sum - dist;
                        const Vec3Mm n_q16 = (dist > 0)
                            ? Vec3Mm{(dx * 65536LL) / dist, (dy * 65536LL) / dist, (dz * 65536LL) / dist}
                            : Vec3Mm{0, 65536, 0};
                        const std::int64_t wa = dyn_a ? std::max<std::int64_t>(1LL, 1'000'000LL / a.mass_g) : 0LL;
                        const std::int64_t wb = dyn_b ? std::max<std::int64_t>(1LL, 1'000'000LL / b.mass_g) : 0LL;
                        const std::int64_t pa = (pen * wa) / (wa + wb);
                        const std::int64_t pb_pen = pen - pa;
                        if (dyn_a) {
                            a.pos_mm.x -= math::mul_q16(n_q16.x, pa);
                            a.pos_mm.y -= math::mul_q16(n_q16.y, pa);
                            a.pos_mm.z -= math::mul_q16(n_q16.z, pa);
                        }
                        if (dyn_b) {
                            b.pos_mm.x += math::mul_q16(n_q16.x, pb_pen);
                            b.pos_mm.y += math::mul_q16(n_q16.y, pb_pen);
                            b.pos_mm.z += math::mul_q16(n_q16.z, pb_pen);
                        }
                        if (n_q16.y > 40'000 && a.grounded) b.grounded = true;
                        if (n_q16.y < -40'000 && b.grounded) a.grounded = true;
                    } else {
                        // AABB minimum-translation-vector manifold (supports Box-Box & Box-Sphere stacking)
                        const Vec3Mm ha = (a.shape == RigidShapeKind::Sphere)
                            ? Vec3Mm{a.half_extents_mm.x, a.half_extents_mm.x, a.half_extents_mm.x}
                            : a.half_extents_mm;
                        const Vec3Mm hb = (b.shape == RigidShapeKind::Sphere)
                            ? Vec3Mm{b.half_extents_mm.x, b.half_extents_mm.x, b.half_extents_mm.x}
                            : b.half_extents_mm;

                        const std::int64_t dx = b.pos_mm.x - a.pos_mm.x;
                        const std::int64_t dy = b.pos_mm.y - a.pos_mm.y;
                        const std::int64_t dz = b.pos_mm.z - a.pos_mm.z;
                        const std::int64_t ox = (ha.x + hb.x) - std::llabs(dx);
                        const std::int64_t oy = (ha.y + hb.y) - std::llabs(dy);
                        const std::int64_t oz = (ha.z + hb.z) - std::llabs(dz);
                        if (ox <= 0 || oy <= 0 || oz <= 0) continue;

                        std::int64_t wa = dyn_a ? std::max<std::int64_t>(1LL, 1'000'000LL / a.mass_g) : 0LL;
                        std::int64_t wb = dyn_b ? std::max<std::int64_t>(1LL, 1'000'000LL / b.mass_g) : 0LL;
                        // Shock propagation for drift-free vertical stacking: grounded lower block acts as firm support!
                        if (oy <= ox && oy <= oz) {
                            if (dy >= 0 && a.grounded && dyn_b) wa = 0;
                            else if (dy < 0 && b.grounded && dyn_a) wb = 0;
                        }
                        if (wa + wb <= 0) {
                            wa = dyn_a ? 1 : 0;
                            wb = dyn_b ? 1 : 0;
                        }

                        if (oy <= ox && oy <= oz) {
                            const std::int64_t sgn = (dy >= 0) ? 1LL : -1LL;
                            const std::int64_t pa = (oy * wa) / (wa + wb);
                            const std::int64_t pb_pen = oy - pa;
                            if (dyn_a) a.pos_mm.y -= sgn * pa;
                            if (dyn_b) b.pos_mm.y += sgn * pb_pen;
                            if (dy >= 0 && a.grounded) b.grounded = true;
                            if (dy < 0 && b.grounded)  a.grounded = true;
                        } else if (ox <= oz) {
                            const std::int64_t sgn = (dx >= 0) ? 1LL : -1LL;
                            const std::int64_t pa = (ox * wa) / (wa + wb);
                            const std::int64_t pb_pen = ox - pa;
                            if (dyn_a) a.pos_mm.x -= sgn * pa;
                            if (dyn_b) b.pos_mm.x += sgn * pb_pen;
                        } else {
                            const std::int64_t sgn = (dz >= 0) ? 1LL : -1LL;
                            const std::int64_t pa = (oz * wa) / (wa + wb);
                            const std::int64_t pb_pen = oz - pa;
                            if (dyn_a) a.pos_mm.z -= sgn * pa;
                            if (dyn_b) b.pos_mm.z += sgn * pb_pen;
                        }
                    }
                }
            }
        }

        // 3. XPBD velocity update + restitution bounce & resting sleep clamp
        for (auto& b : bodies) {
            if (!is_dynamic(b)) continue;
            const std::int64_t pre_vy = b.vel_mm_s.y;
            b.vel_mm_s.x = ((b.pos_mm.x - b.prev_pos_mm.x) * 1'000'000LL) / sub_us;
            b.vel_mm_s.y = ((b.pos_mm.y - b.prev_pos_mm.y) * 1'000'000LL) / sub_us;
            b.vel_mm_s.z = ((b.pos_mm.z - b.prev_pos_mm.z) * 1'000'000LL) / sub_us;

            if (b.grounded) {
                if (pre_vy < -1'200LL && b.restitution_u16 > 0) {
                    b.vel_mm_s.y = std::max<std::int64_t>(b.vel_mm_s.y, math::mul_q16(-pre_vy, b.restitution_u16));
                } else if (b.vel_mm_s.y < 0) {
                    b.vel_mm_s.y = 0;
                }
                if (std::llabs(b.vel_mm_s.x) < 15LL && std::llabs(b.vel_mm_s.y) < 15LL && std::llabs(b.vel_mm_s.z) < 15LL) {
                    b.vel_mm_s = Vec3Mm{};
                    b.sleeping = true;
                } else {
                    b.sleeping = false;
                }
            } else {
                b.sleeping = false;
            }
        }
    }
}

} // namespace islwe::physics
