#include "play_core.hpp"

#include "game_saves.hpp"
#include "play_moment.hpp"

#include "islwe/platform/platform.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>

namespace islwe::game {

void ChunkWorldSyncQueue::enqueue_crossing(ChunkCoord3D prev_c, ChunkCoord3D cur_c, std::uint64_t current_tick,
                                           const world::RealizationChannel* rooms) {
    auto cheb = [](ChunkCoord3D a, ChunkCoord3D b) noexcept -> std::int64_t {
        return std::max({std::llabs(a.x - b.x), std::llabs(a.y - b.y), std::llabs(a.z - b.z)});
    };
    auto upsert_tier = [&](ChunkCoord3D c, world::RealizationTier tier) {
        for (auto& t : tier_tasks_) {
            if (t.chunk == c) {
                t.tier = tier;
                return;
            }
        }
        tier_tasks_.push_back(ChunkTierTask{c, tier});
    };

    if (prev_c.x != 999999 && prev_c != cur_c) {
        for (std::int64_t dz = -2; dz <= 2; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -2; dx <= 2; ++dx) {
                    const ChunkCoord3D old_c{prev_c.x + dx, prev_c.y + dy, prev_c.z + dz};
                    if (cheb(old_c, cur_c) > 2) {
                        upsert_tier(old_c, world::RealizationTier::R0);
                    }
                }
            }
        }
    }
    // Rooms two floors above or below lie in neither of the two boxes. They come down from R4, whose gas is simulated
    // cell by cell, and go to sleep when they are farther away, also those that an older save left awake.
    const auto at_most = [&](ChunkCoord3D c, world::RealizationTier tier) {
        if (cheb(c, cur_c) > 2) return world::RealizationTier::R0;
        return std::llabs(c.y - cur_c.y) > 1 ? std::min(tier, world::RealizationTier::R3) : tier;
    };
    for (auto& t : tier_tasks_)
        t.tier = at_most(t.chunk, t.tier);
    if (rooms != nullptr) {
        for (const auto& [c, room] : rooms->regions)
            if (const auto tier = at_most(c, room.tier); tier != room.tier) upsert_tier(c, tier);
    }
    for (std::int64_t dz = -2; dz <= 2; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -2; dx <= 2; ++dx) {
                const ChunkCoord3D c{cur_c.x + dx, cur_c.y + dy, cur_c.z + dz};
                const auto tier = (cheb(c, cur_c) <= 1) ? world::RealizationTier::R4 : world::RealizationTier::R3;
                upsert_tier(c, tier);
            }
        }
    }

    // Remove cur_c (synced synchronously on entry) while preserving due_tick of already-queued chunks.
    sync_tasks_.erase(std::remove_if(sync_tasks_.begin(), sync_tasks_.end(),
                                     [&](const ChunkSyncTask& t) { return t.chunk == cur_c; }),
                      sync_tasks_.end());

    std::uint64_t next_due = current_tick + kDefaultSyncLeadTicks;
    for (const auto& t : sync_tasks_) {
        if (t.due_tick + kDefaultSyncSpacingTicks > next_due) next_due = t.due_tick + kDefaultSyncSpacingTicks;
    }

    std::vector<ChunkCoord3D> newly_queued;
    newly_queued.reserve(26u);
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const ChunkCoord3D c{cur_c.x + dx, cur_c.y + dy, cur_c.z + dz};
                if (c == cur_c) continue;
                bool exists = false;
                for (const auto& t : sync_tasks_) {
                    if (t.chunk == c) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) newly_queued.push_back(c);
            }
        }
    }

    auto order_by_dist = [&](ChunkCoord3D a, ChunkCoord3D b) noexcept -> bool {
        const std::int64_t da = cheb(a, cur_c);
        const std::int64_t db = cheb(b, cur_c);
        if (da != db) return da < db;
        return a < b;
    };
    std::sort(tier_tasks_.begin(), tier_tasks_.end(),
              [&](const ChunkTierTask& a, const ChunkTierTask& b) { return order_by_dist(a.chunk, b.chunk); });
    std::sort(newly_queued.begin(), newly_queued.end(), order_by_dist);
    for (const auto& c : newly_queued) {
        sync_tasks_.push_back(ChunkSyncTask{c, next_due});
        next_due += kDefaultSyncSpacingTicks;
    }
    std::sort(sync_tasks_.begin(), sync_tasks_.end(), [](const ChunkSyncTask& a, const ChunkSyncTask& b) noexcept {
        if (a.due_tick != b.due_tick) return a.due_tick < b.due_tick;
        return a.chunk < b.chunk;
    });
    rebuild_sync_chunks();
}

