#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <functional>
#include <limits>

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
    LocomotionMode mode{LocomotionMode::Stand};
    std::int32_t radius_mm{320};
    std::int32_t height_mm{1800};
    std::int32_t eye_offset_mm{1720};
    std::int32_t stamina_ms{10'000};
    std::int32_t pulmonary_o2_ms{45'000};
    std::int32_t silt_turbidity_q16{0}; // 0..121242 (0.08 baseline -> 1.85 silt-out)
    std::uint8_t breathing_gas_zone{1}; // 0=FloorSump, 1=MidColumn, 2=DomeCrown
    std::int32_t footstep_db{42};
    bool grounded{false};
    bool mantled_this_step{false};
    bool silt_plume_triggered{false};
};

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
    bool near_ladder_or_rope{false};
    std::int64_t rock_mohs_q16{262'144}; // 4.0 Mohs default
    bool over_sediment_floor{false};
    bool in_sealed_air_bell{false};
    std::int32_t air_bell_o2_permille{209}; // >= 140 replenishes O2
};

// Telegraphed Combat & Survey-Hammer Strikes (§11.2)
enum class CombatPhase : std::uint8_t {
    Idle = 0,
    Windup = 1,
    ActiveArc = 2,
    Recovery = 3,
};

struct CombatSwingState {
    CombatPhase phase{CombatPhase::Idle};
    WorldTime phase_start{};
    std::int64_t windup_ms{180};
    std::int64_t active_ms{120};
    std::int64_t recovery_ms{240};
};

struct EcholocationProbeResult {
    bool hit_surface{false};
    std::int64_t distance_mm{0};
    bool hollow_behind_wall{false};
    std::int64_t wall_thickness_mm{10'000};
    float drumminess_pitch_ratio{1.0f}; // < 1.0 when wall_thickness_mm < 1800 mm!
};

class PhysicsWorld {
public:
    using SdfMmFn = std::function<std::int64_t(Vec3Mm pos_mm)>;

    // Authoritative millimetre 6-mode character controller (§11.1)
    // Floor search initializes strictly to INT64_MIN / 2 (never 0!).
    static void move_character(CharacterBody& body,
                               const MoveInput& input,
                               const EnvironmentProbe& env,
                               const SdfMmFn& sdf_mm_fn,
                               std::int32_t dt_ms);

    // Advances explicit Windup -> ActiveArc -> Recovery combat/strike state machine
    static void step_combat_swing(CombatSwingState& state, WorldTime now, bool trigger_swing) noexcept;

    // Survey-hammer acoustic raycast for echolocation distance & hollow-wall drumminess (< 1.8m) (§11.2, §14.1)
    [[nodiscard]] static EcholocationProbeResult survey_hammer_echolocation_probe(
        Vec3Mm origin_mm,
        Vec3Mm dir_q16,
        const SdfMmFn& sdf_mm_fn,
        std::int64_t max_range_mm = 48'000LL);
};

} // namespace islwe::physics
