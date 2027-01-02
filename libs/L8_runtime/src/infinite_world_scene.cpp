#include "infinite_world_geom_helpers.hpp"
#include "infinite_world_places.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace islwe::runtime {

using namespace detail;

namespace {

// Things have small numbers of their own.
StableId picture_id(const LivePhysicsProp& pp) noexcept {
    return {0xFFFF'FFFF'0000'0000ull | pp.twin, pp.body.id};
}

// A body that walks looks where it goes. One that stands looks where its mind is, and one that was hit or carried away
// does not turn for that.
constexpr float kStirsMps = 0.15f, kWalksMps = 0.38f, kRunsMps = 6.0f;
constexpr float kOffItsWayRad = 0.07f; // 4 degrees
constexpr float kTurnsRadPerS = 12.0f;

constexpr float kSeenM = 98.0f; // All rock nearer than this is there, and the veil ends before it
// Whoever is nearer than this is there, because their room is. What shines of them comes up before, and not at once.
constexpr float kFolkSeenM = 2.0f * 32.768f;
constexpr float kFolkInFullM = 44.0f;

float front_on_its_way(float front, float way, float mps) noexcept {
    if (mps < kWalksMps || mps > kRunsMps) return front;
    return wrap_angle_pi(way + std::clamp(wrap_angle_pi(front - way), -kOffItsWayRad, kOffItsWayRad));
}

float way_of(Vec3Mm from, Vec3Mm to) noexcept {
    return det_atan2_f(static_cast<float>(to.x - from.x), static_cast<float>(from.z - to.z));
}

} // namespace

void InfiniteWorldStreamer::follow_bodies_locked(float dt) {
    constexpr std::int64_t kFarMm = 1'500; // Farther in one step it was put there, and did not go
    std::vector<FollowedBody> now;
    now.reserve(followed_.size() + 16u);
    const auto follow = [&](StableId id, const BodyInPicture& at) {
        FollowedBody body{id, at, at, 0.0f};
        if (const FollowedBody* const before = followed_body_locked(id)) {
            const BodyInPicture& from = before->to;
            const Vec3Mm by{at.at_mm.x - from.at_mm.x, at.at_mm.y - from.at_mm.y, at.at_mm.z - from.at_mm.z};
            if (std::max({std::llabs(by.x), std::llabs(by.y), std::llabs(by.z)}) <= kFarMm) {
                body.from = from;
                const bool goes = by.x != 0 || by.z != 0; // Most stand still
                if (goes) body.mps = det_hypot_f(static_cast<float>(by.x), static_cast<float>(by.z)) * 0.001f / dt;
                const float way = goes ? way_of(from.at_mm, at.at_mm) : 0.0f;
                const float wish = body.mps >= kStirsMps && body.mps <= kRunsMps ? way : at.front;
                const float turn =
                    std::clamp(wrap_angle_pi(wish - from.front), -kTurnsRadPerS * dt, kTurnsRadPerS * dt);
                body.to.front = front_on_its_way(wrap_angle_pi(from.front + turn), way, body.mps);
            }
        }
        now.push_back(body);
    };
    for (const auto& e : population().inhabitants)
        if (e.active && e.level >= world::RealizationTier::R3) follow(e.id, {e.pos_mm, e.yaw, e.walk_cycle_phase});
    for (const auto& pp : population().things)
        if (pp.active && pp.level >= world::RealizationTier::R3) follow(picture_id(pp), {pp.body.pos_mm, 0.0f, 0.0f});
    std::stable_sort(now.begin(), now.end(), [](const FollowedBody& a, const FollowedBody& b) { return a.id < b.id; });
    followed_ = std::move(now);
}

const InfiniteWorldStreamer::FollowedBody* InfiniteWorldStreamer::followed_body_locked(StableId id) const {
    const auto it = std::lower_bound(followed_.begin(), followed_.end(), id,
                                     [](const FollowedBody& body, StableId wanted) { return body.id < wanted; });
    return it != followed_.end() && it->id == id ? &*it : nullptr;
}

std::optional<BodyInPicture> InfiniteWorldStreamer::body_in_picture_locked(StableId id, float between_steps) const {
    const FollowedBody* const body = followed_body_locked(id);
    if (body == nullptr) return std::nullopt;
    const auto& [same_id, from, to, mps] = *body;
    const double part = std::clamp(between_steps, 0.0f, 1.0f);
    const auto mix = [&](std::int64_t a, std::int64_t b) {
        return a + std::llround(static_cast<double>(b - a) * part);
    };
    const auto turn = [&](float a, float b) {
        return wrap_angle_pi(a + wrap_angle_pi(b - a) * static_cast<float>(part));
    };
    return BodyInPicture{{mix(from.at_mm.x, to.at_mm.x), mix(from.at_mm.y, to.at_mm.y), mix(from.at_mm.z, to.at_mm.z)},
                         front_on_its_way(turn(from.front, to.front), way_of(from.at_mm, to.at_mm), mps),
                         turn(from.walk_phase, to.walk_phase)};
}

std::optional<BodyInPicture> InfiniteWorldStreamer::body_in_picture(StableId id, float between_steps) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return body_in_picture_locked(id, between_steps);
}