std::vector<ChunkCoord3D> ChunkWorldSyncQueue::pop_due_sync_chunks(std::uint64_t current_tick, std::size_t max_count) {
    std::vector<ChunkCoord3D> out;
    if (sync_tasks_.empty()) return out;
    const std::size_t limit = (max_count == 0u) ? sync_tasks_.size() : max_count;
    std::size_t popped = 0u;
    while (popped < sync_tasks_.size() && out.size() < limit && sync_tasks_[popped].due_tick <= current_tick) {
        out.push_back(sync_tasks_[popped].chunk);
        ++popped;
    }
    if (popped > 0u) {
        sync_tasks_.erase(sync_tasks_.begin(), sync_tasks_.begin() + static_cast<std::ptrdiff_t>(popped));
        rebuild_sync_chunks();
    }
    return out;
}

std::vector<ChunkCoord3D> ChunkWorldSyncQueue::pop_all_sync_chunks() {
    std::vector<ChunkCoord3D> out;
    out.reserve(sync_tasks_.size());
    for (const auto& t : sync_tasks_) {
        out.push_back(t.chunk);
    }
    sync_tasks_.clear();
    sync_chunks_.clear();
    return out;
}

std::vector<ChunkTierTask> ChunkWorldSyncQueue::pop_tier_batch(std::size_t max_count) {
    std::vector<ChunkTierTask> out;
    if (tier_tasks_.empty()) return out;
    const std::size_t n = (max_count == 0u) ? tier_tasks_.size() : std::min(max_count, tier_tasks_.size());
    out.assign(tier_tasks_.begin(), tier_tasks_.begin() + static_cast<std::ptrdiff_t>(n));
    tier_tasks_.erase(tier_tasks_.begin(), tier_tasks_.begin() + static_cast<std::ptrdiff_t>(n));
    return out;
}

