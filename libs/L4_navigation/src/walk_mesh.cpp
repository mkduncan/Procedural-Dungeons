#include "islwe/navigation/walk_mesh.hpp"

#include "islwe/core/checked_math.hpp"

#include <algorithm>
#include <cstdlib>
#include <queue>
#include <tuple>

// Ways over the tiles of ALG-NAV-WALK-RECAST-v3 (§12.3), in whole millimetres
namespace islwe::navigation {
namespace {

constexpr const RecastReferenceProfileV3& kP = kWalkProfile;
constexpr std::int64_t kExtent = kP.tile_extent_mm;
constexpr std::array<ChunkCoord3D, 4> kBeside = {{{-1, 0, 0}, {0, 0, 1}, {1, 0, 0}, {0, 0, -1}}};

// How far a place may be from where a creature stands, and from where it wants to go
constexpr std::int64_t kStartSideMm = 1'280, kStartUpMm = 768, kStartDownMm = 1'536;
constexpr std::int64_t kGoalSideMm = 1'536, kGoalUpMm = 3'072, kGoalDownMm = 6'144;

// What a change of the ground can take away from a floor: up to here above it, and so much below it
constexpr std::int64_t kClosedAboveMm = 2'048, kClosedBelowMm = 512;

constexpr ChunkCoord3D beside(ChunkCoord3D c, std::size_t side) noexcept {
    return {c.x + kBeside[side].x, c.y, c.z + kBeside[side].z};
}

constexpr Vec3Mm corner(ChunkCoord3D c) noexcept {
    return {c.x * kExtent, c.y * kExtent, c.z * kExtent};
}

constexpr std::int64_t floor_div(std::int64_t a, std::int64_t b) noexcept {
    return a / b - ((a % b != 0 && (a < 0) != (b < 0)) ? 1 : 0);
}

ChunkCoord3D chunk_of(Vec3Mm p) noexcept {
    return {floor_div(p.x, kExtent), floor_div(p.y, kExtent), floor_div(p.z, kExtent)};
}

// Above 0: c is to the left of the line from a to b
constexpr std::int64_t turn(Vec3Mm a, Vec3Mm b, Vec3Mm c) noexcept {
    return (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
}

constexpr std::int64_t square(Vec3Mm a, Vec3Mm b) noexcept {
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z);
}

std::int64_t distance(Vec3Mm a, Vec3Mm b) noexcept {
    return static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(square(a, b))));
}

constexpr std::int64_t kLeastWeight = 10;
constexpr std::int64_t weight(WalkArea a) noexcept {
    switch (a) {
    case WalkArea::Crouch:
        return 14;
    case WalkArea::ShallowWater:
        return 15;
    case WalkArea::Crawl:
        return 20;
    default:
        return kLeastWeight;
    }
}

Vec3Mm local(const WalkTile::Vertex& v) noexcept {
    return {v.x * kP.cs_mm, v.y_mm, v.z * kP.cs_mm};
}

struct Bounds {
    Vec3Mm min{INT64_MAX, INT64_MAX, INT64_MAX}, max{INT64_MIN, INT64_MIN, INT64_MIN};
};

Bounds bounds_of(const WalkTile& tile, const WalkTile::Polygon& p) noexcept {
    Bounds b;
    for (std::size_t j = 0; j < p.vertices; ++j) {
        const Vec3Mm v = local(tile.vertices[p.vertex[j]]);
        b.min = {std::min(b.min.x, v.x), std::min(b.min.y, v.y), std::min(b.min.z, v.z)};
        b.max = {std::max(b.max.x, v.x), std::max(b.max.y, v.y), std::max(b.max.z, v.z)};
    }
    return b;
}

