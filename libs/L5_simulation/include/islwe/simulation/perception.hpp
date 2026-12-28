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
[[nodiscard]] bool ranks_before(const ObservationEvidence& a, const ObservationEvidence& b) noexcept;

// Questions to the distance field, to bound and to test the work of one step
struct PerceptionWork {
    std::size_t lines{0};
    std::size_t distance_samples{0};
    std::size_t path_steps{0};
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
// clear line, of the kMaxLightsTried strongest. Lights that add less than 1 millilux are left out. The lamp's own
// housing, kLampMm around it, does not count as an obstacle.
inline constexpr std::size_t kMaxLitBy = 4;
inline constexpr std::size_t kMaxLightsTried = 12;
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

// ---------------------------------------------------------------------------------------------------------------------
// ALG-PERCEPTION-HEARING-v3

inline constexpr std::array<std::int32_t, 4> kSoundBandHz = {125, 500, 2'000, 8'000};
using SoundBandsDb = std::array<std::int32_t, 4>;

[[nodiscard]] SoundBandsDb footstep_bands(std::int32_t db) noexcept; // Loudest at 500 Hz
[[nodiscard]] SoundBandsDb hammer_bands(std::int32_t db) noexcept;   // Loudest at 2 kHz

struct SoundWay {
    std::int64_t length_mm{0};
    std::int32_t bends{0};
    std::int32_t closed_doors{0};
};

// Level of the loudest band at the end of the way, in tenths of a decibel: 6 dB less for every doubling of a length of
// 1 m, 4.5 dB less for every bend and 18 dB for every closed door; a band above the cut-off
// 18,000 Hz * 2^(-0.65 (bends + 2 doors)) loses another 12 dB per octave.
[[nodiscard]] std::int32_t sound_level_ddb(const SoundBandsDb& source, const SoundWay& way) noexcept;

// A shut gate as sound meets it: a box. Each one that a line crosses is a closed door.
struct ShutGate {
    Vec3Mm at_mm{};
    Vec3Mm half_mm{};
};
[[nodiscard]] std::int32_t gates_between(Vec3Mm a, Vec3Mm b, const std::vector<ShutGate>& gates) noexcept;

// A point that a place has a clear line to, and whether a closed door stands on that line
struct SoundReach {
    int point{0};
    bool closed_door{false};
};

// The ways of sound through a cave. Points are places in rooms and passages; a leg joins two of them that have a clear
// line, and can pass a closed door. A way bends at every point that it passes. Spreading starts at the source, once
// for all listeners.
class SoundField {
public:
    static constexpr int kDoorUnits = 4; // 18 dB in bends of 4.5 dB
    static constexpr int kMaxUnits = 9;  // 40.5 dB
    static constexpr std::int64_t kMaxWayMm = 128'000;

    int add_point(Vec3Mm at_mm);
    void add_leg(int a, int b, bool closed_door);
    [[nodiscard]] Vec3Mm point(int i) const { return points_[static_cast<std::size_t>(i)].at_mm; }

    void spread(Vec3Mm source_mm, const std::vector<SoundReach>& from_source, PerceptionWork& work);

    // The loudest way that ends with the straight line from the point to the listener; empty if no sound reaches it
    [[nodiscard]] std::optional<SoundWay> way_through(SoundReach last, Vec3Mm listener_mm,
                                                      const SoundBandsDb& source) const;
    [[nodiscard]] std::int64_t shortest_mm(int point) const; // Of all ways to the point; -1 if there is none

private:
    struct Leg {
        int to{0};
        std::int64_t length_mm{0};
        bool closed_door{false};
    };
    static constexpr int kMaxDoors = kMaxUnits / kDoorUnits;
    static_assert((kMaxUnits + 1) * (kMaxDoors + 1) <= 64);
    struct Point {
        Vec3Mm at_mm{};
        std::vector<Leg> legs;
        std::uint64_t populated_mask{0};
        // By units, and by closed doors passed
        std::array<std::array<std::int64_t, kMaxDoors + 1>, kMaxUnits + 1> length_mm{};
    };
    std::vector<Point> points_;
};

struct HearingQuery {
    WorldTime now{};
    StableId source_id{};
    Vec3Mm source_mm{};
    SoundBandsDb source_db{};
    Vec3Mm ear_mm{};
    std::int32_t threshold_db{22};
    std::int32_t noise_db{0}; // What the listener's own room drowns
    std::vector<ShutGate> shut_gates;
};

// `mycelial_cord` (§11.2): a step on the web is felt up to 20 m along the ways through the cave, however quiet it is
// and however loud the room. Only for a listener whose room the web reaches; levels and noise of the query do not
// count.
inline constexpr std::int64_t kWebReachMm = 20'000;
[[nodiscard]] std::optional<ObservationEvidence> perceive_by_web(const HearingQuery& q, const SoundField& field,
                                                                 const std::vector<int>& nearby,
                                                                 const DistanceMmFn& distance_mm, PerceptionWork& work);
[[nodiscard]] std::optional<ObservationEvidence>
perceive_by_web_indirect(const HearingQuery& q, const SoundField& field, const std::vector<int>& nearby,
                         const DistanceMmFn& distance_mm, PerceptionWork& work);

// By the straight line if it is clear, otherwise by the loudest way whose last point the listener has a clear line to.
// `nearby` are the points of the listener's room.
[[nodiscard]] std::optional<ObservationEvidence> perceive_by_hearing(const HearingQuery& q, const SoundField& field,
                                                                     const std::vector<int>& nearby,
                                                                     const DistanceMmFn& distance_mm,
                                                                     PerceptionWork& work);
[[nodiscard]] std::optional<ObservationEvidence>
perceive_by_hearing_indirect(const HearingQuery& q, const SoundField& field, const std::vector<int>& nearby,
                             const DistanceMmFn& distance_mm, PerceptionWork& work);

// ---------------------------------------------------------------------------------------------------------------------
// ALG-PERCEPTION-CHEMICAL-v3

inline constexpr std::int32_t kScentThresholdQ16 = 16'384;

struct ScentTrace {
    StableId plume_id{};
    ChunkCoord3D upwind{}; // The room from which the air brings the scent, or the own room
    bool from_here{false}; // The source is in the own room
    std::int32_t strength_q16{0};
};

// The scent in a room and where its air brings it from: the neighbouring room with the strongest scent from which air
// flows in. Empty below kScentThresholdQ16. The scent grid of Hcal has one value per room.
[[nodiscard]] std::optional<ScentTrace> trace_scent(const world::World& w, ChunkCoord3D room);

} // namespace islwe::simulation
