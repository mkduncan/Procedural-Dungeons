#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// §12.3: a search through blocks gives the same way as one through single cells, whatever stands in the room.
namespace {

struct Bytes {
    const std::uint8_t* at;
    const std::uint8_t* end;

    std::int64_t next() { return (at < end) ? *at++ : 0; }
    std::int64_t range(std::int64_t lo, std::int64_t hi) {
        const std::int64_t high = next();
        return lo + (high * 256 + next()) % (hi - lo + 1);
    }
};

struct Solid {
    std::array<double, 3> middle{}, half{};
    double steepness{1.0}; // How much faster than a true distance its distance changes
    std::int64_t kind{0};  // 0 a box of rock, 1 a ball of rock, 2 a box of air, 3 a ball of air

    [[nodiscard]] double distance(const std::array<double, 3>& p) const {
        double outside = 0.0, inside = -1.0e9, from_middle = 0.0;
        for (std::size_t i = 0; i < 3u; ++i) {
            const double from_side = std::fabs(p[i] - middle[i]) - half[i];
            outside += std::max(from_side, 0.0) * std::max(from_side, 0.0);
            inside = std::max(inside, from_side);
            from_middle += (p[i] - middle[i]) * (p[i] - middle[i]);
        }
        if (kind % 2 == 1) return (std::sqrt(from_middle) - half[0]) * steepness;
        return (std::sqrt(outside) + std::min(inside, 0.0)) * steepness;
    }
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using islwe::Vec3Mm;
    using islwe::navigation::NavigationRuntime;
    if (size < 24u) return 0;
    Bytes in{data, data + size};

    const auto capabilities = static_cast<std::uint16_t>(in.next() & 63);
    const auto max_expansions = static_cast<std::size_t>(in.range(1, 1'500));
    const std::int64_t water_mm = in.range(-9'000, 9'000);
    const bool rock_all_around = (in.next() & 1) != 0;
    const bool only_one_chunk = (in.next() & 1) != 0;
    const bool room_at_both_ends = (in.next() & 3) != 0; // Otherwise most searches end where they begin
    const auto place = [&] {
        return Vec3Mm{in.range(-9'000, 9'000), in.range(-5'000, 5'000), in.range(-9'000, 9'000)};
    };
    const Vec3Mm start = place(), goal = place();

    std::vector<Solid> solids;
    while (in.end - in.at >= 14 && solids.size() < 24u) {
        Solid solid;
        solid.kind = in.next() & 3;
        constexpr std::array<double, 4> kSteepness{2.0, 2.0, 1.0, 0.5}; // At most twice as fast as a true one
        solid.steepness = kSteepness[static_cast<std::size_t>(in.next() & 3)];
        const Vec3Mm middle = place();
        solid.middle = {static_cast<double>(middle.x), static_cast<double>(middle.y), static_cast<double>(middle.z)};
        for (double& half : solid.half)
            half = static_cast<double>(in.range(50, 6'000));
        solids.push_back(solid);
    }
    if (room_at_both_ends) {
        for (const Vec3Mm& end : {start, goal}) {
            const std::array<double, 3> middle{static_cast<double>(end.x), static_cast<double>(end.y),
                                               static_cast<double>(end.z)};
            solids.push_back(Solid{middle, {1'200.0, 1'200.0, 1'200.0}, 1.0, 3});
        }
    }
    const NavigationRuntime::LocalSdfMmFn distance_mm = [&](Vec3Mm p) -> std::int64_t {
        const std::array<double, 3> at{static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z)};
        double d = rock_all_around ? -20'000.0 : 20'000.0;
        for (const Solid& solid : solids)
            d = (solid.kind < 2) ? std::min(d, solid.distance(at)) : std::max(d, -solid.distance(at));
        return std::llround(d);
    };
    const NavigationRuntime::ResidentChunkFn resident = [&](islwe::ChunkCoord3D c) {
        return !only_one_chunk || c == islwe::ChunkCoord3D{0, 0, 0};
    };

    const auto way = [&](std::int64_t steepness) {
        return NavigationRuntime::find_local_path_3d(start, goal, capabilities, distance_mm, water_mm, max_expansions,
                                                     resident, nullptr, steepness);
    };
    const auto by_cells = way(0), by_blocks = way(2);
    if (by_cells.found != by_blocks.found || by_cells.total_cost != by_blocks.total_cost ||
        by_cells.expansions != by_blocks.expansions || by_cells.waypoints_mm != by_blocks.waypoints_mm) {
        __builtin_trap();
    }
    return 0;
}
