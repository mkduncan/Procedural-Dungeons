#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/world/population.hpp"

#include <array>
#include <cstdint>
#include <optional>

// What shines in a world. The picture asks here, and so do the walk, the census and the tour that measure it.
namespace islwe::runtime {

enum class ShineOf : std::uint8_t {
    Place, // What the plan of a chunk lights
    HangingLantern,
    LampOfAPerson,
    Stalker,
    Tubeworms,
    Fungus,
    Hoist,
    Flare,
    Sparks,
    Waystone,
    GuideMark,
};

struct Shine {
    ShineOf of{ShineOf::Place};
    float up_m{0.0f}; // Above the place of the thing
    float reach_m{0.0f};
    std::array<float, 3> rgb{};
    float strength{0.0f};
};

struct LightSource {
    Shine shine{};
    Vec3Mm at_mm{}; // Where the light itself is
};

inline constexpr Shine kShineOfLantern{ShineOf::HangingLantern, 0.0f, 11.5f, {1.00f, 0.75f, 0.40f}, 1.65f};
inline constexpr Shine kShineOfFlare{ShineOf::Flare, 0.18f, 15.0f, {1.0f, 0.42f, 0.18f}, 2.35f};
inline constexpr Shine kShineOfSparks{ShineOf::Sparks, 0.0f, 5.5f, {1.0f, 0.68f, 0.28f}, 1.35f};
inline constexpr Shine kShineOfWaystone{ShineOf::Waystone, 0.75f, 9.5f, {1.00f, 0.82f, 0.28f}, 1.45f};
inline constexpr Shine kShineOfBeacon{ShineOf::Waystone, 0.75f, 14.0f, {0.30f, 1.00f, 0.86f}, 2.15f};
inline constexpr Shine kShineOfGuideMark{ShineOf::GuideMark, 0.35f, 7.5f, {0.28f, 0.96f, 0.84f}, 1.25f};

[[nodiscard]] constexpr std::optional<Shine> shine_of(world::InteractiveKind kind, std::uint8_t subtype) noexcept {
    using world::InteractiveKind;
    if (kind == InteractiveKind::NpcExplorer)
        return Shine{ShineOf::LampOfAPerson, 1.15f, 11.0f, {1.0f, 0.76f, 0.42f}, 1.55f};
    if (kind == InteractiveKind::HostilePredator && subtype == 0u)
        return Shine{ShineOf::Stalker, 1.05f, 7.5f, {0.22f, 0.95f, 0.88f}, 1.25f};
    if (kind == InteractiveKind::HarvestableFlora && subtype == 2u)
        return Shine{ShineOf::Tubeworms, 0.85f, 8.5f, {1.00f, 0.28f, 0.24f}, 1.35f};
    if (kind == InteractiveKind::HarvestableFlora)
        return Shine{ShineOf::Fungus, 0.65f, 9.5f, {0.20f, 0.98f, 0.82f}, 1.55f};
    if (kind == InteractiveKind::HoistLift) return Shine{ShineOf::Hoist, 2.0f, 11.5f, {1.0f, 0.72f, 0.36f}, 1.55f};
    return std::nullopt;
}

} // namespace islwe::runtime
