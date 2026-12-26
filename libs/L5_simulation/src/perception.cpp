#include "islwe/simulation/perception.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "islwe/core/checked_math.hpp"

namespace islwe::simulation {

namespace {

std::int64_t length_mm(Vec3Mm a, Vec3Mm b) {
    const std::int64_t dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dy * dy + dz * dz)));
}

} // namespace

void rank_evidence(std::vector<ObservationEvidence>& evidence) {
    std::sort(evidence.begin(), evidence.end(), [](const ObservationEvidence& a, const ObservationEvidence& b) {
        return std::tie(a.detection_tick.ticks, a.source_id, a.sense) <
               std::tie(b.detection_tick.ticks, b.source_id, b.sense);
    });
}

bool clear_line(Vec3Mm from, Vec3Mm to, const DistanceMmFn& distance_mm, PerceptionWork& work) {
    ++work.lines;
    const std::int64_t len = length_mm(from, to);
    std::int64_t gone = 0;
    for (std::size_t i = 0; i < kMaxLineSamples; ++i) {
        const Vec3Mm at = (len == 0)
                              ? from
                              : Vec3Mm{from.x + (to.x - from.x) * gone / len, from.y + (to.y - from.y) * gone / len,
                                       from.z + (to.z - from.z) * gone / len};
        ++work.distance_samples;
        const std::int64_t room = distance_mm(at);
        if (room <= 0) return false;
        if (gone >= len) return true;
        gone = std::min(len, gone + std::max<std::int64_t>(100, room / 2));
    }
    return false;
}

std::int64_t illuminance_mlx(Vec3Mm at_mm, const std::vector<PointLight>& lights, const DistanceMmFn& distance_mm,
                             PerceptionWork& work) {
    struct Part {
        std::int64_t mlx;
        const PointLight* light;
    };
    std::vector<Part> parts;
    for (const auto& l : lights) {
        const std::int64_t d = std::max<std::int64_t>(300, length_mm(at_mm, l.at_mm));
        if (d > 100'000) continue;
        const std::int64_t mlx = l.millicandela * 1'000'000 / (d * d);
        if (mlx >= 1) parts.push_back({mlx, &l});
    }
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) {
        return (a.mlx != b.mlx) ? (a.mlx > b.mlx) : (a.light->id < b.light->id);
    });
    std::int64_t sum = 0;
    for (std::size_t i = 0; i < std::min(parts.size(), kMaxLitBy); ++i) {
        const Vec3Mm lamp = parts[i].light->at_mm;
        const std::int64_t d = length_mm(at_mm, lamp);
        const std::int64_t part = std::max<std::int64_t>(0, d - kLampMm);
        const Vec3Mm edge =
            (d == 0) ? at_mm
                     : Vec3Mm{at_mm.x + (lamp.x - at_mm.x) * part / d, at_mm.y + (lamp.y - at_mm.y) * part / d,
                              at_mm.z + (lamp.z - at_mm.z) * part / d};
        if (clear_line(at_mm, edge, distance_mm, work)) sum += parts[i].mlx;
    }
    return sum;
}

std::int64_t sight_range_mm(std::int64_t target_mlx, std::int32_t acuity_mm) noexcept {
    if (target_mlx <= 0) return 0;
    return std::min<std::int64_t>(40'000, static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(target_mlx))) *
                                              acuity_mm);
}

std::optional<ObservationEvidence> perceive_by_sight(const VisionQuery& q, const DistanceMmFn& distance_mm,
                                                     PerceptionWork& work) {
    if (q.blind) return std::nullopt;
    const std::int64_t range = sight_range_mm(q.target_mlx, q.acuity_mm);
    for (const Vec3Mm& at : q.target_mm) {
        const std::int64_t d = length_mm(q.eye_mm, at);
        if (range <= 0 || d > range || !clear_line(q.eye_mm, at, distance_mm, work)) continue;
        return ObservationEvidence{q.now, q.target_id, Sense::Sight,
                                   at,    true,        static_cast<std::int32_t>(65'536 - 32'768 * d / range)};
    }
    return std::nullopt;
}

} // namespace islwe::simulation
