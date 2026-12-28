#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/world/channels.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace islwe::navigation {

// Coarse route over chunks and local route over 512 mm cells (§12.3)
struct MacroPathResult {
    bool found{false};
    std::vector<ChunkCoord3D> chunks;
    std::int64_t total_cost{0};
};

struct LocalPathResult {
    bool found{false};
    std::vector<Vec3Mm> waypoints_mm; // Not found: the way to the reached place that is nearest to the goal
    std::int64_t total_cost{0};
    std::size_t expansions{0};
    std::size_t distance_samples{0};
};

// Cell of the local search: 512 mm (§12.3)
struct GridCell {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(GridCell, GridCell) noexcept = default;
    friend constexpr auto operator<=>(GridCell, GridCell) noexcept = default;
};

// Sparse octree over a distance function: one tree per chunk, leaves of 512 mm, built where a search looks.
// A block of up to 4,096 mm whose middle is far enough from every surface is one node. How far is decided by the
// steepness: how much faster than a true distance the function may change. 0 asks for every leaf on its own.
class SparseVolumeTree {
public:
    static constexpr std::int64_t kCellMm = 512;
    static constexpr std::int64_t kSolidMm = 100; // At most this: rock. More than kOpenMm: room for a body.
    static constexpr std::int64_t kOpenMm = 200;

    SparseVolumeTree(const std::function<std::int64_t(Vec3Mm)>& distance_mm, std::int64_t steepness)
        : distance_mm_(distance_mm), steepness_(steepness) {
        nodes_.reserve(256u);
    }

    // The distance in the middle of the cell, or for a uniform block a bound on the same side of both limits.
    [[nodiscard]] std::int64_t sample(GridCell cell);
    [[nodiscard]] std::size_t distance_samples() const noexcept { return samples_; }

private:
    static constexpr int kRootLevel = 6; // 64 leaves: one chunk
    static constexpr int kMaxUniformLevel = 3;
    struct Node {
        enum class State : std::uint8_t { Unknown, Known, Split };
        State state{State::Unknown};
        std::int32_t children{0};
        std::int64_t value{0};
    };
    const std::function<std::int64_t(Vec3Mm)>& distance_mm_;
    std::int64_t steepness_;
    std::size_t samples_{0};
    bool has_last_root_{false};
    GridCell last_root_{};
    std::int32_t last_root_idx_{0};
    std::map<GridCell, std::int32_t> roots_;
    std::vector<Node> nodes_;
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

    // ALG-NAV-VOLUME-SPARSE3D-v3: local A* over 512 mm cells inside resident chunk(s) & optional macro corridor
    // (§12.3). On the ground 14 moves: one step may rise 450 mm, a drop may be 2,048 mm deep, crawling needs 680 mm of
    // height. Flying and swimming use all 26 neighbours (cost 10, 14 or 17) and stay in the air or in the water.
    // Optional sign_sdf_mm_fn: faster predicate evaluator that must preserve (> 0 vs <= 0) for walkers
    // and (> SparseVolumeTree::kSolidMm vs <= kSolidMm) when Swim/Dive/Fly capabilities are set.
    [[nodiscard]] static LocalPathResult
    find_local_path_3d(Vec3Mm start_mm, Vec3Mm goal_mm, std::uint16_t agent_capability_mask,
                       const LocalSdfMmFn& sdf_mm_fn, std::int64_t water_y_mm = -1'000'000LL,
                       std::size_t max_expansions = 4096u, const ResidentChunkFn& is_chunk_resident = {},
                       const std::vector<ChunkCoord3D>* macro_corridor = nullptr, std::int64_t sdf_steepness = 0,
                       const LocalSdfMmFn& sign_sdf_mm_fn = {});
};

// Work of one route search: nodes taken from the open list on each level, and chunks visited to find connected areas.
struct HierNavStats {
    std::size_t macro_expansions{0};
    std::size_t region_expansions{0};
    std::size_t district_expansions{0};
    std::size_t area_chunks{0};
};

struct HierNavQuery {
    ChunkCoord3D start{};
    ChunkCoord3D goal{};
    std::uint16_t capability_mask{0};
    std::int64_t search_radius_chunks{16};
    std::function<bool(ChunkCoord3D)> allowed{};      // Empty: every chunk
    NavigationRuntime::PortalMaskFn unknown_portal{}; // Passages of chunks that are not in Gamma; empty: closed
};

// ALG-NAV-HIER-ASTAR-v3 (§12.3): Gamma_N, the passages of Gamma that a capability can use, searched on three levels.
// District portal graph: chunks. Region gateway graph: connected areas of districts. Macro route graph: connected areas
// of regions. A goal in the same or a neighbouring district is searched on the lowest level alone, which gives the
// cheapest way. Farther goals are searched from the top, each level inside the corridor of the level above.
class HierNavGraph {
public:
    static constexpr std::int64_t kDistrictChunks = 16;
    static constexpr std::int64_t kRegionChunks = 128;

    // Takes over the passages of w.Gamma. Costs nothing while w.N.version is unchanged.
    void refresh(const world::World& w);

    // How often refresh had to go through all passages
    [[nodiscard]] std::uint64_t scans() const noexcept { return scans_; }

    // Capabilities that can use the passage; empty if neither chunk has joined the world, so nobody knows it yet.
    [[nodiscard]] std::optional<std::uint16_t> portal_mask(ChunkCoord3D from, int axis, int dir) const;

    [[nodiscard]] MacroPathResult find_path(const HierNavQuery& q, HierNavStats* stats = nullptr);

private:
    struct ChunkNode {
        ChunkCoord3D chunk{};
        bool joined{false};
        std::array<std::uint16_t, 6> mask{}; // -X, +X, -Y, +Y, -Z, +Z
        std::array<std::uint16_t, 6> next{};
    };
    // Connected areas of one district or region for one capability mask. An area is named by its smallest chunk.
    struct Areas {
        std::map<ChunkCoord3D, ChunkCoord3D> area_of; // District: chunk -> area. Region: district area -> area
        std::map<ChunkCoord3D, std::vector<ChunkCoord3D>> exits; // Area -> chunks behind its passages to other clusters
    };
    using AreaKey = std::pair<std::uint16_t, ChunkCoord3D>;

    void reset();
    const Areas& district_areas(std::uint16_t caps, ChunkCoord3D district, HierNavStats& st);
    const Areas& region_areas(std::uint16_t caps, ChunkCoord3D region, HierNavStats& st);
    ChunkCoord3D district_area_of(std::uint16_t caps, ChunkCoord3D chunk, HierNavStats& st);
    ChunkCoord3D region_area_of(std::uint16_t caps, ChunkCoord3D chunk, HierNavStats& st);

    std::uint64_t scans_{0};
    std::uint64_t seen_version_{0};
    bool filled_{false};
    std::map<ChunkCoord3D, ChunkNode> chunks_;
    std::vector<ChunkNode*> node_of_; // By index in Gamma.nodes
    std::size_t seen_edges_{0};
    std::map<ChunkCoord3D, std::set<ChunkCoord3D>> district_chunks_;
    std::map<ChunkCoord3D, std::set<ChunkCoord3D>> region_districts_;
    std::map<AreaKey, Areas> district_areas_;
    std::map<AreaKey, Areas> region_areas_;
};

} // namespace islwe::navigation
