#include "islwe/physics/physics.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>

namespace islwe::physics {

namespace {

inline constexpr std::int64_t kFloorNotFoundMm = std::numeric_limits<std::int64_t>::min() / 2;

inline bool has_clearance(const PhysicsWorld::SdfMmFn& sdf, Vec3Mm feet_mm, std::int32_t height_mm,
                          std::int32_t radius_mm) {
    if (!sdf) return true;
    // Check ankles, waist, and crown inside open void (sdf >= +radius_mm/2, §7.2)
    const std::int64_t d_low = sdf(Vec3Mm{feet_mm.x, feet_mm.y + 350, feet_mm.z});
    const std::int64_t d_mid = sdf(Vec3Mm{feet_mm.x, feet_mm.y + height_mm / 2, feet_mm.z});
    const std::int64_t d_head = sdf(Vec3Mm{feet_mm.x, feet_mm.y + height_mm - 120, feet_mm.z});
    const std::int64_t margin = radius_mm / 2;
    return (d_low >= margin) && (d_mid >= margin) && (d_head >= margin);
}

// Room for somebody who gets up to `height_mm`. Between its waist and its crown has_clearance() does not feel a plate
// of 70 mm, such as a hand wheel, so that place is asked as well.
inline bool can_get_up(const PhysicsWorld::SdfMmFn& sdf, Vec3Mm feet_mm, std::int32_t height_mm,
                       std::int32_t radius_mm) {
    if (!has_clearance(sdf, feet_mm, height_mm, radius_mm)) return false;
    return !sdf || sdf(Vec3Mm{feet_mm.x, feet_mm.y + (3 * height_mm) / 4 - 60, feet_mm.z}) >= radius_mm / 2;
}

inline std::int64_t find_floor_y_mm(const PhysicsWorld::SdfMmFn& sdf, std::int64_t x, std::int64_t ref_y,
                                    std::int64_t z, std::int64_t max_up_mm, std::int64_t max_down_mm) {
    if (!sdf) return kFloorNotFoundMm;
    constexpr std::int64_t kSampleMm = 50LL;
    constexpr std::int64_t kMaxSkippedSamples = 6LL;
    // Start 50 mm above max_up_mm in open void (d > 0) so floors right at ref_y + max_up_mm are detected
    std::int64_t prev_y = ref_y + max_up_mm + kSampleMm;
    std::int64_t prev_d = sdf(Vec3Mm{x, prev_y, z});
    const std::int64_t last_y = prev_y - ((max_up_mm + kSampleMm + max_down_mm) / kSampleMm) * kSampleMm;
    while (prev_y > last_y) {
        // The next rock is at least half the distance away, so the samples before that are void and need no question
        const std::int64_t samples = std::clamp<std::int64_t>(prev_d / (2LL * kSampleMm), 1LL, kMaxSkippedSamples);
        const std::int64_t y = std::max(last_y, prev_y - samples * kSampleMm);
        const std::int64_t cur_d = sdf(Vec3Mm{x, y, z});
        if (prev_d > 0 && cur_d <= 0) {
            // Halve down to the millimetre: an interpolated height would depend on ref_y, and a body that stands on
            // it would move up and down for ever.
            std::int64_t rock_y = y;
            std::int64_t void_y = prev_y;
            const auto ask = [&](std::int64_t at_y) {
                if (at_y > rock_y && at_y < void_y) (sdf(Vec3Mm{x, at_y, z}) <= 0 ? rock_y : void_y) = at_y;
            };
            // A straight line between the two distances mostly meets the surface within 2 mm: ask on both sides first
            const std::int64_t line_y = y - (cur_d * (prev_y - y)) / (prev_d - cur_d);
            ask(line_y);
            ask(rock_y == line_y ? line_y + 2LL : line_y - 2LL);
            while (void_y - rock_y > 1LL)
                ask(rock_y + (void_y - rock_y) / 2LL);
            if (rock_y <= ref_y + max_up_mm) return rock_y;
        }
        prev_y = y;
        prev_d = cur_d;
    }
    return kFloorNotFoundMm;
}

} // namespace

void PhysicsWorld::move_character(CharacterBody& body, const MoveInput& input, const EnvironmentProbe& env,
                                  const SdfMmFn& sdf_mm_fn, std::int32_t dt_ms) {
    ScopedDeterministicFp fp_guard;
    if (dt_ms <= 0) return;
    const std::int64_t dt_ticks = static_cast<std::int64_t>(dt_ms) * kTicksPerMillisecond;
    body.mantled_this_step = false;
    body.silt_plume_triggered = false;
    body.impact_speed_mm_s = 0;

    // 0. Continue multi-tick smooth Mantle vaulting toward verified full-standing ledge (§12.1, AP5-B16)
    if (body.mantling) {
        body.push_mm_s = Vec3Mm{};
        body.mantle_elapsed_ticks += static_cast<std::int32_t>(dt_ticks);
        const std::int32_t dur = std::max<std::int32_t>(1, body.mantle_duration_ticks);
        if (body.mantle_elapsed_ticks >= dur) {
            body.pos.x_mm = body.mantle_target_mm.x;
            body.pos.y_mm = body.mantle_target_mm.y;
            body.pos.z_mm = body.mantle_target_mm.z;
            body.vel_mm_s = Vec3Mm{};
            body.mantling = false;
            body.mantled_this_step = true;
            body.mode = LocomotionMode::Stand;
            body.height_mm = 1800;
            body.eye_offset_mm = 1720;
            body.breathing_gas_zone = 1;
            body.grounded = true;
        } else {
            // Smooth two-phase vault: rise vertically in first half, pull forward onto ledge in second half
            const std::int64_t half = std::max<std::int64_t>(1LL, dur / 2);
            const std::int64_t y_num = std::min<std::int64_t>(body.mantle_elapsed_ticks, half);
            const std::int64_t xz_num = std::max<std::int64_t>(0LL, body.mantle_elapsed_ticks - half);
            const std::int64_t xz_den = std::max<std::int64_t>(1LL, dur - half);
            body.pos.y_mm =
                body.mantle_start_mm.y + ((body.mantle_target_mm.y - body.mantle_start_mm.y) * y_num) / half;
            body.pos.x_mm =
                body.mantle_start_mm.x + ((body.mantle_target_mm.x - body.mantle_start_mm.x) * xz_num) / xz_den;
            body.pos.z_mm =
                body.mantle_start_mm.z + ((body.mantle_target_mm.z - body.mantle_start_mm.z) * xz_num) / xz_den;
            body.mode = LocomotionMode::Climb;
            body.grounded = false;
        }
        return;
    }

    const std::int64_t water_depth_mm =
        (env.water_y_mm > kFloorNotFoundMm / 2) ? (env.water_y_mm - body.pos.y_mm) : 0LL;
    const bool assisted_climb = env.near_ladder_or_rope || env.near_ladder || env.near_rope || env.near_hoist;
    const bool rough_rock_climb = (env.rock_mohs_q16 >= 196'608LL && env.wall_slope_deg >= 65 &&
                                   env.wall_slope_deg <= 92 && body.stamina_ticks > 0);

    // 1. Mode Selection & Clearance Validation (§12.1)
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
        // Swim buoyancy holds eyes +280 mm above water_y_mm with feet at water_y - 1200 mm (> 1150 mm, no oscillation)
        body.mode = LocomotionMode::Swim;
        body.height_mm = 1560;
        body.eye_offset_mm = 1480;
        body.breathing_gas_zone = 1;
    } else if (input.want_climb && (assisted_climb || rough_rock_climb)) {
        body.mode = LocomotionMode::Climb;
        body.height_mm = 1700;
        body.eye_offset_mm = 1550;
        body.breathing_gas_zone = 1;
    } else if (input.want_crawl) {
        body.mode = LocomotionMode::Crawl;
        body.height_mm = 680;
        body.eye_offset_mm = 520;
        body.breathing_gas_zone = 0; // Crawling samples Zone 0 (Floor Sump) directly. (§9.1, §12.1)
    } else if (input.want_crouch) {
        if (body.mode == LocomotionMode::Crawl &&
            !can_get_up(sdf_mm_fn, Vec3Mm{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm}, 1200, body.radius_mm)) {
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
        // Uncrouching / standing checks ceiling SDF clearance first (§12.1)
        const Vec3Mm feet{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm};
        const bool low = body.mode == LocomotionMode::Crawl || body.mode == LocomotionMode::Crouch;
        const auto fits = [&](std::int32_t height_mm) {
            return low && height_mm > body.height_mm ? can_get_up(sdf_mm_fn, feet, height_mm, body.radius_mm)
                                                     : has_clearance(sdf_mm_fn, feet, height_mm, body.radius_mm);
        };
        if (fits(1800)) {
            body.mode = LocomotionMode::Stand;
            body.height_mm = 1800;
            body.eye_offset_mm = 1720;
            body.breathing_gas_zone = 1;
        } else if (fits(1200)) {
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

    // 2. Determine target speed, stamina drain/regen (with 35.0 C hypothermia onset) & acoustic footstep level
    const bool moving_horiz = (input.wish_dir_x_q16 != 0 || input.wish_dir_z_q16 != 0);
    const bool can_sprint = input.sprint && (body.stamina_ticks > 24'000 || body.mode == LocomotionMode::Fly);
    std::int64_t speed_mm_s = 3200;
    body.footstep_db = 44;
    bool drained_stamina = false;
    switch (body.mode) {
    case LocomotionMode::Stand:
        speed_mm_s = can_sprint ? 5400 : 3200;
        body.footstep_db = can_sprint ? 54 : 44;
        if (can_sprint && moving_horiz) {
            body.stamina_ticks =
                std::max<std::int32_t>(0, body.stamina_ticks - static_cast<std::int32_t>((dt_ticks * 14) / 10));
            drained_stamina = true;
        }
        break;
    case LocomotionMode::Crouch:
        speed_mm_s = 1850;
        body.footstep_db = 32; // Exact -12 dB stealth relative to Stand 44 dB (§12.1, AP5-B17)
        break;
    case LocomotionMode::Crawl:
        speed_mm_s = 950;
        body.footstep_db = 26;
        break;
    case LocomotionMode::Climb:
        speed_mm_s = 1400;
        body.footstep_db = 38;
        if (!assisted_climb) {
            body.stamina_ticks = std::max<std::int32_t>(0, body.stamina_ticks - static_cast<std::int32_t>(dt_ticks));
            drained_stamina = true;
        }
        break;
    case LocomotionMode::Swim:
        speed_mm_s = 2200;
        body.footstep_db = 48;
        break;
    case LocomotionMode::SubmergedDive:
        speed_mm_s = can_sprint ? 2400 : 1550;
        body.footstep_db = 22;
        if (can_sprint && moving_horiz) {
            body.stamina_ticks = std::max<std::int32_t>(0, body.stamina_ticks - static_cast<std::int32_t>(dt_ticks));
            drained_stamina = true;
        }
        break;
    case LocomotionMode::Fly:
        speed_mm_s = input.sprint ? 14000 : 7500;
        body.footstep_db = 0;
        break;
    }
    if (!drained_stamina && body.mode != LocomotionMode::Fly) {
        // Hypothermia stamina regen penalty onset strictly at < 308,150 mK (35.0 C) (§12.1)
        const std::int64_t chill_pct = (env.body_temp_mK < 308'150) ? 62LL : 100LL;
        const std::int32_t regen_ticks =
            static_cast<std::int32_t>(std::max<std::int64_t>(1LL, (dt_ticks * 18LL * chill_pct) / 1000LL));
        body.stamina_ticks = std::min<std::int32_t>(1'200'000, body.stamina_ticks + regen_ticks);
    }

    // 3. Pulmonary O2 & Silt-Out Turbidity Plume (§12.1, AP5-A1, AP5-B8)
    if (body.mode == LocomotionMode::SubmergedDive) {
        if (env.in_sealed_air_bell && env.air_bell_o2_permille >= 140) {
            body.pulmonary_o2_ticks = 5'400'000;
        } else {
            body.pulmonary_o2_ticks =
                std::max<std::int32_t>(0, body.pulmonary_o2_ticks - static_cast<std::int32_t>(dt_ticks));
        }
        if (env.enable_silt_out) {
            const std::int64_t fl = find_floor_y_mm(sdf_mm_fn, body.pos.x_mm, body.pos.y_mm, body.pos.z_mm, 200, 1000);
            const bool near_floor = (fl > kFloorNotFoundMm / 2) && ((body.pos.y_mm - fl) <= 650LL);
            if (near_floor && env.over_sediment_floor && (input.sprint || input.jump_or_kick)) {
                // Raises underwater exponential fog density from 0.08 to 1.85 (121242 Q16)
                body.silt_turbidity_q16 = 121'242;
                body.silt_plume_triggered = true;
            }
        }
    } else {
        body.pulmonary_o2_ticks =
            std::min<std::int32_t>(5'400'000, body.pulmonary_o2_ticks + static_cast<std::int32_t>(dt_ticks * 4));
    }

    // Silt settles gradually over 3,000,000 ticks (25 s): 121,242 Q16 / 3,000,000 ticks
    if (body.silt_turbidity_q16 > 0 && !body.silt_plume_triggered) {
        const std::int32_t settle =
            static_cast<std::int32_t>(std::max<std::int64_t>(1LL, (121'242LL * dt_ticks + 1'500'000LL) / 3'000'000LL));
        body.silt_turbidity_q16 = std::max<std::int32_t>(0, body.silt_turbidity_q16 - settle);
    }

    // 4. Displacement with independent X/Z sliding + 450 mm step-up + smooth multi-tick Mantle vaulting
    const std::int64_t vx_target = math::mul_q16(speed_mm_s, input.wish_dir_x_q16);
    std::int64_t vy = math::mul_q16(speed_mm_s, input.wish_dir_y_q16);
    const std::int64_t vz_target = math::mul_q16(speed_mm_s, input.wish_dir_z_q16);

    std::int64_t vx = vx_target;
    std::int64_t vz = vz_target;
    // Friction changes the horizontal velocity by at most this much in one step
    const std::int64_t eff_mu_q16 = std::max<std::int64_t>(655LL, env.surface_friction_mu_q16);
    const std::int64_t a_max_mm_s2 = std::max<std::int64_t>(100LL, math::mul_q16(9'810LL, eff_mu_q16));
    const std::int64_t max_dv = std::max<std::int64_t>(1LL, (a_max_mm_s2 * static_cast<std::int64_t>(dt_ms)) / 1000LL);
    if (body.grounded &&
        (body.mode == LocomotionMode::Stand || body.mode == LocomotionMode::Crouch ||
         body.mode == LocomotionMode::Crawl) &&
        env.surface_friction_mu_q16 < 32'768) {
        // Coulomb kinetic friction limited horizontal acceleration/deceleration on low-friction ice (mu = 0.08, §5.2)
        const std::int64_t own_vx = body.vel_mm_s.x - body.push_mm_s.x;
        const std::int64_t own_vz = body.vel_mm_s.z - body.push_mm_s.z;
        const std::int64_t dvx = vx_target - own_vx;
        const std::int64_t dvz = vz_target - own_vz;
        const std::int64_t dv_mag =
            static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dvx * dvx + dvz * dvz)));
        if (dv_mag > max_dv) {
            vx = own_vx + (dvx * max_dv) / dv_mag;
            vz = own_vz + (dvz * max_dv) / dv_mag;
        }
    }
    // A push comes on top, and friction brakes it
    const std::int64_t push = static_cast<std::int64_t>(
        isqrt64(static_cast<std::uint64_t>(body.push_mm_s.x * body.push_mm_s.x + body.push_mm_s.z * body.push_mm_s.z)));
    if (push > 0) {
        const std::int64_t left = (body.mode == LocomotionMode::Fly) ? 0LL : std::max<std::int64_t>(0LL, push - max_dv);
        body.push_mm_s.x = (body.push_mm_s.x * left) / push;
        body.push_mm_s.z = (body.push_mm_s.z * left) / push;
        vx += body.push_mm_s.x;
        vz += body.push_mm_s.z;
    }

    if (body.mode == LocomotionMode::Swim || body.mode == LocomotionMode::SubmergedDive) {
        vx += env.water_current_mm_s.x;
        vz += env.water_current_mm_s.z;
    } else if (water_depth_mm > 150LL && (env.water_current_mm_s.x != 0 || env.water_current_mm_s.z != 0)) {
        // Shallow wading quadratic-scaled current push proportional to submergence depth
        const std::int64_t sub_permille = std::clamp<std::int64_t>((water_depth_mm * 1000LL) / 1150LL, 100LL, 1000LL);
        vx += (env.water_current_mm_s.x * sub_permille) / 1000LL;
        vz += (env.water_current_mm_s.z * sub_permille) / 1000LL;
    }

    const std::int64_t pre_x_mm = body.pos.x_mm;
    const std::int64_t pre_z_mm = body.pos.z_mm;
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

    bool stepped_up_this_step = false;
    auto try_horizontal_axis = [&](std::int64_t& coord, std::int64_t delta, bool is_x) {
        if (delta == 0 || body.mantling) return;
        const std::int64_t nx = is_x ? (body.pos.x_mm + delta) : body.pos.x_mm;
        const std::int64_t nz = is_x ? body.pos.z_mm : (body.pos.z_mm + delta);
        if (has_clearance(sdf_mm_fn, Vec3Mm{nx, body.pos.y_mm, nz}, body.height_mm, body.radius_mm)) {
            coord += delta;
            return;
        }
        // Step-up check up to 450 mm (§12.1): probe both center and capsule leading edge so stairs/arches up to 450 mm
        // are climbed smoothly instead of stalling against the riser face.
        const std::int64_t step_dir = (delta > 0) ? 1LL : -1LL;
        const std::int64_t lead_off = step_dir * (static_cast<std::int64_t>(body.radius_mm / 2) + 40LL);
        const std::int64_t lead_x = is_x ? (nx + lead_off) : nx;
        const std::int64_t lead_z = is_x ? nz : (nz + lead_off);
        const std::int64_t fl_c = find_floor_y_mm(sdf_mm_fn, nx, body.pos.y_mm, nz, 450, 100);
        const std::int64_t fl_l = find_floor_y_mm(sdf_mm_fn, lead_x, body.pos.y_mm, lead_z, 450, 100);
        const std::int64_t fl = std::max(fl_c, fl_l);
        if (fl > kFloorNotFoundMm / 2 && fl >= body.pos.y_mm && (fl - body.pos.y_mm) <= 450LL &&
            has_clearance(sdf_mm_fn, Vec3Mm{nx, fl, nz}, body.height_mm, body.radius_mm)) {
            coord += delta;
            body.pos.y_mm = fl;
            body.vel_mm_s.y = 0;
            body.grounded = true;
            stepped_up_this_step = true;
            return;
        }
        // Multi-tick smooth Mantle check while climbing/swimming if ledge <= 1350 mm AND full 1800 mm standing
        // clearance exists (§12.1, AP5-B16). Probe across capsule radius onto the ledge lip!
        if (body.mode == LocomotionMode::Climb || body.mode == LocomotionMode::Swim) {
            const std::int64_t probe_off = step_dir * (static_cast<std::int64_t>(body.radius_mm) + 60LL);
            const std::int64_t lx = is_x ? (nx + probe_off) : nx;
            const std::int64_t lz = is_x ? nz : (nz + probe_off);
            const std::int64_t ledge = find_floor_y_mm(sdf_mm_fn, lx, body.pos.y_mm, lz, 1350, 50);
            if (ledge > kFloorNotFoundMm / 2 && ledge > body.pos.y_mm && (ledge - body.pos.y_mm) <= 1350LL &&
                has_clearance(sdf_mm_fn, Vec3Mm{lx, ledge, lz}, 1800, body.radius_mm)) {
                body.mantle_start_mm = Vec3Mm{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm};
                body.mantle_target_mm = Vec3Mm{lx, ledge, lz};
                body.mantle_duration_ticks = 30'000;
                body.mantle_elapsed_ticks = dt_ms * static_cast<std::int32_t>(kTicksPerMillisecond);
                if (body.mantle_elapsed_ticks >= body.mantle_duration_ticks) {
                    body.pos.x_mm = lx;
                    body.pos.y_mm = ledge;
                    body.pos.z_mm = lz;
                    body.mode = LocomotionMode::Stand;
                    body.height_mm = 1800;
                    body.eye_offset_mm = 1720;
                    body.breathing_gas_zone = 1;
                    body.mantling = false;
                    body.mantled_this_step = true;
                    body.grounded = true;
                } else {
                    body.mantling = true;
                    const std::int64_t half = std::max<std::int64_t>(1LL, body.mantle_duration_ticks / 2);
                    const std::int64_t y_num = std::min<std::int64_t>(body.mantle_elapsed_ticks, half);
                    body.pos.y_mm =
                        body.mantle_start_mm.y + ((body.mantle_target_mm.y - body.mantle_start_mm.y) * y_num) / half;
                    body.grounded = false;
                }
            }
        }
    };

    try_horizontal_axis(body.pos.x_mm, dx, true);
    try_horizontal_axis(body.pos.z_mm, dz, false);
    if (body.mantling) {
        body.vel_mm_s = Vec3Mm{};
        return;
    }

    // 5. Vertical kinematics
    if (body.mode == LocomotionMode::Climb) {
        const std::int64_t next_y = body.pos.y_mm + dy;
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, next_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
            body.pos.y_mm = next_y;
        }
        body.vel_mm_s.y = vy;
        body.grounded = false;
    } else if (body.mode == LocomotionMode::Swim) {
        // Archimedes buoyancy holds eye +280 mm above water_y_mm with dt_ms-proportional step (§12.1, AP5-B6)
        const std::int64_t target_feet = env.water_y_mm + 280LL - body.eye_offset_mm;
        const std::int64_t diff = target_feet - body.pos.y_mm;
        const std::int64_t max_buoy_step =
            std::max<std::int64_t>(1LL, (2400LL * static_cast<std::int64_t>(dt_ms)) / 1000LL);
        const std::int64_t step_y = std::clamp<std::int64_t>(diff, -max_buoy_step, max_buoy_step);
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, body.pos.y_mm + step_y, body.pos.z_mm}, body.height_mm,
                          body.radius_mm)) {
            body.pos.y_mm += step_y;
        }
        body.vel_mm_s.y = (step_y * 1000LL) / dt_ms;
        body.grounded = false;
    } else if (body.mode == LocomotionMode::SubmergedDive) {
        const std::int64_t next_y = body.pos.y_mm + dy;
        if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, next_y, body.pos.z_mm}, body.height_mm, body.radius_mm)) {
            body.pos.y_mm = next_y;
        }
        body.vel_mm_s.y = vy;
        body.grounded = false;
    } else if (!stepped_up_this_step) {
        // Gravity + authoritative floor snap (initialized strictly to INT64_MIN/2)
        if (body.grounded && input.jump_or_kick && body.mode == LocomotionMode::Stand) {
            body.vel_mm_s.y = 4800;
            body.grounded = false;
        } else {
            // Hydrodynamic plunge drag when falling rapidly into shallow wading water
            if (water_depth_mm > 150LL && body.vel_mm_s.y < -2000LL) {
                const std::int64_t abs_vy = -body.vel_mm_s.y;
                const std::int64_t sub_permille =
                    std::clamp<std::int64_t>((water_depth_mm * 1000LL) / 1150LL, 100LL, 1000LL);
                const std::int64_t drag_dv = (650LL * sub_permille * abs_vy * abs_vy * dt_ms) / 1'000'000'000'000LL;
                body.vel_mm_s.y = std::min<std::int64_t>(0LL, body.vel_mm_s.y + drag_dv);
            }
            body.vel_mm_s.y = std::max<std::int64_t>(-22'000LL, body.vel_mm_s.y - (9'810LL * dt_ms) / 1000LL);
        }
        const std::int64_t cand_y = body.pos.y_mm + (body.vel_mm_s.y * dt_ms) / 1000LL;
        const std::int64_t search_down = std::max<std::int64_t>(2400LL, body.pos.y_mm - cand_y + 400LL);
        const std::int64_t fl =
            find_floor_y_mm(sdf_mm_fn, body.pos.x_mm, body.pos.y_mm, body.pos.z_mm, 450, search_down);
        if (fl > kFloorNotFoundMm / 2 && cand_y <= fl && body.vel_mm_s.y <= 0) {
            if (!body.grounded && body.vel_mm_s.y < -3200LL) {
                body.impact_speed_mm_s = -body.vel_mm_s.y;
            }
            body.pos.y_mm = fl;
            body.vel_mm_s.y = 0;
            body.grounded = true;
        } else {
            if (has_clearance(sdf_mm_fn, Vec3Mm{body.pos.x_mm, cand_y, body.pos.z_mm}, body.height_mm,
                              body.radius_mm)) {
                body.pos.y_mm = cand_y;
            } else {
                body.vel_mm_s.y = 0;
            }
            body.grounded = false;
        }
    }

    if (dx != 0 && body.pos.x_mm == pre_x_mm) vx = body.push_mm_s.x = 0;
    if (dz != 0 && body.pos.z_mm == pre_z_mm) vz = body.push_mm_s.z = 0;
    body.vel_mm_s.x = vx;
    body.vel_mm_s.z = vz;
}

