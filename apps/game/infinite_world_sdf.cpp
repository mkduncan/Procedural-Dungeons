#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::runtime {

using namespace detail;

std::array<std::shared_ptr<const ChunkPlan>, 27>
InfiniteWorldStreamer::gather_neighbors_3x3x3(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    std::array<std::shared_ptr<const ChunkPlan>, 27> out{};
    int idx = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                out[static_cast<std::size_t>(idx++)] = ensure_plan(cx + dx, cy + dy, cz + dz);
            }
        }
    }
    return out;
}

float InfiniteWorldStreamer::eval_world_sdf_3d(double gx_m, double gy_m, double gz_m,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                               std::uint16_t* mat_id_out) const noexcept {
    const float wx = static_cast<float>(gx_m);
    const float wy = static_cast<float>(gy_m);
    const float wz = static_cast<float>(gz_m);

    float d_void = +16.384f;
    std::uint16_t best_mat = 0;
    float near_floor_damp = 1.0f;

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;

        float d_ch = eval_chamber_shell(*nb, wx, wy, wz);
        const float y_fl = eval_chamber_floor_y(*nb, wx, wz);
        const float d_fl = y_fl - wy;
        if (d_fl > d_ch - 0.6f && d_ch < 1.2f) {
            near_floor_damp = std::min(near_floor_damp, 0.22f);
        }
        if (nb->has_secret_vault) {
            const float svdx = wx - nb->secret_vault_x, svdz = wz - nb->secret_vault_z;
            if (svdx * svdx + svdz * svdz < (nb->secret_vault_r + 1.5f) * (nb->secret_vault_r + 1.5f)) {
                near_floor_damp = std::min(near_floor_damp, 0.08f);
            }
        }
        if (nb->has_water && nb->portal_down) {
            const float fdx = wx - nb->down_shaft_x, fdz = wz - nb->down_shaft_z;
            if (fdx * fdx + fdz * fdz < (nb->down_shaft_r + 2.4f) * (nb->down_shaft_r + 2.4f)) {
                near_floor_damp = std::min(near_floor_damp, 0.05f);
            }
        }
        d_ch = std::max(d_ch, d_fl);
        if (d_ch < d_void) best_mat = nb->primary_mat_id;
        d_void = smin_f(d_void, d_ch, 1.15f);

        for (const SdfCapsule3f& cap : nb->horiz_capsules) {
            if (!cap.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dc = eval_capsule_f(cap, wx, wy, wz, h_param);
            if (cap.has_floor) {
                const float cap_fl = cap.floor_a + (cap.floor_b - cap.floor_a) * h_param;
                const float cfl_d = cap_fl - wy;
                if (cfl_d > dc - 0.6f && dc < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.18f);
                }
                dc = std::max(dc, cfl_d);
            }
            if (dc < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dc, 1.05f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
            if (!ramp.has_floor || std::fabs(ramp.floor_b - ramp.floor_a) <= 0.05f) continue;
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            const float bax = ramp.bx - ramp.ax, baz = ramp.bz - ramp.az;
            const float seg_len = std::sqrt(bax * bax + baz * baz);
            if (seg_len <= 1e-3f) continue;
            const float tx = bax / seg_len, tz = baz / seg_len;
            const float pax = wx - ramp.ax, paz = wz - ramp.az;
            const float along = pax * tx + paz * tz;
            const float perp = std::fabs(pax * (-tz) + paz * tx);
            const float h2 = std::clamp(along / seg_len, 0.0f, 1.0f);
            const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h2;
            const float r_use = ramp.ra + (ramp.rb - ramp.ra) * h2;
            const float qa = std::fabs(along - seg_len * 0.5f) - (seg_len * 0.5f + 0.45f);
            const float qp = perp - (r_use * 0.94f);
            const float qv = std::fabs(wy - (rfl - 0.72f)) - 0.72f;
            const float oa = std::max(qa, 0.0f), op = std::max(qp, 0.0f), ov = std::max(qv, 0.0f);
            const float d_deck = std::sqrt(oa * oa + op * op + ov * ov) + std::min(std::max({qa, qp, qv}), 0.0f);
            if (-d_deck > d_void) {
                best_mat = nb->primary_mat_id;
                d_void = -d_deck;
            }
            if (std::fabs(d_deck) < 0.60f) {
                near_floor_damp = std::min(near_floor_damp, 0.10f);
            }
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& ramp : nb->spiral_ramps) {
            if (!ramp.bounds.contains(wx, wy, wz)) continue;
            float h_param = 0.0f;
            float dr = eval_capsule_f(ramp, wx, wy, wz, h_param);
            if (ramp.has_floor) {
                const float rfl = ramp.floor_a + (ramp.floor_b - ramp.floor_a) * h_param;
                const float rfl_d = rfl - wy;
                if (rfl_d > dr - 0.7f && dr < 1.2f) {
                    near_floor_damp = std::min(near_floor_damp, 0.10f);
                }
                dr = std::max(dr, rfl_d);
            }
            if (dr < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, dr, 0.50f);
        }
    }

    for (const auto& nb : neighbors) {
        if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
        for (const SdfCapsule3f& shaft : nb->vertical_shafts) {
            if (!shaft.bounds.contains(wx, wy, wz)) continue;
            float h_unused = 0.0f;
            const float ds = eval_capsule_f(shaft, wx, wy, wz, h_unused);
            if (ds < d_void) best_mat = nb->primary_mat_id;
            d_void = smin_f(d_void, ds, 0.75f);
        }
        if (nb->csg_graph && nb->csg_root != geometry::SdfGraph::kInvalidNode) {
            const Vec3Mm p_mm{static_cast<std::int64_t>(std::llround(gx_m * 1000.0)),
                              static_cast<std::int64_t>(std::llround(gy_m * 1000.0)),
                              static_cast<std::int64_t>(std::llround(gz_m * 1000.0))};
            if (nb->csg_bounds_mm.contains(p_mm)) {
                const float d_csg = static_cast<float>(nb->csg_graph->evaluate_mm(nb->csg_root, p_mm)) * 0.001f;
                if (d_csg < d_void) best_mat = nb->primary_mat_id;
                d_void = std::min(d_void, d_csg);
            }
        }
    }

    if (mat_id_out) *mat_id_out = best_mat;
    if (d_void > 2.8f || d_void < -3.4f) return d_void;
    return d_void + rock_geological_relief(wx, wy, wz, best_mat) * near_floor_damp;
}

