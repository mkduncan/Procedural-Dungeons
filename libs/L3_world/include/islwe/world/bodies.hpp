#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <cstdint>

// The parts of a swing and of a rigid body that the world keeps. islwe/physics/physics.hpp moves them.
namespace islwe::physics {

// Telegraphed Combat & Survey-Hammer Strikes (§12.3)
enum class CombatPhase : std::uint8_t {
    Idle = 0,
    Windup = 1,
    ActiveArc = 2,
    Recovery = 3,
};

struct CombatSwingState {
    CombatPhase phase{CombatPhase::Idle};
    WorldTime phase_start{};
    std::int64_t windup_ticks{21'600};   // 180 ms at 120 kHz
    std::int64_t active_ticks{14'400};   // 120 ms at 120 kHz
    std::int64_t recovery_ticks{28'800}; // 240 ms at 120 kHz

    friend constexpr bool operator==(const CombatSwingState&, const CombatSwingState&) noexcept = default;
};

// Authoritative Millimetre Rigid-Body & XPBD Rope/Cable Constraint Solver (§9.3.2)
enum class RigidShapeKind : std::uint8_t {
    Sphere = 0,
    Box = 1,
};

// Deterministic unit quaternion in Q16.16 fixed-point (65536 == 1.0) (§12.1)
struct QuatQ16 {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t z{0};
    std::int32_t w{65536};

    friend constexpr bool operator==(const QuatQ16&, const QuatQ16&) noexcept = default;
};

struct RigidBodyMm {
    std::uint32_t id{0};
    RigidShapeKind shape{RigidShapeKind::Box};
    Vec3Mm pos_mm{}; // Center of mass in integer mm
    Vec3Mm prev_pos_mm{};
    Vec3Mm vel_mm_s{};
    QuatQ16 orient_q16{};                  // Unit orientation quaternion in Q16.16
    Vec3Mm ang_vel_mrad_s{};               // Angular velocity (milliradians / s)
    Vec3Mm inertia_g_mm2{};                // Principal diagonal inertia (g*mm^2; 0 => auto-derived from shape/mass)
    Vec3Mm half_extents_mm{250, 250, 250}; // Sphere uses half_extents_mm.x as radius_mm
    std::int32_t mass_g{10'000};           // <= 0 or kinematic == true => infinite mass
    std::uint16_t restitution_u16{13'107}; // 0.20 in Q0.16
    std::uint16_t friction_u16{39'321};    // 0.60 in Q0.16
    std::int32_t cross_section_cm2{2'500};
    bool kinematic{false};
    bool grounded{false};
    bool sleeping{false};
};

struct XpbdDistanceConstraintMm {
    std::uint32_t body_a{0};
    std::uint32_t body_b{0};
    Vec3Mm world_anchor_mm{};
    bool anchor_to_world{false}; // True => constrains body_a to world_anchor_mm (piton/hoist drum)
    std::int32_t rest_length_mm{2'000};
    std::int32_t compliance_mm_per_kN{0}; // 0 => inextensible steel cable; > 0 => elastic hemp rope
    bool unilateral_rope{true};           // True => slack when dist <= rest_length_mm; False => rigid rod
    std::int64_t tension_mN{0};           // Solved constraint tension diagnostic (mN)
};

} // namespace islwe::physics
