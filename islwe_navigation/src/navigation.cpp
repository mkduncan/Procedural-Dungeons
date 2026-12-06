#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <queue>

namespace islwe::navigation {

namespace {

inline std::int64_t manhattan3(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return std::llabs(a.x - b.x) + std::llabs(a.y - b.y) + std::llabs(a.z - b.z);
}

struct GridCell {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(GridCell, GridCell) noexcept = default;
    friend constexpr auto operator<=>(GridCell, GridCell) noexcept = default;
};

inline std::int64_t manhattan_grid(GridCell a, GridCell b) noexcept {
    return std::llabs(a.x - b.x) + std::llabs(a.y - b.y) + std::llabs(a.z - b.z);
}

} // namespace

MacroPathResult NavigationRuntime::find_macro_path_3d(ChunkCoord3D start, ChunkCoord3D goal,
                                                      std::uint8_t agent_capability_mask, const PortalMaskFn& portal_fn,
                                                      std::int64_t search_radius_chunks) {
    MacroPathResult res{};
    if (!portal_fn) return res;
    if (start == goal) {
        res.found = true;
        res.chunks.push_back(start);
        return res;
    }

    struct OpenItem {
        std::int64_t f{};
        std::int64_t g{};
        ChunkCoord3D c{};
        bool operator>(const OpenItem& o) const noexcept {
            if (f != o.f) return f > o.f;
            if (g != o.g) return g > o.g;
            return c > o.c;
        }
    };

    std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open;
    std::map<ChunkCoord3D, std::int64_t> best_g;
    std::map<ChunkCoord3D, ChunkCoord3D> came_from;

    best_g[start] = 0;
    open.push(OpenItem{manhattan3(start, goal) * 10, 0, start});

    static constexpr int kDirs[6][4] = {
        {1, 0, 0, 0}, {-1, 0, 0, 0}, {0, 1, 0, 1}, {0, -1, 0, 1}, {0, 0, 1, 2}, {0, 0, -1, 2},
    };

    while (!open.empty()) {
        const OpenItem cur = open.top();
        open.pop();
        if (cur.c == goal) {
            res.found = true;
            res.total_cost = cur.g;
            ChunkCoord3D p = goal;
            while (!(p == start)) {
                res.chunks.push_back(p);
                p = came_from[p];
            }
            res.chunks.push_back(start);
            std::reverse(res.chunks.begin(), res.chunks.end());
            return res;
        }
        auto git = best_g.find(cur.c);
        if (git != best_g.end() && cur.g > git->second) continue;

        for (const auto& d : kDirs) {
            const ChunkCoord3D nb{cur.c.x + d[0], cur.c.y + d[1], cur.c.z + d[2]};
            if (std::llabs(nb.x - start.x) > search_radius_chunks ||
                std::llabs(nb.y - start.y) > search_radius_chunks ||
                std::llabs(nb.z - start.z) > search_radius_chunks) {
                continue;
            }
            const int sign = d[0] + d[1] + d[2];
            const std::uint8_t edge_mask = portal_fn(cur.c, d[3], sign);
            if ((edge_mask & agent_capability_mask) == 0u) continue;

            const std::int64_t step_cost = (d[3] == 1) ? 14 : 10; // Vertical shafts slightly pricier than flat drifts
            const std::int64_t ng = cur.g + step_cost;
            auto it = best_g.find(nb);
            if (it == best_g.end() || ng < it->second) {
                best_g[nb] = ng;
                came_from[nb] = cur.c;
                open.push(OpenItem{ng + manhattan3(nb, goal) * 10, ng, nb});
            }
        }
    }
    return res;
}

LocalPathResult NavigationRuntime::find_local_path_3d(Vec3Mm start_mm, Vec3Mm goal_mm,
                                                      std::uint8_t agent_capability_mask, const LocalSdfMmFn& sdf_mm_fn,
                                                      std::int64_t water_y_mm, std::size_t max_expansions) {
    LocalPathResult res{};
    if (!sdf_mm_fn) return res;
    constexpr std::int64_t kCellMm = 512LL; // 512 mm local 3D voxel cell (§11.2)

    auto to_cell = [](Vec3Mm p) -> GridCell {
        return GridCell{floor_div(p.x, kCellMm), floor_div(p.y, kCellMm), floor_div(p.z, kCellMm)};
    };
    auto to_mm = [](GridCell g) -> Vec3Mm {
        return Vec3Mm{g.x * kCellMm + kCellMm / 2, g.y * kCellMm + kCellMm / 2, g.z * kCellMm + kCellMm / 2};
    };

    const GridCell s = to_cell(start_mm);
    const GridCell g = to_cell(goal_mm);
    if (s == g) {
        res.found = true;
        res.waypoints_mm.push_back(goal_mm);
        return res;
    }

    const bool can_fly = (agent_capability_mask & static_cast<std::uint8_t>(world::TraversalCapability::Fly)) != 0u;
    const bool can_climb = (agent_capability_mask & static_cast<std::uint8_t>(world::TraversalCapability::Climb)) != 0u;
    const bool can_swim = (agent_capability_mask & static_cast<std::uint8_t>(world::TraversalCapability::Swim)) != 0u;
    const bool can_dive = (agent_capability_mask & static_cast<std::uint8_t>(world::TraversalCapability::Dive)) != 0u;

    struct OpenItem {
        std::int64_t f{};
        std::int64_t g{};
        GridCell c{};
        bool operator>(const OpenItem& o) const noexcept {
            if (f != o.f) return f > o.f;
            if (g != o.g) return g > o.g;
            return c > o.c;
        }
    };

    std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open;
    std::map<GridCell, std::int64_t> best_g;
    std::map<GridCell, GridCell> came_from;

    best_g[s] = 0;
    open.push(OpenItem{manhattan_grid(s, g) * 10, 0, s});

    static constexpr int kDirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};