// =============================================================================
// High-Performance Scene Gather:
//   - Two-pass ordering: [0 . shadow_index_count) = near shadow casters (r <= 1 + entities)
//                        [shadow_index_count . end) = frustum-culled distant LOD1/LOD2 + water + viewmodel.
//   - Cuts 6-face shadow cubemap triangle load by 6x-10x and main pass by 2.5x.
//   - Closes each opening to a neighbour whose mesh is not there yet. Nothing else of such a seam is closed.
// =============================================================================
void InfiniteWorldStreamer::build_render_scene(
    float time_s, float cam_lx, float cam_ly, float cam_lz, float ch4_halo, float piezo_flash, float silt_turbidity,
    float /*shade_mode*/, std::vector<render::GpuPresentationVertex>& verts_out,
    std::vector<std::uint32_t>& indices_out, render::SceneLightsUbo& lights_out, std::uint32_t* shadow_index_count_out,
    const std::array<float, 16>* view_proj_cull, const FpsControllerState* viewmodel_ctrl, float cam_yaw,
    float cam_pitch, const ScenePresentationOptions* pres_opts) {
    init_subject_templates();

    verts_out.clear();
    indices_out.clear();
    lights_out = render::SceneLightsUbo{};
    std::uint32_t scene_tpl_mask = 0u;
    LodRenderStats stats{};
    stats.last_lod0_mesh_ms = last_lod0_mesh_ms_.load(std::memory_order_relaxed);
    std::uint32_t static_total_tris = 0u;
    std::uint32_t static_shadow_tris = 0u;
    const bool use_static_gpu =
        (pres_opts != nullptr && pres_opts->static_gpu_renderer != nullptr &&
         pres_opts->static_chunk_draws_out != nullptr && pres_opts->static_gpu_renderer->initialized());
    if (pres_opts && pres_opts->static_chunk_draws_out) pres_opts->static_chunk_draws_out->clear();
    if (pres_opts && pres_opts->static_shadow_chunk_draws_out) pres_opts->static_shadow_chunk_draws_out->clear();

    struct RankedLight {
        bool in_view{};   // Its light may fall on something in the picture
        float sort_key{}; // Less for what matters more to the picture
        std::uint64_t id{};
        std::array<float, 4> at{};
        std::array<float, 4> light{};
    };
    std::vector<RankedLight> all_lights;
    std::vector<WorldLightPoint> place_lights; // In metres from the chunk of the player
    const float flame_flickers = std::min(0.02f, pres_opts ? std::max(pres_opts->flicker_cap_frac, 0.0f) : 0.02f);
    const auto push_shine = [&](std::uint64_t id, float lx, float ly, float lz, const Shine& s, bool of_folk = false) {
        ly += s.up_m;
        const float dx = lx - cam_lx, dy = ly - cam_ly, dz = lz - cam_lz;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d >= (of_folk ? kFolkSeenM : kSeenM + s.reach_m)) return;
        const Aabb3f around{lx - s.reach_m, ly - s.reach_m, lz - s.reach_m,
                            lx + s.reach_m, ly + s.reach_m, lz + s.reach_m};
        const bool may_fall_into_view = !view_proj_cull || frustum_intersects_aabb(*view_proj_cull, around);
        float candela = s.candela;
        if (s.burns) candela *= 1.0f + flame_flickers * std::sin(time_s * 7.1f + static_cast<float>(id % 628u) * 0.01f);
        if (of_folk) candela *= std::min((kFolkSeenM - d) / (kFolkSeenM - kFolkInFullM), 1.0f);
        all_lights.push_back({may_fall_into_view,
                              d / std::pow(s.candela, 0.25f),
                              std::max<std::uint64_t>(id, 1u),
                              {lx, ly, lz, s.reach_m},
                              {s.rgb[0], s.rgb[1], s.rgb[2], candela}});
    };
    const auto number_of = [](auto... parts) { // The same for the same light in each picture, and for no other
        std::uint64_t h = 0xCBF29CE484222325ull;
        const auto take = [&h](std::uint64_t part) {
            h ^= part;
            h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ull;
            h = (h ^ (h >> 27u)) * 0x94D049BB133111EBull;
            h ^= h >> 31u;
        };
        (take(static_cast<std::uint64_t>(parts)), ...);
        return h;
    };

    const ChunkCoord3D cur_origin = origin_chunk();
    const int max_shell = (max_cached_meshes_ >= 48u) ? 3 : 1;
    MacroCoord macro_snap{};
    bool drain_gpu_clear = false;
    std::vector<render::RenderChunkMeshKey> drain_gpu_evictions;
    std::shared_ptr<HeroLodMeshEntry> hero_snap;
    std::array<float, 3> hero_move{}; // From its chunk to that of the player

    struct SelectedChunk {
        int dx{}, dy{}, dz{}, r{};
        ChunkCoord3D c{};
        std::shared_ptr<ChunkMeshEntry> mesh;
        std::shared_ptr<const ChunkPlan> plan;
        std::optional<render::RenderChunkMeshKey> on_gpu = std::nullopt; // What the graphics card draws of it
        bool waits = false;  // For its upload, and nothing of it is there yet
        bool in_view = true; // Else only its shadow may fall into the view
    };
    std::vector<SelectedChunk> near_chunks;
    std::vector<SelectedChunk> far_chunks;
    std::vector<SelectedChunk> out_of_view;
    std::set<ChunkCoord3D> resident_coords;

    struct RenderEntitySnap {
        StableId id{};
        InteractiveKind kind{InteractiveKind::NpcExplorer};
        std::uint8_t subtype{0};
        bool toggled{false};
        Vec3Mm pos_mm{};
        float yaw{0.0f};
        float walk_cycle_phase{0.0f};
        float windup_s{0.0f};
        std::int64_t rail_max_mm{0};
        std::uint32_t twin{0};
    };
    std::vector<RenderEntitySnap> visible_entities;
    std::vector<ThrownProjectile> active_projs;
    std::vector<ChalkBlazeMark> local_blazes;
    std::vector<GuidelineAnchor> local_anchors;
    std::vector<world::RubbleHeap> local_talus;
    std::vector<TimberShoringPost> local_shoring;
    std::vector<LivePhysicsProp> local_phys_props;
    std::vector<SparkBurstParticle> local_sparks;
    std::map<ChunkCoord3D, std::int64_t> gate_ways_snap;
    float cur_wind_vx = 0.25f, cur_wind_vy = 0.0f, cur_wind_vz = -0.18f;
    bool snap_has_bc = false;
    bool snap_beacon_on = false;
    Vec3Mm snap_bc_mm{};
    std::vector<Vec3Mm> snap_beacon_path_mm;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        macro_snap = macro_shift_;
        if (use_static_gpu) {
            drain_gpu_clear = pending_gpu_clear_all_;
            pending_gpu_clear_all_ = false;
            drain_gpu_evictions.swap(pending_gpu_evictions_);
        }
        stats.pending_jobs = static_cast<std::uint32_t>(in_flight_.size());
        for (const auto& [gc, open] : gate_open_states_)
            gate_ways_snap[gc] = gate_way_us_locked(gc);
        // The fine patch lies on the rock of its chunk, so it is drawn with that state of the rock only. Around a
        // player in changed rock it stays until the next one is there: without it they see through the rock.
        if (hero_lod_mesh_ && !hero_lod_mesh_->indices.empty()) {
            const ChunkCoord3D at{hero_lod_mesh_->coord.x - origin_chunk_.x, hero_lod_mesh_->coord.y - origin_chunk_.y,
                                  hero_lod_mesh_->coord.z - origin_chunk_.z};
            const auto shell = std::max({std::llabs(at.x), std::llabs(at.y), std::llabs(at.z)});
            const auto under = shell == 0 ? mesh_to_draw_locked(origin_chunk_, 0) : nullptr;
            if (hero_lod_mesh_->changed_around_mm
                    ? shell <= 1
                    : shell == 0 && (!under || under->edit_epoch == hero_lod_mesh_->edit_epoch)) {
                hero_snap = hero_lod_mesh_;
                hero_move = {static_cast<float>(at.x) * kChunkM, static_cast<float>(at.y) * kChunkM,
                             static_cast<float>(at.z) * kChunkM};
            }
        }

        for (int dz = -max_shell; dz <= max_shell; ++dz) {
            for (int dy = -max_shell; dy <= max_shell; ++dy) {
                for (int dx = -max_shell; dx <= max_shell; ++dx) {
                    const int r = std::max({std::abs(dx), std::abs(dy), std::abs(dz)});
                    const ChunkCoord3D c{origin_chunk_.x + dx, origin_chunk_.y + dy, origin_chunk_.z + dz};

                    // Also of what is out of view: its lights may fall into the view.
                    if (auto pit = plans_.find(c); pit != plans_.end() && pit->second.plan) {
                        const auto& p = *pit->second.plan;
                        const float ch_ox = static_cast<float>(dx) * kChunkM;
                        const float ch_oy = static_cast<float>(dy) * kChunkM;
                        const float ch_oz = static_cast<float>(dz) * kChunkM;
                        if (dx == 0 && dy == 0 && dz == 0) {
                            cur_wind_vx = p.wind_vx;
                            cur_wind_vy = p.wind_vy;
                            cur_wind_vz = p.wind_vz;
                        }
                        if (p.has_water && std::max({std::abs(dx), std::abs(dy), std::abs(dz)}) <= 1) {
                            const float w_delta = sluice_water_deltas_.count(c) ? sluice_water_deltas_.at(c) : 0.0f;
                            const auto i = static_cast<std::size_t>(std::int64_t{dx} + 1 + 3 * (std::int64_t{dy} + 1) +
                                                                    9 * (std::int64_t{dz} + 1));
                            lights_out.water_levels[i / 4u][i % 4u] = ch_oy + p.water_ly + w_delta;
                        }
                        for (std::size_t i = 0; i < p.lights.size(); ++i) {
                            auto l = p.lights[i];
                            l.lx += ch_ox;
                            l.ly += ch_oy;
                            l.lz += ch_oz;
                            l.hangs_from_ly += ch_oy;
                            push_shine(number_of(c.x, c.y, c.z, i), l.lx, l.ly, l.lz, shine_of_place(l));
                            place_lights.push_back(l);
                        }
                    }

                    const std::shared_ptr<ChunkMeshEntry> chosen = mesh_to_draw_locked(c, r);
                    if (chosen) {
                        resident_coords.insert(c);
                        if (chosen->lod == 0u)
                            ++stats.lod0_chunks;
                        else if (chosen->lod == 1u)
                            ++stats.lod1_chunks;
                        else
                            ++stats.lod2_chunks;

                        // View-frustum cull chunks outside r == 0 when view_proj_cull is provided.
                        bool in_view = true;
                        if (view_proj_cull && r >= 1) {
                            const float bx0 = static_cast<float>(dx) * kChunkM - 3.0f;
                            const float by0 = static_cast<float>(dy) * kChunkM - 3.0f;
                            const float bz0 = static_cast<float>(dz) * kChunkM - 3.0f;
                            const Aabb3f cbox{
                                bx0, by0, bz0, bx0 + kChunkM + 6.0f, by0 + kChunkM + 6.0f, bz0 + kChunkM + 6.0f};
                            if (!frustum_intersects_aabb(*view_proj_cull, cbox)) {
                                ++stats.culled_chunks;
                                in_view = false;
                                // Keep r == 1 shadow casters only if within lantern shadow radius (28m)
                                const float cx_mid = bx0 + 19.4f, cy_mid = by0 + 19.4f, cz_mid = bz0 + 19.4f;
                                const float d2 = (cx_mid - cam_lx) * (cx_mid - cam_lx) +
                                                 (cy_mid - cam_ly) * (cy_mid - cam_ly) +
                                                 (cz_mid - cam_lz) * (cz_mid - cam_lz);
                                if (r > 1 || (use_static_gpu && d2 > 42.0f * 42.0f)) {
                                    if (use_static_gpu)
                                        out_of_view.push_back({.dx = dx,
                                                               .dy = dy,
                                                               .dz = dz,
                                                               .r = r,
                                                               .c = c,
                                                               .mesh = chosen,
                                                               .plan = nullptr,
                                                               .in_view = false});
                                    continue;
                                }
                            }
                        }

                        std::shared_ptr<const ChunkPlan> p_ptr;
                        if (r <= 1) {
                            if (auto pit = plans_.find(c); pit != plans_.end() && pit->second.plan)
                                p_ptr = pit->second.plan;
                        }
                        if (r <= 1)
                            near_chunks.push_back({.dx = dx,
                                                   .dy = dy,
                                                   .dz = dz,
                                                   .r = r,
                                                   .c = c,
                                                   .mesh = chosen,
                                                   .plan = p_ptr,
                                                   .in_view = in_view});
                        else
                            far_chunks.push_back({dx, dy, dz, r, c, chosen, nullptr});
                    }
                }
            }
        }

        const float between = pres_opts ? pres_opts->between_steps : 1.0f;
        const auto is_seen = [&](world::RealizationTier level, bool shines, Vec3Mm at_mm) {
            if (level >= world::RealizationTier::R3 || !is_to_be_seen(level, shines))
                return is_to_be_seen(level, shines);
            const auto at = mm_to_chunk_local_f(at_mm, cur_origin);
            return std::hypot(at[0] - cam_lx, at[1] - cam_ly, at[2] - cam_lz) < kFolkSeenM;
        };
        for (const auto& e : population().inhabitants) {
            if (e.active && is_seen(e.level, shine_of(e.kind, e.subtype).has_value(), e.pos_mm)) {
                auto at =
                    body_in_picture_locked(e.id, between).value_or(BodyInPicture{e.pos_mm, e.yaw, e.walk_cycle_phase});
                if (between >= 1.0f) at.at_mm = e.pos_mm; // Somebody may have moved it since the step
                visible_entities.push_back(RenderEntitySnap{e.id, e.kind, e.subtype, e.toggled, at.at_mm, at.front,
                                                            at.walk_phase, e.windup_s, e.rail_max_mm, e.twin});
            }
        }
        active_projs = projectiles_;
        for (auto& pr : active_projs) {
            if (pr.settled || pr.life_s >= kFlareLifeS) continue; // At rest, or not yet on its way
            const double back_mm = (1.0 - between) * kEnvStepTicks20Hz / 120.0;
            pr.pos_mm.x -= std::llround(pr.vx * back_mm);
            pr.pos_mm.y -= std::llround(pr.vy * back_mm);
            pr.pos_mm.z -= std::llround(pr.vz * back_mm);
        }
        for (const auto& b : chalk_blazes_) {
            if (std::llabs(b.chunk.x - origin_chunk_.x) <= 1 && std::llabs(b.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(b.chunk.z - origin_chunk_.z) <= 1) {
                local_blazes.push_back(b);
            }
        }
        local_anchors = guideline_anchors_;
        for (const auto& tm : population().heaps) {
            if (std::llabs(tm.chunk.x - origin_chunk_.x) <= 2 && std::llabs(tm.chunk.y - origin_chunk_.y) <= 2 &&
                std::llabs(tm.chunk.z - origin_chunk_.z) <= 2) {
                local_talus.push_back(tm);
            }
        }
        for (const auto& sp : shoring_posts_) {
            if (std::llabs(sp.chunk.x - origin_chunk_.x) <= 1 && std::llabs(sp.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(sp.chunk.z - origin_chunk_.z) <= 1) {
                local_shoring.push_back(sp);
            }
        }
        for (const auto& pp : population().things) {
            if (!pp.active || !is_seen(pp.level, pp.lit && pp.kind == PhysicsPropKind::HangingLantern, pp.body.pos_mm))
                continue;
            local_phys_props.push_back(pp);
            if (const auto at = body_in_picture_locked(picture_id(pp), between); at && between < 1.0f)
                local_phys_props.back().body.pos_mm = at->at_mm;
        }
        local_sparks = spark_particles_;
        snap_has_bc = has_breadcrumb_;
        snap_beacon_on = beacon_active_;
        snap_bc_mm = breadcrumb_mm_;
        snap_beacon_path_mm = beacon_path_mm_;
    }

    // Front-to-back sorting maximizes hardware Early-Z rejection of occluded cavern chunks (A-06).
    auto chunk_dist2_to_cam = [&](const SelectedChunk& sc) noexcept -> float {
        const float cx_m = (static_cast<float>(sc.dx) + 0.5f) * kChunkM - cam_lx;
        const float cy_m = (static_cast<float>(sc.dy) + 0.5f) * kChunkM - cam_ly;
        const float cz_m = (static_cast<float>(sc.dz) + 0.5f) * kChunkM - cam_lz;
        return cx_m * cx_m + cy_m * cy_m + cz_m * cz_m;
    };
    auto front_to_back_cmp = [&](const SelectedChunk& a, const SelectedChunk& b) noexcept {
        const float da = chunk_dist2_to_cam(a);
        const float db = chunk_dist2_to_cam(b);
        if (da != db) return da < db;
        if (a.dz != b.dz) return a.dz < b.dz;
        if (a.dy != b.dy) return a.dy < b.dy;
        return a.dx < b.dx;
    };
    std::sort(near_chunks.begin(), near_chunks.end(), front_to_back_cmp);
    std::sort(far_chunks.begin(), far_chunks.end(), front_to_back_cmp);

    // Pre-count reserve -> ZERO mid-frame std::vector reallocations.
    std::size_t est_v = 8192u, est_i = 24576u;
    for (const auto& sc : near_chunks) {
        if (!use_static_gpu) {
            est_v += sc.mesh->vertices.size();
            est_i += sc.mesh->indices.size();
        }
        est_v += sc.mesh->water_vertices.size() + 128u;
        est_i += sc.mesh->water_indices.size() + 384u;
    }
    for (const auto& sc : far_chunks) {
        if (!use_static_gpu) {
            est_v += sc.mesh->vertices.size();
            est_i += sc.mesh->indices.size();
        }
        est_v += sc.mesh->water_vertices.size() + 64u;
        est_i += sc.mesh->water_indices.size() + 192u;
    }
    verts_out.reserve(est_v);
    indices_out.reserve(est_i);

    if (use_static_gpu) {
        if (drain_gpu_clear) {
            pres_opts->static_gpu_renderer->clear_chunk_meshes();
        }
    }

    const FrustumPlanes dyn_frustum = view_proj_cull ? make_frustum_planes(*view_proj_cull) : FrustumPlanes{};
    const bool cull_objects =
        (view_proj_cull != nullptr) && (pres_opts == nullptr || pres_opts->enable_object_frustum_culling);
    const bool shadows_active = (shadow_index_count_out != nullptr) || (pres_opts == nullptr) ||
                                (pres_opts->static_shadow_chunk_draws_out != nullptr);
    auto should_emit = [&](float lx, float ly, float lz, float rad, bool casts_shadow) noexcept -> bool {
        if (!cull_objects) return true;
        if (dyn_frustum.intersects_sphere(lx, ly, lz, rad + 0.75f)) return true;
        if (casts_shadow && !use_static_gpu) return true; // Then all of it stands in the way of the lights.
        if (casts_shadow && shadows_active) {
            const float dx = lx - cam_lx, dy = ly - cam_ly, dz = lz - cam_lz;
            return (dx * dx + dy * dy + dz * dz) <= 22.0f * 22.0f;
        }
        return false;
    };

    // Meshes go to the graphics card a few in each frame, those in view first, and of them the nearest. At the start
    // all in view go at once, because the player waits for them. Until its turn a chunk is drawn as it is there: before
    // the last change of its rock, or in another level. One of which nothing is there counts as not loaded, and its
    // neighbours close the way to it.
    std::set<render::RenderChunkMeshKey> new_ones, stand_ins;
    std::uint32_t static_uploads_this_frame = 0u;
    const std::uint32_t max_static_uploads = pres_opts ? pres_opts->max_static_gpu_uploads_per_frame : 0u;
    const bool all_in_view = pres_opts && pres_opts->all_in_view_at_once;
    const auto key_of = [&](const SelectedChunk& sc, std::uint8_t lod) {
        return render::RenderChunkMeshKey{macro_snap.x, macro_snap.y, macro_snap.z, sc.c.x, sc.c.y, sc.c.z, lod};
    };
    const auto find_on_gpu = [&](SelectedChunk& sc) {
        for (const std::uint8_t lod : {sc.mesh->lod, std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}}) {
            if (!pres_opts->static_gpu_renderer->has_chunk_mesh(key_of(sc, lod))) continue;
            sc.on_gpu = key_of(sc, lod);
            stand_ins.insert(*sc.on_gpu);
            return;
        }
    };
    auto bring_to_gpu = [&](SelectedChunk& sc) {
        if (sc.mesh->indices.empty()) return;
        auto& gpu = *pres_opts->static_gpu_renderer;
        const render::RenderChunkMeshKey key = key_of(sc, sc.mesh->lod);
        const std::uint64_t gen = sc.mesh->edit_epoch + 1u;
        const bool is_there = gpu.has_chunk_mesh(key, gen);
        if (is_there || max_static_uploads == 0u || sc.r == 0 || (all_in_view && sc.in_view) ||
            static_uploads_this_frame < max_static_uploads) {
            if (gpu.upload_chunk_mesh(key, gen, sc.mesh->vertices, sc.mesh->indices).ok()) {
                if (!is_there) ++static_uploads_this_frame;
                sc.on_gpu = key;
                new_ones.insert(key);
            }
            return;
        }
        find_on_gpu(sc);
        if (sc.on_gpu) return;
        sc.waits = true;
        resident_coords.erase(sc.c);
    };
    if (use_static_gpu) {
        for (auto& sc : near_chunks)
            if (sc.in_view) bring_to_gpu(sc);
        for (auto& sc : far_chunks)
            bring_to_gpu(sc);
        for (auto& sc : near_chunks)
            if (!sc.in_view) bring_to_gpu(sc);
        // What the player may turn to goes up in the frames that have nothing else to bring.
        if (max_static_uploads > 0u && static_uploads_this_frame == 0u) {
            std::sort(out_of_view.begin(), out_of_view.end(), front_to_back_cmp);
            for (auto& sc : out_of_view)
                bring_to_gpu(sc);
        }
        for (auto& sc : out_of_view)
            if (!sc.on_gpu && !sc.mesh->indices.empty()) find_on_gpu(sc);
        // What stands in the way of light does so also where nobody looks.
        if (auto* const in_the_way = pres_opts->static_shadow_chunk_draws_out) {
            for (const auto* const list : {&near_chunks, &far_chunks, &out_of_view})
                for (const auto& sc : *list)
                    if (sc.on_gpu)
                        in_the_way->push_back(
                            {*sc.on_gpu,
                             {static_cast<float>(sc.dx) * kChunkM, static_cast<float>(sc.dy) * kChunkM,
                              static_cast<float>(sc.dz) * kChunkM}});
        }
        // What stands in for a chunk that waits goes when its turn has come.
        std::vector<render::RenderChunkMeshKey> later;
        for (const auto& key : drain_gpu_evictions) {
            if (stand_ins.contains(key)) {
                later.push_back(key);
            } else if (!new_ones.contains(key)) {
                pres_opts->static_gpu_renderer->evict_chunk_mesh(key);
            }
        }
        if (!later.empty()) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            pending_gpu_evictions_.insert(pending_gpu_evictions_.end(), later.begin(), later.end());
        }
    }
    auto append_chunk_solid = [&](const SelectedChunk& sc, bool is_near_shadow_caster) {
        if (sc.waits) return;
        scene_tpl_mask |= sc.mesh->template_mask;
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;

        if (sc.on_gpu) {
            const auto tris = static_cast<std::uint32_t>(sc.mesh->indices.size() / 3u);
            if (sc.in_view) {
                pres_opts->static_chunk_draws_out->push_back({*sc.on_gpu, {ox, oy, oz}});
                static_total_tris += tris;
            }
            if (is_near_shadow_caster) static_shadow_tris += tris;
        } else {
            const auto vbase = static_cast<std::uint32_t>(verts_out.size());
            for (const auto& v : sc.mesh->vertices) {
                auto rv = v;
                rv.x += ox;
                rv.y += oy;
                rv.z += oz;
                verts_out.push_back(rv);
            }
            for (std::uint32_t i : sc.mesh->indices)
                indices_out.push_back(vbase + i);
        }

        // Seal any open portal whose neighbor chunk has NO resident mesh yet -> ZERO exposure to empty void.
        const ChunkCoord3D ncoords[6] = {
            {sc.c.x - 1, sc.c.y, sc.c.z}, {sc.c.x + 1, sc.c.y, sc.c.z}, {sc.c.x, sc.c.y - 1, sc.c.z},
            {sc.c.x, sc.c.y + 1, sc.c.z}, {sc.c.x, sc.c.y, sc.c.z - 1}, {sc.c.x, sc.c.y, sc.c.z + 1},
        };
        for (int face = 0; face < 6; ++face) {
            const auto& cap = sc.mesh->frontier_caps[static_cast<std::size_t>(face)];
            if (cap.indices.empty() || resident_coords.count(ncoords[face])) continue;
            const auto cb = static_cast<std::uint32_t>(verts_out.size());
            for (const auto& cv : cap.vertices) {
                auto rv = cv;
                rv.x += ox;
                rv.y += oy;
                rv.z += oz;
                verts_out.push_back(rv);
            }
            for (std::uint32_t ci : cap.indices)
                indices_out.push_back(cb + ci);
        }
    };

    // Render near-field 256 mm HeroLOD surface patch for active origin chunk (§7.2 #1)
    render::RockInPicture rock{};
    if (hero_snap && !hero_snap->indices.empty()) {
        const auto hbase = static_cast<std::uint32_t>(verts_out.size());
        rock.first_index = static_cast<std::uint32_t>(indices_out.size());
        rock.index_count = static_cast<std::uint32_t>(hero_snap->indices.size());
        rock.box = {{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
        const Vec3Mm around = hero_snap->changed_around_mm.value_or(Vec3Mm{});
        rock.state = number_of(hero_snap->coord.x, hero_snap->coord.y, hero_snap->coord.z, hero_snap->edit_epoch,
                               around.x, around.y, around.z);
        for (auto v : hero_snap->vertices) {
            v.x += hero_move[0];
            v.y += hero_move[1];
            v.z += hero_move[2];
            verts_out.push_back(v);
            rock.box.lo = {std::min(rock.box.lo[0], v.x), std::min(rock.box.lo[1], v.y), std::min(rock.box.lo[2], v.z)};
            rock.box.hi = {std::max(rock.box.hi[0], v.x), std::max(rock.box.hi[1], v.y), std::max(rock.box.hi[2], v.z)};
        }
        for (std::uint32_t idx : hero_snap->indices) {
            indices_out.push_back(hbase + idx);
        }
        stats.hero_lod_verts = static_cast<std::uint32_t>(hero_snap->vertices.size());
    }
    if (pres_opts && pres_opts->rock_in_picture_out) *pres_opts->rock_in_picture_out = rock;

    // PASS A: Near LOD0 Solid Terrain + Shadow-Casting 3D Entities/Gates/Hoists/Minecarts.
    for (const auto& sc : near_chunks) {
        append_chunk_solid(sc, true);
        const auto plan = sc.plan ? sc.plan : ensure_plan_impl(sc.c.x, sc.c.y, sc.c.z, nullptr, false);
        const float ch_ox = static_cast<float>(sc.dx) * kChunkM;
        const float ch_oy = static_cast<float>(sc.dy) * kChunkM;
        const float ch_oz = static_cast<float>(sc.dz) * kChunkM;
        if (plan->has_portcullis_gate) {
            const std::int64_t way_us = gate_ways_snap.count(sc.c) ? gate_ways_snap.at(sc.c) : 0LL;
            const auto gate_it = std::find_if(plan->prop_colliders.begin(), plan->prop_colliders.end(),
                                              [](const SolidColliderMm& c) { return c.is_gate; });
            const float gx_l =
                ch_ox + ((gate_it != plan->prop_colliders.end()) ? static_cast<float>(gate_it->local_mm.x) * 0.001f
                                                                 : plan->portal_n_u);
            const float gz_l =
                ch_oz +
                ((gate_it != plan->prop_colliders.end()) ? static_cast<float>(gate_it->local_mm.z) * 0.001f : 3.2f);
            const float ghx = (gate_it != plan->prop_colliders.end())
                                  ? static_cast<float>(gate_it->half_extents_mm.x) * 0.001f
                                  : 3.1f;
            const float ghy = (gate_it != plan->prop_colliders.end())
                                  ? static_cast<float>(gate_it->half_extents_mm.y) * 0.001f
                                  : 2.15f;
            const float gy_shut_mid =
                ch_oy + ((gate_it != plan->prop_colliders.end()) ? static_cast<float>(gate_it->local_mm.y) * 0.001f
                                                                 : (plan->floor_ly + 2.15f));
            const float lift =
                std::max(3.85f, 2.0f * ghy - 0.35f) * (static_cast<float>(way_us) / static_cast<float>(kGateWayUs));
            const float gy_mid = gy_shut_mid + lift;
            const float cull_r = std::max(4.5f, det_hypot_f(ghx, ghy) + 0.5f);
            if (should_emit(gx_l, gy_mid, gz_l, cull_r, true)) {
                const float bar_hx = std::max(0.5f, ghx - 0.08f);
                append_box_mesh(verts_out, indices_out, gx_l, gy_mid + ghy - 0.14f, gz_l, bar_hx, 0.14f, 0.14f, 3u,
                                0.36f, 0.38f, 0.42f, 0.15f);
                const int cross_n = std::max(1, static_cast<int>(std::floor((2.0f * ghy) / 2.4f)));
                for (int ci = 0; ci < cross_n; ++ci) {
                    const float frac = static_cast<float>(ci + 1) / static_cast<float>(cross_n + 1);
                    const float cy_bar = (gy_mid - ghy) + frac * (2.0f * ghy);
                    append_box_mesh(verts_out, indices_out, gx_l, cy_bar, gz_l, bar_hx, 0.10f, 0.12f, 3u, 0.36f, 0.38f,
                                    0.42f, 0.15f);
                }
                const int half_bars = std::max(4, static_cast<int>(std::floor((bar_hx - 0.10f) / 0.68f)));
                const float bar_step = (bar_hx - 0.10f) / static_cast<float>(half_bars);
                for (int bi = -half_bars; bi <= half_bars; ++bi) {
                    append_box_mesh(verts_out, indices_out, gx_l + static_cast<float>(bi) * bar_step, gy_mid, gz_l,
                                    0.055f, ghy, 0.055f, 3u, 0.40f, 0.42f, 0.46f, 0.15f);
                }
            }
        }
        // Banners that hang in halls
        const auto& tpl_banner = subject_templates_[kTplXpbdBanner];
        const bool as_drawn = generator() >= config::WorldGenerator::V370;
        const bool banner_hangs = !as_drawn || plan->archetype != ChunkArchetype::SubterraneanSettlement ||
                                  (plan->settlement_district_role == 0u && stands(*plan, kHoldHall));
        if ((plan->archetype == ChunkArchetype::AncientDungeon ||
             plan->archetype == ChunkArchetype::SubterraneanSettlement) &&
            sc.r <= 1 && !tpl_banner.verts.empty() && banner_hangs) {
            const float bx_l =
                ch_ox + plan->hub_lx +
                ((plan->archetype == ChunkArchetype::SubterraneanSettlement) ? -6.0f + plan->hold_shift_m[kHoldHall][0]
                                                                             : -4.4f);
            const float bz_l = ch_oz + plan->hub_lz - 3.65f + plan->hold_shift_m[kHoldHall][1];
            const float by_l = ch_oy + plan->floor_ly + 2.85f;
            if (should_emit(bx_l, by_l + 1.0f, bz_l, 3.0f, true)) {
                const float draft = 0.06f + det_hypot_f(plan->wind_vx, plan->wind_vz) * 0.14f;
                const float sway1 = std::sin(time_s * 2.1f) * draft;
                const float sway2 = std::sin(time_s * 2.1f - 0.7f) * draft * 1.45f;
                const float sway3 = std::sin(time_s * 2.1f - 1.4f) * draft * 1.90f;
                const auto anc_rod = tpl_banner.anchor_or("rod_mount", {0.0f, 1.85f, 0.0f});
                append_skinned_template(verts_out, indices_out, tpl_banner.verts, tpl_banner.indices,
                                        tpl_banner.bone_idx, tpl_banner.bone_w, tpl_banner.bone_pivots_m,
                                        {0.0f, sway1, sway2, sway3}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f},
                                        bx_l, by_l + 1.85f, bz_l, 0.0f, 0.0f, 1.25f, 0.88f, 0.32f, 0.24f, anc_rod);
                record_template_instance(kTplXpbdBanner, &scene_tpl_mask);
            }
        }
        // Live Rotating Undershot Cavern Waterwheel & Oscillating Hydraulic Trip-Hammer in Primary/V3 Settlement Hold
        // (§10.3).
        if (plan->archetype == ChunkArchetype::SubterraneanSettlement &&
            (plan->settlement_district_role == 0u || plan->settlement_district_role == 2u) && plan->has_settlement &&
            plan->city_plan_v3.hydraulics.has_undershot_waterwheel && (!as_drawn || has_wheel(*plan)) && sc.r <= 1) {
            const float hc_x = ch_ox + plan->hub_lx;
            const float hc_z = ch_oz + plan->hub_lz;
            const float fl_y = ch_oy + plan->floor_ly;
            if (should_emit(hc_x + 5.8f, fl_y + 1.0f, hc_z + 2.2f, 4.5f, true)) {
                // The hammer strikes the anvil of the first settlement's forge, where that is beside the wheel.
                const bool hammer = !as_drawn || wheel_drives_hammer(*plan);
                append_undershot_waterwheel_dynamic(verts_out, indices_out, hc_x + kWheelX, fl_y + kWheelAxleM,
                                                    hc_z + kWheelZ, hc_x + kWheelX, fl_y,
                                                    hc_z + (hammer ? kForgeZ : kWheelZ), time_s, hammer);
            }
        }
    }

    // Render Conserved Hoek-Brown Roof-Breakout Talus Rubble Mounds & Erected Timber Shoring Posts (§9.3)
    for (const auto& tm : local_talus) {
        const auto tl = mm_to_chunk_local_f(tm.pos_mm, cur_origin);
        if (should_emit(tl[0], tl[1], tl[2], 2.5f, true)) {
            append_talus_rubble_mound(verts_out, indices_out, tl[0], tl[1], tl[2]);
        }
    }
    for (const auto& sp : local_shoring) {
        const auto sl = mm_to_chunk_local_f(sp.base_mm, cur_origin);
        const float sx = sl[0];
        const float sfy = sl[1];
        const float scy = static_cast<float>(sp.ceil_y_mm - cur_origin.y * kChunkExtentMm) * 0.001f;
        const float sz = sl[2];
        const float mid_y = 0.5f * (sfy + scy);
        if (!should_emit(sx, mid_y, sz, 3.5f, true)) continue;
        const float hh = std::max(0.5f, 0.5f * (scy - sfy));
        append_box_mesh(verts_out, indices_out, sx, mid_y, sz, 0.14f, hh, 0.14f, 2u, 0.44f, 0.31f, 0.19f, 0.28f);
        append_box_mesh(verts_out, indices_out, sx, scy - 0.12f, sz, 0.58f, 0.11f, 0.22f, 2u, 0.48f, 0.34f, 0.21f,
                        0.22f);
        append_box_mesh(verts_out, indices_out, sx, sfy + 0.08f, sz, 0.24f, 0.08f, 0.24f, 3u, 0.38f, 0.40f, 0.44f,
                        0.18f);
    }

    // The flames, the mouths of the forges, the windows and the hanging lanterns of built places, as far as one sees
    const auto hang_lantern = [&](float x, float y, float z, float yaw, float pitch) {
        // Instance forged oil lantern (R1) attached at its exact hang_ring semantic anchor (AP6-D29/D30)
        const auto& tpl_lant = subject_templates_[kTplLantern];
        append_transformed_template(verts_out, indices_out, tpl_lant.verts, tpl_lant.indices, x, y + 0.16f, z, yaw,
                                    pitch, 0.92f, 1.32f, 1.12f, 0.78f,
                                    tpl_lant.anchor_or("hang_ring", {0.0f, 0.24f, 0.0f}));
        record_template_instance(kTplLantern, &scene_tpl_mask);
    };
    for (const auto& l : place_lights) {
        const float dx = l.lx - cam_lx, dy = l.ly - cam_ly, dz = l.lz - cam_lz;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > kSeenM * kSeenM || !should_emit(l.lx, l.ly, l.lz, 1.0f, true)) continue;
        if (l.of == PlaceLight::Fire) {
            const float in_its_chunk = l.lx - kChunkM * std::floor(l.lx / kChunkM); // Wherever one looks from
            append_flame(verts_out, indices_out, l.lx, l.ly - 0.48f, l.lz, time_s + 3.7f * in_its_chunk);
        } else if (l.of == PlaceLight::Forge) {
            append_box_mesh(verts_out, indices_out, l.lx + 0.29f, l.ly - 0.20f, l.lz - 0.35f, 0.02f, 0.20f, 0.26f, 6u,
                            2.15f, 0.82f, 0.22f, 0.75f);
        } else if (l.of == PlaceLight::Window && d2 > 30.0f * 30.0f) { // Nearer, the mesh of the chunk has it
            append_box_mesh(verts_out, indices_out, l.lx + 0.30f, l.ly, l.lz, 0.07f, 0.19f, 0.35f, 5u, 1.85f, 1.16f,
                            0.46f, 0.0f);
        } else if (l.of == PlaceLight::Mushrooms && d2 > 30.0f * 30.0f) { // So with these
            append_box_mesh(verts_out, indices_out, l.lx, l.ly - 0.55f, l.lz, 0.24f, 0.05f, 0.24f, 7u, 0.42f, 1.48f,
                            1.22f, 0.4f);
        } else if (l.of == PlaceLight::Lantern) {
            const float chain = l.hangs_from_ly - l.ly - 0.16f;
            append_box_mesh(verts_out, indices_out, l.lx, l.ly + 0.16f + 0.5f * chain, l.lz, 0.016f, 0.5f * chain,
                            0.016f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
            if (d2 < 40.0f * 40.0f)
                hang_lantern(l.lx, l.ly, l.lz, 0.0f, 0.0f);
            else
                append_box_mesh(verts_out, indices_out, l.lx, l.ly, l.lz, 0.06f, 0.10f, 0.06f, 6u, 2.10f, 1.35f, 0.62f,
                                0.0f);
        }
    }

    // Render Live 3D XPBD Tethered Hanging Lanterns, Supply Crates & Spall Boulders (cast real shadows) (§9.3.2)
    for (const auto& pp : local_phys_props) {
        const auto pl = mm_to_chunk_local_f(pp.body.pos_mm, cur_origin);
        const float px = pl[0], py = pl[1], pz = pl[2];
        if (pp.kind == PhysicsPropKind::HangingLantern) {
            if (pp.lit) {
                push_shine(number_of(pp.twin, pp.body.id), px, py, pz, kShineOfLantern, true);
            }
            if (!should_emit(px, py, pz, 2.5f, true)) continue;
            if (pp.has_tether) {
                const auto al = mm_to_chunk_local_f(pp.tether.world_anchor_mm, cur_origin);
                const float ax = al[0], ay = al[1], az = al[2];
                constexpr int kLinks = 7;
                for (int li = 0; li < kLinks; ++li) {
                    const float t = (static_cast<float>(li) + 0.5f) / static_cast<float>(kLinks);
                    append_box_mesh(verts_out, indices_out, ax + (px - ax) * t, ay + (py + 0.16f - ay) * t,
                                    az + (pz - az) * t, 0.022f, 0.095f, 0.022f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
                }
            }
            const auto lb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            const float live_yaw = pp.yaw + std::atan2(lb[6], std::max(0.05f, lb[8]));
            const float live_pitch = std::clamp(pp.pitch_tilt - lb[7] * 0.55f, -0.75f, 0.75f);
            const std::size_t v0 = verts_out.size();
            hang_lantern(px, py, pz, live_yaw, live_pitch);
            if (!pp.lit) without_shine(verts_out, v0, verts_out.size());
        } else if (pp.kind == PhysicsPropKind::SupplyCrate) {
            if (!should_emit(px, py, pz, 2.5f, true)) continue;
            const float hx = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
            const float hy = static_cast<float>(pp.body.half_extents_mm.y) * 0.001f;
            const float hz = static_cast<float>(pp.body.half_extents_mm.z) * 0.001f;
            const auto cb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            append_oriented_box_mesh(verts_out, indices_out, px, py, pz, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5],
                                     cb[6], cb[7], cb[8], hx, hy, hz, 2u, 0.48f, 0.35f, 0.22f, 0.22f);
            const float up_off = hy - 0.03f;
            append_oriented_box_mesh(verts_out, indices_out, px + cb[3] * up_off, py + cb[4] * up_off,
                                     pz + cb[5] * up_off, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5], cb[6], cb[7], cb[8],
                                     hx + 0.012f, 0.028f, hz + 0.012f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
            append_oriented_box_mesh(verts_out, indices_out, px - cb[3] * up_off, py - cb[4] * up_off,
                                     pz - cb[5] * up_off, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5], cb[6], cb[7], cb[8],
                                     hx + 0.012f, 0.028f, hz + 0.012f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
        } else {
            if (!should_emit(px, py, pz, 2.5f, true)) continue;
            const float r_sc = (static_cast<float>(pp.body.half_extents_mm.x) * 0.001f) / 0.22f;
            const auto sb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            const float roll_yaw =
                static_cast<float>(pp.body.id & 0x3FFu) * (2.0f * kPiF / 1024.0f) + std::atan2(sb[6], sb[8]);
            const float roll_pitch = std::asin(std::clamp(-sb[7], -0.99f, 0.99f));
            const auto& tpl_ore = subject_templates_[kTplOreLump];
            append_transformed_template(verts_out, indices_out, tpl_ore.verts, tpl_ore.indices, px, py - 0.16f, pz,
                                        roll_yaw, roll_pitch, r_sc, 0.86f, 0.82f, 0.76f);
            record_template_instance(kTplOreLump, &scene_tpl_mask);
        }
    }

    // Render Live 3D NPCs, Troglomorphic Fauna, Minecarts, Sluice Wheels & Collectible Artifacts (cast real shadows)
    stats.active_entities = static_cast<std::uint32_t>(visible_entities.size() + active_projs.size());
    std::vector<DrawnBody>* const bodies_out = pres_opts ? pres_opts->drawn_bodies_out : nullptr;
    if (bodies_out) bodies_out->clear();
    std::size_t dull_from = verts_out.size(); // What has no light does not shine.
    bool dull = false;
    for (const auto& e : visible_entities) {
        const auto first_vertex = static_cast<std::uint32_t>(verts_out.size());
        if (dull) without_shine(verts_out, dull_from, first_vertex);
        if (bodies_out) bodies_out->push_back({e.id, e.kind, e.subtype, e.twin, e.pos_mm, first_vertex, first_vertex});
        const auto el = mm_to_chunk_local_f(e.pos_mm, cur_origin);
        const float lx = el[0], ly = el[1], lz = el[2];
        const auto shine = shine_of(e.kind, e.subtype);
        if (shine) push_shine(number_of(e.id.hi, e.id.lo), lx, ly, lz, *shine, true);
        dull_from = first_vertex;
        dull = !shine;

        if (e.kind == InteractiveKind::NpcExplorer) {
            if (!should_emit(lx, ly + 0.9f, lz, 3.0f, true)) continue;
            const auto& tpl_sl = subject_templates_[kTplSafetyLamp];
            const auto& tpl_hm = subject_templates_[kTplSurveyHammer];
            append_turned_body(verts_out, indices_out, lx, ly, lz, e.yaw, [&](auto& verts, auto& indices) {
                append_npc_explorer(verts, indices, e.walk_cycle_phase, e.subtype, tpl_sl.verts, tpl_sl.indices,
                                    tpl_hm.verts, tpl_hm.indices);
            });
            record_template_instance(kTplSafetyLamp, &scene_tpl_mask);
            record_template_instance(kTplSurveyHammer, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::HostilePredator) {
            if (e.subtype == 0u) {
                if (!should_emit(lx, ly + 0.9f, lz, 3.0f, true)) continue;
                append_turned_body(verts_out, indices_out, lx, ly, lz, e.yaw, [&](auto& verts, auto& indices) {
                    append_echo_stalker(verts, indices, e.walk_cycle_phase, e.windup_s);
                });
            } else {
                if (!should_emit(lx, ly + 0.9f, lz, 3.0f, true)) continue;
                append_turned_body(verts_out, indices_out, lx, ly, lz, e.yaw, [&](auto& verts, auto& indices) {
                    append_abyssal_lurker(verts, indices, e.walk_cycle_phase, e.windup_s);
                });
            }
        } else if (e.kind == InteractiveKind::HarvestableFlora) {
            if (e.subtype == 2u) {
                if (!should_emit(lx, ly + 0.6f, lz, 3.0f, true)) continue;
                append_vent_tubeworm_colony(verts_out, indices_out, lx, ly, lz, 0u);
            } else {
                if (!should_emit(lx, ly + 0.6f, lz, 3.0f, true)) continue;
                const auto& tpl_fl = subject_templates_[kTplGlowFlora];
                append_biolum_mushroom_cluster(verts_out, indices_out, lx, ly, lz);
                append_transformed_template(verts_out, indices_out, tpl_fl.verts, tpl_fl.indices, lx + 0.35f, ly,
                                            lz - 0.25f, 0.8f, 0.0f, 1.65f);
                record_template_instance(kTplGlowFlora, &scene_tpl_mask);
            }
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            static constexpr std::array<std::size_t, 6> kFaunaTplIdx = {
                kTplBlindCavefish, kTplCaveSalamander, kTplCaveIsopod, kTplCaveCricket, kTplCaveBat, kTplSnareGlowworm};
            const std::size_t sub = std::min<std::size_t>(e.subtype, 5u);
            const std::size_t tpl_i = kFaunaTplIdx[sub];
            const auto& ftpl = subject_templates_[tpl_i];
            const float f_scale =
                (sub == 0u) ? 1.55f : ((sub == 1u) ? 1.95f : ((sub == 2u) ? 3.20f : ((sub == 3u) ? 2.40f : 1.35f)));
            const float phase_id = static_cast<float>(e.id.lo & 15u);
            if (sub == 4u) {
                // Real 4-bone linear-blend skeletal wing-flapping on Cave Bat (wing_l=bone 1, wing_r=bone 2, AP6-D30)
                const float flap = std::sin(time_s * 14.0f + phase_id) * 0.68f;
                append_skinned_template(verts_out, indices_out, ftpl.verts, ftpl.indices, ftpl.bone_idx, ftpl.bone_w,
                                        ftpl.bone_pivots_m, {0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f},
                                        {0.0f, flap, -flap, 0.0f}, lx, ly, lz, -e.yaw, 0.0f, f_scale);
            } else if (sub == 0u || sub == 1u) {
                // Fish and salamanders bend their bodies as they swim
                const float wag1 = std::sin(time_s * 7.5f + phase_id) * 0.22f;
                const float wag2 = std::sin(time_s * 7.5f + phase_id - 1.0f) * 0.38f;
                const float wag3 = std::sin(time_s * 7.5f + phase_id - 2.0f) * 0.52f;
                append_skinned_template(verts_out, indices_out, ftpl.verts, ftpl.indices, ftpl.bone_idx, ftpl.bone_w,
                                        ftpl.bone_pivots_m, {0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, wag1, wag2, wag3},
                                        {0.0f, 0.0f, 0.0f, 0.0f}, lx, ly, lz, -e.yaw, 0.0f, f_scale, 1.0f, 1.0f, 1.0f,
                                        {0.0f, 0.0f, 0.0f}, true);
            } else {
                append_transformed_template(verts_out, indices_out, ftpl.verts, ftpl.indices, lx, ly, lz, -e.yaw, 0.0f,
                                            f_scale);
            }
            record_template_instance(tpl_i, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::Minecart) {
            if (!should_emit(lx, ly + 0.5f, lz, 3.0f, true)) continue;
            const auto& tpl_mc = subject_templates_[kTplMinecart];
            append_transformed_template(verts_out, indices_out, tpl_mc.verts, tpl_mc.indices, lx, ly, lz, kPiF * 0.5f,
                                        0.0f, 1.35f);
            record_template_instance(kTplMinecart, &scene_tpl_mask);
            if (generator() >= config::WorldGenerator::V370) { // Laden with ore up to a hand below its rim
                append_box_mesh(verts_out, indices_out, lx, ly + 1.0f, lz, 0.45f, 0.08f, 0.72f, 1u, 0.34f, 0.31f, 0.29f,
                                0.3f);
                const auto& tpl_ore = subject_templates_[kTplOreLump];
                for (int k = 0; k < 8; ++k) {
                    const int row = k / 2;
                    append_transformed_template(verts_out, indices_out, tpl_ore.verts, tpl_ore.indices,
                                                lx + ((k % 2 == 0) ? -0.21f : 0.21f), ly + 0.98f,
                                                lz - 0.51f + 0.34f * static_cast<float>(row),
                                                1.7f * static_cast<float>(k), 0.0f, 1.15f);
                }
                record_template_instance(kTplOreLump, &scene_tpl_mask);
            }
        } else if (e.kind == InteractiveKind::SluiceWheel) {
            if (!should_emit(lx, ly + 0.5f, lz, 3.0f, true)) continue;
            const auto& tpl_sw = subject_templates_[kTplSluiceWheel];
            append_transformed_template(verts_out, indices_out, tpl_sw.verts, tpl_sw.indices, lx, ly, lz,
                                        e.toggled ? 1.8f : 0.0f, 0.0f, 1.20f);
            record_template_instance(kTplSluiceWheel, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::PortcullisLever) {
            if (!should_emit(lx, ly + 0.5f, lz, 3.0f, true)) continue;
            append_box_mesh(verts_out, indices_out, lx, ly + 0.35f, lz, 0.22f, 0.35f, 0.22f, 1u, 0.52f, 0.48f, 0.42f,
                            0.2f);
            const float tilt = e.toggled ? 0.45f : -0.45f;
            append_box_mesh(verts_out, indices_out, lx, ly + 0.85f, lz + tilt * 0.25f, 0.05f, 0.42f, 0.05f, 3u, 0.65f,
                            0.55f, 0.32f, 0.1f);
        } else if (e.kind == InteractiveKind::CollectibleArtifact) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            const auto& tpl_am = subject_templates_[kTplVotiveAmulet];
            append_transformed_template(verts_out, indices_out, tpl_am.verts, tpl_am.indices, lx,
                                        ly + 0.08f * std::sin(time_s * 2.4f), lz, time_s * 1.1f, 0.25f, 1.15f, 1.35f,
                                        1.15f, 0.65f);
            record_template_instance(kTplVotiveAmulet, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::CollectibleMap) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            const auto& tpl_mp = subject_templates_[kTplParchmentMap];
            append_transformed_template(verts_out, indices_out, tpl_mp.verts, tpl_mp.indices, lx, ly + 0.04f, lz, 0.6f,
                                        0.0f, 1.25f, 1.15f, 1.05f, 0.85f);
            record_template_instance(kTplParchmentMap, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::CollectibleOre) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            const auto& tpl_ore = subject_templates_[kTplOreLump];
            append_transformed_template(verts_out, indices_out, tpl_ore.verts, tpl_ore.indices, lx, ly, lz, 0.4f, 0.0f,
                                        1.15f);
            record_template_instance(kTplOreLump, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::CollectibleOil) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            const auto& tpl_oil = subject_templates_[kTplLampOil];
            append_transformed_template(verts_out, indices_out, tpl_oil.verts, tpl_oil.indices, lx, ly, lz, 0.2f, 0.0f,
                                        1.30f);
            record_template_instance(kTplLampOil, &scene_tpl_mask);
        } else if (e.kind == InteractiveKind::HoistLift) {
            const float top_ly = static_cast<float>(e.rail_max_mm - cur_origin.y * kChunkExtentMm) * 0.001f;
            const float hoist_min_y = ly - 0.16f;
            const float hoist_max_y = std::max(ly + 2.8f, top_ly + 3.2f);
            const float hoist_mid_y = 0.5f * (hoist_min_y + hoist_max_y);
            const float hoist_half_h = 0.5f * (hoist_max_y - hoist_min_y);
            if (!should_emit(lx, ly + 1.2f, lz, 2.5f, true) &&
                !should_emit(lx, hoist_mid_y, lz, hoist_half_h + 1.6f, true)) {
                continue;
            }
            append_hoist_cage_lift(verts_out, indices_out, lx, ly, top_ly, lz);
        } else if (e.kind == InteractiveKind::PressureTrap) {
            if (!should_emit(lx, ly, lz, 3.0f, true)) continue;
            if (e.subtype == 1u) {
                append_dart_embrasure(verts_out, indices_out, lx, ly, lz, e.toggled);
            } else if (e.subtype == 2u) {
                append_audible_tripwire(verts_out, indices_out, lx, ly, lz, e.toggled);
            } else {
                append_pressure_trap_plate(verts_out, indices_out, lx, ly, lz, e.toggled);
            }
        }
    }

    if (dull) without_shine(verts_out, dull_from, verts_out.size());

    if (bodies_out) { // Each ends where the next one begins. One without vertices is not in the picture.
        std::uint32_t end = static_cast<std::uint32_t>(verts_out.size());
        for (auto b = bodies_out->rbegin(); b != bodies_out->rend(); ++b)
            b->last = std::exchange(end, b->first);
        std::erase_if(*bodies_out, [](const DrawnBody& b) { return b.first == b.last; });
    }

    // Record exact shadow-caster index boundary BEFORE appending far LOD1/LOD2, water, flares & 1st-person viewmodel.
    const auto shadow_idx_end = static_cast<std::uint32_t>(indices_out.size());
    stats.shadow_triangles = shadow_idx_end / 3u;
    if (shadow_index_count_out) *shadow_index_count_out = shadow_idx_end;

    // PASS B: Distant Frustum-Culled LOD1 & LOD2 Chunks
    for (const auto& sc : far_chunks) {
        append_chunk_solid(sc, false);
    }

    // PASS C: Thrown Flares / Stones & Glowing Chalk Wall Blazes
    for (std::size_t i = 0; i < active_projs.size(); ++i) {
        const auto& pr = active_projs[i];
        const auto pl = mm_to_chunk_local_f(pr.pos_mm, cur_origin);
        const float lx = pl[0], ly = pl[1], lz = pl[2];
        if (pr.is_flare) {
            push_shine(number_of(ShineOf::Flare, i), lx, ly, lz, kShineOfFlare);
            if (!should_emit(lx, ly, lz, 1.0f, false)) continue;
            append_box_mesh(verts_out, indices_out, lx, ly, lz, 0.09f, 0.05f, 0.16f, 6u, 2.20f, 0.68f, 0.28f, 0.8f);
        } else {
            if (!should_emit(lx, ly, lz, 1.0f, false)) continue;
            const auto& tpl_ore = subject_templates_[kTplOreLump];
            append_transformed_template(verts_out, indices_out, tpl_ore.verts, tpl_ore.indices, lx, ly, lz,
                                        time_s * 3.0f, 0.0f, 0.45f);
            record_template_instance(kTplOreLump, &scene_tpl_mask);
        }
    }
    for (const auto& b : local_blazes) {
        const float ox = static_cast<float>(b.chunk.x - cur_origin.x) * kChunkM;
        const float oy = static_cast<float>(b.chunk.y - cur_origin.y) * kChunkM;
        const float oz = static_cast<float>(b.chunk.z - cur_origin.z) * kChunkM;
        if (!should_emit(ox + b.lx, oy + b.ly, oz + b.lz, 0.6f, false)) continue;
        // Distinct chalk blaze colors for ARROW_N, GAS, SUMP, UNSTABLE & Clan runes (§12.3, AP3-A8)
        float br = 0.35f, bg = 1.75f, bb = 1.35f;
        if (b.symbol == 1u) { // GAS hazard cross (amber-yellow)
            br = 1.85f;
            bg = 1.45f;
            bb = 0.25f;
        } else if (b.symbol == 2u) { // SUMP water hazard (azure)
            br = 0.28f;
            bg = 1.15f;
            bb = 1.95f;
        } else if (b.symbol == 3u) { // UNSTABLE roof hazard (crimson-orange)
            br = 1.95f;
            bg = 0.45f;
            bb = 0.22f;
        } else if (b.symbol >= 4u) { // Clan rune (gold)
            br = 1.75f;
            bg = 1.32f;
            bb = 0.42f;
        }
        append_box_mesh(verts_out, indices_out, ox + b.lx, oy + b.ly, oz + b.lz, 0.16f, 0.04f, 0.16f, 6u, br, bg, bb,
                        0.85f);
        if (b.symbol >= 1u && b.symbol <= 3u) {
            append_box_mesh(verts_out, indices_out, ox + b.lx, oy + b.ly, oz + b.lz, 0.04f, 0.16f, 0.16f, 6u, br, bg,
                            bb, 0.85f);
        }
    }

    // Incandescent 3D Ballistic Hammer-Strike Sparks + Waterfall Plunge Spray Droplets.
    if (!local_sparks.empty()) {
        for (const auto& sp : local_sparks) {
            const auto sl = mm_to_chunk_local_f(sp.pos_mm, cur_origin);
            if (!should_emit(sl[0], sl[1], sl[2], 0.5f, false)) continue;
            const float fade = sp.glow();
            append_box_mesh(verts_out, indices_out, sl[0], sl[1], sl[2], 0.018f * fade + 0.006f, 0.018f * fade + 0.006f,
                            0.032f * fade + 0.008f, 6u, sp.r * fade, sp.g * fade, sp.b * fade, 0.95f);
        }
        if (const auto light = light_of_sparks(local_sparks)) {
            const auto at = mm_to_chunk_local_f(light->at_mm, cur_origin);
            push_shine(number_of(ShineOf::Sparks), at[0], at[1], at[2], light->shine);
        }
    }
    for (const auto& sc : near_chunks) {
        if (sc.r > 0 || !sc.plan) continue;
        if (sc.plan->has_water && sc.plan->portal_down) {
            const float wx_c = sc.plan->down_shaft_lx;
            const float wz_c = sc.plan->down_shaft_lz;
            const float wy_c = effective_chunk_water_ly(*sc.plan);
            for (int mi = 0; mi < 10; ++mi) {
                const float ph = std::fmod(time_s * 0.85f + static_cast<float>(mi) * 0.37f, 1.0f);
                const float ang = static_cast<float>(mi) * 0.6283f + time_s * 0.35f;
                const float rad = sc.plan->down_shaft_r + 0.25f + 0.55f * ph;
                const float my = wy_c + 0.08f + ph * 0.65f * (1.0f - ph * 0.5f);
                append_box_mesh(verts_out, indices_out, wx_c + std::cos(ang) * rad, my, wz_c + std::sin(ang) * rad,
                                0.045f, 0.045f, 0.045f, 5u, 0.46f, 0.68f, 0.74f, 0.65f);
            }
        }
    }

    // Spooling Guideline Reel (§12.3): forged steel pitons + taut 3D braided guideline cord.
    for (std::size_t ai = 0; ai < local_anchors.size(); ++ai) {
        const auto al = mm_to_chunk_local_f(local_anchors[ai].pos_mm, cur_origin);
        const float ax = al[0], ay = al[1], az = al[2];
        if (std::fabs(ax - cam_lx) < 64.0f && std::fabs(az - cam_lz) < 64.0f) {
            const auto& tpl_pit = subject_templates_[kTplClimbPiton];
            append_transformed_template(verts_out, indices_out, tpl_pit.verts, tpl_pit.indices, ax, ay, az, 0.0f, 0.0f,
                                        1.35f);
            record_template_instance(kTplClimbPiton, &scene_tpl_mask);
            if (ai > 0) {
                const auto pl = mm_to_chunk_local_f(local_anchors[ai - 1].pos_mm, cur_origin);
                const float px = pl[0], py = pl[1], pz = pl[2];
                const float seg_d = std::sqrt((ax - px) * (ax - px) + (ay - py) * (ay - py) + (az - pz) * (az - pz));
                if (seg_d > 0.1f && seg_d < 42.0f) {
                    const int n_beads = std::clamp(static_cast<int>(seg_d * 2.5f), 2, 48);
                    for (int k = 0; k < n_beads; ++k) {
                        const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(n_beads);
                        const float sag = std::sin(t * kPiF) * std::min(0.22f, seg_d * 0.02f);
                        append_box_mesh(verts_out, indices_out, px + (ax - px) * t, py + (ay - py) * t - sag,
                                        pz + (az - pz) * t, 0.025f, 0.025f, 0.18f, 6u, 1.55f, 1.25f, 0.32f, 0.85f);
                    }
                }
            }
        }
    }

    // Checkpoint Breadcrumb Waystone & Epistemic Explored-Space Return Beacon Trail.
    if (snap_has_bc) {
        const auto bcl = mm_to_chunk_local_f(snap_bc_mm, cur_origin);
        const float bc_lx = bcl[0], bc_ly = bcl[1] - 0.30f, bc_lz = bcl[2];
        const float waystone_flicker_cap = pres_opts ? std::clamp(pres_opts->flicker_cap_frac, 0.0f, 0.08f) : 0.08f;
        if (std::fabs(bc_lx - cam_lx) < 96.0f && std::fabs(bc_lz - cam_lz) < 96.0f) {
            append_breadcrumb_waystone(verts_out, indices_out, bc_lx, bc_ly, bc_lz, time_s, snap_beacon_on,
                                       waystone_flicker_cap);
            push_shine(number_of(ShineOf::Waystone), bc_lx, bc_ly, bc_lz,
                       snap_beacon_on ? kShineOfBeacon : kShineOfWaystone);
        }

        if (snap_beacon_on && snap_beacon_path_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> trail_local;
            trail_local.reserve(snap_beacon_path_mm.size());
            for (const auto& pm : snap_beacon_path_mm) {
                const auto pl = mm_to_chunk_local_f(pm, cur_origin);
                if (std::fabs(pl[0] - cam_lx) < 88.0f && std::fabs(pl[2] - cam_lz) < 88.0f) {
                    trail_local.push_back({pl[0], pl[1] - 0.04f, pl[2]});
                }
            }
            const float trail_flicker_cap = pres_opts ? std::clamp(pres_opts->flicker_cap_frac, 0.0f, 0.08f) : 0.08f;
            append_beacon_chevron_trail(verts_out, indices_out, trail_local, time_s, trail_flicker_cap);
            const std::size_t stride = std::max<std::size_t>(2u, trail_local.size() / 4u);
            std::size_t added_guide_lights = 0;
            for (std::size_t gi = 1; gi < trail_local.size() && added_guide_lights < 3u; gi += stride) {
                const auto& gp = trail_local[gi];
                push_shine(number_of(ShineOf::GuideMark, gi), gp[0], gp[1], gp[2], kShineOfGuideMark);
                ++added_guide_lights;
            }
        }
    }

    // PASS D: Shoreline-Welded Double-Sided Water Surfaces (never cast shadows into lantern cubemap)
    auto append_chunk_water = [&](const SelectedChunk& sc) {
        if (sc.waits || sc.mesh->water_indices.empty()) return;
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;
        const auto wb = static_cast<std::uint32_t>(verts_out.size());
        for (const auto& v : sc.mesh->water_vertices) {
            auto rv = v;
            rv.x += ox;
            rv.y += oy;
            rv.z += oz;
            verts_out.push_back(rv);
        }
        for (std::uint32_t i : sc.mesh->water_indices)
            indices_out.push_back(wb + i);
    };
    for (const auto& sc : near_chunks)
        append_chunk_water(sc);
    for (const auto& sc : far_chunks)
        append_chunk_water(sc);

    // PASS E: 3D Wind-Drifted Lantern Spore/Dust Motes + First-Person Held Davy Safety Lamp & Survey Hammer.
    if (viewmodel_ctrl) {
        if (viewmodel_ctrl->lantern_lit && !viewmodel_ctrl->diving) {
            append_lantern_dust_motes(verts_out, indices_out, cam_lx, cam_ly, cam_lz, cur_wind_vx, cur_wind_vy,
                                      cur_wind_vz, time_s);
        }
        const float cy = std::cos(cam_yaw), sy = std::sin(cam_yaw);
        const float cp = std::cos(cam_pitch), sp = std::sin(cam_pitch);
        const float fx = sy * cp, fy = sp, fz = -cy * cp;
        const float rx = cy, ry = 0.0f, rz = sy;
        const float ux = ry * fz - rz * fy;
        const float uy = rz * fx - rx * fz;
        const float uz = rx * fy - ry * fx;

        const float bob_x = std::cos(viewmodel_ctrl->walk_bob_phase * 0.5f) * 0.014f + viewmodel_ctrl->view_sway_x +
                            viewmodel_ctrl->lantern_sway_x;
        const float bob_y = std::sin(viewmodel_ctrl->walk_bob_phase) * 0.016f - viewmodel_ctrl->camera_dip_m * 0.25f +
                            viewmodel_ctrl->view_sway_y + viewmodel_ctrl->lantern_sway_y;

        // Right-hand Davy Safety Lamp aligned via semantic hang_ring/gauze_top anchors (AP6-D30)
        // Enforce <= flicker_cap_frac (default 8%) on ALL time-varying light/flame flicker (§15.5, AP8-B6)
        const float flicker_cap = pres_opts ? std::clamp(pres_opts->flicker_cap_frac, 0.0f, 0.08f) : 0.08f;
        const float lx_vm = cam_lx + fx * 0.48f + rx * (0.28f + bob_x) + ux * (-0.16f + bob_y);
        const float ly_vm = cam_ly + fy * 0.48f + ry * (0.28f + bob_x) + uy * (-0.16f + bob_y);
        const float lz_vm = cam_lz + fz * 0.48f + rz * (0.28f + bob_x) + uz * (-0.16f + bob_y);
        const float sputter = lamp_minutes_left(viewmodel_ctrl->lamp_oil) < kLampLastMinutes
                                  ? 1.0f + flicker_cap * det_sin_f(time_s * 19.0f)
                                  : 1.0f;
        const float flame = lamp_flame(viewmodel_ctrl->lamp_oil);
        const float lamp_em = viewmodel_ctrl->lantern_lit ? (1.28f * sputter) : 0.32f;
        const auto& tpl_sl = subject_templates_[kTplSafetyLamp];
        const auto sl_hang = tpl_sl.anchor_or("hang_ring", {0.0f, 0.24f, 0.0f});
        const auto sl_gauze = tpl_sl.anchor_or("gauze_top", {0.0f, 0.14f, 0.0f});
        append_transformed_template(verts_out, indices_out, tpl_sl.verts, tpl_sl.indices, lx_vm, ly_vm, lz_vm, -cam_yaw,
                                    cam_pitch * 0.35f - viewmodel_ctrl->view_sway_x * 1.6f, 0.52f, lamp_em,
                                    lamp_em * (1.0f - ch4_halo * 0.25f), lamp_em + ch4_halo * 0.85f, sl_hang);
        record_template_instance(kTplSafetyLamp, &scene_tpl_mask);
        if (viewmodel_ctrl->lantern_lit) {
            const float flk = 1.0f + std::min(0.05f, flicker_cap) * det_sin_f(time_s * 11.3f);
            const float flame_dy = (sl_gauze[1] - sl_hang[1]) * 0.52f;
            append_box_mesh(verts_out, indices_out, lx_vm + ux * flame_dy, ly_vm + uy * flame_dy, lz_vm + uz * flame_dy,
                            0.014f * flame, (0.024f * flame + ch4_halo * 0.026f) * flk, 0.014f * flame, 6u,
                            (1.95f - ch4_halo * 1.45f) * sputter, (1.32f - ch4_halo * 0.30f) * sputter,
                            (0.42f + ch4_halo * 1.65f) * sputter, 0.92f);
        }

        // Left-hand Survey Hammer aligned at its exact semantic grip anchor (AP6-D30)
        const float sw = std::sin(viewmodel_ctrl->hammer_swing_phase * kPiF);
        const float hx_vm =
            cam_lx + fx * (0.46f + sw * 0.28f) - rx * (0.28f - sw * 0.12f) + ux * (-0.24f + bob_y + sw * 0.08f);
        const float hy_vm =
            cam_ly + fy * (0.46f + sw * 0.28f) - ry * (0.28f - sw * 0.12f) + uy * (-0.24f + bob_y + sw * 0.08f);
        const float hz_vm =
            cam_lz + fz * (0.46f + sw * 0.28f) - rz * (0.28f - sw * 0.12f) + uz * (-0.24f + bob_y + sw * 0.08f);
        const auto& tpl_hm = subject_templates_[kTplSurveyHammer];
        const auto hm_grip = tpl_hm.anchor_or("grip", {0.0f, 0.10f, 0.0f});
        append_transformed_template(verts_out, indices_out, tpl_hm.verts, tpl_hm.indices, hx_vm, hy_vm, hz_vm,
                                    -cam_yaw + 0.25f, -0.35f + sw * 1.15f, 0.56f, 1.0f, 1.0f, 1.0f, hm_grip);
        record_template_instance(kTplSurveyHammer, &scene_tpl_mask);
    }

    // Grit that trickles from a roof for a while after a piece of it has come down
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& cloud : fall_dust_) {
            const auto roof = mm_to_chunk_local_f(cloud.roof_mm, cur_origin);
            const float high = static_cast<float>(cloud.roof_mm.y - cloud.floor_mm) * 0.001f;
            for (int k = 0; k < 40; ++k) {
                const float late = 0.11f * static_cast<float>(k), fall_s = cloud.age_s - late;
                const float down = 0.2f + 4.9f * fall_s * fall_s;
                if (fall_s < 0.0f || down > high) continue;
                const float angle = 2.4f * static_cast<float>(k), out = 0.18f * std::sqrt(static_cast<float>(k));
                const float size = 0.012f + 0.006f * static_cast<float>(k % 4);
                append_box_mesh(verts_out, indices_out, roof[0] + std::cos(angle) * out, roof[1] - down,
                                roof[2] + std::sin(angle) * out, size, size * 2.0f, size, 1u, 0.46f, 0.43f, 0.40f,
                                0.1f);
            }
        }
    }

    last_scene_template_mask_ = scene_tpl_mask;
    stats.total_triangles = static_cast<std::uint32_t>(indices_out.size() / 3u) + static_total_tris;
    stats.shadow_triangles += static_shadow_tris;
    last_lod_stats_ = stats;

    std::ranges::sort(all_lights, [](const RankedLight& a, const RankedLight& b) {
        return std::tuple(!a.in_view, a.sort_key, a.id) < std::tuple(!b.in_view, b.sort_key, b.id);
    });
    // Where more are in view than there is place for, the last of them are dim: it goes by how many come before a
    // light, so that many at one distance do not go out together. What was in view in the picture before changes by a
    // twentieth of its strength at most, so that none comes or goes at once when somebody turns round. A quarter of the
    // places is for those that are on their way out.
    const std::size_t places =
        std::min<std::size_t>(pres_opts ? pres_opts->max_point_lights : 128u, render::kMaxSceneLights);
    const std::size_t steady = places - places / 4u;
    const auto first_out_of_view = std::ranges::find(all_lights, false, &RankedLight::in_view);
    const auto how_many_in_view = static_cast<std::size_t>(first_out_of_view - all_lights.begin());
    const auto end = static_cast<float>(how_many_in_view > steady ? steady : 2u * render::kMaxSceneLights);
    std::unordered_map<std::uint64_t, float> shares;
    for (auto l = all_lights.begin(); l != first_out_of_view; ++l) {
        float share = std::clamp((end - static_cast<float>(l - all_lights.begin())) / (0.2f * end), 0.0f, 1.0f);
        if (const auto before = light_shares_.find(l->id); before != light_shares_.end() && !all_in_view)
            share = std::clamp(share, before->second - 0.05f, before->second + 0.05f);
        shares[l->id] = share;
    }
    const auto share_of = [&](const RankedLight& l) { return l.in_view ? shares[l.id] : 1.0f; };
    std::erase_if(all_lights, [&](const RankedLight& l) { return share_of(l) <= 0.0f; });
    const auto shown = static_cast<std::size_t>(std::ranges::count(all_lights, true, &RankedLight::in_view));
    if (shown > places) { // Then those go of which there is least
        std::ranges::stable_sort(all_lights, [&](const RankedLight& a, const RankedLight& b) {
            return std::tuple(!a.in_view, -share_of(a)) < std::tuple(!b.in_view, -share_of(b));
        });
        for (std::size_t i = places; i < shown; ++i)
            shares[all_lights[i].id] = 0.0f;
    }
    const std::size_t n_lights = std::min(places, all_lights.size());
    for (std::size_t i = 0; i < n_lights; ++i)
        all_lights[i].light[3] *= share_of(all_lights[i]);
    light_shares_ = std::move(shares);
    lights_out.meta = {static_cast<float>(n_lights), time_s, lights_out.water_levels[3][1], 3.0f};
    const auto in_pattern = [](std::int64_t chunk) {
        const std::int64_t n = render::kPatternChunks;
        return static_cast<float>(((chunk % n) + n) % n) * kChunkM;
    };
    lights_out.pattern_origin = {in_pattern(cur_origin.x), in_pattern(cur_origin.y), in_pattern(cur_origin.z), 0.0f};
    const bool dust_enabled = !pres_opts || pres_opts->volumetric_dust_enabled;
    float dust = dust_enabled ? ((viewmodel_ctrl && viewmodel_ctrl->stagger_timer_s > 0.0f) ? 0.85f : 0.32f) : 0.0f;
    if (dust_enabled) { // The air near a fall is thick with it, and clears again.
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& cloud : fall_dust_) {
            const auto at = mm_to_chunk_local_f(cloud.roof_mm, cur_origin);
            const float far = det_hypot_f(at[0] - cam_lx, at[2] - cam_lz);
            dust = std::max(dust, 0.32f + 0.60f * std::clamp(1.0f - far / 16.0f, 0.0f, 1.0f) *
                                              std::clamp(1.0f - cloud.age_s / kFallDustSeconds, 0.0f, 1.0f));
        }
    }
    // Do not double-count dynamic_silt_turbidity when caller already passes silt_turbidity (AP5-B8, AP7-B8)
    const float eff_silt =
        (silt_turbidity > 0.0f) ? silt_turbidity : (viewmodel_ctrl ? viewmodel_ctrl->dynamic_silt_turbidity : 0.0f);
    lights_out.env_params = {dust, piezo_flash, ch4_halo, std::clamp(eff_silt, 0.0f, 1.85f)};
    for (std::size_t i = 0; i < n_lights; ++i) {
        lights_out.pos_rad[i] = all_lights[i].at;
        lights_out.col_int[i] = all_lights[i].light;
    }
    if (pres_opts && pres_opts->light_ids_out) {
        pres_opts->light_ids_out->fill(0u);
        for (std::size_t i = 0; i < n_lights; ++i)
            (*pres_opts->light_ids_out)[i] = all_lights[i].id;
    }
}

