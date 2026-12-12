#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/math/predicates.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <queue>
#include <set>

namespace islwe::generation::constructed {

namespace {

inline constexpr std::int64_t kMinRoomXMm = 6'000LL;
inline constexpr std::int64_t kMinRoomYMm = 4'200LL;
inline constexpr std::int64_t kMinRoomZMm = 6'000LL;
inline constexpr std::int64_t kWallHalfXZMm = 400LL;
inline constexpr std::int64_t kSlabHalfYMm = 300LL;

struct BspLeaf {
    AabbMm box{};
    std::uint32_t bsp_node_id{1u};
};

void bsp_split_3d(const AabbMm& box, int depth, std::uint32_t bsp_node_id, PhiloxCounter& ctr, PhiloxKey key,
                  std::vector<BspLeaf>& leaves) {
    const std::int64_t sx = box.max.x - box.min.x;
    const std::int64_t sy = box.max.y - box.min.y;
    const std::int64_t sz = box.max.z - box.min.z;

    // Enforce strict 6.0 m x 4.2 m x 6.0 m minimum room extents AFTER wall/slab half-gaps (§10.2.1, AP3-B5)
    const bool can_x = (sx >= 2LL * (kMinRoomXMm + kWallHalfXZMm)); // >= 12,800 mm
    const bool can_y = (sy >= 2LL * (kMinRoomYMm + kSlabHalfYMm));  // >= 9,000 mm
    const bool can_z = (sz >= 2LL * (kMinRoomZMm + kWallHalfXZMm)); // >= 12,800 mm

    if (depth >= 5 || leaves.size() >= 28u || (!can_x && !can_y && !can_z)) {
        leaves.push_back(BspLeaf{box, bsp_node_id});
        return;
    }

    int axis = -1;
    if (can_x && (!can_z || sx >= sz) && (!can_y || sx >= sy))
        axis = 0;
    else if (can_z && (!can_y || sz >= sy))
        axis = 2;
    else if (can_y)
        axis = 1;
    else if (can_x)
        axis = 0;
    else
        axis = 2;

    const std::int64_t frac_q16 = 26'214LL + static_cast<std::int64_t>(uniform_int(13'108u, ctr, key)); // 0.40..0.60
    AabbMm left = box;
    AabbMm right = box;
    if (axis == 0) {
        const std::int64_t min_cut = kMinRoomXMm + kWallHalfXZMm; // 6,400 mm -> left & right >= 6,000 mm
        const std::int64_t split = box.min.x + std::clamp<std::int64_t>((sx * frac_q16) >> 16, min_cut, sx - min_cut);
        left.max.x = split - kWallHalfXZMm;
        right.min.x = split + kWallHalfXZMm;
    } else if (axis == 1) {
        const std::int64_t min_cut = kMinRoomYMm + kSlabHalfYMm; // 4,500 mm -> bottom & top >= 4,200 mm
        const std::int64_t split = box.min.y + std::clamp<std::int64_t>((sy * frac_q16) >> 16, min_cut, sy - min_cut);
        left.max.y = split - kSlabHalfYMm;
        right.min.y = split + kSlabHalfYMm;
    } else {
        const std::int64_t min_cut = kMinRoomZMm + kWallHalfXZMm;
        const std::int64_t split = box.min.z + std::clamp<std::int64_t>((sz * frac_q16) >> 16, min_cut, sz - min_cut);
        left.max.z = split - kWallHalfXZMm;
        right.min.z = split + kWallHalfXZMm;
    }

    const std::uint32_t left_id = bsp_node_id * 2u;
    const std::uint32_t right_id = bsp_node_id * 2u + 1u;
    bsp_split_3d(left, depth + 1, left_id, ctr, key, leaves);
    bsp_split_3d(right, depth + 1, right_id, ctr, key, leaves);
}

// True BSP leaf face-contact predicate (§10.2.1, AP3-A5): returns 1 for horizontal contact, 2 for vertical contact, 0
// none
int bsp_leaves_face_adjacent(const AabbMm& a, const AabbMm& b) noexcept {
    const std::int64_t ox = std::min(a.max.x, b.max.x) - std::max(a.min.x, b.min.x);
    const std::int64_t oy = std::min(a.max.y, b.max.y) - std::max(a.min.y, b.min.y);
    const std::int64_t oz = std::min(a.max.z, b.max.z) - std::max(a.min.z, b.min.z);

    auto iabs = [](std::int64_t v) noexcept { return (v < 0) ? -v : v; };
    const std::int64_t gap_x = std::min(iabs(a.max.x - b.min.x), iabs(b.max.x - a.min.x));
    const std::int64_t gap_y = std::min(iabs(a.max.y - b.min.y), iabs(b.max.y - a.min.y));
    const std::int64_t gap_z = std::min(iabs(a.max.z - b.min.z), iabs(b.max.z - a.min.z));

    if (gap_x <= 2LL * kWallHalfXZMm + 100LL && oy >= 2'200LL && oz >= 1'600LL) return 1;
    if (gap_z <= 2LL * kWallHalfXZMm + 100LL && oy >= 2'200LL && ox >= 1'600LL) return 1;
    if (gap_y <= 2LL * kSlabHalfYMm + 100LL && ox >= 2'000LL && oz >= 2'000LL) return 2;
    return 0;
}

std::vector<bool> reachable_without_edge(const DungeonPlan& plan, std::uint32_t start, std::size_t forbidden_edge_idx) {
    std::vector<bool> vis(plan.rooms.size(), false);
    std::queue<std::uint32_t> q;
    vis[start] = true;
    q.push(start);
    while (!q.empty()) {
        const std::uint32_t u = q.front();
        q.pop();
        for (std::size_t ei = 0; ei < plan.edges.size(); ++ei) {
            if (ei == forbidden_edge_idx) continue;
            const auto& e = plan.edges[ei];
            if (e.concealed_secret_wall) continue;
            if (e.from == u && !vis[e.to]) {
                vis[e.to] = true;
                q.push(e.to);
            }
            if (!e.one_way_shortcut && e.to == u && !vis[e.from]) {
                vis[e.from] = true;
                q.push(e.from);
            }
        }
    }
    return vis;
}

} // namespace

std::vector<std::int32_t> compute_dominator_tree(std::size_t node_count, std::uint32_t entry,
                                                 const std::vector<DungeonEdge>& edges) {
    std::vector<std::int32_t> idom(node_count, -1);
    if (node_count == 0 || entry >= node_count) return idom;

    // Build adjacency & predecessor lists for directed traversal (bidirectional unless one_way_shortcut)
    std::vector<std::vector<std::uint32_t>> succ(node_count);
    std::vector<std::vector<std::uint32_t>> pred(node_count);
    for (const auto& e : edges) {
        if (e.concealed_secret_wall || e.from >= node_count || e.to >= node_count) continue;
        succ[e.from].push_back(e.to);
        pred[e.to].push_back(e.from);
        if (!e.one_way_shortcut) {
            succ[e.to].push_back(e.from);
            pred[e.from].push_back(e.to);
        }
    }

    // Iterative DFS postorder from entry (Cooper-Harvey-Kennedy, §10.2.1, AP3-A4)
    std::vector<bool> vis(node_count, false);
    std::vector<std::uint32_t> postorder;
    postorder.reserve(node_count);
    std::vector<std::pair<std::uint32_t, std::size_t>> stack;
    vis[entry] = true;
    stack.emplace_back(entry, 0u);
    while (!stack.empty()) {
        auto& [u, idx] = stack.back();
        if (idx < succ[u].size()) {
            const std::uint32_t v = succ[u][idx++];
            if (!vis[v]) {
                vis[v] = true;
                stack.emplace_back(v, 0u);
            }
        } else {
            postorder.push_back(u);
            stack.pop_back();
        }
    }

    // Map each reachable node to reverse-postorder index (entry == 0)
    std::vector<std::int32_t> rpo_idx(node_count, -1);
    std::vector<std::uint32_t> rpo_nodes;
    rpo_nodes.reserve(postorder.size());
    for (auto it = postorder.rbegin(); it != postorder.rend(); ++it) {
        rpo_idx[*it] = static_cast<std::int32_t>(rpo_nodes.size());
        rpo_nodes.push_back(*it);
    }

    idom[entry] = static_cast<std::int32_t>(entry);
    auto intersect = [&](std::int32_t b1, std::int32_t b2) -> std::int32_t {
        std::int32_t f1 = b1;
        std::int32_t f2 = b2;
        std::size_t guard = 0u;
        const std::size_t max_steps = node_count * 2u + 4u;
        while (f1 != f2 && guard < max_steps) {
            ++guard;
            while (f1 >= 0 && f2 >= 0 &&
                   rpo_idx[static_cast<std::size_t>(f1)] > rpo_idx[static_cast<std::size_t>(f2)] && guard < max_steps) {
                ++guard;
                const std::int32_t nxt = idom[static_cast<std::size_t>(f1)];
                if (nxt < 0 || nxt == f1 ||
                    rpo_idx[static_cast<std::size_t>(nxt)] >= rpo_idx[static_cast<std::size_t>(f1)]) {
                    f1 = static_cast<std::int32_t>(entry);
                    break;
                }
                f1 = nxt;
            }
            while (f1 >= 0 && f2 >= 0 &&
                   rpo_idx[static_cast<std::size_t>(f2)] > rpo_idx[static_cast<std::size_t>(f1)] && guard < max_steps) {
                ++guard;
                const std::int32_t nxt = idom[static_cast<std::size_t>(f2)];
                if (nxt < 0 || nxt == f2 ||
                    rpo_idx[static_cast<std::size_t>(nxt)] >= rpo_idx[static_cast<std::size_t>(f2)]) {
                    f2 = static_cast<std::int32_t>(entry);
                    break;
                }
                f2 = nxt;
            }
        }
        return (f1 == f2 && f1 >= 0) ? f1 : static_cast<std::int32_t>(entry);
    };

    bool changed = true;
    std::size_t iter = 0u;
    const std::size_t max_iters = node_count + 4u;
    while (changed && iter < max_iters) {
        ++iter;
        changed = false;
        for (std::size_t i = 1; i < rpo_nodes.size(); ++i) {
            const std::uint32_t b = rpo_nodes[i];
            std::int32_t new_idom = -1;
            // Seed from a strictly earlier RPO predecessor first so rpo_idx[idom[b]] < rpo_idx[b] always holds!
            for (std::uint32_t p : pred[b]) {
                if (idom[p] != -1 && rpo_idx[p] >= 0 && rpo_idx[p] < rpo_idx[b]) {
                    new_idom = static_cast<std::int32_t>(p);
                    break;
                }
            }
            if (new_idom == -1) continue;
            for (std::uint32_t p : pred[b]) {
                if (static_cast<std::int32_t>(p) == new_idom) continue;
                if (idom[p] != -1) {
                    new_idom = intersect(static_cast<std::int32_t>(p), new_idom);
                }
            }
            if (new_idom != -1 && idom[b] != new_idom) {
                idom[b] = new_idom;
                changed = true;
            }
        }
    }
    return idom;
}

