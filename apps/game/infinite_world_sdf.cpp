#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::runtime {

using namespace detail;

std::array<std::shared_ptr<const ChunkPlan>, 27>
InfiniteWorldStreamer::gather_neighbors_3x3x3(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    std::array<std::shared_ptr<const ChunkPlan>, 27> out{};
    std::array<ChunkCoord3D, 27> coords{};
    std::uint32_t missing_mask = 0u;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        int idx = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    const ChunkCoord3D c{cx + dx, cy + dy, cz + dz};
                    coords[static_cast<std::size_t>(idx)] = c;
                    if (auto it = plans_.find(c); it != plans_.end() && it->second) {
                        out[static_cast<std::size_t>(idx)] = it->second;
                    } else {
                        missing_mask |= (1u << static_cast<unsigned>(idx));
                    }
                    ++idx;
                }
            }
        }
    }
    if (missing_mask != 0u) {
        for (int idx = 0; idx < 27; ++idx) {
            if ((missing_mask & (1u << static_cast<unsigned>(idx))) != 0u) {
                const auto c = coords[static_cast<std::size_t>(idx)];
                out[static_cast<std::size_t>(idx)] = ensure_plan(c.x, c.y, c.z);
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

std::int64_t InfiniteWorldStreamer::eval_collision_sdf_mm(Vec3Mm g_mm, std::uint16_t* hit_mat_out,
                                                          bool* near_climbable_out, StableId ignore_entity) {
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    std::uint16_t best_mat = 0u;
    double d_mm = static_cast<double>(eval_world_sdf_mm(g_mm, nb, &best_mat)) * 1000.0;

    auto eval_box_mm_d = [](double px, double py, double pz, double cx_m, double cy_m, double cz_m, double hx,
                            double hy, double hz) noexcept -> double {
        const double qx = std::fabs(px - cx_m) - hx;
        const double qy = std::fabs(py - cy_m) - hy;
        const double qz = std::fabs(pz - cz_m) - hz;
        const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
        return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0);
    };

    auto eval_collider_mm_d = [&](const SolidCollider3f& col, double plx_mm, double ply_mm,
                                  double plz_mm) noexcept -> double {
        const double clx = static_cast<double>(col.lx) * 1000.0;
        const double cly = static_cast<double>(col.ly) * 1000.0;
        const double clz = static_cast<double>(col.lz) * 1000.0;
        const double chx = static_cast<double>(col.hx) * 1000.0;
        const double chy = static_cast<double>(col.hy) * 1000.0;
        const double chz = static_cast<double>(col.hz) * 1000.0;
        if (col.shape == ColliderShape::CylinderY) {
            const double dx = plx_mm - clx;
            const double dz = plz_mm - clz;
            const double qh = std::sqrt(dx * dx + dz * dz) - chx;
            const double qv = std::fabs(ply_mm - cly) - chy;
            const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
            return std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
        }
        if (col.shape == ColliderShape::Sphere) {
            const double dx = plx_mm - clx;
            const double dy = ply_mm - cly;
            const double dz = plz_mm - clz;
            return std::sqrt(dx * dx + dy * dy + dz * dz) - chx;
        }
        return eval_box_mm_d(plx_mm, ply_mm, plz_mm, clx, cly, clz, chx, chy, chz);
    };

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(ChunkCoord3D{cx, cy, cz}); it != sparse_edits_.end()) {
            const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                             floor_mod(g_mm.z, kChunkExtentMm)};
            d_mm = static_cast<double>(it->second->sample_mm(loc, static_cast<std::int64_t>(std::llround(d_mm))));
        }

        // Union solid 3D props, columns, timbers, closed gates & ladders in exact binary64 mm (AP2-B8, §1.2)
        for (const auto& plan_ptr : nb) {
            if (!plan_ptr) continue;
            const double plx_mm = static_cast<double>(g_mm.x - plan_ptr->coord.x * kChunkExtentMm);
            const double ply_mm = static_cast<double>(g_mm.y - plan_ptr->coord.y * kChunkExtentMm);
            const double plz_mm = static_cast<double>(g_mm.z - plan_ptr->coord.z * kChunkExtentMm);
            if (!plan_ptr->expanded_bounds_3d.contains(static_cast<float>(plx_mm * 0.001),
                                                       static_cast<float>(ply_mm * 0.001),
                                                       static_cast<float>(plz_mm * 0.001))) {
                continue;
            }
            const bool gate_open =
                gate_open_states_.count(plan_ptr->coord) ? gate_open_states_.at(plan_ptr->coord) : false;
            for (const auto& col : plan_ptr->prop_colliders) {
                if (col.is_gate && gate_open) continue;
                const double dc_mm = eval_collider_mm_d(col, plx_mm, ply_mm, plz_mm);
                if (col.climbable) {
                    if (dc_mm < 480.0) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                if (-dc_mm > d_mm) {
                    d_mm = -dc_mm;
                    best_mat = col.mat_id;
                }
            }
        }

        // Collide against solid dynamic entities using exact integer mm deltas + binary64 math (§1.2)
        for (const auto& e : entities_) {
            if (!e.active) continue;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) && e.id.hi == ignore_entity.hi &&
                e.id.lo == ignore_entity.lo) {
                continue;
            }
            const std::int64_t dx_mm = g_mm.x - e.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - e.pos_mm.z;
            if (std::llabs(dx_mm) > 3500LL || std::llabs(dz_mm) > 3500LL) continue;
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - e.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);

            if (e.kind == InteractiveKind::HoistLift) {
                const double dh_mm = eval_box_mm_d(dx, dy, dz, 0.0, -80.0, 0.0, 1080.0, 100.0, 1080.0);
                if (-dh_mm > d_mm) {
                    d_mm = -dh_mm;
                    best_mat = 3u;
                }
                continue;
            }
            if (e.kind != InteractiveKind::Minecart && e.kind != InteractiveKind::SluiceWheel &&
                e.kind != InteractiveKind::NpcExplorer && e.kind != InteractiveKind::HostilePredator) {
                continue;
            }
            if (dx * dx + dz * dz > 9'000'000.0) continue;
            const double r_mm = static_cast<double>(e.radius_m) * 1000.0;
            const double hh_mm = static_cast<double>(e.half_h_m) * 1000.0;
            const double qh = std::sqrt(dx * dx + dz * dz) - r_mm;
            const double qv = std::fabs(dy - hh_mm) - hh_mm;
            const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
            const double de_mm = std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
            if (-de_mm > d_mm) {
                d_mm = -de_mm;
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
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - tm.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 9'000'000.0) continue;
            const double dt_mm =
                std::sqrt(dx * dx + dy * dy * 2.2 + dz * dz) - static_cast<double>(tm.radius_m) * 1000.0;
            if (-dt_mm > d_mm) {
                d_mm = -dt_mm;
                best_mat = 0u;
            }
        }

        // Collide against player-erected floor-to-ceiling Timber Shoring Posts (§8.3)
        for (const auto& sp : shoring_posts_) {
            const std::int64_t dx_mm = g_mm.x - sp.base_mm.x;
            const std::int64_t dz_mm = g_mm.z - sp.base_mm.z;
            if (std::llabs(dx_mm) > 2500LL || std::llabs(dz_mm) > 2500LL) continue;
            const double dx = static_cast<double>(dx_mm);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 4'000'000.0) continue;
            const std::int64_t mid_y_mm = (sp.base_mm.y + sp.ceil_y_mm) / 2;
            const double dy = static_cast<double>(g_mm.y - mid_y_mm);
            const double half_h = std::max(500.0, static_cast<double>(sp.ceil_y_mm - sp.base_mm.y) * 0.5);
            const double dsp_mm = eval_box_mm_d(dx, dy, dz, 0.0, 0.0, 0.0, 160.0, half_h, 160.0);
            if (-dsp_mm > d_mm) {
                d_mm = -dsp_mm;
                best_mat = 2u;
            }
        }

        // Collide against live 3D Rigid-Body Supply Crates & Spall Boulders (§11.3)
        for (const auto& pp : physics_props_) {
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) continue;
            const std::int64_t dx_mm = g_mm.x - pp.body.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - pp.body.pos_mm.z;
            if (std::llabs(dx_mm) > 3000LL || std::llabs(dz_mm) > 3000LL) continue;
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - pp.body.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 6'250'000.0) continue;
            double dp_mm = 10'000.0;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                dp_mm = std::sqrt(dx * dx + dy * dy + dz * dz) - static_cast<double>(pp.body.half_extents_mm.x);
            } else {
                dp_mm = eval_box_mm_d(dx, dy, dz, 0.0, 0.0, 0.0, static_cast<double>(pp.body.half_extents_mm.x),
                                      static_cast<double>(pp.body.half_extents_mm.y),
                                      static_cast<double>(pp.body.half_extents_mm.z));
            }
            if (-dp_mm > d_mm) {
                d_mm = -dp_mm;
                best_mat = (pp.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u;
            }
        }
    }

    if (hit_mat_out) *hit_mat_out = best_mat;
    if (near_climbable_out) *near_climbable_out = near_climb;
    return static_cast<std::int64_t>(std::llround(d_mm));
}

float InfiniteWorldStreamer::eval_local_collision_sdf(float lx_m, float ly_m, float lz_m, std::uint16_t* hit_mat_out,
                                                      bool* near_climbable_out, StableId ignore_entity) {
    const Vec3Mm g_mm = chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m);
    return static_cast<float>(eval_collision_sdf_mm(g_mm, hit_mat_out, near_climbable_out, ignore_entity)) * 0.001f;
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
