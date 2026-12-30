#include "infinite_world_internal.hpp"
#include "islwe/navigation/navigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>

namespace islwe::runtime {

StableId g_trace_walker{};
int g_trace_left = 0;

using namespace detail;

// =============================================================================
// Persistent LRU cache of ChunkEvalAccelerator (never rebuilds unchanged 3x3x3
// terrain plans per 20 Hz tick; bit-identical invalidation via pointer + speleo count)
// =============================================================================
std::shared_ptr<const ChunkEvalAccelerator>
InfiniteWorldStreamer::find_terrain_accel(ChunkCoord3D cc, MacroCoord macro_snap,
                                          const std::array<std::shared_ptr<const ChunkPlan>, 27>& nb) {
    std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
    const auto it = terrain_accel_cache_.find(cc);
    if (it == terrain_accel_cache_.end() || it->second.macro_shift != macro_snap) return nullptr;
    for (std::size_t i = 0; i < 27u; ++i) {
        if (it->second.nb_ptrs[i] != nb[i].get()) return nullptr;
        if (nb[i] && it->second.nb_speleo_counts[i] != nb[i]->solid_speleothems.size()) return nullptr;
    }
    it->second.access_seq = ++terrain_accel_seq_;
    return it->second.accel;
}

std::shared_ptr<const ChunkEvalAccelerator> InfiniteWorldStreamer::get_or_build_terrain_accel(ChunkCoord3D cc,
                                                                                              MacroCoord macro_snap) {
    const std::uint64_t epoch_before = plan_state_epoch_.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
        const auto it = terrain_accel_cache_.find(cc);
        if (it != terrain_accel_cache_.end() && it->second.macro_shift == macro_snap &&
            it->second.verified_plan_epoch == epoch_before) {
            it->second.access_seq = ++terrain_accel_seq_;
            return it->second.accel;
        }
    }

    const Vec3Mm orig_mm{cc.x * kChunkExtentMm, cc.y * kChunkExtentMm, cc.z * kChunkExtentMm};
    const AabbMm dom_mm{Vec3Mm{orig_mm.x - 256LL, orig_mm.y - 256LL, orig_mm.z - 256LL},
                        Vec3Mm{orig_mm.x + kChunkExtentMm + 256LL, orig_mm.y + kChunkExtentMm + 256LL,
                               orig_mm.z + kChunkExtentMm + 256LL}};
    const auto nb = gather_neighbors_3x3x3_for_domain(cc.x, cc.y, cc.z, &dom_mm, true);
    const std::uint64_t verified_epoch =
        (plan_state_epoch_.load(std::memory_order_acquire) == epoch_before) ? epoch_before : 0u;
    std::array<const ChunkPlan*, 27> nb_ptrs{};
    std::array<std::size_t, 27> nb_speleo_counts{};
    for (std::size_t i = 0; i < 27u; ++i) {
        if (nb[i]) {
            nb_ptrs[i] = nb[i].get();
            nb_speleo_counts[i] = nb[i]->solid_speleothems.size();
        }
    }
    if (auto found = find_terrain_accel(cc, macro_snap, nb)) {
        if (verified_epoch != 0u) {
            std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
            if (auto it = terrain_accel_cache_.find(cc);
                it != terrain_accel_cache_.end() && it->second.accel == found) {
                it->second.verified_plan_epoch = verified_epoch;
            }
        }
        return found;
    }

    auto built = std::make_shared<ChunkEvalAccelerator>();
    built->build(world_key_, macro_snap, nb, dom_mm);

    std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
    auto it = terrain_accel_cache_.find(cc);
    if (it != terrain_accel_cache_.end() && it->second.macro_shift == macro_snap && it->second.nb_ptrs == nb_ptrs &&
        it->second.nb_speleo_counts == nb_speleo_counts) {
        it->second.access_seq = ++terrain_accel_seq_;
        if (verified_epoch != 0u) it->second.verified_plan_epoch = verified_epoch;
        return it->second.accel;
    }
    if (it == terrain_accel_cache_.end() && terrain_accel_cache_.size() >= kMaxTerrainAccelCache) {
        auto victim = terrain_accel_cache_.begin();
        for (auto cit = terrain_accel_cache_.begin(); cit != terrain_accel_cache_.end(); ++cit) {
            if (cit->second.access_seq < victim->second.access_seq) victim = cit;
        }
        terrain_accel_cache_.erase(victim);
    }
    CachedTerrainAccelEntry entry{};
    entry.macro_shift = macro_snap;
    entry.nb_ptrs = nb_ptrs;
    entry.nb_speleo_counts = nb_speleo_counts;
    entry.accel = built;
    entry.access_seq = ++terrain_accel_seq_;
    entry.verified_plan_epoch = verified_epoch;
    terrain_accel_cache_[cc] = std::move(entry);
    return built;
}