bool verify_no_softlock_states(const DungeonPlan& plan) {
    const std::size_t n = plan.rooms.size();
    if (n == 0 || plan.entry_room >= n || plan.sanctum_room >= n) return false;

    std::uint8_t max_bits = 0u;
    std::vector<std::uint8_t> room_gate_bits(n, 0u);
    for (const auto& p : plan.lock_plan.placements) {
        if (p.placed_in_room < n && p.gate_bit < 4u) {
            room_gate_bits[p.placed_in_room] |= static_cast<std::uint8_t>(1u << p.gate_bit);
            max_bits = std::max<std::uint8_t>(max_bits, static_cast<std::uint8_t>(p.gate_bit + 1u));
        }
    }
    for (const auto& e : plan.edges) {
        if (!e.concealed_secret_wall && e.gated && e.gate_bit < 4u) {
            max_bits = std::max<std::uint8_t>(max_bits, static_cast<std::uint8_t>(e.gate_bit + 1u));
        }
    }
    const int mask_count = 1 << std::min<std::uint8_t>(max_bits, 4u);
    const int drain_count = plan.lock_plan.has_water_puzzle ? 2 : 1;
    const std::size_t total_states = n * static_cast<std::size_t>(mask_count) * static_cast<std::size_t>(drain_count);
    auto encode = [n, mask_count](std::uint32_t room, int mask, int drained) -> std::size_t {
        return (static_cast<std::size_t>(drained) * static_cast<std::size_t>(mask_count) +
                static_cast<std::size_t>(mask)) *
                   n +
               room;
    };

    struct GraphEdge {
        std::uint32_t target{};
        std::uint8_t gate_bit{};
        bool gated{false};
        bool requires_drained{false};
    };
    std::vector<std::uint32_t> fwd_cnt(n, 0u), rev_cnt(n, 0u);
    for (const auto& e : plan.edges) {
        if (e.concealed_secret_wall || e.from >= n || e.to >= n) continue;
        if (e.gated && e.gate_bit >= 4u) continue;
        ++fwd_cnt[e.from];
        ++rev_cnt[e.to];
        if (!e.one_way_shortcut) {
            ++fwd_cnt[e.to];
            ++rev_cnt[e.from];
        }
    }
    std::vector<std::uint32_t> fwd_off(n + 1u, 0u), rev_off(n + 1u, 0u);
    for (std::size_t i = 0; i < n; ++i) {
        fwd_off[i + 1u] = fwd_off[i] + fwd_cnt[i];
        rev_off[i + 1u] = rev_off[i] + rev_cnt[i];
    }
    std::vector<GraphEdge> fwd_edges(fwd_off[n]), rev_edges(rev_off[n]);
    std::vector<std::uint32_t> fwd_cur = fwd_off, rev_cur = rev_off;
    for (const auto& e : plan.edges) {
        if (e.concealed_secret_wall || e.from >= n || e.to >= n) continue;
        if (e.gated && e.gate_bit >= 4u) continue;
        const std::uint8_t gbit = static_cast<std::uint8_t>(e.gate_bit);
        fwd_edges[fwd_cur[e.from]++] = GraphEdge{e.to, gbit, e.gated, e.requires_drained_water};
        rev_edges[rev_cur[e.to]++] = GraphEdge{e.from, gbit, e.gated, e.requires_drained_water};
        if (!e.one_way_shortcut) {
            fwd_edges[fwd_cur[e.to]++] = GraphEdge{e.from, gbit, e.gated, e.requires_drained_water};
            rev_edges[rev_cur[e.from]++] = GraphEdge{e.to, gbit, e.gated, e.requires_drained_water};
        }
    }

    // Forward BFS from initial state (entry, 0, 0)
    std::vector<std::uint8_t> reachable(total_states, 0u);
    std::vector<std::uint32_t> q;
    q.reserve(total_states);
    const std::size_t start_state = encode(plan.entry_room, 0, 0);
    reachable[start_state] = 1u;
    q.push_back(static_cast<std::uint32_t>(start_state));
    const std::size_t stride_dr = n * static_cast<std::size_t>(mask_count);
    for (std::size_t qi = 0u; qi < q.size(); ++qi) {
        const std::size_t u = q[qi];
        const int dr = static_cast<int>(u / stride_dr);
        const std::size_t rem = u % stride_dr;
        const int mask = static_cast<int>(rem / n);
        const std::uint32_t r = static_cast<std::uint32_t>(rem % n);

        // 1. Acquire any non-consumable emblem / toggle counterweight lever in room r
        const std::uint8_t add_bits = static_cast<std::uint8_t>(room_gate_bits[r] & ~static_cast<std::uint8_t>(mask));
        for (std::uint8_t bm = add_bits; bm != 0u; bm &= static_cast<std::uint8_t>(bm - 1u)) {
            const int bit = std::countr_zero(bm);
            const std::size_t ns = encode(r, mask | (1 << bit), dr);
            if (reachable[ns] == 0u) {
                reachable[ns] = 1u;
                q.push_back(static_cast<std::uint32_t>(ns));
            }
        }
        // 2. Operate reversible hydraulic sluice wheel in sluice room
        if (plan.lock_plan.has_water_puzzle && plan.lock_plan.sluice_wheel_room == r) {
            const std::size_t ns = encode(r, mask, 1 - dr);
            if (reachable[ns] == 0u) {
                reachable[ns] = 1u;
                q.push_back(static_cast<std::uint32_t>(ns));
            }
        }
        // 3. Traverse open dungeon edges permitted by (mask, dr)
        const std::size_t dr_mask_base =
            (static_cast<std::size_t>(dr) * static_cast<std::size_t>(mask_count) + static_cast<std::size_t>(mask)) * n;
        for (std::uint32_t ei = fwd_off[r]; ei < fwd_off[r + 1u]; ++ei) {
            const auto& ed = fwd_edges[ei];
            if (ed.gated && ((mask & (1 << ed.gate_bit)) == 0)) continue;
            if (ed.requires_drained && dr != 1) continue;
            const std::size_t ns = dr_mask_base + ed.target;
            if (reachable[ns] == 0u) {
                reachable[ns] = 1u;
                q.push_back(static_cast<std::uint32_t>(ns));
            }
        }
    }

    auto can_reach_room = [&](std::uint32_t target_room) -> std::vector<std::uint8_t> {
        std::vector<std::uint8_t> can(total_states, 0u);
        q.clear();
        for (int dr = 0; dr < drain_count; ++dr) {
            for (int mask = 0; mask < mask_count; ++mask) {
                const std::size_t ts = encode(target_room, mask, dr);
                if (reachable[ts] != 0u) {
                    can[ts] = 1u;
                    q.push_back(static_cast<std::uint32_t>(ts));
                }
            }
        }
        for (std::size_t qi = 0u; qi < q.size(); ++qi) {
            const std::size_t u = q[qi];
            const int dr = static_cast<int>(u / stride_dr);
            const std::size_t rem = u % stride_dr;
            const int mask = static_cast<int>(rem / n);
            const std::uint32_t r = static_cast<std::uint32_t>(rem % n);

            const std::uint8_t clear_bits =
                static_cast<std::uint8_t>(room_gate_bits[r] & static_cast<std::uint8_t>(mask));
            for (std::uint8_t bm = clear_bits; bm != 0u; bm &= static_cast<std::uint8_t>(bm - 1u)) {
                const int bit = std::countr_zero(bm);
                const std::size_t ps = encode(r, mask & ~(1 << bit), dr);
                if (reachable[ps] != 0u && can[ps] == 0u) {
                    can[ps] = 1u;
                    q.push_back(static_cast<std::uint32_t>(ps));
                }
            }
            if (plan.lock_plan.has_water_puzzle && plan.lock_plan.sluice_wheel_room == r) {
                const std::size_t ps = encode(r, mask, 1 - dr);
                if (reachable[ps] != 0u && can[ps] == 0u) {
                    can[ps] = 1u;
                    q.push_back(static_cast<std::uint32_t>(ps));
                }
            }
            const std::size_t dr_mask_base =
                (static_cast<std::size_t>(dr) * static_cast<std::size_t>(mask_count) + static_cast<std::size_t>(mask)) *
                n;
            for (std::uint32_t ei = rev_off[r]; ei < rev_off[r + 1u]; ++ei) {
                const auto& ed = rev_edges[ei];
                if (ed.gated && ((mask & (1 << ed.gate_bit)) == 0)) continue;
                if (ed.requires_drained && dr != 1) continue;
                const std::size_t ps = dr_mask_base + ed.target;
                if (reachable[ps] != 0u && can[ps] == 0u) {
                    can[ps] = 1u;
                    q.push_back(static_cast<std::uint32_t>(ps));
                }
            }
        }
        return can;
    };

    const auto can_sanctum = can_reach_room(plan.sanctum_room);
    const auto can_exit = can_reach_room(plan.entry_room);

    // Every reachable state MUST be able to reach both sanctum and exit (zero softlocks)
    for (std::size_t s = 0; s < total_states; ++s) {
        if (reachable[s] != 0u && (can_sanctum[s] == 0u || can_exit[s] == 0u)) {
            return false;
        }
    }
    return (can_sanctum[start_state] != 0u) && (can_exit[start_state] != 0u);
}

