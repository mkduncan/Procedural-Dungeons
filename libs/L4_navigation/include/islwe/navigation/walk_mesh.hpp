#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

// ALG-NAV-WALK-RECAST-v3 (§12.3, §12.3.1): walkable tiles of chunks, and ways over them.
namespace islwe::navigation {

struct RecastReferenceProfileV3 {
    std::int32_t tile_extent_mm = 32'768;
    std::int32_t max_layers_per_tile = 16;
    std::int32_t cs_mm = 256;
    std::int32_t ch_mm = 128;
    std::int32_t border_size_cells = 4;

    std::int32_t wall_radius_cells = 2;
    std::int32_t ledge_radius_cells = 1;
    std::int32_t stand_height_cells = 15;
    std::int32_t crouch_height_cells = 10;
    std::int32_t crawl_height_cells = 6;
    std::int32_t max_climb_cells = 3;
    std::int32_t max_climb_mm = 450;
    std::int32_t slope_rise_per_mille = 781; // 38 degrees
    std::int32_t shallow_water_mm = 1'150;

    std::int32_t min_region_area_cells = 8;
    std::int32_t merge_region_area_cells = 20;
    std::int32_t max_edge_len_cells = 48;
    float max_simplification_error = 1.3f;
    std::int32_t max_verts_per_poly = 6;
    std::int32_t detail_sample_dist_cells = 6;
    std::int32_t detail_sample_max_err_cells = 1;

    std::int32_t max_nodes = 2'048;
    std::int32_t max_path_polys = 256;
    std::int32_t max_straight_path_pts = 256;
    std::int32_t max_tiles_resident = 512;
};

inline constexpr RecastReferenceProfileV3 kWalkProfile{};

enum class WalkArea : std::uint8_t { None = 0, Walk = 1, Crouch = 2, Crawl = 3, ShallowWater = 4 };

// A solid thing that never moves. A gate is not in the way: its ground becomes polygons of their own.
struct WalkSolid {
    enum class Shape : std::uint8_t { Box, CylinderY, Sphere };
    Shape shape{Shape::Box};
    Vec3Mm center_mm{};
    Vec3Mm half_mm{}; // Cylinder: x = radius. Sphere: x = radius
    bool gate{false};
};

// What a tile is made from. All positions are in world millimetres.
struct WalkGround {
    // What a cube holds for certain. Edited: every point on its own, distances say nothing about points beside them.
    enum class Block : std::uint8_t { Solid, Open, Mixed, Edited };

    std::function<std::int64_t(Vec3Mm)> rock_mm;    // Above 0: open, and not nearer to rock than half of it
    std::function<Block(const AabbMm&)> block;      // Empty: Mixed everywhere
    std::function<std::int64_t(Vec3Mm)> water_y_mm; // Empty: no water
    std::function<bool()> stop;                     // Asked now and then. True: the tile is not wanted any more
    std::vector<WalkSolid> solids;
};

// The rock in the columns of a tile, which takes nearly all of the time. With it a tile is built again after a part of
// its ground has changed.
struct WalkRock {
    struct Run {
        std::int16_t from{0}, to{0}; // Levels that are rock: from, and up to but without
        std::int16_t top_mm{0};      // Its surface, from the middle of its last level
    };
    std::vector<std::uint32_t> first; // By column, and the number of all
    std::vector<Run> runs;
};

// One floor of one column of a tile, for tests and for finding places
struct WalkFloor {
    std::int16_t y{0};     // First open cell above it, from the lower edge of the chunk
    std::int16_t clear{0}; // Open cells above it
    WalkArea area{WalkArea::None};
    bool gate{false};
};

struct WalkTile {
    static constexpr std::int32_t kCells = 128;
    static constexpr std::uint16_t kNoNeighbour = 0xFFFFu;
    static constexpr std::uint16_t kBorderEdge = 0x8000u; // | side: 0 = -X, 1 = +Z, 2 = +X, 3 = -Z

    struct Vertex {
        std::uint16_t x{}, z{}; // Cells of 256 mm from the edge of the chunk
        std::int32_t y_mm{};    // From the lower edge of the chunk
    };
    struct Polygon {
        std::uint8_t vertices{0};
        std::uint8_t layer{0};
        WalkArea area{WalkArea::None};
        bool gate{false};
        std::array<std::uint16_t, 6> vertex{};
        std::array<std::uint16_t, 6> neighbour{};
        std::uint32_t first_height{0}; // Its triangles in `heights`
        std::uint32_t height_count{0};
    };
    struct Point {
        std::int32_t x{}, y{}, z{}; // Millimetres from the corner of the chunk
    };
    // An edge on the side of the chunk, with the floor of every cell along it. kNoFloor: none
    static constexpr std::int16_t kNoFloor = INT16_MIN;
    struct BorderEdge {
        std::uint8_t side{0};
        std::uint8_t edge{0};
        std::uint16_t polygon{0};
        std::int16_t from{0}; // Cells along the side
        std::vector<std::int16_t> floors;
    };
    // A step from a cell of the chunk to one beside it whose floor belongs to the chunk above or below
    struct Slope {
        std::uint8_t x{0}, z{0};
        std::uint8_t side{0}; // As above
        std::int16_t y{0};    // Floors, from the lower edge of the chunk. Those of others are below 0 or above 255.
        std::int16_t other_y{0};
        std::uint16_t polygon{0};

        friend auto operator<=>(const Slope&, const Slope&) = default;
    };

    ChunkCoord3D chunk{};
    std::vector<Vertex> vertices;
    std::vector<Polygon> polygons;
    std::vector<std::array<Point, 3>> heights;
    std::vector<BorderEdge> border;
    std::vector<Slope> slopes; // In order
    std::uint8_t layers{0};
    std::uint32_t regions_beyond_layers{0}; // Left out, because the profile has 16 layers