// The point of the polygon that is nearest to `at`, seen from above
Vec3Mm nearest_on(const WalkTile& tile, const WalkTile::Polygon& p, Vec3Mm at) noexcept {
    bool left = true, right = true;
    std::int64_t nearest = INT64_MAX;
    Vec3Mm best = at;
    for (std::size_t j = 0; j < p.vertices; ++j) {
        const Vec3Mm a = local(tile.vertices[p.vertex[j]]);
        const Vec3Mm b = local(tile.vertices[p.vertex[(j + 1u) % p.vertices]]);
        const std::int64_t side = turn(a, b, at);
        left &= side >= 0;
        right &= side <= 0;
        const std::int64_t dx = b.x - a.x, dz = b.z - a.z;
        const std::int64_t whole = dx * dx + dz * dz;
        if (whole == 0) continue; // Two corners over each other
        const std::int64_t part = std::clamp<std::int64_t>((at.x - a.x) * dx + (at.z - a.z) * dz, 0, whole);
        const Vec3Mm q{a.x + floor_div(dx * part + whole / 2, whole), 0, a.z + floor_div(dz * part + whole / 2, whole)};
        const std::int64_t d = (q.x - at.x) * (q.x - at.x) + (q.z - at.z) * (q.z - at.z);
        if (d >= nearest) continue;
        nearest = d;
        best = q;
    }
    if (left || right) best = at;
    best.y = tile.height_mm(p, best.x, best.z);
    return best;
}

struct Portal {
    Vec3Mm left{}, right{};
};

// The shortest line through the portals, seen from above
std::vector<Vec3Mm> pull_string(Vec3Mm start, Vec3Mm goal, std::vector<Portal> portals) {
    std::vector<Vec3Mm> way = {start};
    portals.push_back({goal, goal});
    Vec3Mm apex = start, left = start, right = start;
    std::size_t left_at = 0, right_at = 0;
    bool open = false; // Whether left and right are set
    const auto same = [](Vec3Mm a, Vec3Mm b) { return a.x == b.x && a.z == b.z; };
    for (std::size_t i = 0; i < portals.size() && way.size() < static_cast<std::size_t>(kP.max_straight_path_pts);) {
        const Portal& p = portals[i];
        if (!open) {
            left = p.left;
            right = p.right;
            left_at = right_at = i;
            open = true;
            ++i;
            continue;
        }
        if (turn(apex, right, p.right) >= 0) {
            if (same(apex, right) || turn(apex, left, p.right) < 0) {
                right = p.right;
                right_at = i;
            } else {
                if (!same(way.back(), left)) way.push_back(left);
                apex = left;
                i = left_at + 1;
                open = false;
                continue;
            }
        }
        if (turn(apex, left, p.left) <= 0) {
            if (same(apex, left) || turn(apex, right, p.left) > 0) {
                left = p.left;
                left_at = i;
            } else {
                if (!same(way.back(), right)) way.push_back(right);
                apex = right;
                i = right_at + 1;
                open = false;
                continue;
            }
        }
        ++i;
    }
    if (way.size() < static_cast<std::size_t>(kP.max_straight_path_pts) &&
        (!same(way.back(), goal) || way.size() == 1u))
        way.push_back(goal);
    return way;
}

} // namespace

std::int64_t WalkTile::height_mm(const Polygon& p, std::int64_t x_mm, std::int64_t z_mm) const noexcept {
    const Vec3Mm at{x_mm, 0, z_mm};
    std::int64_t nearest = INT64_MAX;
    std::int64_t height = local(vertices[p.vertex[0]]).y;
    for (std::uint32_t i = p.first_height; i < p.first_height + p.height_count; ++i) {
        const auto& t = heights[i];
        std::array<Vec3Mm, 3> c{};
        for (std::size_t k = 0; k < 3; ++k)
            c[k] = {t[k].x, t[k].y, t[k].z};
        const std::int64_t w0 = turn(c[1], c[2], at), w1 = turn(c[2], c[0], at), w2 = turn(c[0], c[1], at);
        const std::int64_t sum = w0 + w1 + w2;
        if (sum != 0 && ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0))) {
            return floor_div(w0 * c[0].y + w1 * c[1].y + w2 * c[2].y, sum);
        }
        // Just beside every triangle: the nearest corner
        for (const Vec3Mm& v : c) {
            const std::int64_t d = (v.x - at.x) * (v.x - at.x) + (v.z - at.z) * (v.z - at.z);
            if (d >= nearest) continue;
            nearest = d;
            height = v.y;
        }
    }
    return height;
}