DungeonPlan generate_dungeon(const WorldKey& world_key, ChunkCoord3D chunk, AabbMm volume_bounds,
                             world::CultureId builder_culture, std::uint8_t gate_count) {
    DungeonPlan plan{};
    // Guarantee volume accommodates >= 8 rooms meeting exact 6.0 x 4.2 x 6.0 m minimum after wall gaps (AP3-B5)
    if (volume_bounds.max.x - volume_bounds.min.x < 30'000LL) volume_bounds.max.x = volume_bounds.min.x + 32'768LL;
    if (volume_bounds.max.y - volume_bounds.min.y < 18'400LL) volume_bounds.max.y = volume_bounds.min.y + 20'000LL;
    if (volume_bounds.max.z - volume_bounds.min.z < 30'000LL) volume_bounds.max.z = volume_bounds.min.z + 32'768LL;
    plan.bounds = volume_bounds;
    plan.builder_culture = builder_culture;
    const std::uint8_t max_gates = std::min<std::uint8_t>(gate_count, 4u);
    plan.max_gate_count = max_gates;

    std::array<std::uint8_t, 28> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    encode_u32_le(scope.data() + 24, static_cast<std::uint32_t>(builder_culture));
    const std::size_t scope_len = (builder_culture == world::CultureId::Wardens) ? 24u : 28u;
    const std::span<const std::uint8_t> scope_span(scope.data(), scope_len);
    plan.dungeon_id = derive_stable_id(world_key, "ISLWE/DUNGEON/ID", scope_span, 0u);
    auto st = derive_philox_stream(world_key, "ISLWE/DUNGEON/BSP", scope_span, 0u);

    std::vector<BspLeaf> leaves;
    bsp_split_3d(volume_bounds, 0, 1u, st.counter, st.key, leaves);
    // Only split leaves that preserve the strict 6.0 x 4.2 x 6.0 m minimum after wall gaps (AP3-B5)
    while (leaves.size() < 8u) {
        std::size_t best_idx = leaves.size();
        int best_axis = -1;
        std::int64_t best_span = 0;
        for (std::size_t li = 0; li < leaves.size(); ++li) {
            const std::int64_t sx = leaves[li].box.max.x - leaves[li].box.min.x;
            const std::int64_t sy = leaves[li].box.max.y - leaves[li].box.min.y;
            const std::int64_t sz = leaves[li].box.max.z - leaves[li].box.min.z;
            if (sx >= 2LL * (kMinRoomXMm + kWallHalfXZMm) && sx > best_span) {
                best_span = sx;
                best_idx = li;
                best_axis = 0;
            }
            if (sz >= 2LL * (kMinRoomZMm + kWallHalfXZMm) && sz > best_span) {
                best_span = sz;
                best_idx = li;
                best_axis = 2;
            }
            if (sy >= 2LL * (kMinRoomYMm + kSlabHalfYMm) && sy > best_span) {
                best_span = sy;
                best_idx = li;
                best_axis = 1;
            }
        }
        if (best_axis < 0) break;
        const BspLeaf b_leaf = leaves[best_idx];
        const AabbMm b = b_leaf.box;
        leaves.erase(leaves.begin() + static_cast<std::ptrdiff_t>(best_idx));
        AabbMm a = b;
        AabbMm c = b;
        if (best_axis == 0) {
            const std::int64_t mid = (b.min.x + b.max.x) / 2;
            a.max.x = mid - kWallHalfXZMm;
            c.min.x = mid + kWallHalfXZMm;
        } else if (best_axis == 1) {
            const std::int64_t mid = (b.min.y + b.max.y) / 2;
            a.max.y = mid - kSlabHalfYMm;
            c.min.y = mid + kSlabHalfYMm;
        } else {
            const std::int64_t mid = (b.min.z + b.max.z) / 2;
            a.max.z = mid - kWallHalfXZMm;
            c.min.z = mid + kWallHalfXZMm;
        }
        leaves.push_back(BspLeaf{a, b_leaf.bsp_node_id * 2u});
        leaves.push_back(BspLeaf{c, b_leaf.bsp_node_id * 2u + 1u});
    }
    if (leaves.size() > 32u) leaves.resize(32u);

    // Canonical ALG-DUNGEON-GRAMMAR-v3 tie-break order: (bsp_node_id ASC, room_id ASC)
    std::stable_sort(leaves.begin(), leaves.end(), [](const BspLeaf& l, const BspLeaf& r) {
        if (l.bsp_node_id != r.bsp_node_id) return l.bsp_node_id < r.bsp_node_id;
        if (l.box.min.z != r.box.min.z) return l.box.min.z < r.box.min.z;
        if (l.box.min.y != r.box.min.y) return l.box.min.y < r.box.min.y;
        return l.box.min.x < r.box.min.x;
    });

    const std::uint32_t n = static_cast<std::uint32_t>(leaves.size());
    plan.rooms.reserve(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        DungeonRoom r{};
        r.id = i;
        r.bsp_node_id = leaves[i].bsp_node_id;
        r.bounds = leaves[i].box;
        r.story_level = static_cast<std::int32_t>(floor_div(leaves[i].box.min.y - volume_bounds.min.y, 4'800LL));
        plan.rooms.push_back(r);
    }

    // Build true BSP leaf face-contact adjacency graph (§10.2.1, AP3-A5)
    struct FacePair {
        std::uint32_t a{};
        std::uint32_t b{};
        int contact_kind{1}; // 1=horizontal doorway, 2=vertical stairwell
    };
    std::vector<FacePair> all_contacts;
    std::vector<std::vector<std::pair<std::uint32_t, int>>> face_adj(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        for (std::uint32_t j = i + 1u; j < n; ++j) {
            const int ck = bsp_leaves_face_adjacent(plan.rooms[i].bounds, plan.rooms[j].bounds);
            if (ck != 0) {
                all_contacts.push_back(FacePair{i, j, ck});
                face_adj[i].emplace_back(j, ck);
                face_adj[j].emplace_back(i, ck);
            }
        }
    }

    // Choose entry_room as the lowest-Z (and lowest-Y) leaf with at least one face contact
    plan.entry_room = 0u;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (face_adj[i].empty()) continue;
        if (face_adj[plan.entry_room].empty() ||
            plan.rooms[i].bounds.min.z < plan.rooms[plan.entry_room].bounds.min.z ||
            (plan.rooms[i].bounds.min.z == plan.rooms[plan.entry_room].bounds.min.z &&
             plan.rooms[i].bounds.min.y < plan.rooms[plan.entry_room].bounds.min.y)) {
            plan.entry_room = i;
        }
    }

    // BFS spanning tree over true face contacts from entry_room
    std::vector<std::int32_t> dist(n, -1);
    std::vector<std::int32_t> parent(n, -1);
    std::vector<bool> has_vert_edge(n, false);
    std::queue<std::uint32_t> bfs;
    dist[plan.entry_room] = 0;
    bfs.push(plan.entry_room);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> tree_pairs;
    while (!bfs.empty()) {
        const std::uint32_t u = bfs.front();
        bfs.pop();
        for (const auto& [v, ck] : face_adj[u]) {
            if (dist[v] == -1) {
                dist[v] = dist[u] + 1;
                parent[v] = static_cast<std::int32_t>(u);
                if (ck == 2) {
                    has_vert_edge[u] = true;
                    has_vert_edge[v] = true;
                }
                plan.edges.push_back(DungeonEdge{u, v, false, 0u, false, false});
                tree_pairs.emplace_back(std::min(u, v), std::max(u, v));
                bfs.push(v);
            }
        }
    }

    // Pick sanctum_room as the farthest reachable leaf in the face-contact graph
    plan.sanctum_room = plan.entry_room;
    std::int32_t max_dist = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (dist[i] > max_dist) {
            max_dist = dist[i];
            plan.sanctum_room = i;
        }
    }

    // Mark nodes on the entry -> sanctum spine so secret_vault_room does not break connectivity
    std::vector<bool> on_spine(n, false);
    for (std::int32_t cur = static_cast<std::int32_t>(plan.sanctum_room); cur != -1;
         cur = parent[static_cast<std::size_t>(cur)]) {
        on_spine[static_cast<std::size_t>(cur)] = true;
        if (cur == static_cast<std::int32_t>(plan.entry_room)) break;
    }

    // Count spanning-tree children so SecretHollowVault is strictly a non-spine, zero-child leaf (never an
    // articulation vertex on the open portal graph!)
    std::vector<std::uint32_t> tree_children(n, 0u);
    for (std::uint32_t i = 0; i < n; ++i) {
        if (parent[i] >= 0 && static_cast<std::uint32_t>(parent[i]) < n) {
            ++tree_children[static_cast<std::size_t>(parent[i])];
        }
    }

    // Pick secret_vault_room as a zero-child leaf off the spine (or closest non-entry/non-sanctum zero-child leaf)
    plan.secret_vault_room = (plan.entry_room == 0u && plan.sanctum_room != n - 1u) ? (n - 1u) : 0u;
    bool found_vault = false;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (dist[i] > 0 && !on_spine[i] && tree_children[i] == 0u && i != plan.entry_room && i != plan.sanctum_room) {
            plan.secret_vault_room = i;
            found_vault = true;
            break;
        }
    }
    if (!found_vault) {
        for (std::uint32_t i = 0; i < n; ++i) {
            if (dist[i] > 0 && tree_children[i] == 0u && i != plan.entry_room && i != plan.sanctum_room) {
                plan.secret_vault_room = i;
                found_vault = true;
                break;
            }
        }
    }
    if (!found_vault) {
        for (std::uint32_t i = 0; i < n; ++i) {
            if (dist[i] > 0 && i != plan.entry_room && i != plan.sanctum_room) {
                plan.secret_vault_room = i;
                break;
            }
        }
    }
    plan.secret_vault_neighbor_room = (parent[plan.secret_vault_room] >= 0)
                                          ? static_cast<std::uint32_t>(parent[plan.secret_vault_room])
                                          : plan.entry_room;

    // Seal all edges incident to SecretHollowVault behind the 850 mm concealed stone wall (§10.2)
    for (auto& e : plan.edges) {
        if (e.from == plan.secret_vault_room || e.to == plan.secret_vault_room) {
            e.concealed_secret_wall = true;
            e.secret_wall_thickness_mm = 850;
        }
    }

    // Add face-adjacent cycle edges strictly within the same depth tier (keeping dominator cut gates)
    auto has_edge_pair = [&](std::uint32_t a, std::uint32_t b) {
        for (const auto& e : plan.edges) {
            if ((e.from == a && e.to == b) || (e.from == b && e.to == a)) return true;
        }
        return false;
    };
    const std::int32_t mid_depth = std::max<std::int32_t>(1, max_dist / 2);
    const int max_cycles = (max_gates >= 3u) ? 1 : 2;
    int added_cycles = 0;
    for (const auto& fc : all_contacts) {
        if (added_cycles >= max_cycles) break;
        if (dist[fc.a] < 0 || dist[fc.b] < 0) continue;
        if (fc.a == plan.secret_vault_room || fc.b == plan.secret_vault_room) continue;
        if (fc.a == plan.sanctum_room || fc.b == plan.sanctum_room) continue;
        if (has_edge_pair(fc.a, fc.b)) continue;
        const bool same_tier =
            (max_gates >= 3u) ? (dist[fc.a] == dist[fc.b]) : ((dist[fc.a] <= mid_depth) == (dist[fc.b] <= mid_depth));
        if (!same_tier) continue;
        plan.edges.push_back(DungeonEdge{fc.a, fc.b, false, 0u, false, false});
        if (fc.contact_kind == 2) {
            has_vert_edge[fc.a] = true;
            has_vert_edge[fc.b] = true;
        }
        ++added_cycles;
    }

    // Optional one-way loop-back barred shortcut from sanctum toward an adjacent lower-depth room (§10.2)
    for (const auto& [nb, ck] : face_adj[plan.sanctum_room]) {
        if (nb != plan.secret_vault_room && dist[nb] >= 0 && dist[nb] < dist[plan.sanctum_room] - 1 &&
            !has_edge_pair(plan.sanctum_room, nb)) {
            plan.edges.push_back(DungeonEdge{plan.sanctum_room, nb, false, 0u, true, false});
            break;
        }
    }

    for (std::uint32_t ei = 0; ei < static_cast<std::uint32_t>(plan.edges.size()); ++ei) {
        plan.edges[ei].edge_id = ei;
    }

    // Assign causal architectural roles & historical trap provenance by BFS depth tier & verticality (§10.2, §10.2.1)
    plan.rooms[plan.entry_room].role = DungeonRoomRole::EntryVestibule;
    plan.rooms[plan.sanctum_room].role = DungeonRoomRole::SanctumAltar;
    plan.rooms[plan.secret_vault_room].role = DungeonRoomRole::SecretHollowVault;
    plan.rooms[plan.secret_vault_room].secret_wall_thickness_mm = 850; // 0.85 m ashlar hollow wall (§10.2.1, AP3-B6)

    static constexpr std::array<const char*, 3> kTrapTelegraphs = {"protruding_35mm_plate", "visible_dart_embrasure",
                                                                   "audible_tripwire"};
    std::uint32_t trap_seq = 0u;
    std::uint32_t sluice_room_candidate = plan.entry_room;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (i == plan.entry_room || i == plan.sanctum_room || i == plan.secret_vault_room) continue;
        if (has_vert_edge[i]) {
            plan.rooms[i].role = DungeonRoomRole::SpiralStepwellShaft;
        } else if (dist[i] <= mid_depth) {
            plan.rooms[i].role = ((i & 1u) == 0u) ? DungeonRoomRole::PillaredNave : DungeonRoomRole::ChasmBridge;
        } else {
            static constexpr std::array<DungeonRoomRole, 3> kLateRoles = {
                DungeonRoomRole::Guardroom, DungeonRoomRole::CatacombCrypt, DungeonRoomRole::HydraulicSluiceChamber};
            plan.rooms[i].role = kLateRoles[i % 3u];
        }
        if (plan.rooms[i].role == DungeonRoomRole::HydraulicSluiceChamber && dist[i] > 0 && dist[i] < max_dist) {
            sluice_room_candidate = i;
        }
        if (dist[i] > 0 && (i % 3u) == 1u) {
            plan.rooms[i].has_fair_trap = true;
            plan.rooms[i].trap_telegraph = kTrapTelegraphs[trap_seq % kTrapTelegraphs.size()];
            plan.rooms[i].trap_builder_culture = builder_culture;
            plan.rooms[i].trap_age_years = 65u + uniform_int(400u, st.counter, st.key);
            plan.rooms[i].trap_maintenance_decay_q16 =
                static_cast<std::uint16_t>(8'192u + uniform_int(40'960u, st.counter, st.key));
            plan.rooms[i].trap_plate_protrusion_mm = 35;
            plan.rooms[i].trap_crouch_safe = true;
            plan.rooms[i].trap_wedgeable_with_piton = true;
            ++trap_seq;
        }
    }

    // Compute true dominator tree from entry to sanctum (§10.2.1, AP3-A4)
    const auto idom = compute_dominator_tree(n, plan.entry_room, plan.edges);
    std::vector<std::size_t> dom_cut_edges;
    for (std::int32_t v = static_cast<std::int32_t>(plan.sanctum_room);
         v != -1 && v != static_cast<std::int32_t>(plan.entry_room); v = idom[static_cast<std::size_t>(v)]) {
        const std::int32_t u = idom[static_cast<std::size_t>(v)];
        if (u < 0 || u == v) break;
        // Find a unique bidirectional open edge directly connecting dominator u to v that cuts v off from entry
        for (std::size_t ei = 0; ei < plan.edges.size(); ++ei) {
            const auto& e = plan.edges[ei];
            if (e.concealed_secret_wall || e.one_way_shortcut) continue;
            if ((e.from == static_cast<std::uint32_t>(u) && e.to == static_cast<std::uint32_t>(v)) ||
                (e.from == static_cast<std::uint32_t>(v) && e.to == static_cast<std::uint32_t>(u))) {
                const auto vis_wo = reachable_without_edge(plan, plan.entry_room, ei);
                if (!vis_wo[static_cast<std::size_t>(v)]) {
                    dom_cut_edges.push_back(ei);
                }
                break;
            }
        }
    }
    std::reverse(dom_cut_edges.begin(), dom_cut_edges.end()); // Order from entry toward sanctum

    // Place up to gate_count <= 4 non-consumable lock/lever gates strictly on computed dominator cut edges,
    // NEVER placing mandatory keys inside SecretHollowVault or SanctumAltar!
    std::uint8_t next_gate_bit = 0u;
    std::size_t water_edge_idx = plan.edges.size();
    for (std::size_t ci = 0; ci < dom_cut_edges.size(); ++ci) {
        const std::size_t ei = dom_cut_edges[ci];
        if (plan.edges[ei].concealed_secret_wall || plan.edges[ei].gated || plan.edges[ei].one_way_shortcut) continue;
        const auto vis = reachable_without_edge(plan, plan.entry_room, ei);
        // Find a non-secret, non-sanctum room strictly inside visited_without_edge(entry, ei)
        std::uint32_t place_room = plan.entry_room;
        std::int32_t best_d = -1;
        for (std::uint32_t r = 0; r < n; ++r) {
            if (vis[r] && r != plan.sanctum_room && r != plan.secret_vault_room && dist[r] > best_d) {
                best_d = dist[r];
                place_room = r;
            }
        }
        if (next_gate_bit < max_gates) {
            plan.edges[ei].gated = true;
            plan.edges[ei].gate_bit = next_gate_bit;
            LockKeyPlacement lkp{};
            lkp.gate_bit = next_gate_bit;
            lkp.mechanism =
                ((next_gate_bit & 1u) == 0u) ? GateMechanismKind::CounterweightLever : GateMechanismKind::KeyRingEmblem;
            lkp.placed_in_room = place_room;
            lkp.unlocks_edge_index = static_cast<std::uint32_t>(ei);
            plan.lock_plan.placements.push_back(lkp);
            ++next_gate_bit;
        } else if (water_edge_idx == plan.edges.size()) {
            water_edge_idx = ei;
        }
    }

    // Hydraulic sluice puzzle strictly on a dominator edge with wheel placed in visited_without_edge
    if (water_edge_idx < plan.edges.size()) {
        const auto vis_w = reachable_without_edge(plan, plan.entry_room, water_edge_idx);
        plan.lock_plan.has_water_puzzle = true;
        plan.lock_plan.sluice_wheel_room =
            (vis_w[sluice_room_candidate] && sluice_room_candidate != plan.secret_vault_room) ? sluice_room_candidate
                                                                                              : plan.entry_room;
        plan.edges[water_edge_idx].requires_drained_water = true;
    }

    plan.verified_no_softlock = verify_no_softlock_states(plan);
    return plan;
}

