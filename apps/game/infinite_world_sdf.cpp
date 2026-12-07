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

float InfiniteWorldStreamer::eval_world_sdf_mm(Vec3Mm global_mm,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                               std::uint16_t* mat_id_out) const noexcept {
    return ChunkEvalAccelerator::eval_plans_mm(world_key_, macro_shift_, global_mm, neighbors, mat_id_out);
}

float InfiniteWorldStreamer::eval_world_sdf_3d(double gx_m, double gy_m, double gz_m,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                               std::uint16_t* mat_id_out) const noexcept {
    const Vec3Mm global_mm{static_cast<std::int64_t>(std::llround(gx_m * 1000.0)),
                           static_cast<std::int64_t>(std::llround(gy_m * 1000.0)),
                           static_cast<std::int64_t>(std::llround(gz_m * 1000.0))};
    return eval_world_sdf_mm(global_mm, neighbors, mat_id_out);
}

float InfiniteWorldStreamer::eval_world_sdf_global_mm(Vec3Mm global_mm) {
    const std::int64_t cx = floor_div(global_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(global_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(global_mm.z, kChunkExtentMm);
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    float d = eval_world_sdf_mm(global_mm, nb);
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
    return eval_world_sdf_global_mm(chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m));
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
    const Vec3Mm g_mm = chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m);
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    std::uint16_t best_mat = 0u;
    float d = eval_world_sdf_mm(g_mm, nb, &best_mat);

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            d = static_cast<float>(it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)))) *
                0.001f;
        }

        // Union solid 3D props, columns, timbers, closed gates & ladders in exact chunk-local coordinates (AP2-B8)
        for (const auto& plan_ptr : nb) {
            if (!plan_ptr) continue;
            const auto lp = mm_to_chunk_local_f(g_mm, plan_ptr->coord);
            const float plx = lp[0], ply = lp[1], plz = lp[2];
            if (!plan_ptr->expanded_bounds_3d.contains(plx, ply, plz)) continue;
            const bool gate_open =
                gate_open_states_.count(plan_ptr->coord) ? gate_open_states_.at(plan_ptr->coord) : false;
            for (const auto& col : plan_ptr->prop_colliders) {
                if (col.is_gate && gate_open) continue;
                const float dc = eval_collider_f(col, plx, ply, plz);
                if (col.climbable) {
                    if (dc < 0.48f) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                if (-dc > d) {
                    d = -dc;
                    best_mat = col.mat_id;
                }
            }
        }

        // Collide against solid dynamic entities using exact integer mm deltas first (precision-invariant at any cx)
        for (const auto& e : entities_) {
            if (!e.active) continue;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) && e.id.hi == ignore_entity.hi &&
                e.id.lo == ignore_entity.lo) {
                continue;
            }
            const std::int64_t dx_mm = g_mm.x - e.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - e.pos_mm.z;
            if (std::llabs(dx_mm) > 3500LL || std::llabs(dz_mm) > 3500LL) continue;
            const float dx = static_cast<float>(dx_mm) * 0.001f;
            const float dy = static_cast<float>(g_mm.y - e.pos_mm.y) * 0.001f;
            const float dz = static_cast<float>(dz_mm) * 0.001f;

            if (e.kind == InteractiveKind::HoistLift) {
                const float qx = std::fabs(dx) - 1.08f;
                const float qy = std::fabs(dy + 0.08f) - 0.10f;
                const float qz = std::fabs(dz) - 1.08f;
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
            if (dx * dx + dz * dz > 9.0f) continue;
            const float qh = std::sqrt(dx * dx + dz * dz) - e.radius_m;
            const float qv = std::fabs(dy - e.half_h_m) - e.half_h_m;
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
            const std::int64_t dx_mm = g_mm.x - tm.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - tm.pos_mm.z;
            if (std::llabs(dx_mm) > 3500LL || std::llabs(dz_mm) > 3500LL) continue;
            const float dx = static_cast<float>(dx_mm) * 0.001f;
            const float dy = static_cast<float>(g_mm.y - tm.pos_mm.y) * 0.001f;
            const float dz = static_cast<float>(dz_mm) * 0.001f;
            if (dx * dx + dz * dz > 9.0f) continue;
            const float dt_m = std::sqrt(dx * dx + dy * dy * 2.2f + dz * dz) - tm.radius_m;
            if (-dt_m > d) {
                d = -dt_m;
                best_mat = 0u;
            }
        }

        // Collide against player-erected floor-to-ceiling Timber Shoring Posts (§8.3)
        for (const auto& sp : shoring_posts_) {
            const std::int64_t dx_mm = g_mm.x - sp.base_mm.x;
            const std::int64_t dz_mm = g_mm.z - sp.base_mm.z;
            if (std::llabs(dx_mm) > 2500LL || std::llabs(dz_mm) > 2500LL) continue;
            const float dx = static_cast<float>(dx_mm) * 0.001f;
            const float dz = static_cast<float>(dz_mm) * 0.001f;
            if (dx * dx + dz * dz > 4.0f) continue;
            const std::int64_t mid_y_mm = (sp.base_mm.y + sp.ceil_y_mm) / 2;
            const float dy = static_cast<float>(g_mm.y - mid_y_mm) * 0.001f;
            const float half_h = std::max(0.5f, static_cast<float>(sp.ceil_y_mm - sp.base_mm.y) * 0.0005f);
            const float dsp = eval_box_f(dx, dy, dz, 0.0f, 0.0f, 0.0f, 0.16f, half_h, 0.16f);
            if (-dsp > d) {
                d = -dsp;
                best_mat = 2u;
            }
        }

        // Collide against live 3D Rigid-Body Supply Crates & Spall Boulders (§11.3)
        for (const auto& pp : physics_props_) {
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) continue;
            const std::int64_t dx_mm = g_mm.x - pp.body.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - pp.body.pos_mm.z;
            if (std::llabs(dx_mm) > 3000LL || std::llabs(dz_mm) > 3000LL) continue;
            const float dx = static_cast<float>(dx_mm) * 0.001f;
            const float dy = static_cast<float>(g_mm.y - pp.body.pos_mm.y) * 0.001f;
            const float dz = static_cast<float>(dz_mm) * 0.001f;
            if (dx * dx + dz * dz > 6.25f) continue;
            float dp = 10.0f;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                const float r_m = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                dp = std::sqrt(dx * dx + dy * dy + dz * dz) - r_m;
            } else {
                const float hx = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
                const float hy = static_cast<float>(pp.body.half_extents_mm.y) * 0.001f;
                const float hz = static_cast<float>(pp.body.half_extents_mm.z) * 0.001f;
                dp = eval_box_f(dx, dy, dz, 0.0f, 0.0f, 0.0f, hx, hy, hz);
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

float InfiniteWorldStreamer::effective_chunk_water_ly(const ChunkPlan& plan) const {
    if (!plan.has_water) return plan.water_ly;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = sluice_water_deltas_.find(plan.coord);
    return plan.water_ly + ((it != sluice_water_deltas_.end()) ? it->second : 0.0f);
}

std::int64_t InfiniteWorldStreamer::effective_chunk_water_mm(const ChunkPlan& plan) const {
    return plan.coord.y * kChunkExtentMm +
           static_cast<std::int64_t>(std::llround(static_cast<double>(effective_chunk_water_ly(plan)) * 1000.0));
}

} // namespace islwe::runtime
