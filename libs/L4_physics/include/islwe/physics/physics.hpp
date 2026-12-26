#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>

namespace islwe::physics {

enum class LocomotionMode : std::uint8_t {
    Stand = 0,         // 1800 mm clearance, 1720 mm eye, Zone 1 gas
    Crouch = 1,        // 1200 mm clearance, 1100 mm eye, -12 dB stealth
    Crawl = 2,         // 680 mm clearance, 520 mm eye, Zone 0 (Floor Sump) gas
    Climb = 3,         // Vertical shafts, ladders, pitons/ropes, rough rock; Mantle <= 1350 mm
    Swim = 4,          // Water depth > 1150 mm, eye +280 mm above water_y_mm
    SubmergedDive = 5, // Underwater 3D conduits, pulmonary O2, silt-out turbidity
    Fly = 6,           // Showcase/editor/free-cam 3D traversal
};

struct CharacterBody {
    QuantizedWorldPoint pos{}; // Feet position in mm
    Vec3Mm vel_mm_s{};
    Vec3Mm push_mm_s{}; // Part of vel_mm_s that a blow gave: friction brakes it, a wall ends it (§12.1)
    LocomotionMode mode{LocomotionMode::Stand};
    std::int32_t radius_mm{320};
    std::int32_t height_mm{1800};
    std::int32_t eye_offset_mm{1720};
    std::int32_t stamina_ticks{1'200'000};
    std::int32_t pulmonary_o2_ticks{5'400'000};
    std::int32_t silt_turbidity_q16{0}; // 0..121242 (maps underwater fog 0.08 -> 1.85 over 3,000,000 ticks)
    std::uint8_t breathing_gas_zone{1}; // 0=FloorSump, 1=MidColumn, 2=DomeCrown
    std::int32_t footstep_db{44};
    std::int64_t impact_speed_mm_s{0};
    bool grounded{false};
    bool mantled_this_step{false};
    bool silt_plume_triggered{false};
    // Multi-tick smooth Mantle interpolation state (§12.1, AP5-B16, 120 kHz ticks)
    bool mantling{false};
    Vec3Mm mantle_start_mm{};
    Vec3Mm mantle_target_mm{};
    std::int32_t mantle_elapsed_ticks{0};
    std::int32_t mantle_duration_ticks{30'000};
};

// Maps authoritative silt_turbidity_q16 [0..121242] cleanly onto underwater exponential fog density [0.08..1.85]
[[nodiscard]] constexpr float silt_turbidity_to_underwater_fog_density(std::int32_t silt_turbidity_q16) noexcept {
    constexpr float kBaselineFog = 0.08f;
    constexpr float kPeakFog = 1.85f;
    constexpr float kMaxQ16 = 121242.0f;
    const float t = (silt_turbidity_q16 <= 0) ? 0.0f
                                              : ((static_cast<float>(silt_turbidity_q16) >= kMaxQ16)
                                                     ? 1.0f
                                                     : (static_cast<float>(silt_turbidity_q16) / kMaxQ16));
    return kBaselineFog + (kPeakFog - kBaselineFog) * t;
}

struct MoveInput {
    std::int32_t wish_dir_x_q16{0};
    std::int32_t wish_dir_y_q16{0};
    std::int32_t wish_dir_z_q16{0};
    bool sprint{false};
    bool want_crouch{false};
    bool want_crawl{false};
    bool want_climb{false};
    bool want_dive{false};
    bool want_fly{false};
    bool jump_or_kick{false};
};

struct EnvironmentProbe {
    std::int64_t water_y_mm{std::numeric_limits<std::int64_t>::min() / 2};
    Vec3Mm water_current_mm_s{};
    bool near_ladder_or_rope{false}; // Legacy aggregate flag (honored alongside distinct flags below)
    bool near_ladder{false};
    bool near_rope{false};
    bool near_hoist{false};
    std::int64_t rock_mohs_q16{262'144}; // 4.0 Mohs default
    std::int32_t wall_slope_deg{90};     // Rough-rock climbable range [65..92] deg (§12.1, AP5-A5)
    bool over_sediment_floor{false};
    bool in_sealed_air_bell{false};
    std::int32_t air_bell_o2_permille{209}; // >= 140 replenishes O2
    std::int32_t body_temp_mK{310'150};     // < 308,150 mK (35.0 C) applies hypothermia stamina regen penalty (§12.1)
    bool enable_silt_out{true};             // Mirrors RuleStack::gameplay.enable_silt_out (AP5-A1)
    std::int32_t surface_friction_mu_q16{
        45'875}; // Surface kinetic friction mu in Q16.16 (~0.70 dry rock; 5,243 = 0.08 glacial ice)
};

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
};

struct EcholocationProbeResult {
    bool hit_surface{false};
    std::int64_t distance_mm{0};
    bool hollow_behind_wall{false};
    std::int64_t wall_thickness_mm{10'000};
    float drumminess_pitch_ratio{1.0f}; // < 1.0 when wall_thickness_mm < 1800 mm.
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

class PhysicsWorld {
public:
    using SdfMmFn = std::function<std::int64_t(Vec3Mm pos_mm)>;

    // Authoritative millimetre 6-mode character controller (§12.1)
    // Floor search initializes strictly to INT64_MIN / 2 (never 0).
    static void move_character(CharacterBody& body, const MoveInput& input, const EnvironmentProbe& env,
                               const SdfMmFn& sdf_mm_fn, std::int32_t dt_ms);

    // Pushes a body whose middle is closer to rock than its radius sideways, away from the rock. One call moves it at
    // most kMaxSidewaysPushMm, and only to a place with more room; otherwise the body stays where it is.
    static constexpr std::int64_t kMaxSidewaysPushMm = 180;
    static void push_sideways_out_of_rock(CharacterBody& body, const SdfMmFn& sdf_mm_fn);

    // A blow gives the body this velocity on top of its own (§12.1)
    static void push_character(CharacterBody& body, std::int64_t vx_mm_s, std::int64_t vz_mm_s) noexcept;

    // Advances explicit Windup -> ActiveArc -> Recovery combat/strike state machine
    static void step_combat_swing(CombatSwingState& state, WorldTime now, bool trigger_swing) noexcept;

    // Survey-hammer acoustic raycast for echolocation distance & hollow-wall drumminess (< 1.8m) (§12.3, §15.1)
    [[nodiscard]] static EcholocationProbeResult survey_hammer_echolocation_probe(Vec3Mm origin_mm, Vec3Mm dir_q16,
                                                                                  const SdfMmFn& sdf_mm_fn,
                                                                                  std::int64_t max_range_mm = 48'000LL);

    // Principal diagonal inertia tensor (g*mm^2) for solid box or sphere
    [[nodiscard]] static Vec3Mm compute_principal_inertia_g_mm2(const RigidBodyMm& body) noexcept;

    // Applies linear impulse (mN*s) at center-of-mass offset (mm), updating vel_mm_s and ang_vel_mrad_s
    static void apply_impulse_at_offset_mm(RigidBodyMm& body, Vec3Mm impulse_mN_s, Vec3Mm offset_mm) noexcept;

    // Converts Q16.16 unit orientation quaternion to row-major 3x3 basis [rx,ry,rz, ux,uy,uz, fx,fy,fz]
    [[nodiscard]] static std::array<float, 9> quat_to_basis3(const QuatQ16& q) noexcept;

    // Deterministic millimetre multi-body rigid-body stacking, rotational dynamics, SDF contact, flood drag & XPBD
    // rope/cable solver (§12.1)
    static void
    step_rigid_bodies_and_constraints(std::span<RigidBodyMm> bodies, std::span<XpbdDistanceConstraintMm> constraints,
                                      const SdfMmFn& sdf_mm_fn, std::int32_t dt_ms, Vec3Mm flood_vel_mm_s = {},
                                      std::int64_t water_y_mm = std::numeric_limits<std::int64_t>::min() / 2);
};

} // namespace islwe::physics
