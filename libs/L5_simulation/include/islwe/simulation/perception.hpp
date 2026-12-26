#pragma once
// What one creature sees, hears and smells in one step (§11.4): evidence, made anew every step. What a creature
// believes afterwards is a BeliefRecord of Kappa.

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

namespace islwe::simulation {

enum class Sense : std::uint8_t { Sight = 0, Hearing = 1, Smell = 2 };

struct ObservationEvidence {
    WorldTime detection_tick{};
    StableId source_id{};
    Sense sense{Sense::Sight};
    Vec3Mm place_mm{};              // The source, or the passage through which its sound or scent came
    bool exact{false};              // place_mm is the source itself
    std::int32_t confidence_q16{0}; // 1 .. 65,536
};

// Order (detection_tick, source_id, sense)
void rank_evidence(std::vector<ObservationEvidence>& evidence);

// Questions to the distance field, to bound and to test the work of one step
struct PerceptionWork {
    std::size_t lines{0};
    std::size_t distance_samples{0};
};

using DistanceMmFn = std::function<std::int64_t(Vec3Mm)>;

// Whether nothing solid lies on the straight line between two points. The distance may be up to twice as steep as a
// true one. A line that needs more than kMaxLineSamples questions counts as blocked.
inline constexpr std::size_t kMaxLineSamples = 160;
[[nodiscard]] bool clear_line(Vec3Mm from, Vec3Mm to, const DistanceMmFn& distance_mm, PerceptionWork& work);

// ---------------------------------------------------------------------------------------------------------------------
// ALG-PERCEPTION-VISION-v3

struct PointLight {
    StableId id{};
    Vec3Mm at_mm{};
    std::int64_t millicandela{0};
};

// Illuminance at a point in millilux: the inverse square law over the kMaxLitBy strongest lights that reach it on a
// clear line. Lights that add less than 1 millilux are left out. The lamp's own housing, kLampMm around it, does not
// count as an obstacle.
inline constexpr std::size_t kMaxLitBy = 4;
inline constexpr std::int64_t kLampMm = 600;
inline constexpr std::int64_t kOwnLampMlx = 5'500; // On the one who carries it
[[nodiscard]] std::int64_t illuminance_mlx(Vec3Mm at_mm, const std::vector<PointLight>& lights,
                                           const DistanceMmFn& distance_mm, PerceptionWork& work);

struct VisionQuery {
    WorldTime now{};
    StableId target_id{};
    Vec3Mm eye_mm{};
    std::array<Vec3Mm, 2> target_mm{}; // Head and body: one of them is enough
    std::int64_t target_mlx{0};
    std::int32_t acuity_mm{120}; // Range in millimetres per square root of a millilux
    bool blind{false};
};

// 40 m at most. Nothing without light, for a blind observer, or without a clear line.
[[nodiscard]] std::int64_t sight_range_mm(std::int64_t target_mlx, std::int32_t acuity_mm) noexcept;
[[nodiscard]] std::optional<ObservationEvidence>
perceive_by_sight(const VisionQuery& q, const DistanceMmFn& distance_mm, PerceptionWork& work);

} // namespace islwe::simulation
