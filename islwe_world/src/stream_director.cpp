#include "islwe/world/stream_director.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::world::streaming {

StreamDirector::StreamDirector(std::size_t max_meshes, std::size_t max_plans)
    : max_meshes_(max_meshes), max_plans_(max_plans) {}

void StreamDirector::request(const StreamItemKey& key, bool pin) {
    auto& slot = slots_[key];
    slot.last_touch_frame = frame_;
    if (pin) slot.pinned = true;
    if (slot.state == StreamState::Unrequested || slot.state == StreamState::Unloaded) {
        slot.state = StreamState::Queued;
    }
}

void StreamDirector::set_pinned(const StreamItemKey& key, bool pin) {
    auto it = slots_.find(key);
    if (it != slots_.end()) {
        it->second.pinned = pin;
    }
}

std::vector<StreamItemKey> StreamDirector::pop_queued(std::size_t max_batch) {
    std::vector<StreamItemKey> out;
    out.reserve(max_batch);
    for (auto& [k, slot] : slots_) {
        if (out.size() >= max_batch) break;
        if (slot.state == StreamState::Queued) {
            slot.state = StreamState::Loading;
            out.push_back(k);
        }
    }
    return out;
}

void StreamDirector::mark_ready_to_commit(const StreamItemKey& key, std::size_t bytes_used) {
    auto it = slots_.find(key);
    if (it != slots_.end() && it->second.state == StreamState::Loading) {
        it->second.state = StreamState::ReadyToCommit;
        it->second.bytes_used = bytes_used;
    }
}

std::size_t StreamDirector::commit_barrier() {
    std::size_t committed = 0;
    for (auto& [k, slot] : slots_) {
        if (slot.state == StreamState::ReadyToCommit) {
            slot.state = StreamState::Resident;
            slot.last_touch_frame = frame_;
            ++committed;
        }
    }
    return committed;
}

std::vector<StreamItemKey> StreamDirector::prefetch(const PrefetchQuery& query) {
    std::vector<StreamItemKey> newly_queued;
    // Unpin previous entries, then pin inner 3x3x3 LOD0 cube
    for (auto& [k, slot] : slots_) {
        slot.pinned = false;
    }

    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const ChunkCoord3D c{query.origin_chunk.x + dx, query.origin_chunk.y + dy, query.origin_chunk.z + dz};
                StreamItemKey pk{StreamableKind::ChunkPlan, StableId{}, c, 0};
                StreamItemKey mk{StreamableKind::ChunkMeshLod0, StableId{}, c, 0};
                const bool was_new =
                    (state_of(mk) == StreamState::Unrequested || state_of(mk) == StreamState::Unloaded);
                request(pk, true);
                request(mk, true);
                if (was_new) newly_queued.push_back(mk);
            }
        }
    }

    // Outer 5x5x5 horizon shell at LOD1 when megachamber sightlines enabled (§15.1)
    if (query.include_megachamber_lod1) {
        for (std::int64_t dz = -2; dz <= 2; ++dz) {
            for (std::int64_t dy = -2; dy <= 2; ++dy) {
                for (std::int64_t dx = -2; dx <= 2; ++dx) {
                    if (std::abs(dx) <= 1 && std::abs(dy) <= 1 && std::abs(dz) <= 1) continue;
                    const ChunkCoord3D c{query.origin_chunk.x + dx, query.origin_chunk.y + dy,
                                         query.origin_chunk.z + dz};
                    StreamItemKey lk{StreamableKind::ChunkMeshLod1, StableId{}, c, 1};
                    const bool was_new =
                        (state_of(lk) == StreamState::Unrequested || state_of(lk) == StreamState::Unloaded);
                    request(lk, false);
                    if (was_new) newly_queued.push_back(lk);
                }
            }
        }
    }

    // Project 3D velocity up to max_ahead_chunks (default 6)
    const float spd = std::sqrt(query.vel_x_mps * query.vel_x_mps + query.vel_y_mps * query.vel_y_mps +
                                query.vel_z_mps * query.vel_z_mps);
    if (spd > 0.25f) {
        const float nx = query.vel_x_mps / spd;
        const float ny = query.vel_y_mps / spd;
        const float nz = query.vel_z_mps / spd;
        const int steps = std::clamp(query.max_ahead_chunks, 1, 6);
        for (int s = 1; s <= steps; ++s) {
            const ChunkCoord3D c{
                query.origin_chunk.x + static_cast<std::int64_t>(std::llround(nx * static_cast<float>(s))),
                query.origin_chunk.y + static_cast<std::int64_t>(std::llround(ny * static_cast<float>(s))),
                query.origin_chunk.z + static_cast<std::int64_t>(std::llround(nz * static_cast<float>(s)))};
            StreamItemKey pk{StreamableKind::ChunkPlan, StableId{}, c, 0};
            request(pk, false);
        }
    }
    return newly_queued;
}

std::vector<StreamItemKey> StreamDirector::evict_to_budget() {
    std::vector<StreamItemKey> evicted;

    auto evict_kind = [&](auto predicate, std::size_t budget) {
        std::vector<std::pair<std::uint64_t, StreamItemKey>> candidates;
        std::size_t resident = 0;
        for (const auto& [k, slot] : slots_) {
            if (!predicate(k.kind)) continue;
            if (slot.state == StreamState::Resident) {
                ++resident;
                if (!slot.pinned) {
                    candidates.emplace_back(slot.last_touch_frame, k);
                }
            }
        }
        if (resident <= budget) return;
        std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first < b.first;
            return a.second < b.second;
        });
        std::size_t to_evict = resident - budget;
        for (const auto& [ts, k] : candidates) {
            if (to_evict == 0) break;
            auto it = slots_.find(k);
            if (it != slots_.end()) {
                it->second.state = StreamState::Unloaded;
                it->second.bytes_used = 0;
                evicted.push_back(k);
                ++total_evictions_;
                --to_evict;
            }
        }
    };

    evict_kind(
        [](StreamableKind k) { return k == StreamableKind::ChunkMeshLod0 || k == StreamableKind::ChunkMeshLod1; },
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
