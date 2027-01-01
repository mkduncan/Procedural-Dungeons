#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>

namespace islwe::runtime {

using namespace detail;

namespace {

[[nodiscard]] inline bool speleo_domain_hits_plan(const ChunkPlan& plan, const AabbMm* domain_mm) noexcept {
    if (domain_mm == nullptr) return true;
    const AabbMm& b = plan.speleothem_bounds_mm;
    if (b.min.x > b.max.x || b.min.y > b.max.y || b.min.z > b.max.z) return false;
    if (domain_mm->min.x > domain_mm->max.x || domain_mm->min.y > domain_mm->max.y ||
        domain_mm->min.z > domain_mm->max.z) {
        return false;
    }
    return b.intersects(*domain_mm);
}

} // namespace

std::array<std::shared_ptr<const ChunkPlan>, 27> InfiniteWorldStreamer::gather_neighbors_3x3x3_for_domain(
    std::int64_t cx, std::int64_t cy, std::int64_t cz, const AabbMm* speleo_domain_mm, bool require_self_speleothems) {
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
                    if (auto it = plans_.find(c); it != plans_.end() && it->second.plan) {
                        const AabbMm* need_dom = (require_self_speleothems && idx == 13) ? nullptr : speleo_domain_mm;
                        if (it->second.plan->speleothems_ready ||
                            !speleo_domain_hits_plan(*it->second.plan, need_dom)) {
                            out[static_cast<std::size_t>(idx)] = it->second.plan;
                        } else {
                            missing_mask |= (1u << static_cast<unsigned>(idx));
                        }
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
                const AabbMm* need_dom = (require_self_speleothems && idx == 13) ? nullptr : speleo_domain_mm;
                out[static_cast<std::size_t>(idx)] = ensure_plan_impl(c.x, c.y, c.z, need_dom, false);
            }
        }
    }
    return out;
}

std::array<std::shared_ptr<const ChunkPlan>, 27>
InfiniteWorldStreamer::gather_neighbors_3x3x3(std::int64_t cx, std::int64_t cy, std::int64_t cz) {
    return gather_neighbors_3x3x3_for_domain(cx, cy, cz, nullptr, true);
}

double InfiniteWorldStreamer::eval_world_sdf_mm_exact(Vec3Mm global_mm,
                                                      const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                                      std::uint16_t* mat_id_out) const noexcept {
    return ChunkEvalAccelerator::eval_plans_mm_d(world_key_, macro_shift_, global_mm, neighbors, mat_id_out);
}

float InfiniteWorldStreamer::eval_world_sdf_mm(Vec3Mm global_mm,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                               std::uint16_t* mat_id_out) const noexcept {
    return static_cast<float>(eval_world_sdf_mm_exact(global_mm, neighbors, mat_id_out) * 0.001);
}

float InfiniteWorldStreamer::eval_world_sdf_3d(double gx_m, double gy_m, double gz_m,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& neighbors,
                                               std::uint16_t* mat_id_out) const noexcept {
    const Vec3Mm global_mm{static_cast<std::int64_t>(std::llround(gx_m * 1000.0)),
                           static_cast<std::int64_t>(std::llround(gy_m * 1000.0)),
                           static_cast<std::int64_t>(std::llround(gz_m * 1000.0))};
    return eval_world_sdf_mm(global_mm, neighbors, mat_id_out);
}

