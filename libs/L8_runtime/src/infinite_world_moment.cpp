#include "infinite_world_internal.hpp"
#include "play_moment.hpp"

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>

namespace islwe::runtime {

using namespace detail;

void InfiniteWorldStreamer::keep_moment(PlayMoment& m) {
    // A tile whose ground has changed since it was begun is begun again, so that it is the same after loading.
    for (std::size_t i = 0; i < 2u; ++i) {
        WalkLane& lane = walk_lanes_[i];
        if (!lane.task || lane.task->changed_mm.empty()) continue;
        const std::shared_ptr<WalkTask> task = lane.task;
        drop_walk_task(lane);
        const ChunkCoord3D c = task->ground.chunk;
        if (const auto it = walk_residents_.find(c); it != walk_residents_.end() && i == 1u) {
            auto& changed = it->second.changed_mm;
            changed.insert(changed.end(), task->how.changed_mm.begin(), task->how.changed_mm.end());
        }
        begin_walk_task(lane, c, i == 0u ? kNewTileSteps : kChangedTileSteps);
    }

    m.world_key = world_key_;
    m.step = senses_step_;
    m.recent_sounds = recent_sounds_;
    m.recent_web_steps = recent_web_steps_;
    m.body = auth_char_body_;
    m.body_feet_mm = last_synced_auth_feet_mm_;
    m.body_taken = auth_body_synced_;
    m.ground_wanted = walk_wanted_;
    for (std::size_t i = 0; i < 2u; ++i) {
        const auto& task = walk_lanes_[i].task;
        if (!task) continue;
        m.drawing.push_back({task->ground.chunk, static_cast<std::uint8_t>(i),
                             static_cast<std::uint32_t>(task->due_step - std::min(task->due_step, senses_step_)),
                             task->ground.water_rise_m, task->how.changed_mm});
    }
    for (const auto& [c, r] : walk_residents_)
        m.ground.push_back({walk_mesh_.shared_tile(c), r.water_rise_m, r.changed_mm, r.water_changed});

    std::lock_guard<std::mutex> lk(cache_mtx_);
    m.thrown = projectiles_;
    m.next_thing_id = next_phys_prop_id_;
    m.gates_moving = gates_moving_;
    m.levels = saved_levels_locked();
    m.gate_locks = dungeon_unlocked_gate_mask_;
    m.excavations = chunk_excavations_;
    m.water_m = sluice_water_deltas_;
    m.water_goal_m = sluice_target_deltas_;
    m.water_drawn_m = sluice_built_deltas_;
    m.dripstones_joined = synced_speleothem_chunks_;
    m.sound_rooms = sound_rooms_;
    for (auto& [c, room] : m.sound_rooms) {
        const auto epoch = chunk_edit_epoch_.find(c);
        room.edit_epoch = room.edit_epoch == (epoch != chunk_edit_epoch_.end() ? epoch->second : 0u) ? 0u : 1u;
    }
    if (attached_world_ != nullptr) {
        m.passages = attached_world_->Gamma;
        m.fields = attached_world_->Phi;
        m.acoustics = attached_world_->Psi;
    }
}

void InfiniteWorldStreamer::resume_moment(const PlayMoment& m) {
    forget_walk_tiles();
    senses_step_ = m.step;
    recent_sounds_ = m.recent_sounds;
    recent_web_steps_ = m.recent_web_steps;
    if (m.body_taken) {
        auth_char_body_ = m.body;
        last_synced_auth_feet_mm_ = m.body_feet_mm;
        auth_body_synced_ = true;
    }
    route_graph_ = {};
    gates_in_gamma_.clear();
    gates_seen_version_ = 0;
    if (attached_world_ != nullptr && !m.passages.nodes.empty()) {
        attached_world_->Gamma = m.passages;
        attached_world_->Phi = m.fields;
        attached_world_->Psi = m.acoustics;
        attached_world_->N.cached_portal_edges = m.passages.edges.size();
        ++attached_world_->N.version;
    }
    // Whoever was at work is so from the first step on.
    for (const auto& [c, levels] : m.levels)
        if (std::ranges::contains(levels, static_cast<std::uint8_t>(world::RealizationTier::R4)))
            (void)ensure_plan(c.x, c.y, c.z);
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        levels_to_come_ = m.levels;
        reconcile_spawn_window_locked();
        for (auto& e : population().inhabitants)
            e.level = world::RealizationTier::R0;
        for (auto& t : population().things)
            t.level = world::RealizationTier::R0;
        take_saved_levels_locked();
        projectiles_ = m.thrown;
        next_phys_prop_id_ = std::max(next_phys_prop_id_, m.next_thing_id);
        for (const auto& [c, way_us] : m.gates_moving)
            if (gate_open_states_.contains(c)) gates_moving_[c] = std::clamp<std::int64_t>(way_us, 0, kGateWayUs);
        dungeon_unlocked_gate_mask_ = m.gate_locks;
        chunk_excavations_ = m.excavations;
        sluice_water_deltas_ = m.water_m;
        sluice_target_deltas_ = m.water_goal_m;
        sluice_built_deltas_ = m.water_drawn_m;
        synced_speleothem_chunks_ = m.dripstones_joined;
        sound_rooms_ = m.sound_rooms;
        for (auto& [c, room] : sound_rooms_) {
            const auto epoch = chunk_edit_epoch_.find(c);
            room.edit_epoch = (epoch != chunk_edit_epoch_.end() ? epoch->second : 0u) - room.edit_epoch;
        }
        has_cached_sound_net_ = false;
        if (walk_tiles_on_) walk_edits_seen_ = sparse_edits_;
    }
    if (!walk_tiles_on_) return;
    for (const PlayMoment::Ground& g : m.ground) {
        const ChunkCoord3D c = g.tile->chunk;
        walk_mesh_.set_tile(g.tile);
        for (const AabbMm& brick : g.changed_mm)
            walk_mesh_.close(c, brick);
        walk_residents_[c] = WalkResident{nullptr, g.water_rise_m, g.changed_mm, g.water_changed};
    }
    walk_wanted_.insert(m.ground_wanted.begin(), m.ground_wanted.end());
    for (const PlayMoment::Drawing& d : m.drawing) {
        const auto it = walk_residents_.find(d.chunk);
        if ((it != walk_residents_.end()) != (d.lane == 1u)) continue;
        if (it != walk_residents_.end()) {
            it->second.changed_mm = d.changed_mm;
            for (const AabbMm& brick : d.changed_mm)
                walk_mesh_.close(d.chunk, brick);
        }
        begin_walk_task(walk_lanes_[d.lane], d.chunk, d.due_in, &d.water_rise_m);
    }
}

} // namespace islwe::runtime