float InfiniteWorldStreamer::eval_world_sdf_global_mm(Vec3Mm global_mm) {
    const std::int64_t cx = floor_div(global_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(global_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(global_mm.z, kChunkExtentMm);
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    float d = eval_world_sdf_3d(static_cast<double>(global_mm.x) * 0.001, static_cast<double>(global_mm.y) * 0.001,
                                static_cast<double>(global_mm.z) * 0.001, nb);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
        const Vec3Mm loc{floor_mod(global_mm.x, kChunkExtentMm), floor_mod(global_mm.y, kChunkExtentMm),
                         floor_mod(global_mm.z, kChunkExtentMm)};
        const std::int64_t mod_mm = it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)));
        d = static_cast<float>(mod_mm) * 0.001f;
    }
    return d;
}

float InfiniteWorldStreamer::eval_local_sdf(float lx_m, float ly_m, float lz_m) {
    const Vec3Mm g_mm{
        origin_chunk_.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx_m) * 1000.0)),
        origin_chunk_.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly_m) * 1000.0)),
        origin_chunk_.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz_m) * 1000.0))};
    return eval_world_sdf_global_mm(g_mm);
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_sdf_grad(float lx_m, float ly_m, float lz_m) {
    constexpr float eps = 0.08f;
    const float gx = eval_local_sdf(lx_m + eps, ly_m, lz_m) - eval_local_sdf(lx_m - eps, ly_m, lz_m);
    const float gy = eval_local_sdf(lx_m, ly_m + eps, lz_m) - eval_local_sdf(lx_m, ly_m - eps, lz_m);
    const float gz = eval_local_sdf(lx_m, ly_m, lz_m + eps) - eval_local_sdf(lx_m, ly_m, lz_m - eps);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::eval_local_collision_sdf(float lx_m, float ly_m, float lz_m, std::uint16_t* hit_mat_out,
                                                      bool* near_climbable_out, StableId ignore_entity) {
    const double gx_d = static_cast<double>(origin_chunk_.x) * kChunkM + static_cast<double>(lx_m);
    const double gy_d = static_cast<double>(origin_chunk_.y) * kChunkM + static_cast<double>(ly_m);
    const double gz_d = static_cast<double>(origin_chunk_.z) * kChunkM + static_cast<double>(lz_m);
    const float wx = static_cast<float>(gx_d);
    const float wy = static_cast<float>(gy_d);
    const float wz = static_cast<float>(gz_d);

    const Vec3Mm g_mm{static_cast<std::int64_t>(std::llround(gx_d * 1000.0)),
                      static_cast<std::int64_t>(std::llround(gy_d * 1000.0)),
                      static_cast<std::int64_t>(std::llround(gz_d * 1000.0))};
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    std::uint16_t best_mat = 0u;
    float d = eval_world_sdf_3d(gx_d, gy_d, gz_d, nb, &best_mat);

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            d = static_cast<float>(it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)))) *
                0.001f;
        }

        // Union solid 3D props, columns, timbers, closed gates & ladders from active chunk plans
        for (const auto& plan_ptr : nb) {
            if (!plan_ptr || !plan_ptr->expanded_bounds_3d.contains(wx, wy, wz)) continue;
            const bool gate_open =
                gate_open_states_.count(plan_ptr->coord) ? gate_open_states_.at(plan_ptr->coord) : false;
            for (const auto& col : plan_ptr->prop_colliders) {
                if (col.is_gate && gate_open) continue;
                const float dc = eval_collider_f(col, wx, wy, wz);
                if (col.climbable) {
                    if (dc < 0.48f) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                // dc < 0 inside solid prop -> -dc > 0 solid convention matching rock SDF.
                if (-dc > d) {
                    d = -dc;
                    best_mat = col.mat_id;
                }
            }
        }

        // Collide against solid dynamic entities (minecarts, sluice capstans, NPCs, hostile predators)
        for (const auto& e : entities_) {
            if (!e.active) continue;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) && e.id.hi == ignore_entity.hi &&
                e.id.lo == ignore_entity.lo) {
                continue;
            }
            if (e.kind == InteractiveKind::HoistLift) {
                // Solid walkable cage deck slab (1.08m x 0.12m x 1.08m) so player can stand inside the hoist over open
                // shafts.
                const float qx = std::fabs(wx - e.gx) - 1.08f;
                const float qy = std::fabs(wy - (e.gy - 0.08f)) - 0.10f;
                const float qz = std::fabs(wz - e.gz) - 1.08f;
                const float ox_c = std::max(qx, 0.0f), oy_c = std::max(qy, 0.0f), oz_c = std::max(qz, 0.0f);
                const float dh =
                    std::sqrt(ox_c * ox_c + oy_c * oy_c + oz_c * oz_c) + std::min(std::max({qx, qy, qz}), 0.0f);
                if (-dh > d) {
                    d = -dh;
                    best_mat = 3u;
                }
                continue;
            }
            if (e.kind != InteractiveKind::Minecart && e.kind != InteractiveKind::SluiceWheel &&
                e.kind != InteractiveKind::NpcExplorer && e.kind != InteractiveKind::HostilePredator)
                continue;
            const float dx = wx - e.gx, dz = wz - e.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float qh = std::sqrt(dx * dx + dz * dz) - e.radius_m;
            const float qv = std::fabs(wy - (e.gy + e.half_h_m)) - e.half_h_m;
            const float oh = std::max(qh, 0.0f), ov = std::max(qv, 0.0f);
            const float de = std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0f);
            if (-de > d) {
                d = -de;
                best_mat = (e.kind == InteractiveKind::HostilePredator)
                               ? 9u
                               : ((e.kind == InteractiveKind::NpcExplorer) ? 2u : 3u);
            }
        }

        // Collide against conserved Hoek-Brown collapse talus rubble mounds (§8.3.1)
        for (const auto& tm : talus_mounds_) {
            const float dx = wx - tm.gx, dy = wy - tm.gy, dz = wz - tm.gz;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float dt_m = std::sqrt(dx * dx + dy * dy * 2.2f + dz * dz) - tm.radius_m;
            if (-dt_m > d) {
                d = -dt_m;
                best_mat = 0u;
            }
        }

        // Collide against player-erected floor-to-ceiling Timber Shoring Posts (§8.3)
        for (const auto& sp : shoring_posts_) {
            const float dx = wx - sp.gx, dz = wz - sp.gz;
            if (dx * dx + dz * dz > 4.0f) continue;
            const float mid_y = 0.5f * (sp.floor_gy + sp.ceil_gy);
            const float half_h = std::max(0.5f, 0.5f * (sp.ceil_gy - sp.floor_gy));
            const float dsp = eval_box_f(wx, wy, wz, sp.gx, mid_y, sp.gz, 0.16f, half_h, 0.16f);
            if (-dsp > d) {
                d = -dsp;
                best_mat = 2u;
            }
        }

        // Collide against live 3D Rigid-Body Supply Crates & Spall Boulders so player can stand on or push them (§11.3)
        for (const auto& pp : physics_props_) {
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) continue;
            const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f;
            const float py = static_cast<float>(pp.body.pos_mm.y) * 0.001f;
            const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f;
            const float dx = wx - px, dz = wz - pz;
            if (dx * dx + dz * dz > 6.25f) continue;
            float dp = 10.0f;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                const float r_m = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                const float dy = wy - py;
                dp = std::sqrt(dx * dx + dy * dy + dz * dz) - r_m;
            } else {
                const float hx = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                const float hy = static_cast<float>(pp.body.half_extents_mm.y) * 0.001f;
                const float hz = static_cast<float>(pp.body.half_extents_mm.z) * 0.001f;
                dp = eval_box_f(wx, wy, wz, px, py, pz, hx, hy, hz);
            }
            if (-dp > d) {
                d = -dp;
                best_mat = (pp.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u;
            }
        }
    }

    if (hit_mat_out) *hit_mat_out = best_mat;
    if (near_climbable_out) *near_climbable_out = near_climb;
    return d;
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_collision_grad(float lx_m, float ly_m, float lz_m,
                                                                      StableId ignore_entity) {
    constexpr float eps = 0.07f;
    const float gx = eval_local_collision_sdf(lx_m + eps, ly_m, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m - eps, ly_m, lz_m, nullptr, nullptr, ignore_entity);
    const float gy = eval_local_collision_sdf(lx_m, ly_m + eps, lz_m, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m - eps, lz_m, nullptr, nullptr, ignore_entity);
    const float gz = eval_local_collision_sdf(lx_m, ly_m, lz_m + eps, nullptr, nullptr, ignore_entity) -
                     eval_local_collision_sdf(lx_m, ly_m, lz_m - eps, nullptr, nullptr, ignore_entity);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {-gx / l, -gy / l, -gz / l};
}

float InfiniteWorldStreamer::effective_chunk_water_y(const ChunkPlan& plan) const {
    if (!plan.has_water) return plan.water_y;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = sluice_water_deltas_.find(plan.coord);
    return plan.water_y + ((it != sluice_water_deltas_.end()) ? it->second : 0.0f);
}

} // namespace islwe::runtime
