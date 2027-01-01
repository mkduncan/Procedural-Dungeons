#include "islwe/world/stream_director.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <set>

namespace islwe::world::streaming {

StreamDirector::StreamDirector(std::size_t max_meshes, std::size_t max_plans)
    : max_meshes_(max_meshes), max_plans_(max_plans) {}

// What is unloaded and was not asked for in the last step counts as never asked for. Every step looks through all slots
// several times, so that the game got slower with each room that somebody had been near.
void StreamDirector::begin_frame(std::uint64_t frame_index) {
    std::erase_if(slots_, [this](const auto& slot) {
        return slot.second.state == StreamState::Unloaded && slot.second.last_touch_frame < frame_;
    });
    frame_ = frame_index;
    in_order_ = false;
}

void StreamDirector::request(const StreamItemKey& key, bool pin) {
    auto& slot = slots_[key];
    slot.last_touch_frame = frame_;
    if (pin) slot.pinned = true;
    if (slot.state == StreamState::Unrequested || slot.state == StreamState::Unloaded) {
        slot.state = StreamState::Queued;
        in_order_ = false;
    }
}

void StreamDirector::set_pinned(const StreamItemKey& key, bool pin) {
    auto it = slots_.find(key);
    if (it != slots_.end()) {
        it->second.pinned = pin;
    }
}

void StreamDirector::touch(const StreamItemKey& key) {
    if (auto it = slots_.find(key); it != slots_.end()) it->second.last_touch_frame = frame_;
}

void StreamDirector::invalidate(const StreamItemKey& key) {
    auto it = slots_.find(key);
    if (it != slots_.end()) {
        it->second.state = StreamState::Unloaded;
        it->second.bytes_used = 0;
        it->second.pinned = false;
    }
}

void StreamDirector::clear() {
    slots_.clear();
    ready_to_commit_keys_.clear();
    in_order_ = false;
}

void StreamDirector::mark_resident(const StreamItemKey& key, std::size_t bytes_used, bool pin) {
    auto& slot = slots_[key];
    if (slot.state != StreamState::Resident) slot.last_in_view_frame = frame_;
    slot.state = StreamState::Resident;
    slot.last_touch_frame = frame_;
    slot.bytes_used = bytes_used;
    if (pin) slot.pinned = true;
}

void StreamDirector::set_view(const StreamView& view) {
    view_ = view;
    in_order_ = false;
    for (auto& [k, slot] : slots_)
        if (slot.state == StreamState::Resident && in_view(k.chunk)) slot.last_in_view_frame = frame_;
}

namespace {

// From the eye to the middle of a chunk, in chunks
std::array<float, 3> way_to(const StreamView& view, ChunkCoord3D c) noexcept {
    return {static_cast<float>(c.x - view.chunk.x) + 0.5f - view.in_chunk[0],
            static_cast<float>(c.y - view.chunk.y) + 0.5f - view.in_chunk[1],
            static_cast<float>(c.z - view.chunk.z) + 0.5f - view.in_chunk[2]};
}

} // namespace

float StreamDirector::distance2(ChunkCoord3D c) const noexcept {
    const auto d = way_to(view_, c);
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

// A cone of 51 degrees to each side, wide enough for the widest field of view, and a chunk is a ball around its
// corners.
bool StreamDirector::in_view(ChunkCoord3D c) const noexcept {
    const auto& look = view_.look;
    if (look[0] == 0.0f && look[1] == 0.0f && look[2] == 0.0f) return true;
    const auto d = way_to(view_, c);
    const float along = d[0] * look[0] + d[1] * look[1] + d[2] * look[2];
    const float beside2 = std::max(0.0f, distance2(c) - along * along);
    return along > -0.87f && std::sqrt(beside2) <= 1.25f * along + 1.4f;
}

void StreamDirector::put_queued_in_order() {
    const auto turn_of = [this](const StreamItemKey& k) {
        const int first = k.kind == StreamableKind::ChunkPlan ? 0 : (k.kind == StreamableKind::ChunkMeshLod0 ? 1 : 2);
        return 2 * first + (in_view(k.chunk) ? 0 : 1);
    };
    turns_.clear();
    for (auto& item : slots_)
        if (item.second.state == StreamState::Queued)
            turns_.push_back({turn_of(item.first), distance2(item.first.chunk), &item});
    std::sort(turns_.begin(), turns_.end(), [](const Turn& a, const Turn& b) {
        if (a.turn != b.turn) return a.turn < b.turn;
        if (a.distance2 != b.distance2) return a.distance2 < b.distance2;
        return a.item->first < b.item->first;
    });
    next_turn_ = 0u;
    in_order_ = true;
}

// A step asks several times for some, and only the first time puts all in order.
std::vector<StreamItemKey> StreamDirector::pop_queued(std::size_t max_batch) {
    if (!in_order_) put_queued_in_order();
    std::vector<StreamItemKey> out;
    while (out.size() < max_batch && next_turn_ < turns_.size()) {
        auto& [key, slot] = *turns_[next_turn_++].item;
        if (slot.state != StreamState::Queued) continue;
        slot.state = StreamState::Loading;
        out.push_back(key);
    }
    return out;
}

std::optional<StreamItemKey> StreamDirector::out_of_view_for(StreamableKind kind) const {
    constexpr std::uint64_t kUnseenSteps = 100u;
    std::optional<StreamItemKey> found;
    std::uint64_t seen = 0u;
    for (const StreamableKind far : {StreamableKind::ChunkMeshLod2, StreamableKind::ChunkMeshLod1}) {
        if (found || (far == StreamableKind::ChunkMeshLod1 && kind != far)) break;
        for (const auto& [k, slot] : slots_) {
            if (k.kind != far || slot.state != StreamState::Resident || slot.pinned) continue;
            if (slot.last_in_view_frame + kUnseenSteps > frame_ || in_view(k.chunk)) continue;
            if (found && slot.last_in_view_frame >= seen) continue;
            found = k;
            seen = slot.last_in_view_frame;
        }
    }
    return found;
}

bool StreamDirector::requested_now(const StreamItemKey& key) const noexcept {
    const auto it = slots_.find(key);
    return it != slots_.end() && it->second.last_touch_frame == frame_;
}

void StreamDirector::mark_ready_to_commit(const StreamItemKey& key, std::size_t bytes_used) {
    auto it = slots_.find(key);
    if (it != slots_.end() && it->second.state == StreamState::Loading) {
        it->second.state = StreamState::ReadyToCommit;
        it->second.bytes_used = bytes_used;
        ready_to_commit_keys_.push_back(key);
    }
}

std::size_t StreamDirector::commit_barrier() {
    std::size_t committed = 0;
    for (const auto& k : ready_to_commit_keys_) {
        auto it = slots_.find(k);
        if (it != slots_.end() && it->second.state == StreamState::ReadyToCommit) {
            it->second.state = StreamState::Resident;
            it->second.last_in_view_frame = frame_;
            if (it->second.last_touch_frame == 0u) it->second.last_touch_frame = frame_;
            ++committed;
        }
    }
    ready_to_commit_keys_.clear();
    return committed;
}

std::vector<StreamItemKey> StreamDirector::prefetch(const PrefetchQuery& query) {
    return prefetch_portal_aware(query, {}, false);
}

std::vector<StreamItemKey>
StreamDirector::prefetch_portal_aware(const PrefetchQuery& query,
                                      const std::function<PortalConnectivityMask(ChunkCoord3D)>& portal_fn,
                                      bool include_lod2_shell) {
    std::vector<StreamItemKey> newly_queued;
    // Unpin previous entries, then pin inner 3x3x3 LOD0 cube
    for (auto& [k, slot] : slots_) {
        slot.pinned = false;
    }

    auto queue_if_new = [&](const StreamItemKey& k, bool pin) {
        const auto st = state_of(k);
        const bool was_new = (st == StreamState::Unrequested || st == StreamState::Unloaded);
        request(k, pin);
        if (was_new) newly_queued.push_back(k);
    };

    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const ChunkCoord3D c{query.origin_chunk.x + dx, query.origin_chunk.y + dy, query.origin_chunk.z + dz};
                request(StreamItemKey{StreamableKind::ChunkPlan, StableId{}, c, 0}, true);
                queue_if_new(StreamItemKey{StreamableKind::ChunkMeshLod0, StableId{}, c, 0}, true);
            }
        }
    }

    // Outer 5x5x5 horizon shell at LOD1 filtered by open-portal sightlines when portal_fn is provided (§7.4 #1)
    if (query.include_megachamber_lod1) {
        if (portal_fn) {
            std::set<ChunkCoord3D> visited;
            std::set<ChunkCoord3D> sightline_lod1;
            std::queue<std::pair<ChunkCoord3D, int>> bfs;
            visited.insert(query.origin_chunk);
            bfs.emplace(query.origin_chunk, 0);
            while (!bfs.empty()) {
                const auto [cur, depth] = bfs.front();
                bfs.pop();
                if (depth >= 6) continue;
                const PortalConnectivityMask pm = portal_fn(cur);
                const std::array<std::pair<ChunkCoord3D, bool>, 6> nbrs = {{
                    {{cur.x - 1, cur.y, cur.z}, pm.west},
                    {{cur.x + 1, cur.y, cur.z}, pm.east},
                    {{cur.x, cur.y - 1, cur.z}, pm.down},
                    {{cur.x, cur.y + 1, cur.z}, pm.up},
                    {{cur.x, cur.y, cur.z - 1}, pm.north},
                    {{cur.x, cur.y, cur.z + 1}, pm.south},
                }};
                for (const auto& [nc, open] : nbrs) {
                    if (!open) continue;
                    const std::int64_t adx = std::llabs(nc.x - query.origin_chunk.x);
                    const std::int64_t ady = std::llabs(nc.y - query.origin_chunk.y);
                    const std::int64_t adz = std::llabs(nc.z - query.origin_chunk.z);
                    const std::int64_t r = std::max({adx, ady, adz});
                    if (r > 2) continue;
                    if (!visited.insert(nc).second) continue;
                    if (r == 2) {
                        sightline_lod1.insert(nc);
                    }
                    bfs.emplace(nc, depth + 1);
                }
            }
            for (const auto& c : sightline_lod1) {
                queue_if_new(StreamItemKey{StreamableKind::ChunkMeshLod1, StableId{}, c, 1}, false);
            }
        } else {
            for (std::int64_t dz = -2; dz <= 2; ++dz) {
                for (std::int64_t dy = -2; dy <= 2; ++dy) {
                    for (std::int64_t dx = -2; dx <= 2; ++dx) {
                        if (std::abs(dx) <= 1 && std::abs(dy) <= 1 && std::abs(dz) <= 1) continue;
                        const ChunkCoord3D c{query.origin_chunk.x + dx, query.origin_chunk.y + dy,
                                             query.origin_chunk.z + dz};
                        queue_if_new(StreamItemKey{StreamableKind::ChunkMeshLod1, StableId{}, c, 1}, false);
                    }
                }
            }
        }
    }

    // Far 7x7x7 horizon shell at LOD2 (§7.4 #1)
    if (include_lod2_shell) {
        for (std::int64_t dz = -3; dz <= 3; ++dz) {
            for (std::int64_t dy = -3; dy <= 3; ++dy) {
                for (std::int64_t dx = -3; dx <= 3; ++dx) {
                    if (std::abs(dx) <= 2 && std::abs(dy) <= 2 && std::abs(dz) <= 2) continue;
                    const ChunkCoord3D c{query.origin_chunk.x + dx, query.origin_chunk.y + dy,
                                         query.origin_chunk.z + dz};
                    queue_if_new(StreamItemKey{StreamableKind::ChunkMeshLod2, StableId{}, c, 2}, false);
                }
            }
        }
    }

    // Portal-aware velocity prefetch up to max_ahead_chunks (default 6) (§7.4, AP2-C18)
    const float spd = std::sqrt(query.vel_x_mps * query.vel_x_mps + query.vel_y_mps * query.vel_y_mps +
                                query.vel_z_mps * query.vel_z_mps);
    if (spd > 0.25f) {
        const float nx = query.vel_x_mps / spd;
        const float ny = query.vel_y_mps / spd;
        const float nz = query.vel_z_mps / spd;
        const int steps = std::clamp(query.max_ahead_chunks, 1, 6);
        if (portal_fn) {
            // Walk connected open portals greedily aligned with velocity direction
            ChunkCoord3D cur = query.origin_chunk;
            for (int s = 1; s <= steps; ++s) {
                const PortalConnectivityMask pm = portal_fn(cur);
                struct Cand {
                    ChunkCoord3D next;
                    float dot;
                    bool open;
                };
                const Cand cands[6] = {
                    {{cur.x - 1, cur.y, cur.z}, -nx, pm.west},  {{cur.x + 1, cur.y, cur.z}, nx, pm.east},
                    {{cur.x, cur.y - 1, cur.z}, -ny, pm.down},  {{cur.x, cur.y + 1, cur.z}, ny, pm.up},
                    {{cur.x, cur.y, cur.z - 1}, -nz, pm.north}, {{cur.x, cur.y, cur.z + 1}, nz, pm.south},
                };
                int best_i = -1;
                float best_dot = 0.20f;
                for (int ci = 0; ci < 6; ++ci) {
                    if (cands[ci].open && cands[ci].dot > best_dot) {
                        best_dot = cands[ci].dot;
                        best_i = ci;
                    }
                }
                if (best_i < 0) break;
                cur = cands[best_i].next;
                request(StreamItemKey{StreamableKind::ChunkPlan, StableId{}, cur, 0}, false);
                const StreamableKind mk = (s <= 2) ? StreamableKind::ChunkMeshLod0 : StreamableKind::ChunkMeshLod1;
                const std::uint8_t ml = (s <= 2) ? 0u : 1u;
                queue_if_new(StreamItemKey{mk, StableId{}, cur, ml}, false);
            }
        } else {
            for (int s = 1; s <= steps; ++s) {
                const ChunkCoord3D c{
                    query.origin_chunk.x + static_cast<std::int64_t>(std::llround(nx * static_cast<float>(s))),
                    query.origin_chunk.y + static_cast<std::int64_t>(std::llround(ny * static_cast<float>(s))),
                    query.origin_chunk.z + static_cast<std::int64_t>(std::llround(nz * static_cast<float>(s)))};
                request(StreamItemKey{StreamableKind::ChunkPlan, StableId{}, c, 0}, false);
                if (s >= 2) {
                    queue_if_new(StreamItemKey{StreamableKind::ChunkMeshLod1, StableId{}, c, 1}, false);
                }
            }
        }
    }
    // Evict stale unstarted Queued slots from earlier frames so moving across chunks doesn't starve current LOD1/LOD2
    for (auto& [k, slot] : slots_) {
        (void)k;
        if (slot.state == StreamState::Queued && slot.last_touch_frame < frame_) {
            slot.state = StreamState::Unloaded;
            slot.pinned = false;
        }
    }

    return newly_queued;
}