double InfiniteWorldStreamer::rock_distance_mm(Vec3Mm global_mm, ChunkCoord3D room,
                                               const std::array<std::shared_ptr<const ChunkPlan>, 27>& plans,
                                               const geometry::SparseChunkVolume* dug, std::uint16_t* mat_id_out,
                                               bool include_speleothems) const noexcept {
    SdfEditEvalHook edit_hook{};
    struct SingleEditCtx {
        const geometry::SparseChunkVolume* vol;
        std::int64_t cx, cy, cz;
    } edit_ctx{dug, room.x, room.y, room.z};
    if (dug != nullptr) {
        edit_hook.ctx = &edit_ctx;
        edit_hook.fn = [](void* ctx, Vec3Mm p_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept -> bool {
            const auto* ec = static_cast<const SingleEditCtx*>(ctx);
            const std::int64_t px = floor_div(p_mm.x, kChunkExtentMm);
            const std::int64_t py = floor_div(p_mm.y, kChunkExtentMm);
            const std::int64_t pz = floor_div(p_mm.z, kChunkExtentMm);
            if (px != ec->cx || py != ec->cy || pz != ec->cz) return false;
            const Vec3Mm loc{floor_mod(p_mm.x, kChunkExtentMm), floor_mod(p_mm.y, kChunkExtentMm),
                             floor_mod(p_mm.z, kChunkExtentMm)};
            const std::int64_t sampled = ec->vol->sample_mm(loc, base_mm);
            if (sampled == base_mm) return false;
            *out_mm = sampled;
            return true;
        };
    }
    return ChunkEvalAccelerator::eval_plans_mm_d(world_key_, macro_shift_, global_mm, plans, mat_id_out, edit_hook,
                                                 include_speleothems);
}

float InfiniteWorldStreamer::eval_world_sdf_global_mm(Vec3Mm global_mm, std::uint16_t* mat_id_out,
                                                      bool include_speleothems) {
    const ChunkCoord3D c{floor_div(global_mm.x, kChunkExtentMm), floor_div(global_mm.y, kChunkExtentMm),
                         floor_div(global_mm.z, kChunkExtentMm)};
    const AabbMm probe_dom =
        include_speleothems ? AabbMm{global_mm, global_mm} : AabbMm{Vec3Mm{1, 1, 1}, Vec3Mm{0, 0, 0}};
    const auto nb = gather_neighbors_3x3x3_for_domain(c.x, c.y, c.z, &probe_dom, false);
    std::shared_ptr<const geometry::SparseChunkVolume> chunk_edit;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        chunk_edit = edits_of_locked(c);
    }
    return static_cast<float>(rock_distance_mm(global_mm, c, nb, chunk_edit.get(), mat_id_out, include_speleothems) *
                              0.001);
}

float InfiniteWorldStreamer::eval_local_sdf(float lx_m, float ly_m, float lz_m) {
    return eval_world_sdf_global_mm(chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m));
}

std::array<float, 3> InfiniteWorldStreamer::view_from(float lx_m, float ly_m, float lz_m) {
    constexpr float kFromRockM = 0.3f;
    std::array<float, 3> at{lx_m, ly_m, lz_m};
    for (int i = 0; i < 2; ++i) {
        const float room = eval_local_sdf(at[0], at[1], at[2]);
        if (room >= kFromRockM) break;
        // Over so wide a stretch the slope goes to 0 between two walls, and the view does not jump from one to the
        // other.
        std::array<float, 3> slope{};
        for (std::size_t axis = 0; axis < 3u; ++axis) {
            auto there = at, back = at;
            there[axis] += kFromRockM;
            back[axis] -= kFromRockM;
            slope[axis] = (eval_local_sdf(there[0], there[1], there[2]) - eval_local_sdf(back[0], back[1], back[2])) /
                          (2.0f * kFromRockM);
        }
        for (std::size_t axis = 0; axis < 3u; ++axis)
            at[axis] += slope[axis] * (kFromRockM - std::max(room, 0.0f));
    }
    return at;
}

std::array<float, 3> InfiniteWorldStreamer::eval_local_sdf_grad(float lx_m, float ly_m, float lz_m) {
    constexpr float eps = 0.08f;
    const float gx = eval_local_sdf(lx_m + eps, ly_m, lz_m) - eval_local_sdf(lx_m - eps, ly_m, lz_m);
    const float gy = eval_local_sdf(lx_m, ly_m + eps, lz_m) - eval_local_sdf(lx_m, ly_m - eps, lz_m);
    const float gz = eval_local_sdf(lx_m, ly_m, lz_m + eps) - eval_local_sdf(lx_m, ly_m, lz_m - eps);
    const float l = std::max(std::sqrt(gx * gx + gy * gy + gz * gz), 1e-5f);
    return {gx / l, gy / l, gz / l};
}

std::int64_t InfiniteWorldStreamer::eval_collision_sdf_mm(Vec3Mm g_mm, std::uint16_t* hit_mat_out,
                                                          bool* near_climbable_out, StableId ignore_entity) {
    CollisionSurroundings around;
    return eval_collision_sdf_mm(g_mm, around, hit_mat_out, near_climbable_out, ignore_entity);
}