void InfiniteWorldStreamer::set_max_cached_meshes(std::size_t max_meshes) {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    max_cached_meshes_ = std::max<std::size_t>(16u, max_meshes);
    max_cached_plans_ = std::max(max_cached_plans_, max_cached_meshes_ * 5u);
    director_.set_budgets(max_cached_meshes_, max_cached_plans_);
    evict_lru_locked();
}

void InfiniteWorldStreamer::set_cache_budgets(std::size_t max_meshes, std::size_t max_plans) {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    max_cached_meshes_ = std::max<std::size_t>(16u, max_meshes);
    max_cached_plans_ = std::max<std::size_t>(64u, std::max(max_plans, max_cached_meshes_));
    director_.set_budgets(max_cached_meshes_, max_cached_plans_);
    evict_lru_locked();
}

std::vector<ChunkMapEntry> InfiniteWorldStreamer::map_snapshot(int radius, std::int64_t slice_dy) {
    const int r = std::clamp(radius, 1, 5);
    const std::int64_t cy = origin_chunk_.y + slice_dy;
    std::vector<ChunkMapEntry> out;
    const std::size_t side = static_cast<std::size_t>(r) * 2u + 1u;
    out.reserve(side * side);

    for (std::int64_t dz = -r; dz <= r; ++dz) {
        for (std::int64_t dx = -r; dx <= r; ++dx) {
            const std::int64_t cx = origin_chunk_.x + dx;
            const std::int64_t cz = origin_chunk_.z + dz;
            // Looking at the map must not bring creatures into the world
            const auto p = ensure_plan_impl(cx, cy, cz, nullptr, false);
            ChunkMapEntry e{};
            e.cx = cx;
            e.cy = cy;
            e.cz = cz;
            e.archetype = p->archetype;
            e.portal_n = p->portal_n;
            e.portal_s = p->portal_s;
            e.portal_e = p->portal_e;
            e.portal_w = p->portal_w;
            e.portal_up = p->portal_up;
            e.portal_down = p->portal_down;
            e.has_water = p->has_water;
            e.has_ore = p->geo.ore.present;
            e.gas_hazard = p->gas_hazard;
            e.rock_name = generation::geology::rock_unit_by_id(p->geo.rock_id).logical_id.data();
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                const ChunkCoord3D cc{cx, cy, cz};
                if (meshes_.find(MeshKey{cc, 0u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 0u;
                } else if (meshes_.find(MeshKey{cc, 1u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 1u;
                } else if (meshes_.find(MeshKey{cc, 2u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 2u;
                }
            }
            out.push_back(e);
        }
    }
    return out;
}

std::size_t InfiniteWorldStreamer::cached_mesh_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return meshes_.size();
}

std::size_t InfiniteWorldStreamer::estimated_vram_bytes() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::size_t total = 0u;
    for (const auto& [k, m] : meshes_) {
        if (!m) continue;
        total += m->vertices.size() * sizeof(render::GpuPresentationVertex);
        total += m->indices.size() * sizeof(std::uint32_t);
        total += m->water_vertices.size() * sizeof(render::GpuPresentationVertex);
        total += m->water_indices.size() * sizeof(std::uint32_t);
        for (const auto& cap : m->frontier_caps) {
            total += cap.vertices.size() * sizeof(render::GpuPresentationVertex);
            total += cap.indices.size() * sizeof(std::uint32_t);
        }
    }
    return total;
}

std::size_t InfiniteWorldStreamer::cached_plan_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return plans_.size();
}

std::size_t InfiniteWorldStreamer::active_entity_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::size_t n = 0;
    for (const auto& e : population().inhabitants)
        if (e.active) ++n;
    return n;
}

void InfiniteWorldStreamer::register_spawn_window() {
    const ChunkCoord3D oc = origin_chunk();
    std::vector<ChunkCoord3D> now, later;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const ChunkCoord3D c : rooms_of_strays_)
            if (!spawned_entity_chunks_.contains(c)) now.push_back(c);
        if (in_async_frame_loop_.load(std::memory_order_relaxed)) {
            rooms_come_when_asked_ = true;
            ask_for_rooms_locked(now, later);
        } else {
            for (const auto& [c, slot] : plans_)
                if (slot.plan && belongs_here_locked(c) && !spawned_entity_chunks_.contains(c))
                    pending_spawn_chunks_.insert(c);
        }
    }
    for (const ChunkCoord3D c : later)
        warm_plan_async(c);
    for (std::int64_t dz = -2; dz <= 2; ++dz)
        for (std::int64_t dx = -2; dx <= 2; ++dx)
            now.push_back({oc.x + dx, oc.y, oc.z + dz});
    for (const ChunkCoord3D c : now)
        (void)ensure_plan(c.x, c.y, c.z);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (const ChunkCoord3D c : now)
        if (!spawned_entity_chunks_.contains(c)) pending_spawn_chunks_.insert(c);
}