persistence::PlayerStateSnapshot
build_player_state_snapshot(const world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayCore& st) {
    persistence::PlayerStateSnapshot ps{};
    const auto& ab = streamer.authoritative_character_body();
    const ChunkCoord3D oc = streamer.origin_chunk();
    ps.auth_body_pos = ab.pos;
    ps.auth_body_vel_mm_s = ab.vel_mm_s;
    ps.auth_eye_offset_mm = ab.eye_offset_mm;
    ps.auth_grounded = ab.grounded;
    // Keep legacy eye position field aligned with authoritative integer body pos + eye_offset_mm (1.4)
    ps.pos = QuantizedWorldPoint{ab.pos.x_mm, ab.pos.y_mm + ab.eye_offset_mm, ab.pos.z_mm};
    if (ab.pos.x_mm == 0 && ab.pos.y_mm == 0 && ab.pos.z_mm == 0 && (st.lx != 0.0f || st.ly != 0.0f || st.lz != 0.0f)) {
        ps.pos = QuantizedWorldPoint{oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0)),
                                     oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0)),
                                     oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0))};
        ps.auth_body_pos = QuantizedWorldPoint{ps.pos.x_mm, ps.pos.y_mm - ab.eye_offset_mm, ps.pos.z_mm};
    }
    ps.macro_shift = streamer.macro_shift();
    ps.yaw_mdeg = static_cast<std::int32_t>(std::llround(static_cast<double>(st.yaw) * (180000.0 / 3.141592653589793)));
    ps.pitch_mdeg =
        static_cast<std::int32_t>(std::llround(static_cast<double>(st.pitch) * (180000.0 / 3.141592653589793)));
    ps.posture = static_cast<std::uint8_t>(ab.mode);
    ps.health_hp = static_cast<std::int32_t>(std::llround(st.fps_ctrl.health_hp));
    ps.stamina_ticks = ab.stamina_ticks;
    ps.pulmonary_o2_ticks = ab.pulmonary_o2_ticks;
    ps.body_temp_mK = st.fps_ctrl.body_temp_mK;
    ps.wetness_u16 = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.wetness * 655.35f), 0LL, 65535LL));
    ps.lamp_oil_mL = static_cast<std::int32_t>(std::clamp(std::llround(st.fps_ctrl.lamp_oil * 10.0f), 0LL, 1000LL));
    ps.lantern_lit = st.fps_ctrl.lantern_lit;
    ps.safety_lamp_intact = st.fps_ctrl.safety_lamp_intact;
    ps.free_fly = st.fps_ctrl.free_fly;
    ps.flares = static_cast<std::int32_t>(st.fps_ctrl.flare_count);
    ps.pitons = static_cast<std::int32_t>(st.fps_ctrl.piton_count);
    ps.chalk_charges = static_cast<std::int32_t>(st.fps_ctrl.chalk_charges);
    ps.shoring_timbers = static_cast<std::int32_t>(st.fps_ctrl.shoring_timbers);
    ps.ore_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_ore);
    ps.flora_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_flora);
    ps.artifacts_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_artifacts);
    ps.maps_collected = static_cast<std::int32_t>(st.fps_ctrl.collected_maps);
    ps.defeated_predators = st.fps_ctrl.defeated_predators;
    ps.death_count = st.fps_ctrl.death_count;
    ps.has_breadcrumb = streamer.get_breadcrumb(ps.breadcrumb_chunk, ps.breadcrumb_mm);
    for (const auto& ent : w.E.entities) {
        if (ent.kind == world::EntityKind::Player) {
            ps.inventory_units = ent.inventory_units;
            break;
        }
    }
    ps.visited_chunks = streamer.snapshot_visited_chunks();

    // All that was dug joins the ground now, as it does after loading.
    streamer.sync_world_edits_from_dcal(w, false, 0u, false, true);
    auto m = std::make_shared<runtime::PlayMoment>();
    streamer.keep_moment(*m);
    m->player = st.fps_ctrl;
    m->lx = st.lx;
    m->ly = st.ly;
    m->lz = st.lz;
    m->yaw = st.yaw;
    m->pitch = st.pitch;
    m->origin = oc;
    m->held = {st.crouch_latched, st.crawl_latched, st.sprint_latched, st.climb_latched};
    const auto due_in = [&](std::uint64_t due) {
        return static_cast<std::uint32_t>(due - std::min(due, st.next_step));
    };
    for (const ChunkSyncTask& t : st.chunk_sync_queue.pending_sync_tasks())
        m->joining.push_back({t.chunk, due_in(t.due_tick)});
    for (const ChunkTierTask& t : st.chunk_sync_queue.pending_tiers())
        m->tiers.emplace_back(t.chunk, static_cast<std::uint8_t>(t.tier));
    m->joined_around = st.prev_acoustics_chunk;
    ps.write_moment = [m] { return runtime::serialize_moment(*m); };
    return ps;
}

MomentToSave moment_to_save(const world::World& w, runtime::InfiniteWorldStreamer& streamer, const PlayCore& st) {
    persistence::PlayerStateSnapshot player = build_player_state_snapshot(w, streamer, st);
    return {std::move(player), clone_world_for_async_save(w)};
}