void PhysicsWorld::push_character(CharacterBody& body, std::int64_t vx_mm_s, std::int64_t vz_mm_s) noexcept {
    body.push_mm_s.x += vx_mm_s;
    body.push_mm_s.z += vz_mm_s;
    body.vel_mm_s.x += vx_mm_s;
    body.vel_mm_s.z += vz_mm_s;
}

void PhysicsWorld::push_sideways_out_of_rock(CharacterBody& body, const SdfMmFn& sdf_mm_fn) {
    constexpr std::int64_t kStepMm = 450LL;
    const bool follows_floor =
        body.vel_mm_s.y <= 0 && (body.mode == LocomotionMode::Stand || body.mode == LocomotionMode::Crouch ||
                                 body.mode == LocomotionMode::Crawl);
    // The middle of the body where it will stand at (x, z). On a slope the next step moves it up or down, so the room
    // is compared at that height; otherwise two places could push the body to each other for ever.
    const auto middle_at = [&](std::int64_t x, std::int64_t z) -> Vec3Mm {
        if (!follows_floor) return Vec3Mm{x, body.pos.y_mm + (body.height_mm / 2LL), z};
        const std::int64_t fl = find_floor_y_mm(sdf_mm_fn, x, body.pos.y_mm, z, kStepMm, kStepMm);
        const std::int64_t feet_y = (fl > kFloorNotFoundMm / 2) ? fl : body.pos.y_mm;
        return Vec3Mm{x, feet_y + (body.height_mm / 2LL), z};
    };
    const Vec3Mm now{body.pos.x_mm, body.pos.y_mm + (body.height_mm / 2LL), body.pos.z_mm};
    const std::int64_t room_now_mm = sdf_mm_fn(now);
    if (room_now_mm >= body.radius_mm + kStepMm) return; // Enough room at every height it can stand at
    // A body on a floor stays at its height, which needs no search
    const bool on_floor = follows_floor && sdf_mm_fn(Vec3Mm{now.x, body.pos.y_mm + 1LL, now.z}) > 0 &&
                          sdf_mm_fn(Vec3Mm{now.x, body.pos.y_mm, now.z}) <= 0;
    const Vec3Mm mid = on_floor ? now : middle_at(body.pos.x_mm, body.pos.z_mm);
    const std::int64_t clearance_mm = on_floor ? room_now_mm : sdf_mm_fn(mid);
    if (clearance_mm >= body.radius_mm) return;

    constexpr std::int64_t kEpsMm = 70LL;
    const std::int64_t nx_mm =
        sdf_mm_fn(Vec3Mm{mid.x + kEpsMm, mid.y, mid.z}) - sdf_mm_fn(Vec3Mm{mid.x - kEpsMm, mid.y, mid.z});
    const std::int64_t nz_mm =
        sdf_mm_fn(Vec3Mm{mid.x, mid.y, mid.z + kEpsMm}) - sdf_mm_fn(Vec3Mm{mid.x, mid.y, mid.z - kEpsMm});
    const std::int64_t nh_mm =
        static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(nx_mm * nx_mm + nz_mm * nz_mm)));
    if (nh_mm <= 21LL) return; // The rock is above or below: 0.15 * (2 * 70 mm)

    const std::int64_t push_mm = std::min<std::int64_t>(body.radius_mm - clearance_mm, kMaxSidewaysPushMm);
    for (const std::int64_t divisor : {1LL, 2LL, 4LL}) {
        const std::int64_t dx_mm = (nx_mm * push_mm) / (nh_mm * divisor);
        const std::int64_t dz_mm = (nz_mm * push_mm) / (nh_mm * divisor);
        if (sdf_mm_fn(middle_at(mid.x + dx_mm, mid.z + dz_mm)) > clearance_mm) {
            body.pos.x_mm += dx_mm;
            body.pos.z_mm += dz_mm;
            return;
        }
    }
}