namespace {

constexpr std::int64_t kNearMm = 3'000;       // A movement asks no farther from its first place
constexpr std::int64_t kSolidsNearMm = 2'000; // All parts of rooms that are no farther from a place are known there
constexpr std::int64_t kBodyReachMm = 3'500;  // From farther on over the ground no body is asked

const SolidColliderMm& solid_of(const SolidColliderMm& solid) noexcept {
    return solid;
}
const SolidColliderMm& solid_of(const SolidColliderMm* solid) noexcept {
    return *solid;
}

Vec3Mm in_room(const ChunkPlan& plan, Vec3Mm g_mm) noexcept {
    return {g_mm.x - plan.coord.x * kChunkExtentMm, g_mm.y - plan.coord.y * kChunkExtentMm,
            g_mm.z - plan.coord.z * kChunkExtentMm};
}

} // namespace

const WhatIsNear* InfiniteWorldStreamer::near_locked(CollisionSurroundings& around, Vec3Mm g_mm) const {
    if (!around.for_one_movement || !around.serves_whole_chunk) return nullptr;
    if (!around.near) {
        auto& near = around.near.emplace();
        near.middle_mm = g_mm;
        for (const auto& plan : around.plans) {
            if (!plan) continue;
            const Vec3Mm rel_mm = in_room(*plan, g_mm);
            if (!plan->expanded_bounds_mm.expand(kNearMm).contains(rel_mm)) continue;
            WhatIsNear::Solids room{plan.get(), {}};
            for (const auto& col : plan->prop_colliders)
                if (beside_collider_mm(col, rel_mm) <= kNearMm + kSolidsNearMm) room.solids.push_back(&col);
            near.rooms.push_back(std::move(room));
        }
        const auto is_near = [&](Vec3Mm at_mm) {
            return std::max(std::llabs(at_mm.x - g_mm.x), std::llabs(at_mm.z - g_mm.z)) <= kNearMm + kBodyReachMm;
        };
        for (const auto& e : population().inhabitants)
            if (e.active && is_near(e.pos_mm)) near.inhabitants.push_back(&e);
        for (const auto& tm : population().heaps)
            if (is_near(tm.pos_mm)) near.heaps.push_back(&tm);
        for (const auto& pp : population().things)
            if (pp.active && is_near(pp.body.pos_mm)) near.things.push_back(&pp);
    }
    const Vec3Mm& m = around.near->middle_mm;
    const bool here =
        std::max({std::llabs(g_mm.x - m.x), std::llabs(g_mm.y - m.y), std::llabs(g_mm.z - m.z)}) <= kNearMm;
    return here ? &*around.near : nullptr;
}