bool restore_player_state_snapshot(const persistence::PlayerStateSnapshot& ps, const world::World& w,
                                   runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                                   bool immediate_neighbors_only) {
    streamer.set_macro_shift_for_load(ps.macro_shift);
    // The room of the feet. While the game runs, the player is in the room of the eyes, which can be the one above.
    ChunkCoord3D room{floor_div(ps.auth_body_pos.x_mm, kChunkExtentMm),
                      floor_div(ps.auth_body_pos.y_mm, kChunkExtentMm),
                      floor_div(ps.auth_body_pos.z_mm, kChunkExtentMm)};
    std::optional<runtime::PlayMoment> moment;
    if (!ps.moment.empty()) {
        auto read = runtime::deserialize_moment(w.Omega.world_key, ps.moment);
        const auto beside = [](std::int64_t a, std::int64_t b) { return std::llabs(a - b) <= 1; };
        if (read && beside(read->origin.x, room.x) && beside(read->origin.y, room.y) &&
            beside(read->origin.z, room.z)) {
            room = read->origin;
            moment = std::move(*read);
        }
    }
    streamer.teleport_to_chunk(room.x, room.y, room.z, st.lx, st.ly, st.lz, true, immediate_neighbors_only);
    streamer.restore_authoritative_character_body(ps.auth_body_pos, ps.auth_body_vel_mm_s, ps.posture, ps.stamina_ticks,
                                                  ps.pulmonary_o2_ticks, ps.auth_eye_offset_mm, ps.auth_grounded);
    st.lx = static_cast<float>(ps.auth_body_pos.x_mm - room.x * kChunkExtentMm) * 0.001f;
    st.ly = static_cast<float>((ps.auth_body_pos.y_mm + ps.auth_eye_offset_mm) - room.y * kChunkExtentMm) * 0.001f;
    st.lz = static_cast<float>(ps.auth_body_pos.z_mm - room.z * kChunkExtentMm) * 0.001f;
    st.prev_lx = st.lx;
    st.prev_ly = st.ly;
    st.prev_lz = st.lz;
    st.yaw = static_cast<float>(static_cast<double>(ps.yaw_mdeg) * (3.141592653589793 / 180000.0));
    st.pitch = std::clamp(static_cast<float>(static_cast<double>(ps.pitch_mdeg) * (3.141592653589793 / 180000.0)),
                          -1.42f, 1.42f);
    st.fps_ctrl.health_hp = std::clamp<float>(static_cast<float>(ps.health_hp), 1.0f, st.fps_ctrl.max_health_hp);
    st.fps_ctrl.stamina = std::clamp<float>(static_cast<float>(ps.stamina_ticks) / 12000.0f, 0.0f, 100.0f);
    st.fps_ctrl.breath_o2_s = std::clamp<float>(static_cast<float>(ps.pulmonary_o2_ticks) / 120000.0f, 0.0f, 45.0f);
    st.fps_ctrl.body_temp_mK = std::clamp<std::int32_t>(ps.body_temp_mK, 304'650, 310'550);
    st.fps_ctrl.body_temp_rem_uK = 0;
    st.fps_ctrl.body_temp_c = static_cast<float>(st.fps_ctrl.body_temp_mK - 273'150) * 0.001f;
    st.fps_ctrl.wetness = std::clamp<float>(static_cast<float>(ps.wetness_u16) / 655.35f, 0.0f, 100.0f);
    st.fps_ctrl.lamp_oil = std::clamp<float>(static_cast<float>(ps.lamp_oil_mL) * 0.1f, 0.0f, 100.0f);
    st.fps_ctrl.hit_marks = {};
    st.fps_ctrl.lantern_lit = ps.lantern_lit;
    st.fps_ctrl.safety_lamp_intact = ps.safety_lamp_intact;
    st.fps_ctrl.free_fly = ps.free_fly;
    st.fps_ctrl.flare_count = static_cast<std::uint32_t>(std::max(0, ps.flares));
    st.fps_ctrl.piton_count = static_cast<std::uint32_t>(std::max(0, ps.pitons));
    st.fps_ctrl.chalk_charges = static_cast<std::uint32_t>(std::max(0, ps.chalk_charges));
    st.fps_ctrl.shoring_timbers = static_cast<std::uint32_t>(std::max(0, ps.shoring_timbers));
    st.fps_ctrl.collected_ore = static_cast<std::uint32_t>(std::max(0, ps.ore_collected));
    st.fps_ctrl.collected_flora = static_cast<std::uint32_t>(std::max(0, ps.flora_collected));
    st.fps_ctrl.collected_artifacts = static_cast<std::uint32_t>(std::max(0, ps.artifacts_collected));
    st.fps_ctrl.collected_maps = static_cast<std::uint32_t>(std::max(0, ps.maps_collected));
    st.fps_ctrl.defeated_predators = ps.defeated_predators;
    st.fps_ctrl.death_count = ps.death_count;
    st.fps_ctrl.crouching = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Crouch));
    st.fps_ctrl.crawling = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Crawl));
    st.fps_ctrl.climbing = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Climb));
    st.fps_ctrl.swimming = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::Swim));
    st.fps_ctrl.diving = (ps.posture == static_cast<std::uint8_t>(physics::LocomotionMode::SubmergedDive));
    st.fps_ctrl.grounded = ps.auth_grounded;
    st.fps_ctrl.is_dead = false;
    st.fps_ctrl.vx = static_cast<float>(ps.auth_body_vel_mm_s.x) * 0.001f;
    st.fps_ctrl.vy = static_cast<float>(ps.auth_body_vel_mm_s.y) * 0.001f;
    st.fps_ctrl.vz = static_cast<float>(ps.auth_body_vel_mm_s.z) * 0.001f;
    streamer.restore_breadcrumb(ps.has_breadcrumb, ps.breadcrumb_chunk, ps.breadcrumb_mm);
    streamer.sync_world_edits_from_dcal(w, true);
    streamer.restore_visited_chunks(ps.visited_chunks);

    st.prev_acoustics_chunk = ChunkCoord3D{999999, 999999, 999999};
    st.chunk_sync_queue.clear();
    if (!moment) return false;
    const runtime::PlayMoment* const m = &*moment;
    streamer.resume_moment(*m);
    st.fps_ctrl = m->player;
    st.lx = st.prev_lx = m->lx;
    st.ly = st.prev_ly = m->ly;
    st.lz = st.prev_lz = m->lz;
    st.yaw = m->yaw;
    st.pitch = m->pitch;
    st.crouch_latched = m->held[0];
    st.crawl_latched = m->held[1];
    st.sprint_latched = m->held[2];
    st.climb_latched = m->held[3];
    std::vector<ChunkTierTask> tiers;
    tiers.reserve(m->tiers.size());
    for (const auto& [c, tier] : m->tiers)
        tiers.push_back({c, static_cast<world::RealizationTier>(tier)});
    std::vector<ChunkSyncTask> rooms;
    rooms.reserve(m->joining.size());
    for (const auto& j : m->joining)
        rooms.push_back({j.chunk, st.next_step + j.due_in});
    st.chunk_sync_queue.restore(std::move(tiers), std::move(rooms));
    st.prev_acoustics_chunk = m->joined_around;
    return true;
}