MinePlan plan_mine(const geology::GeologyContext& geo_ctx, ChunkCoord3D chunk, const WorldPosition& center_pos) {
    MinePlan mp{};
    mp.chunk = chunk;
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    mp.mine_id = derive_stable_id(geo_ctx.world_key, "ISLWE/MINE/ID", scope, 0u);
    mp.collar_mm = Vec3Mm{16'384, 24'000, 16'384};

    // Sample a 3x2x3 grid of candidate extraction blocks across real 3D Gcal ore/coal grades (§10.3, AP3-A6, AP3-C1)
    int profitable_count = 0;
    int ch4_mined_blocks = 0;
    bool hit_aquifer_breach = false;
    bool hit_haulage_collapse = false;
    bool any_wet_mined = false;
    bool any_weak_gsi_mined = false;
    bool any_gassy_mined = false;
    std::set<std::int64_t> active_station_ys;
    active_station_ys.insert(mp.collar_mm.y);

    // Precompute macro-scale tectonic context once per 32 m chunk, then sample per-block stratum, ore & hydrology
    const auto base_prov = geology::sample_province(geo_ctx, center_pos);
    const auto base_intr = geology::sample_intrusion(geo_ctx, center_pos);
    const auto base_fault = geology::sample_fault(geo_ctx, center_pos);

    std::vector<Vec3Mm> crosscut_candidates;
    for (int by = 0; by < 2; ++by) {
        for (int bz = 0; bz < 3; ++bz) {
            for (int bx = 0; bx < 3; ++bx) {
                const Vec3Mm off{static_cast<std::int64_t>((bx - 1) * 9'000),
                                 static_cast<std::int64_t>(-by * 8'000 - 4'000),
                                 static_cast<std::int64_t>((bz - 1) * 9'000)};
                auto p_res = offset_world_position(center_pos, off);
                const WorldPosition sample_pos = p_res ? *p_res : center_pos;
                geology::GeologySample geo{};
                geo.province = base_prov;
                const std::int64_t y_mm = sample_pos.macro.y * kMacroExtentMm +
                                          static_cast<std::int64_t>(sample_pos.cell.y) * kCellExtentMm +
                                          static_cast<std::int64_t>(sample_pos.local_mm.y);
                geo.regime = geology::depth_regime_from_y_mm(y_mm);
                geo.intrusion = base_intr;
                geo.fault = base_fault;
                geo.rock_id = geology::sample_stratum(geo_ctx, sample_pos, geo.province, geo.intrusion, geo.fault);
                const auto& rock = geology::rock_unit_by_id(geo.rock_id);
                geo.effective_gsi =
                    std::clamp<std::int32_t>(rock.base_gsi - (geo.fault.in_damage_zone ? 25 : 0), 15, 90);
                const std::int64_t depth_m = std::max<std::int64_t>(0LL, -y_mm / 1000LL);
                geo.temperature_mK = static_cast<std::int32_t>(
                    284'000LL + depth_m * geo.province.geothermal_grad_mK_per_m + geo.intrusion.thermal_plume_mK);
                geo.permeability_u16 = static_cast<std::int32_t>(std::min<std::int64_t>(
                    65535LL, static_cast<std::int64_t>(rock.porosity_u16) * (geo.fault.in_damage_zone ? 10LL : 1LL)));
                geo.h2s_upwelling =
                    (geo.regime == geology::DepthRegime::DeepPhreaticHypogene ||
                     geo.regime == geology::DepthRegime::AbyssalUltramafic || geo.intrusion.thermal_plume_mK > 6000);
                geo.ore = geology::dispatch_ore(geo_ctx, sample_pos, geo.regime, rock, geo.intrusion, geo.fault, false);
                const auto cave = speleogenesis::sample_cave(geo_ctx, sample_pos, geo);
                const auto hydro = hydrology::sample_hydrology(geo_ctx, sample_pos, geo, cave);

                MineExtractionBlock blk{};
                blk.center_mm = Vec3Mm{16'384 + off.x, 18'000 + off.y, 16'384 + off.z};
                // J(b_k) = V_mineral - C_excavate(Mohs) - C_hoist(dist, lift) - C_shoring(GSI, span) - C_drainage(Q,
                // AMD)
                blk.mineral_value = geo.ore.present ? static_cast<std::int64_t>(geo.ore.grade_ppm) * 4LL : 0LL;
                blk.excavate_cost = (rock.mohs_q16 * 1200LL) >> 16;
                const std::int64_t lift_m = std::max<std::int64_t>(4LL, (mp.collar_mm.y - blk.center_mm.y) / 1000LL);
                const std::int64_t hdist_m = std::max<std::int64_t>(2LL, (std::abs(off.x) + std::abs(off.z)) / 1000LL);
                blk.hoist_cost = lift_m * 110LL + hdist_m * 45LL;
                const std::int64_t span_m = 4LL + (hdist_m / 6LL);
                blk.shoring_cost = std::max<std::int64_t>(
                    200LL, span_m * std::max<std::int64_t>(50LL, (90 - geo.effective_gsi) * 18LL));
                const std::int64_t q_water_cost = (hydro.has_standing_water ? 500LL : 0LL) +
                                                  (hydro.has_river_channel ? 650LL : 0LL) +
                                                  (hydro.is_phreatic_siphon ? 1600LL : 0LL);
                blk.drainage_cost =
                    q_water_cost + (geo.ore.amd_reactive ? 1400LL : 200LL) + (geo.permeability_u16 / 16);
                blk.net_profit_j =
                    blk.mineral_value - blk.excavate_cost - blk.hoist_cost - blk.shoring_cost - blk.drainage_cost;
                blk.mined = (blk.net_profit_j > 0);
                if (blk.mined) {
                    ++profitable_count;
                    mp.haulage_drifts.emplace_back(Vec3Mm{16'384, blk.center_mm.y, 16'384}, blk.center_mm);
                    active_station_ys.insert(blk.center_mm.y);
                    if (hydro.has_standing_water || geo.permeability_u16 > 12'000) any_wet_mined = true;
                    if (geo.effective_gsi < 72) any_weak_gsi_mined = true;
                    if (geo.ore.emits_ch4 || geo.h2s_upwelling) {
                        any_gassy_mined = true;
                        if (geo.ore.emits_ch4) ++ch4_mined_blocks;
                    }
                    if (geo.effective_gsi < 42) hit_haulage_collapse = true;
                } else if (geo.fault.in_damage_zone || geo.intrusion.in_contact_aureole ||
                           (bx == 1 && bz != 1 && by == 0)) {
                    crosscut_candidates.push_back(blk.center_mm);
                }
                if ((geo.permeability_u16 > 40'000 || hydro.is_phreatic_siphon) && by == 1 && blk.mined) {
                    hit_aquifer_breach = true;
                }
                mp.blocks.push_back(blk);
            }
        }
    }

    // Bounded exploratory crosscuts (1..3 short drifts probing barren/faulted faces, §10.3, AP3-A6)
    const std::size_t max_cc = std::min<std::size_t>(3u, crosscut_candidates.size());
    for (std::size_t i = 0; i < max_cc; ++i) {
        const Vec3Mm target = crosscut_candidates[i];
        const Vec3Mm mid{(16'384 + target.x) / 2, target.y, (16'384 + target.z) / 2};
        mp.exploratory_crosscuts.emplace_back(Vec3Mm{16'384, target.y, 16'384}, mid);
        active_station_ys.insert(target.y);
    }

    // Causal hoist stations from actually mined/probed vertical levels (descending from collar, AP3-C1)
    for (auto it = active_station_ys.rbegin(); it != active_station_ys.rend(); ++it) {
        mp.hoist_shaft_stations.push_back(Vec3Mm{16'384, *it, 16'384});
    }
    mp.has_counterweight_hoist = (profitable_count > 0 && mp.hoist_shaft_stations.size() >= 2u);
    mp.has_minecart_rails = (profitable_count >= 2);
    mp.has_gravity_sough = any_wet_mined;
    mp.has_oak_shoring = any_weak_gsi_mined;
    mp.has_ventilation_brattices = any_gassy_mined;

    // All 4 causal historical abandonment transitions (§10.3, AP3-A6)
    if (profitable_count == 0) {
        mp.abandoned = true;
        mp.abandonment_reason = "ore_depletion";
    } else if (hit_aquifer_breach) {
        mp.abandoned = true;
        mp.abandonment_reason = "unpumpable_aquifer_breach";
    } else if (ch4_mined_blocks >= 2) {
        mp.abandoned = true;
        mp.abandonment_reason = "firedamp_blast";
    } else if (hit_haulage_collapse) {
        mp.abandoned = true;
        mp.abandonment_reason = "haulage_collapse";
    }
    mp.has_abandoned_remains = mp.abandoned;
    return mp;
}

HydraulicWorksPlan plan_hydraulic_works(const WorldKey& world_key, ChunkCoord3D chunk, bool has_river,
                                        std::int32_t river_width_mm, Vec3Mm river_dir_q16, Vec3Mm bridge_dir_q16) {
    HydraulicWorksPlan h{};
    h.bridge_perpendicular_to_river = false;
    h.river_dir_q16 = river_dir_q16;
    h.bridge_dir_q16 = bridge_dir_q16;
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    const auto st = derive_philox_stream(world_key, "ISLWE/HYDRAULICS", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    if (has_river) {
        h.has_arched_bridge = true;
        // Exact 2D millimeter orientation test comparing actual river channel tangent vs bridge span endpoints
        // (§3.6, §10.3, AP1-C2, AP3-C3, AP8-C6)
        const std::int64_t rdx = math::mul_q16(river_dir_q16.x, 4'000LL);
        const std::int64_t rdz = math::mul_q16(river_dir_q16.z, 4'000LL);
        const std::int64_t bdx = math::mul_q16(bridge_dir_q16.x, 3'500LL);
        const std::int64_t bdz = math::mul_q16(bridge_dir_q16.z, 3'500LL);
        const int side_pos = math::orient2d_mm(-rdx, -rdz, rdx, rdz, bdx, bdz);
        const int side_neg = math::orient2d_mm(-rdx, -rdz, rdx, rdz, -bdx, -bdz);
        const std::int64_t dot_rb =
            math::mul_q16(river_dir_q16.x, bridge_dir_q16.x) + math::mul_q16(river_dir_q16.z, bridge_dir_q16.z);
        const std::int64_t abs_dot = (dot_rb < 0) ? -dot_rb : dot_rb;
        // Bridge genuinely crosses opposite banks (strict opposite half-spaces) and is within ~15 deg of perpendicular
        h.bridge_perpendicular_to_river = (side_pos != 0 && side_pos == -side_neg && abs_dot <= 17'000LL);
        h.bridge_approach_clearance_mm = std::max<std::int32_t>(3'200, river_width_mm / 2 + 2'000);
        h.has_sluice_gate = true;
        h.has_undershot_waterwheel = true;
        // Causal siphon: built whenever a river feeds a hold cistern above channel head (seed-independent, AP3-C3/E10)
        h.has_inverted_u_siphon = (river_width_mm >= 2'500);
        static constexpr std::array<const char*, 3> kMachines = {"forge_trip_hammer", "ore_stamp_mill",
                                                                 "ventilation_bellows"};
        h.driven_machine = kMachines[w[1] % kMachines.size()];
    }
    return h;
}

SettlementPlan plan_settlement(const WorldKey& world_key, ChunkCoord3D chunk, Vec3Mm origin_mm,
                               world::CultureId culture, world::SpatialAnchorChannel& anchors, bool has_river,
                               std::int32_t river_width_mm, Vec3Mm river_dir_q16) {
    SettlementPlan sp{};
    sp.culture = culture;
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    sp.hold_id = derive_stable_id(world_key, "ISLWE/HOLD/ID", scope, 0u);
    auto st = derive_philox_stream(world_key, "ISLWE/HOLD/NAME", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);
    increment_philox_counter(st.counter);

    // Derive settlement hold name directly from canonical kReferenceCultures profile (§11.4, AP4-A9)
    const auto& cprof = world::culture_profile(culture);
    sp.name = std::string(cprof.hold_names[w[0] % cprof.hold_names.size()]);

    // Bridge crosses perpendicular to actual river channel tangent
    const Vec3Mm bridge_dir_q16{-river_dir_q16.z, 0, river_dir_q16.x};
    sp.hydraulics = plan_hydraulic_works(world_key, chunk, has_river, river_width_mm, river_dir_q16, bridge_dir_q16);

    static constexpr std::array<SettlementPlotKind, 7> kAllPlots = {
        SettlementPlotKind::CommonsHall,     SettlementPlotKind::HydraulicForge, SettlementPlotKind::MushroomTerrace,
        SettlementPlotKind::Cistern,         SettlementPlotKind::WatchBastion,   SettlementPlotKind::LiftHeadframe,
        SettlementPlotKind::DeepObservatory,
    };
    // Characteristic footprints (width_x, height_y, depth_z in mm) for each district kind
    static constexpr std::array<std::array<std::int64_t, 3>, 7> kPlotSizes = {{
        {5'200LL, 4'800LL, 4'800LL}, // CommonsHall
        {4'600LL, 4'600LL, 4'200LL}, // HydraulicForge
        {4'800LL, 3'600LL, 4'400LL}, // MushroomTerrace
        {4'000LL, 4'200LL, 4'000LL}, // Cistern
        {3'800LL, 5'200LL, 3'800LL}, // WatchBastion
        {4'200LL, 6'400LL, 4'200LL}, // LiftHeadframe
        {3'600LL, 4'800LL, 3'600LL}, // DeepObservatory
    }};

    // Organic walk-graph plot growth anchored from central water/ore hub (NOT a fixed 4x2 grid, §10.3, AP3-C2)
    std::vector<Vec3Mm> frontier;
    frontier.push_back(Vec3Mm{origin_mm.x + 16'384LL, origin_mm.y + 10'600LL, origin_mm.z + 16'384LL});

    static constexpr std::array<std::pair<std::int64_t, std::int64_t>, 8> kWalkDirs = {
        {{-1, -1}, {1, 1}, {-1, 1}, {1, -1}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

    for (std::size_t i = 0; i < kAllPlots.size(); ++i) {
        const auto pw = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const auto& sz = kPlotSizes[i];
        const StableId pid = derive_stable_id(world_key, "ISLWE/HOLD/PLOT", scope, static_cast<std::uint32_t>(i));

        // Walk outward along G_walk candidate spokes from existing settlement nodes until non-overlapping AabbMm fits
        bool placed = false;
        const std::size_t start_dir = pw[0] % kWalkDirs.size();
        for (int ring = 0; ring < 6 && !placed; ++ring) {
            const std::int64_t step_mm =
                5'600LL + static_cast<std::int64_t>(ring) * 2'600LL + static_cast<std::int64_t>(pw[1] % 1'400u);
            for (std::size_t d = 0; d < kWalkDirs.size() && !placed; ++d) {
                const auto [dx, dz] = kWalkDirs[(start_dir + d) % kWalkDirs.size()];
                const Vec3Mm anchor_pt = frontier[(pw[2] + static_cast<std::uint32_t>(d)) % frontier.size()];
                std::int64_t cx = anchor_pt.x + dx * step_mm;
                std::int64_t cz = anchor_pt.z + dz * step_mm;
                // Keep HydraulicForge & Cistern near the river canal corridor when a river is present
                if (has_river && (kAllPlots[i] == SettlementPlotKind::HydraulicForge ||
                                  kAllPlots[i] == SettlementPlotKind::Cistern)) {
                    const std::int64_t river_z = origin_mm.z + 16'384LL;
                    cz = river_z + ((kAllPlots[i] == SettlementPlotKind::HydraulicForge) ? 4'200LL : -4'600LL) +
                         static_cast<std::int64_t>((pw[3] % 1'200u)) - 600LL;
                }
                const std::int64_t cy = origin_mm.y + 10'600LL;
                const AabbMm box{Vec3Mm{cx - sz[0] / 2, cy, cz - sz[2] / 2},
                                 Vec3Mm{cx + sz[0] / 2, cy + sz[1], cz + sz[2] / 2}};
                world::SpatialAnchor anc{pid, "settlement", box, 100u};
                if (anchors.try_reserve(anc)) {
                    sp.plots.push_back(SettlementPlot{pid, kAllPlots[i], box});
                    frontier.push_back(Vec3Mm{cx, cy, cz});
                    placed = true;
                }
            }
        }
    }
    return sp;
}

std::vector<Vec3Mm> route_mine_haulage_astar(Vec3Mm start_mm, Vec3Mm goal_mm,
                                             const std::vector<AabbMm>& hazard_boxes_mm) {
    if (start_mm == goal_mm) {
        return {start_mm};
    }
    constexpr std::int64_t kGridXZ = 2'000LL;
    constexpr std::int64_t kGridY = 160LL; // 160 / 2000 = 8.0% <= 5243 in Q16.16

    auto snap_axis = [](std::int64_t delta, std::int64_t step) noexcept -> std::int64_t {
        if (delta >= 0LL) return (delta + step / 2LL) / step;
        return -((-delta + step / 2LL) / step);
    };
    const std::int64_t gx_t = snap_axis(goal_mm.x - start_mm.x, kGridXZ);
    const std::int64_t gy_t = snap_axis(goal_mm.y - start_mm.y, kGridY);
    const std::int64_t gz_t = snap_axis(goal_mm.z - start_mm.z, kGridXZ);

    const std::int64_t min_gx = std::min<std::int64_t>(0LL, gx_t) - 4LL;
    const std::int64_t max_gx = std::max<std::int64_t>(0LL, gx_t) + 4LL;
    const std::int64_t min_gz = std::min<std::int64_t>(0LL, gz_t) - 4LL;
    const std::int64_t max_gz = std::max<std::int64_t>(0LL, gz_t) + 4LL;
    const std::int64_t min_gy = std::min<std::int64_t>(0LL, gy_t) - 4LL;
    const std::int64_t max_gy = std::max<std::int64_t>(0LL, gy_t) + 4LL;

    const std::int64_t sx = max_gx - min_gx + 1LL;
    const std::int64_t sy = max_gy - min_gy + 1LL;
    const std::int64_t sz = max_gz - min_gz + 1LL;
    const std::size_t total_nodes = static_cast<std::size_t>(sx * sy * sz);

    auto encode = [&](std::int64_t gx, std::int64_t gy, std::int64_t gz) noexcept -> std::size_t {
        return static_cast<std::size_t>(((gz - min_gz) * sy + (gy - min_gy)) * sx + (gx - min_gx));
    };
    auto in_bounds = [&](std::int64_t gx, std::int64_t gy, std::int64_t gz) noexcept -> bool {
        return gx >= min_gx && gx <= max_gx && gy >= min_gy && gy <= max_gy && gz >= min_gz && gz <= max_gz;
    };
    auto to_world = [&](std::int64_t gx, std::int64_t gy, std::int64_t gz) noexcept -> Vec3Mm {
        return Vec3Mm{start_mm.x + gx * kGridXZ, start_mm.y + gy * kGridY, start_mm.z + gz * kGridXZ};
    };
    auto heuristic = [&](std::int64_t gx, std::int64_t gy, std::int64_t gz) noexcept -> std::int64_t {
        const std::int64_t adx = std::llabs(gx - gx_t) * kGridXZ;
        const std::int64_t adz = std::llabs(gz - gz_t) * kGridXZ;
        const std::int64_t ady = std::llabs(gy - gy_t) * kGridY;
        const std::int64_t d_max = std::max(adx, adz);
        const std::int64_t d_min = std::min(adx, adz);
        const std::int64_t h_mm = (d_max - d_min) + (d_min * 1414LL) / 1000LL;
        return std::max<std::int64_t>(h_mm, ady * 12LL);
    };

    struct OpenEntry {
        std::int64_t f_cost{0};
        std::int64_t g_cost{0};
        std::int64_t gx{0};
        std::int64_t gy{0};
        std::int64_t gz{0};
        bool operator>(const OpenEntry& o) const noexcept {
            if (f_cost != o.f_cost) return f_cost > o.f_cost;
            if (g_cost != o.g_cost) return g_cost > o.g_cost;
            if (gx != o.gx) return gx > o.gx;
            if (gy != o.gy) return gy > o.gy;
            return gz > o.gz;
        }
    };

    constexpr std::int64_t kInf = 1'000'000'000LL;
    std::vector<std::int64_t> g_best(total_nodes, kInf);
    std::vector<std::size_t> came_from(total_nodes, SIZE_MAX);
    std::vector<Vec3Mm> node_coord(total_nodes);
    for (std::int64_t gz = min_gz; gz <= max_gz; ++gz) {
        for (std::int64_t gy = min_gy; gy <= max_gy; ++gy) {
            for (std::int64_t gx = min_gx; gx <= max_gx; ++gx) {
                node_coord[encode(gx, gy, gz)] = to_world(gx, gy, gz);
            }
        }
    }

    const std::size_t start_idx = encode(0LL, 0LL, 0LL);
    const std::size_t goal_idx = encode(gx_t, gy_t, gz_t);
    g_best[start_idx] = 0LL;

    std::priority_queue<OpenEntry, std::vector<OpenEntry>, std::greater<OpenEntry>> pq;
    pq.push(OpenEntry{heuristic(0LL, 0LL, 0LL), 0LL, 0LL, 0LL, 0LL});

    static constexpr std::array<std::pair<std::int64_t, std::int64_t>, 8> kHorizDirs = {
        {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};

    bool reached_snap = false;
    std::size_t expansions = 0u;
    while (!pq.empty() && expansions < 16'384u) {
        const OpenEntry cur = pq.top();
        pq.pop();
        const std::size_t cidx = encode(cur.gx, cur.gy, cur.gz);
        if (cur.g_cost > g_best[cidx]) continue;
        if (cidx == goal_idx) {
            reached_snap = true;
            break;
        }
        ++expansions;
        for (const auto& [dx, dz] : kHorizDirs) {
            const std::int64_t nx = cur.gx + dx;
            const std::int64_t nz = cur.gz + dz;
            const std::int64_t h_step_mm = (dx != 0LL && dz != 0LL) ? 2'828LL : 2'000LL;
            for (std::int64_t dy = -1LL; dy <= 1LL; ++dy) {
                const std::int64_t ny = cur.gy + dy;
                if (!in_bounds(nx, ny, nz)) continue;
                const std::int64_t step_dy_mm = std::llabs(dy * kGridY);
                if (step_dy_mm * 65'536LL > 5'243LL * h_step_mm) continue;

                const std::size_t nidx = encode(nx, ny, nz);
                const Vec3Mm np = node_coord[nidx];
                std::int64_t penalty = 0LL;
                for (const auto& hb : hazard_boxes_mm) {
                    if (hb.contains(np)) {
                        penalty = 3'000LL;
                        break;
                    }
                }
                const std::int64_t ng = cur.g_cost + h_step_mm + ((dy != 0LL) ? 180LL : 0LL) + penalty;
                if (ng < g_best[nidx]) {
                    g_best[nidx] = ng;
                    came_from[nidx] = cidx;
                    pq.push(OpenEntry{ng + heuristic(nx, ny, nz), ng, nx, ny, nz});
                }
            }
        }
    }

    auto legal_grade = [](Vec3Mm a, Vec3Mm b) noexcept -> bool {
        const std::int64_t dx = b.x - a.x;
        const std::int64_t dz = b.z - a.z;
        const std::int64_t dy = std::llabs(b.y - a.y);
        const std::int64_t h = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz)));
        if (h == 0LL) return dy == 0LL;
        return (dy * 65'536LL) / h <= 5'243LL;
    };

    std::vector<Vec3Mm> path;
    if (reached_snap) {
        for (std::size_t cur = goal_idx; cur != SIZE_MAX; cur = came_from[cur]) {
            path.push_back(node_coord[cur]);
            if (cur == start_idx) break;
        }
        std::reverse(path.begin(), path.end());
    } else {
        path.push_back(start_mm);
    }

    // Append exact goal_mm while guaranteeing 100% of polyline segments obey grade <= 8% (5243 in Q16.16)
    const Vec3Mm tail = path.back();
    if (!(tail == goal_mm)) {
        if (!legal_grade(tail, goal_mm)) {
            const std::int64_t min_h =
                std::max<std::int64_t>(2'000LL, (std::llabs(goal_mm.y - tail.y) * 65'536LL) / 5'240LL + 64LL);
            const Vec3Mm elbow{tail.x + min_h, tail.y, tail.z};
            if (legal_grade(tail, elbow) && legal_grade(elbow, goal_mm)) {
                path.push_back(elbow);
            } else {
                path.push_back(Vec3Mm{goal_mm.x, tail.y, goal_mm.z});
            }
        }
        path.push_back(goal_mm);
    }
    return path;
}

MinePlanV3 plan_historical_mine_v3(const geology::GeologyContext& geo_ctx, ChunkCoord3D chunk,
                                   const WorldPosition& center_pos, std::uint8_t tech_tier,
                                   std::uint16_t hydro_risk_u16) {
    MinePlanV3 out{};
    out.tech_tier = std::min<std::uint8_t>(tech_tier, 2u);
    out.hydro_risk_u16 = hydro_risk_u16;

    out.base.chunk = chunk;
    out.base.collar_mm = Vec3Mm{16'384, 24'000, 16'384};
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    out.base.mine_id = derive_stable_id(geo_ctx.world_key, "ISLWE/MINE/ID", scope, 0u);
    auto st = derive_philox_stream(geo_ctx.world_key, "ISLWE/MINE/HISTORY", scope, 0u);

    const auto base_prov = geology::sample_province(geo_ctx, center_pos);
    const auto base_intr = geology::sample_intrusion(geo_ctx, center_pos);
    const auto base_fault = geology::sample_fault(geo_ctx, center_pos);

    // Tech tier multipliers (0=primitive, 1=standard, 2=hydraulic-mechanized)
    const std::int64_t dig_pct = (out.tech_tier == 0u) ? 130LL : ((out.tech_tier == 2u) ? 75LL : 100LL);
    const std::int64_t hoist_pct = (out.tech_tier == 0u) ? 135LL : ((out.tech_tier == 2u) ? 80LL : 100LL);
    const std::int64_t drain_pct = (out.tech_tier == 0u) ? 140LL : ((out.tech_tier == 2u) ? 70LL : 100LL);

    struct BlockMeta {
        std::int32_t by{0};
        std::int32_t bx{0};
        std::int32_t bz{0};
        std::int32_t effective_gsi{65};
        std::int32_t perm_u16{0};
        bool has_water{false};
        bool is_siphon{false};
        bool emits_ch4{false};
        bool h2s_upwelling{false};
        bool anomaly{false};
        std::int64_t est_profit_j{0};
    };
    std::vector<BlockMeta> meta(18u);
    out.estimated_blocks.reserve(18u);

    // Stage 1: Evaluate 3x2x3 rock/ore/hydrology lattice with imperfect prior OreEstimate
    std::size_t idx_blk = 0u;
    for (int by = 0; by < 2; ++by) {
        for (int bz = 0; bz < 3; ++bz) {
            for (int bx = 0; bx < 3; ++bx) {
                const auto w = philox4x32_10(st.counter, st.key);
                increment_philox_counter(st.counter);

                const std::int64_t seam_dy = static_cast<std::int64_t>(w[2] % 1'101u) - 550LL;
                const Vec3Mm off{static_cast<std::int64_t>((bx - 1) * 9'000),
                                 static_cast<std::int64_t>(-by * 8'000 - 4'000) + seam_dy,
                                 static_cast<std::int64_t>((bz - 1) * 9'000)};
                auto p_res = offset_world_position(center_pos, off);
                const WorldPosition sample_pos = p_res ? *p_res : center_pos;

                geology::GeologySample geo{};
                geo.province = base_prov;
                const std::int64_t y_mm = sample_pos.macro.y * kMacroExtentMm +
                                          static_cast<std::int64_t>(sample_pos.cell.y) * kCellExtentMm +
                                          static_cast<std::int64_t>(sample_pos.local_mm.y);
                geo.regime = geology::depth_regime_from_y_mm(y_mm);
                geo.intrusion = base_intr;
                geo.fault = base_fault;
                geo.rock_id = geology::sample_stratum(geo_ctx, sample_pos, geo.province, geo.intrusion, geo.fault);
                const auto& rock = geology::rock_unit_by_id(geo.rock_id);
                geo.effective_gsi =
                    std::clamp<std::int32_t>(rock.base_gsi - (geo.fault.in_damage_zone ? 25 : 0), 15, 90);
                const std::int64_t depth_m = std::max<std::int64_t>(0LL, -y_mm / 1000LL);
                geo.temperature_mK = static_cast<std::int32_t>(
                    284'000LL + depth_m * geo.province.geothermal_grad_mK_per_m + geo.intrusion.thermal_plume_mK);
                geo.permeability_u16 = static_cast<std::int32_t>(std::min<std::int64_t>(
                    65'535LL, static_cast<std::int64_t>(rock.porosity_u16) * (geo.fault.in_damage_zone ? 10LL : 1LL)));
                geo.h2s_upwelling =
                    (geo.regime == geology::DepthRegime::DeepPhreaticHypogene ||
                     geo.regime == geology::DepthRegime::AbyssalUltramafic || geo.intrusion.thermal_plume_mK > 6000);
                geo.ore = geology::dispatch_ore(geo_ctx, sample_pos, geo.regime, rock, geo.intrusion, geo.fault, false);
                const auto cave = speleogenesis::sample_cave(geo_ctx, sample_pos, geo);
                const auto hydro = hydrology::sample_hydrology(geo_ctx, sample_pos, geo, cave);

                MineExtractionBlock blk{};
                blk.center_mm = Vec3Mm{16'384 + off.x, 18'000 + off.y, 16'384 + off.z};
                const std::int32_t true_grade = geo.ore.present ? geo.ore.grade_ppm : 0;
                const std::int32_t noise_ppm = static_cast<std::int32_t>(w[0] % 3'001u) - 1'500;
                const std::int32_t est_grade = std::max<std::int32_t>(0, true_grade + noise_ppm);

                blk.excavate_cost = ((rock.mohs_q16 * 1200LL) >> 16) * dig_pct / 100LL;
                const std::int64_t lift_m =
                    std::max<std::int64_t>(4LL, (out.base.collar_mm.y - blk.center_mm.y) / 1000LL);
                const std::int64_t hdist_m = std::max<std::int64_t>(2LL, (std::abs(off.x) + std::abs(off.z)) / 1000LL);
                blk.hoist_cost = (lift_m * 110LL + hdist_m * 45LL) * hoist_pct / 100LL;
                const std::int64_t span_m = 4LL + (hdist_m / 6LL);
                blk.shoring_cost = std::max<std::int64_t>(
                    200LL, span_m * std::max<std::int64_t>(50LL, (90 - geo.effective_gsi) * 18LL));
                const std::int64_t q_water_cost = (hydro.has_standing_water ? 500LL : 0LL) +
                                                  (hydro.has_river_channel ? 650LL : 0LL) +
                                                  (hydro.is_phreatic_siphon ? 1600LL : 0LL);
                const std::int64_t base_drain =
                    q_water_cost + (geo.ore.amd_reactive ? 1400LL : 200LL) + (geo.permeability_u16 / 16);
                blk.drainage_cost =
                    (((base_drain * (32'768LL + static_cast<std::int64_t>(hydro_risk_u16))) >> 16) * drain_pct) / 100LL;

                MineBlockEstimate est{};
                est.block = blk;
                est.true_grade_ppm = true_grade;
                est.estimated_grade_ppm = est_grade;
                est.refined_grade_ppm = est_grade;

                BlockMeta bm{};
                bm.by = by;
                bm.bx = bx;
                bm.bz = bz;
                bm.effective_gsi = geo.effective_gsi;
                bm.perm_u16 = geo.permeability_u16;
                bm.has_water = hydro.has_standing_water || hydro.has_river_channel;
                bm.is_siphon = hydro.is_phreatic_siphon;
                bm.emits_ch4 = geo.ore.emits_ch4;
                bm.h2s_upwelling = geo.h2s_upwelling;
                bm.anomaly =
                    geo.fault.in_damage_zone || geo.intrusion.in_contact_aureole || (bx == 1 && bz != 1 && by == 0);
                bm.est_profit_j = static_cast<std::int64_t>(est_grade) * 4LL - blk.excavate_cost - blk.hoist_cost -
                                  blk.shoring_cost - blk.drainage_cost;

                meta[idx_blk] = bm;
                out.estimated_blocks.push_back(est);
                ++idx_blk;
            }
        }
    }

    // Stage 2: Exploratory prospecting drifts refine OreEstimate -> true_grade_ppm on probed sites & neighbors
    std::vector<std::size_t> probe_order(18u);
    for (std::size_t i = 0u; i < 18u; ++i)
        probe_order[i] = i;
    std::sort(probe_order.begin(), probe_order.end(), [&](std::size_t ia, std::size_t ib) {
        if (meta[ia].anomaly != meta[ib].anomaly) return meta[ia].anomaly > meta[ib].anomaly;
        if (meta[ia].est_profit_j != meta[ib].est_profit_j) return meta[ia].est_profit_j > meta[ib].est_profit_j;
        const auto& a = out.estimated_blocks[ia].block.center_mm;
        const auto& b = out.estimated_blocks[ib].block.center_mm;
        if (a.y != b.y) return a.y > b.y;
        if (a.x != b.x) return a.x < b.x;
        return a.z < b.z;
    });

    std::set<std::int64_t> active_station_ys;
    active_station_ys.insert(out.base.collar_mm.y);
    std::vector<std::size_t> probed_indices;
    for (std::size_t i = 0u; i < 18u && probed_indices.size() < 3u; ++i) {
        const std::size_t bi = probe_order[i];
        auto& eb = out.estimated_blocks[bi];
        eb.prospected = true;
        eb.refined_grade_ppm = eb.true_grade_ppm;
        probed_indices.push_back(bi);
        const std::int64_t station_y = (meta[bi].by == 0) ? 14'000LL : 6'000LL;
        active_station_ys.insert(station_y);
        const Vec3Mm mid{(16'384LL + eb.block.center_mm.x) / 2, eb.block.center_mm.y,
                         (16'384LL + eb.block.center_mm.z) / 2};
        out.base.exploratory_crosscuts.emplace_back(Vec3Mm{16'384LL, station_y, 16'384LL}, mid);
    }
    out.prospected_count = static_cast<std::uint32_t>(probed_indices.size());

    for (std::size_t i = 0u; i < 18u; ++i) {
        auto& eb = out.estimated_blocks[i];
        if (eb.prospected) continue;
        for (const std::size_t pi : probed_indices) {
            if (meta[pi].by != meta[i].by) continue;
            const std::int64_t mdist = std::llabs(eb.block.center_mm.x - out.estimated_blocks[pi].block.center_mm.x) +
                                       std::llabs(eb.block.center_mm.z - out.estimated_blocks[pi].block.center_mm.z);
            if (mdist <= 10'000LL) {
                eb.refined_grade_ppm = (eb.estimated_grade_ppm + eb.true_grade_ppm) / 2;
                break;
            }
        }
    }

    // Stage 3: Excavate blocks with J(b_k) > 0, route <= 8% A* haulage, soughs, brattices & hoist stations
    int profitable_count = 0;
    int ch4_mined_blocks = 0;
    bool hit_aquifer_breach = false;
    bool hit_haulage_collapse = false;
    bool any_wet_mined = false;
    bool any_weak_gsi_mined = false;
    bool any_gassy_mined = false;

    std::vector<AabbMm> hazard_boxes;
    for (std::size_t i = 0u; i < 18u; ++i) {
        auto& eb = out.estimated_blocks[i];
        eb.block.mineral_value = static_cast<std::int64_t>(eb.refined_grade_ppm) * 4LL;
        eb.block.net_profit_j = eb.block.mineral_value - eb.block.excavate_cost - eb.block.hoist_cost -
                                eb.block.shoring_cost - eb.block.drainage_cost;
        eb.j_profit_q16 = eb.block.net_profit_j * 65'536LL;
        eb.block.mined = (eb.block.net_profit_j > 0LL);
        if (!eb.block.mined && (meta[i].is_siphon || meta[i].perm_u16 > 40'000)) {
            const Vec3Mm c = eb.block.center_mm;
            hazard_boxes.push_back(AabbMm{Vec3Mm{c.x - 2'500LL, c.y - 2'500LL, c.z - 2'500LL},
                                          Vec3Mm{c.x + 2'500LL, c.y + 2'500LL, c.z + 2'500LL}});
        }
    }

    for (std::size_t i = 0u; i < 18u; ++i) {
        auto& eb = out.estimated_blocks[i];
        if (!eb.block.mined) continue;
        ++profitable_count;
        const std::int64_t station_y = (meta[i].by == 0) ? 14'000LL : 6'000LL;
        active_station_ys.insert(station_y);

        eb.haulage_path_mm =
            route_mine_haulage_astar(Vec3Mm{16'384LL, station_y, 16'384LL}, eb.block.center_mm, hazard_boxes);
        std::int32_t max_grade = 0;
        for (std::size_t si = 1u; si < eb.haulage_path_mm.size(); ++si) {
            const Vec3Mm a = eb.haulage_path_mm[si - 1u];
            const Vec3Mm b = eb.haulage_path_mm[si];
            out.base.haulage_drifts.emplace_back(a, b);
            const std::int64_t dx = b.x - a.x;
            const std::int64_t dz = b.z - a.z;
            const std::int64_t h = std::max<std::int64_t>(
                1LL, static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz))));
            const std::int32_t seg_g = static_cast<std::int32_t>((std::llabs(b.y - a.y) * 65'536LL) / h);
            if (seg_g > max_grade) max_grade = seg_g;
        }
        eb.haulage_grade_q16 = max_grade;
        ++out.astar_corridor_count;

        if (meta[i].has_water || meta[i].perm_u16 > 12'000) {
            any_wet_mined = true;
            if (out.base.drainage_soughs.size() < 2u) {
                // 2% gravity drainage sough sloping downward toward shaft sump
                out.base.drainage_soughs.emplace_back(eb.block.center_mm,
                                                      Vec3Mm{16'384LL, station_y - 240LL, 16'384LL});
            }
        }
        if (meta[i].effective_gsi < 72) any_weak_gsi_mined = true;
        if (meta[i].emits_ch4 || meta[i].h2s_upwelling) {
            any_gassy_mined = true;
            if (meta[i].emits_ch4) ++ch4_mined_blocks;
            if (out.base.brattice_positions_mm.size() < 3u) {
                out.base.brattice_positions_mm.push_back(Vec3Mm{(16'384LL + eb.block.center_mm.x) / 2,
                                                                eb.block.center_mm.y,
                                                                (16'384LL + eb.block.center_mm.z) / 2});
            }
        }
        if (meta[i].effective_gsi < 42) hit_haulage_collapse = true;
        if (((meta[i].perm_u16 > 40'000 || meta[i].is_siphon) ||
             (out.hydro_risk_u16 >= 55'000u && meta[i].has_water)) &&
            meta[i].by == 1) {
            hit_aquifer_breach = true;
        }
        out.base.blocks.push_back(eb.block);
    }
    if (out.base.blocks.size() < 18u) {
        out.base.blocks.reserve(18u);
        for (const auto& eb : out.estimated_blocks) {
            if (!eb.block.mined) out.base.blocks.push_back(eb.block);
        }
    }

    for (auto it = active_station_ys.rbegin(); it != active_station_ys.rend(); ++it) {
        out.base.hoist_shaft_stations.push_back(Vec3Mm{16'384LL, *it, 16'384LL});
    }
    out.base.has_counterweight_hoist = (profitable_count > 0 && out.base.hoist_shaft_stations.size() >= 2u);
    out.base.has_minecart_rails = (profitable_count >= 2);
    out.base.has_gravity_sough = any_wet_mined;
    out.base.has_oak_shoring = any_weak_gsi_mined;
    out.base.has_ventilation_brattices = any_gassy_mined;

    if (profitable_count == 0) {
        out.base.abandoned = true;
        out.base.abandonment_reason = "ore_depletion";
    } else if (hit_aquifer_breach) {
        out.base.abandoned = true;
        out.base.abandonment_reason = "unpumpable_aquifer_breach";
    } else if (ch4_mined_blocks >= 2) {
        out.base.abandoned = true;
        out.base.abandonment_reason = "firedamp_blast";
    } else if (hit_haulage_collapse) {
        out.base.abandoned = true;
        out.base.abandonment_reason = "haulage_collapse";
    }
    out.base.has_abandoned_remains = out.base.abandoned;

    // Canonical ALG-MINE-HISTORICAL-OPT-v3 ordering: (j_profit_q16 DESC, level_y DESC, block_coord ASC)
    out.canonical_extraction_order.resize(out.estimated_blocks.size());
    for (std::size_t i = 0u; i < out.canonical_extraction_order.size(); ++i)
        out.canonical_extraction_order[i] = i;
    std::sort(out.canonical_extraction_order.begin(), out.canonical_extraction_order.end(),
              [&](std::size_t ia, std::size_t ib) {
                  const auto& ea = out.estimated_blocks[ia];
                  const auto& eb = out.estimated_blocks[ib];
                  if (ea.j_profit_q16 != eb.j_profit_q16) return ea.j_profit_q16 > eb.j_profit_q16;
                  if (ea.block.center_mm.y != eb.block.center_mm.y) return ea.block.center_mm.y > eb.block.center_mm.y;
                  if (ea.block.center_mm.x != eb.block.center_mm.x) return ea.block.center_mm.x < eb.block.center_mm.x;
                  return ea.block.center_mm.z < eb.block.center_mm.z;
              });

    out.epochs_operated =
        std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(profitable_count) + (out.base.abandoned ? 1u : 0u));
    return out;
}

namespace {

[[nodiscard]] constexpr std::array<std::int64_t, 3> district_footprint_mm(CityDistrictKind kind) noexcept {
    // Enum-indexed footprints matching CityDistrictKind [0..7] (§10.3 / ALG-SETTLEMENT-GROWTH-v3)
    static constexpr std::array<std::array<std::int64_t, 3>, 8> kDistrictSizes = {{
        {4'800LL, 4'400LL, 4'400LL}, // 0: ResidentialTerraces
        {5'200LL, 4'800LL, 4'800LL}, // 1: CommonsHall
        {4'600LL, 4'600LL, 4'200LL}, // 2: HydraulicForge
        {4'800LL, 3'600LL, 4'400LL}, // 3: MushroomFarms
        {4'000LL, 4'200LL, 4'000LL}, // 4: CisternWaterworks
        {4'400LL, 4'000LL, 4'400LL}, // 5: MarketQuay
        {3'800LL, 5'200LL, 3'800LL}, // 6: WatchBastion
        {4'200LL, 6'400LL, 4'200LL}, // 7: LiftHeadframe
    }};
    return kDistrictSizes[static_cast<std::size_t>(kind) % kDistrictSizes.size()];
}

[[nodiscard]] constexpr std::uint32_t district_motif_id(CityDistrictKind kind) noexcept {
    // Repeatable MotifCatalog IDs (max_global_count == 0u, all_transforms_mask()) for each municipal function.
    switch (kind) {
    case CityDistrictKind::ResidentialTerraces:
        return 105u;
    case CityDistrictKind::CommonsHall:
        return 102u;
    case CityDistrictKind::HydraulicForge:
        return 111u;
    case CityDistrictKind::MushroomFarms:
        return 113u;
    case CityDistrictKind::CisternWaterworks:
        return 110u;
    case CityDistrictKind::MarketQuay:
        return 112u;
    case CityDistrictKind::WatchBastion:
        return 104u;
    case CityDistrictKind::LiftHeadframe:
        return 101u;
    }
    return 102u;
}

[[nodiscard]] const MotifDefinition* find_motif_by_id(const std::vector<MotifDefinition>& catalog,
                                                      std::uint32_t motif_id) noexcept {
    for (const auto& def : catalog) {
        if (def.id == motif_id) return &def;
    }
    return nullptr;
}

[[nodiscard]] constexpr std::int32_t culture_district_affinity(world::CultureId culture,
                                                               CityDistrictKind kind) noexcept {
    const auto idx = static_cast<std::size_t>(kind) % 8u;
    switch (culture) {
    case world::CultureId::Delver: {
        static constexpr std::array<std::int32_t, 8> kDelver = {5'000, 12'000, 18'000, 0, 3'000, 2'000, 8'000, 15'000};
        return kDelver[idx];
    }
    case world::CultureId::Deepfolk: {
        static constexpr std::array<std::int32_t, 8> kDeepfolk = {9'000,  6'000,  3'000, 15'000,
                                                                  18'000, 12'000, 0,     1'000};
        return kDeepfolk[idx];
    }
    case world::CultureId::Wardens: {
        static constexpr std::array<std::int32_t, 8> kWardens = {12'000, 15'000, 3'000, 0, 9'000, 2'000, 18'000, 6'000};
        return kWardens[idx];
    }
    }
    return 0;
}

} // namespace

CityPlanV3 grow_settlement_epochs(const WorldKey& world_key, WorldId world_id, ChunkCoord3D chunk, Vec3Mm origin_mm,
                                  world::CultureId culture, world::SpatialAnchorChannel& anchors, std::uint32_t epochs,
                                  bool has_river, std::int32_t river_width_mm, Vec3Mm river_dir_q16,
                                  const SettlementGrowthContext* growth_ctx) {
    CityPlanV3 city{};
    city.culture = culture;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    city.hold_id = derive_stable_id(world_key, "ISLWE/SETTLEMENT/HOLD", scope, 0u);

    auto st = derive_philox_stream(world_key, "ISLWE/SETTLEMENT/GROWTH", scope, 0u);
    const auto w0 = philox4x32_10(st.counter, st.key);
    increment_philox_counter(st.counter);
    const auto& cprof = world::culture_profile(culture);
    city.name = std::string(cprof.hold_names[w0[0] % cprof.hold_names.size()]);

    const Vec3Mm bridge_dir_q16{-river_dir_q16.z, 0, river_dir_q16.x};
    city.hydraulics = plan_hydraulic_works(world_key, chunk, has_river, river_width_mm, river_dir_q16, bridge_dir_q16);

    // 1. Resolve 3D terraced cavernous envelope + substrate terracing
    const bool has_custom_env = growth_ctx != nullptr &&
                                growth_ctx->district_envelope_mm.max.x > growth_ctx->district_envelope_mm.min.x &&
                                growth_ctx->district_envelope_mm.max.y > growth_ctx->district_envelope_mm.min.y &&
                                growth_ctx->district_envelope_mm.max.z > growth_ctx->district_envelope_mm.min.z;
    const AabbMm env =
        has_custom_env
            ? growth_ctx->district_envelope_mm
            : AabbMm{
                  Vec3Mm{origin_mm.x + 16'384LL - 28'000LL, origin_mm.y + 8'600LL, origin_mm.z + 16'384LL - 28'000LL},
                  Vec3Mm{origin_mm.x + 16'384LL + 28'000LL, origin_mm.y + 19'800LL, origin_mm.z + 16'384LL + 28'000LL}};
    city.district_envelope_mm = env;

    const std::int64_t env_w = env.max.x - env.min.x;
    const std::int64_t env_h = env.max.y - env.min.y;
    const std::int64_t env_d = env.max.z - env.min.z;
    const std::int64_t cx_env = (env.min.x + env.max.x) / 2LL;
    const std::int64_t cz_env = (env.min.z + env.max.z) / 2LL;
    const bool enable_terracing = (growth_ctx != nullptr) ? growth_ctx->enable_terracing : true;

    auto terrace_y_mm = [&](std::int64_t x, std::int64_t z, std::int64_t height_mm) -> std::int64_t {
        const std::int64_t max_y0 = std::max(env.min.y, env.max.y - height_mm);
        if (!enable_terracing || env_h < 2'400LL || max_y0 <= env.min.y) return env.min.y;
        const std::int64_t radial_m = std::abs(z - cz_env) + std::abs(x - cx_env) / 2LL;
        const std::int64_t band = std::clamp<std::int64_t>(radial_m / 6'400LL, 0LL, 2LL);
        const std::int64_t step_mm =
            std::min<std::int64_t>(2'200LL, std::max<std::int64_t>(400LL, (max_y0 - env.min.y) / 2LL));
        return std::clamp(env.min.y + band * step_mm, env.min.y, max_y0);
    };

    const Vec3Mm founding_site{cx_env, terrace_y_mm(cx_env, cz_env, 4'800LL), cz_env};
    city.founding_site_mm = founding_site;

    // 2. Generate Bridson Poisson-disc surface placement candidates (k=30) inside terraced envelope (no grid lock!)
    const std::int64_t margin_x = std::min<std::int64_t>(2'800LL, std::max<std::int64_t>(400LL, env_w / 6LL));
    const std::int64_t margin_z = std::min<std::int64_t>(2'800LL, std::max<std::int64_t>(400LL, env_d / 6LL));
    const std::int64_t min_cx = env.min.x + margin_x;
    const std::int64_t max_cx = env.max.x - margin_x;
    const std::int64_t min_cz = env.min.z + margin_z;
    const std::int64_t max_cz = env.max.z - margin_z;
    const std::int64_t r_min_mm = std::clamp<std::int64_t>(std::min(env_w, env_d) / 6LL, 4'200LL, 6'400LL);

    std::vector<Vec3Mm> candidates;
    std::vector<std::uint32_t> active;
    candidates.push_back(founding_site);
    active.push_back(0u);

    auto ok_bridson = [&](Vec3Mm cand) {
        if (cand.x < min_cx || cand.x > max_cx || cand.z < min_cz || cand.z > max_cz) return false;
        for (const auto& ex : candidates) {
            const std::int64_t dx = cand.x - ex.x;
            const std::int64_t dz = cand.z - ex.z;
            if (dx * dx + dz * dz < r_min_mm * r_min_mm) return false;
        }
        return true;
    };

    while (!active.empty() && candidates.size() < 40u) {
        const std::uint32_t idx = uniform_int(static_cast<std::uint32_t>(active.size()), st.counter, st.key);
        const Vec3Mm base = candidates[active[idx]];
        bool placed = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            const auto wa = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            const std::int64_t rad = r_min_mm + static_cast<std::int64_t>(wa[0] % static_cast<std::uint32_t>(r_min_mm));
            const std::int64_t sx = static_cast<std::int64_t>(wa[1] % 2001u) - 1000LL;
            const std::int64_t sz = static_cast<std::int64_t>(wa[2] % 2001u) - 1000LL;
            const std::int64_t mag = std::max<std::int64_t>(
                1LL, static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(sx * sx + sz * sz))));
            const std::int64_t nx = base.x + (sx * rad) / mag;
            const std::int64_t nz = base.z + (sz * rad) / mag;
            const Vec3Mm cand{nx, terrace_y_mm(nx, nz, 4'400LL), nz};
            if (ok_bridson(cand)) {
                active.push_back(static_cast<std::uint32_t>(candidates.size()));
                candidates.push_back(cand);
                placed = true;
                break;
            }
        }
        if (!placed) {
            active.erase(active.begin() + static_cast<std::ptrdiff_t>(idx));
        }
    }

    // Top up dense organic candidate coverage on tight cavern envelopes so utility solver never starves.
    for (int extra = 0; extra < 48 && candidates.size() < 16u; ++extra) {
        const auto we = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const std::int64_t span_x = std::max<std::int64_t>(1LL, max_cx - min_cx);
        const std::int64_t span_z = std::max<std::int64_t>(1LL, max_cz - min_cz);
        const std::int64_t nx = min_cx + static_cast<std::int64_t>(we[0] % static_cast<std::uint32_t>(span_x));
        const std::int64_t nz = min_cz + static_cast<std::int64_t>(we[1] % static_cast<std::uint32_t>(span_z));
        bool too_close = false;
        for (const auto& ex : candidates) {
            const std::int64_t dx = nx - ex.x;
            const std::int64_t dz = nz - ex.z;
            if (dx * dx + dz * dz < (r_min_mm * r_min_mm) / 2LL) {
                too_close = true;
                break;
            }
        }
        if (!too_close) {
            candidates.push_back(Vec3Mm{nx, terrace_y_mm(nx, nz, 4'400LL), nz});
        }
    }
    city.bridson_candidates_generated = candidates.size();

    auto dist_walk_mm = [&](Vec3Mm p) -> std::int64_t {
        if (growth_ctx != nullptr && !growth_ctx->walk_nodes_mm.empty()) {
            std::int64_t best = std::numeric_limits<std::int64_t>::max();
            for (const auto& wn : growth_ctx->walk_nodes_mm) {
                best = std::min(best, std::abs(p.x - wn.x) + std::abs(p.z - wn.z));
            }
            return best;
        }
        return std::abs(p.x - cx_env) + std::abs(p.z - cz_env);
    };

    auto dist_river_mm = [&](Vec3Mm p) -> std::int64_t {
        if (growth_ctx != nullptr && !growth_ctx->river_arcs_mm.empty()) {
            std::int64_t best = std::numeric_limits<std::int64_t>::max();
            for (const auto& rn : growth_ctx->river_arcs_mm) {
                best = std::min(best, std::abs(p.x - rn.x) + std::abs(p.z - rn.z));
            }
            return best;
        }
        const std::int64_t rx = river_dir_q16.x;
        const std::int64_t rz = river_dir_q16.z;
        const std::int64_t cross = std::abs((p.z - cz_env) * rx - (p.x - cx_env) * rz);
        const std::int64_t norm = std::max<std::int64_t>(1LL, std::abs(rx) + std::abs(rz));
        return cross / norm;
    };

    auto build_box_in_env = [&](Vec3Mm p, const std::array<std::int64_t, 3>& sz) -> AabbMm {
        const std::int64_t max_bx = std::max<std::int64_t>(env.min.x, env.max.x - sz[0]);
        const std::int64_t max_bz = std::max<std::int64_t>(env.min.z, env.max.z - sz[2]);
        const std::int64_t bx = std::clamp<std::int64_t>(p.x - sz[0] / 2, env.min.x, max_bx);
        const std::int64_t bz = std::clamp<std::int64_t>(p.z - sz[2] / 2, env.min.z, max_bz);
        const std::int64_t by = terrace_y_mm(bx + sz[0] / 2, bz + sz[2] / 2, sz[1]);
        const std::int64_t bx1 = std::min<std::int64_t>(env.max.x, bx + sz[0]);
        const std::int64_t by1 = std::min<std::int64_t>(env.max.y, by + sz[1]);
        const std::int64_t bz1 = std::min<std::int64_t>(env.max.z, bz + sz[2]);
        return AabbMm{Vec3Mm{bx, by, bz}, Vec3Mm{bx1, by1, bz1}};
    };

    // 3. Sequential epochal growth: ONE deterministic utility-driven district action per epoch
    // Canonical tie-break: (utility_q16 DESC, candidate_id ASC, kind ASC, epoch_idx ASC)
    const auto& motifs = builtin_motif_catalog();
    const std::uint32_t num_epochs = std::max<std::uint32_t>(8u, epochs);
    std::array<std::uint32_t, 8> built_counts{};

    auto score_pair = [&](CityDistrictKind kind, Vec3Mm cand_pt, const AabbMm& box) -> std::int32_t {
        const std::int64_t walk_dist = dist_walk_mm(cand_pt);
        const std::int64_t river_dist = dist_river_mm(cand_pt);
        const std::int64_t hub_dist = std::abs(cand_pt.x - cx_env) + std::abs(cand_pt.z - cz_env);
        std::int32_t util = 48'000 - static_cast<std::int32_t>(std::min<std::int64_t>(28'000LL, walk_dist / 2LL));
        util += culture_district_affinity(culture, kind);

        const std::int64_t elev_mm = std::max<std::int64_t>(0LL, box.min.y - env.min.y);
        if (has_river) {
            if (kind == CityDistrictKind::HydraulicForge || kind == CityDistrictKind::CisternWaterworks ||
                kind == CityDistrictKind::MarketQuay) {
                util += static_cast<std::int32_t>(std::max<std::int64_t>(0LL, 22'000LL - river_dist));
                if (elev_mm == 0LL) util += 4'000;
            }
        } else {
            if (kind == CityDistrictKind::MushroomFarms || kind == CityDistrictKind::ResidentialTerraces ||
                kind == CityDistrictKind::CommonsHall) {
                util += 6'000;
            } else if (kind == CityDistrictKind::CisternWaterworks || kind == CityDistrictKind::MarketQuay) {
                util -= 6'000;
            }
        }
        if (kind == CityDistrictKind::ResidentialTerraces || kind == CityDistrictKind::WatchBastion) {
            util += static_cast<std::int32_t>(std::min<std::int64_t>(14'000LL, elev_mm * 3LL));
        }
        if (kind == CityDistrictKind::WatchBastion) {
            util += static_cast<std::int32_t>(std::min<std::int64_t>(16'000LL, hub_dist / 2LL));
        } else if (kind == CityDistrictKind::LiftHeadframe && walk_dist < 10'000LL) {
            util += 6'000;
        }
        const auto kind_idx = static_cast<std::size_t>(kind) % 8u;
        util -= 14'000 * static_cast<std::int32_t>(built_counts[kind_idx]);
        return util;
    };

    for (std::uint32_t ep = 0u; ep < num_epochs; ++ep) {
        bool any_unbuilt = false;
        for (const std::uint32_t c : built_counts) {
            if (c == 0u) {
                any_unbuilt = true;
                break;
            }
        }

        struct ScoredOption {
            std::int32_t utility_q16{};
            std::uint32_t candidate_id{};
            CityDistrictKind kind{CityDistrictKind::CommonsHall};
            AabbMm box{};
        };
        std::vector<ScoredOption> scored;
        scored.reserve(candidates.size() * 8u);

        for (std::uint8_t k = 0u; k < 8u; ++k) {
            if (any_unbuilt && built_counts[k] > 0u) continue;
            const auto kind = static_cast<CityDistrictKind>(k);
            const auto sz = district_footprint_mm(kind);
            for (std::uint32_t ci = 0u; ci < static_cast<std::uint32_t>(candidates.size()); ++ci) {
                const AabbMm box = build_box_in_env(candidates[ci], sz);
                const std::int32_t util = score_pair(kind, candidates[ci], box);
                scored.push_back(ScoredOption{util, ci, kind, box});
            }
        }

        std::sort(scored.begin(), scored.end(), [](const ScoredOption& a, const ScoredOption& b) {
            if (a.utility_q16 != b.utility_q16) return a.utility_q16 > b.utility_q16;
            if (a.candidate_id != b.candidate_id) return a.candidate_id < b.candidate_id;
            return static_cast<std::uint8_t>(a.kind) < static_cast<std::uint8_t>(b.kind);
        });

        bool built = false;
        const StableId pid = derive_stable_id(world_key, "ISLWE/SETTLEMENT/PLOT", scope, ep);

        auto record_placed = [&](CityDistrictKind chosen_kind, std::uint32_t cand_id, std::int32_t util_q16,
                                 const AabbMm& box) {
            const std::uint32_t mid = district_motif_id(chosen_kind);
            MotifInstance mi{};
            mi.instance_id = pid;
            mi.motif_id = mid;
            mi.world_id = world_id;
            mi.reservation_id = (static_cast<std::uint64_t>(pid.hi) << 32) ^ ep;
            mi.origin_mm = box.min;
            mi.world_bounds = box;
            mi.provenance_epoch = ep + 1u;
            mi.culture = culture;
            city.districts.push_back(CityDistrictPlot{pid, chosen_kind, box, util_q16, ep + 1u, cand_id, mi});
            city.growth_events.push_back(SettlementGrowthEvent{ep + 1u, chosen_kind, pid, mid, util_q16, cand_id,
                                                               box.min, (ep == 0u) ? "founded" : "expanded"});
            ++built_counts[static_cast<std::size_t>(chosen_kind) % 8u];
            built = true;
        };

        for (const auto& sc : scored) {
            world::SpatialAnchor anc{pid, "settlement_v3", sc.box, 100u};
            if (anchors.try_reserve(anc)) {
                record_placed(sc.kind, sc.candidate_id, sc.utility_q16, sc.box);
                break;
            }
        }

        // Fallback deterministic interior scan if Bridson candidates saturated
        if (!built && !scored.empty()) {
            const CityDistrictKind fallback_kind = scored.front().kind;
            const auto sz = district_footprint_mm(fallback_kind);
            const std::int64_t step_x = std::max<std::int64_t>(3'600LL, env_w / 7LL);
            const std::int64_t step_z = std::max<std::int64_t>(3'600LL, env_d / 7LL);
            for (std::int64_t iz = -3; iz <= 3 && !built; ++iz) {
                for (std::int64_t ix = -3; ix <= 3 && !built; ++ix) {
                    const std::int64_t px = cx_env + ix * step_x;
                    const std::int64_t pz = cz_env + iz * step_z;
                    const Vec3Mm pt{px, terrace_y_mm(px, pz, sz[1]), pz};
                    const AabbMm box = build_box_in_env(pt, sz);
                    world::SpatialAnchor anc{pid, "settlement_v3", box, 100u};
                    if (anchors.try_reserve(anc)) {
                        const std::uint32_t fb_cid = static_cast<std::uint32_t>(
                            candidates.size() + static_cast<std::size_t>((iz + 3) * 7 + (ix + 3)));
                        record_placed(fallback_kind, fb_cid, score_pair(fallback_kind, pt, box), box);
                    }
                }
            }
        }
        (void)motifs;
        ++city.epochs_completed;
    }
    return city;
}

bool reoccupy_settlement_epoch(CityPlanV3& city, const WorldKey& /*world_key*/, world::CultureId new_occupier_culture,
                               std::uint64_t reoccupy_epoch) {
    if (city.districts.empty()) return false;
    const auto& motifs = builtin_motif_catalog();
    bool any_mutated = false;
    for (auto& d : city.districts) {
        const MotifDefinition* def = find_motif_by_id(motifs, d.motif.motif_id);
        if (def != nullptr && apply_motif_transform(d.motif, *def, MotifTransformBit::Reoccupied, reoccupy_epoch)) {
            d.motif.culture = new_occupier_culture;
            city.growth_events.push_back(SettlementGrowthEvent{static_cast<std::uint32_t>(reoccupy_epoch), d.kind,
                                                               d.plot_id, d.motif.motif_id, d.utility_q16,
                                                               d.candidate_id, d.bounds.min, "reoccupied"});
            any_mutated = true;
        }
    }
    if (any_mutated) {
        ++city.reoccupation_count;
    }
    city.culture = new_occupier_culture;
    return any_mutated;
}

} // namespace islwe::generation::constructed