std::vector<WorldInteractiveEntity> InfiniteWorldStreamer::snapshot_entities() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return population().inhabitants;
}

LiveStateHashes InfiniteWorldStreamer::live_state_hashes() const {
    const auto put = [](std::vector<std::uint8_t>& buf, auto... values) {
        (append_i64_le(buf, static_cast<std::int64_t>(values)), ...);
    };
    const auto first_word = [](const std::vector<std::uint8_t>& buf) {
        const Blake3Hash h = blake3_hash(buf);
        return static_cast<std::uint32_t>(h[0]) | (static_cast<std::uint32_t>(h[1]) << 8u) |
               (static_cast<std::uint32_t>(h[2]) << 16u) | (static_cast<std::uint32_t>(h[3]) << 24u);
    };
    std::vector<std::uint8_t> creatures;
    std::vector<std::uint8_t> props;
    std::vector<std::uint8_t> edits;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    creatures.reserve(population().inhabitants.size() * 88u);
    props.reserve(population().things.size() * 48u);
    edits.reserve(applied_dcal_counts_.size() * 32u);
    for (const auto& e : population().inhabitants) {
        put(creatures, e.id.hi, e.id.lo, e.pos_mm.x, e.pos_mm.y, e.pos_mm.z, std::llround(e.hp * 1000.0f), e.active,
            e.toggled, e.alerted_sight, e.alerted_sound, e.nav_waypoints_mm.size());
    }
    for (const auto& p : population().things) {
        put(props, p.body.id, p.body.pos_mm.x, p.body.pos_mm.y, p.body.pos_mm.z, p.active, p.lit);
    }
    for (const auto& [c, way_us] : gates_moving_)
        put(props, c.x, c.y, c.z, way_us);
    for (const auto& [c, count] : applied_dcal_counts_) {
        if (count > 0u) put(edits, c.x, c.y, c.z, count);
    }
    return LiveStateHashes{first_word(creatures), first_word(props), first_word(edits)};
}

bool InfiniteWorldStreamer::has_checkpoint_breadcrumb() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return has_breadcrumb_;
}

bool InfiniteWorldStreamer::is_breadcrumb_beacon_active() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_active_;
}

std::size_t InfiniteWorldStreamer::active_beacon_waypoint_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_mm_.size();
}

float InfiniteWorldStreamer::active_beacon_distance_m() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_length_m_;
}

std::size_t InfiniteWorldStreamer::explored_node_count() const {
    return explored_nodes_.size();
}

} // namespace islwe::runtime