void step_play_fixed_movement(const MovementWish& mv, const world::World& w, runtime::InfiniteWorldStreamer& streamer,
                              PlayCore& st, float fixed_dt_s) {
    ScopedDeterministicFp fp_guard;
    Vec3Mm surge_drag_mN{};
    if (auto it = w.Hcal.surge_grids.find(streamer.origin_chunk()); it != w.Hcal.surge_grids.end()) {
        const int gx = std::clamp(static_cast<int>(st.lx / 1.024f), 0, 31);
        const int gz = std::clamp(static_cast<int>(st.lz / 1.024f), 0, 31);
        const Vec3Mm pvel{static_cast<std::int64_t>(std::llround(st.fps_ctrl.vx * 1000.0)),
                          static_cast<std::int64_t>(std::llround(st.fps_ctrl.vy * 1000.0)),
                          static_cast<std::int64_t>(std::llround(st.fps_ctrl.vz * 1000.0))};
        surge_drag_mN = simulation::compute_surge_drag_force_mN(it->second, gx, gz, pvel, 4500);
    }

    streamer.step_fps_controller(st.lx, st.ly, st.lz, st.fps_ctrl, mv.wish_x, mv.wish_z, mv.fly_y, mv.sprint, mv.jump,
                                 mv.crouch, mv.crawl, fixed_dt_s, st.pitch, st.yaw, surge_drag_mN);
}

