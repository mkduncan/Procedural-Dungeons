#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace islwe::navigation {

// Two-Tier Hierarchical 3D Navigation Runtime (§12.3)
struct MacroPathResult {
    bool found{false};
    std::vector<ChunkCoord3D> chunks;
    std::int64_t total_cost{0};
};

struct LocalPathResult {
    bool found{false};
    std::vector<Vec3Mm> waypoints_mm;
    std::int64_t total_cost{0};
};

class NavigationRuntime {
public:
    // Portal connectivity predicate: given (c, axis [0=X,1=Y,2=Z], dir [+1 or -1]),
    // returns capability bitmask (0 if closed).
    using PortalMaskFn = std::function<std::uint16_t(ChunkCoord3D from, int axis, int dir)>;
    using LocalSdfMmFn = std::function<std::int64_t(Vec3Mm pos_mm)>;
    using ResidentChunkFn = std::function<bool(ChunkCoord3D chunk)>;

    // Tier 1: A* over Z^3 PortalGraph filtered by capability mask (Walk|Crawl|Climb|Swim|Dive|Fly|Minecart|Hoist)
    [[nodiscard]] static MacroPathResult find_macro_path_3d(ChunkCoord3D start, ChunkCoord3D goal,
                                                            std::uint16_t agent_capability_mask,
                                                            const PortalMaskFn& portal_fn,
                                                            std::int64_t search_radius_chunks = 16);

    // Tier 2: Local 3D voxel/ledge/fluid A* (512 mm cell) inside resident chunk(s) & optional Tier 1 macro corridor
    // (§12.3, AP5-B10, AP5-D4)
    [[nodiscard]] static LocalPathResult
    find_local_path_3d(Vec3Mm start_mm, Vec3Mm goal_mm, std::uint16_t agent_capability_mask,
                       const LocalSdfMmFn& sdf_mm_fn, std::int64_t water_y_mm = -1'000'000LL,
                       std::size_t max_expansions = 4096u, const ResidentChunkFn& is_chunk_resident = {},
                       const std::vector<ChunkCoord3D>* macro_corridor = nullptr);
};

} // namespace islwe::navigation
