#include "test_harness.hpp"
#include "walk_flood.hpp"

#include "islwe/core/checked_math.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/navigation/walk_mesh.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

using navigation::build_walk_tile;
using navigation::WalkArea;
using navigation::WalkFloor;
using navigation::WalkFloors;
using navigation::WalkGround;
using navigation::WalkMesh;
using navigation::WalkQuery;
using navigation::WalkRock;
using navigation::WalkSolid;
using navigation::WalkTile;
using navigation::WalkWay;

constexpr ChunkCoord3D kHere{0, 0, 0};
constexpr AabbMm kRoom{{2'000, 1'024, 2'000}, {30'000, 12'000, 30'000}};

std::string text_of(Vec3Mm p) {
    return "(" + std::to_string(p.x) + "," + std::to_string(p.y) + "," + std::to_string(p.z) + ")";
}

// Not more than the distance to a box, and below 0 in it
std::int64_t to_box(Vec3Mm p, const AabbMm& b) {
    return std::max({b.min.x - p.x, p.x - b.max.x, b.min.y - p.y, p.y - b.max.y, b.min.z - p.z, p.z - b.max.z});
}

// A room in rock with blocks of rock in it
WalkGround room_with(std::vector<AabbMm> blocks) {
    WalkGround g;
    g.rock_mm = [blocks = std::move(blocks)](Vec3Mm p) {
        std::int64_t mm = -to_box(p, kRoom);
        for (const AabbMm& b : blocks)
            mm = std::min(mm, to_box(p, b));
        return mm;
    };
    g.block = [](const AabbMm& b) { return b.intersects(kRoom) ? WalkGround::Block::Mixed : WalkGround::Block::Solid; };
    return g;
}

WalkMesh mesh_of(const WalkGround& g) {
    WalkMesh m;
    m.set_tile(build_walk_tile(kHere, g));
    return m;
}

WalkWay way(const WalkMesh& m, Vec3Mm from, Vec3Mm to) {
    WalkQuery q;
    q.start_mm = from;
    q.goal_mm = to;
    return m.find_way(q);
}