std::int64_t InfiniteWorldStreamer::eval_collision_sdf_mm(Vec3Mm g_mm, CollisionSurroundings& around,
                                                          std::uint16_t* hit_mat_out, bool* near_climbable_out,
                                                          StableId ignore_entity) {
    const std::int64_t cx = floor_div(g_mm.x, kChunkExtentMm);
    const std::int64_t cy = floor_div(g_mm.y, kChunkExtentMm);
    const std::int64_t cz = floor_div(g_mm.z, kChunkExtentMm);

    const bool in_box = around.has_box_domain && around.box_domain_mm.contains(g_mm);
    const bool cached_here =
        (around.chunk == ChunkCoord3D{cx, cy, cz}) && (around.serves_whole_chunk || (in_box && around.plans[13]));
    if (!cached_here) {
        around.chunk = ChunkCoord3D{cx, cy, cz};
        around.near.reset();
        if (in_box) {
            constexpr std::int64_t kExpandMm = 10'500LL;
            around.plans.fill(nullptr);
            int idx = 0;
            for (std::int64_t dz = -1; dz <= 1; ++dz) {
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dx = -1; dx <= 1; ++dx, ++idx) {
                        const std::int64_t nx = cx + dx, ny = cy + dy, nz = cz + dz;
                        const AabbMm nb_exp{Vec3Mm{nx * kChunkExtentMm - kExpandMm, ny * kChunkExtentMm - kExpandMm,
                                                   nz * kChunkExtentMm - kExpandMm},
                                            Vec3Mm{(nx + 1) * kChunkExtentMm + kExpandMm,
                                                   (ny + 1) * kChunkExtentMm + kExpandMm,
                                                   (nz + 1) * kChunkExtentMm + kExpandMm}};
                        if (idx == 13 || nb_exp.intersects(around.box_domain_mm)) {
                            around.plans[static_cast<std::size_t>(idx)] =
                                ensure_plan_impl(nx, ny, nz, &around.box_domain_mm);
                        }
                    }
                }
            }
            around.serves_whole_chunk = false;
        } else {
            const AabbMm probe_dom{g_mm, g_mm};
            around.plans = gather_neighbors_3x3x3_for_domain(cx, cy, cz, &probe_dom, false);
            around.serves_whole_chunk = std::all_of(around.plans.begin(), around.plans.end(),
                                                    [](const auto& plan) { return plan && plan->speleothems_ready; });
        }
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            around.edit = edits_of_locked(around.chunk);
        }
        if (around.may_use_prepared && around.serves_whole_chunk) {
            around.prepared = find_terrain_accel(around.chunk, macro_shift_, around.plans);
        } else if (around.may_use_prepared && in_box) {
            auto built = std::make_shared<ChunkEvalAccelerator>();
            built->build(world_key_, macro_shift_, around.plans, around.box_domain_mm);
            around.prepared = built->same_as_plans ? std::move(built) : nullptr;
        } else {
            around.prepared = nullptr;
        }
        if (around.prepared && !around.prepared->same_as_plans) around.prepared = nullptr;
    }
    const auto& nb = around.plans;
    const auto& chunk_edit = around.edit;
    SdfEditEvalHook edit_hook{};
    struct CollEditCtx {
        const geometry::SparseChunkVolume* vol;
        std::int64_t cx, cy, cz;
    } edit_ctx{chunk_edit.get(), cx, cy, cz};
    if (chunk_edit) {
        edit_hook.ctx = &edit_ctx;
        edit_hook.fn = [](void* ctx, Vec3Mm p_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept -> bool {
            const auto* ec = static_cast<const CollEditCtx*>(ctx);
            const std::int64_t px = floor_div(p_mm.x, kChunkExtentMm);
            const std::int64_t py = floor_div(p_mm.y, kChunkExtentMm);
            const std::int64_t pz = floor_div(p_mm.z, kChunkExtentMm);
            if (px != ec->cx || py != ec->cy || pz != ec->cz) return false;
            const Vec3Mm loc{floor_mod(p_mm.x, kChunkExtentMm), floor_mod(p_mm.y, kChunkExtentMm),
                             floor_mod(p_mm.z, kChunkExtentMm)};
            const std::int64_t sampled = ec->vol->sample_mm(loc, base_mm);
            if (sampled == base_mm) return false;
            *out_mm = sampled;
            return true;
        };
    }
    std::uint16_t best_mat = 0u;
    double d_mm = around.prepared
                      ? around.prepared->eval_mm_d(g_mm, &best_mat, edit_hook)
                      : ChunkEvalAccelerator::eval_plans_mm_d(world_key_, macro_shift_, g_mm, nb, &best_mat, edit_hook);

    auto eval_box_mm_d = [](double px, double py, double pz, double cx_m, double cy_m, double cz_m, double hx,
                            double hy, double hz) noexcept -> double {
        const double qx = std::fabs(px - cx_m) - hx;
        const double qy = std::fabs(py - cy_m) - hy;
        const double qz = std::fabs(pz - cz_m) - hz;
        const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
        return std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0);
    };

    bool near_climb = false;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);

        const WhatIsNear* const near = near_locked(around, g_mm);

        // Union solid 3D props, columns, timbers, closed gates & ladders in exact integer mm + binary64 (§2.1, AP1-B6)
        const auto ask_solids_of = [&](const ChunkPlan& plan, const auto& solids) {
            const Vec3Mm rel_mm = in_room(plan, g_mm);
            if (!plan.expanded_bounds_mm.contains(rel_mm)) return;
            const std::int64_t gate_way_us = plan.has_portcullis_gate ? gate_way_us_locked(plan.coord) : 0LL;
            constexpr double kClimbMm = 480.0;
            for (const auto& solid : solids) {
                const SolidColliderMm& col = solid_of(solid);
                if (static_cast<double>(beside_collider_mm(col, rel_mm)) >= (col.climbable ? kClimbMm : d_mm)) continue;
                std::optional<SolidColliderMm> lifted;
                if (col.is_gate && gate_way_us > 0LL) {
                    lifted = raised_gate(col, gate_way_us);
                    if (!lifted) continue;
                }
                const double dc_mm = eval_collider_mm_d(lifted ? *lifted : col, rel_mm);
                if (col.climbable) {
                    if (dc_mm < kClimbMm) near_climb = true;
                    continue; // Ladders guide climbing without blocking shaft interior
                }
                if (dc_mm < d_mm) {
                    d_mm = dc_mm;
                    best_mat = col.mat_id;
                }
            }
        };
        if (near != nullptr)
            for (const auto& room : near->rooms)
                ask_solids_of(*room.plan, room.solids);
        if (near == nullptr || d_mm > static_cast<double>(kSolidsNearMm))
            for (const auto& plan : nb)
                if (plan) ask_solids_of(*plan, plan->prop_colliders);

        // Collide against solid dynamic entities using exact integer mm deltas + binary64 math (§2.1, AP1-B6)
        const auto ask_inhabitants = [&](const WorldInteractiveEntity& e) {
            if (!e.active) return;
            if ((ignore_entity.hi != 0ull || ignore_entity.lo != 0ull) && e.id.hi == ignore_entity.hi &&
                e.id.lo == ignore_entity.lo) {
                return;
            }
            const std::int64_t dx_mm = g_mm.x - e.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - e.pos_mm.z;
            if (std::llabs(dx_mm) > kBodyReachMm || std::llabs(dz_mm) > kBodyReachMm) return;
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - e.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);

            if (e.kind == InteractiveKind::HoistLift) {
                const double dh_mm = eval_box_mm_d(dx, dy, dz, 0.0, -80.0, 0.0, 1080.0, 100.0, 1080.0);
                if (dh_mm < d_mm) {
                    d_mm = dh_mm;
                    best_mat = 3u;
                }
                return;
            }
            if (e.kind != InteractiveKind::Minecart && e.kind != InteractiveKind::SluiceWheel &&
                e.kind != InteractiveKind::NpcExplorer && e.kind != InteractiveKind::HostilePredator) {
                return;
            }
            if (dx * dx + dz * dz > 9'000'000.0) return;
            const double r_mm = static_cast<double>(e.radius_mm);
            const double hh_mm = static_cast<double>(e.half_h_mm);
            const double qh = std::sqrt(dx * dx + dz * dz) - r_mm;
            const double qv = std::fabs(dy - hh_mm) - hh_mm;
            const double oh = std::max(qh, 0.0), ov = std::max(qv, 0.0);
            const bool is_drawn_thing = generator() >= config::WorldGenerator::V370 &&
                                        (e.kind == InteractiveKind::Minecart || e.kind == InteractiveKind::SluiceWheel);
            const double de_mm = is_drawn_thing ? drawn_thing_mm_d(e.kind, Vec3Mm{dx_mm, g_mm.y - e.pos_mm.y, dz_mm})
                                                : std::sqrt(oh * oh + ov * ov) + std::min(std::max(qh, qv), 0.0);
            if (de_mm < d_mm) {
                d_mm = de_mm;
                best_mat = (e.kind == InteractiveKind::HostilePredator)
                               ? 9u
                               : ((e.kind == InteractiveKind::NpcExplorer) ? 2u : 3u);
            }
        };
        if (near != nullptr)
            for (const auto* body : near->inhabitants)
                ask_inhabitants(*body);
        else
            for (const auto& body : population().inhabitants)
                ask_inhabitants(body);

        // Collide against conserved Hoek-Brown collapse talus rubble mounds (§9.3.1, §2.1)
        const auto ask_heaps = [&](const world::RubbleHeap& tm) {
            const std::int64_t dx_mm = g_mm.x - tm.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - tm.pos_mm.z;
            if (std::llabs(dx_mm) > kBodyReachMm || std::llabs(dz_mm) > kBodyReachMm) return;
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - tm.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 9'000'000.0) return;
            const double dt_mm = std::sqrt(dx * dx + dy * dy * 2.2 + dz * dz) - static_cast<double>(tm.radius_mm);
            if (dt_mm < d_mm) {
                d_mm = dt_mm;
                best_mat = 0u;
            }
        };
        if (near != nullptr)
            for (const auto* body : near->heaps)
                ask_heaps(*body);
        else
            for (const auto& body : population().heaps)
                ask_heaps(body);

        // Collide against player-erected floor-to-ceiling Timber Shoring Posts (§9.3)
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
            if (dsp_mm < d_mm) {
                d_mm = dsp_mm;
                best_mat = 2u;
            }
        }

        // Collide against live 3D Rigid-Body Supply Crates & Spall Boulders (§9.3.2)
        const auto ask_things = [&](const LivePhysicsProp& pp) {
            if (!pp.active || pp.kind == PhysicsPropKind::HangingLantern) return;
            const std::int64_t dx_mm = g_mm.x - pp.body.pos_mm.x;
            const std::int64_t dz_mm = g_mm.z - pp.body.pos_mm.z;
            if (std::llabs(dx_mm) > 3000LL || std::llabs(dz_mm) > 3000LL) return;
            const double dx = static_cast<double>(dx_mm);
            const double dy = static_cast<double>(g_mm.y - pp.body.pos_mm.y);
            const double dz = static_cast<double>(dz_mm);
            if (dx * dx + dz * dz > 6'250'000.0) return;
            double dp_mm = 10'000.0;
            if (pp.body.shape == physics::RigidShapeKind::Sphere) {
                dp_mm = std::sqrt(dx * dx + dy * dy + dz * dz) - static_cast<double>(pp.body.half_extents_mm.x);
            } else {
                dp_mm = eval_box_mm_d(dx, dy, dz, 0.0, 0.0, 0.0, static_cast<double>(pp.body.half_extents_mm.x),
                                      static_cast<double>(pp.body.half_extents_mm.y),
                                      static_cast<double>(pp.body.half_extents_mm.z));
            }
            if (dp_mm < d_mm) {
                d_mm = dp_mm;
                best_mat = (pp.kind == PhysicsPropKind::SupplyCrate) ? 2u : 0u;
            }
        };
        if (near != nullptr)
            for (const auto* body : near->things)
                ask_things(*body);
        else
            for (const auto& body : population().things)
                ask_things(body);
    }

    if (hit_mat_out) *hit_mat_out = best_mat;
    if (near_climbable_out) *near_climbable_out = near_climb;
    return static_cast<std::int64_t>(std::llround(d_mm));
}

