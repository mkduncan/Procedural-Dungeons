#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <queue>
#include <unordered_map>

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

} // namespace

MacroPathResult NavigationRuntime::find_macro_path_3d(ChunkCoord3D start, ChunkCoord3D goal,
                                                      std::uint16_t agent_capability_mask,
                                                      const PortalMaskFn& portal_fn,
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
            const std::uint16_t edge_mask = portal_fn(cur.c, d[3], sign);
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
                                                      std::uint16_t agent_capability_mask,
                                                      const LocalSdfMmFn& sdf_mm_fn, std::int64_t water_y_mm,
                                                      std::size_t max_expansions,
                                                      const ResidentChunkFn& is_chunk_resident,
                                                      const std::vector<ChunkCoord3D>* macro_corridor) {
    LocalPathResult res{};
    if (!sdf_mm_fn || agent_capability_mask == 0u) return res;
    constexpr std::int64_t kCellMm = 512LL; // 512 mm local 3D voxel cell (§12.3)
    constexpr int kMaxDropCells = 4;        // <= 2.048 m safe drop without Fly/Climb/Swim

    auto to_cell = [](Vec3Mm p) -> GridCell {
        return GridCell{floor_div(p.x, kCellMm), floor_div(p.y, kCellMm), floor_div(p.z, kCellMm)};
    };
    auto to_mm = [](GridCell g) -> Vec3Mm {
        return Vec3Mm{g.x * kCellMm + kCellMm / 2, g.y * kCellMm + kCellMm / 2, g.z * kCellMm + kCellMm / 2};
    };
    auto to_chunk = [](Vec3Mm p) -> ChunkCoord3D {
        return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm),
                            floor_div(p.z, kChunkExtentMm)};
    };
    auto chunk_allowed = [&](Vec3Mm p) -> bool {
        const ChunkCoord3D cc = to_chunk(p);
        if (is_chunk_resident && !is_chunk_resident(cc)) return false;
        if (macro_corridor && !macro_corridor->empty()) {
            if (std::find(macro_corridor->begin(), macro_corridor->end(), cc) == macro_corridor->end()) {
                return false;
            }
        }
        return true;
    };

    if (!chunk_allowed(start_mm) || !chunk_allowed(goal_mm)) return res;

    const GridCell s = to_cell(start_mm);
    const GridCell g = to_cell(goal_mm);
    if (s == g) {
        res.found = true;
        res.waypoints_mm.push_back(goal_mm);
        return res;
    }

    const bool can_walk = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Walk)) != 0u;
    const bool can_crawl =
        (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Crawl)) != 0u;
    const bool can_climb =
        (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Climb)) != 0u;
    const bool can_swim = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Swim)) != 0u;
    const bool can_dive = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Dive)) != 0u;
    const bool can_fly = (agent_capability_mask & static_cast<std::uint16_t>(world::TraversalCapability::Fly)) != 0u;

    // Memoize SDF evaluations per discrete 512 mm GridCell (15-20x speedup on expensive 3D world SDFs)
    struct GridCellHash {
        std::size_t operator()(const GridCell& c) const noexcept {
            const std::uint64_t ux = static_cast<std::uint64_t>(c.x) * 0x9E3779B97F4A7C15ull;
            const std::uint64_t uy = static_cast<std::uint64_t>(c.y) * 0xBF58476D1CE4E5B9ull;
            const std::uint64_t uz = static_cast<std::uint64_t>(c.z) * 0x94D049BB133111EBull;
            return static_cast<std::size_t>(ux ^ (uy >> 1) ^ (uz << 1));
        }
    };
    std::unordered_map<GridCell, std::int64_t, GridCellHash> sdf_cell_cache;
    sdf_cell_cache.reserve(std::min<std::size_t>(max_expansions * 4u, 16384u));
    auto sample_cell_sdf = [&](GridCell cell) -> std::int64_t {
        if (auto it = sdf_cell_cache.find(cell); it != sdf_cell_cache.end()) return it->second;
        const std::int64_t d = sdf_mm_fn(to_mm(cell));
        sdf_cell_cache.emplace(cell, d);
        return d;
    };

    // Infer whether caller passes foot-level (floor 1 cell down) or waist-level (floor 2 cells down) reference height
    const int support_reach = (sample_cell_sdf(GridCell{s.x, s.y - 1, s.z}) <= 100LL) ? 1 : 2;

    auto floor_depth_cells = [&](GridCell cell, int max_check) -> int {
        for (int k = 1; k <= max_check; ++k) {
            if (sample_cell_sdf(GridCell{cell.x, cell.y - k, cell.z}) <= 100LL) {
                return k;
            }
        }
        return -1;
    };

    // Exact SDF floor elevation (mm) to enforce PhysicsWorld::move_character's 450 mm max step-up (§12.1, 2.13)
    constexpr std::int64_t kMaxWalkStepUpMm = 450LL;
    std::unordered_map<GridCell, std::int64_t, GridCellHash> floor_y_cache;
    floor_y_cache.reserve(std::min<std::size_t>(max_expansions * 2u, 4096u));
    auto find_floor_y_mm = [&](GridCell cell, int floor_k) -> std::int64_t {
        if (auto it = floor_y_cache.find(cell); it != floor_y_cache.end()) return it->second;
        const Vec3Mm c_mm = to_mm(cell);
        std::int64_t lo = c_mm.y - static_cast<std::int64_t>(std::max(1, floor_k)) * kCellMm - (kCellMm / 2LL);
        std::int64_t hi = c_mm.y;
        std::int64_t ans = hi;
        if (sdf_mm_fn(Vec3Mm{c_mm.x, lo, c_mm.z}) > 0LL) {
            ans = lo;
        } else {
            for (int iter = 0; iter < 10; ++iter) {
                const std::int64_t mid = lo + (hi - lo) / 2LL;
                if (sdf_mm_fn(Vec3Mm{c_mm.x, mid, c_mm.z}) <= 0LL) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            ans = hi;
        }
        floor_y_cache.emplace(cell, ans);
        return ans;
    };

    auto has_walk_clearance = [&](GridCell cell, int floor_k) -> bool {
        // Standing clearance ~1,800 mm above floor: verify open headroom 2 & 3 cells above floor cell
        const std::int64_t floor_y_cell = (floor_k > 0) ? (cell.y - floor_k) : (cell.y - 1);
        return sample_cell_sdf(GridCell{cell.x, floor_y_cell + 2, cell.z}) > 100LL &&
               sample_cell_sdf(GridCell{cell.x, floor_y_cell + 3, cell.z}) > 100LL;
    };

    auto heuristic = [](GridCell a, GridCell b) noexcept -> std::int64_t {
        const std::int64_t dh = std::llabs(a.x - b.x) + std::llabs(a.z - b.z);
        const std::int64_t dv = std::llabs(a.y - b.y);
        return std::max(dh, dv) * 10LL;
    };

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
    open.push(OpenItem{heuristic(s, g), 0, s});

    // 6 cardinal moves + 4 diagonal 1-cell step-ups + 4 diagonal 1-cell step-downs for stairs, ramps & ledges
    static constexpr int kMoves[14][3] = {
        {1, 0, 0},  {-1, 0, 0},  {0, 0, 1},  {0, 0, -1}, // Horizontal
        {0, 1, 0},  {0, -1, 0},                          // Pure vertical (climb/swim/fly/drop)
        {1, 1, 0},  {-1, 1, 0},  {0, 1, 1},  {0, 1, -1}, // 1-cell step-up (stairs / ledges)
        {1, -1, 0}, {-1, -1, 0}, {0, -1, 1}, {0, -1, -1} // 1-cell step-down (stairs / safe ledges)
    };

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

        const Vec3Mm cur_mm = to_mm(cur.c);
        const bool cur_swimming = (cur_mm.y < water_y_mm);

        for (const auto& d : kMoves) {
            const GridCell nb{cur.c.x + d[0], cur.c.y + d[1], cur.c.z + d[2]};
            const Vec3Mm p_mm = to_mm(nb);

            // Resident chunk & Tier 1 macro corridor constraint (AP5-B10, AP5-D4)
            if (!chunk_allowed(p_mm)) continue;

            // Must be inside open void (sdf > +200 mm)
            if (sample_cell_sdf(nb) <= 200LL) continue;

            const bool underwater = (p_mm.y < water_y_mm - 500LL);
            if (underwater && !can_dive && !can_fly) continue;
            const bool swimming = (p_mm.y < water_y_mm);
            if (swimming && !can_swim && !can_dive && !can_fly) continue;

            const bool horiz = (d[0] != 0 || d[2] != 0);
            const bool free_3d = can_fly || swimming || cur_swimming;
            int fdepth = -1;

            if (!free_3d) {
                if (horiz && d[1] == 0) {
                    // Horizontal ground/crawl move: must have walk/crawl/climb and solid floor support (no mid-air
                    // bridge!)
                    if (!can_walk && !can_crawl && !can_climb) continue;
                    fdepth = floor_depth_cells(nb, support_reach);
                    if (fdepth < 0) continue;
                    if (!can_climb) {
                        const int cur_fd = floor_depth_cells(cur.c, support_reach);
                        if (cur_fd >= 0) {
                            const std::int64_t rise_mm = find_floor_y_mm(nb, fdepth) - find_floor_y_mm(cur.c, cur_fd);
                            if (rise_mm > kMaxWalkStepUpMm) continue;
                        }
                    }
                } else if (horiz && d[1] > 0) {
                    // 1-cell step-up (stairs/ramp/ledge): requires walk/crawl/climb, supported upper tread, headroom
                    // AND actual floor rise <= 450 mm when non-climbing (matches PhysicsWorld::move_character, 2.13)
                    if (!can_walk && !can_crawl && !can_climb) continue;
                    fdepth = floor_depth_cells(nb, support_reach);
                    if (fdepth < 0) continue;
                    if (sample_cell_sdf(GridCell{cur.c.x, cur.c.y + 1, cur.c.z}) <= 100LL) continue;
                    if (!can_climb) {
                        const int cur_fd = floor_depth_cells(cur.c, support_reach);
                        if (cur_fd < 0) continue;
                        const std::int64_t rise_mm = find_floor_y_mm(nb, fdepth) - find_floor_y_mm(cur.c, cur_fd);
                        if (rise_mm > kMaxWalkStepUpMm) continue;
                    }
                } else if (horiz && d[1] < 0) {
                    // 1-cell step-down (stairs/safe drop): requires walk/crawl/climb, clear horizontal entry & landing
                    // within drop limit
                    if (!can_walk && !can_crawl && !can_climb) continue;
                    if (sample_cell_sdf(GridCell{nb.x, cur.c.y, nb.z}) <= 100LL) continue;
                    if (!can_climb) {
                        fdepth = floor_depth_cells(nb, kMaxDropCells);
                        if (fdepth < 0) continue;
                    }
                } else if (!horiz && d[1] > 0) {
                    // Pure vertical ascent: requires Climb (or Fly/Swim handled above)
                    if (!can_climb) continue;
                } else if (!horiz && d[1] < 0) {
                    // Pure vertical descent: Climb or safe bounded drop onto solid floor within kMaxDropCells
                    if (!can_climb) {
                        if (!can_walk && !can_crawl) continue;
                        fdepth = floor_depth_cells(nb, kMaxDropCells);
                        if (fdepth < 0) continue;
                    }
                }
            } else if (horiz && d[1] != 0) {
                // Prevent clipping through corner blocks on diagonal 3D moves
                if (sample_cell_sdf(GridCell{nb.x, cur.c.y, nb.z}) <= 100LL &&
                    sample_cell_sdf(GridCell{cur.c.x, nb.y, cur.c.z}) <= 100LL) {
                    continue;
                }
            }

            // Agent height clearance: Walk requires standing clearance (~1.8 m); Crawl fits 600 mm tubes (AP5-B10)
            std::int64_t clearance_penalty = 0;
            if (!can_fly && !underwater) {
                if (fdepth < 0) fdepth = floor_depth_cells(nb, support_reach);
                const bool fits_walk = has_walk_clearance(nb, fdepth);
                if (!fits_walk) {
                    if (!can_crawl) continue; // Walk-only agent cannot enter 600 mm crawl tube!
                    clearance_penalty = 8LL;  // Crawling is slower than walking
                }
            }

            const std::int64_t step_cost = ((d[1] != 0) ? 14LL : 10LL) + clearance_penalty;
            const std::int64_t ng = cur.g + step_cost;
            auto it = best_g.find(nb);
            if (it == best_g.end() || ng < it->second) {
                best_g[nb] = ng;
                came_from[nb] = cur.c;
                open.push(OpenItem{ng + heuristic(nb, g), ng, nb});
            }
        }
    }
    return res;
}

} // namespace islwe::navigation