// =============================================================================
// Live 3D NPC Sensory AI, Hostile Predators, Fauna Kinematics, Minecarts & Flares
// Exact integer mm entity coordinates -> 0 precision drift at any cx (AP2-B8)
// =============================================================================
void InfiniteWorldStreamer::step_living_entities(float cam_lx, float cam_ly, float cam_lz, FpsControllerState& ctrl,
                                                 float dt_s, float* out_proj_impact_mps, bool* out_proj_water_splash,
                                                 LivingWorldAudioEvents* out_events, float cam_yaw) {
    ScopedDeterministicFp fp_guard;
    const float dt = std::clamp(dt_s, 0.001f, 0.05f);
    const ChunkCoord3D cur_origin = origin_chunk();
    const Vec3Mm player_mm = chunk_local_f_to_mm(cur_origin, cam_lx, cam_ly, cam_lz);
    const float player_spd = std::sqrt(ctrl.vx * ctrl.vx + ctrl.vz * ctrl.vz);
    // Drive acoustic stealth detection directly from authoritative PhysicsWorld::move_character footstep_db (AP5-B17)
    simulation::SoundBandsDb player_sound = simulation::footstep_bands(
        ctrl.footstep_this_frame ? ctrl.footstep_db : (player_spd > 1.2f ? std::max(10, ctrl.footstep_db - 9) : 10));
    auto louder = [](simulation::SoundBandsDb a, const simulation::SoundBandsDb& b) {
        for (std::size_t i = 0; i < a.size(); ++i)
            a[i] = std::max(a[i], b[i]);
        return a;
    };
    if (ctrl.hammer_swing_phase > 0.85f) player_sound = louder(player_sound, simulation::hammer_bands(72));
    // Animals listen in every fourth step, to the loudest of the last four
    recent_sounds_[senses_step_ % recent_sounds_.size()] = player_sound;
    recent_web_steps_[senses_step_ % recent_web_steps_.size()] = ctrl.stepped_mycelium_this_frame;
    ++senses_step_;
    step_walk_tiles();
    simulation::SoundBandsDb recent_sound = player_sound;
    for (const auto& s : recent_sounds_)
        recent_sound = louder(recent_sound, s);
    const bool recent_web_step =
        std::any_of(recent_web_steps_.begin(), recent_web_steps_.end(), [](bool stepped) { return stepped; });

    const WorldTime combat_now{attached_world_ ? attached_world_->Omega.now.ticks
                                               : (ctrl.combat_clock_ms * kTicksPerMillisecond)};

    if (out_proj_impact_mps) *out_proj_impact_mps = 0.0f;
    if (out_proj_water_splash) *out_proj_water_splash = false;
    if (out_events) {
        *out_events = LivingWorldAudioEvents{};
        out_events->stepped_mycelium = ctrl.stepped_mycelium_this_frame;
    }

    auto az_from_cam_mm = [&](Vec3Mm target_mm) noexcept -> float {
        const float wx = static_cast<float>(target_mm.x - player_mm.x) * 0.001f;
        const float wz = static_cast<float>(target_mm.z - player_mm.z) * 0.001f;
        return wrap_angle_pi(det_atan2_f(wx, -wz) - cam_yaw);
    };

    struct SolidEntityColliderPod {
        StableId id{};
        InteractiveKind kind{InteractiveKind::NpcExplorer};
        Vec3Mm pos_mm{};
        std::int64_t radius_mm{0};
        std::int64_t half_h_mm{0};
    };

    step_gates(player_mm, ctrl, dt, out_events);
    if (attached_world_ != nullptr) refresh_route_graph(*attached_world_);

    MacroCoord macro_snap{};
    bool stalker_nearby = false;
    std::vector<WorldInteractiveEntity> ents_work;
    std::vector<SolidEntityColliderPod> solid_ents_snap;
    std::vector<ThrownProjectile> projs_copy;
    std::vector<ChunkCoord3D> resident_chunks_snap;
    std::map<ChunkCoord3D, bool> gate_states_snap;
    std::vector<std::pair<ChunkCoord3D, std::int64_t>> gates_moving_snap;
    std::map<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>> sparse_edits_snap;
    std::vector<TalusMound> talus_snap;
    std::vector<TimberShoringPost> shoring_snap;
    std::vector<LivePhysicsProp> phys_props_snap;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        flush_pending_spawns_locked();
        macro_snap = macro_shift_;
        ents_work.reserve(entities_.size());
        solid_ents_snap.reserve(entities_.size());
        for (const auto& se : entities_) {
            if (!se.active) continue;
            if (!stalker_nearby && se.kind == InteractiveKind::HostilePredator && se.subtype == 0u) {
                const float sdx = static_cast<float>(player_mm.x - se.pos_mm.x) * 0.001f;
                const float sdz = static_cast<float>(player_mm.z - se.pos_mm.z) * 0.001f;
                if (det_hypot_f(sdx, sdz) < 22.0f) {
                    stalker_nearby = true;
                }
            }
            if (se.kind == InteractiveKind::HoistLift || se.kind == InteractiveKind::Minecart ||
                se.kind == InteractiveKind::SluiceWheel || se.kind == InteractiveKind::NpcExplorer ||
                se.kind == InteractiveKind::HostilePredator) {
                solid_ents_snap.push_back(
                    SolidEntityColliderPod{se.id, se.kind, se.pos_mm, se.radius_mm, se.half_h_mm});
            }
            const std::int64_t dcx = std::llabs(se.home_chunk.x - cur_origin.x);
            const std::int64_t dcy = std::llabs(se.home_chunk.y - cur_origin.y);
            const std::int64_t dcz = std::llabs(se.home_chunk.z - cur_origin.z);
            if (std::max({dcx, dcy, dcz}) <= 1) {
                ents_work.push_back(se);
            }
        }
        projs_copy = projectiles_;
        gate_states_snap = fully_open_gates_locked();
        gates_moving_snap.assign(gates_moving_.begin(), gates_moving_.end());
        sparse_edits_snap = sparse_edits_;
        talus_snap = talus_mounds_;
        shoring_snap = shoring_posts_;
        phys_props_snap = physics_props_;
        if (attached_world_ != nullptr) {
            resident_chunks_snap.reserve(attached_world_->Gcal.chunk_cache.size());
            for (const auto& [rc, ge] : attached_world_->Gcal.chunk_cache) {
                (void)ge;
                resident_chunks_snap.push_back(rc);
            }
        } else {
            resident_chunks_snap.reserve(27u);
            for (std::int64_t dz = -1; dz <= 1; ++dz) {
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dx = -1; dx <= 1; ++dx) {
                        resident_chunks_snap.push_back(
                            ChunkCoord3D{cur_origin.x + dx, cur_origin.y + dy, cur_origin.z + dz});
                    }
                }
            }
            std::sort(resident_chunks_snap.begin(), resident_chunks_snap.end());
        }
    }

    // Lightweight per-tick terrain-only cache with O(1) 3x3x3 ring indexing and per-chunk ReliefAxisMemo.
    struct LocalTerrainCache {
        ChunkCoord3D chunk{};
        std::shared_ptr<const ChunkEvalAccelerator> accel;
        std::shared_ptr<const geometry::SparseChunkVolume> sparse_edit;
        mutable ReliefAxisMemo relief_memo;
    };
    std::array<LocalTerrainCache, 27> ring_terr{};
    std::array<bool, 27> ring_terr_ready{};
    std::deque<LocalTerrainCache> extra_terr;

    auto ring_slot_of = [&](ChunkCoord3D cc) noexcept -> int {
        const std::int64_t dx = cc.x - cur_origin.x;
        const std::int64_t dy = cc.y - cur_origin.y;
        const std::int64_t dz = cc.z - cur_origin.z;
        if (dx < -1 || dx > 1 || dy < -1 || dy > 1 || dz < -1 || dz > 1) return -1;
        return static_cast<int>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1));
    };

    auto init_terrain_entry = [&](LocalTerrainCache& entry, ChunkCoord3D cc) {
        entry.chunk = cc;
        entry.accel = get_or_build_terrain_accel(cc, macro_snap);
        if (auto sit = sparse_edits_snap.find(cc); sit != sparse_edits_snap.end()) {
            entry.sparse_edit = sit->second;
        } else {
            entry.sparse_edit.reset();
        }
        entry.relief_memo = ReliefAxisMemo{};
    };

    auto get_terrain_cache = [&](ChunkCoord3D cc) -> const LocalTerrainCache& {
        const int slot = ring_slot_of(cc);
        if (slot >= 0) {
            const auto si = static_cast<std::size_t>(slot);
            if (!ring_terr_ready[si]) {
                init_terrain_entry(ring_terr[si], cc);
                ring_terr_ready[si] = true;
            }
            return ring_terr[si];
        }
        for (const auto& entry : extra_terr) {
            if (entry.chunk == cc) return entry;
        }
        LocalTerrainCache entry{};
        init_terrain_entry(entry, cc);
        extra_terr.push_back(std::move(entry));
        return extra_terr.back();
    };

    std::vector<ChunkCoord3D> open_gate_chunks;
    for (const auto& [gc, is_open] : gate_states_snap) {
        if (is_open) open_gate_chunks.push_back(gc);
    }
    // A moving gate is in the way of a creature as if it were shut, unless the creature stands under it
    bool moving_gates_are_shut = false;
    auto gate_way_us = [&](ChunkCoord3D gc) noexcept -> std::int64_t {
        for (const auto& oc : open_gate_chunks) {
            if (oc == gc) return kGateWayUs;
        }
        for (const auto& [mc, way_us] : gates_moving_snap) {
            if (mc == gc) return moving_gates_are_shut ? 0LL : way_us;
        }
        return 0LL;
    };
    auto stands_under_moving_gate = [&](const WorldInteractiveEntity& e) {
        return std::any_of(gates_moving_snap.begin(), gates_moving_snap.end(), [&](const auto& moving) {
            const ChunkCoord3D c = moving.first;
            const auto plan = ensure_plan(c.x, c.y, c.z);
            const SolidColliderMm* shut = shut_gate_of(*plan);
            return shut != nullptr &&
                   stands_in_gate(*shut,
                                  Vec3Mm{e.pos_mm.x - c.x * kChunkExtentMm, e.pos_mm.y - c.y * kChunkExtentMm,
                                         e.pos_mm.z - c.z * kChunkExtentMm},
                                  e.radius_mm, 2LL * e.half_h_mm);
        });
    };

    // For a way over walkable tiles that leads under a gate at `under_mm`
    auto gate_lets_through = [&](ChunkCoord3D cc, Vec3Mm under_mm) {
        constexpr std::int64_t kBesideMm = 512;
        constexpr std::array<std::array<std::int64_t, 2>, 5> kSides{{{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
        for (const auto& [sx, sz] : kSides) {
            const ChunkCoord3D c{cc.x + sx, cc.y, cc.z + sz};
            const auto plan = ensure_plan(c.x, c.y, c.z);
            const SolidColliderMm* gate = shut_gate_of(*plan);
            if (gate == nullptr) continue;
            const Vec3Mm rel{under_mm.x - c.x * kChunkExtentMm - gate->local_mm.x, 0,
                             under_mm.z - c.z * kChunkExtentMm - gate->local_mm.z};
            if (std::llabs(rel.x) <= gate->half_extents_mm.x + kBesideMm &&
                std::llabs(rel.z) <= gate->half_extents_mm.z + kBesideMm) {
                return gate_way_us(c) > 0LL;
            }
        }
        return false;
    };

    // Per-tick pre-accelerated chunk collision cache (zero prop_collider copies: uses accel->prop_groups directly,
    // and stores compact index lists into the per-tick snapshots).
    struct LocalChunkCollisionCache {
        ChunkCoord3D chunk{};
        const LocalTerrainCache* terr{nullptr};
        std::vector<std::uint32_t> nearby_solid_ent_idx;
        std::vector<std::uint32_t> nearby_talus_idx;
        std::vector<std::uint32_t> nearby_shoring_idx;
        std::vector<std::uint32_t> nearby_prop_idx;
    };
    std::array<LocalChunkCollisionCache, 27> ring_col{};
    std::array<bool, 27> ring_col_ready{};
    std::deque<LocalChunkCollisionCache> extra_col;

    auto init_col_entry = [&](LocalChunkCollisionCache& entry, ChunkCoord3D cc, const LocalTerrainCache* terr_ptr) {
        entry.chunk = cc;
        entry.terr = terr_ptr;
        const std::int64_t x0 = cc.x * kChunkExtentMm, x1 = x0 + kChunkExtentMm;
        const std::int64_t z0 = cc.z * kChunkExtentMm, z1 = z0 + kChunkExtentMm;
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(solid_ents_snap.size()); ++i) {
            const auto& se = solid_ents_snap[i];
            if (se.pos_mm.x >= x0 - 3500LL && se.pos_mm.x <= x1 + 3500LL && se.pos_mm.z >= z0 - 3500LL &&
                se.pos_mm.z <= z1 + 3500LL) {
                entry.nearby_solid_ent_idx.push_back(i);
            }
        }
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(talus_snap.size()); ++i) {
            const auto& tm = talus_snap[i];
            if (tm.pos_mm.x >= x0 - 3500LL && tm.pos_mm.x <= x1 + 3500LL && tm.pos_mm.z >= z0 - 3500LL &&
                tm.pos_mm.z <= z1 + 3500LL) {
                entry.nearby_talus_idx.push_back(i);
            }
        }
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(shoring_snap.size()); ++i) {
            const auto& sp = shoring_snap[i];
            if (sp.base_mm.x >= x0 - 2500LL && sp.base_mm.x <= x1 + 2500LL && sp.base_mm.z >= z0 - 2500LL &&
                sp.base_mm.z <= z1 + 2500LL) {
                entry.nearby_shoring_idx.push_back(i);
            }
        }
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(phys_props_snap.size()); ++i) {
            const auto& pp = phys_props_snap[i];
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) continue;
            if (pp.body.pos_mm.x >= x0 - 3000LL && pp.body.pos_mm.x <= x1 + 3000LL && pp.body.pos_mm.z >= z0 - 3000LL &&
                pp.body.pos_mm.z <= z1 + 3000LL) {
                entry.nearby_prop_idx.push_back(i);
            }
        }
    };

    auto get_chunk_col_cache = [&](ChunkCoord3D cc) -> const LocalChunkCollisionCache& {
        const int slot = ring_slot_of(cc);
        if (slot >= 0) {
            const auto si = static_cast<std::size_t>(slot);
            if (!ring_col_ready[si]) {
                const auto& terr = get_terrain_cache(cc);
                init_col_entry(ring_col[si], cc, &terr);
                ring_col_ready[si] = true;
            }
            return ring_col[si];
        }
        for (const auto& entry : extra_col) {
            if (entry.chunk == cc) return entry;
        }
        const auto& terr = get_terrain_cache(cc);
        LocalChunkCollisionCache entry{};
        init_col_entry(entry, cc, &terr);
        extra_col.push_back(std::move(entry));
        return extra_col.back();
    };

    auto eval_box_mm_d = [](double px, double py, double pz, double cx_m, double cy_m, double cz_m, double hx,
                            double hy, double hz) noexcept -> double {
        const double qx = std::fabs(px - cx_m) - hx;
        const double qy = std::fabs(py - cy_m) - hy;
        const double qz = std::fabs(pz - cz_m) - hz;
        const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
        return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0);
    };

    auto fast_terrain_sdf_m = [&](Vec3Mm g_mm) -> float {
        const ChunkCoord3D cc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const auto& cache = get_terrain_cache(cc);
        if (cache.sparse_edit) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            std::int64_t override_mm = 0;
            if (cache.sparse_edit->try_sample_override_mm(loc, override_mm)) {
                return static_cast<float>(static_cast<double>(override_mm) * 0.001);
            }
        }
        const double d_mm = cache.accel->eval_mm_d_fast(g_mm, &cache.relief_memo);
        if (cache.sparse_edit) {
            return static_cast<float>(static_cast<double>(std::llround(d_mm)) * 0.001);
        }
        return static_cast<float>(d_mm * 0.001);
    };

    auto fast_terrain_sdf_ray_mm = [&](Vec3Mm g_mm) -> std::int64_t {
        const ChunkCoord3D cc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const auto& cache = get_terrain_cache(cc);
        if (cache.sparse_edit) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            std::int64_t override_mm = 0;
            if (cache.sparse_edit->try_sample_override_mm(loc, override_mm)) {
                const float f = static_cast<float>(static_cast<double>(override_mm) * 0.001);
                return std::llround(static_cast<double>(f) * 1000.0);
            }
        }
        const double d_mm = cache.accel->eval_mm_d_ray(g_mm, &cache.relief_memo);
        if (d_mm <= 0.0) return -1000LL;
        const float f = cache.sparse_edit ? static_cast<float>(static_cast<double>(std::llround(d_mm)) * 0.001)
                                          : static_cast<float>(d_mm * 0.001);
        return std::llround(static_cast<double>(f) * 1000.0);
    };

    auto fast_terrain_sdf_sign_or_exact_m = [&](Vec3Mm g_mm, bool& is_exact_out) -> float {
        const ChunkCoord3D cc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const auto& cache = get_terrain_cache(cc);
        if (cache.sparse_edit) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            std::int64_t override_mm = 0;
            if (cache.sparse_edit->try_sample_override_mm(loc, override_mm)) {
                is_exact_out = true;
                return static_cast<float>(static_cast<double>(override_mm) * 0.001);
            }
        }
        is_exact_out = false;
        const double d_mm = cache.accel->eval_mm_d_sign(g_mm, &cache.relief_memo, &is_exact_out);
        if (cache.sparse_edit) {
            return static_cast<float>(static_cast<double>(std::llround(d_mm)) * 0.001);
        }
        return static_cast<float>(d_mm * 0.001);
    };

    enum class CollEvalMode : std::uint8_t { Exact = 0, Ray = 1, Thresh = 2 };
    // `rock_mm`: rock counts as so much farther away
    auto fast_collision_sdf_mm_impl = [&](Vec3Mm g_mm, StableId ignore_entity, CollEvalMode mode,
                                          double pos_early_m = -1.0, std::int64_t rock_mm = 0) -> std::int64_t {
        const bool stop_on_solid = (mode != CollEvalMode::Exact);
        const ChunkCoord3D cc{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                              floor_div(g_mm.z, kChunkExtentMm)};
        const auto& cache = get_chunk_col_cache(cc);
        const auto& terr = *cache.terr;
        double d_mm = 0.0;
        bool has_override = false;
        if (terr.sparse_edit) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            std::int64_t override_mm = 0;
            if (terr.sparse_edit->try_sample_override_mm(loc, override_mm)) {
                d_mm = static_cast<double>(override_mm);
                has_override = true;
            }
        }
        if (!has_override) {
            if (mode == CollEvalMode::Exact) {
                d_mm = terr.accel->eval_mm_d_fast(g_mm, &terr.relief_memo);
            } else if (mode == CollEvalMode::Ray) {
                d_mm = terr.accel->eval_mm_d_ray(g_mm, &terr.relief_memo);
            } else {
                d_mm = terr.accel->eval_mm_d_thresh(g_mm, pos_early_m - static_cast<double>(rock_mm) * 0.001,
                                                    &terr.relief_memo);
            }
            if (terr.sparse_edit) {
                d_mm = static_cast<double>(std::llround(d_mm));
            }
        }
        d_mm += static_cast<double>(rock_mm);
        if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
        const double pos_early_mm = (mode == CollEvalMode::Thresh) ? (pos_early_m * 1000.0 + 1.0) : -1.0;
        auto active_lim_mm = [&]() noexcept -> std::int64_t {
            const double lim_d = (pos_early_mm >= 0.0) ? std::min(d_mm, pos_early_mm) : d_mm;
            return (lim_d > 1e12) ? 1'000'000'000LL : (static_cast<std::int64_t>(lim_d) + 2LL);
        };
        const bool any_lifted_gate = !open_gate_chunks.empty() || !gates_moving_snap.empty();
        std::int64_t lim = active_lim_mm();
        if (!terr.accel->prop_groups.empty()) {
            std::uint64_t prop_mask = 0ull;
            if (lim <= 555LL && terr.accel->lookup_cell_prop_mask(g_mm, prop_mask)) {
                if (prop_mask != 0ull) {
                    for (std::uint64_t m = prop_mask; m != 0ull; m &= (m - 1ull)) {
                        const auto& fp = terr.accel->flat_props[static_cast<std::size_t>(std::countr_zero(m))];
                        std::optional<SolidColliderMm> lifted;
                        if (fp.col.is_gate && any_lifted_gate) {
                            lifted = raised_gate(fp.col, gate_way_us(fp.plan_coord));
                            if (!lifted) continue;
                        }
                        const Vec3Mm rel_mm{g_mm.x - fp.origin_mm.x, g_mm.y - fp.origin_mm.y, g_mm.z - fp.origin_mm.z};
                        if (!fp.expanded_bounds_mm.contains(rel_mm)) continue;
                        if (std::llabs(rel_mm.x - fp.col.local_mm.x) - fp.hx_mm >= lim) continue;
                        if (std::llabs(rel_mm.y - fp.col.local_mm.y) - fp.hy_mm >= lim) continue;
                        if (std::llabs(rel_mm.z - fp.col.local_mm.z) - fp.hz_mm >= lim) continue;
                        const double dc_mm = eval_collider_mm_d(lifted ? *lifted : fp.col, rel_mm);
                        if (dc_mm < d_mm) {
                            d_mm = dc_mm;
                            if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                            lim = active_lim_mm();
                        }
                    }
                }
            } else {
                for (const auto& pg : terr.accel->prop_groups) {
                    const Vec3Mm rel_mm{g_mm.x - pg.origin_mm.x, g_mm.y - pg.origin_mm.y, g_mm.z - pg.origin_mm.z};
                    if (!pg.expanded_bounds_mm.contains(rel_mm)) continue;
                    if (rel_mm.x < pg.tight_bounds_mm.min.x - lim || rel_mm.x > pg.tight_bounds_mm.max.x + lim ||
                        rel_mm.y < pg.tight_bounds_mm.min.y - lim || rel_mm.y > pg.tight_bounds_mm.max.y + lim ||
                        rel_mm.z < pg.tight_bounds_mm.min.z - lim || rel_mm.z > pg.tight_bounds_mm.max.z + lim) {
                        continue;
                    }
                    const std::int64_t way_us = (any_lifted_gate && pg.has_gate) ? gate_way_us(pg.plan_coord) : 0LL;
                    for (const auto& col : pg.colliders) {
                        std::optional<SolidColliderMm> lifted;
                        if (col.is_gate && way_us > 0LL) {
                            lifted = raised_gate(col, way_us);
                            if (!lifted) continue;
                        }
                        const std::int64_t hx = col.half_extents_mm.x;
                        if (std::llabs(rel_mm.x - col.local_mm.x) - hx >= lim) continue;
                        const std::int64_t hy = (col.shape == ColliderShape::Sphere) ? hx : col.half_extents_mm.y;
                        if (std::llabs(rel_mm.y - col.local_mm.y) - hy >= lim) continue;
                        const std::int64_t hz = (col.shape == ColliderShape::Box) ? col.half_extents_mm.z : hx;
                        if (std::llabs(rel_mm.z - col.local_mm.z) - hz >= lim) continue;
                        const double dc_mm = eval_collider_mm_d(lifted ? *lifted : col, rel_mm);
                        if (dc_mm < d_mm) {
                            d_mm = dc_mm;
                            if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                            lim = active_lim_mm();
                        }
                    }
                }
            }
        }
        for (const std::uint32_t idx : cache.nearby_solid_ent_idx) {
            const auto& se = solid_ents_snap[idx];
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) && se.id.hi == ignore_entity.hi &&
                se.id.lo == ignore_entity.lo) {
                continue;
            }
            const std::int64_t dx_mm = g_mm.x - se.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - se.pos_mm.z;
            if (std::llabs(dx_mm) > 3500LL || std::llabs(dz_mm) > 3500LL) continue;
            const std::int64_t dy_mm = g_mm.y - se.pos_mm.y;
            if (se.kind == InteractiveKind::HoistLift) {
                if (std::llabs(dx_mm) - 1080LL >= lim || std::llabs(dz_mm) - 1080LL >= lim ||
                    std::llabs(dy_mm + 80LL) - 100LL >= lim) {
                    continue;
                }
                const double dh_mm = eval_box_mm_d(static_cast<double>(dx_mm), static_cast<double>(dy_mm),
                                                   static_cast<double>(dz_mm), 0.0, -80.0, 0.0, 1080.0, 100.0, 1080.0);
                if (dh_mm < d_mm) {
                    d_mm = dh_mm;
                    if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                    lim = active_lim_mm();
                }
                continue;
            }
            if (std::llabs(dx_mm) - se.radius_mm >= lim || std::llabs(dz_mm) - se.radius_mm >= lim ||
                std::llabs(dy_mm - se.half_h_mm) - se.half_h_mm >= lim) {
                continue;
            }
            const double dx = static_cast<double>(dx_mm);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 9'000'000.0) continue;
            const double dy = static_cast<double>(dy_mm);
            const double r_mm = static_cast<double>(se.radius_mm);
            const double hh_mm = static_cast<double>(se.half_h_mm);
            const double qh = std::sqrt(dx * dx + dz * dz) - r_mm;
            const double qv = std::fabs(dy - hh_mm) - hh_mm;
            const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
            const double de_mm = std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
            if (de_mm < d_mm) {
                d_mm = de_mm;
                if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                lim = active_lim_mm();
            }
        }
        for (const std::uint32_t idx : cache.nearby_talus_idx) {
            const auto& tm = talus_snap[idx];
            const std::int64_t dx_mm = g_mm.x - tm.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - tm.pos_mm.z;
            if (std::llabs(dx_mm) > 3500LL || std::llabs(dz_mm) > 3500LL) continue;
            const std::int64_t dy_mm = g_mm.y - tm.pos_mm.y;
            if (std::llabs(dx_mm) - tm.radius_mm >= lim || std::llabs(dz_mm) - tm.radius_mm >= lim ||
                std::llabs(dy_mm) - tm.radius_mm >= lim) {
                continue;
            }
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(dy_mm);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 9'000'000.0) continue;
            const double dt_mm = std::sqrt(dx * dx + dy * dy * 2.2 + dz * dz) - static_cast<double>(tm.radius_mm);
            if (dt_mm < d_mm) {
                d_mm = dt_mm;
                if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                lim = active_lim_mm();
            }
        }
        for (const std::uint32_t idx : cache.nearby_shoring_idx) {
            const auto& sp = shoring_snap[idx];
            const std::int64_t dx_mm = g_mm.x - sp.base_mm.x;
            const std::int64_t dz_mm = g_mm.z - sp.base_mm.z;
            if (std::llabs(dx_mm) > 2500LL || std::llabs(dz_mm) > 2500LL) continue;
            if (std::llabs(dx_mm) - 160LL >= lim || std::llabs(dz_mm) - 160LL >= lim) continue;
            const double dx = static_cast<double>(dx_mm);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 4'000'000.0) continue;
            const std::int64_t mid_y_mm = (sp.base_mm.y + sp.ceil_y_mm) / 2;
            const std::int64_t half_h_mm = std::max<std::int64_t>(500LL, (sp.ceil_y_mm - sp.base_mm.y) / 2);
            const std::int64_t dy_mm = g_mm.y - mid_y_mm;
            if (std::llabs(dy_mm) - half_h_mm - 2LL >= lim) continue;
            const double mid_y = static_cast<double>(sp.base_mm.y + sp.ceil_y_mm) * 0.5;
            const double dy = static_cast<double>(g_mm.y) - mid_y;
            const double half_h = std::max(500.0, static_cast<double>(sp.ceil_y_mm - sp.base_mm.y) * 0.5);
            const double dsp_mm = eval_box_mm_d(dx, dy, dz, 0.0, 0.0, 0.0, 160.0, half_h, 160.0);
            if (dsp_mm < d_mm) {
                d_mm = dsp_mm;
                if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                lim = active_lim_mm();
            }
        }
        for (const std::uint32_t idx : cache.nearby_prop_idx) {
            const auto& pp = phys_props_snap[idx];
            const std::int64_t dx_mm = g_mm.x - pp.body.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - pp.body.pos_mm.z;
            if (std::llabs(dx_mm) > 3000LL || std::llabs(dz_mm) > 3000LL) continue;
            const std::int64_t hx_p = pp.body.half_extents_mm.x;
            const std::int64_t hy_p =
                (pp.body.shape == physics::RigidShapeKind::Sphere) ? hx_p : pp.body.half_extents_mm.y;
            const std::int64_t hz_p =
                (pp.body.shape == physics::RigidShapeKind::Sphere) ? hx_p : pp.body.half_extents_mm.z;
            const std::int64_t dy_mm = g_mm.y - pp.body.pos_mm.y;
            if (std::llabs(dx_mm) - hx_p >= lim || std::llabs(dz_mm) - hz_p >= lim || std::llabs(dy_mm) - hy_p >= lim) {
                continue;
            }
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(dy_mm);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 6'250'000.0) continue;
            double dp_mm = 10'000.0;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                dp_mm = std::sqrt(dx * dx + dy * dy + dz * dz) - static_cast<double>(hx_p);
            } else {
                dp_mm = eval_box_mm_d(dx, dy, dz, 0.0, 0.0, 0.0, static_cast<double>(hx_p), static_cast<double>(hy_p),
                                      static_cast<double>(hz_p));
            }
            if (dp_mm < d_mm) {
                d_mm = dp_mm;
                if (stop_on_solid && d_mm <= 0.0) return static_cast<std::int64_t>(std::llround(d_mm));
                lim = active_lim_mm();
            }
        }
        return static_cast<std::int64_t>(std::llround(d_mm));
    };

    auto fast_collision_sdf_mm = [&](Vec3Mm g_mm, StableId ignore_entity = {}) -> std::int64_t {
        return fast_collision_sdf_mm_impl(g_mm, ignore_entity, CollEvalMode::Exact);
    };

    auto fast_collision_sdf_mm_for_ray = [&](Vec3Mm g_mm, StableId ignore_entity = {}) -> std::int64_t {
        return fast_collision_sdf_mm_impl(g_mm, ignore_entity, CollEvalMode::Ray);
    };

    auto fast_collision_sdf_mm_thresh = [&](Vec3Mm g_mm, double pos_early_m,
                                            StableId ignore_entity = {}) -> std::int64_t {
        return fast_collision_sdf_mm_impl(g_mm, ignore_entity, CollEvalMode::Thresh, pos_early_m);
    };

    auto fast_collision_sdf_mm_sign = [&](Vec3Mm g_mm, StableId ignore_entity = {}) -> std::int64_t {
        return fast_collision_sdf_mm_impl(g_mm, ignore_entity, CollEvalMode::Thresh, 0.0);
    };

    // Where the dart of a trap comes from: the slits of its embrasure, or else the nearest wall at chest height
    auto dart_origin_mm = [&](const WorldInteractiveEntity& trap) -> Vec3Mm {
        if (trap.subtype == 1u) return Vec3Mm{trap.pos_mm.x - 680LL, trap.pos_mm.y + 610LL, trap.pos_mm.z};
        constexpr std::int64_t kReachMm = 8'000;
        constexpr std::array<std::array<std::int64_t, 2>, 8> kWays{{{{-1'000, 0}},
                                                                    {{0, -1'000}},
                                                                    {{1'000, 0}},
                                                                    {{0, 1'000}},
                                                                    {{-707, -707}},
                                                                    {{707, -707}},
                                                                    {{707, 707}},
                                                                    {{-707, 707}}}};
        auto along = [&](const std::array<std::int64_t, 2>& way, std::int64_t d) {
            return Vec3Mm{trap.pos_mm.x + way[0] * d / 1'000, trap.pos_mm.y + 1'200LL,
                          trap.pos_mm.z + way[1] * d / 1'000};
        };
        std::int64_t nearest = kReachMm;
        Vec3Mm from_mm = along(kWays[0], kReachMm);
        for (const auto& way : kWays) {
            for (std::int64_t d = 0; d < nearest;) {
                const std::int64_t room_mm = fast_collision_sdf_mm(along(way, d));
                if (room_mm <= 20LL) {
                    nearest = d;
                    from_mm = along(way, d);
                    break;
                }
                d += std::max<std::int64_t>(50LL, room_mm / 2);
            }
        }
        return from_mm;
    };

    auto fast_local_collision_sdf = [&](float lx_m, float ly_m, float lz_m, StableId ignore_entity = {}) -> float {
        return static_cast<float>(
                   fast_collision_sdf_mm(chunk_local_f_to_mm(cur_origin, lx_m, ly_m, lz_m), ignore_entity)) *
               0.001f;
    };

    auto fast_local_collision_grad = [&](float lx_m, float ly_m, float lz_m, StableId ignore_entity = {},
                                         std::int64_t rock_mm = 0) -> std::array<float, 3> {
        constexpr float eps = 0.07f;
        auto d = [&](float x, float y, float z) {
            return static_cast<float>(fast_collision_sdf_mm_impl(chunk_local_f_to_mm(cur_origin, x, y, z),
                                                                 ignore_entity, CollEvalMode::Exact, -1.0, rock_mm)) *
                   0.001f;
        };
        const float gx = d(lx_m + eps, ly_m, lz_m) - d(lx_m - eps, ly_m, lz_m);
        const float gy = d(lx_m, ly_m + eps, lz_m) - d(lx_m, ly_m - eps, lz_m);
        const float gz = d(lx_m, ly_m, lz_m + eps) - d(lx_m, ly_m, lz_m - eps);
        const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
        return {gx / l, gy / l, gz / l};
    };

    // How near the middle of a creature that walks comes to things, and to rock. The distance to rock is a low
    // estimate: at the foot of a slope that one can walk, it is half of the true one.
    const float walker_room_m = walk_tiles_on_ ? 0.30f : 0.42f;
    const std::int64_t walker_rock_mm = walk_tiles_on_ ? 150LL : 0LL;
    auto walker_distance_m = [&](Vec3Mm chest_mm, StableId walker) {
        return static_cast<float>(fast_collision_sdf_mm_impl(
                   chest_mm, walker, CollEvalMode::Thresh, static_cast<double>(walker_room_m) + 0.01, walker_rock_mm)) *
               0.001f;
    };
    constexpr std::int64_t kChestMm = 900; // Above a step of 450 mm
    auto has_room = [&](Vec3Mm feet_mm, StableId walker) {
        return walker_distance_m({feet_mm.x, feet_mm.y + kChestMm, feet_mm.z}, walker) >= walker_room_m;
    };


    auto trace_place = [&](const WorldInteractiveEntity& e) {
        const Vec3Mm at = e.pos_mm;
        std::printf("TRACE map of 5 m around (%lld,%lld,%lld): room at 0.9 m, floor of tiles\n", (long long)at.x,
                    (long long)at.y, (long long)at.z);
        for (int k = -10; k <= 10; ++k) {
            std::string a, b;
            for (int i = -10; i <= 10; ++i) {
                const Vec3Mm p{at.x + i * 250, at.y, at.z + k * 250};
                const auto place = walk_mesh_.find_place(p, 10, 1'500, 1'500);
                const std::int64_t y = place ? place->feet_mm.y : p.y;
                const std::int64_t v = std::llround(walker_distance_m({p.x, y + 900, p.z}, e.id) * 1000.0f);
                a += i == 0 && k == 0 ? '@' : v <= 0 ? '#' : v >= 300 ? '.' : static_cast<char>('0' + v / 40);
                const std::int64_t dy = (y - at.y) / 100;
                b += !place ? ' ' : dy < 0 ? static_cast<char>('a' - 1 - std::max<std::int64_t>(dy, -25))
                                           : static_cast<char>('0' + std::min<std::int64_t>(dy, 9));
            }
            std::printf("TRACE %s  |%s|\n", a.c_str(), b.c_str());
        }
        for (int h = 100; h <= 1800; h += 100)
            std::printf("%s%d:%lld/%lld", h == 100 ? "TRACE heights rock/all " : " ", h,
                        (long long)std::llround(fast_terrain_sdf_m({at.x, at.y + h, at.z}) * 1000.0f),
                        (long long)fast_collision_sdf_mm({at.x, at.y + h, at.z}, e.id));
        std::printf("\n");
        const auto& cache = get_chunk_col_cache(chunk_at(at));
        for (const auto& pg : cache.terr->accel->prop_groups)
            for (const auto& c : pg.colliders) {
                const Vec3Mm m{pg.origin_mm.x + c.local_mm.x - at.x, pg.origin_mm.y + c.local_mm.y - at.y,
                               pg.origin_mm.z + c.local_mm.z - at.z};
                if (std::llabs(m.x) - c.half_extents_mm.x > 2500 || std::llabs(m.y) - c.half_extents_mm.y > 2000 ||
                    std::llabs(m.z) - std::max(c.half_extents_mm.x, c.half_extents_mm.z) > 2500)
                    continue;
                std::printf("TRACE fixed shape %d gate %d at (%lld,%lld,%lld) half (%lld,%lld,%lld)\n", (int)c.shape,
                            (int)c.is_gate, (long long)m.x, (long long)m.y, (long long)m.z,
                            (long long)c.half_extents_mm.x, (long long)c.half_extents_mm.y,
                            (long long)c.half_extents_mm.z);
            }
        for (const auto idx : cache.nearby_solid_ent_idx) {
            const auto& o = solid_ents_snap[idx];
            const Vec3Mm m{o.pos_mm.x - at.x, o.pos_mm.y - at.y, o.pos_mm.z - at.z};
            if (o.id == e.id || std::max(std::llabs(m.x), std::llabs(m.z)) > 3500) continue;
            std::printf("TRACE entity kind %d at (%lld,%lld,%lld) radius %lld half height %lld\n", (int)o.kind,
                        (long long)m.x, (long long)m.y, (long long)m.z, (long long)o.radius_mm, (long long)o.half_h_mm);
        }
        for (const auto idx : cache.nearby_talus_idx) {
            const auto& o = talus_snap[idx];
            const Vec3Mm m{o.pos_mm.x - at.x, o.pos_mm.y - at.y, o.pos_mm.z - at.z};
            if (std::max(std::llabs(m.x), std::llabs(m.z)) > 3500) continue;
            std::printf("TRACE talus at (%lld,%lld,%lld) radius %lld\n", (long long)m.x, (long long)m.y,
                        (long long)m.z, (long long)o.radius_mm);
        }
        for (const auto idx : cache.nearby_shoring_idx) {
            const auto& o = shoring_snap[idx];
            const Vec3Mm m{o.base_mm.x - at.x, o.base_mm.y - at.y, o.base_mm.z - at.z};
            if (std::max(std::llabs(m.x), std::llabs(m.z)) > 3500) continue;
            std::printf("TRACE shoring at (%lld,%lld,%lld)\n", (long long)m.x, (long long)m.y, (long long)m.z);
        }
        for (const auto idx : cache.nearby_prop_idx) {
            const auto& o = phys_props_snap[idx];
            const Vec3Mm m{o.body.pos_mm.x - at.x, o.body.pos_mm.y - at.y, o.body.pos_mm.z - at.z};
            if (std::max(std::llabs(m.x), std::llabs(m.z)) > 3500) continue;
            std::printf("TRACE prop at (%lld,%lld,%lld) half (%lld,%lld,%lld)\n", (long long)m.x, (long long)m.y,
                        (long long)m.z, (long long)o.body.half_extents_mm.x, (long long)o.body.half_extents_mm.y,
                        (long long)o.body.half_extents_mm.z);
        }
    };
    auto trace_way = [&](const char* what, const WorldInteractiveEntity& e, const std::vector<Vec3Mm>& way) {
        std::string out;
        for (const Vec3Mm& p : way)
            out += " (" + std::to_string(p.x - e.pos_mm.x) + "," + std::to_string(p.y - e.pos_mm.y) + "," +
                   std::to_string(p.z - e.pos_mm.z) + ")";
        std::printf("TRACE %s, %d points:%s\n", what, (int)way.size(), out.substr(0, 420).c_str());
    };

    // Helper: a way over the walkable tiles (§12.3.1), or where those have none, A* local 3D path planner +
    // line-of-sight string-pulling in exact integer mm. `feet_goal_mm`: the goal at its own height, for the tiles
    auto plan_smooth_entity_path = [&](WorldInteractiveEntity& e, Vec3Mm goal_mm, Vec3Mm feet_goal_mm,
                                       const ChunkPlan& home_p) {
        e.nav_waypoints_mm.clear();
        e.nav_wp_idx = 0;
        e.nav_on_tiles = false;
        e.nav_goal_mm = feet_goal_mm;

        const Vec3Mm s_mm{e.pos_mm.x, e.pos_mm.y + 720LL, e.pos_mm.z};
        const Vec3Mm g_mm{goal_mm.x, goal_mm.y + 720LL, goal_mm.z};

        const float shaft_keepout_r = home_p.down_shaft_r + 1.25f;
        auto in_down_shaft_keepout = [&](Vec3Mm pos_mm) noexcept -> bool {
            if (!home_p.portal_down) return false;
            const auto hp = mm_to_chunk_local_f(pos_mm, home_p.coord);
            const float sdx = hp[0] - home_p.down_shaft_lx;
            if (std::fabs(sdx) >= shaft_keepout_r) return false;
            const float sdz = hp[2] - home_p.down_shaft_lz;
            if (std::fabs(sdz) >= shaft_keepout_r) return false;
            return det_hypot_f(sdx, sdz) < shaft_keepout_r;
        };
        auto sdf_fn = [&](Vec3Mm pos_mm) -> std::int64_t {
            if (in_down_shaft_keepout(pos_mm)) return -600LL;
            return fast_collision_sdf_mm_thresh(pos_mm, 0.21, e.id);
        };
        auto sign_sdf_fn = [&](Vec3Mm pos_mm) -> std::int64_t {
            if (in_down_shaft_keepout(pos_mm)) return -600LL;
            return fast_collision_sdf_mm_sign(pos_mm, e.id);
        };

        const std::uint16_t cap = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                                  static_cast<std::uint16_t>(world::TraversalCapability::Crawl) |
                                  ((e.kind == InteractiveKind::HostilePredator)
                                       ? static_cast<std::uint16_t>(world::TraversalCapability::Climb)
                                       : std::uint16_t{0u});
        const std::int64_t wy_mm = home_p.has_water ? effective_chunk_water_mm(home_p) : -1'000'000'000LL;
        const ChunkCoord3D s_chunk{floor_div(s_mm.x, kChunkExtentMm), floor_div(s_mm.y, kChunkExtentMm),
                                   floor_div(s_mm.z, kChunkExtentMm)};
        const ChunkCoord3D g_chunk{floor_div(g_mm.x, kChunkExtentMm), floor_div(g_mm.y, kChunkExtentMm),
                                   floor_div(g_mm.z, kChunkExtentMm)};
        auto resident_fn = [&](ChunkCoord3D cc) -> bool {
            return std::binary_search(resident_chunks_snap.begin(), resident_chunks_snap.end(), cc);
        };
        std::vector<ChunkCoord3D> corridor{s_chunk};
        if (!(s_chunk == g_chunk)) {
            navigation::HierNavQuery q{};
            q.start = s_chunk;
            q.goal = g_chunk;
            q.capability_mask = cap;
            q.search_radius_chunks = 4;
            q.allowed = resident_fn;
            q.unknown_portal = [&](ChunkCoord3D from, int axis, int dir) {
                return planned_portal_mask(from, axis, dir);
            };
            const auto macro = route_graph_.find_path(q);
            if (macro.found)
                corridor = macro.chunks;
            else
                corridor.push_back(g_chunk);
        }
        const auto go_over_tiles = [&] {
            // The passages between chunks are a guess, so chunks of the route may lie beyond those that get tiles.
            for (const ChunkCoord3D c : corridor)
                want_walk_tile(c);
            if (g_trace_left > 0 && e.id == g_trace_walker) {
                const auto here = origin_chunk();
                std::printf("TRACE tiles of the route at step %llu, here (%d,%d,%d):", (unsigned long long)senses_step_, (int)here.x, (int)here.y, (int)here.z);
                std::vector<ChunkCoord3D> all = corridor;
                all.push_back(s_chunk);
                all.push_back(g_chunk);
                for (const ChunkCoord3D c : all)
                    std::printf(" (%d,%d,%d)%s%s", (int)c.x, (int)c.y, (int)c.z, walk_residents_.contains(c) ? "joined" : "-", walk_wanted_.contains(c) ? "wanted" : "");
                std::printf(" wanted %d joined %d lane %s due %llu\n", (int)walk_wanted_.size(), (int)walk_residents_.size(),
                            walk_lanes_[0].task ? "busy" : "free", walk_lanes_[0].task ? (unsigned long long)walk_lanes_[0].task->due_step : 0ull);
            }
            if (!walk_residents_.contains(s_chunk) || !walk_residents_.contains(g_chunk)) return false;
            navigation::WalkQuery q;
            q.start_mm = e.pos_mm;
            q.goal_mm = feet_goal_mm;
            q.may_crawl = false;
            q.gate_open = gate_lets_through;
            q.room = [&](Vec3Mm feet_mm) { return has_room(feet_mm, e.id); };
            auto way = walk_mesh_.find_way(q);
            if (g_trace_left > 0 && e.id == g_trace_walker) {
                trace_way(way.found ? "tiles: found" : "tiles: NOT found", e, way.feet_mm);
                q.room = nullptr;
                trace_way("tiles without things", e, walk_mesh_.find_way(q).feet_mm);
            }
            if (!way.found) return false;
            e.nav_on_tiles = true;
            e.nav_waypoints_mm = std::move(way.feet_mm);
            return true;
        };
        const bool off_tiles = e.nav_off_tiles_s > 0.0f;
        if (walk_tiles_on_ && !off_tiles && go_over_tiles()) return;
        auto astar = navigation::NavigationRuntime::find_local_path_3d(s_mm, g_mm, cap, sdf_fn, wy_mm, 280u,
                                                                       resident_fn, &corridor, 0, sign_sdf_fn);
        if (!astar.found && corridor.size() >= 3u && corridor[1].y == s_chunk.y) {
            // The goal is too far for one local search: go to the passage into the next chunk of the route first.
            const auto sp = ensure_plan(s_chunk.x, s_chunk.y, s_chunk.z);
            const std::int64_t step_x = corridor[1].x - s_chunk.x;
            const std::int64_t step_z = corridor[1].z - s_chunk.z;
            constexpr float kBeyondM = 0.5f;
            float px = (step_x > 0) ? (kChunkM + kBeyondM) : -kBeyondM;
            float pz = (step_x > 0) ? sp->portal_e_u : sp->portal_w_u;
            if (step_z != 0) {
                px = (step_z > 0) ? sp->portal_s_u : sp->portal_n_u;
                pz = (step_z > 0) ? (kChunkM + kBeyondM) : -kBeyondM;
            }
            goal_mm = chunk_local_f_to_mm(s_chunk, px, sp->floor_ly, pz);
            astar = navigation::NavigationRuntime::find_local_path_3d(
                s_mm, Vec3Mm{goal_mm.x, goal_mm.y + 720LL, goal_mm.z}, cap, sdf_fn, wy_mm, 280u, resident_fn, &corridor,
                0, sign_sdf_fn);
        }

        if (g_trace_left > 0 && e.id == g_trace_walker) {
            trace_way(astar.found ? "local: found" : "local: NOT found", e, astar.waypoints_mm);
        }
        // A search that ends early gives the way to the nearest place it reached, so that the next one starts there.
        if (astar.waypoints_mm.size() >= 2u) {
            std::vector<Vec3Mm> raw;
            raw.reserve(astar.waypoints_mm.size() + 1u);
            for (const auto& w : astar.waypoints_mm) {
                raw.push_back(Vec3Mm{w.x, w.y - 720LL, w.z});
            }
            if (astar.found) {
                raw.back().x = goal_mm.x;
                raw.back().z = goal_mm.z;
            }

            std::size_t cur_i = 0;
            while (cur_i + 1 < raw.size()) {
                std::size_t fur = cur_i + 1;
                const std::size_t max_test = std::min(raw.size() - 1u, cur_i + 6u);
                for (std::size_t test_i = max_test; test_i >= cur_i + 2u; --test_i) {
                    bool clear = true;
                    for (int k = 1; k <= 4; ++k) {
                        const double t = static_cast<double>(k) * 0.2;
                        const Vec3Mm sp_mm{raw[cur_i].x + static_cast<std::int64_t>(std::llround(
                                                              static_cast<double>(raw[test_i].x - raw[cur_i].x) * t)),
                                           raw[cur_i].y +
                                               static_cast<std::int64_t>(std::llround(
                                                   static_cast<double>(raw[test_i].y - raw[cur_i].y) * t)) +
                                               720LL,
                                           raw[cur_i].z + static_cast<std::int64_t>(std::llround(
                                                              static_cast<double>(raw[test_i].z - raw[cur_i].z) * t))};
                        if (home_p.portal_down) {
                            const auto hp = mm_to_chunk_local_f(sp_mm, home_p.coord);
                            if (det_hypot_f(hp[0] - home_p.down_shaft_lx, hp[2] - home_p.down_shaft_lz) <
                                home_p.down_shaft_r + 1.25f) {
                                clear = false;
                                break;
                            }
                        }
                        if (static_cast<float>(fast_collision_sdf_mm_thresh(sp_mm, 0.41, e.id)) * 0.001f < 0.40f) {
                            clear = false;
                            break;
                        }
                    }
                    if (clear) {
                        fur = test_i;
                        break;
                    }
                }
                e.nav_waypoints_mm.push_back(raw[fur]);
                cur_i = fur;
            }
        } else if (astar.found || !walk_tiles_on_) {
            e.nav_waypoints_mm.push_back(goal_mm);
        } else if (off_tiles) {
            go_over_tiles();
        }
    };

    // Without a way to one place where it goes about, a creature tries the next one.
    auto try_another_goal_soon = [](WorldInteractiveEntity& e) {
        if (!e.nav_waypoints_mm.empty()) return;
        e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
        e.nav_repath_timer_s = 1.0f;
    };

    // The highest top of a thing that never moves, at a place where feet are, if they can stand or step on it
    auto solid_top_mm = [&](Vec3Mm feet_mm) -> std::optional<std::int64_t> {
        constexpr std::int64_t kStepUpMm = 500, kStepDownMm = 1'550;
        std::optional<std::int64_t> top;
        for (const auto& pg : get_terrain_cache(chunk_at(feet_mm)).accel->prop_groups) {
            const Vec3Mm rel{feet_mm.x - pg.origin_mm.x, feet_mm.y - pg.origin_mm.y, feet_mm.z - pg.origin_mm.z};
            const AabbMm& b = pg.tight_bounds_mm;
            if (rel.x < b.min.x || rel.x > b.max.x || rel.z < b.min.z || rel.z > b.max.z) continue;
            for (const SolidColliderMm& c : pg.colliders) {
                if (c.is_gate) continue;
                const std::int64_t dx_mm = std::llabs(rel.x - c.local_mm.x), dz_mm = std::llabs(rel.z - c.local_mm.z);
                const std::int64_t r = c.half_extents_mm.x;
                std::int64_t up = c.half_extents_mm.y;
                if (c.shape == ColliderShape::Box) {
                    if (dx_mm > r || dz_mm > c.half_extents_mm.z) continue;
                } else {
                    const std::int64_t left = r * r - dx_mm * dx_mm - dz_mm * dz_mm;
                    if (dx_mm > r || left < 0) continue;
                    if (c.shape == ColliderShape::Sphere)
                        up = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(left)));
                }
                const std::int64_t y = c.local_mm.y + up;
                if (y > rel.y + kStepUpMm || y < rel.y - kStepDownMm) continue;
                top = std::max(top.value_or(INT64_MIN), pg.origin_mm.y + y);
            }
        }
        return top;
    };

    // Helper: the speed along the way. False when there is no way, or in the step in which it ends or is given up
    float followed_s = 0.0f; // Until this step
    auto follow_way = [&](WorldInteractiveEntity& e, float speed, float reach_m, float& vx, float& vz) {
        constexpr float kCornerM = 0.40f;    // On tiles a corner is passed close by,
        constexpr float kAtCornerM = 0.15f;  // closer when the straight way from here to the next one is not free,
        constexpr float kPastM = 1.0f;       // or was passed in a wider bend.
        constexpr float kLookAgainS = 0.60f; // One that comes no farther in so long
        constexpr double kFartherMm = 300.0; // than this looks for another way, and the second time in a row, or the
        constexpr float kOffTilesS = 3.0f;   // third time in five, gives up its goal and leaves the tiles for so long.
        const std::size_t i = e.nav_wp_idx, n = e.nav_waypoints_mm.size();
        if (i >= n) return false;
        const Vec3Mm wp = e.nav_waypoints_mm[i];
        const float wdx = static_cast<float>(wp.x - e.pos_mm.x) * 0.001f;
        const float wdz = static_cast<float>(wp.z - e.pos_mm.z) * 0.001f;
        const float wd = det_hypot_f(wdx, wdz);
        const bool corner = e.nav_on_tiles && i + 1u < n;
        bool there = wd < (corner ? kCornerM : reach_m);
        if (corner && there && wd >= kAtCornerM) {
            const Vec3Mm next = e.nav_waypoints_mm[i + 1u];
            const Vec3Mm by{next.x - e.pos_mm.x, next.y - e.pos_mm.y, next.z - e.pos_mm.z};
            const std::int64_t parts = std::max({std::llabs(by.x), std::llabs(by.z), 750LL}) / 250LL;
            for (std::int64_t k = 1; k <= 3 && there; ++k) {
                there = has_room(
                    {e.pos_mm.x + by.x * k / parts, e.pos_mm.y + by.y * k / parts, e.pos_mm.z + by.z * k / parts},
                    e.id);
            }
        }
        if (corner && i > 0u && !there && wd < kPastM) {
            const Vec3Mm from = e.nav_waypoints_mm[i - 1u];
            there = wdx * static_cast<float>(wp.x - from.x) + wdz * static_cast<float>(wp.z - from.z) < 0.0f;
        }
        if (there) {
            e.nav_follow_s = followed_s;
            return ++e.nav_wp_idx < n;
        }
        vx = (wdx / wd) * speed;
        vz = (wdz / wd) * speed;
        if (followed_s <= 0.0f) e.nav_from_mm = e.pos_mm;
        e.nav_follow_s = followed_s + dt;
        if (e.nav_follow_s >= kLookAgainS) {
            const Vec3Mm by{e.pos_mm.x - e.nav_from_mm.x, 0, e.pos_mm.z - e.nav_from_mm.z};
            if (static_cast<double>(by.x * by.x + by.z * by.z) >= kFartherMm * kFartherMm) {
                if (e.nav_stuck > 0u) --e.nav_stuck;
            } else if (e.nav_on_tiles) {
                e.nav_stuck = static_cast<std::uint8_t>(e.nav_stuck + 2u);
                e.nav_repath_timer_s = 0.0f;
            }
            e.nav_follow_s = 0.0f;
            if (e.nav_stuck >= 4u) {
                e.nav_off_tiles_s = kOffTilesS;
                e.nav_stuck = 0;
                return false;
            }
        }
        return true;
    };

    // Helper: Smooth inertial steering + collision-SDF obstacle sliding + drop-shaft keepout + floor grounding
    auto steer_and_ground_walker = [&](WorldInteractiveEntity& e, float wish_vx, float wish_vz, float accel,
                                       float max_turn_rate, float desired_yaw, bool force_desired_yaw, float gait_freq,
                                       const ChunkPlan& home_p) {
        if (home_p.portal_down) {
            const auto hp = mm_to_chunk_local_f(e.pos_mm, home_p.coord);
            const float sdx = hp[0] - home_p.down_shaft_lx;
            const float sdz = hp[2] - home_p.down_shaft_lz;
            const float sd = det_hypot_f(sdx, sdz);
            const float safe_r = home_p.down_shaft_r + (e.nav_on_tiles ? 0.0f : 1.55f); // Tiles end at the hole
            if (sd < safe_r && sd > 1e-3f) {
                const float push = (safe_r - sd) * 3.8f;
                wish_vx += (sdx / sd) * push;
                wish_vz += (sdz / sd) * push;
            }
        }

        e.vx += (wish_vx - e.vx) * std::min(1.0f, dt * accel);
        e.vz += (wish_vz - e.vz) * std::min(1.0f, dt * accel);

        const auto olp = mm_to_chunk_local_f(e.pos_mm, cur_origin);
        float lx = olp[0] + e.vx * dt;
        float ly = olp[1];
        float lz = olp[2] + e.vz * dt;

        const bool tr = g_trace_left > 0 && e.id == g_trace_walker;
        if (tr) {
            if (g_trace_left % 100 == 0) trace_place(e);
            --g_trace_left;
            std::printf("TRACE at (%lld,%lld,%lld) wish (%.2f,%.2f) v (%.2f,%.2f) tiles %d point %d/%d stuck %d off %.2f "
                        "follow %.2f again %.2f",
                        (long long)e.pos_mm.x, (long long)e.pos_mm.y, (long long)e.pos_mm.z, (double)wish_vx,
                        (double)wish_vz, (double)e.vx, (double)e.vz, (int)e.nav_on_tiles, (int)e.nav_wp_idx,
                        (int)e.nav_waypoints_mm.size(), (int)e.nav_stuck, (double)e.nav_off_tiles_s,
                        (double)e.nav_follow_s, (double)e.nav_repath_timer_s);
        }
        const float col_y = walk_tiles_on_ ? static_cast<float>(kChestMm) * 0.001f : 0.72f;
        for (int iter = 0; iter < 2; ++iter) {
            const float d_w = walker_distance_m(chunk_local_f_to_mm(cur_origin, lx, ly + col_y, lz), e.id);
            if (d_w >= walker_room_m) break;
            const auto n = fast_local_collision_grad(lx, ly + col_y, lz, e.id, walker_rock_mm);
            const float nh = det_hypot_f(n[0], n[2]);
            if (nh <= 1e-3f) break;
            const float nx = n[0] / nh, nz = n[2] / nh;
            const float pen = std::min(walker_room_m - d_w, 3.0f * dt);
            if (tr) std::printf(" [d %.2f n (%.2f,%.2f,%.2f)]", (double)d_w, (double)n[0], (double)n[1], (double)n[2]);
            lx += nx * pen;
            lz += nz * pen;
            const float vn = e.vx * nx + e.vz * nz;
            if (vn < 0.0f) {
                e.vx -= nx * vn;
                e.vz -= nz * vn;
            }
        }

        float target_ly =
            static_cast<float>((home_p.coord.y - cur_origin.y) * kChunkExtentMm) * 0.001f + home_p.floor_ly;
        if (e.nav_on_tiles && !e.nav_waypoints_mm.empty()) {
            const Vec3Mm to = e.nav_waypoints_mm[std::min(e.nav_wp_idx, e.nav_waypoints_mm.size() - 1u)];
            target_ly = static_cast<float>(to.y - cur_origin.y * kChunkExtentMm) * 0.001f;
        }
        // Require a genuine air -> solid (prev_d > 0 && cur_d <= 0) floor transition so walkers
        // never snap UP into low ceilings, overhangs, or stalactites.
        {
            const float y_hi = ly + 0.15f;
            const float y_lo = ly - 0.15f;
            const Vec3Mm p_hi = chunk_local_f_to_mm(cur_origin, lx, y_hi, lz);
            const Vec3Mm p_lo = chunk_local_f_to_mm(cur_origin, lx, y_lo, lz);
            bool hi_exact = false, lo_exact = false;
            const float d_hi_s = fast_terrain_sdf_sign_or_exact_m(p_hi, hi_exact);
            const float d_lo_s = (d_hi_s > 0.0f) ? fast_terrain_sdf_sign_or_exact_m(p_lo, lo_exact) : 1.0f;
            if (d_hi_s > 0.0f && d_lo_s <= 0.0f) {
                // Grounded fast path: floor crossing is bracketed within [ly - 0.15, ly + 0.15].
                float prev_d = d_hi_s;
                bool prev_exact = hi_exact;
                Vec3Mm prev_p = p_hi;
                for (int step = 1; step <= 3; ++step) {
                    const float y_p = y_hi - static_cast<float>(step) * 0.10f;
                    const Vec3Mm cur_p = (step == 3) ? p_lo : chunk_local_f_to_mm(cur_origin, lx, y_p, lz);
                    bool cur_exact = lo_exact;
                    const float cur_d = (step == 3) ? d_lo_s : fast_terrain_sdf_sign_or_exact_m(cur_p, cur_exact);
                    if (prev_d > 0.0f && cur_d <= 0.0f) {
                        const float exact_prev = prev_exact ? prev_d : fast_terrain_sdf_m(prev_p);
                        const float exact_cur = cur_exact ? cur_d : fast_terrain_sdf_m(cur_p);
                        const float span = exact_prev - exact_cur;
                        const float frac = (span > 0.0f) ? (-exact_cur / span) : 0.5f;
                        target_ly = y_p + frac * 0.10f;
                        break;
                    }
                    prev_d = cur_d;
                    prev_exact = cur_exact;
                    prev_p = cur_p;
                }
            } else {
                const float y_top = ly + 1.15f;
                const float y_bot = ly - 1.55f;
                Vec3Mm prev_p = chunk_local_f_to_mm(cur_origin, lx, y_top, lz);
                bool prev_exact = false;
                float prev_d = fast_terrain_sdf_sign_or_exact_m(prev_p, prev_exact);
                for (int step = 1; step <= 27; ++step) {
                    const float y_p = y_top - static_cast<float>(step) * 0.10f;
                    if (y_p < y_bot) break;
                    const Vec3Mm cur_p = chunk_local_f_to_mm(cur_origin, lx, y_p, lz);
                    bool cur_exact = false;
                    const float cur_d = fast_terrain_sdf_sign_or_exact_m(cur_p, cur_exact);
                    if (prev_d > 0.0f && cur_d <= 0.0f) {
                        const float exact_prev = prev_exact ? prev_d : fast_terrain_sdf_m(prev_p);
                        const float exact_cur = cur_exact ? cur_d : fast_terrain_sdf_m(cur_p);
                        const float span = exact_prev - exact_cur;
                        const float frac = (span > 0.0f) ? (-exact_cur / span) : 0.5f;
                        target_ly = y_p + frac * 0.10f;
                        break;
                    }
                    prev_p = cur_p;
                    prev_exact = cur_exact;
                    prev_d = cur_d;
                }
            }
        }
        if (walk_tiles_on_) {
            // On top of things too
            const auto top = solid_top_mm(chunk_local_f_to_mm(cur_origin, lx, ly, lz));
            if (top) target_ly = std::max(target_ly, static_cast<float>(*top - cur_origin.y * kChunkExtentMm) * 0.001f);
        }
        if (home_p.has_water) {
            const float eff_wy_rel =
                static_cast<float>(effective_chunk_water_mm(home_p) - cur_origin.y * kChunkExtentMm) * 0.001f;
            const float in_water_m =
                e.nav_on_tiles ? static_cast<float>(navigation::kWalkProfile.shallow_water_mm) * 0.001f : 0.15f;
            target_ly = std::max(target_ly, eff_wy_rel - in_water_m);
        }
        ly += std::clamp(target_ly - ly, -4.5f * dt, 4.5f * dt);

        e.pos_mm = chunk_local_f_to_mm(cur_origin, lx, ly, lz);
        if (tr) std::printf(" ground %.2f\n", (double)(target_ly - ly));

        const float horiz_spd = det_hypot_f(e.vx, e.vz);
        float tgt_yaw = e.yaw;
        if (force_desired_yaw) {
            tgt_yaw = desired_yaw;
        } else if (horiz_spd > 0.08f) {
            tgt_yaw = det_atan2_f(e.vx, -e.vz);
        }
        const float yaw_diff = wrap_angle_pi(tgt_yaw - e.yaw);
        e.yaw = wrap_angle_pi(e.yaw + std::clamp(yaw_diff, -max_turn_rate * dt, max_turn_rate * dt));

        if (horiz_spd > 0.07f) {
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + horiz_spd * dt * gait_freq);
        } else {
            e.walk_cycle_phase -= det_sin_f(e.walk_cycle_phase) * std::min(1.0f, dt * 8.5f);
        }
    };

    // Match visible_entities active radius (r <= 1, 3x3x3 chunks around player) and stagger outer un-alerted patrol
    // A* solves deterministically so step 0 never causes a thundering-herd stall on High/Ultra tiers.
    constexpr std::uint32_t kMaxOuterPatrolPathsPerTick = 4u;
    std::uint32_t outer_patrol_paths_used = 0u;
    bool volume_route_used = false; // At most one route through water or air per step

    // Fish, salamanders and bats: to a place near home, straight where the way is clear, otherwise by a route through
    // water or air (ALG-NAV-VOLUME-SPARSE3D-v3)
    auto step_swimmer_or_flyer = [&](WorldInteractiveEntity& e, const ChunkPlan& home_p, float speed) {
        using TC = world::TraversalCapability;
        constexpr std::int64_t kBodyMm = 180;         // Distance to the rock that the body keeps
        constexpr std::int64_t kPlaceMm = 220;        // The same for a place to stay at
        constexpr std::int64_t kBelowSurfaceMm = 200; // So much water a fish keeps above itself
        constexpr std::int64_t kRouteDepthMm = 260;   // The same for the middle of a route's cells
        constexpr std::size_t kMaxRouteCells = 512;   // Nodes one route may take from its open list
        constexpr std::int64_t kSdfSteepness = 2;     // The world's distances are approximate
        const bool swims = e.subtype != 4u;
        const std::int64_t water_mm = home_p.has_water ? effective_chunk_water_mm(home_p) : -1'000'000'000LL;
        auto distance_ray = [&](Vec3Mm p) -> std::int64_t { return fast_collision_sdf_mm_thresh(p, 0.23, e.id); };
        auto in_medium = [&](Vec3Mm p) {
            const ChunkCoord3D cc{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm),
                                  floor_div(p.z, kChunkExtentMm)};
            return cc == e.home_chunk && (swims ? (p.y <= water_mm - kBelowSurfaceMm) : (p.y > water_mm + kBodyMm));
        };
        // The plan places animals without looking at the rock. Before its first move, one that has no room there goes
        // to the nearest place that has; without such a place within 4 m it is left out.
        if (e.patrol_idx == 0u && e.pos_mm == e.base_mm &&
            (!in_medium(e.base_mm) || distance_ray(e.base_mm) < kPlaceMm)) {
            static constexpr std::array<std::array<std::int64_t, 2>, 8> kSides = {
                {{500, 0}, {354, 354}, {0, 500}, {-354, 354}, {-500, 0}, {-354, -354}, {0, -500}, {354, -354}}};
            bool placed = false;
            for (std::int64_t ring = 0; ring <= 8 && !placed; ++ring) {
                for (std::size_t side = 0; side < kSides.size() && !placed; ++side) {
                    for (const std::int64_t rise : {0LL, -150LL, -400LL, 400LL}) {
                        const Vec3Mm at{e.base_mm.x + ring * kSides[side][0], e.base_mm.y + rise,
                                        e.base_mm.z + ring * kSides[side][1]};
                        if (!in_medium(at) || distance_ray(at) < kPlaceMm) continue;
                        e.pos_mm = e.base_mm = at;
                        placed = true;
                        break;
                    }
                }
            }
            if (!placed) {
                e.active = false;
                return;
            }
        }
        auto way_is_clear = [&](Vec3Mm to) {
            const Vec3Mm by{to.x - e.pos_mm.x, to.y - e.pos_mm.y, to.z - e.pos_mm.z};
            const std::int64_t parts = std::max({std::llabs(by.x), std::llabs(by.y), std::llabs(by.z)}) / 200LL + 1LL;
            for (std::int64_t k = 1; k <= parts; ++k) {
                const Vec3Mm on{e.pos_mm.x + by.x * k / parts, e.pos_mm.y + by.y * k / parts,
                                e.pos_mm.z + by.z * k / parts};
                if (!in_medium(on) || distance_ray(on) < kBodyMm) return false;
            }
            return true;
        };
        e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
        const bool room_joined =
            std::binary_search(resident_chunks_snap.begin(), resident_chunks_snap.end(), e.home_chunk);
        if (e.nav_repath_timer_s <= 0.0f && !volume_route_used && room_joined) {
            e.nav_waypoints_mm.clear();
            e.nav_wp_idx = 0;
            e.nav_repath_timer_s = 1.0f;
            // Places around home, a golden angle apart, so that following ones lie on different sides
            for (int tries = 0; tries < 4 && e.nav_waypoints_mm.empty(); ++tries) {
                ++e.patrol_idx;
                const float turn = 2.399963f * static_cast<float>(e.patrol_idx) + static_cast<float>(e.id.lo & 7u);
                const float reach = (swims ? 1.8f : 3.0f) + 0.8f * static_cast<float>(e.patrol_idx % 5u);
                const std::int64_t rise = swims ? -100LL * static_cast<std::int64_t>(e.patrol_idx % 3u)
                                                : 350LL * (static_cast<std::int64_t>(e.patrol_idx % 5u) - 2LL);
                const Vec3Mm goal{e.base_mm.x + std::llround(static_cast<double>(det_cos_f(turn) * reach) * 1000.0),
                                  swims ? std::min(e.base_mm.y + rise, water_mm - kRouteDepthMm) : (e.base_mm.y + rise),
                                  e.base_mm.z + std::llround(static_cast<double>(det_sin_f(turn) * reach) * 1000.0)};
                if (!in_medium(goal) || distance_ray(goal) < kPlaceMm) continue;
                if (way_is_clear(goal)) {
                    e.nav_waypoints_mm.push_back(goal);
                    e.nav_repath_timer_s = 9.0f;
                    break;
                }
                volume_route_used = true;
                const auto caps = static_cast<std::uint16_t>(
                    swims ? (static_cast<unsigned>(TC::Swim) | static_cast<unsigned>(TC::Dive))
                          : static_cast<unsigned>(TC::Fly));
                // The cell that holds the start must lie in the water, not only the start itself
                const Vec3Mm from{e.pos_mm.x, swims ? std::min(e.pos_mm.y, water_mm - kRouteDepthMm) : e.pos_mm.y,
                                  e.pos_mm.z};
                auto route = navigation::NavigationRuntime::find_local_path_3d(
                    from, goal, caps, [&](Vec3Mm p) { return fast_collision_sdf_mm(p, e.id); }, water_mm,
                    kMaxRouteCells, [&](ChunkCoord3D cc) { return cc == e.home_chunk; }, nullptr, kSdfSteepness,
                    [&](Vec3Mm p) { return fast_collision_sdf_mm_thresh(p, 0.11, e.id); });
                if (route.found) {
                    e.nav_waypoints_mm = std::move(route.waypoints_mm);
                    e.nav_repath_timer_s = 9.0f;
                }
                break; // One search, whatever it finds
            }
        }

        std::array<float, 3> wish{};
        if (e.nav_wp_idx < e.nav_waypoints_mm.size()) {
            Vec3Mm wp = e.nav_waypoints_mm[e.nav_wp_idx];
            if (swims) wp.y = std::min(wp.y, water_mm - kBelowSurfaceMm);
            const float wx = static_cast<float>(wp.x - e.pos_mm.x) * 0.001f;
            const float wy = static_cast<float>(wp.y - e.pos_mm.y) * 0.001f;
            const float wz = static_cast<float>(wp.z - e.pos_mm.z) * 0.001f;
            const float wd = std::sqrt(wx * wx + wy * wy + wz * wz);
            if (wd < 0.25f) {
                if (++e.nav_wp_idx == e.nav_waypoints_mm.size()) { // Arrived: rest for one to three seconds
                    e.nav_waypoints_mm.clear();
                    e.nav_wp_idx = 0;
                    e.nav_repath_timer_s = 1.0f + 0.25f * static_cast<float>(e.id.lo & 7u);
                }
            } else {
                wish = {wx / wd * speed, wy / wd * speed, wz / wd * speed};
            }
        }
        if (!in_medium(e.pos_mm)) wish = {0.0f, swims ? -speed : speed, 0.0f}; // The water has fallen or risen
        const float gain = std::min(1.0f, dt * 6.0f);
        e.vx += (wish[0] - e.vx) * gain;
        e.vy += (wish[1] - e.vy) * gain;
        e.vz += (wish[2] - e.vz) * gain;
        const Vec3Mm next{e.pos_mm.x + std::llround(static_cast<double>(e.vx * dt) * 1000.0),
                          e.pos_mm.y + std::llround(static_cast<double>(e.vy * dt) * 1000.0),
                          e.pos_mm.z + std::llround(static_cast<double>(e.vz * dt) * 1000.0)};
        // Never into rock or out of water. A body that starts too close to either may move away from it.
        const bool stationary_noop = (next == e.pos_mm && e.vx == 0.0f && e.vy == 0.0f && e.vz == 0.0f &&
                                      e.nav_waypoints_mm.empty() && e.nav_wp_idx == 0u);
        if (!stationary_noop) {
            const std::int64_t room = distance_ray(next);
            const bool fits = room >= kBodyMm || (room > 0 && (next == e.pos_mm || room >= distance_ray(e.pos_mm)));
            const bool stays = in_medium(next) || (!in_medium(e.pos_mm) && (swims == (next.y < e.pos_mm.y)));
            if (fits && stays) {
                e.pos_mm = next;
            } else {
                e.vx = e.vy = e.vz = 0.0f;
                e.nav_waypoints_mm.clear();
                e.nav_wp_idx = 0;
            }
        }
        if (det_hypot_f(e.vx, e.vz) > 0.05f) {
            const float diff = wrap_angle_pi(det_atan2_f(e.vx, -e.vz) - e.yaw);
            e.yaw = wrap_angle_pi(e.yaw + std::clamp(diff, -5.2f * dt, 5.2f * dt));
        }
    };

    // What the creatures perceive of the player (§11.4): evidence, made anew in every step
    last_perception_ = {};
    StableId player_id{1ull, 1ull};
    if (attached_world_ != nullptr) {
        for (const auto& ent : attached_world_->E.entities) {
            if (ent.kind == world::EntityKind::Player) {
                player_id = ent.id;
                break;
            }
        }
    }
    const Vec3Mm player_body_mm{player_mm.x, player_mm.y - std::llround(static_cast<double>(ctrl.eye_height_m) * 500.0),
                                player_mm.z};
    auto head_of = [](const WorldInteractiveEntity& e) {
        return Vec3Mm{e.pos_mm.x, e.pos_mm.y + e.half_h_mm * 17 / 10, e.pos_mm.z};
    };
    // Local per-step ChunkPlan lookup with O(1) 3x3x3 ring indexing (avoids repeated cache_mtx_ locks inside loops).
    std::array<std::shared_ptr<const ChunkPlan>, 27> ring_plans{};
    std::vector<std::pair<ChunkCoord3D, std::shared_ptr<const ChunkPlan>>> extra_plans;
    auto plan_of = [&](ChunkCoord3D c) -> std::shared_ptr<const ChunkPlan> {
        const int slot = ring_slot_of(c);
        if (slot >= 0) {
            auto& entry = ring_plans[static_cast<std::size_t>(slot)];
            if (!entry) entry = ensure_plan(c.x, c.y, c.z);
            return entry;
        }
        for (const auto& [k, v] : extra_plans) {
            if (k == c) return v;
        }
        auto p = ensure_plan(c.x, c.y, c.z);
        extra_plans.emplace_back(c, p);
        return p;
    };

    // The light on the player: the own lamp and what the lamps, flares and glowing plants nearby add
    auto player_lit_mlx = [&]() -> std::int64_t {
        if (last_perception_.player_mlx >= 0) return last_perception_.player_mlx;
        std::vector<simulation::PointLight> lights;
        lights.reserve(128u);
        auto lamp = [&](StableId id, Vec3Mm at, std::int64_t above_mm, std::int64_t millicandela) {
            const Vec3Mm lp{at.x, at.y + above_mm, at.z};
            if (std::llabs(lp.x - player_body_mm.x) > 100'000LL || std::llabs(lp.y - player_body_mm.y) > 100'000LL ||
                std::llabs(lp.z - player_body_mm.z) > 100'000LL) {
                return;
            }
            lights.push_back({id, lp, millicandela});
        };
        for (const auto& l : ents_work) {
            if (!l.active) continue;
            if (l.kind == InteractiveKind::NpcExplorer) lamp(l.id, l.pos_mm, 1'150, 10'000);
            if (l.kind == InteractiveKind::HoistLift) lamp(l.id, l.pos_mm, 2'000, 10'000);
            if (l.kind == InteractiveKind::HarvestableFlora) lamp(l.id, l.pos_mm, 650, 300);
        }
        for (std::size_t i = 0; i < projs_copy.size(); ++i) {
            if (projs_copy[i].is_flare && projs_copy[i].life_s > 0.0f)
                lamp(StableId{2ull, i}, projs_copy[i].pos_mm, 180, 150'000);
        }
        for (std::size_t i = 0; i < phys_props_snap.size(); ++i) {
            const auto& pp = phys_props_snap[i];
            if (pp.active && pp.lit && pp.kind == PhysicsPropKind::HangingLantern)
                lamp(StableId{3ull, i}, pp.body.pos_mm, 0, 10'000);
        }
        for (const ChunkCoord3D rc : resident_chunks_snap) {
            if (std::max({std::llabs(rc.x - cur_origin.x), std::llabs(rc.y - cur_origin.y),
                          std::llabs(rc.z - cur_origin.z)}) > 1) {
                continue;
            }
            const auto room = plan_of(rc);
            for (std::size_t i = 0; i < room->lights.size(); ++i) {
                const auto& l = room->lights[i];
                lamp(StableId{4ull, i}, chunk_local_f_to_mm(rc, l.lx, l.ly, l.lz), 0, 15'000);
            }
        }
        last_perception_.player_mlx =
            (ctrl.lantern_lit ? simulation::kOwnLampMlx : 0) +
            simulation::illuminance_mlx(
                player_body_mm, lights, [&](Vec3Mm p) { return fast_collision_sdf_mm_for_ray(p); },
                last_perception_.work);
        return last_perception_.player_mlx;
    };
    auto see_player = [&](const WorldInteractiveEntity& e, bool blind) {
        simulation::VisionQuery q{};
        q.now = combat_now;
        q.target_id = player_id;
        q.eye_mm = head_of(e);
        q.target_mm = {player_mm, player_body_mm};
        q.target_mlx = blind ? 0 : player_lit_mlx();
        q.blind = blind;
        return simulation::perceive_by_sight(
            q, [&](Vec3Mm p) { return fast_collision_sdf_mm_for_ray(p, e.id); }, last_perception_.work);
    };
    // Sound goes through open air: straight, or from room to room around the bends. Rock lets nothing through.
    const simulation::DistanceMmFn rock_mm = [&](Vec3Mm p) -> std::int64_t { return fast_terrain_sdf_ray_mm(p); };
    auto gate_shut = [&](ChunkCoord3D c) {
        const auto it = gate_states_snap.find(c);
        return (it == gate_states_snap.end() || !it->second) && plan_of(c)->has_portcullis_gate;
    };
    std::vector<ChunkCoord3D> rooms_near; // The nearest first
    for (const ChunkCoord3D rc : resident_chunks_snap) {
        if (std::max({std::llabs(rc.x - cur_origin.x), std::llabs(rc.y - cur_origin.y),
                      std::llabs(rc.z - cur_origin.z)}) <= 1) {
            rooms_near.push_back(rc);
        }
    }
    auto steps_away = [&](ChunkCoord3D c) {
        return std::llabs(c.x - cur_origin.x) + std::llabs(c.y - cur_origin.y) + std::llabs(c.z - cur_origin.z);
    };
    std::stable_sort(rooms_near.begin(), rooms_near.end(),
                     [&](ChunkCoord3D a, ChunkCoord3D b) { return steps_away(a) < steps_away(b); });
    {
        // One room is measured per step: each one once, and again after it was dug or buried
        std::optional<ChunkCoord3D> next;
        std::uint64_t epoch = 0;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const ChunkCoord3D rc : rooms_near) {
                const auto ep = chunk_edit_epoch_.find(rc);
                epoch = (ep != chunk_edit_epoch_.end()) ? ep->second : 0ull;
                const auto it = sound_rooms_.find(rc);
                if (it != sound_rooms_.end() && it->second.edit_epoch == epoch) continue;
                next = rc;
                break;
            }
        }
        if (next) {
            SoundRoom room = measure_sound_room(*plan_of(*next), rock_mm, last_perception_.work);
            room.edit_epoch = epoch;
            std::lock_guard<std::mutex> lk(cache_mtx_);
            sound_rooms_[*next] = std::move(room);
            std::erase_if(sound_rooms_, [&](const auto& kv) {
                return std::max({std::llabs(kv.first.x - cur_origin.x), std::llabs(kv.first.y - cur_origin.y),
                                 std::llabs(kv.first.z - cur_origin.z)}) > 2;
            });
        }
    }
    auto room_of = [](Vec3Mm p) {
        return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm),
                            floor_div(p.z, kChunkExtentMm)};
    };
    std::vector<simulation::ShutGate> shut_gates;
    for (const ChunkCoord3D rc : rooms_near) {
        if (!gate_shut(rc)) continue;
        auto gate = gate_for_sound(*plan_of(rc));
        if (!gate) continue;
        const Vec3Mm room_mm = chunk_local_f_to_mm(rc, 0.0f, 0.0f, 0.0f);
        gate->at_mm = {gate->at_mm.x + room_mm.x, gate->at_mm.y + room_mm.y, gate->at_mm.z + room_mm.z};
        shut_gates.push_back(*gate);
    }
    // How the sound of this step spreads, worked out lazily only when a listener needs an indirect path
    bool net_spread_ready = false;
    auto sound_net = [&]() -> const SoundNet& {
        if (net_spread_ready) return cached_sound_net_;
        std::vector<CachedSoundNetKeyEntry> key;
        key.reserve(rooms_near.size());
        std::vector<ChunkCoord3D> sorted_near = rooms_near;
        std::sort(sorted_near.begin(), sorted_near.end());
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const ChunkCoord3D rc : sorted_near) {
                if (const auto it = sound_rooms_.find(rc); it != sound_rooms_.end()) {
                    key.push_back(CachedSoundNetKeyEntry{rc, it->second.edit_epoch, gate_shut(rc)});
                }
            }
            if (!has_cached_sound_net_ || !(cached_sound_net_macro_ == macro_snap) || key != cached_sound_net_key_) {
                std::map<ChunkCoord3D, SoundRoom> rooms;
                for (const auto& ke : key) {
                    if (const auto it = sound_rooms_.find(ke.chunk); it != sound_rooms_.end()) {
                        rooms.emplace(ke.chunk, it->second);
                    }
                }
                cached_sound_net_ = join_sound_rooms(rooms, gate_shut);
                cached_sound_net_key_ = std::move(key);
                cached_sound_net_macro_ = macro_snap;
                has_cached_sound_net_ = true;
            }
        }
        std::vector<simulation::SoundReach> around;
        if (const auto pit = cached_sound_net_.points.find(room_of(player_mm)); pit != cached_sound_net_.points.end()) {
            for (const int i : pit->second) {
                const Vec3Mm at = cached_sound_net_.field.point(i);
                if (simulation::clear_line(player_mm, at, rock_mm, last_perception_.work))
                    around.push_back({i, simulation::gates_between(player_mm, at, shut_gates) > 0});
            }
        }
        cached_sound_net_.field.spread(player_mm, around, last_perception_.work);
        net_spread_ready = true;
        return cached_sound_net_;
    };
    // Running water and wind in the room of the listener drown what is quieter (cached per 3x3x3 chunk)
    std::array<std::int32_t, 27> ring_noise_db{};
    ring_noise_db.fill(-1);
    auto noise_db = [&](ChunkCoord3D c, const ChunkPlan& room) -> std::int32_t {
        const int slot = ring_slot_of(c);
        if (slot >= 0 && ring_noise_db[static_cast<std::size_t>(slot)] >= 0) {
            return ring_noise_db[static_cast<std::size_t>(slot)];
        }
        std::int32_t db = (room.has_water && room.hydro.has_river_channel) ? 24 : 0;
        if (attached_world_ != nullptr) {
            const auto it = attached_world_->Psi.chunks.find(c);
            if (it != attached_world_->Psi.chunks.end()) {
                const auto quarter_mps = static_cast<std::uint32_t>(std::max(0.0f, it->second.wind_speed_mps * 4.0f));
                if (quarter_mps > 0u) db = std::max(db, 6 * (std::bit_width(quarter_mps) - 1));
            }
        }
        if (slot >= 0) ring_noise_db[static_cast<std::size_t>(slot)] = db;
        return db;
    };
    auto hear_player = [&](const WorldInteractiveEntity& e, const simulation::SoundBandsDb& sound,
                           std::int32_t threshold_db, bool web_step) -> std::optional<simulation::ObservationEvidence> {
        simulation::HearingQuery q{};
        q.now = combat_now;
        q.source_id = player_id;
        q.source_mm = player_mm;
        q.source_db = sound;
        q.ear_mm = head_of(e);
        q.threshold_db = threshold_db;
        const Vec3Mm way{q.source_mm.x - q.ear_mm.x, q.source_mm.y - q.ear_mm.y, q.source_mm.z - q.ear_mm.z};
        const auto away_mm = static_cast<std::int64_t>(
            isqrt64(static_cast<std::uint64_t>(way.x * way.x + way.y * way.y + way.z * way.z)));
        const bool on_web = web_step && away_mm <= simulation::kWebReachMm;
        const bool loud = simulation::sound_level_ddb(sound, {away_mm, 0, 0}) >= 10 * threshold_db;
        if (!on_web && !loud) return std::nullopt; // Too far even without anything in the way
        const ChunkCoord3D ear_room = room_of(q.ear_mm);
        const auto room = plan_of(ear_room);
        const std::int32_t r_noise = noise_db(ear_room, *room);
        const std::int32_t needed = 10 * std::max(q.threshold_db, r_noise);
        const bool loud_here = loud && (simulation::sound_level_ddb(sound, {away_mm, 0, 0}) >= needed);
        const bool web_here = on_web && !room->mycelial_webs.empty();
        if (!loud_here && !web_here) return std::nullopt;

        // Check straight line before spreading SoundField; share the line check between air hearing and mycelial web.
        std::optional<bool> straight_clear;
        auto check_straight_clear = [&]() -> bool {
            if (!straight_clear) {
                straight_clear = simulation::clear_line(q.source_mm, q.ear_mm, rock_mm, last_perception_.work);
            }
            return *straight_clear;
        };
        if (loud_here) {
            const simulation::SoundWay straight_gated{away_mm, 0,
                                                      simulation::gates_between(q.source_mm, q.ear_mm, shut_gates)};
            const std::int32_t direct = simulation::sound_level_ddb(q.source_db, straight_gated);
            if (direct >= needed && check_straight_clear()) {
                return simulation::ObservationEvidence{
                    q.now,       q.source_id, simulation::Sense::Hearing,
                    q.source_mm, true,        std::clamp((direct - needed) * 65'536 / 300, 1, 65'536)};
            }
        }
        const auto& found_net = sound_net();
        static const std::vector<int> kNoPoints;
        const auto here = found_net.points.find(ear_room);
        const auto& nearby = (here != found_net.points.end()) ? here->second : kNoPoints;
        if (loud_here) {
            q.noise_db = r_noise;
            q.shut_gates = shut_gates;
            if (auto heard = simulation::perceive_by_hearing_indirect(q, found_net.field, nearby, rock_mm,
                                                                      last_perception_.work)) {
                return heard;
            }
        }
        if (web_here) {
            if (check_straight_clear()) {
                return simulation::ObservationEvidence{
                    q.now,
                    q.source_id,
                    simulation::Sense::Hearing,
                    q.source_mm,
                    true,
                    static_cast<std::int32_t>(65'536 - 32'768 * away_mm / simulation::kWebReachMm)};
            }
            return simulation::perceive_by_web_indirect(q, found_net.field, nearby, rock_mm, last_perception_.work);
        }
        return std::nullopt;
    };
    // The room from which the wind brings the smell of the player (§11.4), in the middle of its floor
    auto smell_player = [&](const WorldInteractiveEntity& e) -> std::optional<simulation::ObservationEvidence> {
        if (attached_world_ == nullptr) return std::nullopt;
        const auto trace = simulation::trace_scent(*attached_world_, room_of(head_of(e)));
        if (!trace || !std::binary_search(resident_chunks_snap.begin(), resident_chunks_snap.end(), trace->upwind))
            return std::nullopt;
        const auto room = ensure_plan(trace->upwind.x, trace->upwind.y, trace->upwind.z);
        return simulation::ObservationEvidence{
            combat_now,
            trace->plume_id,
            simulation::Sense::Smell,
            chunk_local_f_to_mm(trace->upwind, room->hub_lx, room->floor_ly, room->hub_lz),
            false,
            trace->strength_q16};
    };
    // What a creature believes from now on is kept in the world (Kappa); only a change is recorded
    std::vector<std::pair<simulation::ObservationEvidence, simulation::RecordedCommand>> beliefs;
    auto believe = [&](const WorldInteractiveEntity& e, const simulation::ObservationEvidence& seen) {
        if (attached_world_ == nullptr) return;
        static constexpr std::array<const char*, 3> kClaims = {"player_seen", "player_heard", "player_smelled"};
        simulation::RecordedCommand cmd{};
        cmd.command_type = "creature_belief";
        cmd.arg0 = static_cast<std::int64_t>(e.id.hi);
        cmd.arg1 = static_cast<std::int64_t>(e.id.lo);
        cmd.arg2 = seen.confidence_q16;
        cmd.chunk = ChunkCoord3D{floor_div(seen.place_mm.x, kChunkExtentMm), floor_div(seen.place_mm.y, kChunkExtentMm),
                                 floor_div(seen.place_mm.z, kChunkExtentMm)};
        cmd.tag = kClaims[static_cast<std::size_t>(seen.sense)];
        const auto& known = attached_world_->Kappa.agent_knowledge;
        if (const auto it = known.find(e.id); it != known.end()) {
            for (const auto& b : it->second.beliefs) {
                if (b.subject_id == player_id && b.believed_chunk == cmd.chunk && b.claim == cmd.tag) return;
            }
        }
        beliefs.emplace_back(seen, std::move(cmd));
    };

    for (auto& e : ents_work) {
        if (!e.active) continue;
        moving_gates_are_shut = !gates_moving_snap.empty() && !stands_under_moving_gate(e);
        followed_s = std::exchange(e.nav_follow_s, 0.0f);
        e.nav_off_tiles_s = std::max(0.0f, e.nav_off_tiles_s - dt);
        const std::int64_t dcx = std::llabs(e.home_chunk.x - cur_origin.x);
        const std::int64_t dcy = std::llabs(e.home_chunk.y - cur_origin.y);
        const std::int64_t dcz = std::llabs(e.home_chunk.z - cur_origin.z);
        const std::int64_t r_home = std::max({dcx, dcy, dcz});
        if (r_home > 1) continue;

        const float dx = static_cast<float>(player_mm.x - e.pos_mm.x) * 0.001f;
        const float dy = static_cast<float>(player_mm.y - (e.pos_mm.y + 900LL)) * 0.001f;
        const float dz = static_cast<float>(player_mm.z - e.pos_mm.z) * 0.001f;
        const float dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);

        if (e.kind == InteractiveKind::NpcExplorer) {
            ++last_perception_.awake_creatures;
            const auto home_p = plan_of(e.home_chunk);
            const auto here_p = plan_of(chunk_at(e.pos_mm));
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.idle_pause_s = std::max(0.0f, e.idle_pause_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            std::optional<simulation::ObservationEvidence> found;
            if (!ctrl.is_dead && dist_m < 6.8f) {
                found = see_player(e, false);
                if (!found) found = hear_player(e, player_sound, 22, false);
            }
            e.alerted_sight = found && found->sense == simulation::Sense::Sight;
            e.alerted_sound = found && found->sense == simulation::Sense::Hearing;
            if (found) {
                e.alert_hold_s = std::max(e.alert_hold_s, 1.85f);
                e.last_target_mm = found->place_mm;
                believe(e, *found);
            }

            if (e.alert_hold_s > 0.0f && dist_m < 8.2f) {
                const float face_yaw = det_atan2_f(static_cast<float>(e.last_target_mm.x - e.pos_mm.x) * 0.001f,
                                                   static_cast<float>(e.pos_mm.z - e.last_target_mm.z) * 0.001f);
                float keep_away_vx = 0.0f, keep_away_vz = 0.0f;
                const float hd = det_hypot_f(dx, dz);
                if (hd < 1.55f && hd > 1e-3f) {
                    keep_away_vx = -(dx / hd) * (1.55f - hd) * 1.8f;
                    keep_away_vz = -(dz / hd) * (1.55f - hd) * 1.8f;
                }
                steer_and_ground_walker(e, keep_away_vx, keep_away_vz, 7.5f, 3.6f, face_yaw, true, 3.4f, *here_p);
            } else if (e.idle_pause_s > 0.0f) {
                steer_and_ground_walker(e, 0.0f, 0.0f, 6.5f, 2.4f, e.yaw, false, 3.4f, *here_p);
            } else {
                if (e.nav_repath_timer_s <= 0.0f ||
                    (!e.nav_waypoints_mm.empty() && e.nav_wp_idx >= e.nav_waypoints_mm.size())) {
                    const bool can_repath = (r_home == 0) || (outer_patrol_paths_used < kMaxOuterPatrolPathsPerTick);
                    if (can_repath) {
                        if (r_home > 0) ++outer_patrol_paths_used;
                        static constexpr std::array<std::pair<float, float>, 4> kOffsets = {
                            {{2.4f, 1.8f}, {-2.4f, 1.8f}, {-2.2f, -2.0f}, {2.2f, -2.0f}}};
                        Vec3Mm goal_mm = e.base_mm;
                        for (int tries = 0; tries < 4; ++tries) {
                            const auto& off = kOffsets[(e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u];
                            const float cx_t = home_p->hub_lx + off.first;
                            const float cz_t = home_p->hub_lz + off.second;
                            const bool clear_shaft =
                                !home_p->portal_down ||
                                (det_hypot_f(cx_t - home_p->down_shaft_lx, cz_t - home_p->down_shaft_lz) >
                                 home_p->down_shaft_r + 1.9f);
                            const Vec3Mm cand_mm = chunk_local_f_to_mm(home_p->coord, cx_t, home_p->floor_ly, cz_t);
                            const Vec3Mm test_mm{cand_mm.x, cand_mm.y + 850LL, cand_mm.z};
                            if (clear_shaft &&
                                static_cast<float>(fast_collision_sdf_mm_thresh(test_mm, 0.53)) * 0.001f > 0.52f) {
                                goal_mm = cand_mm;
                                e.patrol_idx =
                                    static_cast<std::uint8_t>((e.patrol_idx + static_cast<std::uint8_t>(tries)) & 3u);
                                break;
                            }
                        }
                        plan_smooth_entity_path(e, goal_mm, goal_mm, *here_p);
                        e.nav_repath_timer_s = 3.2f + static_cast<float>(e.id.lo & 7u) * 0.25f;
                        try_another_goal_soon(e);
                    }
                }

                float wish_vx = 0.0f, wish_vz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints_mm.size() && !follow_way(e, 1.42f, 0.55f, wish_vx, wish_vz)) {
                    e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                    e.idle_pause_s = 1.25f;
                }
                steer_and_ground_walker(e, wish_vx, wish_vz, 5.5f, 3.4f, e.yaw, false, 3.4f, *here_p);
            }
            if (e.alert_hold_s > 0.0f) ++last_perception_.alerted_creatures;
        } else if (e.kind == InteractiveKind::HostilePredator) {
            ++last_perception_.awake_creatures;
            const auto home_p = plan_of(e.home_chunk);
            const auto here_p = plan_of(chunk_at(e.pos_mm));
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.nav_repath_timer_s = std::max(0.0f, e.nav_repath_timer_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);

            const bool is_blind_stalker = (e.subtype == 0u);
            std::optional<simulation::ObservationEvidence> found;
            if (!ctrl.free_fly && !ctrl.is_dead && dist_m < 17.5f && std::fabs(dy) < 5.0f) {
                found = see_player(e, is_blind_stalker);
                if (!found)
                    found = hear_player(e, player_sound, is_blind_stalker ? 14 : 22, ctrl.stepped_mycelium_this_frame);
            }
            if (found) {
                if (e.alert_hold_s <= 0.0f && e.vocal_cooldown_s <= 0.0f && out_events) {
                    out_events->predator_shriek = true;
                    out_events->predator_az_rad = az_from_cam_mm(e.pos_mm);
                    out_events->predator_pos_mm = e.pos_mm;
                    e.vocal_cooldown_s = 4.2f;
                }
                e.alert_hold_s = 3.2f;
                e.last_target_mm =
                    Vec3Mm{found->place_mm.x,
                           home_p->coord.y * kChunkExtentMm +
                               static_cast<std::int64_t>(std::llround(static_cast<double>(home_p->floor_ly) * 1000.0)),
                           found->place_mm.z};
                e.last_seen_feet_mm = found->place_mm;
                if (found->exact)
                    e.last_seen_feet_mm.y -= std::llround(static_cast<double>(ctrl.eye_height_m) * 1000.0);
                e.alerted_sight = found->sense == simulation::Sense::Sight;
                e.alerted_sound = found->sense == simulation::Sense::Hearing;
                believe(e, *found);
            } else if (e.alert_hold_s <= 0.0f) {
                e.alerted_sight = false;
                e.alerted_sound = false;
            }

            bool dazzled_by_flare = false;
            float flare_rx = 0.0f, flare_rz = 0.0f;
            if (!is_blind_stalker) {
                const Vec3Mm pred_eye = head_of(e);
                for (const auto& pr : projs_copy) {
                    if (pr.is_flare && pr.life_s > 0.0f) {
                        const float fdx = static_cast<float>(e.pos_mm.x - pr.pos_mm.x) * 0.001f;
                        const float fdy = static_cast<float>(pred_eye.y - pr.pos_mm.y) * 0.001f;
                        const float fdz = static_cast<float>(e.pos_mm.z - pr.pos_mm.z) * 0.001f;
                        const float fd_h = det_hypot_f(fdx, fdz);
                        const float fd = det_hypot_f(fd_h, fdy);
                        if (fd < 6.5f && fd_h > 1e-3f &&
                            simulation::clear_line(
                                pred_eye, pr.pos_mm, [&](Vec3Mm p) { return fast_collision_sdf_mm_for_ray(p, e.id); },
                                last_perception_.work)) {
                            dazzled_by_flare = true;
                            flare_rx = fdx / fd_h;
                            flare_rz = fdz / fd_h;
                            break;
                        }
                    }
                }
            }

            if (dazzled_by_flare) {
                e.windup_s = 0.0f;
                steer_and_ground_walker(e, flare_rx * 3.5f, flare_rz * 3.5f, 9.0f, 6.0f,
                                        det_atan2_f(flare_rx, -flare_rz), true, 4.8f, *here_p);
            } else if (e.alert_hold_s > 0.0f && !ctrl.is_dead) {
                const float hdist = std::max(det_hypot_f(dx, dz), 1e-3f);

                // Within reach it feels the player, but never bites through rock or a shut gate
                const Vec3Mm jaw_mm{e.pos_mm.x, e.pos_mm.y + e.half_h_mm, e.pos_mm.z};
                if (hdist <= 2.45f && std::fabs(dy) < 2.2f &&
                    simulation::clear_line(
                        jaw_mm, player_body_mm, [&](Vec3Mm p) { return fast_collision_sdf_mm_for_ray(p, e.id); },
                        last_perception_.work)) {
                    steer_and_ground_walker(e, 0.0f, 0.0f, 9.5f, 6.2f, det_atan2_f(dx, -dz), true, 4.5f, *here_p);
                    // Gate predator melee attack strictly on CombatSwingState::ActiveArc driven by Omega.now (AP5-B7)
                    const bool want_trigger =
                        (e.attack_cooldown_s <= 0.0f && e.combat_swing.phase == physics::CombatPhase::Idle);
                    physics::PhysicsWorld::step_combat_swing(e.combat_swing, combat_now, want_trigger);
                    if (e.combat_swing.phase == physics::CombatPhase::Windup) {
                        const std::int64_t el =
                            std::max<std::int64_t>(0LL, combat_now.ticks - e.combat_swing.phase_start.ticks);
                        e.windup_s = std::clamp(static_cast<float>(el) / 120000.0f, 0.0f, 0.55f);
                        e.hit_delivered_this_arc = false;
                    } else if (e.combat_swing.phase == physics::CombatPhase::ActiveArc && !e.hit_delivered_this_arc) {
                        e.hit_delivered_this_arc = true;
                        e.windup_s = 0.0f;
                        e.attack_cooldown_s = 1.55f;
                        const float dmg = is_blind_stalker ? 25.0f : 18.0f;
                        apply_player_damage(ctrl, dmg, e.name, HitSource{HitKind::Bite, jaw_mm});
                        if (!ctrl.is_dead) {
                            constexpr double kBitePushMmS = 4'800.0; // §12.1
                            const std::int64_t push_x = std::llround(static_cast<double>(dx / hdist) * kBitePushMmS);
                            const std::int64_t push_z = std::llround(static_cast<double>(dz / hdist) * kBitePushMmS);
                            physics::PhysicsWorld::push_character(auth_char_body_, push_x, push_z);
                            ctrl.vx += static_cast<float>(push_x) * 0.001f;
                            ctrl.vz += static_cast<float>(push_z) * 0.001f;
                        }
                        ctrl.camera_dip_vel += 3.2f;
                        ctrl.camera_roll_rad = 0.14f;
                        ctrl.stagger_timer_s = 0.35f;
                        if (out_events) {
                            out_events->player_attacked = true;
                            out_events->attack_damage = dmg;
                            out_events->predator_az_rad = az_from_cam_mm(e.pos_mm);
                            out_events->predator_pos_mm = e.pos_mm;
                        }
                    } else if (e.combat_swing.phase == physics::CombatPhase::Idle ||
                               e.combat_swing.phase == physics::CombatPhase::Recovery) {
                        e.windup_s = 0.0f;
                        if (e.combat_swing.phase == physics::CombatPhase::Idle) e.hit_delivered_this_arc = false;
                    }
                } else {
                    physics::PhysicsWorld::step_combat_swing(e.combat_swing, combat_now, false);
                    e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                    if (e.nav_repath_timer_s <= 0.0f ||
                        (!e.nav_on_tiles && !e.nav_waypoints_mm.empty() && e.nav_wp_idx >= e.nav_waypoints_mm.size())) {
                        plan_smooth_entity_path(e, e.last_target_mm, e.last_seen_feet_mm, *here_p);
                        e.nav_repath_timer_s = 0.45f;
                    }
                    const bool sees_lit_player =
                        !is_blind_stalker && ctrl.lantern_lit && found && found->sense == simulation::Sense::Sight;
                    const float chase_spd = is_blind_stalker ? 4.2f : (sees_lit_player ? 2.6f : 4.4f);
                    // It goes to where it last perceived the player, not to where the player is
                    const float tdx = static_cast<float>(e.last_target_mm.x - e.pos_mm.x) * 0.001f;
                    const float tdz = static_cast<float>(e.last_target_mm.z - e.pos_mm.z) * 0.001f;
                    const float tdist = std::max(det_hypot_f(tdx, tdz), 1e-3f);
                    // A way over tiles leads around what is between them, so only the last bit is walked without it
                    const bool arrived =
                        tdist < 0.70f || (e.nav_on_tiles && tdist > 1.50f) || e.nav_waypoints_mm.empty();
                    float wvx = arrived ? 0.0f : (tdx / tdist) * chase_spd;
                    float wvz = arrived ? 0.0f : (tdz / tdist) * chase_spd;
                    follow_way(e, chase_spd, 0.70f, wvx, wvz);
                    steer_and_ground_walker(e, wvx, wvz, 8.5f, 5.6f, arrived ? e.yaw : det_atan2_f(tdx, -tdz), false,
                                            4.6f, *here_p);
                }
            } else {
                e.windup_s = std::max(0.0f, e.windup_s - dt * 2.0f);
                // Once a second a blind stalker smells the air, and goes to where the smell comes from
                e.scent_hold_s = std::max(0.0f, e.scent_hold_s - dt);
                if (is_blind_stalker && !ctrl.free_fly && !ctrl.is_dead && (senses_step_ + e.id.lo) % 20u == 0u) {
                    constexpr std::int64_t kScentRangeMm = 32'768; // From where it lives
                    const auto smelled = smell_player(e);
                    if (smelled && std::llabs(smelled->place_mm.x - e.base_mm.x) <= kScentRangeMm &&
                        std::llabs(smelled->place_mm.y - e.base_mm.y) <= kScentRangeMm &&
                        std::llabs(smelled->place_mm.z - e.base_mm.z) <= kScentRangeMm) {
                        if (e.scent_hold_s <= 0.0f || !(e.scent_goal_mm == smelled->place_mm))
                            e.nav_repath_timer_s = 0.0f;
                        e.scent_hold_s = 3.0f;
                        e.scent_goal_mm = smelled->place_mm;
                        believe(e, *smelled);
                    }
                }
                if (e.nav_repath_timer_s <= 0.0f ||
                    (!e.nav_waypoints_mm.empty() && e.nav_wp_idx >= e.nav_waypoints_mm.size())) {
                    const bool can_repath = (r_home == 0) || (outer_patrol_paths_used < kMaxOuterPatrolPathsPerTick);
                    if (can_repath) {
                        if (r_home > 0) ++outer_patrol_paths_used;
                        const float ang = static_cast<float>(e.patrol_idx) * (kPiF * 0.5f) + 0.4f;
                        const Vec3Mm patrol_mm{
                            e.base_mm.x + static_cast<std::int64_t>(std::llround(det_cos_f(ang) * 2500.0)),
                            home_p->coord.y * kChunkExtentMm +
                                static_cast<std::int64_t>(std::llround(static_cast<double>(home_p->floor_ly) * 1000.0)),
                            e.base_mm.z + static_cast<std::int64_t>(std::llround(det_sin_f(ang) * 2100.0))};
                        const Vec3Mm goal_mm = (e.scent_hold_s > 0.0f) ? e.scent_goal_mm : patrol_mm;
                        plan_smooth_entity_path(e, goal_mm, goal_mm, *here_p);
                        e.nav_repath_timer_s = 2.6f + static_cast<float>(e.id.lo & 7u) * 0.25f;
                        try_another_goal_soon(e);
                    }
                }
                float wvx = 0.0f, wvz = 0.0f;
                if (e.nav_wp_idx < e.nav_waypoints_mm.size() && !follow_way(e, 1.65f, 0.60f, wvx, wvz))
                    e.patrol_idx = static_cast<std::uint8_t>((e.patrol_idx + 1u) & 3u);
                steer_and_ground_walker(e, wvx, wvz, 6.0f, 4.2f, e.yaw, false, 4.4f, *here_p);

                if (is_blind_stalker && dist_m < 24.0f && e.vocal_cooldown_s <= 0.0f && out_events &&
                    out_events->predator_mimic_speech.empty()) {
                    const Vec3Mm stalker_head = head_of(e);
                    const Vec3Mm vway{player_mm.x - stalker_head.x, player_mm.y - stalker_head.y,
                                      player_mm.z - stalker_head.z};
                    const auto vdist_mm = static_cast<std::int64_t>(
                        isqrt64(static_cast<std::uint64_t>(vway.x * vway.x + vway.y * vway.y + vway.z * vway.z)));
                    const std::int32_t player_noise = noise_db(cur_origin, *plan_of(cur_origin));
                    const std::int32_t voice_needed = 10 * std::max(22, player_noise);
                    const auto voice_bands = simulation::footstep_bands(60);
                    bool voice_reaches = false;
                    if (simulation::sound_level_ddb(voice_bands, {vdist_mm, 0, 0}) >= voice_needed) {
                        if (simulation::clear_line(player_mm, stalker_head, rock_mm, last_perception_.work)) {
                            const std::int32_t gates = simulation::gates_between(player_mm, stalker_head, shut_gates);
                            const simulation::SoundWay straight_way{
                                static_cast<std::int64_t>(std::llround(static_cast<double>(dist_m) * 1000.0)), 0,
                                gates};
                            voice_reaches = simulation::sound_level_ddb(voice_bands, straight_way) >= voice_needed;
                        }
                        if (!voice_reaches) {
                            const ChunkCoord3D stalker_room = room_of(stalker_head);
                            const auto& found_net = sound_net();
                            static const std::vector<int> kNoVoicePoints;
                            const auto here = found_net.points.find(stalker_room);
                            const auto& nearby = (here != found_net.points.end()) ? here->second : kNoVoicePoints;
                            simulation::HearingQuery vq{};
                            vq.now = combat_now;
                            vq.source_id = player_id;
                            vq.source_mm = player_mm;
                            vq.source_db = voice_bands;
                            vq.ear_mm = stalker_head;
                            vq.threshold_db = 22;
                            vq.noise_db = player_noise;
                            vq.shut_gates = shut_gates;
                            voice_reaches = simulation::perceive_by_hearing_indirect(vq, found_net.field, nearby,
                                                                                     rock_mm, last_perception_.work)
                                                .has_value();
                        }
                    }
                    if (voice_reaches) {
                        out_events->predator_mimic_speech =
                            ((frame_counter_.load(std::memory_order_relaxed) & 1u) == 0u) ? "Over here, hold the light."
                                                                                          : "Help, below the stone.";
                        out_events->predator_az_rad = az_from_cam_mm(e.pos_mm);
                        out_events->predator_pos_mm = e.pos_mm;
                        e.vocal_cooldown_s = 9.5f;
                    }
                }
            }
            if (e.alert_hold_s > 0.0f || e.scent_hold_s > 0.0f) ++last_perception_.alerted_creatures;
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            ++last_perception_.awake_creatures;
            const auto home_p = plan_of(e.home_chunk);
            e.vocal_cooldown_s = std::max(0.0f, e.vocal_cooldown_s - dt);
            e.alert_hold_s = std::max(0.0f, e.alert_hold_s - dt);
            if ((senses_step_ + e.id.lo) % recent_sounds_.size() == 0u &&
                hear_player(e, recent_sound, (e.subtype <= 2u) ? 14 : 22,
                            recent_web_step && (e.subtype == 2u || e.subtype == 3u))) {
                e.alert_hold_s = 1.6f;
            }
            e.alerted_sound = (e.alert_hold_s > 0.0f);
            if (e.alerted_sound) ++last_perception_.alerted_creatures;

            const float spd = e.alerted_sound ? 1.85f : 0.85f;
            e.walk_cycle_phase = wrap_angle_pi(e.walk_cycle_phase + spd * dt);
            const float ph = e.walk_cycle_phase + static_cast<float>(e.id.lo & 63u) * 0.25f;
            const auto base_hp = mm_to_chunk_local_f(e.base_mm, home_p->coord);
            const auto cur_hp = mm_to_chunk_local_f(e.pos_mm, home_p->coord);

            if (e.subtype == 0u || e.subtype == 1u) {
                step_swimmer_or_flyer(e, *home_p, spd);
            } else if (e.subtype == 2u || e.subtype == 3u) {
                const float tx_f = base_hp[0] + det_cos_f(ph * 0.8f) * 1.1f;
                const float tz_f = base_hp[2] + det_sin_f(ph) * 0.9f;
                steer_and_ground_walker(e, (tx_f - cur_hp[0]) * 1.8f, (tz_f - cur_hp[2]) * 1.8f, 5.5f, 4.0f, e.yaw,
                                        false, 3.0f, *home_p);
                if (e.subtype == 3u && !stalker_nearby && !e.alerted_sound && dist_m < 18.0f &&
                    e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 5u;
                    out_events->fauna_az_rad = az_from_cam_mm(e.pos_mm);
                    out_events->fauna_pos_mm = e.pos_mm;
                    e.vocal_cooldown_s = 5.4f + static_cast<float>(e.id.lo & 3u);
                }
            } else if (e.subtype == 4u) {
                step_swimmer_or_flyer(e, *home_p, e.alerted_sound ? 5.0f : 3.0f);
                if (e.active && dist_m < 20.0f && e.vocal_cooldown_s <= 0.0f && out_events && !out_events->fauna_call) {
                    out_events->fauna_call = true;
                    out_events->fauna_species_idx = 10u;
                    out_events->fauna_az_rad = az_from_cam_mm(e.pos_mm);
                    out_events->fauna_pos_mm = e.pos_mm;
                    e.vocal_cooldown_s = 6.2f + static_cast<float>(e.id.lo & 3u);
                }
            }
        } else if (e.kind == InteractiveKind::Minecart) {
            if (e.toggled) {
                e.vz = 0.0f;
            } else if (std::fabs(e.vz) > 0.02f) {
                e.pos_mm.z += static_cast<std::int64_t>(std::llround(static_cast<double>(e.vz * dt) * 1000.0));
                e.vz *= std::max(0.0f, 1.0f - dt * 0.85f);
                if (e.pos_mm.z < e.rail_min_mm) {
                    e.pos_mm.z = e.rail_min_mm;
                    e.vz = -e.vz * 0.45f;
                }
                if (e.pos_mm.z > e.rail_max_mm) {
                    e.pos_mm.z = e.rail_max_mm;
                    e.vz = -e.vz * 0.45f;
                }
            }
        } else if (e.kind == InteractiveKind::HoistLift) {
            const std::int64_t target_y_mm = e.toggled ? e.rail_min_mm : e.rail_max_mm;
            const std::int64_t diff_mm = target_y_mm - e.pos_mm.y;
            if (std::llabs(diff_mm) > 15LL) {
                const std::int64_t max_step_mm = std::max<std::int64_t>(
                    1LL, static_cast<std::int64_t>(std::llround(3400.0 * static_cast<double>(dt))));
                const std::int64_t step_mm = std::clamp(diff_mm, -max_step_mm, max_step_mm);
                e.vy = (static_cast<float>(step_mm) * 0.001f) / dt;
                e.pos_mm.y += step_mm;
                if (out_events && dist_m < 14.0f) {
                    out_events->hoist_moving = true;
                    out_events->hoist_pos_mm = e.pos_mm;
                }
            } else {
                e.pos_mm.y = target_y_mm;
                e.vy = 0.0f;
            }
        } else if (e.kind == InteractiveKind::PressureTrap) {
            e.attack_cooldown_s = std::max(0.0f, e.attack_cooldown_s - dt);
            if (!e.toggled && !ctrl.is_dead && !ctrl.free_fly && !ctrl.crouching && !ctrl.crawling &&
                e.attack_cooldown_s <= 0.0f) {
                const float h_tr = det_hypot_f(dx, dz);
                const float f_tr =
                    std::fabs((static_cast<float>(player_mm.y - e.pos_mm.y) * 0.001f) - ctrl.eye_height_m);
                if (h_tr < 0.72f && f_tr < 0.55f) {
                    e.attack_cooldown_s = 3.2f;
                    apply_player_damage(ctrl, 20.0f, "Dungeon wall-dart pressure trap",
                                        HitSource{HitKind::Dart, dart_origin_mm(e)});
                    ctrl.camera_dip_vel += 2.2f;
                    ctrl.camera_roll_rad = -0.10f;
                    if (out_events) {
                        out_events->trap_triggered = true;
                        out_events->trap_pos_mm = e.pos_mm;
                    }
                }
            }
        }
    }

    moving_gates_are_shut = false;

    std::stable_sort(beliefs.begin(), beliefs.end(),
                     [](const auto& a, const auto& b) { return simulation::ranks_before(a.first, b.first); });
    for (auto& [seen, cmd] : beliefs)
        dispatch_world_command(*attached_world_, std::move(cmd));

    // Advance continuous Flash-Flood Sluice Water-Level Surge Waves via non-blocking async rebuilds (§8.1, AP2-C19)
    std::vector<ChunkCoord3D> water_rebuilds;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& [sc, tgt_d] : sluice_target_deltas_) {
            float& cur_d = sluice_water_deltas_[sc];
            const float err = tgt_d - cur_d;
            if (std::fabs(err) > 0.004f) {
                const float step_w = std::clamp(err, -0.36f * dt, 0.36f * dt);
                cur_d += step_w;
                if (out_events && std::llabs(sc.x - cur_origin.x) <= 1 && std::llabs(sc.z - cur_origin.z) <= 1) {
                    out_events->water_surge_active = true;
                }
                const float built_d = sluice_built_deltas_.count(sc) ? sluice_built_deltas_[sc] : 0.0f;
                if (std::fabs(cur_d - built_d) >= 0.06f || std::fabs(tgt_d - cur_d) <= 0.008f) {
                    sluice_built_deltas_[sc] = cur_d;
                    water_rebuilds.push_back(sc);
                }
            }
        }
    }
    for (const auto& wc : water_rebuilds) {
        enqueue_chunk_mesh_rebuild(wc, 0u);
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        std::size_t di = 0;
        for (auto& src : ents_work) {
            std::size_t scan = di;
            while (scan < entities_.size() && entities_[scan].id != src.id)
                ++scan;
            if (scan == entities_.size()) {
                scan = 0;
                while (scan < di && entities_[scan].id != src.id)
                    ++scan;
                if (scan == di) continue;
            }
            auto& dst = entities_[scan];
            if (dst.active) {
                dst.pos_mm = src.pos_mm;
                dst.base_mm = src.base_mm;
                dst.active = src.active;
                dst.vx = src.vx;
                dst.vy = src.vy;
                dst.vz = src.vz;
                dst.yaw = src.yaw;
                dst.windup_s = src.windup_s;
                dst.attack_cooldown_s = src.attack_cooldown_s;
                dst.vocal_cooldown_s = src.vocal_cooldown_s;
                dst.walk_cycle_phase = src.walk_cycle_phase;
                dst.alert_hold_s = src.alert_hold_s;
                dst.idle_pause_s = src.idle_pause_s;
                dst.nav_repath_timer_s = src.nav_repath_timer_s;
                dst.last_target_mm = src.last_target_mm;
                dst.patrol_idx = src.patrol_idx;
                dst.nav_wp_idx = src.nav_wp_idx;
                dst.nav_waypoints_mm = std::move(src.nav_waypoints_mm);
                dst.nav_on_tiles = src.nav_on_tiles;
                dst.nav_off_tiles_s = src.nav_off_tiles_s;
                dst.nav_stuck = src.nav_stuck;
                dst.nav_follow_s = src.nav_follow_s;
                dst.nav_from_mm = src.nav_from_mm;
                dst.nav_goal_mm = src.nav_goal_mm;
                dst.last_seen_feet_mm = src.last_seen_feet_mm;
                dst.alerted_sight = src.alerted_sight;
                dst.alerted_sound = src.alerted_sound;
                dst.scent_hold_s = src.scent_hold_s;
                dst.scent_goal_mm = src.scent_goal_mm;
                dst.combat_swing = src.combat_swing;
                dst.hit_delivered_this_arc = src.hit_delivered_this_arc;
            }
            di = scan + 1u;
        }
    }

    // Sync player handheld Davy Safety Lamp into World::Rho.fires tied to safety_lamp_intact (AP4-A2, AP4-D1, AP8-B3)
    if (attached_world_ != nullptr && !attached_world_->Hcal.chambers.empty()) {
        simulation::RecordedCommand lcmd{};
        lcmd.command_type = "player_lamp";
        lcmd.chunk = cur_origin;
        lcmd.arg0 = static_cast<std::int64_t>(auth_char_body_.breathing_gas_zone);
        lcmd.arg1 = static_cast<std::int64_t>(std::max(0.0f, ctrl.lamp_oil) * 10.0f);
        lcmd.arg2 = ctrl.safety_lamp_intact ? 1LL : 0LL;
        lcmd.arg3 = (ctrl.lantern_lit && !ctrl.diving && ctrl.lamp_oil > 0.0f) ? 1LL : 0LL;
        dispatch_world_command(*attached_world_, std::move(lcmd));

        // Once a second the player leaves its smell in the air of the room; water takes it
        if (senses_step_ % 20u == 0u && !ctrl.diving && !ctrl.is_dead && !ctrl.free_fly) {
            simulation::RecordedCommand smell{};
            smell.command_type = "player_scent";
            smell.chunk = cur_origin;
            smell.arg0 = 50'000;
            dispatch_world_command(*attached_world_, std::move(smell));
        }
    }

    // Step ballistic rigid-body thrown flares/stones + 5%-15% CH4 Firedamp Deflagration check (§9.2)
    for (auto& pr : projs_copy) {
        pr.life_s -= dt;
        if (pr.settled || pr.life_s <= 0.0f) continue;

        const std::int64_t pcx = floor_div(pr.pos_mm.x, kChunkExtentMm);
        const std::int64_t pcy = floor_div(pr.pos_mm.y, kChunkExtentMm);
        const std::int64_t pcz = floor_div(pr.pos_mm.z, kChunkExtentMm);
        const auto pplan = ensure_plan(pcx, pcy, pcz);
        const auto pr_hp = mm_to_chunk_local_f(pr.pos_mm, pplan->coord);

        bool explosive_pocket = false;
        if (pr.is_flare && !pr.in_water) {
            const std::uint8_t flare_zone = (pr_hp[1] > pplan->floor_ly + 3.5f) ? 2u : 1u;
            if (attached_world_ != nullptr) {
                bool checked_world = false;
                for (const auto& ch : attached_world_->Hcal.chambers) {
                    if (ch.chunk == pplan->coord) {
                        const auto lr = simulation::evaluate_safety_lamp(ch, flare_zone);
                        explosive_pocket =
                            lr.explosive_envelope && attached_world_->Omega.rules.gameplay.enable_firedamp_deflagration;
                        checked_world = true;
                        break;
                    }
                }
                if (!checked_world) {
                    explosive_pocket = pplan->gas_hazard && flare_zone == 2u &&
                                       attached_world_->Omega.rules.gameplay.enable_firedamp_deflagration;
                }
            } else {
                explosive_pocket = (pplan->gas_hazard && flare_zone == 2u);
            }
        }
        if (explosive_pocket) {
            pr.life_s = 0.25f;
            pr.settled = true;
            if (out_events) out_events->firedamp_deflagration = true;
            // Drive authoritative stoichiometric CH4 + 2 O2 -> CO2 + 2 H2O deflagration in World::Hcal/Rho (AP4-A2,
            // AP4-D1)
            if (attached_world_ != nullptr) {
                simulation::RecordedCommand icmd{};
                icmd.command_type = "ignite_fire";
                icmd.chunk = pplan->coord;
                icmd.arg0 = 2LL;
                icmd.arg1 = 250LL;
                icmd.arg2 = 1'650'000LL;
                icmd.arg3 = 1LL;
                dispatch_world_command(*attached_world_, std::move(icmd));
            }
            const float bdx = static_cast<float>(player_mm.x - pr.pos_mm.x) * 0.001f;
            const float bdy = static_cast<float>(player_body_mm.y - pr.pos_mm.y) * 0.001f;
            const float bdz = static_cast<float>(player_mm.z - pr.pos_mm.z) * 0.001f;
            const float hbd = det_hypot_f(bdx, bdz);
            const float bd = std::max(det_hypot_f(hbd, bdy), 0.5f);
            if (!ctrl.free_fly && !ctrl.is_dead && bd < 10.0f &&
                simulation::clear_line(
                    pr.pos_mm, player_body_mm, [&](Vec3Mm p) { return fast_collision_sdf_mm(p); },
                    last_perception_.work)) {
                apply_player_damage(ctrl, 42.0f * (1.0f - bd / 10.0f), "Firedamp CH4 deflagration",
                                    HitSource{HitKind::Blast, pr.pos_mm});
                if (!ctrl.is_dead && hbd > 1e-3f) {
                    constexpr double kMaxBlastPushMmS = 6'000.0; // §12.1
                    const double push_mm_s = std::min(kMaxBlastPushMmS, 12'000.0 / static_cast<double>(bd));
                    const std::int64_t push_x =
                        std::llround((static_cast<double>(bdx) / static_cast<double>(hbd)) * push_mm_s);
                    const std::int64_t push_z =
                        std::llround((static_cast<double>(bdz) / static_cast<double>(hbd)) * push_mm_s);
                    physics::PhysicsWorld::push_character(auth_char_body_, push_x, push_z);
                    ctrl.vx += static_cast<float>(push_x) * 0.001f;
                    ctrl.vz += static_cast<float>(push_z) * 0.001f;
                }
                ctrl.camera_roll_rad = 0.16f;
            }
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                for (auto& pp : physics_props_) {
                    if (!pp.active || pp.home_chunk != pplan->coord) continue;
                    const float px = static_cast<float>(pp.body.pos_mm.x - pr.pos_mm.x) * 0.001f;
                    const float pz = static_cast<float>(pp.body.pos_mm.z - pr.pos_mm.z) * 0.001f;
                    const float pd = std::max(det_hypot_f(px, pz), 0.4f);
                    if (pd < 11.0f) {
                        const float imp_mm_s = (8500.0f / pd);
                        pp.body.vel_mm_s.x += static_cast<std::int64_t>((px / pd) * imp_mm_s);
                        pp.body.vel_mm_s.y += 2600LL;
                        pp.body.vel_mm_s.z += static_cast<std::int64_t>((pz / pd) * imp_mm_s);
                        pp.body.sleeping = false;
                    }
                }
            }
            continue;
        }

        const std::int64_t wy_mm = effective_chunk_water_mm(*pplan);
        if (pplan->has_water && pr.pos_mm.y < wy_mm) {
            if (!pr.in_water) {
                pr.in_water = true;
                if (out_proj_water_splash) *out_proj_water_splash = true;
            }
            pr.vx *= std::max(0.0f, 1.0f - dt * 4.5f);
            pr.vy = std::max(-1.8f, pr.vy * (1.0f - dt * 5.0f) - 2.2f * dt);
            pr.vz *= std::max(0.0f, 1.0f - dt * 4.5f);
        } else {
            pr.vy -= 9.81f * dt;
        }

        pr.pos_mm.x += static_cast<std::int64_t>(std::llround(static_cast<double>(pr.vx * dt) * 1000.0));
        pr.pos_mm.y += static_cast<std::int64_t>(std::llround(static_cast<double>(pr.vy * dt) * 1000.0));
        pr.pos_mm.z += static_cast<std::int64_t>(std::llround(static_cast<double>(pr.vz * dt) * 1000.0));

        const auto olp = mm_to_chunk_local_f(pr.pos_mm, cur_origin);
        const float d = fast_local_collision_sdf(olp[0], olp[1], olp[2]);
        if (d < 0.10f) {
            const auto n = fast_local_collision_grad(olp[0], olp[1], olp[2]);
            const float pen = 0.10f - d;
            pr.pos_mm.x += static_cast<std::int64_t>(std::llround(static_cast<double>(n[0] * pen) * 1000.0));
            pr.pos_mm.y += static_cast<std::int64_t>(std::llround(static_cast<double>(n[1] * pen) * 1000.0));
            pr.pos_mm.z += static_cast<std::int64_t>(std::llround(static_cast<double>(n[2] * pen) * 1000.0));
            const float vn = pr.vx * n[0] + pr.vy * n[1] + pr.vz * n[2];
            if (vn < 0.0f) {
                if (out_proj_impact_mps) *out_proj_impact_mps = std::max(*out_proj_impact_mps, -vn);
                pr.vx = (pr.vx - n[0] * vn) * 0.76f - n[0] * vn * 0.42f;
                pr.vy = (pr.vy - n[1] * vn) * 0.76f - n[1] * vn * 0.42f;
                pr.vz = (pr.vz - n[2] * vn) * 0.76f - n[2] * vn * 0.42f;
                if (std::sqrt(pr.vx * pr.vx + pr.vy * pr.vy + pr.vz * pr.vz) < 0.45f && n[1] > 0.6f) {
                    pr.settled = true;
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        projectiles_.clear();
        for (const auto& pr : projs_copy) {
            if (pr.life_s > 0.0f) projectiles_.push_back(pr);
        }
    }

    // Step Live Millimetre Multi-Body Rigid Bodies & XPBD Tethered Hanging Lanterns (§9.3.2)
    {
        const auto cur_p = ensure_plan(cur_origin.x, cur_origin.y, cur_origin.z);
        std::vector<std::size_t> prop_indices;
        std::vector<physics::RigidBodyMm> bodies_step;
        std::vector<physics::XpbdDistanceConstraintMm> tethers_step;
        std::vector<Vec3Mm> prev_vels;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (std::size_t i = 0; i < physics_props_.size(); ++i) {
                auto& pp = physics_props_[i];
                if (!pp.active || pp.jolt_driven || pp.home_chunk != cur_origin) continue;
                if (pp.kind == PhysicsPropKind::HangingLantern) {
                    const float prop_phase = static_cast<float>(pp.body.id & 0x3FFu) * (2.0f * kPiF / 1024.0f);
                    const float gust = det_sin_f(
                        static_cast<float>(frame_counter_.load(std::memory_order_relaxed)) * 0.045f + prop_phase);
                    pp.body.vel_mm_s.x += static_cast<std::int64_t>((cur_p->wind_vx * 180.0f + gust * 95.0f) * dt);
                    pp.body.vel_mm_s.z += static_cast<std::int64_t>((cur_p->wind_vz * 180.0f - gust * 75.0f) * dt);
                } else if (!ctrl.free_fly && !ctrl.is_dead) {
                    const float pdx = static_cast<float>(pp.body.pos_mm.x - player_mm.x) * 0.001f;
                    const float pdy =
                        static_cast<float>(pp.body.pos_mm.y - player_mm.y) * 0.001f + (ctrl.eye_height_m - 0.45f);
                    const float pdz = static_cast<float>(pp.body.pos_mm.z - player_mm.z) * 0.001f;
                    const float hd = det_hypot_f(pdx, pdz);
                    if (hd < 0.88f && hd > 1e-3f && std::fabs(pdy) < 0.65f && player_spd > 0.3f) {
                        const float push_v = player_spd * 620.0f;
                        pp.body.vel_mm_s.x += static_cast<std::int64_t>((pdx / hd) * push_v * dt * 8.0f);
                        pp.body.vel_mm_s.z += static_cast<std::int64_t>((pdz / hd) * push_v * dt * 8.0f);
                        pp.body.sleeping = false;
                    }
                }
                const std::uint32_t local_bi = static_cast<std::uint32_t>(bodies_step.size());
                prop_indices.push_back(i);
                prev_vels.push_back(pp.body.vel_mm_s);
                bodies_step.push_back(pp.body);
                if (pp.has_tether) {
                    auto t_loc = pp.tether;
                    t_loc.body_a = local_bi;
                    t_loc.anchor_to_world = true;
                    tethers_step.push_back(t_loc);
                }
            }
        }

        if (!bodies_step.empty()) {
            const std::int32_t step_ms = std::clamp(static_cast<std::int32_t>(std::lround(dt * 1000.0f)), 4, 50);
            Vec3Mm flood_v{0, 0, 0};
            if (cur_p->archetype == ChunkArchetype::SubterraneanSettlement) {
                flood_v.x = 1350;
            } else if (cur_p->has_water && cur_p->portal_e) {
                flood_v.x = 380;
            }
            const std::int64_t wy_mm =
                cur_p->has_water ? effective_chunk_water_mm(*cur_p) : (std::numeric_limits<std::int64_t>::min() / 2);

            auto rock_sdf_mm = [&](Vec3Mm pos_mm) -> std::int64_t {
                const float d_m = fast_terrain_sdf_m(pos_mm);
                return static_cast<std::int64_t>(std::llround(d_m * 1000.0f));
            };

            physics::PhysicsWorld::step_rigid_bodies_and_constraints(bodies_step, tethers_step, rock_sdf_mm, step_ms,
                                                                     flood_v, wy_mm);

            std::lock_guard<std::mutex> lk(cache_mtx_);
            std::size_t ti = 0;
            for (std::size_t bi = 0; bi < prop_indices.size(); ++bi) {
                const std::size_t idx = prop_indices[bi];
                if (idx >= physics_props_.size()) continue;
                auto& dst = physics_props_[idx];
                const Vec3Mm dv{bodies_step[bi].vel_mm_s.x - prev_vels[bi].x,
                                bodies_step[bi].vel_mm_s.y - prev_vels[bi].y,
                                bodies_step[bi].vel_mm_s.z - prev_vels[bi].z};
                const float dv_mps = std::sqrt(static_cast<float>(dv.x * dv.x + dv.y * dv.y + dv.z * dv.z)) * 0.001f;
                if (dv_mps > 2.2f && out_events && dv_mps > out_events->prop_impact_mps) {
                    out_events->prop_impact_mps = dv_mps;
                    out_events->prop_impact_mat = (dst.kind == PhysicsPropKind::HangingLantern)
                                                      ? 3u
                                                      : ((dst.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u);
                    out_events->prop_pos_mm = dst.body.pos_mm;
                }
                dst.body = bodies_step[bi];
                if (dst.has_tether && ti < tethers_step.size()) {
                    dst.tether.tension_mN = tethers_step[ti++].tension_mN;
                    const float dx_t = static_cast<float>(dst.body.pos_mm.x - dst.tether.world_anchor_mm.x);
                    const float dy_t = static_cast<float>(dst.tether.world_anchor_mm.y - dst.body.pos_mm.y);
                    const float dz_t = static_cast<float>(dst.body.pos_mm.z - dst.tether.world_anchor_mm.z);
                    const float len_t = std::max(dy_t, 250.0f);
                    dst.pitch_tilt = std::clamp(dz_t / len_t, -0.55f, 0.55f);
                    dst.roll_tilt = std::clamp(-dx_t / len_t, -0.55f, 0.55f);
                }
            }
        }

        // Step active Ring-1 Jolt Voronoi fracture debris clusters & bake settled talus into Dcal (§9.3.2)
        struct ShardSyncBatch {
            std::uint32_t cluster_id{0};
            std::vector<physics::JoltShardState> states;
        };
        struct BakedTalusBatch {
            std::uint32_t cluster_id{0};
            StableId collapse_id{};
            ChunkCoord3D chunk{};
            Vec3Mm talus_world_mm{};
            std::int64_t baked_volume_mm3{0};
            geometry::SdfEditDelta talus_edit{};
        };
        std::vector<ShardSyncBatch> shard_syncs;
        std::vector<BakedTalusBatch> baked_batches;
        {
            const std::int32_t jolt_dt_ticks =
                std::clamp<std::int32_t>(static_cast<std::int32_t>(std::lround(dt * 120000.0f)), 1'200, 6'000);
            std::lock_guard<std::mutex> flk(fracture_mtx_);
            for (auto it = active_fracture_debris_.begin(); it != active_fracture_debris_.end();) {
                if (!it->debris) {
                    it = active_fracture_debris_.erase(it);
                    continue;
                }
                const auto commits = it->debris->step(combat_now, 2u, jolt_dt_ticks);
                for (const auto& c : commits) {
                    if (c.kind == physics::SemanticEventKind::ImpactDamage && out_events) {
                        const float imp_mps = static_cast<float>(c.impulse_mNs) * 0.0001f;
                        if (imp_mps > out_events->prop_impact_mps) {
                            out_events->prop_impact_mps = imp_mps;
                            out_events->prop_impact_mat = 0u;
                            Vec3Mm c_mm{};
                            if (world_position_to_mm(c.contact, &c_mm)) {
                                out_events->prop_pos_mm = c_mm;
                            }
                        }
                    }
                }
                if (it->debris->baked) {
                    const auto talus_ed = it->debris->build_conserved_talus_edit(combat_now, 0u);
                    const Vec3Mm talus_world_mm{it->chunk.x * kChunkExtentMm + talus_ed.local_center_mm.x,
                                                it->chunk.y * kChunkExtentMm + talus_ed.local_center_mm.y,
                                                it->chunk.z * kChunkExtentMm + talus_ed.local_center_mm.z};
                    ++baked_talus_count_;
                    last_baked_talus_volume_mm3_ = it->debris->baked_volume_mm3;
                    last_baked_talus_radius_mm_ = talus_ed.radius_mm;
                    baked_batches.push_back(BakedTalusBatch{it->cluster_id, it->collapse_id, it->chunk, talus_world_mm,
                                                            it->debris->baked_volume_mm3, talus_ed});
                    it = active_fracture_debris_.erase(it);
                } else {
                    shard_syncs.push_back(ShardSyncBatch{it->cluster_id, it->debris->snapshot_shards()});
                    ++it;
                }
            }
        }
        if (!shard_syncs.empty()) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const auto& batch : shard_syncs) {
                for (auto& pp : physics_props_) {
                    if (!pp.jolt_driven || pp.fracture_cluster_id != batch.cluster_id) continue;
                    if (pp.fracture_shard_index < batch.states.size()) {
                        const auto& st = batch.states[pp.fracture_shard_index];
                        pp.body.prev_pos_mm = pp.body.pos_mm;
                        pp.body.pos_mm = st.pos_mm;
                        pp.body.vel_mm_s = st.vel_mm_s;
                        pp.body.sleeping = st.sleeping;
                    }
                }
            }
        }
        for (const auto& bb : baked_batches) {
            commit_baked_talus_to_world(bb.chunk, bb.collapse_id, bb.talus_edit, bb.talus_world_mm, bb.cluster_id,
                                        true);
            if (out_events) {
                out_events->talus_baked_this_frame = true;
                out_events->talus_baked_volume_mL = bb.baked_volume_mm3 / 1'000LL;
                out_events->talus_baked_radius_mm = bb.talus_edit.radius_mm;
            }
        }

        // Step incandescent 3D hammer-strike ballistic sparks
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (std::size_t si = 0; si < spark_particles_.size();) {
            auto& sp = spark_particles_[si];
            sp.life_s -= dt;
            if (sp.life_s <= 0.0f) {
                spark_particles_.erase(spark_particles_.begin() + static_cast<std::ptrdiff_t>(si));
                continue;
            }
            sp.vy -= 9.81f * dt;
            sp.pos_mm.x += static_cast<std::int64_t>(std::llround(static_cast<double>(sp.vx * dt) * 1000.0));
            sp.pos_mm.y += static_cast<std::int64_t>(std::llround(static_cast<double>(sp.vy * dt) * 1000.0));
            sp.pos_mm.z += static_cast<std::int64_t>(std::llround(static_cast<double>(sp.vz * dt) * 1000.0));
            ++si;
        }
    }
}

} // namespace islwe::runtime