std::vector<StreamItemKey> StreamDirector::evict_to_budget() {
    std::vector<StreamItemKey> evicted;

    auto mesh_evict_rank = [](StreamableKind k) noexcept -> int {
        if (k == StreamableKind::ChunkMeshLod2) return 0;
        if (k == StreamableKind::ChunkMeshLod1) return 1;
        return 2;
    };

    auto evict_kind = [&](auto predicate, std::size_t budget) {
        struct Cand {
            int rank;
            std::uint64_t touch;
            std::uint64_t in_view;
            float distance2;
            StreamItemKey key;
        };
        std::vector<Cand> candidates;
        std::size_t resident = 0;
        for (const auto& [k, slot] : slots_) {
            if (!predicate(k.kind)) continue;
            if (slot.state == StreamState::Resident) {
                ++resident;
                if (!slot.pinned) {
                    candidates.push_back(Cand{mesh_evict_rank(k.kind), slot.last_touch_frame, slot.last_in_view_frame,
                                              distance2(k.chunk), k});
                }
            }
        }
        if (resident <= budget) return;
        std::sort(candidates.begin(), candidates.end(), [](const Cand& a, const Cand& b) {
            if (a.rank != b.rank) return a.rank < b.rank;
            if (a.touch != b.touch) return a.touch < b.touch;
            if (a.in_view != b.in_view) return a.in_view < b.in_view;
            if (a.distance2 != b.distance2) return a.distance2 > b.distance2;
            return a.key < b.key;
        });
        std::size_t to_evict = resident - budget;
        for (const auto& cand : candidates) {
            if (to_evict == 0) break;
            auto it = slots_.find(cand.key);
            if (it != slots_.end()) {
                it->second.state = StreamState::Unloaded;
                it->second.bytes_used = 0;
                evicted.push_back(cand.key);
                ++total_evictions_;
                --to_evict;
            }
        }
    };

    evict_kind(
        [](StreamableKind k) {
            return k == StreamableKind::ChunkMeshLod0 || k == StreamableKind::ChunkMeshLod1 ||
                   k == StreamableKind::ChunkMeshLod2;
        },
        max_meshes_);

    evict_kind([](StreamableKind k) { return k == StreamableKind::ChunkPlan; }, max_plans_);

    return evicted;
}

StreamState StreamDirector::state_of(const StreamItemKey& key) const noexcept {
    auto it = slots_.find(key);
    return (it == slots_.end()) ? StreamState::Unrequested : it->second.state;
}

std::size_t StreamDirector::resident_count(StreamableKind kind) const noexcept {
    std::size_t count = 0;
    for (const auto& [k, slot] : slots_) {
        if (k.kind == kind && slot.state == StreamState::Resident) ++count;
    }
    return count;
}

} // namespace islwe::world::streaming