void ensure_current_chunk_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, ChunkCoord3D cur_c) {
    const auto plan = streamer.ensure_plan(cur_c.x, cur_c.y, cur_c.z);
    if (!plan) return;
    const bool need_gas = (w.Hcal.gas_grids.find(cur_c) == w.Hcal.gas_grids.end());
    const bool need_surge = (plan->has_water && w.Hcal.surge_grids.find(cur_c) == w.Hcal.surge_grids.end());
    if (need_gas || need_surge) {
        std::uint32_t parent_ch = 0u;
        for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
            if (w.Hcal.chambers[ci].chunk == cur_c) {
                parent_ch = ci;
                break;
            }
        }
        simulation::RecordedCommand gcmd{};
        gcmd.command_type = "enable_grids";
        gcmd.chunk = cur_c;
        gcmd.arg0 = static_cast<std::int64_t>(parent_ch);
        gcmd.arg1 = static_cast<std::int64_t>(std::llround(plan->wind_vx * 1000.0));
        gcmd.arg2 = static_cast<std::int64_t>(std::llround(plan->wind_vz * 1000.0));
        gcmd.arg3 = plan->has_water ? 1LL : 0LL;
        streamer.dispatch_world_command(w, std::move(gcmd));
    }
}

void drain_play_chunk_sync_queue(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                                 bool drain_all, std::uint64_t sim_step_index, StepWorldTiming* timing_out) {
    if (st.chunk_sync_queue.empty()) return;
    auto add_elapsed = [](std::uint64_t& dst, std::uint64_t t0) noexcept {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        dst += (t1 >= t0) ? (t1 - t0) : 0u;
    };
    const std::uint64_t tr_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    const auto tiers = st.chunk_sync_queue.pop_tier_batch(drain_all ? 0u : 6u);
    for (const auto& t : tiers) {
        const auto it = w.Rcal.regions.find(t.chunk);
        if (it != w.Rcal.regions.end() && it->second.tier == t.tier) continue;
        simulation::RecordedCommand tcmd{};
        tcmd.command_type = "set_tier";
        tcmd.chunk = t.chunk;
        tcmd.arg0 = static_cast<std::int64_t>(t.tier);
        streamer.dispatch_world_command(w, std::move(tcmd));
    }
    if (timing_out) add_elapsed(timing_out->drain_tiers_us, tr_t0);
    if (drain_all) {
        const std::uint64_t ds_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
        const auto all_sync = st.chunk_sync_queue.pop_all_sync_chunks();
        for (const auto& c : all_sync) {
            streamer.sync_chunk_to_world(w, c);
        }
        if (timing_out) add_elapsed(timing_out->drain_sync_us, ds_t0);
        return;
    }
    auto is_chunk_synced = [&](ChunkCoord3D c) -> bool {
        if (!w.Gcal.chunk_cache.count(c)) return false;
        // The lists are those of the last step: rooms may have come since, so what they do not know is looked for
        const auto& rooms = w.Hcal.chambers;
        return std::ranges::any_of(w.lists->chambers_at(w.lists->of(c)),
                                   [&](std::uint32_t i) { return i < rooms.size() && rooms[i].chunk == c; }) ||
               std::ranges::find(rooms, c, &world::HydroChamberNode::chunk) != rooms.end();
    };
    // Pure performance hint: warm upcoming plans first so heavy 27-neighbor terrain accel jobs
    // never starve plan generation ahead of due_tick.
    // Never read worker readiness to decide which chunk joins the world or when.
    const std::uint64_t wm_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    std::size_t plans_warmed = 0u;
    for (const auto& c : st.chunk_sync_queue.pending_sync_chunks()) {
        if (plans_warmed >= 12u) break;
        if (is_chunk_synced(c)) continue;
        if (!streamer.has_cached_plan(c, true)) {
            streamer.warm_plan_async(c);
            ++plans_warmed;
        }
    }
    std::size_t accels_warmed = 0u;
    for (const auto& c : st.chunk_sync_queue.pending_sync_chunks()) {
        if (accels_warmed >= 2u) break;
        if (is_chunk_synced(c)) continue;
        if (streamer.has_cached_plan(c, true)) {
            streamer.warm_terrain_accel_async(c);
            ++accels_warmed;
        }
    }
    if (timing_out) add_elapsed(timing_out->drain_warm_us, wm_t0);
    const std::uint64_t ds_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    const auto due = st.chunk_sync_queue.pop_due_sync_chunks(sim_step_index, 1u);
    for (const auto& c : due) {
        if (!is_chunk_synced(c)) {
            // If the background plan is late on due_tick, this tick waits synchronously for it.
            streamer.sync_chunk_to_world(w, c);
        }
    }
    if (timing_out) add_elapsed(timing_out->drain_sync_us, ds_t0);
}