    std::size_t expanded = 0;
    while (!open.empty() && expanded < max_expansions) {
        const OpenItem cur = open.top();
        open.pop();
        ++expanded;

        if (cur.c == g) {
            res.found = true;
            res.total_cost = cur.g;
            GridCell p = g;
            while (!(p == s)) {
                res.waypoints_mm.push_back(to_mm(p));
                p = came_from[p];
            }
            res.waypoints_mm.push_back(start_mm);
            std::reverse(res.waypoints_mm.begin(), res.waypoints_mm.end());
            return res;
        }
        auto git = best_g.find(cur.c);
        if (git != best_g.end() && cur.g > git->second) continue;

        for (const auto& d : kDirs) {
            const GridCell nb{cur.c.x + d[0], cur.c.y + d[1], cur.c.z + d[2]};
            const Vec3Mm p_mm = to_mm(nb);
            // Must be inside open void (sdf < -200 mm)
            if (sdf_mm_fn(p_mm) >= -200LL) continue;

            const bool underwater = (p_mm.y < water_y_mm - 500LL);
            if (underwater && !can_dive && !can_fly) continue;
            const bool swimming = (p_mm.y < water_y_mm);
            if (swimming && !can_swim && !can_dive && !can_fly) continue;

            // Vertical upward step requires climb, swim/dive, or fly
            if (d[1] > 0 && !can_climb && !can_fly && !swimming) {
                // Allow stepping up only if solid ground right below neighbor
                if (sdf_mm_fn(Vec3Mm{p_mm.x, p_mm.y - kCellMm, p_mm.z}) < 0) continue;
            }

            const std::int64_t step_cost = (d[1] != 0) ? 14 : 10;
            const std::int64_t ng = cur.g + step_cost;
            auto it = best_g.find(nb);
            if (it == best_g.end() || ng < it->second) {
                best_g[nb] = ng;
                came_from[nb] = cur.c;
                open.push(OpenItem{ng + manhattan_grid(nb, g) * 10, ng, nb});
            }
        }
    }
    return res;
}

} // namespace islwe::navigation