std::vector<WalkMesh::Link> WalkMesh::link(const WalkTile& a, const WalkTile& b, std::uint8_t side) {
    std::vector<Link> out;
    const std::uint8_t opposite = (side + 2u) & 3u;
    for (const WalkTile::BorderEdge& ea : a.border) {
        if (ea.side != side || a.polygons[ea.polygon].area == WalkArea::None) continue;
        for (const WalkTile::BorderEdge& eb : b.border) {
            if (eb.side != opposite || b.polygons[eb.polygon].area == WalkArea::None) continue;
            const int from = std::max(ea.from, eb.from);
            const int to =
                std::min(ea.from + static_cast<int>(ea.floors.size()), eb.from + static_cast<int>(eb.floors.size()));
            for (int t = from; t < to; ++t) {
                const std::int16_t ya = ea.floors[static_cast<std::size_t>(t - ea.from)];
                const std::int16_t yb = eb.floors[static_cast<std::size_t>(t - eb.from)];
                if (ya == WalkTile::kNoFloor || yb == WalkTile::kNoFloor || std::abs(ya - yb) > kP.max_climb_cells) {
                    continue;
                }
                const std::int32_t y_mm = ya * kP.ch_mm;
                if (!out.empty() && out.back().polygon == ea.polygon && out.back().edge == ea.edge &&
                    out.back().other == eb.polygon && out.back().to == t) {
                    out.back().to = static_cast<std::int16_t>(t + 1);
                    out.back().to_y_mm = y_mm;
                    continue;
                }
                out.push_back(Link{ea.polygon, ea.edge, eb.polygon, static_cast<std::int16_t>(t),
                                   static_cast<std::int16_t>(t + 1), y_mm, y_mm});
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Link& l, const Link& r) {
        return std::tie(l.polygon, l.edge, l.from, l.other) < std::tie(r.polygon, r.edge, r.from, r.other);
    });
    return out;
}

void WalkMesh::relink(ChunkCoord3D chunk) {
    const auto it = tiles_.find(chunk);
    for (std::size_t side = 0; side < 4; ++side) {
        const auto other = tiles_.find(beside(chunk, side));
        const std::size_t opposite = (side + 2u) & 3u;
        const bool both = it != tiles_.end() && other != tiles_.end();
        if (it != tiles_.end())
            it->second.links[side] = both ? link(*it->second.tile, *other->second.tile, static_cast<std::uint8_t>(side))
                                          : std::vector<Link>{};
        if (other != tiles_.end())
            other->second.links[opposite] =
                both ? link(*other->second.tile, *it->second.tile, static_cast<std::uint8_t>(opposite))
                     : std::vector<Link>{};
    }
}

void WalkMesh::set_tile(std::shared_ptr<const WalkTile> tile) {
    if (!tile) return;
    const ChunkCoord3D chunk = tile->chunk;
    Resident& resident = tiles_[chunk];
    resident.tile = std::move(tile);
    resident.closed.clear();
    relink(chunk);
}

void WalkMesh::close(ChunkCoord3D chunk, const AabbMm& box_mm) {
    const auto it = tiles_.find(chunk);
    if (it == tiles_.end()) return;
    const WalkTile& tile = *it->second.tile;
    const Vec3Mm o = corner(chunk);
    for (std::size_t i = 0; i < tile.polygons.size(); ++i) {
        const Bounds b = bounds_of(tile, tile.polygons[i]);
        if (o.x + b.max.x < box_mm.min.x || o.x + b.min.x > box_mm.max.x || o.z + b.max.z < box_mm.min.z ||
            o.z + b.min.z > box_mm.max.z || o.y + b.max.y + kClosedAboveMm < box_mm.min.y ||
            o.y + b.min.y - kClosedBelowMm > box_mm.max.y) {
            continue;
        }
        it->second.closed.resize(tile.polygons.size());
        it->second.closed[i] = true;
    }
}

void WalkMesh::remove_tile(ChunkCoord3D chunk) {
    if (tiles_.erase(chunk) != 0u) relink(chunk);
}

const WalkTile* WalkMesh::tile(ChunkCoord3D chunk) const {
    const auto it = tiles_.find(chunk);
    return it != tiles_.end() ? it->second.tile.get() : nullptr;
}

std::vector<ChunkCoord3D> WalkMesh::chunks() const {
    std::vector<ChunkCoord3D> out;
    out.reserve(tiles_.size());
    for (const auto& [chunk, resident] : tiles_)
        out.push_back(chunk);
    return out;
}

std::optional<WalkPlace> WalkMesh::find_place(Vec3Mm feet_mm, std::int64_t side_mm, std::int64_t up_mm,
                                              std::int64_t down_mm) const {
    const ChunkCoord3D low = chunk_of({feet_mm.x - side_mm, feet_mm.y - down_mm, feet_mm.z - side_mm});
    const ChunkCoord3D high = chunk_of({feet_mm.x + side_mm, feet_mm.y + up_mm, feet_mm.z + side_mm});
    std::optional<WalkPlace> best;
    std::int64_t nearest = INT64_MAX;
    for (std::int64_t x = low.x; x <= high.x; ++x) {
        for (std::int64_t y = low.y; y <= high.y; ++y) {
            for (std::int64_t z = low.z; z <= high.z; ++z) {
                const auto it = tiles_.find({x, y, z});
                if (it == tiles_.end()) continue;
                const WalkTile& tile = *it->second.tile;
                const Vec3Mm o = corner(it->first);
                const Vec3Mm at{feet_mm.x - o.x, feet_mm.y - o.y, feet_mm.z - o.z};
                for (std::size_t i = 0; i < tile.polygons.size(); ++i) {
                    const WalkTile::Polygon& p = tile.polygons[i];
                    if (p.area == WalkArea::None || it->second.is_closed(i)) continue;
                    const Bounds b = bounds_of(tile, p);
                    if (at.x < b.min.x - side_mm || at.x > b.max.x + side_mm || at.z < b.min.z - side_mm ||
                        at.z > b.max.z + side_mm) {
                        continue;
                    }
                    const Vec3Mm q = nearest_on(tile, p, at);
                    const std::int64_t beside2 = (q.x - at.x) * (q.x - at.x) + (q.z - at.z) * (q.z - at.z);
                    if (beside2 > side_mm * side_mm || q.y - at.y > up_mm || at.y - q.y > down_mm) continue;
                    const std::int64_t d = square(q, at);
                    if (d >= nearest) continue;
                    nearest = d;
                    best = WalkPlace{it->first, static_cast<std::uint32_t>(i), {q.x + o.x, q.y + o.y, q.z + o.z}};
                }
            }
        }
    }
    return best;
}

WalkWay WalkMesh::find_way(const WalkQuery& q) const {
    WalkWay out;
    const auto start = find_place(q.start_mm, kStartSideMm, kStartUpMm, kStartDownMm);
    const auto goal = find_place(q.goal_mm, kGoalSideMm, kGoalUpMm, kGoalDownMm);
    if (!start) return out;

    const Vec3Mm origin = corner(start->chunk);
    const auto from_origin = [origin](Vec3Mm p) { return Vec3Mm{p.x - origin.x, p.y - origin.y, p.z - origin.z}; };
    const Vec3Mm goal_at = from_origin(goal ? goal->feet_mm : q.goal_mm);

    struct Slot {
        ChunkCoord3D chunk{};
        const Resident* resident{nullptr}; // Null: no tile, or outside of the corridor
        Vec3Mm offset{};
        std::vector<std::int32_t> node_of; // By polygon
    };
    struct Node {
        std::uint32_t slot{0};
        std::uint32_t polygon{0};
        std::int32_t parent{-1};
        bool closed{false};
        std::int64_t cost{0};
        std::int64_t rest{0};
        Vec3Mm at{};
        Portal portal{}; // Through which the way comes in
    };
    std::vector<Slot> slots;
    std::vector<Node> nodes;

    const auto slot_of = [&](ChunkCoord3D chunk) -> std::uint32_t {
        for (std::size_t i = 0; i < slots.size(); ++i)
            if (slots[i].chunk == chunk) return static_cast<std::uint32_t>(i);
        Slot s;
        s.chunk = chunk;
        s.offset = from_origin(corner(chunk));
        const auto it = tiles_.find(chunk);
        const bool allowed =
            q.corridor == nullptr || std::find(q.corridor->begin(), q.corridor->end(), chunk) != q.corridor->end();
        if (it != tiles_.end() && allowed) {
            s.resident = &it->second;
            s.node_of.assign(it->second.tile->polygons.size(), -1);
        }
        slots.push_back(std::move(s));
        return static_cast<std::uint32_t>(slots.size() - 1u);
    };
    // The order of §12.3.1: cost, then the chunk that the way enters, the layer, and the polygon.
    const auto name = [&](const Node& n) {
        return std::tuple{slots[n.slot].chunk, slots[n.slot].resident->tile->polygons[n.polygon].layer, n.polygon};
    };
    struct Open {
        std::int64_t total{0};
        std::int64_t cost{0};
        std::uint32_t node{0};
    };
    const auto later = [&](const Open& a, const Open& b) {
        return a.total != b.total ? a.total > b.total : name(nodes[a.node]) > name(nodes[b.node]);
    };
    std::priority_queue<Open, std::vector<Open>, decltype(later)> open(later);

    const auto usable = [&](const Slot& s, std::uint32_t polygon) {
        const WalkTile& tile = *s.resident->tile;
        const WalkTile::Polygon& p = tile.polygons[polygon];
        if (p.area == WalkArea::None || s.resident->is_closed(polygon) ||
            (p.area == WalkArea::Crouch && !q.may_crouch) || (p.area == WalkArea::Crawl && !q.may_crawl)) {
            return false;
        }
        if (!p.gate) return true;
        if (!q.gate_open) return false;
        Vec3Mm sum{};
        for (std::size_t j = 0; j < p.vertices; ++j) {
            const Vec3Mm v = local(tile.vertices[p.vertex[j]]);
            sum = {sum.x + v.x, sum.y + v.y, sum.z + v.z};
        }
        const Vec3Mm o = corner(s.chunk);
        return q.gate_open(s.chunk, {o.x + sum.x / p.vertices, o.y + sum.y / p.vertices, o.z + sum.z / p.vertices});
    };

    const std::uint32_t start_slot = slot_of(start->chunk);
    if (slots[start_slot].resident == nullptr) return out;
    {
        Node n;
        n.slot = start_slot;
        n.polygon = start->polygon;
        n.at = from_origin(start->feet_mm);
        n.rest = distance(n.at, goal_at);
        nodes.push_back(n);
        slots[start_slot].node_of[start->polygon] = 0;
        open.push({n.rest * kLeastWeight, 0, 0});
    }

    std::uint32_t best = 0;
    while (!open.empty() && !out.found) {
        const Open top = open.top();
        open.pop();
        if (nodes[top.node].closed || nodes[top.node].cost != top.cost) continue;
        nodes[top.node].closed = true;
        ++out.nodes;
        const Node here = nodes[top.node];
        if (std::pair{here.rest, name(here)} < std::pair{nodes[best].rest, name(nodes[best])}) best = top.node;
        if (goal && slots[here.slot].chunk == goal->chunk && here.polygon == goal->polygon) {
            best = top.node;
            out.found = true;
            break;
        }
        const WalkTile& tile = *slots[here.slot].resident->tile;
        const WalkTile::Polygon& p = tile.polygons[here.polygon];
        const Vec3Mm o = slots[here.slot].offset;
        std::int64_t area = 0;
        for (std::size_t j = 2; j < p.vertices; ++j)
            area += turn(local(tile.vertices[p.vertex[0]]), local(tile.vertices[p.vertex[j - 1u]]),
                         local(tile.vertices[p.vertex[j]]));
        // Across the edge from a to b
        const auto visit = [&](std::uint32_t slot, std::uint32_t polygon, Vec3Mm a, Vec3Mm b) {
            if (area > 0) std::swap(a, b); // Now a is on the left.
            const Vec3Mm at{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2};
            const std::int64_t cost = here.cost + distance(here.at, at) * weight(p.area);
            std::int32_t& known = slots[slot].node_of[polygon];
            if (known < 0) {
                if (nodes.size() >= static_cast<std::size_t>(kP.max_nodes) || !usable(slots[slot], polygon)) return;
                known = static_cast<std::int32_t>(nodes.size());
                Node n;
                n.slot = slot;
                n.polygon = polygon;
                nodes.push_back(n);
            } else {
                const Node& n = nodes[static_cast<std::size_t>(known)];
                if (n.parent < 0 || cost > n.cost ||
                    (cost == n.cost && name(nodes[static_cast<std::size_t>(n.parent)]) <= name(here))) {
                    return;
                }
            }
            Node& n = nodes[static_cast<std::size_t>(known)];
            n.parent = static_cast<std::int32_t>(top.node);
            n.closed = false;
            n.cost = cost;
            n.at = at;
            n.rest = distance(at, goal_at);
            n.portal = {a, b};
            open.push({cost + n.rest * kLeastWeight, cost, static_cast<std::uint32_t>(known)});
        };
        for (std::size_t j = 0; j < p.vertices; ++j) {
            const Vec3Mm va = local(tile.vertices[p.vertex[j]]);
            const Vec3Mm vb = local(tile.vertices[p.vertex[(j + 1u) % p.vertices]]);
            const Vec3Mm a{o.x + va.x, o.y + va.y, o.z + va.z}, b{o.x + vb.x, o.y + vb.y, o.z + vb.z};
            const std::uint16_t next = p.neighbour[j];
            if (next == WalkTile::kNoNeighbour) continue;
            if ((next & WalkTile::kBorderEdge) == 0u) {
                visit(here.slot, next, a, b);
                continue;
            }
            const std::size_t side = next & 3u;
            const std::vector<Link>& links = slots[here.slot].resident->links[side];
            auto it =
                std::lower_bound(links.begin(), links.end(), std::pair{here.polygon, j}, [](const Link& l, auto k) {
                    return std::pair<std::uint32_t, std::size_t>{l.polygon, l.edge} < k;
                });
            for (; it != links.end() && it->polygon == here.polygon && it->edge == j; ++it) {
                const std::uint32_t slot = slot_of(beside(slots[here.slot].chunk, side));
                if (slots[slot].resident == nullptr) break;
                Vec3Mm c = a, d = a;
                const bool along_z = (side & 1u) == 0u;
                (along_z ? c.z : c.x) = (along_z ? o.z : o.x) + it->from * kP.cs_mm;
                (along_z ? d.z : d.x) = (along_z ? o.z : o.x) + it->to * kP.cs_mm;
                c.y = o.y + it->from_y_mm;
                d.y = o.y + it->to_y_mm;
                const bool forward = along_z ? vb.z > va.z : vb.x > va.x;
                visit(slot, it->other, forward ? c : d, forward ? d : c);
            }
        }
    }

    std::vector<std::uint32_t> chain;
    for (std::int32_t i = static_cast<std::int32_t>(best); i >= 0; i = nodes[static_cast<std::size_t>(i)].parent)
        chain.push_back(static_cast<std::uint32_t>(i));
    std::reverse(chain.begin(), chain.end());
    if (chain.size() > static_cast<std::size_t>(kP.max_path_polys)) {
        chain.resize(static_cast<std::size_t>(kP.max_path_polys));
        out.found = false;
    }
    const Node& last = nodes[chain.back()];
    out.cost = last.cost + (out.found ? distance(last.at, goal_at) *
                                            weight(slots[last.slot].resident->tile->polygons[last.polygon].area)
                                      : 0);
    std::vector<Portal> portals;
    for (std::size_t i = 1; i < chain.size(); ++i)
        portals.push_back(nodes[chain[i]].portal);
    out.feet_mm = pull_string(from_origin(start->feet_mm), out.found ? goal_at : last.at, std::move(portals));
    if (out.found && !(out.feet_mm.back() == goal_at)) out.found = false;
    for (Vec3Mm& p : out.feet_mm)
        p = {p.x + origin.x, p.y + origin.y, p.z + origin.z};
    return out;
}

} // namespace islwe::navigation