void heights_of_one_tile() {
    // Slopes: 0.781 is the steepest.
    for (const auto& [rise, passes] : {std::pair{770, true}, std::pair{810, false}}) {
        WalkGround g = room_with({});
        g.rock_mm = [rise = rise](Vec3Mm p) {
            const std::int64_t top = 1'024 + std::clamp<std::int64_t>(p.x - 9'000, 0, 8'000) * rise / 1'000;
            return std::min(-to_box(p, kRoom), p.y - top);
        };
        const Vec3Mm up{25'000, 1'024 + 8 * rise, 16'000};
        CHECK_MSG(way(mesh_of(g), {4'000, 1'024, 16'000}, up).found == passes,
                  "4.54 slope of " + std::to_string(rise) + " per mille");
    }
    // Steps: 3 cells, and never more than 450 mm
    for (const std::int64_t base : {1'024, 1'060, 1'100, 1'140}) {
        for (const auto& [step, passes] : {std::pair{384, true}, std::pair{460, false}}) {
            const WalkMesh m = mesh_of(
                room_with({{{0, 0, 0}, {40'000, base, 40'000}}, {{16'000, 0, 0}, {40'000, base + step, 40'000}}}));
            CHECK_MSG(way(m, {4'000, base, 16'000}, {25'000, base + step, 16'000}).found == passes,
                      "4.54 step of " + std::to_string(step) + " mm from " + std::to_string(base));
        }
    }
    // A wall with a hole of 15, 10, 6 or 5 cells
    std::int64_t standing_cost = 0;
    for (const auto& [cells, crouch, crawl, passes] :
         {std::tuple{15, false, false, true}, std::tuple{14, false, false, false}, std::tuple{10, true, false, true},
          std::tuple{9, true, false, false}, std::tuple{6, true, true, true}, std::tuple{5, true, true, false}}) {
        const WalkMesh m = mesh_of(room_with({{{15'000, 0, 0}, {17'000, 20'000, 14'000}},
                                              {{15'000, 0, 18'000}, {17'000, 20'000, 40'000}},
                                              {{15'000, 1'024 + cells * 128, 0}, {17'000, 20'000, 40'000}}}));
        WalkQuery q;
        q.start_mm = {4'000, 1'024, 16'000};
        q.goal_mm = {28'000, 1'024, 16'000};
        q.may_crouch = crouch;
        q.may_crawl = crawl;
        const WalkWay w = m.find_way(q);
        CHECK_MSG(w.found == passes, "4.54 hole of " + std::to_string(cells) + " cells");
        if (cells == 15) standing_cost = w.cost;
        if (w.found && cells < 15)
            CHECK_MSG(w.cost > standing_cost, "4.54 a low way costs more than " + std::to_string(standing_cost));
    }
    // From one place to another on the same low floor
    const WalkMesh low = mesh_of(room_with({{{0, 1'024 + 6 * 128, 0}, {40'000, 20'000, 40'000}}}));
    for (const bool crawl : {false, true}) {
        WalkQuery q;
        q.start_mm = {15'000, 1'024, 16'000};
        q.goal_mm = {16'000, 1'024, 16'000};
        q.may_crawl = crawl;
        CHECK_MSG(low.find_way(q).found == crawl, "4.54 on a low floor, crawl=" + std::to_string(crawl));
    }
}

void floors_and_gates_of_one_tile() {
    // A bridge from wall to wall, with stairs down at its side
    WalkGround g = room_with({});
    g.solids.push_back({WalkSolid::Shape::Box, {16'000, 4'024, 16'000}, {1'620, 200, 20'000}, false});
    for (int i = 0; i < 10; ++i) {
        g.solids.push_back(
            {WalkSolid::Shape::Box, {17'800 + 700 * i, 3'224 - 340 * i, 16'000}, {350, 1'000, 1'000}, false});
    }
    const auto bridge = build_walk_tile(kHere, g);
    WalkMesh m;
    m.set_tile(bridge);
    const WalkWay up = way(m, {16'000, 1'024, 5'000}, {16'000, 4'224, 5'000});
    CHECK_MSG(up.found && std::llabs(up.feet_mm.back().y - 4'224) < 128,
              "4.55 from below a bridge to the top of it, over the stairs");
    CHECK_MSG(way(m, {4'000, 1'024, 5'000}, {28'000, 1'024, 5'000}).found, "4.55 below a bridge");
    CHECK_MSG(bridge->layers == 2u, "4.55 layers=" + std::to_string(bridge->layers));

    // A wall with a gate
    WalkGround walled =
        room_with({{{15'000, 0, 0}, {17'000, 20'000, 14'000}}, {{15'000, 0, 18'000}, {17'000, 20'000, 40'000}}});
    walled.solids.push_back({WalkSolid::Shape::Box, {16'000, 3'000, 16'000}, {250, 2'000, 2'000}, true});
    m.set_tile(build_walk_tile(kHere, walled));
    WalkQuery q;
    q.start_mm = {4'000, 1'024, 16'000};
    q.goal_mm = {28'000, 1'024, 16'000};
    CHECK_MSG(!m.find_way(q).found, "4.55 a shut gate");
    WalkQuery under = q;
    under.start_mm = {16'000, 1'024, 16'000};
    CHECK_MSG(m.find_way(under).found, "4.55 from under a shut gate");
    under.goal_mm = {16'100, 1'024, 16'300};
    CHECK_MSG(!m.find_way(under).found, "4.55 under a shut gate");
    q.gate_open = [](ChunkCoord3D, Vec3Mm at) { return std::llabs(at.x - 16'000) < 1'000; };
    CHECK_MSG(m.find_way(q).found, "4.55 an open gate");
    m.close(kHere, {{12'000, 0, 0}, {13'000, 5'000, 40'000}});
    CHECK_MSG(!m.find_way(q).found, "4.55 the ground before the gate has changed");
    q.start_mm = {12'500, 1'024, 16'000};
    q.goal_mm = {12'800, 1'024, 16'000};
    CHECK_MSG(!m.find_way(q).found, "4.55 on the ground that has changed");
}

// A pool of three cells in a row, of which one is too deep: with a pillar not far from it, the ground around both is
// still one, and nobody walks through the pillar.
void a_pool_beside_a_pillar() {
    constexpr AabbMm kPillar{{13'000, 0, 13'000}, {14'000, 20'000, 14'000}};
    for (const auto& [dx, dz] : std::array<std::array<std::int64_t, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
        WalkGround g = room_with({kPillar});
        g.water_y_mm = [dx = dx, dz = dz](Vec3Mm p) -> std::int64_t {
            const std::int64_t x = p.x / 256 - 64, z = p.z / 256 - 64;
            for (std::int64_t i = 0; i < 3; ++i)
                if (x == i * dx && z == i * dz) return p.y + (i == 0 ? 2'000 : 300);
            return p.y - 1;
        };
        const WalkMesh m = mesh_of(g);
        const WalkWay past = way(m, {4'000, 1'024, 13'500}, {15'500, 1'024, 15'000});
        const bool through = m.find_place({13'500, 1'024, 13'500}, 200, 500, 500).has_value();
        CHECK_MSG(past.found && !through, "4.54 a pool towards (" + std::to_string(dx) + "," + std::to_string(dz) +
                                              "): the way past the pillar is " + (past.found ? "there" : "missing") +
                                              ", and its foot is " + (through ? "" : "not ") + "ground");
    }
}

// Things that are not in the tiles, in a passage 3 m wide
void things_in_the_way() {
    const WalkMesh m =
        mesh_of(room_with({{{8'000, 0, 0}, {24'000, 20'000, 14'500}}, {{8'000, 0, 17'500}, {24'000, 20'000, 40'000}}}));
    WalkQuery q;
    q.goal_mm = {28'000, 1'024, 16'000};
    std::int64_t z = 0, radius = 0;
    const auto to_thing = [&](Vec3Mm p) {
        const std::int64_t dx = p.x - 13'000, dz = p.z - z;
        return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz))) - radius;
    };
    q.room = [&](Vec3Mm feet) { return to_thing(feet) >= 300; };
    for (const Vec3Mm from :
         {Vec3Mm{10'500, 1'024, 16'000}, Vec3Mm{11'700, 1'024, 15'600}, Vec3Mm{11'900, 1'024, 17'200}}) {
        q.start_mm = from;
        for (z = 14'600; z <= 17'400; z += 400) {
            radius = std::llabs(z - 16'000) >= 1'000 ? 1'200 : 550;
            if (!q.room(from)) continue;
            const WalkWay w = m.find_way(q);
            std::int64_t nearest = INT64_MAX;
            for (std::size_t i = 1; i < w.feet_mm.size(); ++i) {
                const Vec3Mm a = w.feet_mm[i - 1u], b = w.feet_mm[i];
                for (int t = 0; t <= 50; ++t)
                    nearest = std::min(nearest, to_thing({a.x + (b.x - a.x) * t / 50, 0, a.z + (b.z - a.z) * t / 50}));
            }
            CHECK_MSG(w.found && nearest >= 200 && w.feet_mm.back() == q.goal_mm,
                      "4.59 from " + text_of(from) + " past a thing at " + std::to_string(z) + ": " +
                          std::to_string(nearest) + " mm");
        }
        z = 16'000;
        radius = 1'500;
        if (!q.room(from)) continue;
        const WalkWay shut = m.find_way(q);
        WalkQuery without = q;
        without.room = {};
        CHECK_MSG(shut.found && shut.feet_mm == m.find_way(without).feet_mm, "4.59 no room at any side");
    }
}

// A tile from a damaged save may hold a polygon without size, so that a step onto it and back costs nothing. The search
// for a way used to go in a circle there until no memory was left.
void no_way_goes_in_a_circle() {
    auto tile = std::make_shared<WalkTile>();
    tile->chunk = kHere;
    tile->layers = 1;
    tile->vertices = {{40, 60, 1'024}, {60, 60, 1'024}, {60, 80, 1'024},
                      {40, 80, 1'024}, {60, 40, 1'024}, {40, 40, 1'024}};
    constexpr std::uint16_t kNone = WalkTile::kNoNeighbour;
    const auto add = [&](std::uint8_t corners, std::array<std::uint16_t, 6> vertex,
                         std::array<std::uint16_t, 6> neighbour) {
        WalkTile::Polygon& p = tile->polygons.emplace_back();
        p.vertices = corners;
        p.area = WalkArea::Walk;
        p.vertex = vertex;
        p.neighbour = neighbour;
    };
    add(4, {0, 1, 2, 3}, {1, kNone, kNone, kNone});
    add(3, {0, 1, 0}, {2, 0, kNone});
    add(4, {0, 1, 4, 5}, {1, kNone, kNone, kNone});
    WalkMesh m;
    m.set_tile(tile);
    WalkQuery q;
    q.start_mm = {12'800, 1'024, 12'800};
    q.goal_mm = {12'800, 1'024, 26'000}; // Beyond the last polygon
    const Vec3Mm nearest{12'800, 1'024, 15'360};
    const WalkWay w = m.find_way(q);
    CHECK_MSG(!w.found && w.nodes == 3u && !w.feet_mm.empty() && w.feet_mm.back() == nearest,
              "4.67 a polygon without size: " + std::to_string(w.nodes) + " polygons looked at, " +
                  std::to_string(w.feet_mm.size()) + " places");
}

// The nearest place on a polygon is in whole millimetres, so it can lie just beside every triangle. Its height is that
// of the ground there all the same, and not that of a corner far away. 3.5.0 found no way from such a place on a slope.
void heights_at_the_edge() {
    WalkTile t;
    const std::array<std::pair<int, int>, 4> corners = {{{10, 10}, {70, 13}, {67, 40}, {7, 37}}};
    const auto ground = [](std::int64_t x_mm) { return x_mm / 2; };
    std::array<WalkTile::Point, 4> at_corner{};
    WalkTile::Polygon& p = t.polygons.emplace_back();
    p.vertices = 4;
    p.area = WalkArea::Walk;
    for (std::size_t j = 0; j < 4; ++j) {
        const auto [x, z] = corners[j];
        const auto y = static_cast<std::int32_t>(ground(x * 256));
        t.vertices.push_back({static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(z), y});
        at_corner[j] = {x * 256, y, z * 256};
        p.vertex[j] = static_cast<std::uint16_t>(j);
    }
    t.heights = {{at_corner[0], at_corner[1], at_corner[2]}, {at_corner[0], at_corner[2], at_corner[3]}};
    p.height_count = 2;
    int outside = 0;
    std::int64_t most = 0;
    for (std::size_t j = 0; j < 4; ++j) {
        const auto& a = at_corner[j];
        const auto& b = at_corner[(j + 1u) % 4u];
        const std::int64_t dx = b.x - a.x, dz = b.z - a.z;
        for (int k = 1; k < 1'000; ++k) {
            const Vec3Mm beside{a.x + dx * k / 1'000 + dz / 40, 0, a.z + dz * k / 1'000 - dx / 40};
            const Vec3Mm q = t.nearest_on(p, beside);
            outside += dx * (q.z - a.z) - dz * (q.x - a.x) < 0;
            most = std::max<std::int64_t>(most, std::llabs(q.y - ground(q.x)));
        }
    }
    CHECK_MSG(outside > 1'000 && most <= 1, "4.68 " + std::to_string(outside) + " places just beside a slope, up to " +
                                                std::to_string(most) + " mm off its height");
}

// Hills under a roof that follows them, in whole numbers
struct Hills {
    std::vector<std::array<std::int64_t, 4>> hills; // x, z, radius, height

    explicit Hills(std::uint32_t seed) {
        const auto random = [&seed] {
            seed = seed * 1'664'525u + 1'013'904'223u;
            return static_cast<std::int64_t>((seed >> 8u) & 0xFFFFu);
        };
        for (int i = 0; i < 90; ++i) {
            const std::int64_t x = random(), z = random() % kChunkExtentMm;
            const std::int64_t radius = 1'500 + random() % 4'000;
            hills.push_back({x, z, radius, random() % 5'000 - 1'500});
        }
    }

    [[nodiscard]] std::int64_t rock_mm(Vec3Mm p) const {
        std::int64_t y = 9'000;
        for (const auto& [x, z, radius, height] : hills) {
            const std::int64_t left = radius * radius - (p.x - x) * (p.x - x) - (p.z - z) * (p.z - z);
            if (left <= 0) continue;
            const std::int64_t part = left * 1'024 / (radius * radius);
            y += height * part * part / 1'048'576;
        }
        const std::int64_t roof = 11'800 + (y - 9'000) * 2 / 5;
        const std::int64_t walls = std::min({p.x - 1'500, 64'000 - p.x, p.z - 1'500, 31'000 - p.z});
        return std::min({(p.y - y) * 3 / 10, (roof - p.y) / 2, walls});
    }
};

// Two tiles beside each other: equal in every order and everywhere, and as good as a flood
void seams_and_floods() {
    FloodCounts n{};
    for (const std::uint32_t seed : {1u, 2u}) {
        const Hills hills(seed);
        const std::string world = "hills " + std::to_string(seed);
        const ChunkCoord3D far{-30'000, -7, 12'345};
        const Vec3Mm shift{far.x * kChunkExtentMm, far.y * kChunkExtentMm, far.z * kChunkExtentMm};
        WalkGround g, g_far;
        g.rock_mm = [&](Vec3Mm p) { return hills.rock_mm(p); };
        g_far.rock_mm = [&](Vec3Mm p) { return hills.rock_mm({p.x - shift.x, p.y - shift.y, p.z - shift.z}); };
        std::map<ChunkCoord3D, WalkFloors> floors;
        std::vector<std::shared_ptr<const WalkTile>> tiles, tiles_far;
        for (std::int64_t x = 0; x < 2; ++x) {
            tiles.push_back(build_walk_tile({x, 0, 0}, g, {.floors_out = &floors[{x, 0, 0}]}));
            tiles_far.push_back(build_walk_tile({far.x + x, far.y, far.z}, g_far));
        }
        WalkMesh m, backwards, away;
        for (const auto& t : tiles)
            m.set_tile(t);
        for (auto t = tiles.rbegin(); t != tiles.rend(); ++t)
            backwards.set_tile(*t);
        for (const auto& t : tiles_far)
            away.set_tile(t);
        std::size_t ways = 0;
        for (std::int64_t z = 3'000; z < 30'000; z += 3'000) {
            const Vec3Mm a{4'000, 9'000, z}, b{61'000, 9'000, 32'000 - z};
            const WalkWay w = way(m, a, b), w_back = way(backwards, a, b);
            WalkWay w_away =
                way(away, {a.x + shift.x, a.y + shift.y, a.z + shift.z}, {b.x + shift.x, b.y + shift.y, b.z + shift.z});
            for (Vec3Mm& p : w_away.feet_mm)
                p = {p.x - shift.x, p.y - shift.y, p.z - shift.z};
            ways += w.found;
            CHECK_MSG(w.found == w_back.found && w.cost == w_back.cost && w.feet_mm == w_back.feet_mm,
                      "4.56 " + world + ": the way from " + text_of(a) + " depends on the order of the tiles");
            CHECK_MSG(w.found == w_away.found && w.cost == w_away.cost && w.feet_mm == w_away.feet_mm,
                      "4.56 " + world + ": the way from " + text_of(a) + " depends on where it lies");
        }
        CHECK_MSG(ways > 0u, "4.56 " + world + ": no way over the seam");
        compare_with_flood(world, floors, m, seed, 400, n);
        if (seed == 1u) {
            const std::string hash = hex_encode(tiles[0]->hash());
            CHECK_MSG(hash == "f195abb4f3c192a878d91f5421bf5ac443c9100f9a13384f102b953e1dd59952",
                      "4.56 the first tile is " + hash);
        }
    }
    CHECK_MSG(n.flooded > 100u && n.found == n.flooded && n.beyond == 0u,
              "4.56 " + std::to_string(n.found) + " ways for " + std::to_string(n.flooded) + " pairs of the flood, " +
                  std::to_string(n.beyond) + " beyond it" + n.wrong);
}

// A ramp from one chunk up into the next, in every direction, and over the edge where four chunks meet
void ramps_between_layers() {
    constexpr std::int64_t kLow = -4'000, kHigh = 4'000;
    const auto end_of = [](const WalkWay& w) {
        return (w.found ? "to " : "not found, to ") +
               (w.feet_mm.empty() ? std::string("nowhere") : text_of(w.feet_mm.back()));
    };
    // Its height is that of the polygon there.
    const auto arrives = [](const WalkWay& w, Vec3Mm goal) {
        const Vec3Mm end = w.feet_mm.empty() ? Vec3Mm{} : w.feet_mm.back();
        return end.x == goal.x && end.z == goal.z && std::llabs(end.y - goal.y) <= 300;
    };
    for (const auto& [dx, dz] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
        for (const std::int64_t mid : {std::int64_t{16'000}, std::int64_t{kChunkExtentMm}}) {
            // Along the ramp, from its middle, where it goes from one chunk into the other
            const auto along = [&, dx = dx, dz = dz](Vec3Mm p) { return (p.x - mid) * dx + (p.z - 16'000) * dz; };
            WalkGround g;
            g.rock_mm = [&](Vec3Mm p) {
                const std::int64_t top = std::clamp<std::int64_t>(along(p) / 2, kLow, kHigh);
                const std::int64_t walls = 14'000 - std::max(std::llabs(p.x - mid), std::llabs(p.z - 16'000));
                return std::min({(p.y - top) * 8 / 10, 9'000 - p.y, walls});
            };
            WalkMesh m, backwards;
            std::map<ChunkCoord3D, WalkFloors> floors;
            std::vector<std::shared_ptr<const WalkTile>> tiles;
            std::size_t steps = 0;
            for (std::int64_t y = -1; y <= 0; ++y)
                for (std::int64_t x = 0; x <= 1; ++x) {
                    tiles.push_back(build_walk_tile({x, y, 0}, g, {.floors_out = &floors[{x, y, 0}]}));
                    steps += tiles.back()->slopes.size();
                }
            for (const auto& t : tiles)
                m.set_tile(t);
            for (auto t = tiles.rbegin(); t != tiles.rend(); ++t)
                backwards.set_tile(*t);
            const std::string which =
                "ramp to (" + std::to_string(dx) + "," + std::to_string(dz) + ") at " + std::to_string(mid);
            for (const std::int64_t aside : {-3'000, 0, 3'000}) {
                const Vec3Mm low{mid - 11'000 * dx + aside * dz, kLow, 16'000 - 11'000 * dz + aside * dx};
                const Vec3Mm high{mid + 11'000 * dx + aside * dz, kHigh, 16'000 + 11'000 * dz + aside * dx};
                const WalkWay up = way(m, low, high), down = way(m, high, low);
                CHECK_MSG(up.found && down.found && arrives(up, high) && arrives(down, low),
                          "4.60 " + which + ": up " + end_of(up) + " for " + text_of(high) + ", down " + end_of(down) +
                              " for " + text_of(low) + ", " + std::to_string(steps) + " steps between layers");
                // Straight up, so not much longer than the ramp, and on its surface everywhere
                std::int64_t length = 0, off = 0;
                for (std::size_t i = 1; i < up.feet_mm.size(); ++i) {
                    const Vec3Mm a = up.feet_mm[i - 1u], b = up.feet_mm[i];
                    length += static_cast<std::int64_t>(
                        isqrt64(static_cast<std::uint64_t>((b.x - a.x) * (b.x - a.x) + (b.z - a.z) * (b.z - a.z))));
                    off = std::max<std::int64_t>(off,
                                                 std::llabs(b.y - std::clamp<std::int64_t>(along(b) / 2, kLow, kHigh)));
                }
                CHECK_MSG(length >= 22'000 && length < 22'600 && off <= 400,
                          "4.60 " + which + ": a way of " + std::to_string(length) + " mm, " + std::to_string(off) +
                              " mm off the ground");
                const WalkWay again = way(backwards, low, high);
                CHECK_MSG(again.found == up.found && again.cost == up.cost && again.feet_mm == up.feet_mm,
                          "4.60 " + which + " depends on the order of the tiles");
            }
            // Without the tile above, the way goes up the ramp as far as the ground below the face goes.
            for (const ChunkCoord3D c : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}})
                m.remove_tile(c);
            const WalkWay cut = way(m, {mid - 11'000 * dx, kLow, 16'000 - 11'000 * dz},
                                    {mid + 11'000 * dx, kHigh, 16'000 + 11'000 * dz});
            CHECK_MSG(!cut.found && !cut.feet_mm.empty() && cut.feet_mm.back().y > -2'500 && cut.feet_mm.back().y < 500,
                      "4.60 " + which + ": without the chunk above " + end_of(cut));
        }
    }
}

// Hills whose floor goes up and down through the face between two chunks: as good as a flood, and the same everywhere
void hills_between_layers() {
    FloodCounts n{};
    std::size_t steps = 0;
    for (const std::uint32_t seed : {1u, 2u, 3u, 4u}) {
        const Hills hills(seed);
        const std::string world = "hills through a face " + std::to_string(seed);
        const std::int64_t level = 9'000 + 300 * static_cast<std::int64_t>(seed);
        const ChunkCoord3D far{-30'000, -7, 12'345};
        const Vec3Mm shift{far.x * kChunkExtentMm, far.y * kChunkExtentMm, far.z * kChunkExtentMm};
        WalkGround g, g_far;
        g.rock_mm = [&](Vec3Mm p) { return hills.rock_mm({p.x, p.y + level, p.z}); };
        g_far.rock_mm = [&](Vec3Mm p) { return g.rock_mm({p.x - shift.x, p.y - shift.y, p.z - shift.z}); };
        std::map<ChunkCoord3D, WalkFloors> floors;
        WalkMesh m, away;
        for (std::int64_t y = -1; y <= 0; ++y) {
            for (std::int64_t x = 0; x < 2; ++x) {
                const auto t = build_walk_tile({x, y, 0}, g, {.floors_out = &floors[{x, y, 0}]});
                steps += t->slopes.size();
                m.set_tile(t);
                away.set_tile(build_walk_tile({far.x + x, far.y + y, far.z}, g_far));
            }
        }
        compare_with_flood(world, floors, m, seed, 400, n);
        for (std::int64_t z = 3'000; z < 30'000; z += 3'000) {
            const Vec3Mm a{4'000, 0, z}, b{61'000, 0, 32'000 - z};
            const WalkWay w = way(m, a, b);
            WalkWay w_away =
                way(away, {a.x + shift.x, a.y + shift.y, a.z + shift.z}, {b.x + shift.x, b.y + shift.y, b.z + shift.z});
            for (Vec3Mm& p : w_away.feet_mm)
                p = {p.x - shift.x, p.y - shift.y, p.z - shift.z};
            CHECK_MSG(w.found == w_away.found && w.cost == w_away.cost && w.feet_mm == w_away.feet_mm,
                      "4.60 " + world + ": the way from " + text_of(a) + " depends on where it lies");
        }
    }
    CHECK_MSG(steps > 200u && n.layers > 100u && n.climbed == n.layers && n.found == n.flooded && n.beyond == 0u,
              "4.60 " + std::to_string(n.climbed) + " ways for " + std::to_string(n.layers) + " pairs in two layers, " +
                  std::to_string(n.found) + " for " + std::to_string(n.flooded) + " in all, " +
                  std::to_string(n.beyond) + " beyond the flood, " + std::to_string(steps) + " steps" + n.wrong);
}

// A tile that is built again from the rock it kept is the same as a new one.
void a_change_of_one_tile() {
    const Hills hills(3u);
    const AabbMm changed{{12'288, 6'144, 14'336}, {16'384, 14'336, 18'432}};
    bool after = false;
    WalkGround g;
    g.rock_mm = [&](Vec3Mm p) {
        if (!after || !changed.contains(p)) return hills.rock_mm(p);
        return p.y < 10'000 + (p.x - changed.min.x) / 4 ? std::int64_t{-1} : std::int64_t{40};
    };
    g.block = [&](const AabbMm& b) {
        const bool edited = after && b.max.x > changed.min.x && b.min.x < changed.max.x && b.max.y > changed.min.y &&
                            b.min.y < changed.max.y && b.max.z > changed.min.z && b.min.z < changed.max.z;
        return edited && b.max.x - b.min.x <= 2'048 ? WalkGround::Block::Edited : WalkGround::Block::Mixed;
    };
    WalkRock rock;
    const auto before = build_walk_tile(kHere, g, {.rock_out = &rock});
    after = true;
    const std::vector<AabbMm> boxes{changed};
    const auto again = build_walk_tile(kHere, g, {.before = &rock, .changed_mm = &boxes});
    const auto anew = build_walk_tile(kHere, g);
    CHECK_MSG(again->hash() == anew->hash() && again->hash() != before->hash(),
              "4.57 again " + hex_encode(again->hash()) + ", anew " + hex_encode(anew->hash()));
    g.stop = [] { return true; };
    CHECK_MSG(build_walk_tile(kHere, g) == nullptr, "4.57 a tile that is not wanted any more");
}

} // namespace

void compare_with_flood(const std::string& world, const std::map<ChunkCoord3D, WalkFloors>& floors,
                        const WalkMesh& mesh, std::uint32_t seed, int pairs, FloodCounts& n) {
    struct Cell {
        ChunkCoord3D chunk{};
        int x{0}, z{0}, floor{0};
        auto operator<=>(const Cell&) const = default;
    };
    constexpr int kCells = WalkTile::kCells;
    const auto column = [&](const Cell& c) -> const std::vector<WalkFloor>& {
        return floors.at(c.chunk)[static_cast<std::size_t>(c.z) * kCells + static_cast<std::size_t>(c.x)];
    };
    const auto at = [&](const Cell& c) -> const WalkFloor& { return column(c)[static_cast<std::size_t>(c.floor)]; };
    std::map<Cell, int> area;
    std::vector<Cell> places;
    int areas = 0;
    const auto flood = [&](const Cell& start) {
        std::vector<Cell> reached{start};
        area[start] = areas;
        for (std::size_t k = 0; k < reached.size(); ++k) {
            const Cell here = reached[k];
            const WalkFloor& me = at(here);
            for (const auto& [dx, dz] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                Cell next{here.chunk, here.x + dx, here.z + dz, 0};
                next.chunk.x += floor_div(next.x, kCells);
                next.chunk.z += floor_div(next.z, kCells);
                next.x = (next.x + kCells) % kCells;
                next.z = (next.z + kCells) % kCells;
                for (const int up : {0, -1, 1}) { // A floor within a step can belong to the chunk below or above.
                    if ((up < 0 && me.y >= 3) || (up > 0 && me.y < 253)) continue;
                    next.chunk.y = here.chunk.y + up;
                    if (!floors.contains(next.chunk)) continue;
                    for (next.floor = 0; next.floor < static_cast<int>(column(next).size()); ++next.floor) {
                        const WalkFloor& other = at(next);
                        const int y = other.y + 256 * up;
                        // Gates are shut.
                        if (other.area == WalkArea::None || std::abs(y - me.y) > 3 || other.gate != me.gate ||
                            std::min(y + other.clear, me.y + me.clear) - std::max(y, int{me.y}) < 6) {
                            continue;
                        }
                        if (area.emplace(next, areas).second) reached.push_back(next);
                    }
                }
            }
        }
        // The profile leaves out small regions.
        if (reached.size() >= 30u && !at(start).gate) places.insert(places.end(), reached.begin(), reached.end());
        ++areas;
    };
    for (const auto& [chunk, columns] : floors) {
        for (int i = 0; i < kCells * kCells; ++i) {
            Cell start{chunk, i % kCells, i / kCells, 0};
            for (; start.floor < static_cast<int>(column(start).size()); ++start.floor)
                if (at(start).area != WalkArea::None && !area.contains(start)) flood(start);
        }
    }
    const auto feet = [&](const Cell& c) {
        return Vec3Mm{c.chunk.x * kChunkExtentMm + c.x * 256 + 128, c.chunk.y * kChunkExtentMm + at(c).y * 128,
                      c.chunk.z * kChunkExtentMm + c.z * 256 + 128};
    };
    if (n.every_place) {
        n.places += places.size();
        for (const Cell& c : places) {
            if (way(mesh, feet(c), feet(c)).nodes != 0u) continue;
            ++n.nowhere;
            n.wrong += "\n  " + world + ": no ground on the map at " + text_of(feet(c));
        }
    }
    const auto random = [&] {
        seed = seed * 1'664'525u + 1'013'904'223u;
        return static_cast<std::size_t>(seed >> 8u);
    };
    for (int i = 0; i < pairs && !places.empty(); ++i) {
        const Cell a = places[random() % places.size()], b = places[random() % places.size()];
        const Vec3Mm from = feet(a), to = feet(b);
        const WalkWay w = way(mesh, from, to);
        ++n.pairs;
        if (area[a] != area[b]) {
            n.beyond += w.found;
            continue;
        }
        ++n.flooded;
        n.found += w.found;
        n.layers += a.chunk.y != b.chunk.y;
        n.climbed += a.chunk.y != b.chunk.y && w.found;
        if (!w.found) {
            n.wrong += "\n  " + world + ": no way from " + text_of(from) + " to " + text_of(to) + ", " +
                       std::to_string(w.nodes) + " polygons" +
                       (w.feet_mm.empty() ? std::string{} : ", at " + text_of(w.feet_mm.back()));
        }
    }
}

void walk_tiles() {
    heights_of_one_tile();
    heights_at_the_edge();
    floors_and_gates_of_one_tile();
    a_pool_beside_a_pillar();
    things_in_the_way();
    no_way_goes_in_a_circle();
    seams_and_floods();
    a_change_of_one_tile();
}

void walks_between_layers() {
    ramps_between_layers();
    hills_between_layers();
}

} // namespace islwe::tests