void PhysicsWorld::step_combat_swing(CombatSwingState& state, WorldTime now, bool trigger_swing) noexcept {
    for (int iter = 0; iter < 4; ++iter) {
        if (state.phase == CombatPhase::Idle) {
            if (trigger_swing) {
                state.phase = CombatPhase::Windup;
                state.phase_start = now;
            }
            return;
        }
        const std::int64_t elapsed = now.ticks - state.phase_start.ticks;
        if (state.phase == CombatPhase::Windup && elapsed >= state.windup_ticks) {
            state.phase = CombatPhase::ActiveArc;
            state.phase_start.ticks += state.windup_ticks;
        } else if (state.phase == CombatPhase::ActiveArc && elapsed >= state.active_ticks) {
            state.phase = CombatPhase::Recovery;
            state.phase_start.ticks += state.active_ticks;
        } else if (state.phase == CombatPhase::Recovery && elapsed >= state.recovery_ticks) {
            state.phase = CombatPhase::Idle;
            state.phase_start.ticks += state.recovery_ticks;
        } else {
            return;
        }
    }
}

EcholocationProbeResult PhysicsWorld::survey_hammer_echolocation_probe(Vec3Mm origin_mm, Vec3Mm dir_q16,
                                                                       const SdfMmFn& sdf_mm_fn,
                                                                       std::int64_t max_range_mm) {
    EcholocationProbeResult res{};
    if (!sdf_mm_fn) return res;

    auto sample_along = [&](std::int64_t t_mm) -> std::int64_t {
        const Vec3Mm p{origin_mm.x + math::mul_q16(dir_q16.x, t_mm), origin_mm.y + math::mul_q16(dir_q16.y, t_mm),
                       origin_mm.z + math::mul_q16(dir_q16.z, t_mm)};
        return sdf_mm_fn(p);
    };

    // 1. March through open void (d > 0) to bracket first solid rock face (d <= 0), then bisect to <= 1 mm (§7.2)
    std::int64_t prev_dist = 0;
    std::int64_t dist = 0;
    bool hit = false;
    while (dist < max_range_mm) {
        const std::int64_t d = sample_along(dist);
        if (d <= 0) {
            hit = true;
            break;
        }
        prev_dist = dist;
        const std::int64_t step = std::max<std::int64_t>(40LL, std::min<std::int64_t>(d, 250LL));
        dist += step;
    }

    if (!hit) return res;

    if (dist > prev_dist) {
        std::int64_t lo = prev_dist;
        std::int64_t hi = dist;
        while (hi - lo > 1LL) {
            const std::int64_t mid = lo + (hi - lo) / 2LL;
            if (sample_along(mid) <= 0) {
                hi = mid;
            } else {
                lo = mid;
            }
        }
        dist = hi;
    }

    res.hit_surface = true;
    res.distance_mm = dist;

    // 2. Probe behind rock face up to 2,200 mm to detect SecretHollowVault / adjacent cave (void d > 0) (§12.3)
    std::int64_t prev_thick = 0;
    for (std::int64_t thick = 50; thick <= 2200; thick += 50) {
        if (sample_along(dist + thick) > 0) {
            std::int64_t lo = prev_thick;
            std::int64_t hi = thick;
            while (hi - lo > 1LL) {
                const std::int64_t mid = lo + (hi - lo) / 2LL;
                if (sample_along(dist + mid) > 0) {
                    hi = mid;
                } else {
                    lo = mid;
                }
            }
            const std::int64_t exact_thick = hi;
            res.hollow_behind_wall = (exact_thick < 1800);
            res.wall_thickness_mm = exact_thick;
            if (res.hollow_behind_wall) {
                res.drumminess_pitch_ratio = std::max(0.42f, static_cast<float>(exact_thick) / 1800.0f);
            }
            break;
        }
        prev_thick = thick;
    }
    return res;
}