void sync_play_tiers_and_grids(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st,
                               ChunkCoord3D prev_c, ChunkCoord3D cur_c, bool drain_all, std::uint64_t sim_step_index,
                               StepWorldTiming* timing_out) {
    const std::uint64_t cs_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    ensure_current_chunk_grids(w, streamer, cur_c);
    if (timing_out) {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        timing_out->cur_sync_us += (t1 >= cs_t0) ? (t1 - cs_t0) : 0u;
    }
    st.chunk_sync_queue.enqueue_crossing(prev_c, cur_c, sim_step_index, &w.Rcal);
    drain_play_chunk_sync_queue(w, streamer, st, drain_all, sim_step_index, timing_out);
}

PlayStep step_play_creatures(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st, bool offscreen,
                             std::uint64_t sim_step_index, float fixed_dt_s, StepWorldTiming* timing_out) {
    auto add_elapsed = [](std::uint64_t& dst, std::uint64_t t0) noexcept {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        dst += (t1 >= t0) ? (t1 - t0) : 0u;
    };
    streamer.run_in_frames(!offscreen); // From the first step after loading on
    const std::uint64_t dcal_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.sync_world_edits_from_dcal(w, false, sim_step_index, !offscreen);
    if (timing_out) add_elapsed(timing_out->dcal_us, dcal_t0);

    PlayStep out;
    const std::uint64_t cr_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.step_living_entities(st.lx, st.ly, st.lz, st.fps_ctrl, fixed_dt_s, &out.thrown_impact_mps,
                                  &out.thrown_splashed, &out.events, st.yaw);
    if (timing_out) add_elapsed(timing_out->creatures_us, cr_t0);
    const std::uint64_t env_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    out.env = streamer.sample_local_environment(st.lx, st.ly, st.lz, st.fps_ctrl, st.yaw);
    if (timing_out) add_elapsed(timing_out->env_us, env_t0);

    if (out.env.o2_pct < 10.0f) {
        streamer.apply_player_damage(st.fps_ctrl, 8.5f * fixed_dt_s, "Chokedamp CO2 asphyxiation (<10% O2)");
    }
    if (out.env.lamp_choked && st.fps_ctrl.lantern_lit) {
        st.fps_ctrl.lantern_lit = false;
        out.lamp_went_out = true;
    }
    out.quartz_glows = streamer.should_trigger_piezo_flash(w, streamer.origin_chunk());
    return out;
}