    // Height of a polygon at a point on it, from its triangles
    [[nodiscard]] std::int64_t height_mm(const Polygon& p, std::int64_t x_mm, std::int64_t z_mm) const noexcept;
    // The point of a polygon that is nearest to `at`, seen from above. All are from the corner of the chunk.
    [[nodiscard]] Vec3Mm nearest_on(const Polygon& p, Vec3Mm at) const noexcept;
    [[nodiscard]] Blake3Hash hash() const;
};

// Floors of the 128 x 128 columns of a chunk after all rules but before Recast, for tests
using WalkFloors = std::vector<std::vector<WalkFloor>>;

struct WalkBuild {
    const WalkRock* before{nullptr}; // Of the same tile, when only the ground in `changed_mm` is different
    const std::vector<AabbMm>* changed_mm{nullptr};
    WalkRock* rock_out{nullptr};
    WalkFloors* floors_out{nullptr};
};

// Null when it was stopped
[[nodiscard]] std::shared_ptr<const WalkTile> build_walk_tile(ChunkCoord3D chunk, const WalkGround& ground,
                                                              const WalkBuild& how = {});

struct WalkPlace {
    ChunkCoord3D chunk{};
    std::uint32_t polygon{0};
    Vec3Mm feet_mm{};
};

struct WalkQuery {
    Vec3Mm start_mm{}; // Feet
    Vec3Mm goal_mm{};
    bool may_crouch{true};
    bool may_crawl{true};
    const std::vector<ChunkCoord3D>* corridor{nullptr};  // Chunks that the way may use; none: all
    std::function<bool(ChunkCoord3D, Vec3Mm)> gate_open; // Given a point under the gate; empty: shut
    // Whether there is room for feet at a place, among things that are not in the tiles. The first 4 m of a way lead
    // around such things. Empty: room everywhere
    std::function<bool(Vec3Mm)> room;
};

struct WalkWay {
    // Otherwise the way leads to the reached place that is nearest to the goal, or there is none, because no polygon is
    // near the start
    bool found{false};
    std::vector<Vec3Mm> feet_mm;
    std::int64_t cost{0};
    std::uint32_t nodes{0};
};

// The tiles that have joined, and the links between them. Everything is calculated in whole numbers from the corner of
// a chunk, so a way does not depend on where in the world it lies or in which order the tiles joined.
class WalkMesh {
public:
    void set_tile(std::shared_ptr<const WalkTile> tile);
    void remove_tile(ChunkCoord3D chunk);
    void clear() { tiles_.clear(); }
    // Nothing walks over the polygons in and below a box until their tile is replaced.
    void close(ChunkCoord3D chunk, const AabbMm& box_mm);
    [[nodiscard]] const WalkTile* tile(ChunkCoord3D chunk) const;
    [[nodiscard]] std::shared_ptr<const WalkTile> shared_tile(ChunkCoord3D chunk) const;
    [[nodiscard]] std::size_t tiles() const noexcept { return tiles_.size(); }
    [[nodiscard]] std::vector<ChunkCoord3D> chunks() const;

    // The nearest place on a polygon, at most `side_mm` away to the side, `up_mm` above and `down_mm` below.
    [[nodiscard]] std::optional<WalkPlace> find_place(Vec3Mm feet_mm, std::int64_t side_mm, std::int64_t up_mm,
                                                      std::int64_t down_mm) const;
    [[nodiscard]] WalkWay find_way(const WalkQuery& q) const;

private:
    struct Link {
        std::uint16_t polygon{0};
        std::uint8_t edge{0};
        std::uint16_t other{0};
        std::int16_t from{0}, to{0};           // Cells along the side
        std::int32_t from_y_mm{0}, to_y_mm{0}; // On the floor of `polygon`
    };
    // Over cells side by side, from a polygon to one of a chunk above or below
    struct SlopeLink {
        std::uint16_t polygon{0};
        ChunkCoord3D to{}; // From this chunk
        std::uint16_t other{0};
        std::uint8_t side{0};
        std::int16_t line{0};             // Cells from the edge of the chunk to the common edge of the two floors
        std::int16_t from{0}, to_cell{0}; // Cells along it
        std::int32_t from_y_mm{0}, to_y_mm{0};
    };
    struct Resident {
        std::shared_ptr<const WalkTile> tile;
        std::array<std::vector<Link>, 4> links; // By side, ordered by (polygon, edge, from)
        std::vector<SlopeLink> slopes;          // Ordered by polygon, and then as they are declared
        std::vector<bool> closed;               // By polygon. Empty: none
        [[nodiscard]] bool is_closed(std::size_t polygon) const { return !closed.empty() && closed[polygon]; }
    };
    static std::vector<Link> link(const WalkTile& a, const WalkTile& b, std::uint8_t side);
    void relink(ChunkCoord3D chunk);
    void link_slopes(ChunkCoord3D chunk);
    // The nearest place in each tile, the nearest of all first
    [[nodiscard]] std::vector<WalkPlace> find_places(Vec3Mm feet_mm, std::int64_t side_mm, std::int64_t up_mm,
                                                     std::int64_t down_mm) const;
    static bool usable(const WalkQuery& q, ChunkCoord3D chunk, const Resident& resident, std::size_t polygon);
    [[nodiscard]] std::vector<Vec3Mm> lead_around(const WalkQuery& q, std::vector<Vec3Mm> feet_mm) const;

    std::map<ChunkCoord3D, Resident> tiles_;
};

} // namespace islwe::navigation