Vec3Mm PhysicsWorld::compute_principal_inertia_g_mm2(const RigidBodyMm& body) noexcept {
    const std::int64_t m = std::max<std::int64_t>(1LL, body.mass_g);
    const std::int64_t hx = std::max<std::int64_t>(10LL, body.half_extents_mm.x);
    if (body.shape == RigidShapeKind::Sphere) {
        // Solid sphere: I = (2/5) * m * r^2
        const std::int64_t i_sph = std::max<std::int64_t>(1000LL, (2LL * m * hx * hx) / 5LL);
        return Vec3Mm{i_sph, i_sph, i_sph};
    }
    const std::int64_t hy = std::max<std::int64_t>(10LL, body.half_extents_mm.y);
    const std::int64_t hz = std::max<std::int64_t>(10LL, body.half_extents_mm.z);
    // Solid cuboid with full dimensions (2*hx, 2*hy, 2*hz): I_x = (1/3)*m*(hy^2 + hz^2)
    return Vec3Mm{std::max<std::int64_t>(1000LL, (m * (hy * hy + hz * hz)) / 3LL),
                  std::max<std::int64_t>(1000LL, (m * (hx * hx + hz * hz)) / 3LL),
                  std::max<std::int64_t>(1000LL, (m * (hx * hx + hy * hy)) / 3LL)};
}

void PhysicsWorld::apply_impulse_at_offset_mm(RigidBodyMm& body, Vec3Mm impulse_mN_s, Vec3Mm offset_mm) noexcept {
    if (body.kinematic || body.mass_g <= 0) return;
    body.sleeping = false;

    // Linear impulse: 1 mN*s = 1000 g*mm/s => dv_mm_s = (J_mN_s * 1000) / mass_g
    const std::int64_t m = std::max<std::int64_t>(1LL, body.mass_g);
    body.vel_mm_s.x = std::clamp<std::int64_t>(body.vel_mm_s.x + (impulse_mN_s.x * 1000LL) / m, -30'000LL, 30'000LL);
    body.vel_mm_s.y = std::clamp<std::int64_t>(body.vel_mm_s.y + (impulse_mN_s.y * 1000LL) / m, -30'000LL, 30'000LL);
    body.vel_mm_s.z = std::clamp<std::int64_t>(body.vel_mm_s.z + (impulse_mN_s.z * 1000LL) / m, -30'000LL, 30'000LL);

    // Angular impulse: L = r x J (units mm*mN*s = 1000 g*mm^2/s); d_omega_mrad_s = (L * 1e6) / I_g_mm2
    if (body.inertia_g_mm2.x <= 0 || body.inertia_g_mm2.y <= 0 || body.inertia_g_mm2.z <= 0) {
        body.inertia_g_mm2 = compute_principal_inertia_g_mm2(body);
    }
    const std::int64_t lx = offset_mm.y * impulse_mN_s.z - offset_mm.z * impulse_mN_s.y;
    const std::int64_t ly = offset_mm.z * impulse_mN_s.x - offset_mm.x * impulse_mN_s.z;
    const std::int64_t lz = offset_mm.x * impulse_mN_s.y - offset_mm.y * impulse_mN_s.x;

    auto div_torque = [](std::int64_t l_axis, std::int64_t inertia) noexcept -> std::int64_t {
        if (l_axis == 0 || inertia <= 0) return 0LL;
        const bool neg = (l_axis < 0);
        const std::uint64_t abs_l = static_cast<std::uint64_t>(neg ? -l_axis : l_axis);
        const WideInt128 num = wide_mul_u64(abs_l, 1'000'000ull);
        const std::int64_t mag =
            static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(inertia))).lo);
        return neg ? -mag : mag;
    };

    body.ang_vel_mrad_s.x =
        std::clamp<std::int64_t>(body.ang_vel_mrad_s.x + div_torque(lx, body.inertia_g_mm2.x), -25'000LL, 25'000LL);
    body.ang_vel_mrad_s.y =
        std::clamp<std::int64_t>(body.ang_vel_mrad_s.y + div_torque(ly, body.inertia_g_mm2.y), -25'000LL, 25'000LL);
    body.ang_vel_mrad_s.z =
        std::clamp<std::int64_t>(body.ang_vel_mrad_s.z + div_torque(lz, body.inertia_g_mm2.z), -25'000LL, 25'000LL);
}

std::array<float, 9> PhysicsWorld::quat_to_basis3(const QuatQ16& q) noexcept {
    const float x = static_cast<float>(q.x) / 65536.0f;
    const float y = static_cast<float>(q.y) / 65536.0f;
    const float z = static_cast<float>(q.z) / 65536.0f;
    const float w = static_cast<float>(q.w) / 65536.0f;
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;
    return {
        1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy),       // local +X (right)
        2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx),       // local +Y (up)
        2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy) // local +Z (forward)
    };
}