void step_play_rooms(world::World& w, runtime::InfiniteWorldStreamer& streamer, PlayCore& st, bool offscreen,
                     bool recording_replay, bool allow_async_chunk_sync, std::uint64_t sim_step_index,
                     StepWorldTiming* timing_out) {
    auto add_elapsed = [](std::uint64_t& dst, std::uint64_t t0) noexcept {
        const std::uint64_t t1 = platform::Platform::monotonic_time_us();
        dst += (t1 >= t0) ? (t1 - t0) : 0u;
    };
    {
        const ChunkCoord3D oc = streamer.origin_chunk();
        simulation::RecordedCommand ps_cmd{};
        ps_cmd.command_type = "player_state";
        ps_cmd.chunk = oc;
        ps_cmd.arg0 = oc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lx * 1000.0));
        ps_cmd.arg1 = oc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.ly * 1000.0));
        ps_cmd.arg2 = oc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(st.lz * 1000.0));
        const std::int64_t hp_i =
            std::clamp<std::int64_t>(static_cast<std::int64_t>(std::llround(st.fps_ctrl.health_hp)), 0LL, 100LL);
        const std::int64_t posture_i = static_cast<std::int64_t>(streamer.authoritative_character_body().mode) & 0xFFLL;
        ps_cmd.arg3 = posture_i | (st.fps_ctrl.lantern_lit ? (1LL << 8) : 0LL) | (hp_i << 16);
        const std::uint64_t ps_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
        streamer.dispatch_world_command(w, std::move(ps_cmd));
        if (timing_out) add_elapsed(timing_out->ps_cmd_us, ps_t0);
    }

    const ChunkCoord3D pre_oc = streamer.origin_chunk();
    const std::uint64_t up_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
    streamer.update_player(st.lx, st.ly, st.lz, st.fps_ctrl.vx, st.fps_ctrl.vy, st.fps_ctrl.vz, offscreen);
    if (timing_out) add_elapsed(timing_out->update_player_us, up_t0);
    const ChunkCoord3D post_oc = streamer.origin_chunk();
    if (post_oc != pre_oc) {
        st.prev_lx -= static_cast<float>(post_oc.x - pre_oc.x) * 32.768f;
        st.prev_ly -= static_cast<float>(post_oc.y - pre_oc.y) * 32.768f;
        st.prev_lz -= static_cast<float>(post_oc.z - pre_oc.z) * 32.768f;
    }
    if (post_oc != st.prev_acoustics_chunk) {
        const ChunkCoord3D prev_c = st.prev_acoustics_chunk;
        st.prev_acoustics_chunk = post_oc;
        if (!w.Gcal.chunk_cache.count(post_oc)) {
            const std::uint64_t cs_t0 = timing_out ? platform::Platform::monotonic_time_us() : 0u;
            streamer.sync_chunk_to_world(w, post_oc);
            if (timing_out) add_elapsed(timing_out->cur_sync_us, cs_t0);
        }
        sync_play_tiers_and_grids(w, streamer, st, prev_c, st.prev_acoustics_chunk, offscreen || recording_replay,
                                  sim_step_index, timing_out);
    } else if (!offscreen && !recording_replay && allow_async_chunk_sync) {
        drain_play_chunk_sync_queue(w, streamer, st, false, sim_step_index, timing_out);
    }
    streamer.register_spawn_window();
    st.next_step = sim_step_index + 1u;
}

} // namespace islwe::game
