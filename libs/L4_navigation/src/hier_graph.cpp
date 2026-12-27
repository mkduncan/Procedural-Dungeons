#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cstdlib>
#include <queue>
#include <utility>

namespace islwe::navigation {

namespace {

constexpr std::int64_t kLevelStep = 10; // Per chunk on the same level (§12.3)
constexpr std::int64_t kShaftStep = 14; // Per chunk up or down a shaft

constexpr int kDirs[6][4] = {
    {1, 0, 0, 0}, {-1, 0, 0, 0}, {0, 1, 0, 1}, {0, -1, 0, 1}, {0, 0, 1, 2}, {0, 0, -1, 2},
};

std::int64_t manhattan3(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return std::llabs(a.x - b.x) + std::llabs(a.y - b.y) + std::llabs(a.z - b.z);
}

std::int64_t chebyshev3(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return std::max({std::llabs(a.x - b.x), std::llabs(a.y - b.y), std::llabs(a.z - b.z)});
}

ChunkCoord3D cluster_of(ChunkCoord3D c, std::int64_t extent) noexcept {
    return ChunkCoord3D{floor_div(c.x, extent), floor_div(c.y, extent), floor_div(c.z, extent)};
}

int slot_of(int axis, int dir) noexcept {
    return axis * 2 + ((dir > 0) ? 1 : 0);
}

ChunkCoord3D neighbor(ChunkCoord3D c, int slot) noexcept {
    const std::int64_t d = ((slot & 1) != 0) ? 1 : -1;
    if (slot < 2) return ChunkCoord3D{c.x + d, c.y, c.z};
    if (slot < 4) return ChunkCoord3D{c.x, c.y + d, c.z};
    return ChunkCoord3D{c.x, c.y, c.z + d};
}

// Cheapest way from start to goal. visit(node, relax) calls relax(neighbor, step cost) for every way out of a node.
// Equal ways are ordered by (f, g, ChunkCoord3D), so the order in which edges are stored has no effect.
template <class HeuristicFn, class VisitFn>
MacroPathResult search(ChunkCoord3D start, ChunkCoord3D goal, const HeuristicFn& heuristic, const VisitFn& visit,
                       std::size_t& expansions) {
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
    MacroPathResult res{};
    std::priority_queue<OpenItem, std::vector<OpenItem>, std::greater<OpenItem>> open;
    std::map<ChunkCoord3D, std::pair<std::int64_t, ChunkCoord3D>> best; // g, previous node
    best[start] = {0, start};
    open.push(OpenItem{heuristic(start), 0, start});
    while (!open.empty()) {
        const OpenItem cur = open.top();
        open.pop();
        if (cur.g > best.at(cur.c).first) continue;
        ++expansions;
        if (cur.c == goal) {
            res.found = true;
            res.total_cost = cur.g;
            for (ChunkCoord3D p = goal; p != start; p = best.at(p).second)
                res.chunks.push_back(p);
            res.chunks.push_back(start);
            std::reverse(res.chunks.begin(), res.chunks.end());
            return res;
        }
        visit(cur.c, [&](ChunkCoord3D nb, std::int64_t step_cost) {
            const std::int64_t ng = cur.g + step_cost;
            const auto it = best.find(nb);
            if (it != best.end() && ng >= it->second.first) return;
            best[nb] = {ng, cur.c};
            open.push(OpenItem{ng + heuristic(nb), ng, nb});
        });
    }
    return res;
}

template <class AllowedFn>
MacroPathResult search_chunks(ChunkCoord3D start, ChunkCoord3D goal, std::uint16_t caps,
                              const NavigationRuntime::PortalMaskFn& portal_fn, std::int64_t radius,
                              const AllowedFn& allowed, std::size_t& expansions) {
    return search(
        start, goal, [&](ChunkCoord3D c) { return manhattan3(c, goal) * kLevelStep; },
        [&](ChunkCoord3D c, const auto& relax) {
            for (const auto& d : kDirs) {
                const ChunkCoord3D nb{c.x + d[0], c.y + d[1], c.z + d[2]};
                if (chebyshev3(nb, start) > radius || !allowed(nb)) continue;
                if ((portal_fn(c, d[3], d[0] + d[1] + d[2]) & caps) == 0u) continue;
                relax(nb, (d[3] == 1) ? kShaftStep : kLevelStep);
            }
        },
        expansions);
}

} // namespace

MacroPathResult NavigationRuntime::find_macro_path_3d(ChunkCoord3D start, ChunkCoord3D goal,
                                                      std::uint16_t agent_capability_mask,
                                                      const PortalMaskFn& portal_fn,
                                                      std::int64_t search_radius_chunks) {
    if (!portal_fn || agent_capability_mask == 0u) return {};
    std::size_t expansions = 0;
    return search_chunks(
        start, goal, agent_capability_mask, portal_fn, search_radius_chunks, [](ChunkCoord3D) { return true; },
        expansions);
}

void HierNavGraph::reset() {
    *this = HierNavGraph{};
}

void HierNavGraph::refresh(const world::World& w) {
    const auto& nodes = w.Gamma.nodes;
    const auto& edges = w.Gamma.edges;
    if (filled_ && seen_version_ == w.N.version && node_of_.size() == nodes.size() && seen_edges_ == edges.size()) {
        return;
    }
    ++scans_;
    // Gamma only grows, except when its caches are dropped.
    bool same = node_of_.size() <= nodes.size();
    for (std::size_t i = 0; same && i < node_of_.size(); ++i)
        same = node_of_[i]->chunk == nodes[i].chunk;
    if (!same) reset();
    for (std::size_t i = node_of_.size(); i < nodes.size(); ++i) {
        const ChunkCoord3D c = nodes[i].chunk;
        const auto [it, added] = chunks_.try_emplace(c);
        if (added) {
            it->second.chunk = c;
            const ChunkCoord3D district = cluster_of(c, kDistrictChunks);
            const ChunkCoord3D region = cluster_of(c, kRegionChunks);
            district_chunks_[district].insert(c);
            region_districts_[region].insert(district);
            std::erase_if(district_areas_, [&](const auto& kv) { return kv.first.second == district; });
            std::erase_if(region_areas_, [&](const auto& kv) { return kv.first.second == region; });
        }
        node_of_.push_back(&it->second);
    }
    for (std::size_t i = 0; i < nodes.size(); ++i)
        node_of_[i]->joined = node_of_[i]->joined || nodes[i].joined;

    for (auto& [c, node] : chunks_)
        node.next = {};
    for (const auto& e : edges) {
        if (!e.realized || e.blocked || (e.has_door && !e.door_open)) continue;
        if (e.from >= node_of_.size() || e.to >= node_of_.size()) continue;
        ChunkNode& a = *node_of_[e.from];
        ChunkNode& b = *node_of_[e.to];
        if (manhattan3(a.chunk, b.chunk) != 1) continue;
        for (int slot = 0; slot < 6; ++slot) {
            if (neighbor(a.chunk, slot) != b.chunk) continue;
            a.next[static_cast<std::size_t>(slot)] |= e.capabilities;
            b.next[static_cast<std::size_t>(slot ^ 1)] |= e.capabilities;
        }
    }
    for (auto& [c, node] : chunks_) {
        if (node.next == node.mask) continue;
        node.mask = node.next;
        const ChunkCoord3D district = cluster_of(c, kDistrictChunks);
        const ChunkCoord3D region = cluster_of(c, kRegionChunks);
        std::erase_if(district_areas_, [&](const auto& kv) { return kv.first.second == district; });
        std::erase_if(region_areas_, [&](const auto& kv) { return kv.first.second == region; });
    }
    seen_version_ = w.N.version;
    seen_edges_ = edges.size();
    filled_ = true;
}

std::optional<std::uint16_t> HierNavGraph::portal_mask(ChunkCoord3D from, int axis, int dir) const {
    const int slot = slot_of(axis, dir);
    const auto a = chunks_.find(from);
    const auto b = chunks_.find(neighbor(from, slot));
    if (a == chunks_.end() || b == chunks_.end() || (!a->second.joined && !b->second.joined)) return std::nullopt;
    return a->second.mask[static_cast<std::size_t>(slot)];
}

const HierNavGraph::Areas& HierNavGraph::district_areas(std::uint16_t caps, ChunkCoord3D district, HierNavStats& st) {
    const auto [slot_it, added] = district_areas_.try_emplace(AreaKey{caps, district});
    Areas& out = slot_it->second;
    if (!added) return out;
    const auto members = district_chunks_.find(district);
    if (members == district_chunks_.end()) return out;
    for (const ChunkCoord3D first : members->second) { // Ascending, so an area is named by its smallest chunk
        if (out.area_of.count(first) != 0u) continue;
        std::set<ChunkCoord3D> exits;
        std::vector<ChunkCoord3D> todo{first};
        out.area_of.emplace(first, first);
        while (!todo.empty()) {
            const ChunkCoord3D c = todo.back();
            todo.pop_back();
            ++st.area_chunks;
            const ChunkNode& node = chunks_.at(c);
            for (int slot = 0; slot < 6; ++slot) {
                if ((node.mask[static_cast<std::size_t>(slot)] & caps) == 0u) continue;
                const ChunkCoord3D nb = neighbor(c, slot);
                if (cluster_of(nb, kDistrictChunks) != district) {
                    exits.insert(nb);
                } else if (out.area_of.emplace(nb, first).second) {
                    todo.push_back(nb);
                }
            }
        }
        out.exits.emplace(first, std::vector<ChunkCoord3D>(exits.begin(), exits.end()));
    }
    return out;
}

ChunkCoord3D HierNavGraph::district_area_of(std::uint16_t caps, ChunkCoord3D chunk, HierNavStats& st) {
    return district_areas(caps, cluster_of(chunk, kDistrictChunks), st).area_of.at(chunk);
}

const HierNavGraph::Areas& HierNavGraph::region_areas(std::uint16_t caps, ChunkCoord3D region, HierNavStats& st) {
    const auto [slot_it, added] = region_areas_.try_emplace(AreaKey{caps, region});
    Areas& out = slot_it->second;
    if (!added) return out;
    const auto members = region_districts_.find(region);
    if (members == region_districts_.end()) return out;
    std::set<ChunkCoord3D> district_area_keys;
    for (const ChunkCoord3D district : members->second) {
        for (const auto& [area, exits] : district_areas(caps, district, st).exits)
            district_area_keys.insert(area);
    }
    for (const ChunkCoord3D first : district_area_keys) {
        if (out.area_of.count(first) != 0u) continue;
        std::set<ChunkCoord3D> exits;
        std::vector<ChunkCoord3D> todo{first};
        out.area_of.emplace(first, first);
        while (!todo.empty()) {
            const ChunkCoord3D area = todo.back();
            todo.pop_back();
            for (const ChunkCoord3D nb : district_areas(caps, cluster_of(area, kDistrictChunks), st).exits.at(area)) {
                if (cluster_of(nb, kRegionChunks) != region) {
                    exits.insert(nb);
                } else if (const ChunkCoord3D nb_area = district_area_of(caps, nb, st);
                           out.area_of.emplace(nb_area, first).second) {
                    todo.push_back(nb_area);
                }
            }
        }
        out.exits.emplace(first, std::vector<ChunkCoord3D>(exits.begin(), exits.end()));
    }
    return out;
}

ChunkCoord3D HierNavGraph::region_area_of(std::uint16_t caps, ChunkCoord3D chunk, HierNavStats& st) {
    const ChunkCoord3D area = district_area_of(caps, chunk, st);
    return region_areas(caps, cluster_of(chunk, kRegionChunks), st).area_of.at(area);
}

MacroPathResult HierNavGraph::find_path(const HierNavQuery& q, HierNavStats* stats) {
    HierNavStats local{};
    HierNavStats& st = (stats != nullptr) ? *stats : local;
    const std::uint16_t caps = q.capability_mask;
    const std::int64_t radius = q.search_radius_chunks;
    if (caps == 0u || chebyshev3(q.start, q.goal) > radius) return {};
    auto allowed = [&](ChunkCoord3D c) { return !q.allowed || q.allowed(c); };
    if (!allowed(q.start) || !allowed(q.goal)) return {};
    const NavigationRuntime::PortalMaskFn portal_fn = [&](ChunkCoord3D from, int axis, int dir) -> std::uint16_t {
        if (const auto mask = portal_mask(from, axis, dir)) return *mask;
        return q.unknown_portal ? q.unknown_portal(from, axis, dir) : std::uint16_t{0};
    };
    auto search_all = [&] {
        return search_chunks(q.start, q.goal, caps, portal_fn, radius, allowed, st.district_expansions);
    };

    const bool near = chebyshev3(cluster_of(q.start, kDistrictChunks), cluster_of(q.goal, kDistrictChunks)) <= 1;
    const bool known = chunks_.count(q.start) != 0u && chunks_.count(q.goal) != 0u;
    if (near || (!known && q.unknown_portal)) return search_all();
    if (!known) return {};

    // A cluster that the search radius does not touch cannot be part of the way.
    auto in_radius = [&](ChunkCoord3D cluster, std::int64_t extent) {
        auto touches = [&](std::int64_t k, std::int64_t s) {
            return k * extent <= s + radius && k * extent + extent - 1 >= s - radius;
        };
        return touches(cluster.x, q.start.x) && touches(cluster.y, q.start.y) && touches(cluster.z, q.start.z);
    };
    // Between two areas a step costs as much as crossing the whole cluster in a straight line.
    auto search_areas = [&](ChunkCoord3D from, ChunkCoord3D to, std::int64_t extent, auto&& exits_of, auto&& area_at,
                            auto&& inside, std::size_t& expansions) {
        const ChunkCoord3D goal_cluster = cluster_of(to, extent);
        return search(
            from, to,
            [&](ChunkCoord3D a) { return manhattan3(cluster_of(a, extent), goal_cluster) * extent * kLevelStep; },
            [&](ChunkCoord3D a, const auto& relax) {
                const ChunkCoord3D here = cluster_of(a, extent);
                for (const ChunkCoord3D behind : exits_of(a)) {
                    const ChunkCoord3D there = cluster_of(behind, extent);
                    if (!in_radius(there, extent)) continue;
                    const ChunkCoord3D nb = area_at(behind);
                    if (!inside(nb)) continue;
                    relax(nb, extent * ((there.y != here.y) ? kShaftStep : kLevelStep));
                }
            },
            expansions);
    };

    std::set<ChunkCoord3D> macro_corridor;
    const bool far = chebyshev3(cluster_of(q.start, kRegionChunks), cluster_of(q.goal, kRegionChunks)) > 1;
    if (far) {
        const auto macro = search_areas(
            region_area_of(caps, q.start, st), region_area_of(caps, q.goal, st), kRegionChunks,
            [&](ChunkCoord3D a) -> const std::vector<ChunkCoord3D>& {
                return region_areas(caps, cluster_of(a, kRegionChunks), st).exits.at(a);
            },
            [&](ChunkCoord3D c) { return region_area_of(caps, c, st); }, [](ChunkCoord3D) { return true; },
            st.macro_expansions);
        if (!macro.found && !q.unknown_portal) return {};
        macro_corridor.insert(macro.chunks.begin(), macro.chunks.end());
    }
    auto search_region_level = [&](bool in_macro_corridor) {
        return search_areas(
            district_area_of(caps, q.start, st), district_area_of(caps, q.goal, st), kDistrictChunks,
            [&](ChunkCoord3D a) -> const std::vector<ChunkCoord3D>& {
                return district_areas(caps, cluster_of(a, kDistrictChunks), st).exits.at(a);
            },
            [&](ChunkCoord3D c) { return district_area_of(caps, c, st); },
            [&](ChunkCoord3D a) {
                return !in_macro_corridor || macro_corridor.count(region_area_of(caps, a, st)) != 0u;
            },
            st.region_expansions);
    };
    auto region = search_region_level(far);
    if (!region.found && far) region = search_region_level(false); // The radius can cut the corridor of the level above
    if (!region.found) return q.unknown_portal ? search_all() : MacroPathResult{};

    const std::set<ChunkCoord3D> corridor(region.chunks.begin(), region.chunks.end());
    const auto way = search_chunks(
        q.start, q.goal, caps, portal_fn, radius,
        [&](ChunkCoord3D c) {
            return chunks_.count(c) != 0u && corridor.count(district_area_of(caps, c, st)) != 0u && allowed(c);
        },
        st.district_expansions);
    return way.found ? way : search_all(); // So can the radius or the filter
}

} // namespace islwe::navigation