std::vector<AabbMm> InfiniteWorldStreamer::dripstones_around(ChunkCoord3D room) {
    std::vector<AabbMm> bounds;
    if (generator() < config::WorldGenerator::V370) return bounds;
    constexpr std::int64_t kFarMm = 4'096; // More than the largest block of a route search needs on each side
    const Vec3Mm corner{room.x * kChunkExtentMm, room.y * kChunkExtentMm, room.z * kChunkExtentMm};
    const AabbMm around =
        AabbMm{corner, {corner.x + kChunkExtentMm, corner.y + kChunkExtentMm, corner.z + kChunkExtentMm}}.expand(
            kFarMm);
    for (const auto& plan : gather_neighbors_3x3x3_for_domain(room.x, room.y, room.z, &around, false)) {
        if (!plan) continue;
        for (const SdfCapsule3f& sp : plan->solid_speleothems) {
            const AabbMm b = ChunkEvalAccelerator::local_aabb_to_global_mm(plan->coord, sp.bounds);
            if (b.intersects(around)) bounds.push_back(b);
        }
    }
    return bounds;
}

std::int64_t InfiniteWorldStreamer::route_distance_mm(const std::vector<AabbMm>& dripstones, Vec3Mm g_mm,
                                                      std::int64_t collision_mm) {
    constexpr std::int64_t kBoundsMm = 200; // A dripstone's bounds are this much wider than itself.
    if (collision_mm <= kBoundsMm) return collision_mm;
    double d_mm = static_cast<double>(collision_mm);
    for (const AabbMm& b : dripstones) {
        const auto away = [](std::int64_t at, std::int64_t lo, std::int64_t hi) {
            return static_cast<double>(std::max({lo - at, at - hi, std::int64_t{0}}));
        };
        const double dx = away(g_mm.x, b.min.x, b.max.x), dy = away(g_mm.y, b.min.y, b.max.y),
                     dz = away(g_mm.z, b.min.z, b.max.z);
        if (std::max({dx, dy, dz}) + static_cast<double>(kBoundsMm) >= d_mm) continue;
        const double out_mm = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (out_mm > 0.0) d_mm = std::min(d_mm, out_mm + static_cast<double>(kBoundsMm));
    }
    return static_cast<std::int64_t>(d_mm);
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
    return {gx / l, gy / l, gz / l};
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
