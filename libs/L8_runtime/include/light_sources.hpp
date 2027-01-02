#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/render/render_types.hpp"
#include "islwe/world/population.hpp"

#include <array>
#include <cstdint>
#include <optional>

// What shines in a world. The picture asks here, and so do the walk, the census and the tour that measure it.
namespace islwe::runtime {

enum class ShineOf : std::uint8_t {
    Place, // What burns or glows in a mine, a dungeon or a settlement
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
    std::array<float, 3> rgb{}; // Of luminance 1
    float candela{0.0f};
    bool burns{false}; // A flame flickers a little
};

struct LightSource {
    Shine shine{};
    Vec3Mm at_mm{}; // Where the light itself is
};

// How strong each of them is stands in §11.4: 150 cd for a flare, 15 for the lamp of a room, 10 for one that hangs or
// is carried by somebody, and 0.3 for what glows.
inline constexpr std::array<float, 3> kFlameRgb = render::of_luminance_one({1.00f, 0.66f, 0.34f});
inline constexpr std::array<float, 3> kGlowRgb = render::of_luminance_one({0.22f, 0.98f, 0.80f});
inline constexpr Shine kShineOfLantern{ShineOf::HangingLantern, 0.0f, 20.0f, kFlameRgb, 10.0f, true};
inline constexpr Shine kShineOfFlare{ShineOf::Flare, 0.18f, 40.0f, render::of_luminance_one({1.0f, 0.42f, 0.18f}),
                                     150.0f,         true};
inline constexpr Shine kShineOfSparks{
    ShineOf::Sparks, 0.0f, 8.0f, render::of_luminance_one({1.0f, 0.68f, 0.28f}), 1.0f, false};
inline constexpr Shine kShineOfWaystone{
    ShineOf::Waystone, 0.75f, 9.0f, render::of_luminance_one({1.00f, 0.82f, 0.28f}), 1.0f, false};
inline constexpr Shine kShineOfBeacon{ShineOf::Waystone, 0.75f, 14.0f, kGlowRgb, 4.0f, false};
inline constexpr Shine kShineOfGuideMark{ShineOf::GuideMark, 0.35f, 6.0f, kGlowRgb, 0.3f, false};

[[nodiscard]] constexpr std::optional<Shine> shine_of(world::InteractiveKind kind, std::uint8_t subtype) noexcept {
    using world::InteractiveKind;
    if (kind == InteractiveKind::NpcExplorer)
        return Shine{ShineOf::LampOfAPerson, 1.15f, 20.0f, kFlameRgb, 10.0f, true};
    if (kind == InteractiveKind::HostilePredator && subtype == 0u)
        return Shine{ShineOf::Stalker, 1.05f, 6.0f, kGlowRgb, 0.3f, false};
    if (kind == InteractiveKind::HarvestableFlora && subtype == 2u)
        return Shine{ShineOf::Tubeworms, 0.85f, 6.0f, render::of_luminance_one({1.00f, 0.28f, 0.24f}), 0.3f, false};
    if (kind == InteractiveKind::HarvestableFlora) return Shine{ShineOf::Fungus, 0.65f, 6.0f, kGlowRgb, 0.3f, false};
    if (kind == InteractiveKind::HoistLift) return Shine{ShineOf::Hoist, 2.0f, 20.0f, kFlameRgb, 10.0f, true};
    return std::nullopt;
}

// Who is far away stands in a herd and not one by one. What shines of them is to be seen all the same.
[[nodiscard]] constexpr bool is_to_be_seen(world::RealizationTier level, bool shines) noexcept {
    return level >= (shines ? world::RealizationTier::R2 : world::RealizationTier::R3);
}

} // namespace islwe::runtime