namespace {

QuatQ16 normalize_quat_q16(std::int64_t x, std::int64_t y, std::int64_t z, std::int64_t w) noexcept {
    const std::uint64_t n2 = static_cast<std::uint64_t>(x * x + y * y + z * z + w * w);
    if (n2 == 0ull) return QuatQ16{0, 0, 0, 65536};
    const std::int64_t len = static_cast<std::int64_t>(isqrt64(n2));
    if (len <= 0) return QuatQ16{0, 0, 0, 65536};
    return QuatQ16{static_cast<std::int32_t>((x * 65536LL) / len), static_cast<std::int32_t>((y * 65536LL) / len),
                   static_cast<std::int32_t>((z * 65536LL) / len), static_cast<std::int32_t>((w * 65536LL) / len)};
}

void integrate_orientation_q16(QuatQ16& q, Vec3Mm ang_vel_mrad_s, std::int64_t sub_us) noexcept {
    if (ang_vel_mrad_s.x == 0 && ang_vel_mrad_s.y == 0 && ang_vel_mrad_s.z == 0) return;
    // dtheta_q16 = (omega_mrad_s * sub_us * 65536) / 1e9
    auto to_dtheta = [sub_us](std::int64_t w_mrad) noexcept -> std::int64_t {
        if (w_mrad == 0) return 0LL;
        const bool neg = (w_mrad < 0);
        const std::uint64_t aw = static_cast<std::uint64_t>(neg ? -w_mrad : w_mrad);
        const WideInt128 num = wide_shl(wide_mul_u64(aw, static_cast<std::uint64_t>(sub_us)), 16);
        const std::int64_t mag = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(1'000'000'000ull)).lo);
        return neg ? -mag : mag;
    };
    const std::int64_t tx = to_dtheta(ang_vel_mrad_s.x);
    const std::int64_t ty = to_dtheta(ang_vel_mrad_s.y);
    const std::int64_t tz = to_dtheta(ang_vel_mrad_s.z);

    // dq = 0.5 * (tx, ty, tz, 0) * (qx, qy, qz, qw)
    const std::int64_t dqx = (math::mul_q16(tx, q.w) + math::mul_q16(ty, q.z) - math::mul_q16(tz, q.y)) / 2LL;
    const std::int64_t dqy = (math::mul_q16(ty, q.w) + math::mul_q16(tz, q.x) - math::mul_q16(tx, q.z)) / 2LL;
    const std::int64_t dqz = (math::mul_q16(tz, q.w) + math::mul_q16(tx, q.y) - math::mul_q16(ty, q.x)) / 2LL;
    const std::int64_t dqw = (-math::mul_q16(tx, q.x) - math::mul_q16(ty, q.y) - math::mul_q16(tz, q.z)) / 2LL;

    q = normalize_quat_q16(static_cast<std::int64_t>(q.x) + dqx, static_cast<std::int64_t>(q.y) + dqy,
                           static_cast<std::int64_t>(q.z) + dqz, static_cast<std::int64_t>(q.w) + dqw);
}

} // namespace

void PhysicsWorld::step_rigid_bodies_and_constraints(std::span<RigidBodyMm> bodies,
                                                     std::span<XpbdDistanceConstraintMm> constraints,
                                                     const SdfMmFn& sdf_mm_fn, std::int32_t dt_ms,
                                                     Vec3Mm flood_vel_mm_s, std::int64_t water_y_mm) {
    ScopedDeterministicFp fp_guard;
    if (dt_ms <= 0 || bodies.empty()) return;

    // Integrate internally in exact integer micrometres (1 mm = 1,000 um) across 4 substeps
    // so sub-millimetre gravitational increments from rest never truncate to zero.
    constexpr int kSubsteps = 4;
    const std::int64_t sub_us = std::max<std::int64_t>(250LL, (static_cast<std::int64_t>(dt_ms) * 1000LL) / kSubsteps);

    auto is_dynamic = [](const RigidBodyMm& b) noexcept -> bool { return !b.kinematic && b.mass_g > 0; };

    struct Vec3MmHash {
        std::size_t operator()(const Vec3Mm& v) const noexcept {
            const std::uint64_t ux = static_cast<std::uint64_t>(v.x) * 0x9E3779B97F4A7C15ull;
            const std::uint64_t uy = static_cast<std::uint64_t>(v.y) * 0xBF58476D1CE4E5B9ull;
            const std::uint64_t uz = static_cast<std::uint64_t>(v.z) * 0x94D049BB133111EBull;
            return static_cast<std::size_t>(ux ^ (uy >> 1) ^ (uz << 1));
        }
    };
    struct CachedGrad {
        Vec3Mm n_q16{};
        std::int64_t len{0};
    };
    std::unordered_map<Vec3Mm, std::int64_t, Vec3MmHash> sdf_cache;
    std::unordered_map<Vec3Mm, CachedGrad, Vec3MmHash> grad_cache;
    if (sdf_mm_fn) {
        sdf_cache.reserve(bodies.size() * 16u);
        grad_cache.reserve(bodies.size() * 4u);
    }
    auto eval_sdf_cached = [&](Vec3Mm p_mm) -> std::int64_t {
        if (const auto it = sdf_cache.find(p_mm); it != sdf_cache.end()) return it->second;
        const std::int64_t d = sdf_mm_fn(p_mm);
        sdf_cache.emplace(p_mm, d);
        return d;
    };

    auto eval_sdf_grad_and_len = [&](Vec3Mm p_mm, std::int64_t& out_len) -> Vec3Mm {
        if (const auto it = grad_cache.find(p_mm); it != grad_cache.end()) {
            out_len = it->second.len;
            return it->second.n_q16;
        }
        constexpr std::int64_t eps = 100;
        const std::int64_t dx = eval_sdf_cached(Vec3Mm{p_mm.x + eps, p_mm.y, p_mm.z}) -
                                eval_sdf_cached(Vec3Mm{p_mm.x - eps, p_mm.y, p_mm.z});
        const std::int64_t dy = eval_sdf_cached(Vec3Mm{p_mm.x, p_mm.y + eps, p_mm.z}) -
                                eval_sdf_cached(Vec3Mm{p_mm.x, p_mm.y - eps, p_mm.z});
        const std::int64_t dz = eval_sdf_cached(Vec3Mm{p_mm.x, p_mm.y, p_mm.z + eps}) -
                                eval_sdf_cached(Vec3Mm{p_mm.x, p_mm.y, p_mm.z - eps});
        const std::uint64_t len2 = static_cast<std::uint64_t>(dx * dx + dy * dy + dz * dz);
        const std::int64_t len = static_cast<std::int64_t>(isqrt64(len2));
        out_len = len;
        const Vec3Mm n_q16 =
            (len <= 0) ? Vec3Mm{0, 65536, 0} : Vec3Mm{(dx * 65536LL) / len, (dy * 65536LL) / len, (dz * 65536LL) / len};
        grad_cache.emplace(p_mm, CachedGrad{n_q16, len});
        return n_q16;
    };

    auto eval_sdf_submm_um = [&](Vec3Mm p_um, Vec3Mm& out_n_q16) -> std::int64_t {
        const Vec3Mm p_mm{floor_div(p_um.x, 1000LL), floor_div(p_um.y, 1000LL), floor_div(p_um.z, 1000LL)};
        const std::int64_t d_mm = eval_sdf_cached(p_mm);
        std::int64_t grad_len = 0;
        out_n_q16 = eval_sdf_grad_and_len(p_mm, grad_len);
        std::int64_t d_um = d_mm * 1000LL;
        // Apply exact 1st-order sub-mm refinement when field behaves as a Lipschitz-1 SDF (grad_len ~= 2*eps = 200)
        if (grad_len >= 100LL && grad_len <= 340LL) {
            const std::int64_t fx = p_um.x - p_mm.x * 1000LL;
            const std::int64_t fy = p_um.y - p_mm.y * 1000LL;
            const std::int64_t fz = p_um.z - p_mm.z * 1000LL;
            const std::int64_t dot_n_f = (out_n_q16.x * fx + out_n_q16.y * fy + out_n_q16.z * fz) / 65536LL;
            d_um += dot_n_f;
        }
        return d_um;
    };

    std::vector<Vec3Mm> pos_um(bodies.size());
    std::vector<Vec3Mm> prev_um(bodies.size());
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        bodies[i].prev_pos_mm = bodies[i].pos_mm;
        if (bodies[i].inertia_g_mm2.x <= 0 || bodies[i].inertia_g_mm2.y <= 0 || bodies[i].inertia_g_mm2.z <= 0) {
            bodies[i].inertia_g_mm2 = compute_principal_inertia_g_mm2(bodies[i]);
        }
        if (bodies[i].orient_q16.x == 0 && bodies[i].orient_q16.y == 0 && bodies[i].orient_q16.z == 0 &&
            bodies[i].orient_q16.w == 0) {
            bodies[i].orient_q16 = QuatQ16{0, 0, 0, 65536};
        }
        pos_um[i] = Vec3Mm{bodies[i].pos_mm.x * 1000LL, bodies[i].pos_mm.y * 1000LL, bodies[i].pos_mm.z * 1000LL};
        prev_um[i] = pos_um[i];
    }

    for (auto& c : constraints)
        c.tension_mN = 0;

    std::vector<std::int64_t> lambda_scaled(constraints.size(), 0LL);
    std::vector<std::int64_t> normal_corr_um(bodies.size(), 0LL);
    std::vector<Vec3Mm> contact_normal_q16(bodies.size(), Vec3Mm{0, 65536, 0});
    std::vector<bool> had_terrain_contact(bodies.size(), false);

    for (int sub = 0; sub < kSubsteps; ++sub) {
        std::fill(lambda_scaled.begin(), lambda_scaled.end(), 0LL);
        std::fill(normal_corr_um.begin(), normal_corr_um.end(), 0LL);
        std::fill(contact_normal_q16.begin(), contact_normal_q16.end(), Vec3Mm{0, 65536, 0});
        std::fill(had_terrain_contact.begin(), had_terrain_contact.end(), false);

        // 1. Symplectic Euler velocity update (gravity + exact Archimedes buoyancy + water-only quadratic drag)
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            auto& b = bodies[i];
            prev_um[i] = pos_um[i];
            if (!is_dynamic(b)) {
                b.vel_mm_s = Vec3Mm{};
                continue;
            }
            b.grounded = false;

            std::int64_t acc_x = 0;
            std::int64_t acc_y = -9'810LL;
            std::int64_t acc_z = 0;

            const std::int64_t hy_mm = (b.shape == RigidShapeKind::Sphere) ? b.half_extents_mm.x : b.half_extents_mm.y;
            const std::int64_t bot_y_um = pos_um[i].y - hy_mm * 1000LL;
            const bool has_water_plane = (water_y_mm > kFloorNotFoundMm / 2) && (water_y_mm < (INT64_MAX / 1000LL));
            const std::int64_t wy_um = has_water_plane ? (water_y_mm * 1000LL) : 0LL;
            const bool in_water = has_water_plane && (bot_y_um < wy_um);
            if (in_water) {
                const std::int64_t span_y = std::max<std::int64_t>(2LL, hy_mm * 2LL);
                const std::int64_t sub_mm = std::clamp<std::int64_t>((wy_um - bot_y_um + 500LL) / 1000LL, 0LL, span_y);
                const std::int64_t hx = b.half_extents_mm.x;
                const std::int64_t hz = (b.shape == RigidShapeKind::Sphere) ? hx : b.half_extents_mm.z;
                std::int64_t disp_g = 0;
                if (b.shape == RigidShapeKind::Sphere) {
                    // Exact spherical cap displaced water volume: V_mL = floor((pi/3) * h^2 * (3R - h) / 1000)
                    // (AP5-B12)
                    const std::uint64_t h = static_cast<std::uint64_t>(sub_mm);
                    const std::uint64_t three_r_minus_h =
                        static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, 3LL * hx - sub_mm));
                    const WideInt128 h2 = wide_mul_u64(h, h);
                    const WideInt128 h2_term = wide_mul(h2, wide_from_u64(three_r_minus_h));
                    const WideInt128 num = wide_mul(h2_term, wide_from_u64(1'047'198ull));
                    disp_g = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(1'000'000'000ull)).lo);
                } else {
                    const std::int64_t full_vol_mL = std::max<std::int64_t>(1LL, (8LL * hx * hy_mm * hz) / 1000LL);
                    disp_g = (full_vol_mL * sub_mm) / span_y;
                }
                acc_y += (disp_g * 9'810LL) / std::max<std::int64_t>(1, b.mass_g);

                // Quadratic hydrodynamic drag strictly when submerged in water (fixes dry-air flood drag bug)
                const std::int64_t dvx = flood_vel_mm_s.x - b.vel_mm_s.x;
                const std::int64_t dvy = flood_vel_mm_s.y - b.vel_mm_s.y;
                const std::int64_t dvz = flood_vel_mm_s.z - b.vel_mm_s.z;
                const std::int64_t spd =
                    static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dvx * dvx + dvy * dvy + dvz * dvz)));
                if (spd > 0 && b.cross_section_cm2 > 0) {
                    const std::int64_t a_eff =
                        std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(b.cross_section_cm2) * sub_mm) / span_y);
                    const std::int64_t drag_num = 55LL * a_eff * spd;
                    const std::int64_t drag_den =
                        std::max<std::int64_t>(1LL, static_cast<std::int64_t>(b.mass_g) * 1000LL);
                    auto drag_axis = [drag_num, drag_den](std::int64_t dv) noexcept -> std::int64_t {
                        return static_cast<std::int64_t>(
                            wide_div_s(wide_mul_i64(drag_num, dv), wide_from_i64(drag_den)).lo);
                    };
                    acc_x += drag_axis(dvx);
                    acc_y += drag_axis(dvy);
                    acc_z += drag_axis(dvz);
                }
            }

            b.vel_mm_s.x = std::clamp<std::int64_t>(b.vel_mm_s.x + (acc_x * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);
            b.vel_mm_s.y = std::clamp<std::int64_t>(b.vel_mm_s.y + (acc_y * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);
            b.vel_mm_s.z = std::clamp<std::int64_t>(b.vel_mm_s.z + (acc_z * sub_us) / 1'000'000LL, -30'000LL, 30'000LL);

            // Exact displacement in um = (vel_mm_s * sub_us) / 1000
            pos_um[i].x += (b.vel_mm_s.x * sub_us) / 1000LL;
            pos_um[i].y += (b.vel_mm_s.y * sub_us) / 1000LL;
            pos_um[i].z += (b.vel_mm_s.z * sub_us) / 1000LL;
        }

        // 2. True XPBD Distance Constraints (with accumulated Lagrange multiplier lambda) + SDF Contact + Multi-Body
        // Stacking
        constexpr std::int64_t kLamScale = 1'000'000LL;
        for (int iter = 0; iter < 6; ++iter) {
            // 2a. XPBD rope/cable/strut distance constraints
            for (std::size_t ci = 0; ci < constraints.size(); ++ci) {
                auto& c = constraints[ci];
                if (c.body_a >= bodies.size()) continue;
                auto& a = bodies[c.body_a];
                Vec3Mm pb_um{c.world_anchor_mm.x * 1000LL, c.world_anchor_mm.y * 1000LL, c.world_anchor_mm.z * 1000LL};
                RigidBodyMm* b_ptr = nullptr;
                if (!c.anchor_to_world) {
                    if (c.body_b >= bodies.size() || c.body_b == c.body_a) continue;
                    b_ptr = &bodies[c.body_b];
                    pb_um = pos_um[c.body_b];
                }

                const std::int64_t dx = pos_um[c.body_a].x - pb_um.x;
                const std::int64_t dy = pos_um[c.body_a].y - pb_um.y;
                const std::int64_t dz = pos_um[c.body_a].z - pb_um.z;
                const WideInt128 d2_128 = wide_add(wide_add(wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dx)),
                                                                         static_cast<std::uint64_t>(std::llabs(dx))),
                                                            wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dy)),
                                                                         static_cast<std::uint64_t>(std::llabs(dy)))),
                                                   wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dz)),
                                                                static_cast<std::uint64_t>(std::llabs(dz))));
                const std::int64_t dist_um = static_cast<std::int64_t>(isqrt128(d2_128));
                if (dist_um <= 0) continue;

                const std::int64_t rest_um = static_cast<std::int64_t>(c.rest_length_mm) * 1000LL;
                const std::int64_t C_um = dist_um - rest_um;
                if (c.unilateral_rope && C_um <= 0 && lambda_scaled[ci] == 0) continue;

                // w in units of 10^6 kg^-1 (= 10^9 / mass_g)
                const std::int64_t wa = is_dynamic(a) ? std::max<std::int64_t>(1LL, 1'000'000'000LL / a.mass_g) : 0LL;
                const std::int64_t wb =
                    (b_ptr && is_dynamic(*b_ptr)) ? std::max<std::int64_t>(1LL, 1'000'000'000LL / b_ptr->mass_g) : 0LL;
                if (wa + wb <= 0) continue;

                // alpha_tilde in exact 10^6 kg^-1 units: (compliance_mm_per_kN * 10^12) / sub_us^2
                std::int64_t alpha_tilde = 0;
                if (c.compliance_mm_per_kN > 0) {
                    const WideInt128 a_num =
                        wide_mul_u64(static_cast<std::uint64_t>(c.compliance_mm_per_kN), 1'000'000'000'000ull);
                    const std::uint64_t a_den =
                        std::max<std::uint64_t>(1ull, static_cast<std::uint64_t>(sub_us * sub_us));
                    alpha_tilde = static_cast<std::int64_t>(wide_div_u(a_num, wide_from_u64(a_den)).lo);
                }

                // True XPBD delta_lambda = (-C * S - alpha_tilde * lambda) / (wa + wb + alpha_tilde)
                auto wdiv_i64 = [](WideInt128 n, std::int64_t d) noexcept -> std::int64_t {
                    return static_cast<std::int64_t>(wide_div_s(n, wide_from_i64(d)).lo);
                };
                const std::int64_t denom = wa + wb + alpha_tilde;
                const WideInt128 term_c = wide_mul_i64(-C_um, kLamScale);
                const WideInt128 term_a = wide_mul_i64(-alpha_tilde, lambda_scaled[ci]);
                const WideInt128 num_dl = wide_add(term_c, term_a);
                std::int64_t d_lambda = wdiv_i64(num_dl, denom);
                std::int64_t next_lambda = lambda_scaled[ci] + d_lambda;
                if (c.unilateral_rope && next_lambda > 0) {
                    next_lambda = 0;
                    d_lambda = next_lambda - lambda_scaled[ci];
                }
                lambda_scaled[ci] = next_lambda;
                if (d_lambda == 0) continue;

                // Position correction dx_a = +(d_lambda * wa / S) * n_hat, dx_b = -(d_lambda * wb / S) * n_hat
                if (wa > 0) {
                    const std::int64_t step_a_um = wdiv_i64(wide_mul_i64(d_lambda, wa), kLamScale);
                    pos_um[c.body_a].x += wdiv_i64(wide_mul_i64(dx, step_a_um), dist_um);
                    pos_um[c.body_a].y += wdiv_i64(wide_mul_i64(dy, step_a_um), dist_um);
                    pos_um[c.body_a].z += wdiv_i64(wide_mul_i64(dz, step_a_um), dist_um);
                }
                if (wb > 0 && b_ptr) {
                    const std::int64_t step_b_um = wdiv_i64(wide_mul_i64(d_lambda, wb), kLamScale);
                    pos_um[c.body_b].x -= wdiv_i64(wide_mul_i64(dx, step_b_um), dist_um);
                    pos_um[c.body_b].y -= wdiv_i64(wide_mul_i64(dy, step_b_um), dist_um);
                    pos_um[c.body_b].z -= wdiv_i64(wide_mul_i64(dz, step_b_um), dist_um);
                }

                // Exact XPBD tension F_mN = |lambda_scaled| * 10^9 / sub_us^2 (since S = 10^6, 10^15 / S = 10^9)
                const std::uint64_t abs_lam = static_cast<std::uint64_t>(std::llabs(lambda_scaled[ci]));
                const WideInt128 t_num = wide_mul_u64(abs_lam, 1'000'000'000ull);
                const std::uint64_t t_den = std::max<std::uint64_t>(1ull, static_cast<std::uint64_t>(sub_us * sub_us));
                const std::int64_t t_est = static_cast<std::int64_t>(wide_div_u(t_num, wide_from_u64(t_den)).lo);
                c.tension_mN = std::max(c.tension_mN, t_est);
            }

            // 2b. SDF rock collision resolution along exact outward normal with sub-mm accuracy
            if (sdf_mm_fn) {
                for (std::size_t i = 0; i < bodies.size(); ++i) {
                    auto& b = bodies[i];
                    if (!is_dynamic(b)) continue;
                    const std::int64_t rx_mm = b.half_extents_mm.x;
                    const std::int64_t ry_mm = (b.shape == RigidShapeKind::Sphere) ? rx_mm : b.half_extents_mm.y;
                    const std::int64_t rz_mm = (b.shape == RigidShapeKind::Sphere) ? rx_mm : b.half_extents_mm.z;
                    const std::int64_t max_support_mm =
                        (b.shape == RigidShapeKind::Sphere) ? rx_mm : (rx_mm + ry_mm + rz_mm);

                    // Fast coarse reject: skip 6-tap finite-difference gradient when body is clearly in open void
                    const Vec3Mm ctr_mm{floor_div(pos_um[i].x, 1000LL), floor_div(pos_um[i].y, 1000LL),
                                        floor_div(pos_um[i].z, 1000LL)};
                    const std::int64_t d_coarse_mm = eval_sdf_cached(ctr_mm);
                    if (d_coarse_mm - max_support_mm - 2LL < 0) {
                        Vec3Mm n_ctr{};
                        const std::int64_t d_ctr_raw_um = eval_sdf_submm_um(pos_um[i], n_ctr);
                        std::int64_t support_um = 0;
                        if (b.shape == RigidShapeKind::Sphere) {
                            support_um = rx_mm * 1000LL;
                        } else {
                            support_um = (std::llabs(n_ctr.x) * rx_mm + std::llabs(n_ctr.y) * ry_mm +
                                          std::llabs(n_ctr.z) * rz_mm) *
                                         1000LL / 65536LL;
                        }
                        const std::int64_t pen_ctr_um = support_um - d_ctr_raw_um;
                        if (pen_ctr_um > 0) {
                            pos_um[i].x += math::mul_q16(n_ctr.x, pen_ctr_um);
                            pos_um[i].y += math::mul_q16(n_ctr.y, pen_ctr_um);
                            pos_um[i].z += math::mul_q16(n_ctr.z, pen_ctr_um);
                            normal_corr_um[i] += pen_ctr_um;
                            contact_normal_q16[i] = n_ctr;
                            had_terrain_contact[i] = true;
                            if (n_ctr.y > 36'000) b.grounded = true;
                            continue;
                        }
                    }
                    // Also probe bottom point for sharp ledges/steps (fast coarse reject first)
                    const Vec3Mm bot_um{pos_um[i].x, pos_um[i].y - ry_mm * 1000LL, pos_um[i].z};
                    const Vec3Mm bot_mm{floor_div(bot_um.x, 1000LL), floor_div(bot_um.y, 1000LL),
                                        floor_div(bot_um.z, 1000LL)};
                    if (eval_sdf_cached(bot_mm) - 2LL < 0) {
                        Vec3Mm n_bot{};
                        const std::int64_t pen_bot_um = -eval_sdf_submm_um(bot_um, n_bot);
                        if (pen_bot_um > 0) {
                            pos_um[i].x += math::mul_q16(n_bot.x, pen_bot_um);
                            pos_um[i].y += math::mul_q16(n_bot.y, pen_bot_um);
                            pos_um[i].z += math::mul_q16(n_bot.z, pen_bot_um);
                            normal_corr_um[i] += pen_bot_um;
                            contact_normal_q16[i] = n_bot;
                            had_terrain_contact[i] = true;
                            if (n_bot.y > 36'000) b.grounded = true;
                        }
                    }
                }
            }

            // 2c. Pairwise multi-body contact & vertical stacking resolution (in um)
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                for (std::size_t j = i + 1; j < bodies.size(); ++j) {
                    auto& a = bodies[i];
                    auto& b = bodies[j];
                    const bool dyn_a = is_dynamic(a);
                    const bool dyn_b = is_dynamic(b);
                    if (!dyn_a && !dyn_b) continue;

                    const Vec3Mm ha_um = (a.shape == RigidShapeKind::Sphere)
                                             ? Vec3Mm{a.half_extents_mm.x * 1000LL, a.half_extents_mm.x * 1000LL,
                                                      a.half_extents_mm.x * 1000LL}
                                             : Vec3Mm{a.half_extents_mm.x * 1000LL, a.half_extents_mm.y * 1000LL,
                                                      a.half_extents_mm.z * 1000LL};
                    const Vec3Mm hb_um = (b.shape == RigidShapeKind::Sphere)
                                             ? Vec3Mm{b.half_extents_mm.x * 1000LL, b.half_extents_mm.x * 1000LL,
                                                      b.half_extents_mm.x * 1000LL}
                                             : Vec3Mm{b.half_extents_mm.x * 1000LL, b.half_extents_mm.y * 1000LL,
                                                      b.half_extents_mm.z * 1000LL};

                    const std::int64_t dx = pos_um[j].x - pos_um[i].x;
                    const std::int64_t dy = pos_um[j].y - pos_um[i].y;
                    const std::int64_t dz = pos_um[j].z - pos_um[i].z;
                    const std::int64_t ox = (ha_um.x + hb_um.x) - std::llabs(dx);
                    const std::int64_t oy = (ha_um.y + hb_um.y) - std::llabs(dy);
                    const std::int64_t oz = (ha_um.z + hb_um.z) - std::llabs(dz);
                    if (ox <= 0 || oy <= 0 || oz <= 0) continue;

                    std::int64_t wa = dyn_a ? std::max<std::int64_t>(1LL, 1'000'000LL / a.mass_g) : 0LL;
                    std::int64_t wb = dyn_b ? std::max<std::int64_t>(1LL, 1'000'000LL / b.mass_g) : 0LL;
                    if (oy <= ox && oy <= oz) {
                        if (dy >= 0 && a.grounded && dyn_b)
                            wa = 0;
                        else if (dy < 0 && b.grounded && dyn_a)
                            wb = 0;
                    }
                    if (wa + wb <= 0) {
                        wa = dyn_a ? 1 : 0;
                        wb = dyn_b ? 1 : 0;
                    }

                    if (oy <= ox && oy <= oz) {
                        const std::int64_t sgn = (dy >= 0) ? 1LL : -1LL;
                        const std::int64_t pa = (oy * wa) / (wa + wb);
                        const std::int64_t pb_pen = oy - pa;
                        if (dyn_a) pos_um[i].y -= sgn * pa;
                        if (dyn_b) pos_um[j].y += sgn * pb_pen;
                        if (dy >= 0 && a.grounded) b.grounded = true;
                        if (dy < 0 && b.grounded) a.grounded = true;
                    } else if (ox <= oz) {
                        const std::int64_t sgn = (dx >= 0) ? 1LL : -1LL;
                        const std::int64_t pa = (ox * wa) / (wa + wb);
                        const std::int64_t pb_pen = ox - pa;
                        if (dyn_a) pos_um[i].x -= sgn * pa;
                        if (dyn_b) pos_um[j].x += sgn * pb_pen;
                    } else {
                        const std::int64_t sgn = (dz >= 0) ? 1LL : -1LL;
                        const std::int64_t pa = (oz * wa) / (wa + wb);
                        const std::int64_t pb_pen = oz - pa;
                        if (dyn_a) pos_um[i].z -= sgn * pa;
                        if (dyn_b) pos_um[j].z += sgn * pb_pen;
                    }
                }
            }
        }

        // 2d. True Coulomb static & dynamic friction proportional to normal correction (AP5-B13)
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            auto& b = bodies[i];
            if (!is_dynamic(b) || !had_terrain_contact[i] || normal_corr_um[i] <= 0) continue;
            const Vec3Mm n = contact_normal_q16[i];
            const Vec3Mm dp{pos_um[i].x - prev_um[i].x, pos_um[i].y - prev_um[i].y, pos_um[i].z - prev_um[i].z};
            const std::int64_t dp_n = (dp.x * n.x + dp.y * n.y + dp.z * n.z) / 65536LL;
            const Vec3Mm dp_t{dp.x - math::mul_q16(dp_n, n.x), dp.y - math::mul_q16(dp_n, n.y),
                              dp.z - math::mul_q16(dp_n, n.z)};
            const WideInt128 st2 = wide_add(wide_add(wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dp_t.x)),
                                                                  static_cast<std::uint64_t>(std::llabs(dp_t.x))),
                                                     wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dp_t.y)),
                                                                  static_cast<std::uint64_t>(std::llabs(dp_t.y)))),
                                            wide_mul_u64(static_cast<std::uint64_t>(std::llabs(dp_t.z)),
                                                         static_cast<std::uint64_t>(std::llabs(dp_t.z))));
            const std::int64_t slip_um = static_cast<std::int64_t>(isqrt128(st2));
            if (slip_um <= 0) continue;

            // Boxes obey Coulomb mu = friction_u16; spheres use low rolling resistance mu / 24
            const std::int64_t mu_q16 = (b.shape == RigidShapeKind::Sphere)
                                            ? static_cast<std::int64_t>(b.friction_u16 / 24u)
                                            : static_cast<std::int64_t>(b.friction_u16);
            const std::int64_t max_fric_um = math::mul_q16(normal_corr_um[i], mu_q16);
            if (slip_um <= max_fric_um) {
                // Static friction threshold holds: eliminate tangential slip completely
                pos_um[i].x -= dp_t.x;
                pos_um[i].y -= dp_t.y;
                pos_um[i].z -= dp_t.z;
            } else if (max_fric_um > 0) {
                // Dynamic Coulomb friction opposes slip by mu * delta_x_n
                pos_um[i].x -=
                    static_cast<std::int64_t>(wide_div_s(wide_mul_i64(dp_t.x, max_fric_um), wide_from_i64(slip_um)).lo);
                pos_um[i].y -=
                    static_cast<std::int64_t>(wide_div_s(wide_mul_i64(dp_t.y, max_fric_um), wide_from_i64(slip_um)).lo);
                pos_um[i].z -=
                    static_cast<std::int64_t>(wide_div_s(wide_mul_i64(dp_t.z, max_fric_um), wide_from_i64(slip_um)).lo);
            }
        }

        // 3. XPBD velocity update (vel_mm_s = delta_um * 1000 / sub_us) + normal restitution & sleep clamp
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            auto& b = bodies[i];
            if (!is_dynamic(b)) continue;
            const Vec3Mm pre_vel = b.vel_mm_s;
            b.vel_mm_s.x = ((pos_um[i].x - prev_um[i].x) * 1000LL) / sub_us;
            b.vel_mm_s.y = ((pos_um[i].y - prev_um[i].y) * 1000LL) / sub_us;
            b.vel_mm_s.z = ((pos_um[i].z - prev_um[i].z) * 1000LL) / sub_us;

            if (had_terrain_contact[i]) {
                const Vec3Mm n = contact_normal_q16[i];
                const std::int64_t v_n_pre = (pre_vel.x * n.x + pre_vel.y * n.y + pre_vel.z * n.z) / 65536LL;
                const std::int64_t v_n_cur = (b.vel_mm_s.x * n.x + b.vel_mm_s.y * n.y + b.vel_mm_s.z * n.z) / 65536LL;
                if (v_n_pre < -1'200LL && b.restitution_u16 > 0) {
                    const std::int64_t target_vn = math::mul_q16(-v_n_pre, b.restitution_u16);
                    if (target_vn > v_n_cur) {
                        const std::int64_t dv_n = target_vn - v_n_cur;
                        b.vel_mm_s.x += math::mul_q16(dv_n, n.x);
                        b.vel_mm_s.y += math::mul_q16(dv_n, n.y);
                        b.vel_mm_s.z += math::mul_q16(dv_n, n.z);
                    }
                } else {
                    // Cancel both residual inward penetration and spurious Baumgarte outward pop-out velocity along n
                    b.vel_mm_s.x -= math::mul_q16(v_n_cur, n.x);
                    b.vel_mm_s.y -= math::mul_q16(v_n_cur, n.y);
                    b.vel_mm_s.z -= math::mul_q16(v_n_cur, n.z);
                }
            }
            if (b.grounded) {
                if (b.shape == RigidShapeKind::Sphere) {
                    const std::int64_t r_mm = std::max<std::int64_t>(20LL, b.half_extents_mm.x);
                    // No-slip rolling coupling: omega = (n x v) / r => wx = +vz/r, wz = -vx/r (mrad/s = mm/s * 1000 /
                    // r_mm)
                    b.ang_vel_mrad_s.x = (b.vel_mm_s.z * 1000LL) / r_mm;
                    b.ang_vel_mrad_s.z = -(b.vel_mm_s.x * 1000LL) / r_mm;
                    b.ang_vel_mrad_s.y = (b.ang_vel_mrad_s.y * 92LL) / 100LL;
                } else {
                    // Ground contact friction damps tumbling box angular velocity
                    b.ang_vel_mrad_s.x = (b.ang_vel_mrad_s.x * 88LL) / 100LL;
                    b.ang_vel_mrad_s.y = (b.ang_vel_mrad_s.y * 90LL) / 100LL;
                    b.ang_vel_mrad_s.z = (b.ang_vel_mrad_s.z * 88LL) / 100LL;
                }
                if (std::llabs(b.vel_mm_s.x) < 15LL && std::llabs(b.vel_mm_s.y) < 15LL &&
                    std::llabs(b.vel_mm_s.z) < 15LL && std::llabs(b.ang_vel_mrad_s.x) < 25LL &&
                    std::llabs(b.ang_vel_mrad_s.y) < 25LL && std::llabs(b.ang_vel_mrad_s.z) < 25LL) {
                    b.vel_mm_s = Vec3Mm{};
                    b.ang_vel_mrad_s = Vec3Mm{};
                    b.sleeping = true;
                } else {
                    b.sleeping = false;
                }
            } else {
                // Gentle aerodynamic rotational drag in cavern air / water
                b.ang_vel_mrad_s.x = (b.ang_vel_mrad_s.x * 995LL) / 1000LL;
                b.ang_vel_mrad_s.y = (b.ang_vel_mrad_s.y * 995LL) / 1000LL;
                b.ang_vel_mrad_s.z = (b.ang_vel_mrad_s.z * 995LL) / 1000LL;
                b.sleeping = false;
            }
            integrate_orientation_q16(b.orient_q16, b.ang_vel_mrad_s, sub_us);
        }

        // 4. Tether pendulum rotational alignment torque for world-anchored hanging bodies (lanterns, hoists)
        for (const auto& c : constraints) {
            if (!c.anchor_to_world || c.body_a >= bodies.size()) continue;
            auto& b = bodies[c.body_a];
            if (!is_dynamic(b)) continue;
            const std::int64_t dx_mm = (c.world_anchor_mm.x * 1000LL - pos_um[c.body_a].x) / 1000LL;
            const std::int64_t dy_mm = (c.world_anchor_mm.y * 1000LL - pos_um[c.body_a].y) / 1000LL;
            const std::int64_t dz_mm = (c.world_anchor_mm.z * 1000LL - pos_um[c.body_a].z) / 1000LL;
            const std::int64_t l_mm = std::max<std::int64_t>(
                200LL, static_cast<std::int64_t>(
                           isqrt64(static_cast<std::uint64_t>(dx_mm * dx_mm + dy_mm * dy_mm + dz_mm * dz_mm))));
            // Pure-integer local +Y axis of unit quaternion orient_q16 crossed with tether direction
            const std::int64_t qx = b.orient_q16.x, qy = b.orient_q16.y, qz = b.orient_q16.z, qw = b.orient_q16.w;
            const std::int64_t ux_q16 = 2LL * (math::mul_q16(qx, qy) - math::mul_q16(qw, qz));
            const std::int64_t uy_q16 = 65536LL - 2LL * (math::mul_q16(qx, qx) + math::mul_q16(qz, qz));
            const std::int64_t uz_q16 = 2LL * (math::mul_q16(qy, qz) + math::mul_q16(qw, qx));
            const std::int64_t tx_q16 = (dx_mm * 65536LL) / l_mm;
            const std::int64_t ty_q16 = (dy_mm * 65536LL) / l_mm;
            const std::int64_t tz_q16 = (dz_mm * 65536LL) / l_mm;
            const std::int64_t ex = math::mul_q16(uy_q16, tz_q16) - math::mul_q16(uz_q16, ty_q16);
            const std::int64_t ez = math::mul_q16(ux_q16, ty_q16) - math::mul_q16(uy_q16, tx_q16);
            b.ang_vel_mrad_s.x = std::clamp<std::int64_t>((b.ang_vel_mrad_s.x * 92LL) / 100LL + (ex * 1200LL) / 65536LL,
                                                          -12'000LL, 12'000LL);
            b.ang_vel_mrad_s.z = std::clamp<std::int64_t>((b.ang_vel_mrad_s.z * 92LL) / 100LL + (ez * 1200LL) / 65536LL,
                                                          -12'000LL, 12'000LL);
        }
    }

    for (std::size_t i = 0; i < bodies.size(); ++i) {
        bodies[i].pos_mm = Vec3Mm{(pos_um[i].x >= 0 ? (pos_um[i].x + 500LL) : (pos_um[i].x - 500LL)) / 1000LL,
                                  (pos_um[i].y >= 0 ? (pos_um[i].y + 500LL) : (pos_um[i].y - 500LL)) / 1000LL,
                                  (pos_um[i].z >= 0 ? (pos_um[i].z + 500LL) : (pos_um[i].z - 500LL)) / 1000LL};
    }
}

} // namespace islwe::physics
