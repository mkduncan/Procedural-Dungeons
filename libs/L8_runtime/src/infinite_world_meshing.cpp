#include "infinite_world_geom_helpers.hpp"
#include "infinite_world_places.hpp"

#include "islwe/persistence/zstd_codec.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace islwe::runtime {

using namespace detail;

namespace {

[[nodiscard]] inline std::uint64_t steady_monotonic_us() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

[[nodiscard]] inline std::uint32_t canonical_f32_bits_mesh(float v) noexcept {
    return std::bit_cast<std::uint32_t>(v == 0.0f ? 0.0f : v);
}

inline void remap_uv_to_atlas_tile_12(std::vector<render::GpuPresentationVertex>& verts,
                                      std::size_t first_vert) noexcept {
    for (std::size_t i = first_vert; i < verts.size(); ++i) {
        const float u = verts[i].u;
        const float v = verts[i].v;
        verts[i].u = u - std::floor(u * 4.0f) * 0.25f;
        verts[i].v = 0.75f + (v - std::floor(v * 4.0f) * 0.25f);
    }
}

[[nodiscard]] world::streaming::StreamItemKey mesh_stream_key(ChunkCoord3D c, std::uint8_t lod) noexcept {
    const auto kind = (lod == 0u) ? world::streaming::StreamableKind::ChunkMeshLod0
                                  : ((lod == 1u) ? world::streaming::StreamableKind::ChunkMeshLod1
                                                 : world::streaming::StreamableKind::ChunkMeshLod2);
    return world::streaming::StreamItemKey{kind, StableId{}, c, lod};
}

[[nodiscard]] std::size_t mesh_entry_bytes(const ChunkMeshEntry& m) noexcept {
    std::size_t b = m.vertices.size() * sizeof(render::GpuPresentationVertex) +
                    m.indices.size() * sizeof(std::uint32_t) +
                    m.water_vertices.size() * sizeof(render::GpuPresentationVertex) +
                    m.water_indices.size() * sizeof(std::uint32_t);
    for (const auto& cap : m.frontier_caps) {
        b += cap.vertices.size() * sizeof(render::GpuPresentationVertex) + cap.indices.size() * sizeof(std::uint32_t);
    }
    return b;
}

[[nodiscard]] std::uint64_t chunk_self_epoch(const std::map<ChunkCoord3D, std::uint64_t>& epochs,
                                             ChunkCoord3D c) noexcept {
    if (auto it = epochs.find(c); it != epochs.end()) return it->second;
    return 0ull;
}

// What a place on the surface is made of. Where the rock was changed by more than its skin it shows what is inside:
// the rock itself, not the masonry or the flowstone that lies on it. In mines that is the rock with its ore, and in ice
// caves the ice. `edits` may be null.
[[nodiscard]] geometry::SurfaceMaterialSample
surface_material(const detail::ChunkEvalAccelerator& accel, const ChunkPlan& self, ChunkCoord3D self_c,
                 const std::array<std::shared_ptr<const geometry::SparseChunkVolume>, 27>* edits, Vec3Mm g_mm) {
    constexpr double kSkinMm = 200.0;
    constexpr std::uint16_t kOre = 8u, kIce = 12u;
    geometry::SurfaceMaterialSample ms{accel.uniform_mat ? accel.single_mat_id : accel.eval_mat_id_only(g_mm),
                                       self.rock_r, self.rock_g, self.rock_b, self.rock_wet};
    if (edits == nullptr || ms.mat_id == kOre || ms.mat_id == kIce) return ms;
    const std::int64_t dx = floor_div(g_mm.x, kChunkExtentMm) - self_c.x + 1;
    const std::int64_t dy = floor_div(g_mm.y, kChunkExtentMm) - self_c.y + 1;
    const std::int64_t dz = floor_div(g_mm.z, kChunkExtentMm) - self_c.z + 1;
    if (dx < 0 || dx > 2 || dy < 0 || dy > 2 || dz < 0 || dz > 2) return ms;
    const auto& changed = (*edits)[static_cast<std::size_t>(dz * 9 + dy * 3 + dx)];
    const Vec3Mm local{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                       floor_mod(g_mm.z, kChunkExtentMm)};
    std::int64_t now_mm = 0;
    if (!changed || !changed->try_sample_override_mm(local, now_mm)) return ms;
    if (std::abs(accel.eval_mm_d(g_mm)) <= kSkinMm) return ms;
    const auto& rock = detail::rock_palette(self.geo.rock_id);
    return {0u, rock[0], rock[1], rock[2], rock[3]};
}

} // namespace

void InfiniteWorldStreamer::maybe_delay_async_worker(ChunkCoord3D c) const noexcept {
    const std::uint32_t d = async_worker_delay_us_.load(std::memory_order_relaxed);
    if (d == 0u) return;
    const std::uint64_t h = (static_cast<std::uint64_t>(c.x) * 0x9E3779B97F4A7C15ULL) ^
                            (static_cast<std::uint64_t>(c.y) * 0xBF58476D1CE4E5B9ULL) ^
                            (static_cast<std::uint64_t>(c.z) * 0x94D049BB133111EBULL);
    const std::uint32_t spread_us = (d * (1u + static_cast<std::uint32_t>((h >> 17) & 3u))) / 2u;
    std::this_thread::sleep_for(std::chrono::microseconds(spread_us));
}

bool InfiniteWorldStreamer::has_cached_plan(ChunkCoord3D c, bool require_speleothems) const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    const auto it = plans_.find(c);
    if (it == plans_.end() || !it->second.plan) return false;
    return !require_speleothems || it->second.plan->speleothems_ready;
}

void InfiniteWorldStreamer::warm_terrain_accel_async(ChunkCoord3D cc) {
    MacroCoord macro_snap{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (in_flight_terrain_accels_.count(cc)) return;
        macro_snap = macro_shift_;
    }
    {
        std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
        if (const auto it = terrain_accel_cache_.find(cc);
            it != terrain_accel_cache_.end() && it->second.macro_shift == macro_snap) {
            return;
        }
    }
    std::shared_ptr<CancellationToken> tok;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (in_flight_terrain_accels_.count(cc)) return;
        in_flight_terrain_accels_.insert(cc);
        macro_snap = macro_shift_;
        tok = cancel_token_;
    }
    jobs_.enqueue([this, cc, macro_snap, tok]() {
        ScopedAsyncJobFlag async_guard;
        maybe_delay_async_worker(cc);
        if (!(tok && tok->stop_requested())) {
            (void)get_or_build_terrain_accel(cc, macro_snap);
        }
        std::lock_guard<std::mutex> lk(cache_mtx_);
        in_flight_terrain_accels_.erase(cc);
    });
}

void InfiniteWorldStreamer::warm_plan_async(ChunkCoord3D c) {
    std::shared_ptr<CancellationToken> tok;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = plans_.find(c); it != plans_.end() && it->second.plan && it->second.plan->speleothems_ready) {
            return;
        }
        if (in_flight_plans_.count(c)) {
            return;
        }
        in_flight_plans_.insert(c);
        tok = cancel_token_;
    }
    jobs_.enqueue([this, c, tok]() {
        ScopedAsyncJobFlag async_guard;
        maybe_delay_async_worker(c);
        if (tok && tok->stop_requested()) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            in_flight_plans_.erase(c);
            return;
        }
        (void)ensure_plan(c.x, c.y, c.z);
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (tok && tok->stop_requested()) {
            in_flight_plans_.erase(c);
            return;
        }
        ready_plan_queue_.push_back(c);
    });
}

ChunkMeshEntry InfiniteWorldStreamer::build_chunk_mesh(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                                       std::uint8_t lod) {
    if (in_async_frame_loop_.load(std::memory_order_relaxed) && !detail::g_in_async_job_dispatch &&
        std::this_thread::get_id() == owner_thread_id_) {
        main_thread_mesh_stalls_.fetch_add(1u, std::memory_order_relaxed);
    }

    const ChunkCoord3D self_c{cx, cy, cz};
    const Vec3Mm origin_mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm};

    const std::int64_t delta_mm = (lod == 0u) ? static_cast<std::int64_t>(kContourCellMm)
                                              : ((lod == 1u) ? (static_cast<std::int64_t>(kContourCellMm) * 2LL)
                                                             : (static_cast<std::int64_t>(kContourCellMm) * 4LL));
    const std::int64_t halo_mm = delta_mm * 3LL;
    const AabbMm domain_mm{Vec3Mm{origin_mm.x - halo_mm, origin_mm.y - halo_mm, origin_mm.z - halo_mm},
                           Vec3Mm{origin_mm.x + kChunkExtentMm + halo_mm, origin_mm.y + kChunkExtentMm + halo_mm,
                                  origin_mm.z + kChunkExtentMm + halo_mm}};

    init_subject_templates();
    const std::uint64_t t_start_us = (lod == 0) ? steady_monotonic_us() : 0u;
    const auto nb = gather_neighbors_3x3x3_for_domain(cx, cy, cz, &domain_mm, true);
    const auto& self_plan = nb[13];

    ChunkEvalAccelerator accel;
    accel.build(world_key_, macro_shift_, nb, domain_mm);

    EditsAround edits;
    std::uint64_t edit_epoch = 0ull;
    float water_delta = 0.0f;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        edits = edits_around_locked(self_c);
        edit_epoch = chunk_self_epoch(chunk_edit_epoch_, self_c);
        if (!sluice_water_deltas_.empty()) {
            if (auto wit = sluice_water_deltas_.find(self_c); wit != sluice_water_deltas_.end()) {
                water_delta = wit->second;
            }
        }
    }

    const bool any_edits = unpack_around(edits);

    struct MeshingFieldCtx {
        const detail::ChunkEvalAccelerator* accel{nullptr};
        const std::array<std::shared_ptr<const geometry::SparseChunkVolume>, 27>* nb_edits{nullptr};
        const ChunkPlan* self_plan{nullptr};
        const geometry::SparseChunkVolume* self_cert{nullptr};
        Vec3Mm origin_mm{};
        std::int64_t cx{0};
        std::int64_t cy{0};
        std::int64_t cz{0};
        bool any_edits{false};
        detail::ChunkEvalAccelerator::CellMasks scope_masks_{};
        bool has_scope_{false};
        mutable detail::ReliefAxisMemo upgrade_memo_;

        static void set_box_scope(void* ctx, const AabbMm* box_mm) {
            auto* c = static_cast<MeshingFieldCtx*>(ctx);
            if (box_mm == nullptr) {
                c->has_scope_ = false;
            } else {
                c->has_scope_ = c->accel->build_box_masks(*box_mm, c->scope_masks_);
            }
        }

        static bool cert_box(void* ctx, const AabbMm* box_mm, float* out_val) {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            if (box_mm == nullptr || out_val == nullptr) return false;
            if (c->any_edits && c->nb_edits != nullptr) {
                const std::int64_t cx0 = floor_div(box_mm->min.x, kChunkExtentMm);
                const std::int64_t cy0 = floor_div(box_mm->min.y, kChunkExtentMm);
                const std::int64_t cz0 = floor_div(box_mm->min.z, kChunkExtentMm);
                const std::int64_t cx1 = floor_div(box_mm->max.x, kChunkExtentMm);
                const std::int64_t cy1 = floor_div(box_mm->max.y, kChunkExtentMm);
                const std::int64_t cz1 = floor_div(box_mm->max.z, kChunkExtentMm);
                for (std::int64_t ncz = cz0; ncz <= cz1; ++ncz) {
                    const std::int64_t dz = ncz - c->cz;
                    if (dz < -1 || dz > 1) continue;
                    for (std::int64_t ncy = cy0; ncy <= cy1; ++ncy) {
                        const std::int64_t dy = ncy - c->cy;
                        if (dy < -1 || dy > 1) continue;
                        for (std::int64_t ncx = cx0; ncx <= cx1; ++ncx) {
                            const std::int64_t dx = ncx - c->cx;
                            if (dx < -1 || dx > 1) continue;
                            const auto& ev =
                                (*c->nb_edits)[static_cast<std::size_t>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1))];
                            if (!ev) continue;
                            const Vec3Mm orig{ncx * kChunkExtentMm, ncy * kChunkExtentMm, ncz * kChunkExtentMm};
                            const int bx0 =
                                std::clamp(static_cast<int>(floor_div(box_mm->min.x - orig.x, 2048LL)), 0, 15);
                            const int by0 =
                                std::clamp(static_cast<int>(floor_div(box_mm->min.y - orig.y, 2048LL)), 0, 15);
                            const int bz0 =
                                std::clamp(static_cast<int>(floor_div(box_mm->min.z - orig.z, 2048LL)), 0, 15);
                            const int bx1 =
                                std::clamp(static_cast<int>(floor_div(box_mm->max.x - orig.x, 2048LL)), 0, 15);
                            const int by1 =
                                std::clamp(static_cast<int>(floor_div(box_mm->max.y - orig.y, 2048LL)), 0, 15);
                            const int bz1 =
                                std::clamp(static_cast<int>(floor_div(box_mm->max.z - orig.z, 2048LL)), 0, 15);
                            for (int bz = bz0; bz <= bz1; ++bz) {
                                for (int by = by0; by <= by1; ++by) {
                                    for (int bx = bx0; bx <= bx1; ++bx) {
                                        if (ev->brick_tag(bx, by, bz) != geometry::BrickTag::ProceduralImplicit) {
                                            return false;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (!c->any_edits && c->self_cert != nullptr && box_mm->min.x >= c->origin_mm.x &&
                box_mm->min.y >= c->origin_mm.y && box_mm->min.z >= c->origin_mm.z &&
                box_mm->max.x <= c->origin_mm.x + kChunkExtentMm && box_mm->max.y <= c->origin_mm.y + kChunkExtentMm &&
                box_mm->max.z <= c->origin_mm.z + kChunkExtentMm) {
                const int bx0 = std::clamp(static_cast<int>((box_mm->min.x - c->origin_mm.x) / kBrickExtentMm), 0,
                                           kBricksPerChunkAxis - 1);
                const int by0 = std::clamp(static_cast<int>((box_mm->min.y - c->origin_mm.y) / kBrickExtentMm), 0,
                                           kBricksPerChunkAxis - 1);
                const int bz0 = std::clamp(static_cast<int>((box_mm->min.z - c->origin_mm.z) / kBrickExtentMm), 0,
                                           kBricksPerChunkAxis - 1);
                const int bx1 =
                    (box_mm->max.x <= c->origin_mm.x)
                        ? bx0
                        : std::clamp(static_cast<int>((box_mm->max.x - c->origin_mm.x - 1LL) / kBrickExtentMm), bx0,
                                     kBricksPerChunkAxis - 1);
                const int by1 =
                    (box_mm->max.y <= c->origin_mm.y)
                        ? by0
                        : std::clamp(static_cast<int>((box_mm->max.y - c->origin_mm.y - 1LL) / kBrickExtentMm), by0,
                                     kBricksPerChunkAxis - 1);
                const int bz1 =
                    (box_mm->max.z <= c->origin_mm.z)
                        ? bz0
                        : std::clamp(static_cast<int>((box_mm->max.z - c->origin_mm.z - 1LL) / kBrickExtentMm), bz0,
                                     kBricksPerChunkAxis - 1);
                bool all_solid = true;
                bool all_void = true;
                bool has_solid = false;
                bool has_void = false;
                for (int bz = bz0; bz <= bz1; ++bz) {
                    for (int by = by0; by <= by1; ++by) {
                        for (int bx = bx0; bx <= bx1; ++bx) {
                            const auto tag = c->self_cert->brick_tag(bx, by, bz);
                            if (tag == geometry::BrickTag::ConstantSolid) {
                                has_solid = true;
                                all_void = false;
                            } else if (tag == geometry::BrickTag::ConstantVoid) {
                                has_void = true;
                                all_solid = false;
                            } else {
                                all_solid = false;
                                all_void = false;
                            }
                            if (has_solid && has_void) return false;
                        }
                    }
                }
                if (all_solid) {
                    *out_val = -16.384f;
                    return true;
                }
                if (all_void) {
                    *out_val = 16.384f;
                    return true;
                }
            }
            const auto [lo_mm, hi_mm] = c->accel->brick_interval_mm(*box_mm);
            if (hi_mm < 0LL) {
                *out_val = -16.384f;
                return true;
            }
            if (lo_mm > 0LL) {
                *out_val = 16.384f;
                return true;
            }
            return false;
        }

        static bool edit_lookup(void* ctx, Vec3Mm g_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            const std::int64_t ncx = floor_div(g_mm.x, kChunkExtentMm);
            const std::int64_t ncy = floor_div(g_mm.y, kChunkExtentMm);
            const std::int64_t ncz = floor_div(g_mm.z, kChunkExtentMm);
            const std::int64_t dx = ncx - c->cx;
            const std::int64_t dy = ncy - c->cy;
            const std::int64_t dz = ncz - c->cz;
            if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1 && dz >= -1 && dz <= 1) {
                const auto& ev = (*c->nb_edits)[static_cast<std::size_t>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1))];
                if (ev) {
                    const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                                     floor_mod(g_mm.z, kChunkExtentMm)};
                    const std::int64_t sampled = ev->sample_mm(loc, base_mm);
                    if (sampled != base_mm) {
                        *out_mm = sampled;
                        return true;
                    }
                }
            }
            return false;
        }

        static float eval_no_edits(void* ctx, Vec3Mm g_mm) {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            return c->has_scope_ ? c->accel->eval_mm_scoped(g_mm, c->scope_masks_)
                                 : c->accel->eval_mm_cell_fast_no_edits(g_mm, c->upgrade_memo_);
        }

        static void eval_block_no_edits(void* ctx, Vec3Mm origin_mm, std::int64_t delta_mm, int i0, int i1, int j0,
                                        int j1, int k0, int k1, int C, float* corners, std::uint8_t* sampled,
                                        std::uint32_t* eval_count_out) {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            const AabbMm box_mm{Vec3Mm{origin_mm.x + static_cast<std::int64_t>(i0 - 2) * delta_mm,
                                       origin_mm.y + static_cast<std::int64_t>(j0 - 2) * delta_mm,
                                       origin_mm.z + static_cast<std::int64_t>(k0 - 2) * delta_mm},
                                Vec3Mm{origin_mm.x + static_cast<std::int64_t>(i1 - 2) * delta_mm,
                                       origin_mm.y + static_cast<std::int64_t>(j1 - 2) * delta_mm,
                                       origin_mm.z + static_cast<std::int64_t>(k1 - 2) * delta_mm}};
            detail::ChunkEvalAccelerator::CellMasks local_masks{};
            const bool have_scope = c->accel->build_box_masks(box_mm, local_masks);
            detail::ReliefAxisMemo& memo = c->upgrade_memo_;
            const auto stride_y = static_cast<std::size_t>(C);
            const auto stride_z = stride_y * stride_y;
            std::uint32_t evals = 0u;
            if (have_scope) {
                for (int k = k0; k <= k1; ++k) {
                    const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
                    const std::size_t z_off = static_cast<std::size_t>(k) * stride_z;
                    for (int j = j0; j <= j1; ++j) {
                        const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                        const std::size_t yz_off = z_off + static_cast<std::size_t>(j) * stride_y;
                        for (int i = i0; i <= i1; ++i) {
                            const std::size_t ci = yz_off + static_cast<std::size_t>(i);
                            const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                            corners[ci] = c->accel->eval_mm_fast_no_edits(Vec3Mm{gx, gy, gz}, local_masks, memo);
                            sampled[ci] = 2u;
                            ++evals;
                        }
                    }
                }
            } else {
                for (int k = k0; k <= k1; ++k) {
                    const std::int64_t gz = origin_mm.z + static_cast<std::int64_t>(k - 2) * delta_mm;
                    const std::size_t z_off = static_cast<std::size_t>(k) * stride_z;
                    for (int j = j0; j <= j1; ++j) {
                        const std::int64_t gy = origin_mm.y + static_cast<std::int64_t>(j - 2) * delta_mm;
                        const std::size_t yz_off = z_off + static_cast<std::size_t>(j) * stride_y;
                        for (int i = i0; i <= i1; ++i) {
                            const std::size_t ci = yz_off + static_cast<std::size_t>(i);
                            const std::int64_t gx = origin_mm.x + static_cast<std::int64_t>(i - 2) * delta_mm;
                            corners[ci] = c->accel->eval_mm(Vec3Mm{gx, gy, gz});
                            sampled[ci] = 2u;
                            ++evals;
                        }
                    }
                }
            }
            if (eval_count_out != nullptr) *eval_count_out += evals;
        }

        static geometry::HermiteEdgeCrossing bisect_edge_no_edits(void* ctx, const geometry::CanonicalEdgeKey& key,
                                                                  std::int64_t delta_mm, float d0, float d1) {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            const std::int64_t safe_delta = std::max<std::int64_t>(2LL, delta_mm);
            const std::int64_t h_mm = std::max<std::int64_t>(16LL, safe_delta / 32LL);
            const Vec3Mm p0 = key.lower_endpoint_mm;
            const Vec3Mm p1 = geometry::detail::shift_axis_mm(p0, key.axis, safe_delta);
            const AabbMm edge_box{Vec3Mm{p0.x - h_mm, p0.y - h_mm, p0.z - h_mm},
                                  Vec3Mm{p1.x + h_mm, p1.y + h_mm, p1.z + h_mm}};
            detail::ChunkEvalAccelerator::CellMasks local_masks{};
            const bool have_scope = c->accel->build_box_masks(edge_box, local_masks);
            detail::ReliefAxisMemo& memo = c->upgrade_memo_;
            if (!have_scope) {
                return geometry::bisect_canonical_edge_12_inline<true>(
                    key, delta_mm, d0, d1, [&](Vec3Mm p_mid) noexcept -> float { return c->accel->eval_mm(p_mid); });
            }

            geometry::HermiteEdgeCrossing out{};
            out.key = key;

            geometry::EdgeParamQ24 lo_q24 = 0u;
            geometry::EdgeParamQ24 hi_q24 = (1u << 24);
            std::int64_t lo_mm = 0LL;
            std::int64_t hi_mm = safe_delta;
            geometry::EdgeParamQ24 lo_eval_q24 = 0u;
            geometry::EdgeParamQ24 hi_eval_q24 = (1u << 24);
            double d_lo = static_cast<double>(d0);
            double d_hi = static_cast<double>(d1);
            bool lo_exact = true;
            bool hi_exact = true;
            const bool pos0 = (d0 > 0.0f);
            const double max_rel_any = c->accel->max_relief_bound_for_masks(local_masks);

            for (int step = 0; step < 12; ++step) {
                const geometry::EdgeParamQ24 mid_q24 = (lo_q24 + hi_q24) >> 1u;
                const std::int64_t off_mm = static_cast<std::int64_t>(
                    (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(mid_q24)) >> 24);
                if (off_mm > lo_mm && off_mm < hi_mm) {
                    const Vec3Mm p_mid = geometry::detail::shift_axis_mm(key.lower_endpoint_mm, key.axis, off_mm);
                    bool is_exact = false;
                    const double d_mid = static_cast<double>(
                        c->accel->eval_mm_sign_no_edits(p_mid, local_masks, memo, max_rel_any, is_exact));
                    if ((d_mid > 0.0) == pos0) {
                        lo_q24 = mid_q24;
                        lo_mm = off_mm;
                        lo_eval_q24 = mid_q24;
                        d_lo = d_mid;
                        lo_exact = is_exact;
                    } else {
                        hi_q24 = mid_q24;
                        hi_mm = off_mm;
                        hi_eval_q24 = mid_q24;
                        d_hi = d_mid;
                        hi_exact = is_exact;
                    }
                    continue;
                }
                if (!lo_exact) {
                    d_lo = static_cast<double>(c->accel->eval_mm_fast_no_edits(
                        geometry::detail::shift_axis_mm(key.lower_endpoint_mm, key.axis, lo_mm), local_masks, memo));
                    lo_exact = true;
                }
                if (!hi_exact) {
                    d_hi = static_cast<double>(c->accel->eval_mm_fast_no_edits(
                        geometry::detail::shift_axis_mm(key.lower_endpoint_mm, key.axis, hi_mm), local_masks, memo));
                    hi_exact = true;
                }
                const geometry::EdgeParamQ24 span = std::max<geometry::EdgeParamQ24>(1u, hi_eval_q24 - lo_eval_q24);
                const double frac = static_cast<double>(mid_q24 - lo_eval_q24) / static_cast<double>(span);
                const double d_mid = d_lo + (d_hi - d_lo) * frac;
                if ((d_mid > 0.0) == pos0) {
                    lo_q24 = mid_q24;
                } else {
                    hi_q24 = mid_q24;
                }
            }

            out.param_q24 = (lo_q24 + hi_q24) >> 1u;
            const std::int64_t final_off_mm = static_cast<std::int64_t>(
                (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(out.param_q24) + (1ull << 23)) >>
                24);
            out.pos_mm = geometry::detail::shift_axis_mm(key.lower_endpoint_mm, key.axis,
                                                         std::clamp<std::int64_t>(final_off_mm, 0LL, safe_delta));

            detail::ChunkEvalAccelerator::CellMasks grad_masks = local_masks;
            const int active_prims = std::popcount(local_masks.chambers) + std::popcount(local_masks.horiz) +
                                     std::popcount(local_masks.sloped_ramps) + std::popcount(local_masks.all_ramps) +
                                     std::popcount(local_masks.shafts) + std::popcount(local_masks.csgs) +
                                     std::popcount(local_masks.speleothems);
            if (active_prims > 1) {
                const AabbMm grad_box{Vec3Mm{out.pos_mm.x - h_mm, out.pos_mm.y - h_mm, out.pos_mm.z - h_mm},
                                      Vec3Mm{out.pos_mm.x + h_mm, out.pos_mm.y + h_mm, out.pos_mm.z + h_mm}};
                c->accel->filter_masks_for_box(grad_box, local_masks, grad_masks);
                c->accel->prune_box_masks(grad_box, grad_masks);
            }

            const double gx = static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x + h_mm, out.pos_mm.y, out.pos_mm.z}, grad_masks, memo)) -
                              static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x - h_mm, out.pos_mm.y, out.pos_mm.z}, grad_masks, memo));
            const double gy = static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x, out.pos_mm.y + h_mm, out.pos_mm.z}, grad_masks, memo)) -
                              static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x, out.pos_mm.y - h_mm, out.pos_mm.z}, grad_masks, memo));
            const double gz = static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z + h_mm}, grad_masks, memo)) -
                              static_cast<double>(c->accel->eval_mm_fast_no_edits(
                                  Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z - h_mm}, grad_masks, memo));
            const double len = math::fast_sqrt_d(gx * gx + gy * gy + gz * gz);
            if (len > 1e-12) {
                out.nx = gx / len;
                out.ny = gy / len;
                out.nz = gz / len;
                return out;
            }

            const double sgn = pos0 ? -1.0 : 1.0;
            out.nx = (key.axis == 0u) ? sgn : 0.0;
            out.ny = (key.axis == 1u) ? sgn : 0.0;
            out.nz = (key.axis == 2u) ? sgn : 0.0;
            return out;
        }

        static float eval_with_edits(void* ctx, Vec3Mm g_mm) {
            auto* c = static_cast<MeshingFieldCtx*>(ctx);
            const detail::SdfEditEvalHook hook{&MeshingFieldCtx::edit_lookup, c};
            if (c->has_scope_) {
                return c->accel->eval_mm_scoped(g_mm, c->scope_masks_, hook);
            }
            return static_cast<float>(c->accel->eval_mm_d(g_mm, nullptr, hook) * 0.001);
        }

        static geometry::SurfaceMaterialSample eval_mat(void* ctx, Vec3Mm g_mm, float /*nx*/, float /*ny*/,
                                                        float /*nz*/) {
            const auto* c = static_cast<const MeshingFieldCtx*>(ctx);
            return surface_material(*c->accel, *c->self_plan, {c->cx, c->cy, c->cz},
                                    c->any_edits ? c->nb_edits : nullptr, g_mm);
        }
    };

    MeshingFieldCtx fctx;
    fctx.accel = &accel;
    fctx.nb_edits = &edits.whole;
    fctx.self_plan = self_plan.get();
    fctx.origin_mm = origin_mm;
    fctx.cx = cx;
    fctx.cy = cy;
    fctx.cz = cz;
    fctx.any_edits = any_edits;
    const geometry::SurfaceFieldRawFn raw_field_fn =
        any_edits ? &MeshingFieldCtx::eval_with_edits : &MeshingFieldCtx::eval_no_edits;
    auto field_fn = [&](Vec3Mm g_mm) -> float { return raw_field_fn(&fctx, g_mm); };

    std::shared_ptr<const geometry::SparseChunkVolume> held_cert;
    if (lod == 0u) {
        auto cert = std::make_shared<geometry::SparseChunkVolume>();
        cert->certify_bricks_interval_hierarchical([&](const AabbMm& local_box) {
            const AabbMm g_box{
                Vec3Mm{origin_mm.x + local_box.min.x, origin_mm.y + local_box.min.y, origin_mm.z + local_box.min.z},
                Vec3Mm{origin_mm.x + local_box.max.x, origin_mm.y + local_box.max.y, origin_mm.z + local_box.max.z}};
            return accel.brick_interval_mm(g_box);
        });
        held_cert = cert;
        fctx.self_cert = cert.get();
        std::shared_ptr<const geometry::SparseChunkVolume> prev_cert;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        auto& slot = certified_volumes_[self_c];
        prev_cert = std::move(slot);
        slot = std::move(cert);
    }

    const auto sn = geometry::extract_chunk_surface(
        self_c, origin_mm, lod, raw_field_fn, &fctx, &MeshingFieldCtx::eval_mat, &fctx, &MeshingFieldCtx::set_box_scope,
        &MeshingFieldCtx::cert_box, nullptr, any_edits ? nullptr : &MeshingFieldCtx::eval_block_no_edits,
        any_edits ? nullptr : &MeshingFieldCtx::bisect_edge_no_edits);

    ChunkMeshEntry out{};
    out.coord = self_c;
    out.lod = lod;
    out.edit_epoch = edit_epoch;
    out.last_used_frame = frame_counter_.load(std::memory_order_relaxed);
    out.vertices.reserve(sn.vertices.size() + (lod == 0 ? 1800u : 256u));
    out.indices = sn.indices;

    const float lod_u_bias = static_cast<float>(std::min<std::uint8_t>(lod, 2u)) * 20.0f;
    for (const auto& v : sn.vertices) {
        out.vertices.push_back(render::GpuPresentationVertex{v.x, v.y, v.z, v.nx, v.ny, v.nz,
                                                             100.0f + static_cast<float>(v.mat_id) + lod_u_bias, v.ao,
                                                             v.r, v.g, v.b, v.a});
    }

    // Caps for the six openings, drawn while the neighbour behind them is not there yet
    if (self_plan->portal_w)
        build_portal_bulkhead(out.frontier_caps[0], 0.45f, self_plan->portal_w_v, self_plan->portal_w_u, 0.55f,
                              self_plan->portal_w_r + 1.4f, self_plan->portal_w_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_e)
        build_portal_bulkhead(out.frontier_caps[1], kChunkM - 0.45f, self_plan->portal_e_v, self_plan->portal_e_u,
                              0.55f, self_plan->portal_e_r + 1.4f, self_plan->portal_e_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_down)
        build_portal_bulkhead(out.frontier_caps[2], self_plan->down_shaft_lx, 0.45f, self_plan->down_shaft_lz,
                              self_plan->down_shaft_r + 1.4f, 0.55f, self_plan->down_shaft_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_up)
        build_portal_bulkhead(out.frontier_caps[3], self_plan->up_shaft_lx, kChunkM - 0.45f, self_plan->up_shaft_lz,
                              self_plan->up_shaft_r + 1.4f, 0.55f, self_plan->up_shaft_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_n)
        build_portal_bulkhead(out.frontier_caps[4], self_plan->portal_n_u, self_plan->portal_n_v, 0.45f,
                              self_plan->portal_n_r + 1.4f, self_plan->portal_n_r + 1.4f, 0.55f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_s)
        build_portal_bulkhead(out.frontier_caps[5], self_plan->portal_s_u, self_plan->portal_s_v, kChunkM - 0.45f,
                              self_plan->portal_s_r + 1.4f, self_plan->portal_s_r + 1.4f, 0.55f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);

    const float loc_fl = self_plan->floor_ly;
    const float cx_l = self_plan->hub_lx;
    const float cz_l = self_plan->hub_lz;

    // Grounded 2-Manifold Props across BOTH LOD0 (full detail) & LOD1 (distant silhouettes -> ZERO pop-in)
    if (lod <= 1) {
        auto eval_local_field = [&](float lx, float ly, float lz) -> float {
            return field_fn(chunk_local_f_to_mm(self_c, lx, ly, lz));
        };

        auto find_surface_y = [&](float lx, float lz, float start_ly, float dir, float max_d, float& hit_ly) -> bool {
            float prev = eval_local_field(lx, start_ly, lz);
            if (prev <= 0.0f) return false;
            const int max_steps = static_cast<int>(max_d / 0.25f) + 1;
            for (int step = 1; step <= max_steps; ++step) {
                const float s = static_cast<float>(step) * 0.25f;
                if (s > max_d) break;
                const float y_try = start_ly + dir * s;
                const float d = eval_local_field(lx, y_try, lz);
                if (d <= 0.0f) {
                    const float t = (prev - d > 1e-4f) ? (prev / (prev - d)) : 0.5f;
                    hit_ly = (y_try - dir * 0.25f) + dir * (0.25f * std::clamp(t, 0.0f, 1.0f));
                    return true;
                }
                prev = d;
            }
            return false;
        };

        auto near_drop_shaft = [&](float lx, float lz, float margin) -> bool {
            if (self_plan->portal_down) {
                const float dx = lx - self_plan->down_shaft_lx;
                const float dz = lz - self_plan->down_shaft_lz;
                if (dx * dx + dz * dz < (self_plan->down_shaft_r + margin) * (self_plan->down_shaft_r + margin))
                    return true;
            }
            if (self_plan->portal_up) {
                const float dx = lx - self_plan->up_shaft_lx;
                const float dz = lz - self_plan->up_shaft_lz;
                if (dx * dx + dz * dz < (self_plan->up_shaft_r + margin) * (self_plan->up_shaft_r + margin))
                    return true;
            }
            return false;
        };

        std::size_t without_light_from = 0; // Up to here it is known which parts of the mesh may shine.
        const auto these_shine = [&](std::size_t first) {
            without_shine(out.vertices, without_light_from, first);
            without_light_from = out.vertices.size();
        };

        // Climbable shaft ladders anchored cleanly inside rock shaft walls
        if (self_plan->portal_down) {
            append_shaft_ladder(out.vertices, out.indices, self_plan->down_shaft_lx + self_plan->down_shaft_r - 0.14f,
                                0.0f, loc_fl + 0.65f, self_plan->down_shaft_lz, lod);
        }
        if (self_plan->portal_up) {
            const float ux_l = self_plan->up_shaft_lx + self_plan->up_shaft_r - 0.14f;
            const float uz_l = self_plan->up_shaft_lz;
            float cy_ceil = loc_fl + 7.2f;
            (void)find_surface_y(self_plan->up_shaft_lx - self_plan->up_shaft_r - 0.6f, uz_l, loc_fl + 2.5f, +1.0f,
                                 12.0f, cy_ceil);
            append_shaft_ladder(out.vertices, out.indices, ux_l, cy_ceil - 0.35f, kChunkM, uz_l, lod);
        }

        if (self_plan->archetype == ChunkArchetype::AncientDungeon) {
            for (float px : {-4.4f, 4.4f}) {
                for (float pz : {-4.4f, 4.4f}) {
                    const float x = cx_l + px, z = cz_l + pz;
                    if (near_drop_shaft(x, z, 1.4f)) continue;
                    float fy = loc_fl, cy_hit = loc_fl + 7.2f;
                    if (find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy) &&
                        find_surface_y(x, z, loc_fl + 2.5f, +1.0f, 9.0f, cy_hit)) {
                        append_fluted_column(out.vertices, out.indices, x, fy - 0.15f, cy_hit + 0.15f, z,
                                             self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, lod);
                    }
                }
            }
            if (lod == 0) {
                const bool as_planned = generator() >= config::WorldGenerator::V370;
                if (as_planned) {
                    DrawnParts parts{out.vertices, out.indices};
                    const std::size_t v0 = out.vertices.size();
                    build_place(parts, *self_plan, lod);
                    these_shine(v0);
                }
                for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
                    const float x = cx_l + bx_off, z = cz_l + bz_off;
                    float fy = loc_fl;
                    if (!as_planned && !near_drop_shaft(x, z, 1.2f) &&
                        find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy)) {
                        const std::size_t v0 = out.vertices.size();
                        append_brazier(out.vertices, out.indices, x, fy, z, true);
                        these_shine(v0);
                    }
                }
                if (!near_drop_shaft(cx_l + 3.4f, cz_l - 3.2f, 1.0f)) {
                    // Stepped octagonal sanctum dais (§10.2, AP3-B11)
                    append_octagonal_stepped_dais(out.vertices, out.indices, cx_l + 3.4f, loc_fl, cz_l - 3.2f, lod);
                }
                for (auto [fx_o, fz_o] : std::array<std::pair<float, float>, 2>{{{-6.2f, 5.4f}, {6.2f, -5.4f}}}) {
                    float fy_d = loc_fl;
                    if (!near_drop_shaft(cx_l + fx_o, cz_l + fz_o, 1.4f) &&
                        find_surface_y(cx_l + fx_o, cz_l + fz_o, loc_fl + 2.2f, -1.0f, 3.5f, fy_d)) {
                        append_biolum_mushroom_cluster(out.vertices, out.indices, cx_l + fx_o, fy_d, cz_l + fz_o);
                    }
                }
                // Place canonical 3D recipes in AncientDungeon: ceramic mug, lamp oil flask, sandstone slab,
                // Voronoi-chipped limestone block, dented iron plate, climb piton & ceiling glowworm snare (AP6-D29)
                const auto& tpl_mug = subject_templates_[kTplCeramicMug];
                append_transformed_template(out.vertices, out.indices, tpl_mug.verts, tpl_mug.indices, cx_l + 3.4f,
                                            loc_fl + 0.62f, cz_l - 3.2f, 0.4f, 0.0f, 1.4f);
                record_template_instance(kTplCeramicMug, &out.template_mask);

                const auto& tpl_oil = subject_templates_[kTplLampOil];
                append_transformed_template(out.vertices, out.indices, tpl_oil.verts, tpl_oil.indices, cx_l + 3.75f,
                                            loc_fl + 0.62f, cz_l - 3.05f, 1.1f, 0.0f, 1.3f);
                record_template_instance(kTplLampOil, &out.template_mask);

                if (generator() < config::WorldGenerator::V370) { // Later they are among the laid things, with a body.
                    const auto& tpl_sand = subject_templates_[kTplSandstone];
                    append_transformed_template(out.vertices, out.indices, tpl_sand.verts, tpl_sand.indices,
                                                cx_l - 4.8f, loc_fl, cz_l + 2.6f, 0.25f, 0.0f, 1.1f);
                    record_template_instance(kTplSandstone, &out.template_mask);

                    const auto& tpl_dlim = subject_templates_[kTplDamagedLimestone];
                    append_transformed_template(out.vertices, out.indices, tpl_dlim.verts, tpl_dlim.indices,
                                                cx_l + 5.2f, loc_fl, cz_l + 4.4f, 0.7f, 0.0f, 1.0f);
                    record_template_instance(kTplDamagedLimestone, &out.template_mask);

                    const auto& tpl_dmet = subject_templates_[kTplDamagedMetal];
                    append_transformed_template(out.vertices, out.indices, tpl_dmet.verts, tpl_dmet.indices,
                                                cx_l - 5.2f, loc_fl, cz_l - 4.4f, -0.5f, 0.0f, 1.0f);
                    record_template_instance(kTplDamagedMetal, &out.template_mask);
                }

                const auto& tpl_piton = subject_templates_[kTplClimbPiton];
                append_transformed_template(out.vertices, out.indices, tpl_piton.verts, tpl_piton.indices, cx_l + 2.6f,
                                            loc_fl + 0.05f, cz_l + 2.4f, 0.8f, 0.0f, 1.35f);
                record_template_instance(kTplClimbPiton, &out.template_mask);

                float gw_cy = loc_fl + 5.2f;
                if (find_surface_y(cx_l - 2.2f, cz_l + 3.2f, loc_fl + 2.5f, +1.0f, 9.5f, gw_cy)) {
                    const auto& tpl_gw = subject_templates_[kTplSnareGlowworm];
                    const auto anc_gw = tpl_gw.anchor_or("ceiling_mount", {0.0f, 0.0f, 0.0f});
                    append_transformed_template(out.vertices, out.indices, tpl_gw.verts, tpl_gw.indices, cx_l - 2.2f,
                                                gw_cy, cz_l + 3.2f, 0.3f, 0.0f, 1.2f, 1.0f, 1.0f, 1.0f, anc_gw);
                    record_template_instance(kTplSnareGlowworm, &out.template_mask);
                }
            }
        } else if (generator() >= config::WorldGenerator::V370 &&
                   (self_plan->archetype == ChunkArchetype::SubterraneanSettlement ||
                    self_plan->archetype == ChunkArchetype::DelverMine)) {
            DrawnParts parts{out.vertices, out.indices};
            const std::size_t v0 = out.vertices.size();
            build_place(parts, *self_plan, lod);
            these_shine(v0);
        } else if (self_plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            DrawnParts parts{out.vertices, out.indices};
            if (self_plan->settlement_district_role == 0u) {
                const std::size_t v0 = out.vertices.size();
                build_settlement_districts(parts, cx_l, loc_fl, cz_l, lod,
                                           self_plan->city_plan_v3.hydraulics.has_inverted_u_siphon,
                                           self_plan->city_plan_v3.hydraulics.has_undershot_waterwheel);
                these_shine(v0);
                if (lod == 0 && !subject_templates_[kTplSurveyTransit].verts.empty()) {
                    const auto& tpl_tr = subject_templates_[kTplSurveyTransit];
                    append_transformed_template(out.vertices, out.indices, tpl_tr.verts, tpl_tr.indices, cx_l + 4.15f,
                                                loc_fl + 1.26f, cz_l + 7.2f, 0.45f, 0.0f, 1.25f);
                    record_template_instance(kTplSurveyTransit, &out.template_mask);

                    const auto& tpl_mug = subject_templates_[kTplCeramicMug];
                    append_transformed_template(out.vertices, out.indices, tpl_mug.verts, tpl_mug.indices, cx_l - 5.4f,
                                                loc_fl + 0.34f, cz_l - 5.2f, 0.9f, 0.0f, 1.4f);
                    record_template_instance(kTplCeramicMug, &out.template_mask);

                    const auto& tpl_oil = subject_templates_[kTplLampOil];
                    append_transformed_template(out.vertices, out.indices, tpl_oil.verts, tpl_oil.indices, cx_l - 5.0f,
                                                loc_fl + 0.34f, cz_l - 5.2f, 0.2f, 0.0f, 1.3f);
                    record_template_instance(kTplLampOil, &out.template_mask);

                    const auto& tpl_dlim = subject_templates_[kTplDamagedLimestone];
                    append_transformed_template(out.vertices, out.indices, tpl_dlim.verts, tpl_dlim.indices,
                                                cx_l + 2.4f, loc_fl, cz_l - 6.2f, 0.6f, 0.0f, 1.0f);
                    record_template_instance(kTplDamagedLimestone, &out.template_mask);
                }
            } else if (self_plan->settlement_district_role == 2u && !self_plan->city_plan_v3.districts.empty()) {
                // Procedurally planned terraced settlement built directly from CityPlanV3 (§10.3)
                if (self_plan->city_plan_v3.hydraulics.has_arched_bridge) {
                    const float bdx =
                        static_cast<float>(self_plan->city_plan_v3.hydraulics.bridge_dir_q16.x) / 65536.0f;
                    const float bdz =
                        static_cast<float>(self_plan->city_plan_v3.hydraulics.bridge_dir_q16.z) / 65536.0f;
                    build_parabolic_arched_bridge(parts, cx_l, loc_fl, cz_l, 3.55f, 1.70f, 0.56f, lod, bdx, bdz);
                }
                if (self_plan->city_plan_v3.hydraulics.has_undershot_waterwheel &&
                    !near_drop_shaft(cx_l + 5.8f, cz_l + 0.90f, 1.4f)) {
                    for (float sx : {-0.76f, 0.76f}) {
                        append_box_mesh(out.vertices, out.indices, cx_l + 5.8f + sx, loc_fl - 0.10f, cz_l + 0.90f,
                                        0.20f, 1.35f, 0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.52f, lod);
                    }
                }
                if (self_plan->city_plan_v3.hydraulics.has_sluice_gate &&
                    !near_drop_shaft(cx_l + 3.6f, cz_l - 4.2f, 1.2f)) {
                    for (float sx : {-0.52f, 0.52f}) {
                        append_box_mesh(out.vertices, out.indices, cx_l + 3.6f + sx, loc_fl + 0.52f, cz_l - 4.2f, 0.16f,
                                        0.62f, 0.46f, 1u, 0.56f, 0.52f, 0.46f, 0.36f, lod);
                    }
                }
                const std::int64_t ox_g =
                    (cx + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm;
                const std::int64_t oy_g =
                    (cy + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm;
                const std::int64_t oz_g =
                    (cz + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm;
                for (const auto& d : self_plan->city_plan_v3.districts) {
                    const std::int64_t mid_x_mm = (d.bounds.min.x + d.bounds.max.x) / 2;
                    const std::int64_t mid_z_mm = (d.bounds.min.z + d.bounds.max.z) / 2;
                    const float px = std::clamp(static_cast<float>(mid_x_mm - ox_g) * 0.001f, 4.5f, 28.2f);
                    const float pz = std::clamp(static_cast<float>(mid_z_mm - oz_g) * 0.001f, 4.5f, 28.2f);
                    const float py =
                        std::clamp(static_cast<float>(d.bounds.min.y - oy_g) * 0.001f, loc_fl, loc_fl + 3.2f);
                    const float hx = static_cast<float>(d.bounds.max.x - d.bounds.min.x) * 0.0005f;
                    const float hz = static_cast<float>(d.bounds.max.z - d.bounds.min.z) * 0.0005f;
                    if (!near_drop_shaft(px, pz, 1.8f)) {
                        const std::size_t v0 = out.vertices.size();
                        build_city_district_structure(parts, d.kind, px, py, loc_fl, pz, hx, hz,
                                                      self_plan->city_plan_v3.hydraulics.has_inverted_u_siphon, lod);
                        these_shine(v0);
                    }
                }
            } else {
                append_box_mesh(out.vertices, out.indices, cx_l, loc_fl - 0.18f, cz_l - 3.6f, 6.2f, 0.24f, 1.6f, 1u,
                                0.56f, 0.52f, 0.45f, 0.18f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l, loc_fl - 0.18f, cz_l + 3.6f, 6.2f, 0.24f, 1.6f, 1u,
                                0.56f, 0.52f, 0.45f, 0.18f, lod);
                for (float px : {-4.8f, 0.0f, 4.8f}) {
                    for (float pz : {-4.4f, 4.4f}) {
                        append_box_mesh(out.vertices, out.indices, cx_l + px, loc_fl + 2.2f, cz_l + pz, 0.42f, 2.3f,
                                        0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.16f, lod);
                    }
                }
                append_box_mesh(out.vertices, out.indices, cx_l - 2.6f, loc_fl + 0.65f, cz_l - 4.0f, 1.55f, 0.65f,
                                0.85f, 2u, 0.48f, 0.35f, 0.22f, 0.20f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l + 2.6f, loc_fl + 0.65f, cz_l - 4.0f, 1.55f, 0.65f,
                                0.85f, 2u, 0.46f, 0.33f, 0.20f, 0.20f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l + 1.8f, loc_fl + 1.05f, cz_l + 4.2f, 1.85f, 1.05f,
                                1.05f, 1u, 0.52f, 0.48f, 0.42f, 0.18f, lod);
                if (lod == 0) {
                    const std::size_t v0 = out.vertices.size();
                    append_brazier(out.vertices, out.indices, cx_l - 3.6f, loc_fl, cz_l - 2.4f, true);
                    append_brazier(out.vertices, out.indices, cx_l + 3.6f, loc_fl, cz_l + 2.4f, true);
                    these_shine(v0);
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::DelverMine) {
            DrawnParts parts{out.vertices, out.indices};
            const bool draw_shoring = !self_plan->has_mine_plan || self_plan->mine_plan_v3.base.has_oak_shoring;
            const bool draw_rails = !self_plan->has_mine_plan || self_plan->mine_plan_v3.base.has_minecart_rails;
            if (draw_shoring) {
                for (float dz : {-4.6f, 0.0f, 4.6f}) {
                    const float z = cz_l + dz;
                    if (near_drop_shaft(cx_l, z, 1.5f)) continue;
                    float fy = loc_fl, cy_hit = loc_fl + 5.2f;
                    if (find_surface_y(cx_l, z, loc_fl + 2.2f, -1.0f, 3.5f, fy)) {
                        (void)find_surface_y(cx_l, z, loc_fl + 2.2f, +1.0f, 8.0f, cy_hit);
                        const float bh = std::clamp(cy_hit - fy - 0.15f, 3.6f, 5.4f);
                        build_mine_shoring_bent(parts, cx_l, fy, z, 3.5f, bh, lod);
                    }
                }
            }
            if (lod <= 1 && draw_rails) {
                float rail_lx = cx_l;
                if (self_plan->portal_down &&
                    std::fabs(rail_lx - self_plan->down_shaft_lx) < self_plan->down_shaft_r + 1.4f) {
                    rail_lx = self_plan->down_shaft_lx + ((cx_l >= self_plan->down_shaft_lx)
                                                              ? (self_plan->down_shaft_r + 1.5f)
                                                              : -(self_plan->down_shaft_r + 1.5f));
                }
                append_box_mesh(out.vertices, out.indices, rail_lx - 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f,
                                3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                append_box_mesh(out.vertices, out.indices, rail_lx + 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f,
                                3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                if (lod == 0) {
                    for (int tie = 0; tie <= 12; ++tie) {
                        const float dz = -5.8f + static_cast<float>(tie) * 0.95f;
                        if (dz > 5.8f) break;
                        append_box_mesh(out.vertices, out.indices, rail_lx, loc_fl + 0.02f, cz_l + dz, 0.92f, 0.15f,
                                        0.11f, 2u, 0.38f, 0.27f, 0.18f, 0.30f);
                    }
                    // Delver mine dented forged-iron plate & stoneware lamp-oil supply flask (AP6-D29)
                    const auto& tpl_dmet = subject_templates_[kTplDamagedMetal];
                    append_transformed_template(out.vertices, out.indices, tpl_dmet.verts, tpl_dmet.indices,
                                                rail_lx + 2.3f, loc_fl, cz_l - 2.2f, 0.5f, 0.0f, 1.0f);
                    record_template_instance(kTplDamagedMetal, &out.template_mask);

                    const auto& tpl_oil = subject_templates_[kTplLampOil];
                    append_transformed_template(out.vertices, out.indices, tpl_oil.verts, tpl_oil.indices,
                                                rail_lx - 2.1f, loc_fl, cz_l + 1.8f, 0.3f, 0.0f, 1.35f);
                    record_template_instance(kTplLampOil, &out.template_mask);
                }
            }
            // Wooden ventilation brattices & timber-lined gravity drainage sough gutters (§10.3)
            if (self_plan->has_mine_plan && self_plan->mine_plan_v3.base.has_ventilation_brattices) {
                const float bx = cx_l + 2.65f;
                const float bz = cz_l - 1.2f;
                if (!near_drop_shaft(bx, bz, 1.2f)) {
                    append_box_mesh(out.vertices, out.indices, bx, loc_fl + 1.25f, bz, 0.10f, 1.25f, 1.45f, 2u, 0.42f,
                                    0.30f, 0.18f, 0.28f, lod);
                }
            }
            if (lod <= 1 && self_plan->has_mine_plan && self_plan->mine_plan_v3.base.has_gravity_sough) {
                const float sx = cx_l - 1.45f;
                if (!near_drop_shaft(sx, cz_l, 1.2f)) {
                    append_box_mesh(out.vertices, out.indices, sx, loc_fl + 0.09f, cz_l, 0.18f, 0.12f, 5.2f, 2u, 0.34f,
                                    0.25f, 0.16f, 0.32f, lod);
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::CrystalRift ||
                   self_plan->archetype == ChunkArchetype::SeleniteGeode) {
            // Use canonical compiled material.crystal & material.selenite_beam + material.basalt recipes (AP6-D29)
            const std::array<std::array<float, 6>, 4> cspecs = {{
                {3.0f, -2.5f, 1.55f, 0.55f, 0.95f, 1.42f},
                {-3.8f, 2.8f, 1.35f, 0.85f, 0.60f, 1.45f},
                {1.2f, 4.2f, 1.15f, 0.45f, 1.00f, 1.35f},
                {-4.5f, -3.6f, 1.25f, 0.62f, 0.84f, 1.40f},
            }};
            const auto& tpl_crys = subject_templates_[kTplCrystal];
            for (std::size_t i = 0; i < cspecs.size(); ++i) {
                const float x = cx_l + cspecs[i][0], z = cz_l + cspecs[i][1];
                float fy = loc_fl;
                if (!near_drop_shaft(x, z, 1.2f) && find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.5f, fy)) {
                    append_transformed_template(out.vertices, out.indices, tpl_crys.verts, tpl_crys.indices, x, fy, z,
                                                static_cast<float>(i) * 1.4f, 0.0f, cspecs[i][2], cspecs[i][3],
                                                cspecs[i][4], cspecs[i][5]);
                    record_template_instance(kTplCrystal, &out.template_mask);
                }
            }
            const bool has_causal_selenite =
                std::any_of(self_plan->speleothems.begin(), self_plan->speleothems.end(), [](const auto& sp) noexcept {
                    return sp.kind == generation::speleogenesis::SpeleothemClass::SeleniteMegacrystal;
                });
            if (!has_causal_selenite) {
                const auto& tpl_sel = subject_templates_[kTplSeleniteBeam];
                append_transformed_template(out.vertices, out.indices, tpl_sel.verts, tpl_sel.indices, cx_l - 3.2f,
                                            loc_fl - 0.1f, cz_l - 1.8f, 0.55f, 0.18f, 1.25f, 0.92f, 0.96f, 1.18f);
                append_transformed_template(out.vertices, out.indices, tpl_sel.verts, tpl_sel.indices, cx_l + 3.0f,
                                            loc_fl - 0.1f, cz_l + 2.2f, -0.48f, -0.16f, 1.15f, 0.88f, 0.94f, 1.15f);
                record_template_instance(kTplSeleniteBeam, &out.template_mask);
            }

            const auto& tpl_bas = subject_templates_[kTplBasalt];
            append_transformed_template(out.vertices, out.indices, tpl_bas.verts, tpl_bas.indices, cx_l + 4.4f, loc_fl,
                                        cz_l - 3.4f, 0.2f, 0.0f, 1.1f);
            record_template_instance(kTplBasalt, &out.template_mask);
        }

        for (const LaidThing& thing : self_plan->laid_things) {
            if (lod != 0) break;
            const auto& tpl = subject_templates_[thing.tpl];
            const std::size_t v0 = out.vertices.size();
            append_transformed_template(out.vertices, out.indices, tpl.verts, tpl.indices, thing.lx, thing.ly, thing.lz,
                                        thing.yaw, 0.0f, thing.scale, thing.tint_r, thing.tint_g, thing.tint_b);
            for (std::size_t v = v0; thing.of_the_rock && v < out.vertices.size(); ++v)
                out.vertices[v].u = 100.0f + static_cast<float>(self_plan->primary_mat_id);
            record_template_instance(thing.tpl, &out.template_mask);
        }

        // Columnar basalt & cross-bedded sandstone slabs in natural/flooded/volcanic caverns (AP6-D29, 5.2-R2c)
        if (lod == 0 && (self_plan->archetype == ChunkArchetype::FloodedGrotto ||
                         self_plan->archetype == ChunkArchetype::LavaTubeGallery ||
                         self_plan->archetype == ChunkArchetype::AbyssalVentChamber ||
                         self_plan->archetype == ChunkArchetype::NaturalCavern || self_plan->primary_mat_id == 12u)) {
            const auto& tpl_bas = subject_templates_[kTplBasalt];
            float fy_b = loc_fl;
            if (find_surface_y(cx_l - 3.8f, cz_l + 2.4f, loc_fl + 2.5f, -1.0f, 4.5f, fy_b)) {
                const std::size_t v0 = out.vertices.size();
                append_transformed_template(out.vertices, out.indices, tpl_bas.verts, tpl_bas.indices, cx_l - 3.8f,
                                            fy_b, cz_l + 2.4f, 0.35f, 0.0f, 1.15f);
                if (self_plan->primary_mat_id == 12u) {
                    remap_uv_to_atlas_tile_12(out.vertices, v0);
                }
                record_template_instance(kTplBasalt, &out.template_mask);
            }
            const auto& tpl_sand = subject_templates_[kTplSandstone];
            float fy_s = loc_fl;
            if (find_surface_y(cx_l + 3.6f, cz_l - 2.6f, loc_fl + 2.5f, -1.0f, 4.5f, fy_s)) {
                const std::size_t v0 = out.vertices.size();
                append_transformed_template(out.vertices, out.indices, tpl_sand.verts, tpl_sand.indices, cx_l + 3.6f,
                                            fy_s, cz_l - 2.6f, -0.4f, 0.0f, 1.1f);
                if (self_plan->primary_mat_id == 12u) {
                    remap_uv_to_atlas_tile_12(out.vertices, v0);
                }
                record_template_instance(kTplSandstone, &out.template_mask);
            }
        }

        // Conductive bioluminescent floor mycelial cord webs (§11.2 #4)
        if (lod == 0 && !subject_templates_[kTplMycelialCord].verts.empty()) {
            const auto& tpl_myc = subject_templates_[kTplMycelialCord];
            for (std::size_t mwi = 0; mwi < self_plan->mycelial_webs.size(); ++mwi) {
                const auto& mw = self_plan->mycelial_webs[mwi];
                const float mx_l = mw[0], mz_l = mw[2];
                float mfy = loc_fl;
                if (find_surface_y(mx_l, mz_l, loc_fl + 2.0f, -1.0f, 3.2f, mfy)) {
                    append_transformed_template(out.vertices, out.indices, tpl_myc.verts, tpl_myc.indices, mx_l,
                                                mfy + 0.01f, mz_l, static_cast<float>(mwi) * 1.1f, 0.0f, 1.35f, 0.45f,
                                                1.25f, 1.05f);
                    record_template_instance(kTplMycelialCord, &out.template_mask);
                }
            }
        }

        if (self_plan->archetype != ChunkArchetype::AncientDungeon &&
            self_plan->archetype != ChunkArchetype::SubterraneanSettlement) {
            // Large speleothem classes are meshed directly via D_world <- min(D_world, D_spel) Surface Nets;
            // only fine sub-voxel detail classes emit closed-manifold detail geometry here (zero duplicate props,
            // §6.3).
            for (const auto& sp : self_plan->speleothems) {
                const float lx = static_cast<float>(sp.anchor_mm.x - origin_mm.x) * 0.001f;
                const float lz = static_cast<float>(sp.anchor_mm.z - origin_mm.z) * 0.001f;
                if (near_drop_shaft(lx, lz, 1.4f)) continue;
                const float anchor_ly = static_cast<float>(sp.anchor_mm.y - origin_mm.y) * 0.001f;
                const float rad_m = static_cast<float>(sp.base_radius_mm) * 0.001f;

                switch (sp.kind) {
                case generation::speleogenesis::SpeleothemClass::Stalactite:
                    if (sp.emits_drips) ++out.stalactite_drip_tips;
                    break;
                case generation::speleogenesis::SpeleothemClass::Stalagmite:
                case generation::speleogenesis::SpeleothemClass::FlowstoneCascade:
                    break;
                case generation::speleogenesis::SpeleothemClass::CalciteColumn:
                    out.calcite_column_support_mm = std::max(out.calcite_column_support_mm, sp.structural_support_mm);
                    break;
                case generation::speleogenesis::SpeleothemClass::RimstoneDam: {
                    if (sp.impounds_rimstone_pool && lod == 0u) {
                        const float fl_ly = anchor_ly - static_cast<float>(sp.root_burial_mm) * 0.001f;
                        const float pw = std::clamp(rad_m * 0.72f, 0.35f, 0.85f);
                        const float py = fl_ly + 0.14f;
                        const float w_tag = 200.0f;
                        const auto wb = static_cast<std::uint32_t>(out.water_vertices.size());
                        out.water_vertices.push_back(
                            {lx - pw, py, lz - pw, 0.0f, 1.0f, 0.0f, w_tag, 0.95f, 0.14f, 0.42f, 0.48f, 0.06f});
                        out.water_vertices.push_back(
                            {lx + pw, py, lz - pw, 0.0f, 1.0f, 0.0f, w_tag, 0.95f, 0.14f, 0.42f, 0.48f, 0.06f});
                        out.water_vertices.push_back(
                            {lx + pw, py, lz + pw, 0.0f, 1.0f, 0.0f, w_tag, 0.95f, 0.14f, 0.42f, 0.48f, 0.06f});
                        out.water_vertices.push_back(
                            {lx - pw, py, lz + pw, 0.0f, 1.0f, 0.0f, w_tag, 0.95f, 0.14f, 0.42f, 0.48f, 0.06f});
                        out.water_indices.push_back(wb + 0);
                        out.water_indices.push_back(wb + 1);
                        out.water_indices.push_back(wb + 2);
                        out.water_indices.push_back(wb + 0);
                        out.water_indices.push_back(wb + 2);
                        out.water_indices.push_back(wb + 3);
                    }
                    break;
                }
                case generation::speleogenesis::SpeleothemClass::CeilingDrapery: {
                    if (lod == 0u) {
                        const float ceil_ly = anchor_ly - static_cast<float>(sp.root_burial_mm) * 0.001f;
                        const float nx_c = static_cast<float>(sp.surface_normal_q16.x) * (1.0f / 65536.0f);
                        const float nz_c = static_cast<float>(sp.surface_normal_q16.z) * (1.0f / 65536.0f);
                        const float yaw = det_atan2_f(nz_c, nx_c);
                        append_ceiling_drapery(out.vertices, out.indices, lx, ceil_ly, lz, yaw, 1.55f, 2.0f,
                                               self_plan->rock_r * 1.15f, self_plan->rock_g * 1.12f,
                                               self_plan->rock_b * 1.05f, lod);
                    }
                    break;
                }
                case generation::speleogenesis::SpeleothemClass::Helictite: {
                    if (lod == 0u) {
                        const Vec3Mm surf_mm{sp.anchor_mm.x + math::mul_q16(sp.surface_normal_q16.x, 250LL),
                                             sp.anchor_mm.y + math::mul_q16(sp.surface_normal_q16.y, 250LL),
                                             sp.anchor_mm.z + math::mul_q16(sp.surface_normal_q16.z, 250LL)};
                        const float sx = static_cast<float>(surf_mm.x - origin_mm.x) * 0.001f;
                        const float sy = static_cast<float>(surf_mm.y - origin_mm.y) * 0.001f;
                        const float sz = static_cast<float>(surf_mm.z - origin_mm.z) * 0.001f;
                        const float nx_h = static_cast<float>(sp.surface_normal_q16.x) * (1.0f / 65536.0f);
                        const float ny_h = static_cast<float>(sp.surface_normal_q16.y) * (1.0f / 65536.0f);
                        const float nz_h = static_cast<float>(sp.surface_normal_q16.z) * (1.0f / 65536.0f);
                        const float tint = (sp.mat_id == 12u) ? 1.00f : 1.10f;
                        append_helictite(out.vertices, out.indices, sx, sy, sz, nx_h, ny_h, nz_h, sp.mat_id,
                                         self_plan->rock_r * tint, self_plan->rock_g * tint, self_plan->rock_b * 1.04f,
                                         lod);
                    }
                    break;
                }
                case generation::speleogenesis::SpeleothemClass::SeleniteMegacrystal: {
                    const float ax_s = lx;
                    const float ay_s = anchor_ly;
                    const float az_s = lz;
                    const float bx_s = static_cast<float>(sp.far_socket_mm.x - origin_mm.x) * 0.001f;
                    const float by_s = static_cast<float>(sp.far_socket_mm.y - origin_mm.y) * 0.001f;
                    const float bz_s = static_cast<float>(sp.far_socket_mm.z - origin_mm.z) * 0.001f;
                    append_selenite_hex_beam(out.vertices, out.indices, ax_s, ay_s, az_s, bx_s, by_s, bz_s,
                                             std::clamp(rad_m, 0.24f, 0.52f), 0.88f, 0.94f, 1.18f, lod);
                    record_template_instance(kTplSeleniteBeam, &out.template_mask);
                    break;
                }
                }
            }

            // Grounded bioluminescent flora, tubeworms & ceiling glowworm snares (using compiled recipes, AP6-D29/D30)
            if (lod == 0) {
                for (std::uint32_t si = 0; si < 4u; ++si) {
                    const float ang = keyed_unit(world_key_, macro_shift_, cx, cy, cz, 200u + si) * 2.0f * kPiF;
                    const float dist = 3.2f + keyed_unit(world_key_, macro_shift_, cx, cy, cz, 210u + si) * 5.6f;
                    const float x = cx_l + det_cos_f(ang) * dist;
                    const float z = cz_l + det_sin_f(ang) * dist;
                    if (near_drop_shaft(x, z, 1.4f)) continue;
                    float cy_hit = 0.0f;
                    if (si == 3u && find_surface_y(x, z, loc_fl + 2.8f, +1.0f, 9.5f, cy_hit)) {
                        const auto& tpl_gw = subject_templates_[kTplSnareGlowworm];
                        const auto anc_gw = tpl_gw.anchor_or("ceiling_mount", {0.0f, 0.0f, 0.0f});
                        append_transformed_template(out.vertices, out.indices, tpl_gw.verts, tpl_gw.indices, x, cy_hit,
                                                    z, ang, 0.0f, 1.25f, 1.0f, 1.0f, 1.0f, anc_gw);
                        record_template_instance(kTplSnareGlowworm, &out.template_mask);
                    }
                    float fy_hit = 0.0f;
                    if (si < 3u && find_surface_y(x, z, loc_fl + 2.8f, -1.0f, 5.2f, fy_hit)) {
                        const bool dry_spot = !self_plan->has_water || (fy_hit > self_plan->water_ly - 0.12f);
                        if (dry_spot) {
                            if (self_plan->archetype == ChunkArchetype::AbyssalVentChamber && si == 0u) {
                                append_vent_tubeworm_colony(out.vertices, out.indices, x, fy_hit, z, lod);
                            } else {
                                const auto& tpl_fl = subject_templates_[kTplGlowFlora];
                                append_transformed_template(out.vertices, out.indices, tpl_fl.verts, tpl_fl.indices, x,
                                                            fy_hit, z, ang, 0.0f, 1.45f);
                                record_template_instance(kTplGlowFlora, &out.template_mask);
                            }
                        }
                    }
                }
            }
        }
        these_shine(out.vertices.size()); // Crystals, gypsum, webs and the small plants of the floor do not.
    }

    // Gap-Free Radial-Snapped Shoreline-Welded Water + 3D Flooded-Hole Waterfalls
    const float w_tag = 105.0f + lod_u_bias;
    const float wy_l = self_plan->water_ly + water_delta;
    if (self_plan->has_water) {
        const int w_grid = (lod == 0) ? 28 : ((lod == 1) ? 10 : 4);
        const float step = kChunkM / static_cast<float>(w_grid);
        const float dsx_l = self_plan->down_shaft_lx;
        const float dsz_l = self_plan->down_shaft_lz;
        const bool has_flooded_hole = self_plan->portal_down;
        const float r_stitch = has_flooded_hole ? (self_plan->down_shaft_r + 1.95f) : -1.0f;

        auto snap_hole_vtx = [&](float& vx, float& vz) noexcept {
            if (!has_flooded_hole) return;
            const float dx = vx - dsx_l, dz = vz - dsz_l;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (r < r_stitch) {
                if (r > 1e-4f) {
                    vx = dsx_l + dx * (r_stitch / r);
                    vz = dsz_l + dz * (r_stitch / r);
                } else {
                    vx = dsx_l + r_stitch;
                    vz = dsz_l;
                }
            }
        };

        for (int gz = 0; gz < w_grid; ++gz) {
            const float z0_raw = static_cast<float>(gz) * step;
            const float z1_raw = z0_raw + step;
            for (int gx = 0; gx < w_grid; ++gx) {
                const float x0_raw = static_cast<float>(gx) * step;
                const float x1_raw = x0_raw + step;

                if (has_flooded_hole) {
                    const float r00 = det_hypot_f(x0_raw - dsx_l, z0_raw - dsz_l);
                    const float r10 = det_hypot_f(x1_raw - dsx_l, z0_raw - dsz_l);
                    const float r11 = det_hypot_f(x1_raw - dsx_l, z1_raw - dsz_l);
                    const float r01 = det_hypot_f(x0_raw - dsx_l, z1_raw - dsz_l);
                    if (r00 < r_stitch && r10 < r_stitch && r11 < r_stitch && r01 < r_stitch) {
                        continue;
                    }
                }

                float p0x = x0_raw, p0z = z0_raw;
                snap_hole_vtx(p0x, p0z);
                float p1x = x1_raw, p1z = z0_raw;
                snap_hole_vtx(p1x, p1z);
                float p2x = x1_raw, p2z = z1_raw;
                snap_hole_vtx(p2x, p2z);
                float p3x = x0_raw, p3z = z1_raw;
                snap_hole_vtx(p3x, p3z);
                const float xm = 0.25f * (p0x + p1x + p2x + p3x);
                const float zm = 0.25f * (p0z + p1z + p2z + p3z);

                const float d_c = std::max({accel.eval_mm(chunk_local_f_to_mm(self_c, xm, wy_l, zm)),
                                            accel.eval_mm(chunk_local_f_to_mm(self_c, p0x, wy_l, p0z)),
                                            accel.eval_mm(chunk_local_f_to_mm(self_c, p1x, wy_l, p1z)),
                                            accel.eval_mm(chunk_local_f_to_mm(self_c, p2x, wy_l, p2z)),
                                            accel.eval_mm(chunk_local_f_to_mm(self_c, p3x, wy_l, p3z))});
                if (d_c < -2.65f) continue;

                const auto wb = static_cast<std::uint32_t>(out.water_vertices.size());
                out.water_vertices.push_back({p0x, wy_l, p0z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p1x, wy_l, p1z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p2x, wy_l, p2z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p3x, wy_l, p3z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_indices.push_back(wb + 0);
                out.water_indices.push_back(wb + 1);
                out.water_indices.push_back(wb + 2);
                out.water_indices.push_back(wb + 0);
                out.water_indices.push_back(wb + 2);
                out.water_indices.push_back(wb + 3);

                if (lod <= 1) {
                    const auto ub = static_cast<std::uint32_t>(out.water_vertices.size());
                    out.water_vertices.push_back(
                        {p0x, wy_l - 0.01f, p0z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p1x, wy_l - 0.01f, p1z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p2x, wy_l - 0.01f, p2z, 0, -1, 0, w_tag, 0.90f, 0.12f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p3x, wy_l - 0.01f, p3z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_indices.push_back(ub + 0);
                    out.water_indices.push_back(ub + 2);
                    out.water_indices.push_back(ub + 1);
                    out.water_indices.push_back(ub + 0);
                    out.water_indices.push_back(ub + 3);
                    out.water_indices.push_back(ub + 2);
                }
            }
        }

        if (has_flooded_hole) {
            append_polar_waterfall_collar(out.water_vertices, out.water_indices, dsx_l, dsz_l, wy_l,
                                          self_plan->down_shaft_r, r_stitch, w_tag, lod);
        }
    }

    if (self_plan->portal_up && nb[16] && nb[16]->has_water && nb[16]->portal_down) {
        const float usx_l = self_plan->up_shaft_lx;
        const float usz_l = self_plan->up_shaft_lz;
        const float y_fall_bot = self_plan->has_water ? wy_l : (loc_fl - 0.10f);
        append_incoming_waterfall_column(out.water_vertices, out.water_indices, usx_l, usz_l, y_fall_bot,
                                         kChunkM + 0.30f, std::max(1.15f, self_plan->up_shaft_r - 0.35f), w_tag, lod);
    }

    if (lod == 0) {
        const std::uint64_t dt_us = steady_monotonic_us() - t_start_us;
        last_lod0_mesh_ms_.store(static_cast<float>(dt_us) * 0.001f, std::memory_order_relaxed);
    }
    out.vertices.shrink_to_fit(); // It grew by doubling, and stays as it is for as long as the player is near.
    out.indices.shrink_to_fit();
    return out;
}

void InfiniteWorldStreamer::release_in_flight_mesh_locked(const MeshKey& mk) {
    auto it = in_flight_.find(mk);
    if (it == in_flight_.end()) return;
    if (it->second.active_jobs > 1u) {
        --it->second.active_jobs;
    } else {
        in_flight_.erase(it);
    }
}

std::shared_ptr<const geometry::SparseChunkVolume> InfiniteWorldStreamer::unpack_edits(const PackedEdits& packed) {
    ParserLimits any_size;
    any_size.max_record_raw_bytes = packed.raw_size;
    any_size.max_record_payload_bytes = packed.bytes.size();
    any_size.max_decompression_ratio = std::numeric_limits<std::uint32_t>::max();
    const auto raw = persistence::zstd_decompress(packed.bytes, packed.raw_size, any_size);
    if (!raw) std::abort(); // Only broken memory gets here, and the rock of the world would be another one.
    return geometry::SparseChunkVolume::unpack(*raw);
}

// Who walks over the ground is not told: nothing of it has changed.
void InfiniteWorldStreamer::unpacked_locked(ChunkCoord3D c,
                                            std::shared_ptr<const geometry::SparseChunkVolume> edits) const {
    if (walk_tiles_on_) walk_edits_seen_[c] = edits;
    sparse_edits_[c] = std::move(edits);
    packed_edits_.erase(c);
}

std::shared_ptr<const geometry::SparseChunkVolume> InfiniteWorldStreamer::edits_of_locked(ChunkCoord3D c) const {
    if (const auto it = sparse_edits_.find(c); it != sparse_edits_.end()) return it->second;
    const auto packed = packed_edits_.find(c);
    if (packed == packed_edits_.end()) return nullptr;
    auto edits = unpack_edits(*packed->second);
    unpacked_locked(c, edits);
    return edits;
}

EditsAround InfiniteWorldStreamer::edits_around_locked(ChunkCoord3D c) const {
    EditsAround around;
    std::size_t i = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx, ++i) {
                const ChunkCoord3D at{c.x + dx, c.y + dy, c.z + dz};
                if (const auto whole = sparse_edits_.find(at); whole != sparse_edits_.end())
                    around.whole[i] = whole->second;
                else if (const auto packed = packed_edits_.find(at); packed != packed_edits_.end())
                    around.packed[i] = packed->second;
            }
        }
    }
    return around;
}

bool InfiniteWorldStreamer::unpack_around(EditsAround& around) {
    bool any = false;
    for (std::size_t i = 0; i < around.whole.size(); ++i) {
        if (around.packed[i]) around.whole[i] = unpack_edits(*around.packed[i]);
        any |= around.whole[i] != nullptr;
    }
    return any;
}

void InfiniteWorldStreamer::put_edits_locked(ChunkCoord3D c, std::shared_ptr<const geometry::SparseChunkVolume> edits) {
    sparse_edits_[c] = std::move(edits);
    packed_edits_.erase(c);
}

InfiniteWorldStreamer::EditMemory InfiniteWorldStreamer::edit_memory() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    EditMemory m{.chunks = sparse_edits_.size(), .packed_chunks = packed_edits_.size()};
    for (const auto& [c, edits] : sparse_edits_)
        m.bytes += edits ? edits->materialized_brick_count() * sizeof(geometry::VoxelBrick) : 0u;
    for (const auto& [c, packed] : packed_edits_)
        m.packed_bytes += packed->bytes.size();
    return m;
}

// Packs the changed rock of a chunk that is far away, or unpacks that of one to which the player comes. Workers do it
// for one chunk at a time. Whoever needs one that is packed unpacks it at once, so that nothing depends on when.
void InfiniteWorldStreamer::pack_far_edits() {
    constexpr std::int64_t kPackedFrom = 3, kUnpackedFrom = 2;
    ChunkCoord3D c{};
    std::shared_ptr<const geometry::SparseChunkVolume> edits;
    std::shared_ptr<const PackedEdits> packed;
    std::shared_ptr<CancellationToken> tok;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (packs_edits_) return;
        const auto away = [&](ChunkCoord3D at) {
            return std::max({std::llabs(at.x - origin_chunk_.x), std::llabs(at.y - origin_chunk_.y),
                             std::llabs(at.z - origin_chunk_.z)});
        };
        for (const auto& [at, small] : packed_edits_) {
            if (away(at) > kUnpackedFrom) continue;
            c = at;
            packed = small;
            break;
        }
        for (const auto& [at, whole] : sparse_edits_) {
            if (packed || edits) break;
            // Who holds it besides this map, and besides who walks, still works with it.
            if (!whole || away(at) < kPackedFrom || whole.use_count() > (walk_tiles_on_ ? 2 : 1)) continue;
            if (walk_tiles_on_) {
                const auto seen = walk_edits_seen_.find(at);
                if (seen == walk_edits_seen_.end() || seen->second != whole) continue;
            }
            c = at;
            edits = whole;
        }
        if (!packed && !edits) return;
        packs_edits_ = true;
        tok = cancel_token_;
    }
    jobs_.enqueue([this, c, edits = std::move(edits), packed = std::move(packed), tok]() mutable {
        ScopedAsyncJobFlag async_guard;
        std::shared_ptr<const geometry::SparseChunkVolume> whole;
        auto small = std::make_shared<PackedEdits>();
        if (!(tok && tok->stop_requested())) {
            if (packed) {
                whole = unpack_edits(*packed);
            } else {
                const auto raw = edits->pack();
                small->raw_size = raw.size();
                if (auto bytes = persistence::zstd_compress(raw, 3)) {
                    small->bytes = std::move(*bytes);
                    small->bytes.shrink_to_fit();
                }
            }
        }
        std::lock_guard<std::mutex> lk(cache_mtx_);
        packs_edits_ = false;
        if (whole) {
            const auto it = packed_edits_.find(c);
            if (it != packed_edits_.end() && it->second == packed) unpacked_locked(c, std::move(whole));
        } else if (!small->bytes.empty()) {
            const auto it = sparse_edits_.find(c);
            if (it == sparse_edits_.end() || it->second != edits) return;
            if (const auto seen = walk_edits_seen_.find(c); seen != walk_edits_seen_.end()) {
                if (seen->second != edits) return;
                walk_edits_seen_.erase(seen);
            }
            packed_edits_[c] = std::move(small);
            sparse_edits_.erase(it);
        }
    });
}

// The rock of a chunk has changed. What is there of it is drawn until workers have built it anew.
void InfiniteWorldStreamer::outdate_meshes_locked(ChunkCoord3D c) {
    ++chunk_edit_epoch_[c];
    for (std::uint8_t lod = 0u; lod < 3u; ++lod) {
        if (auto it = meshes_.find(MeshKey{c, lod}); it != meshes_.end()) {
            outdated_meshes_[it->first] = std::move(it->second);
            meshes_.erase(it);
        }
        director_.invalidate(mesh_stream_key(c, lod));
    }
}

// Lets go of outdated meshes whose successor is there, and of those that are out of sight.
void InfiniteWorldStreamer::drop_outdated_meshes_locked() {
    std::erase_if(outdated_meshes_, [&](const auto& old) {
        const ChunkCoord3D c = old.first.c;
        const std::int64_t r = std::max(
            {std::llabs(c.x - origin_chunk_.x), std::llabs(c.y - origin_chunk_.y), std::llabs(c.z - origin_chunk_.z)});
        bool has_successor = false;
        for (std::uint8_t lod = 0u; lod <= std::clamp<std::int64_t>(r - 1, 0, 2); ++lod)
            has_successor = has_successor || meshes_.contains(MeshKey{c, lod});
        if (r <= 3 && !has_successor) return false;
        if (!meshes_.contains(old.first) && !pending_gpu_clear_all_) {
            pending_gpu_evictions_.push_back(render::RenderChunkMeshKey{macro_shift_.x, macro_shift_.y, macro_shift_.z,
                                                                        c.x, c.y, c.z, old.first.lod});
        }
        return true;
    });
}

// When all places are taken, far rock in view takes the place of rock that the player has not looked at for a while.
bool InfiniteWorldStreamer::make_room_for_locked(world::streaming::StreamableKind kind) {
    const auto unseen = director_.out_of_view_for(kind);
    if (!unseen) return false;
    director_.invalidate(*unseen);
    evict_mesh_locked(MeshKey{unseen->chunk, unseen->lod}, nullptr);
    return true;
}

void InfiniteWorldStreamer::evict_mesh_locked(const MeshKey& mk,
                                              std::vector<std::shared_ptr<ChunkMeshEntry>>* deferred) {
    const auto it = meshes_.find(mk);
    if (it == meshes_.end()) return;
    if (deferred != nullptr) deferred->push_back(std::move(it->second));
    meshes_.erase(it);
    mesh_last_request_frame_.erase(mk);
    if (!pending_gpu_clear_all_) {
        pending_gpu_evictions_.push_back(
            render::RenderChunkMeshKey{macro_shift_.x, macro_shift_.y, macro_shift_.z, mk.c.x, mk.c.y, mk.c.z, mk.lod});
    }
    evicted_meshes_.fetch_add(1u, std::memory_order_relaxed);
}

// Whether a mesh shows its chunk, or was asked for in this step
bool InfiniteWorldStreamer::in_use_locked(const MeshKey& mk) const {
    const std::int64_t r = std::max({std::llabs(mk.c.x - origin_chunk_.x), std::llabs(mk.c.y - origin_chunk_.y),
                                     std::llabs(mk.c.z - origin_chunk_.z)});
    if (r <= 3 && mesh_to_draw_locked(mk.c, static_cast<int>(r)) == meshes_.at(mk)) return true;
    return director_.requested_now(mesh_stream_key(mk.c, mk.lod));
}

// The mesh that shows a chunk in the given shell around the player: the level that belongs there or a finer one; until
// it is there, the one from before the last change of the rock; and then any other.
std::shared_ptr<ChunkMeshEntry> InfiniteWorldStreamer::mesh_to_draw_locked(ChunkCoord3D c, int shell) const {
    const int wanted = std::clamp(shell - 1, 0, 2);
    const auto find = [&](const auto& meshes, int lod) -> std::shared_ptr<ChunkMeshEntry> {
        const auto it = meshes.find(MeshKey{c, static_cast<std::uint8_t>(lod)});
        return it == meshes.end() ? nullptr : it->second;
    };
    for (int lod = wanted; lod >= 0; --lod)
        if (auto mesh = find(meshes_, lod)) return mesh;
    for (int lod = wanted; lod >= 0; --lod)
        if (auto mesh = find(outdated_meshes_, lod)) return mesh;
    for (int lod = wanted + 1; lod <= 2; ++lod) {
        if (auto mesh = find(meshes_, lod)) return mesh;
        if (auto mesh = find(outdated_meshes_, lod)) return mesh;
    }
    return nullptr;
}

void InfiniteWorldStreamer::evict_lru_locked(std::vector<std::shared_ptr<ChunkMeshEntry>>* deferred_meshes,
                                             std::vector<std::shared_ptr<const ChunkPlan>>* deferred_plans) {
    // Next to the player a chunk keeps what shows it, be it LOD0 or what stands in for it.
    auto is_protected = [&](const MeshKey& mk) -> bool {
        const std::int64_t adx = std::llabs(mk.c.x - origin_chunk_.x);
        const std::int64_t ady = std::llabs(mk.c.y - origin_chunk_.y);
        const std::int64_t adz = std::llabs(mk.c.z - origin_chunk_.z);
        return std::max({adx, ady, adz}) <= 1 && (mk.lod == 0u || in_use_locked(mk));
    };

    drop_outdated_meshes_locked();

    // Over the budget, what is not in use goes first, and of that what was so for the longest time: rock outside the
    // 7x7x7 cube, and a mesh whose chunk is drawn in another level.
    if (meshes_.size() > max_cached_meshes_) {
        std::vector<std::pair<std::uint64_t, MeshKey>> idle;
        for (const auto& [mk, mesh] : meshes_)
            if (mesh && !in_use_locked(mk)) idle.emplace_back(mesh->last_used_frame, mk);
        std::sort(idle.begin(), idle.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second < b.second;
        });
        idle.resize(std::min(idle.size(), meshes_.size() - max_cached_meshes_));
        for (const auto& [used, mk] : idle) {
            director_.invalidate(mesh_stream_key(mk.c, mk.lod));
            evict_mesh_locked(mk, deferred_meshes);
        }
    }

    // StreamDirector is the authoritative LRU eviction selector: LOD2 -> non-pinned LOD1 -> out-of-cube LOD0 (§7.4 #1)
    const auto dir_evicted = director_.evict_to_budget();
    for (const auto& ek : dir_evicted) {
        if (ek.kind == world::streaming::StreamableKind::ChunkMeshLod0 ||
            ek.kind == world::streaming::StreamableKind::ChunkMeshLod1 ||
            ek.kind == world::streaming::StreamableKind::ChunkMeshLod2) {
            evict_mesh_locked(MeshKey{ek.chunk, ek.lod}, deferred_meshes);
        } else if (ek.kind == world::streaming::StreamableKind::ChunkPlan) {
            const std::int64_t r =
                std::max({std::llabs(ek.chunk.x - origin_chunk_.x), std::llabs(ek.chunk.y - origin_chunk_.y),
                          std::llabs(ek.chunk.z - origin_chunk_.z)});
            if (r > 1 && !rooms_of_strays_.contains(ek.chunk)) {
                if (auto pit = plans_.find(ek.chunk); pit != plans_.end()) {
                    if (deferred_plans != nullptr) deferred_plans->push_back(std::move(pit->second.plan));
                    plans_.erase(pit);
                    plan_state_epoch_.fetch_add(1u, std::memory_order_release);
                }
            }
        }
    }

    auto mesh_evict_rank = [](std::uint8_t lod) noexcept -> int {
        if (lod >= 2u) return 0;
        if (lod == 1u) return 1;
        return 2;
    };
    while (meshes_.size() > max_cached_meshes_) {
        auto victim = meshes_.end();
        int victim_rank = 3;
        for (auto it = meshes_.begin(); it != meshes_.end(); ++it) {
            if (is_protected(it->first)) continue;
            const int rnk = mesh_evict_rank(it->first.lod);
            if (victim == meshes_.end() || rnk < victim_rank ||
                (rnk == victim_rank && it->second->last_used_frame < victim->second->last_used_frame)) {
                victim = it;
                victim_rank = rnk;
            }
        }
        if (victim == meshes_.end()) break;
        const MeshKey vk = victim->first;
        director_.invalidate(mesh_stream_key(vk.c, vk.lod));
        evict_mesh_locked(vk, deferred_meshes);
    }

    while (plans_.size() > max_cached_plans_) {
        auto victim = plans_.end();
        std::int64_t victim_r = -1;
        for (auto it = plans_.begin(); it != plans_.end(); ++it) {
            const std::int64_t r =
                std::max({std::llabs(it->first.x - origin_chunk_.x), std::llabs(it->first.y - origin_chunk_.y),
                          std::llabs(it->first.z - origin_chunk_.z)});
            if (r <= 1 || rooms_of_strays_.contains(it->first)) continue;
            if (victim == plans_.end() || r > victim_r ||
                (r == victim_r && it->second.last_access_seq < victim->second.last_access_seq)) {
                victim = it;
                victim_r = r;
            }
        }
        if (victim == plans_.end()) break;
        director_.invalidate(world::streaming::StreamItemKey{world::streaming::StreamableKind::ChunkPlan, StableId{},
                                                             victim->first, 0u});
        if (deferred_plans != nullptr) deferred_plans->push_back(std::move(victim->second.plan));
        plans_.erase(victim);
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
    }

    // Which bricks of a chunk are all rock or all air comes again with its next mesh.
    std::erase_if(certified_volumes_, [&](const auto& kv) {
        return std::max({std::llabs(kv.first.x - origin_chunk_.x), std::llabs(kv.first.y - origin_chunk_.y),
                         std::llabs(kv.first.z - origin_chunk_.z)}) > 2;
    });
}

void InfiniteWorldStreamer::enqueue_chunk_mesh_rebuild(ChunkCoord3D c, std::uint8_t lod) {
    const MeshKey mk{c, lod};
    const auto skey = mesh_stream_key(c, lod);
    std::shared_ptr<CancellationToken> tok;
    std::uint64_t dispatch_ep = 0ull;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (max_cached_meshes_ == 0u) return;
        const std::uint64_t cur_ep = chunk_self_epoch(chunk_edit_epoch_, c);
        auto& ifs = in_flight_[mk];
        if (ifs.active_jobs > 0u && ifs.latest_epoch == cur_ep) return;
        ++ifs.active_jobs;
        ifs.latest_epoch = cur_ep;
        dispatch_ep = cur_ep;
        director_.invalidate(skey);
        director_.request(skey, lod == 0u);
        tok = cancel_token_;
    }
    jobs_.enqueue([this, mk, dispatch_ep, tok]() {
        ScopedAsyncJobFlag async_guard;
        maybe_delay_async_worker(mk.c);
        if (tok && tok->stop_requested()) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            release_in_flight_mesh_locked(mk);
            return;
        }
        auto entry = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(mk.c.x, mk.c.y, mk.c.z, mk.lod));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if ((tok && tok->stop_requested()) || entry->edit_epoch != dispatch_ep) {
            release_in_flight_mesh_locked(mk);
            return;
        }
        ready_queue_.push_back(std::move(entry));
    });
}

bool InfiniteWorldStreamer::update_player(float& lx_m, float& ly_m, float& lz_m, float vx_mps, float vy_mps,
                                          float vz_mps, bool synchronous_fill, bool immediate_neighbors_only) {
    owner_thread_id_ = std::this_thread::get_id();
    in_async_frame_loop_.store(!synchronous_fill, std::memory_order_relaxed);

    const std::uint64_t fnum = frame_counter_.fetch_add(1u, std::memory_order_relaxed) + 1u;
    std::int64_t lx_mm = static_cast<std::int64_t>(std::floor(static_cast<double>(lx_m) * 1000.0));
    std::int64_t ly_mm = static_cast<std::int64_t>(std::floor(static_cast<double>(ly_m) * 1000.0));
    std::int64_t lz_mm = static_cast<std::int64_t>(std::floor(static_cast<double>(lz_m) * 1000.0));
    const double fx_sub_m = static_cast<double>(lx_m) - static_cast<double>(lx_mm) * 0.001;
    const double fy_sub_m = static_cast<double>(ly_m) - static_cast<double>(ly_mm) * 0.001;
    const double fz_sub_m = static_cast<double>(lz_m) - static_cast<double>(lz_mm) * 0.001;
    ChunkCoord3D cur_origin{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        cur_origin = origin_chunk_;
    }
    const auto reb = rebase_origin_mm(cur_origin, lx_mm, ly_mm, lz_mm);
    if (reb.rebased) {
        lx_m = static_cast<float>(static_cast<double>(lx_mm) * 0.001 + fx_sub_m);
        ly_m = static_cast<float>(static_cast<double>(ly_mm) * 0.001 + fy_sub_m);
        lz_m = static_cast<float>(static_cast<double>(lz_mm) * 0.001 + fz_sub_m);
        if (auto wp_orig = chunk_to_world_origin(macro_shift_, cur_origin)) {
            WorldPosition wp_player = *wp_orig;
            wp_player.local_mm.x += static_cast<std::int32_t>(lx_mm);
            wp_player.local_mm.y += static_cast<std::int32_t>(ly_mm);
            wp_player.local_mm.z += static_cast<std::int32_t>(lz_mm);
            const auto norm_res = normalize_world_position(wp_player);
            if (!norm_res) {
                return false;
            }
            const auto delta_res = rebase_origin_mm(*wp_orig, *norm_res);
            if (!delta_res) {
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            origin_chunk_ = cur_origin;
            evict_distant_entities_locked();
        }
        rebase_events_.fetch_add(1u, std::memory_order_relaxed);
    }

    // Automatic province MacroCoord shift preserving all active state when |origin_chunk| >= 16384 (AP1-A2, AP2-D25)
    constexpr std::int64_t kHalfMacro = static_cast<std::int64_t>(kChunksPerMacroAxis) / 2;
    if (cur_origin.x >= kHalfMacro || cur_origin.x < -kHalfMacro || cur_origin.y >= kHalfMacro ||
        cur_origin.y < -kHalfMacro || cur_origin.z >= kHalfMacro || cur_origin.z < -kHalfMacro) {
        const std::int64_t dmx = floor_div(cur_origin.x + kHalfMacro, static_cast<std::int64_t>(kChunksPerMacroAxis));
        const std::int64_t dmy = floor_div(cur_origin.y + kHalfMacro, static_cast<std::int64_t>(kChunksPerMacroAxis));
        const std::int64_t dmz = floor_div(cur_origin.z + kHalfMacro, static_cast<std::int64_t>(kChunksPerMacroAxis));
        if (dmx != 0 || dmy != 0 || dmz != 0) {
            shift_macro(dmx, dmy, dmz, true);
            std::lock_guard<std::mutex> lk(cache_mtx_);
            cur_origin = origin_chunk_;
        }
    }

    // Schedule LOD1 + selective LOD2 horizon across A0..A3 (>= 48 meshes) within per-tier LRU budget (§7.4 #1)
    const int max_shell = (max_cached_meshes_ >= 48u) ? 3 : 1;

    // 1. Commit any worker-finished meshes & plans through StreamDirector barrier
    bool dispatch_hero_async = false;
    std::uint64_t hero_dispatch_ep = 0u;
    std::optional<Vec3Mm> hero_around_mm;
    std::shared_ptr<CancellationToken> hero_tok;
    {
        std::vector<std::shared_ptr<ChunkMeshEntry>> retired_meshes;
        std::shared_ptr<HeroLodMeshEntry> retired_hero;
        const std::uint64_t barrier_t0 = steady_monotonic_us();
        std::lock_guard<std::mutex> lk(cache_mtx_);
        director_.begin_frame(fnum);
        director_.set_view({cur_origin, {lx_m / kChunkM, ly_m / kChunkM, lz_m / kChunkM}, look_});
        for (const auto& pc : ready_plan_queue_) {
            in_flight_plans_.erase(pc);
            const auto skey =
                world::streaming::StreamItemKey{world::streaming::StreamableKind::ChunkPlan, StableId{}, pc, 0u};
            const std::int64_t r = std::max(
                {std::llabs(pc.x - cur_origin.x), std::llabs(pc.y - cur_origin.y), std::llabs(pc.z - cur_origin.z)});
            if (director_.state_of(skey) == world::streaming::StreamState::Loading) {
                director_.mark_ready_to_commit(skey, sizeof(ChunkPlan));
            } else {
                director_.mark_resident(skey, sizeof(ChunkPlan), r <= 1);
            }
        }
        ready_plan_queue_.clear();
        for (auto& m : ready_queue_) {
            const MeshKey mk{m->coord, m->lod};
            release_in_flight_mesh_locked(mk);
            const std::uint64_t cur_ep = chunk_self_epoch(chunk_edit_epoch_, m->coord);
            if (m->edit_epoch == cur_ep) {
                if (auto req_it = mesh_last_request_frame_.find(mk); req_it != mesh_last_request_frame_.end()) {
                    m->last_used_frame = req_it->second;
                } else {
                    m->last_used_frame = fnum;
                }
                const auto bytes = mesh_entry_bytes(*m);
                const auto skey = mesh_stream_key(m->coord, m->lod);
                auto& slot = meshes_[mk];
                if (slot) retired_meshes.push_back(std::move(slot));
                slot = std::move(m);
                if (director_.state_of(skey) == world::streaming::StreamState::Loading) {
                    director_.mark_ready_to_commit(skey, bytes);
                } else {
                    director_.mark_resident(skey, bytes, mk.lod == 0u);
                }
            } else {
                if (!meshes_.count(mk) && !in_flight_.count(mk)) {
                    director_.invalidate(mesh_stream_key(mk.c, mk.lod));
                }
                retired_meshes.push_back(std::move(m));
            }
        }
        ready_queue_.clear();
        if (ready_hero_lod_mesh_) {
            const std::uint64_t h_ep = chunk_self_epoch(chunk_edit_epoch_, ready_hero_lod_mesh_->coord);
            if (ready_hero_lod_mesh_->coord == cur_origin && ready_hero_lod_mesh_->edit_epoch == h_ep) {
                retired_hero = std::move(hero_lod_mesh_);
                hero_lod_mesh_ = std::move(ready_hero_lod_mesh_);
            } else {
                retired_hero = std::move(ready_hero_lod_mesh_);
            }
            ready_hero_lod_mesh_.reset();
            hero_lod_in_flight_ = false;
        }
        const std::uint64_t cur_hero_ep = chunk_self_epoch(chunk_edit_epoch_, cur_origin);
        changed_around_mm_ = changed_rock_around_locked(lx_m, ly_m, lz_m);
        hero_around_mm = changed_around_mm_;
        const bool need_hero = !has_fine_patch_locked() || hero_lod_requested_chunk_ != cur_origin ||
                               hero_lod_requested_epoch_ != cur_hero_ep;
        if (!synchronous_fill && need_hero) {
            hero_lod_desired_ = true;
            if (!hero_lod_in_flight_) {
                hero_lod_in_flight_ = true;
                hero_lod_requested_chunk_ = cur_origin;
                hero_lod_requested_epoch_ = cur_hero_ep;
                dispatch_hero_async = true;
                hero_dispatch_ep = cur_hero_ep;
                hero_tok = cancel_token_;
            }
        }
        (void)director_.commit_barrier();
        flush_pending_spawns_locked(synchronous_fill);
        const std::uint64_t barrier_us = steady_monotonic_us() - barrier_t0;
        last_commit_barrier_us_.store(barrier_us, std::memory_order_relaxed);
        std::uint64_t prev_max = max_commit_barrier_us_.load(std::memory_order_relaxed);
        while (barrier_us > prev_max &&
               !max_commit_barrier_us_.compare_exchange_weak(prev_max, barrier_us, std::memory_order_relaxed)) {
        }
    }
    if (dispatch_hero_async) {
        jobs_.enqueue([this, cur_origin, hero_dispatch_ep, hero_around_mm, hero_tok]() {
            ScopedAsyncJobFlag async_guard;
            maybe_delay_async_worker(cur_origin);
            if (hero_tok && hero_tok->stop_requested()) {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                hero_lod_in_flight_ = false;
                return;
            }
            auto entry = std::make_shared<HeroLodMeshEntry>(build_hero_lod_mesh_entry(cur_origin, hero_around_mm));
            std::shared_ptr<HeroLodMeshEntry> prev_hero;
            std::lock_guard<std::mutex> lk(cache_mtx_);
            if ((hero_tok && hero_tok->stop_requested()) || entry->edit_epoch != hero_dispatch_ep) {
                hero_lod_in_flight_ = false;
                return;
            }
            prev_hero = std::move(ready_hero_lod_mesh_);
            ready_hero_lod_mesh_ = std::move(entry);
        });
    }

    // 2. Drive portal-aware prefetch (up to 6 chunks ahead along open portals & cached Gamma_G) via StreamDirector
    // (§7.4 #2)
    world::streaming::PrefetchQuery pq{};
    pq.origin_chunk = cur_origin;
    pq.vel_x_mps = vx_mps;
    pq.vel_y_mps = vy_mps;
    pq.vel_z_mps = vz_mps;
    pq.max_ahead_chunks = 6;
    pq.include_megachamber_lod1 = (max_shell >= 2);

    // The openings of a room never change. Those around the player are remembered until they are in another room.
    if (openings_around_ != cur_origin) {
        openings_.clear();
        openings_around_ = cur_origin;
    }
    auto portal_fn = [&](ChunkCoord3D c) -> world::streaming::PortalConnectivityMask {
        const std::int64_t gcx = c.x + macro_shift_.x * static_cast<std::int64_t>(kChunksPerMacroAxis);
        const std::int64_t gcy = c.y + macro_shift_.y * static_cast<std::int64_t>(kChunksPerMacroAxis);
        const std::int64_t gcz = c.z + macro_shift_.z * static_cast<std::int64_t>(kChunksPerMacroAxis);
        auto known = openings_.find({gcx, gcy, gcz});
        if (known == openings_.end()) {
            const auto open = [&](std::int64_t x, std::int64_t y, std::int64_t z, int axis) {
                return generation::speleogenesis::compute_shared_portal_3d(world_key_, x, y, z, axis).open;
            };
            known = openings_
                        .emplace(ChunkCoord3D{gcx, gcy, gcz},
                                 world::streaming::PortalConnectivityMask{
                                     open(gcx, gcy, gcz, 0), open(gcx + 1, gcy, gcz, 0), open(gcx, gcy, gcz, 1),
                                     open(gcx, gcy + 1, gcz, 1), open(gcx, gcy, gcz, 2), open(gcx, gcy, gcz + 1, 2)})
                        .first;
        }
        world::streaming::PortalConnectivityMask mask = known->second;
        constexpr std::int64_t kRegionsPerMacro = kRegionsPerMacroAxis;
        constexpr std::int64_t kChunksPerRegion = kRegionExtentMm / kChunkExtentMm;
        const generation::speleogenesis::RegionCoord reg{
            macro_shift_.x * kRegionsPerMacro + floor_div(c.x, kChunksPerRegion),
            macro_shift_.y * kRegionsPerMacro + floor_div(c.y, kChunksPerRegion),
            macro_shift_.z * kRegionsPerMacro + floor_div(c.z, kChunksPerRegion)};
        std::shared_ptr<const generation::speleogenesis::RegionCaveNetwork> net_ptr;
        std::shared_ptr<const generation::speleogenesis::ConnectivityGraphView> gg_ptr;
        {
            std::lock_guard<std::mutex> rlk(region_net_mtx_);
            std::uint32_t prof = 2u;
            if (auto pit = region_profile_cache_.find(reg);
                pit != region_profile_cache_.end() && pit->second.main_thread_visible) {
                prof = pit->second.profile;
            }
            if (auto nit = region_net_cache_.find({reg, prof});
                nit != region_net_cache_.end() && nit->second.main_thread_visible) {
                net_ptr = nit->second.net;
                gg_ptr = nit->second.gamma_g;
            }
        }
        if (net_ptr && gg_ptr) {
            const std::int64_t rcx = floor_mod(c.x, kChunksPerRegion);
            const std::int64_t rcy = floor_mod(c.y, kChunksPerRegion);
            const std::int64_t rcz = floor_mod(c.z, kChunksPerRegion);
            const Vec3Mm c_min{rcx * kChunkExtentMm, rcy * kChunkExtentMm, rcz * kChunkExtentMm};
            const Vec3Mm c_max{c_min.x + kChunkExtentMm, c_min.y + kChunkExtentMm, c_min.z + kChunkExtentMm};
            auto in_c = [&](Vec3Mm p) noexcept -> bool {
                return p.x >= c_min.x && p.x < c_max.x && p.y >= c_min.y && p.y < c_max.y && p.z >= c_min.z &&
                       p.z < c_max.z;
            };
            const double bmin[3] = {static_cast<double>(c_min.x), static_cast<double>(c_min.y),
                                    static_cast<double>(c_min.z)};
            const double bmax[3] = {static_cast<double>(c_max.x), static_cast<double>(c_max.y),
                                    static_cast<double>(c_max.z)};
            bool gamma_g_hit = false;
            const std::size_t nn = net_ptr->nodes.size();
            for (const auto& [ea, eb] : gg_ptr->edges) {
                if (ea >= nn || eb >= nn) continue;
                const Vec3Mm pa = net_ptr->nodes[ea].region_local_mm;
                const Vec3Mm pb = net_ptr->nodes[eb].region_local_mm;
                const bool a_in = in_c(pa);
                const bool b_in = in_c(pb);
                if (a_in || b_in) {
                    gamma_g_hit = true;
                    const Vec3Mm p_ext = a_in ? pb : pa;
                    if (p_ext.x < c_min.x) mask.west = true;
                    if (p_ext.x >= c_max.x) mask.east = true;
                    if (p_ext.y < c_min.y) mask.down = true;
                    if (p_ext.y >= c_max.y) mask.up = true;
                    if (p_ext.z < c_min.z) mask.north = true;
                    if (p_ext.z >= c_max.z) mask.south = true;
                } else {
                    const double p0[3] = {static_cast<double>(pa.x), static_cast<double>(pa.y),
                                          static_cast<double>(pa.z)};
                    const double p1[3] = {static_cast<double>(pb.x), static_cast<double>(pb.y),
                                          static_cast<double>(pb.z)};
                    double tmin = 0.0;
                    double tmax = 1.0;
                    int enter_face = -1;
                    int exit_face = -1;
                    bool overlaps = true;
                    for (int ax = 0; ax < 3; ++ax) {
                        const double d = p1[ax] - p0[ax];
                        if (d == 0.0) {
                            if (p0[ax] < bmin[ax] || p0[ax] >= bmax[ax]) {
                                overlaps = false;
                                break;
                            }
                        } else {
                            const double t_lo = (bmin[ax] - p0[ax]) / d;
                            const double t_hi = (bmax[ax] - p0[ax]) / d;
                            const bool pos = (d > 0.0);
                            const double t_enter = pos ? t_lo : t_hi;
                            const double t_exit = pos ? t_hi : t_lo;
                            const int f_enter = ax * 2 + (pos ? 0 : 1);
                            const int f_exit = ax * 2 + (pos ? 1 : 0);
                            if (t_enter > tmin) {
                                tmin = t_enter;
                                enter_face = f_enter;
                            }
                            if (t_exit < tmax) {
                                tmax = t_exit;
                                exit_face = f_exit;
                            }
                            if (tmin > tmax) {
                                overlaps = false;
                                break;
                            }
                        }
                    }
                    if (overlaps) {
                        gamma_g_hit = true;
                        auto open_face = [&](int f) noexcept {
                            if (f == 0)
                                mask.west = true;
                            else if (f == 1)
                                mask.east = true;
                            else if (f == 2)
                                mask.down = true;
                            else if (f == 3)
                                mask.up = true;
                            else if (f == 4)
                                mask.north = true;
                            else if (f == 5)
                                mask.south = true;
                        };
                        open_face(enter_face);
                        open_face(exit_face);
                    }
                }
            }
            if (gamma_g_hit) {
                prefetch_gamma_g_hits_.fetch_add(1u, std::memory_order_relaxed);
            }
        }
        return mask;
    };

    // Query velocity-path portals via boundary-keyed compute_shared_portal_3d (zero main-thread ChunkPlan stalls)
    const float spd = std::sqrt(vx_mps * vx_mps + vy_mps * vy_mps + vz_mps * vz_mps);
    std::map<ChunkCoord3D, world::streaming::PortalConnectivityMask> portal_snap;
    if (spd > 0.25f) {
        const float nx = vx_mps / spd, ny = vy_mps / spd, nz = vz_mps / spd;
        ChunkCoord3D cur = cur_origin;
        for (int s = 1; s <= 6; ++s) {
            const auto pm = portal_fn(cur);
            portal_snap[cur] = pm;
            const std::array<std::pair<ChunkCoord3D, std::pair<float, bool>>, 6> cands = {{
                {{cur.x - 1, cur.y, cur.z}, {-nx, pm.west}},
                {{cur.x + 1, cur.y, cur.z}, {nx, pm.east}},
                {{cur.x, cur.y - 1, cur.z}, {-ny, pm.down}},
                {{cur.x, cur.y + 1, cur.z}, {ny, pm.up}},
                {{cur.x, cur.y, cur.z - 1}, {-nz, pm.north}},
                {{cur.x, cur.y, cur.z + 1}, {nz, pm.south}},
            }};
            int best_i = -1;
            float best_dot = 0.20f;
            for (int ci = 0; ci < 6; ++ci) {
                if (cands[static_cast<std::size_t>(ci)].second.second &&
                    cands[static_cast<std::size_t>(ci)].second.first > best_dot) {
                    best_dot = cands[static_cast<std::size_t>(ci)].second.first;
                    best_i = ci;
                }
            }
            if (best_i < 0) break;
            cur = cands[static_cast<std::size_t>(best_i)].first;
        }
    }

    auto snap_portal_fn = [&](ChunkCoord3D c) -> world::streaming::PortalConnectivityMask {
        if (auto it = portal_snap.find(c); it != portal_snap.end()) return it->second;
        return portal_fn(c);
    };

    auto is_current_shell_mesh = [](const MeshKey& mk, std::int64_t r) noexcept -> bool {
        return (mk.lod == 0u && r <= 1) || (mk.lod == 1u && r == 2) || (mk.lod == 2u && r == 3);
    };

    if (synchronous_fill) {
        std::size_t active_lod0 = 0u;
        std::size_t active_lod1 = 0u;
        std::size_t active_lod2 = 0u;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            (void)director_.prefetch_portal_aware(pq, snap_portal_fn, max_shell >= 3);
            for (const auto& [mk, mptr] : meshes_) {
                if (!mptr) continue;
                const std::int64_t r = std::max({std::llabs(mk.c.x - cur_origin.x), std::llabs(mk.c.y - cur_origin.y),
                                                 std::llabs(mk.c.z - cur_origin.z)});
                const bool pin = (mk.lod == 0u && r <= 1);
                if (mk.lod == 0u) {
                    ++active_lod0;
                } else if (mk.lod == 1u && r == 2) {
                    ++active_lod1;
                } else if (mk.lod == 2u && r == 3) {
                    ++active_lod2;
                }
                if (is_current_shell_mesh(mk, r)) {
                    mptr->last_used_frame = fnum;
                    director_.mark_resident(mesh_stream_key(mk.c, mk.lod), mesh_entry_bytes(*mptr), pin);
                } else {
                    director_.set_pinned(mesh_stream_key(mk.c, mk.lod), false);
                }
            }
            for (const auto& entry : in_flight_) {
                const MeshKey& mk = entry.first;
                if (meshes_.count(mk)) continue;
                const std::int64_t r = std::max({std::llabs(mk.c.x - cur_origin.x), std::llabs(mk.c.y - cur_origin.y),
                                                 std::llabs(mk.c.z - cur_origin.z)});
                if (mk.lod == 0u) {
                    ++active_lod0;
                } else if (mk.lod == 1u && r == 2) {
                    ++active_lod1;
                } else if (mk.lod == 2u && r == 3) {
                    ++active_lod2;
                }
            }
        }

        struct MissingReq {
            MeshKey mk;
            int dy_abs;
            int dist2;
        };
        std::vector<MissingReq> missing;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (int dz_i = -max_shell; dz_i <= max_shell; ++dz_i) {
                for (int dy_i = -max_shell; dy_i <= max_shell; ++dy_i) {
                    for (int dx_i = -max_shell; dx_i <= max_shell; ++dx_i) {
                        const int r = std::max({std::abs(dx_i), std::abs(dy_i), std::abs(dz_i)});
                        const std::uint8_t req_lod = (r <= 1) ? 0u : ((r == 2) ? 1u : 2u);
                        const ChunkCoord3D c{cur_origin.x + dx_i, cur_origin.y + dy_i, cur_origin.z + dz_i};
                        const MeshKey mk{c, req_lod};
                        if (req_lod == 1u && meshes_.count(MeshKey{c, 0u})) continue;
                        if (req_lod == 2u && meshes_.count(MeshKey{c, 1u})) continue;
                        if (meshes_.find(mk) == meshes_.end() && !in_flight_.count(mk)) {
                            missing.push_back({mk, std::abs(dy_i), dx_i * dx_i + dy_i * dy_i + dz_i * dz_i});
                        }
                    }
                }
            }
        }
        std::sort(missing.begin(), missing.end(), [](const MissingReq& a, const MissingReq& b) {
            if (a.mk.lod != b.mk.lod) return a.mk.lod < b.mk.lod;
            return a.dist2 < b.dist2;
        });

        for (const auto& req : missing) {
            if (req.mk.lod == 0u) ++active_lod0;
        }

        std::vector<MeshKey> to_build;
        for (const auto& req : missing) {
            if (max_cached_meshes_ == 0u) break;
            bool fill_now = false;
            if (immediate_neighbors_only) {
                const std::int64_t manhattan = std::llabs(req.mk.c.x - cur_origin.x) +
                                               std::llabs(req.mk.c.y - cur_origin.y) +
                                               std::llabs(req.mk.c.z - cur_origin.z);
                fill_now = (req.mk.lod == 0u && manhattan <= 1);
            } else {
                const bool fill_lod1 =
                    (req.mk.lod == 1u) && ((max_cached_meshes_ >= 96u && req.dy_abs <= 1 && req.dist2 <= 8) ||
                                           (max_cached_meshes_ >= 64u && ((req.dy_abs == 0 && req.dist2 <= 8) ||
                                                                          (req.dy_abs == 1 && req.dist2 <= 5))) ||
                                           (max_cached_meshes_ >= 48u && req.dy_abs == 0 && req.dist2 <= 8));
                const bool fill_lod2 =
                    (req.mk.lod == 2u) &&
                    ((max_cached_meshes_ >= 96u && req.dy_abs == 0 && req.dist2 <= 10) ||
                     (max_cached_meshes_ >= 48u && max_cached_meshes_ < 96u && req.dy_abs == 0 && req.dist2 <= 9));
                fill_now = (req.mk.lod == 0u) || fill_lod1 || fill_lod2;
                if (!fill_now) continue;
                if (req.mk.lod == 1u) {
                    if (active_lod0 + active_lod1 >= max_cached_meshes_) continue;
                    ++active_lod1;
                } else if (req.mk.lod == 2u) {
                    if (active_lod0 + active_lod1 + active_lod2 >= max_cached_meshes_) continue;
                    ++active_lod2;
                }
            }
            if (fill_now) {
                to_build.push_back(req.mk);
            }
        }
        bool need_sync_hero = false;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            need_sync_hero = max_cached_meshes_ > 0u && !has_fine_patch_locked();
        }
        const std::size_t total_jobs = to_build.size() + (need_sync_hero ? 1u : 0u);
        if (total_jobs > 0u) {
            init_subject_templates();
            std::vector<std::shared_ptr<ChunkMeshEntry>> built_meshes(to_build.size());
            std::shared_ptr<HeroLodMeshEntry> built_hero;
            auto run_job = [&](std::size_t idx) {
                if (idx < to_build.size()) {
                    const MeshKey mk = to_build[idx];
                    built_meshes[idx] =
                        std::make_shared<ChunkMeshEntry>(build_chunk_mesh(mk.c.x, mk.c.y, mk.c.z, mk.lod));
                } else {
                    built_hero =
                        std::make_shared<HeroLodMeshEntry>(build_hero_lod_mesh_entry(cur_origin, hero_around_mm));
                }
            };
            if (!detail::g_in_async_job_dispatch && jobs_.worker_count() > 1u && total_jobs > 1u) {
                jobs_.parallel_for_deterministic(total_jobs, [&](std::size_t idx) {
                    ScopedAsyncJobFlag async_guard;
                    run_job(idx);
                });
            } else {
                for (std::size_t idx = 0u; idx < total_jobs; ++idx) {
                    run_job(idx);
                }
            }
            {
                std::lock_guard<std::mutex> rlk(region_net_mtx_);
                for (auto& [reg, pe] : region_profile_cache_) {
                    (void)reg;
                    pe.main_thread_visible = true;
                }
                for (auto& [key, ne] : region_net_cache_) {
                    (void)key;
                    ne.main_thread_visible = true;
                }
            }
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                for (std::size_t i = 0u; i < to_build.size(); ++i) {
                    if (!built_meshes[i]) continue;
                    const MeshKey mk = to_build[i];
                    const std::uint64_t cur_ep = chunk_self_epoch(chunk_edit_epoch_, mk.c);
                    if (built_meshes[i]->edit_epoch == cur_ep) {
                        const auto bytes = mesh_entry_bytes(*built_meshes[i]);
                        const bool pin = (mk.lod == 0u);
                        meshes_[mk] = std::move(built_meshes[i]);
                        director_.mark_resident(mesh_stream_key(mk.c, mk.lod), bytes, pin);
                    }
                }
                if (built_hero && built_hero->edit_epoch == chunk_self_epoch(chunk_edit_epoch_, cur_origin)) {
                    hero_lod_mesh_ = std::move(built_hero);
                }
                // Normalize plan access sequence & StreamDirector residency in deterministic
                // to_build + 3x3x3 neighbor order after parallel_for_deterministic workers ran
                // under ScopedAsyncJobFlag (which skipped director_.mark_resident).
                for (const MeshKey& mk : to_build) {
                    for (std::int64_t dz = -1; dz <= 1; ++dz) {
                        for (std::int64_t dy = -1; dy <= 1; ++dy) {
                            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                                const ChunkCoord3D nc{mk.c.x + dx, mk.c.y + dy, mk.c.z + dz};
                                if (auto pit = plans_.find(nc); pit != plans_.end() && pit->second.plan) {
                                    pit->second.last_access_seq = ++plan_access_seq_;
                                    const world::streaming::StreamItemKey plan_skey{
                                        world::streaming::StreamableKind::ChunkPlan, StableId{}, nc, 0u};
                                    const auto pst = director_.state_of(plan_skey);
                                    if (pst != world::streaming::StreamState::Loading &&
                                        pst != world::streaming::StreamState::ReadyToCommit) {
                                        const std::int64_t r =
                                            std::max({std::llabs(nc.x - cur_origin.x), std::llabs(nc.y - cur_origin.y),
                                                      std::llabs(nc.z - cur_origin.z)});
                                        director_.mark_resident(plan_skey, sizeof(ChunkPlan), r <= 1);
                                    }
                                }
                            }
                        }
                    }
                }
                flush_pending_spawns_locked(true);
            }
        }
    } else {
        // Async real-time path: StreamDirector owns every request, batch pop, and eviction!
        std::vector<ChunkCoord3D> plans_to_warm;
        std::vector<std::pair<MeshKey, std::uint64_t>> meshes_to_dispatch;
        std::shared_ptr<CancellationToken> tok;

        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            tok = cancel_token_;
            (void)director_.prefetch_portal_aware(pq, snap_portal_fn, max_shell >= 3);

            std::size_t active_lod0 = 0u;
            std::size_t active_lod1 = 0u;
            std::size_t active_lod2 = 0u;

            // Pin ONLY the inner 3x3x3 cube, LOD0 and what stands in for it; outer LOD1/LOD2 stay non-pinned for LRU
            // ordering (§7.4 #1)
            for (const auto& [mk, mptr] : meshes_) {
                if (!mptr) continue;
                const std::int64_t r = std::max({std::llabs(mk.c.x - cur_origin.x), std::llabs(mk.c.y - cur_origin.y),
                                                 std::llabs(mk.c.z - cur_origin.z)});
                const bool in_use = in_use_locked(mk);
                if (in_use) {
                    mptr->last_used_frame = fnum;
                    ++(mk.lod == 0u ? active_lod0 : (mk.lod == 1u ? active_lod1 : active_lod2));
                }
                if (is_current_shell_mesh(mk, r)) mesh_last_request_frame_[mk] = fnum;
                const auto skey = mesh_stream_key(mk.c, mk.lod);
                director_.set_pinned(skey, r <= 1 && (mk.lod == 0u || in_use));
                if (in_use) director_.touch(skey);
            }
            for (const auto& entry : in_flight_) {
                const MeshKey& mk = entry.first;
                if (meshes_.count(mk)) continue;
                const std::int64_t r = std::max({std::llabs(mk.c.x - cur_origin.x), std::llabs(mk.c.y - cur_origin.y),
                                                 std::llabs(mk.c.z - cur_origin.z)});
                if (is_current_shell_mesh(mk, r)) {
                    mesh_last_request_frame_[mk] = fnum;
                }
                if (mk.lod == 0u) {
                    ++active_lod0;
                } else if (mk.lod == 1u && r == 2) {
                    ++active_lod1;
                } else if (mk.lod == 2u && r == 3) {
                    ++active_lod2;
                }
            }

            // Pop queued work from StreamDirector: missing plans & meshes dispatch off main thread
            // When every place is taken, far rock in view gets one of rock that is out of view, and the middle level
            // one of the far level.
            int rooms_to_make = 2;
            std::array<bool, 3> all_seen{}; // By level: no mesh can go for one of it in this step
            const auto no_place_for = [&](const world::streaming::StreamItemKey& sk) {
                if (active_lod0 + active_lod1 + active_lod2 < max_cached_meshes_) return false;
                if (rooms_to_make > 0 && !all_seen[sk.lod] && director_.in_view(sk.chunk)) {
                    if (make_room_for_locked(sk.kind)) {
                        --rooms_to_make;
                        return false;
                    }
                    all_seen[sk.lod] = true;
                }
                return sk.lod != 1u || !director_.in_view(sk.chunk) || active_lod0 + active_lod1 >= max_cached_meshes_;
            };
            for (int iter = 0; iter < 6 && meshes_to_dispatch.size() < 12u; ++iter) {
                const std::size_t rem_meshes = 12u - meshes_to_dispatch.size();
                const auto popped = director_.pop_queued(rem_meshes);
                if (popped.empty()) break;
                for (const auto& sk : popped) {
                    if (sk.kind == world::streaming::StreamableKind::ChunkPlan) {
                        if (plans_.count(sk.chunk)) {
                            director_.mark_ready_to_commit(sk, sizeof(ChunkPlan));
                        } else if (!in_flight_plans_.count(sk.chunk)) {
                            in_flight_plans_.insert(sk.chunk);
                            plans_to_warm.push_back(sk.chunk);
                        }
                    } else if (sk.kind == world::streaming::StreamableKind::ChunkMeshLod0 ||
                               sk.kind == world::streaming::StreamableKind::ChunkMeshLod1 ||
                               sk.kind == world::streaming::StreamableKind::ChunkMeshLod2) {
                        if (max_cached_meshes_ == 0u) {
                            director_.invalidate(sk);
                            continue;
                        }
                        const MeshKey mk{sk.chunk, sk.lod};
                        const std::uint64_t cur_ep = chunk_self_epoch(chunk_edit_epoch_, mk.c);
                        const auto if_it = in_flight_.find(mk);
                        const bool already_any_in_flight = (if_it != in_flight_.end());
                        const bool cur_in_flight = (already_any_in_flight && if_it->second.latest_epoch == cur_ep);
                        if (meshes_.count(mk)) {
                            mesh_last_request_frame_[mk] = fnum;
                            director_.mark_ready_to_commit(sk, mesh_entry_bytes(*meshes_[mk]));
                        } else if (!cur_in_flight) {
                            if (mk.lod == 1u &&
                                (meshes_.count(MeshKey{mk.c, 0u}) || in_flight_.count(MeshKey{mk.c, 0u}))) {
                                director_.invalidate(sk);
                                continue;
                            }
                            if (mk.lod == 2u &&
                                (meshes_.count(MeshKey{mk.c, 1u}) || in_flight_.count(MeshKey{mk.c, 1u}))) {
                                director_.invalidate(sk);
                                continue;
                            }
                            if (!already_any_in_flight) {
                                if (mk.lod > 0u && no_place_for(sk)) {
                                    director_.invalidate(sk);
                                    continue;
                                }
                                if (mk.lod == 0u) {
                                    ++active_lod0;
                                } else if (mk.lod == 1u) {
                                    ++active_lod1;
                                } else {
                                    ++active_lod2;
                                }
                            }
                            auto& ifs = in_flight_[mk];
                            ++ifs.active_jobs;
                            ifs.latest_epoch = cur_ep;
                            mesh_last_request_frame_[mk] = fnum;
                            meshes_to_dispatch.emplace_back(mk, cur_ep);
                        }
                    }
                }
            }
            (void)director_.commit_barrier();
        }

        for (const auto& pc : plans_to_warm) {
            jobs_.enqueue([this, pc, tok]() {
                ScopedAsyncJobFlag async_guard;
                maybe_delay_async_worker(pc);
                if (tok && tok->stop_requested()) {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    in_flight_plans_.erase(pc);
                    return;
                }
                (void)ensure_plan(pc.x, pc.y, pc.z);
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (tok && tok->stop_requested()) {
                    in_flight_plans_.erase(pc);
                    return;
                }
                ready_plan_queue_.push_back(pc);
            });
        }

        for (const auto& [mk, dispatch_ep] : meshes_to_dispatch) {
            jobs_.enqueue([this, mk, dispatch_ep, tok]() {
                ScopedAsyncJobFlag async_guard;
                maybe_delay_async_worker(mk.c);
                if (tok && tok->stop_requested()) {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    release_in_flight_mesh_locked(mk);
                    return;
                }
                auto entry = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(mk.c.x, mk.c.y, mk.c.z, mk.lod));
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if ((tok && tok->stop_requested()) || entry->edit_epoch != dispatch_ep) {
                    release_in_flight_mesh_locked(mk);
                    return;
                }
                ready_queue_.push_back(std::move(entry));
            });
        }
    }

    // 3. Enforce per-tier residency budgets via unified StreamDirector + LRU eviction
    {
        std::vector<std::shared_ptr<ChunkMeshEntry>> retired_meshes;
        std::vector<std::shared_ptr<const ChunkPlan>> retired_plans;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        evict_lru_locked(&retired_meshes, &retired_plans);
    }
    pack_far_edits();

    return reb.rebased;
}

void InfiniteWorldStreamer::flush_streaming() {
    jobs_.wait_idle();
    bool build_hero_sync = false;
    ChunkCoord3D hero_origin{};
    std::optional<Vec3Mm> hero_around_mm;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        in_flight_.clear();
        in_flight_plans_.clear();
        in_flight_terrain_accels_.clear();
        in_flight_dcal_prebakes_.clear();
        hero_lod_in_flight_ = false;
        for (const auto& pc : ready_plan_queue_) {
            const auto skey =
                world::streaming::StreamItemKey{world::streaming::StreamableKind::ChunkPlan, StableId{}, pc, 0u};
            const std::int64_t r = std::max({std::llabs(pc.x - origin_chunk_.x), std::llabs(pc.y - origin_chunk_.y),
                                             std::llabs(pc.z - origin_chunk_.z)});
            if (director_.state_of(skey) == world::streaming::StreamState::Loading) {
                director_.mark_ready_to_commit(skey, sizeof(ChunkPlan));
                director_.set_pinned(skey, r <= 1);
            } else {
                director_.mark_resident(skey, sizeof(ChunkPlan), r <= 1);
            }
        }
        ready_plan_queue_.clear();
        for (auto& m : ready_queue_) {
            const MeshKey mk{m->coord, m->lod};
            const std::uint64_t cur_ep = chunk_self_epoch(chunk_edit_epoch_, m->coord);
            if (m->edit_epoch == cur_ep) {
                if (auto req_it = mesh_last_request_frame_.find(mk); req_it != mesh_last_request_frame_.end()) {
                    m->last_used_frame = req_it->second;
                }
                const auto skey = mesh_stream_key(m->coord, m->lod);
                const auto bytes = mesh_entry_bytes(*m);
                const std::int64_t r =
                    std::max({std::llabs(m->coord.x - origin_chunk_.x), std::llabs(m->coord.y - origin_chunk_.y),
                              std::llabs(m->coord.z - origin_chunk_.z)});
                meshes_[mk] = std::move(m);
                if (director_.state_of(skey) == world::streaming::StreamState::Loading) {
                    director_.mark_ready_to_commit(skey, bytes);
                    director_.set_pinned(skey, skey.lod == 0u && r <= 1);
                } else {
                    director_.mark_resident(skey, bytes, skey.lod == 0u && r <= 1);
                }
            } else if (!meshes_.count(mk) && !in_flight_.count(mk)) {
                director_.invalidate(mesh_stream_key(mk.c, mk.lod));
            }
        }
        ready_queue_.clear();
        if (ready_hero_lod_mesh_) {
            const std::uint64_t h_ep = chunk_self_epoch(chunk_edit_epoch_, ready_hero_lod_mesh_->coord);
            if (ready_hero_lod_mesh_->coord == origin_chunk_ && ready_hero_lod_mesh_->edit_epoch == h_ep) {
                hero_lod_mesh_ = std::move(ready_hero_lod_mesh_);
            }
            ready_hero_lod_mesh_.reset();
        }
        if (max_cached_meshes_ > 0u && hero_lod_desired_ && !has_fine_patch_locked()) {
            build_hero_sync = true;
            hero_origin = origin_chunk_;
            hero_around_mm = changed_around_mm_;
        }
    }
    if (build_hero_sync) {
        auto h_entry = std::make_shared<HeroLodMeshEntry>(build_hero_lod_mesh_entry(hero_origin, hero_around_mm));
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (origin_chunk_ == hero_origin && h_entry->edit_epoch == chunk_self_epoch(chunk_edit_epoch_, hero_origin)) {
            hero_lod_mesh_ = std::move(h_entry);
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    (void)director_.commit_barrier();
    reconcile_spawn_window_locked();
    evict_lru_locked();
}

void InfiniteWorldStreamer::teleport_to_chunk(std::int64_t cx, std::int64_t cy, std::int64_t cz, float& lx_m,
                                              float& ly_m, float& lz_m, bool synchronous_fill,
                                              bool immediate_neighbors_only) {
    flush_streaming();
    in_async_frame_loop_.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        origin_chunk_ = ChunkCoord3D{cx, cy, cz};
        evict_distant_entities_locked();
    }
    light_shares_.clear();
    const auto p = ensure_plan(cx, cy, cz);
    {
        // Flush pending chunk spawns BEFORE computing spawn clearance so eval_collision_sdf_mm
        // includes spawned solid entities (minecarts, NPCs, predators, sluice wheels, hoists)
        // and physics props (supply crates, spall boulders).
        std::lock_guard<std::mutex> lk(cache_mtx_);
        flush_pending_spawns_locked(true);
    }

    const ChunkCoord3D dest_c{cx, cy, cz};
    std::vector<std::pair<float, float>> predator_xz;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& e : population().inhabitants) {
            if (e.active && e.kind == InteractiveKind::HostilePredator && e.home_chunk == dest_c) {
                predator_xz.emplace_back(static_cast<float>(e.pos_mm.x - dest_c.x * kChunkExtentMm) * 0.001f,
                                         static_cast<float>(e.pos_mm.z - dest_c.z * kChunkExtentMm) * 0.001f);
            }
        }
    }

    auto near_shaft = [&](float tx, float tz) noexcept -> bool {
        if (!p->portal_down) return false;
        const float dx = tx - p->down_shaft_lx;
        const float dz = tz - p->down_shaft_lz;
        return (dx * dx + dz * dz) < (p->down_shaft_r + 2.4f) * (p->down_shaft_r + 2.4f);
    };
    auto near_predator = [&](float tx, float tz) noexcept -> bool {
        for (const auto& [px, pz] : predator_xz) {
            const float dx = tx - px;
            const float dz = tz - pz;
            if (dx * dx + dz * dz < 1.25f * 1.25f) return true;
        }
        return false;
    };
    auto has_standing_clearance = [&](float tx, float gy, float tz, std::int64_t min_clear_mm) -> bool {
        bool near_ladder = false;
        const std::int64_t d_sup = eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, gy - 0.12f, tz));
        if (d_sup > 50LL) return false;
        // On a flat horizontal floor (D(y) = y - gy), gy + 0.35 m is at most 350 mm from the floor itself,
        // so cap the shin check at 280 mm while enforcing full min_clear_mm at torso/chest/head height.
        const std::int64_t low_clear_mm = std::min<std::int64_t>(min_clear_mm, 280LL);
        const std::int64_t d_low =
            eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, gy + 0.35f, tz), nullptr, &near_ladder);
        if (near_ladder || d_low < low_clear_mm) return false;
        const std::int64_t d_mid =
            eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, gy + 0.90f, tz), nullptr, &near_ladder);
        if (near_ladder || d_mid < min_clear_mm) return false;
        const std::int64_t d_chest =
            eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, gy + 1.45f, tz), nullptr, &near_ladder);
        if (near_ladder || d_chest < min_clear_mm) return false;
        const std::int64_t d_head =
            eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, gy + 1.72f, tz), nullptr, &near_ladder);
        return !near_ladder && d_head >= min_clear_mm;
    };

    // Scan downward in coarse 0.20 m steps requiring a genuine air -> solid (prev_d > 0 && cur_d <= 0)
    // transition, then refine with 0.05 m substeps so low ceilings, overhangs, and stalactites are NEVER
    // mistaken for walkable floors.
    const bool as_drawn = generator() >= config::WorldGenerator::V370;
    auto find_valid_ground_y = [&](float tx, float tz, std::int64_t min_clear_mm, bool allow_water,
                                   float& out_gy) -> bool {
        const float y_top = std::min(kChunkM - 2.4f, p->floor_ly + 5.2f);
        const float y_bot = std::max(1.5f, p->floor_ly - 3.6f);
        const float eff_wy = p->has_water ? effective_chunk_water_ly(*p) : -10000.0f;
        constexpr float kCoarseStep = 0.20f;
        constexpr float kFineStep = 0.05f;
        const int n_steps = std::max(1, static_cast<int>(std::ceil((y_top - y_bot) / kCoarseStep)));
        float prev_y = y_top;
        std::int64_t prev_d = eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, y_top, tz));
        for (int step = 1; step <= n_steps; ++step) {
            const float y_cur = std::max(y_bot, y_top - static_cast<float>(step) * kCoarseStep);
            const std::int64_t cur_d = eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, y_cur, tz));
            if (prev_d > 0LL && cur_d <= 0LL) {
                float ref_prev_y = prev_y;
                std::int64_t ref_prev_d = prev_d;
                float cand_gy = y_cur;
                for (int sub = 1; sub <= 4; ++sub) {
                    const float ry = std::max(y_cur, prev_y - static_cast<float>(sub) * kFineStep);
                    const std::int64_t rd = eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, ry, tz));
                    if (ref_prev_d > 0LL && rd <= 0LL) {
                        const float span = static_cast<float>(ref_prev_d - rd);
                        const float frac = (span > 0.0f) ? (static_cast<float>(-rd) / span) : 0.5f;
                        cand_gy = ry + frac * (ref_prev_y - ry);
                        break;
                    }
                    ref_prev_y = ry;
                    ref_prev_d = rd;
                }
                if (!allow_water && p->has_water && cand_gy < eff_wy - 0.12f) {
                    prev_y = y_cur;
                    prev_d = cur_d;
                    continue;
                }
                // Nobody is put on a beam or on a roof.
                const bool on_top =
                    as_drawn && cand_gy > p->floor_ly + 1.0f &&
                    eval_world_sdf_global_mm(chunk_local_f_to_mm(dest_c, tx, cand_gy - 0.12f, tz)) > 0.0f;
                if (!on_top && has_standing_clearance(tx, cand_gy, tz, min_clear_mm)) {
                    out_gy = cand_gy;
                    return true;
                }
            }
            prev_y = y_cur;
            prev_d = cur_d;
        }
        if (allow_water && p->has_water) {
            const float water_gy = eff_wy - 0.35f;
            const std::int64_t low_clear_mm = std::min<std::int64_t>(min_clear_mm, 280LL);
            bool near_ladder = false;
            const std::int64_t d_low =
                eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, water_gy + 0.35f, tz), nullptr, &near_ladder);
            const std::int64_t d_mid =
                eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, water_gy + 0.90f, tz), nullptr, &near_ladder);
            const std::int64_t d_head =
                eval_collision_sdf_mm(chunk_local_f_to_mm(dest_c, tx, water_gy + 1.72f, tz), nullptr, &near_ladder);
            if (!near_ladder && d_low >= low_clear_mm && d_mid >= min_clear_mm && d_head >= min_clear_mm) {
                out_gy = water_gy;
                return true;
            }
        }
        return false;
    };

    static constexpr std::array<std::pair<float, float>, 13> kTeleportOffsets = {{
        {0.0f, 0.0f},
        {0.0f, -2.0f},
        {0.0f, 2.0f},
        {-2.0f, 0.0f},
        {2.0f, 0.0f},
        {-4.2f, 0.0f},
        {4.2f, 0.0f},
        {0.0f, -4.2f},
        {0.0f, 4.2f},
        {-4.2f, -4.2f},
        {4.2f, -4.2f},
        {-4.2f, 4.2f},
        {4.2f, 4.2f},
    }};
    std::vector<std::pair<float, float>> grid_candidates;
    auto ensure_grid_candidates = [&]() {
        if (!grid_candidates.empty()) return;
        for (float gz = 5.0f; gz <= kChunkM - 5.0f; gz += 2.0f) {
            for (float gx = 5.0f; gx <= kChunkM - 5.0f; gx += 2.0f) {
                grid_candidates.emplace_back(gx, gz);
            }
        }
        std::sort(grid_candidates.begin(), grid_candidates.end(), [&](const auto& a, const auto& b) {
            const float dax = a.first - p->hub_lx, daz = a.second - p->hub_lz;
            const float dbx = b.first - p->hub_lx, dbz = b.second - p->hub_lz;
            const float da = dax * dax + daz * daz;
            const float db = dbx * dbx + dbz * dbz;
            if (da != db) return da < db;
            if (a.first != b.first) return a.first < b.first;
            return a.second < b.second;
        });
    };

    auto pick_safe_spawn = [&](float& out_lx, float& out_gy, float& out_lz) -> bool {
        struct SearchPass {
            std::int64_t min_clear_mm;
            bool allow_water;
            bool avoid_predators;
        };
        static constexpr std::array<SearchPass, 4> kPasses = {{
            {360LL, false, true},
            {360LL, true, true},
            {280LL, true, false},
            {180LL, true, false},
        }};
        // First try hub-local offsets across preferred passes (dry, then shallow water) so players stay near
        // the designed chamber hub instead of drifting to a remote corner wall on flooded/river hubs.
        for (std::size_t pi = 0; pi < 2u; ++pi) {
            const auto& pass = kPasses[pi];
            for (const auto& [ox, oz] : kTeleportOffsets) {
                const float cand_x = std::clamp(p->hub_lx + ox, 5.0f, kChunkM - 5.0f);
                const float cand_z = std::clamp(p->hub_lz + oz, 5.0f, kChunkM - 5.0f);
                if (near_shaft(cand_x, cand_z)) continue;
                if (pass.avoid_predators && near_predator(cand_x, cand_z)) continue;
                float cand_gy = 0.0f;
                if (find_valid_ground_y(cand_x, cand_z, pass.min_clear_mm, pass.allow_water, cand_gy)) {
                    out_lx = cand_x;
                    out_gy = cand_gy;
                    out_lz = cand_z;
                    return true;
                }
            }
        }
        // If no hub-local offset is clear, fall back to concentric grid search across all 4 passes.
        for (std::size_t pi = 0; pi < kPasses.size(); ++pi) {
            const auto& pass = kPasses[pi];
            if (pi >= 2u) {
                for (const auto& [ox, oz] : kTeleportOffsets) {
                    const float cand_x = std::clamp(p->hub_lx + ox, 5.0f, kChunkM - 5.0f);
                    const float cand_z = std::clamp(p->hub_lz + oz, 5.0f, kChunkM - 5.0f);
                    if (near_shaft(cand_x, cand_z)) continue;
                    if (pass.avoid_predators && near_predator(cand_x, cand_z)) continue;
                    float cand_gy = 0.0f;
                    if (find_valid_ground_y(cand_x, cand_z, pass.min_clear_mm, pass.allow_water, cand_gy)) {
                        out_lx = cand_x;
                        out_gy = cand_gy;
                        out_lz = cand_z;
                        return true;
                    }
                }
            }
            ensure_grid_candidates();
            for (const auto& [cand_x, cand_z] : grid_candidates) {
                if (near_shaft(cand_x, cand_z)) continue;
                if (pass.avoid_predators && near_predator(cand_x, cand_z)) continue;
                float cand_gy = 0.0f;
                if (find_valid_ground_y(cand_x, cand_z, pass.min_clear_mm, pass.allow_water, cand_gy)) {
                    out_lx = cand_x;
                    out_gy = cand_gy;
                    out_lz = cand_z;
                    return true;
                }
            }
        }
        return false;
    };

    float best_lx = p->hub_lx;
    float best_lz = p->hub_lz;
    float ground_y = p->floor_ly;
    (void)pick_safe_spawn(best_lx, ground_y, best_lz);

    lx_m = best_lx;
    lz_m = best_lz;
    ly_m = ground_y + 1.68f;
    const Vec3Mm teleport_feet_mm = chunk_local_f_to_mm(dest_c, lx_m, ground_y, lz_m);
    auth_char_body_.pos = QuantizedWorldPoint{teleport_feet_mm.x, teleport_feet_mm.y, teleport_feet_mm.z};
    auth_char_body_.vel_mm_s = Vec3Mm{};
    auth_char_body_.eye_offset_mm = 1'680;
    auth_char_body_.grounded = true;
    auth_char_body_.mode = physics::LocomotionMode::Stand;
    auth_body_synced_ = false;
    update_player(lx_m, ly_m, lz_m, 0.0f, 0.0f, 0.0f, synchronous_fill, immediate_neighbors_only);

    // Post-update re-check: if newly flushed neighbor entities overlapped the chosen spawn, re-pick once.
    {
        predator_xz.clear();
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const auto& e : population().inhabitants) {
                if (e.active && e.kind == InteractiveKind::HostilePredator && e.home_chunk == dest_c) {
                    predator_xz.emplace_back(static_cast<float>(e.pos_mm.x - dest_c.x * kChunkExtentMm) * 0.001f,
                                             static_cast<float>(e.pos_mm.z - dest_c.z * kChunkExtentMm) * 0.001f);
                }
            }
        }
        if (!has_standing_clearance(lx_m, ground_y, lz_m, 280LL)) {
            if (pick_safe_spawn(best_lx, ground_y, best_lz)) {
                lx_m = best_lx;
                lz_m = best_lz;
                ly_m = ground_y + 1.68f;
                const Vec3Mm fixed_feet_mm = chunk_local_f_to_mm(dest_c, lx_m, ground_y, lz_m);
                auth_char_body_.pos = QuantizedWorldPoint{fixed_feet_mm.x, fixed_feet_mm.y, fixed_feet_mm.z};
                auth_char_body_.grounded = true;
                auth_char_body_.mode = physics::LocomotionMode::Stand;
                auth_body_synced_ = false;
            }
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    assign_levels_locked(chunk_local_f_to_mm(origin_chunk_, lx_m, ly_m, lz_m));
}

void InfiniteWorldStreamer::shift_macro(std::int64_t dmx, std::int64_t dmy, std::int64_t dmz, bool preserve_state) {
    if (dmx == 0 && dmy == 0 && dmz == 0) return;
    if (cancel_token_) cancel_token_->request_stop();
    forget_walk_tiles();
    jobs_.wait_idle();
    cancel_token_ = std::make_shared<CancellationToken>();
    macro_shift_.x += dmx;
    macro_shift_.y += dmy;
    macro_shift_.z += dmz;

    const std::int64_t dx_mm = dmx * kMacroExtentMm;
    const std::int64_t dy_mm = dmy * kMacroExtentMm;
    const std::int64_t dz_mm = dmz * kMacroExtentMm;
    std::int64_t neg_dx_mm = 0, neg_dy_mm = 0, neg_dz_mm = 0;
    const bool neg_ok = !preserve_state || (checked_neg(dx_mm, &neg_dx_mm) && checked_neg(dy_mm, &neg_dy_mm) &&
                                            checked_neg(dz_mm, &neg_dz_mm));

    if (preserve_state && neg_ok) {
        std::vector<LiveClusterEntry> pending_bake;
        {
            std::lock_guard<std::mutex> flk(fracture_mtx_);
            pending_bake.swap(active_fracture_debris_);
        }
        const WorldTime bake_tick = attached_world_ ? attached_world_->Omega.now : WorldTime{};
        for (auto& entry : pending_bake) {
            if (!entry.debris) continue;
            const auto talus_ed = entry.debris->build_conserved_talus_edit(bake_tick, 0u);
            const Vec3Mm talus_world_mm{entry.chunk.x * kChunkExtentMm + talus_ed.local_center_mm.x,
                                        entry.chunk.y * kChunkExtentMm + talus_ed.local_center_mm.y,
                                        entry.chunk.z * kChunkExtentMm + talus_ed.local_center_mm.z};
            const std::int64_t ev_vol = entry.debris->baked_volume_mm3 > 0LL
                                            ? entry.debris->baked_volume_mm3
                                            : entry.debris->fracture.shard_volume_sum_mm3;
            {
                std::lock_guard<std::mutex> flk(fracture_mtx_);
                ++baked_talus_count_;
                last_baked_talus_volume_mm3_ = ev_vol;
                last_baked_talus_radius_mm_ = talus_ed.radius_mm;
            }
            commit_baked_talus_to_world(entry.chunk, entry.collapse_id, talus_ed, talus_world_mm, entry.cluster_id,
                                        false);
        }
    } else {
        std::lock_guard<std::mutex> flk(fracture_mtx_);
        active_fracture_debris_.clear();
        if (!preserve_state) {
            baked_talus_count_ = 0u;
            last_baked_talus_volume_mm3_ = 0LL;
            last_baked_talus_radius_mm_ = 0;
        }
    }
    {
        std::lock_guard<std::mutex> tlk(terrain_accel_mtx_);
        terrain_accel_cache_.clear();
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    in_flight_.clear();
    in_flight_plans_.clear();
    in_flight_terrain_accels_.clear();
    in_flight_dcal_prebakes_.clear();
    dcal_due_tick_.clear();
    prebaked_dcal_.clear();
    ready_queue_.clear();
    ready_plan_queue_.clear();
    hero_lod_mesh_.reset();
    ready_hero_lod_mesh_.reset();
    hero_lod_in_flight_ = false;
    hero_lod_desired_ = false;
    director_.clear();
    outdated_meshes_.clear();
    pending_gpu_clear_all_ = true;
    pending_gpu_evictions_.clear();

    if (!preserve_state) {
        plans_.clear();
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
        meshes_.clear();
        mesh_last_request_frame_.clear();
        spawned_entity_chunks_.clear();
        pending_spawn_chunks_.clear();
        rooms_due_.clear();
        chunk_edit_epoch_.clear();
        sound_rooms_.clear();
        has_cached_sound_net_ = false;
        cached_sound_net_key_.clear();
        sparse_edits_.clear();
        packed_edits_.clear();
        certified_volumes_.clear();
        gate_open_states_.clear();
        gates_moving_.clear();
        sluice_water_deltas_.clear();
        sluice_target_deltas_.clear();
        sluice_built_deltas_.clear();
        chunk_excavations_.clear();
        chunk_shoring_count_.clear();
        chunk_collapsed_.clear();
        // What the world keeps of them belongs to the province where the player comes to
        population().inhabitants.clear();
        population().things.clear();
        if (attached_world_ == nullptr) population() = {};
        shoring_posts_.clear();
        spark_particles_.clear();
        projectiles_.clear();
        chalk_blazes_.clear();
        guideline_anchors_.clear();
        explored_nodes_.clear();
        has_breadcrumb_ = false;
        beacon_active_ = false;
        beacon_path_mm_.clear();
        beacon_path_length_m_ = 0.0f;
        return;
    }

    // Preserve all active world state across seamless 1,073.74 km MacroCoord province transition (AP1-A2, AP2-D25)
    const std::int64_t dcx = dmx * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t dcy = dmy * static_cast<std::int64_t>(kChunksPerMacroAxis);
    const std::int64_t dcz = dmz * static_cast<std::int64_t>(kChunksPerMacroAxis);
    if (!neg_ok) {
        return;
    }

    auto shift_c = [&](ChunkCoord3D c) noexcept -> ChunkCoord3D {
        return ChunkCoord3D{c.x - dcx, c.y - dcy, c.z - dcz};
    };
    auto shift_mm = [&](Vec3Mm p) noexcept -> Vec3Mm {
        return Vec3Mm{p.x + neg_dx_mm, p.y + neg_dy_mm, p.z + neg_dz_mm};
    };

    origin_chunk_ = shift_c(origin_chunk_);

    {
        std::map<ChunkCoord3D, PlanCacheSlot> next_plans;
        for (const auto& [k, v] : plans_) {
            if (!v.plan) continue;
            auto copy = std::make_shared<ChunkPlan>(*v.plan);
            const ChunkCoord3D shifted_c = shift_c(k);
            copy->coord = shifted_c;
            copy->macro_shift = macro_shift_;
            next_plans[shifted_c] = PlanCacheSlot{std::move(copy), v.last_used_frame, v.last_access_seq};
        }
        plans_ = std::move(next_plans);
        plan_state_epoch_.fetch_add(1u, std::memory_order_release);
    }
    {
        std::map<MeshKey, std::shared_ptr<ChunkMeshEntry>> next_meshes;
        for (const auto& [k, v] : meshes_) {
            if (!v) continue;
            auto copy = std::make_shared<ChunkMeshEntry>(*v);
            copy->coord = shift_c(k.c);
            const MeshKey nk{copy->coord, k.lod};
            director_.mark_resident(mesh_stream_key(nk.c, nk.lod), mesh_entry_bytes(*copy), nk.lod == 0u);
            next_meshes[nk] = std::move(copy);
        }
        meshes_ = std::move(next_meshes);
    }

    auto shift_chunk_map = [&](auto& mp) {
        std::decay_t<decltype(mp)> nxt;
        for (auto& [k, v] : mp) {
            nxt[shift_c(k)] = std::move(v);
        }
        mp = std::move(nxt);
    };
    shift_chunk_map(spawned_entity_chunks_);
    shift_chunk_map(gate_open_states_);
    shift_chunk_map(gates_moving_);
    shift_chunk_map(sluice_water_deltas_);
    shift_chunk_map(sluice_target_deltas_);
    shift_chunk_map(sluice_built_deltas_);
    shift_chunk_map(chunk_excavations_);
    shift_chunk_map(chunk_shoring_count_);
    shift_chunk_map(chunk_collapsed_);
    shift_chunk_map(sparse_edits_);
    shift_chunk_map(packed_edits_);
    shift_chunk_map(certified_volumes_);
    shift_chunk_map(chunk_edit_epoch_);
    shift_chunk_map(sound_rooms_);
    has_cached_sound_net_ = false;
    cached_sound_net_key_.clear();
    shift_chunk_map(applied_dcal_counts_);
    auth_char_body_.pos.x_mm -= dx_mm;
    auth_char_body_.pos.y_mm -= dy_mm;
    auth_char_body_.pos.z_mm -= dz_mm;
    last_synced_auth_feet_mm_ = shift_mm(last_synced_auth_feet_mm_);

    {
        std::set<ChunkCoord3D> nxt;
        for (const auto& c : pending_spawn_chunks_)
            nxt.insert(shift_c(c));
        pending_spawn_chunks_ = std::move(nxt);
        shift_chunk_map(rooms_due_);
    }
    {
        std::set<ChunkCoord3D> nxt;
        for (const auto& c : synced_speleothem_chunks_)
            nxt.insert(shift_c(c));
        synced_speleothem_chunks_ = std::move(nxt);
    }
    levels_to_come_.clear();
    shift_chunk_map(population().away); // The places in it count from the corner of their room
    for (auto& e : population().inhabitants) {
        e.home_chunk = shift_c(e.home_chunk);
        e.pos_mm = shift_mm(e.pos_mm);
        e.base_mm = shift_mm(e.base_mm);
        for (Vec3Mm* p : {&e.last_target_mm, &e.scent_goal_mm, &e.last_seen_feet_mm, &e.nav_goal_mm, &e.nav_from_mm})
            if (!(*p == Vec3Mm{})) *p = shift_mm(*p); // Otherwise there is none
        if (e.kind == InteractiveKind::HoistLift) {
            e.rail_min_mm -= dy_mm;
            e.rail_max_mm -= dy_mm;
        } else if (e.kind == InteractiveKind::Minecart) {
            e.rail_min_mm -= dz_mm;
            e.rail_max_mm -= dz_mm;
        }
        for (auto& wp : e.nav_waypoints_mm)
            wp = shift_mm(wp);
    }
    std::erase_if(population().things, [](const LivePhysicsProp& pp) { return pp.jolt_driven; });
    for (auto& pp : population().things) {
        pp.home_chunk = shift_c(pp.home_chunk);
        pp.body.pos_mm = shift_mm(pp.body.pos_mm);
        pp.body.prev_pos_mm = shift_mm(pp.body.prev_pos_mm);
        pp.tether.world_anchor_mm = shift_mm(pp.tether.world_anchor_mm);
    }
    for (auto& tm : population().heaps) {
        tm.chunk = shift_c(tm.chunk);
        tm.pos_mm = shift_mm(tm.pos_mm);
    }
    for (auto& sp : shoring_posts_) {
        sp.chunk = shift_c(sp.chunk);
        sp.base_mm = shift_mm(sp.base_mm);
        sp.ceil_y_mm -= dy_mm;
    }
    for (auto& sp : spark_particles_)
        sp.pos_mm = shift_mm(sp.pos_mm);
    for (auto& pr : projectiles_)
        pr.pos_mm = shift_mm(pr.pos_mm);
    for (auto& body : followed_) {
        body.from.at_mm = shift_mm(body.from.at_mm);
        body.to.at_mm = shift_mm(body.to.at_mm);
    }
    for (auto& bl : chalk_blazes_)
        bl.chunk = shift_c(bl.chunk);
    for (auto& ga : guideline_anchors_)
        ga.pos_mm = shift_mm(ga.pos_mm);
    for (auto& en : explored_nodes_)
        en.pos_mm = shift_mm(en.pos_mm);
    if (has_breadcrumb_) {
        breadcrumb_chunk_ = shift_c(breadcrumb_chunk_);
        breadcrumb_mm_ = shift_mm(breadcrumb_mm_);
    }
    for (auto& bp : beacon_path_mm_)
        bp = shift_mm(bp);
    find_strays_locked();
}

namespace {

// The chunk whose corner is at `origin_mm`, and a little more. Rock that is dug has its dripstones, whether anything
// has looked at them before or not: otherwise they would be gone from the ground around a dig after loading.
AabbMm around_chunk_mm(Vec3Mm origin_mm, std::int64_t pad_mm) noexcept {
    const std::int64_t far_mm = kChunkExtentMm + pad_mm;
    return {Vec3Mm{origin_mm.x - pad_mm, origin_mm.y - pad_mm, origin_mm.z - pad_mm},
            Vec3Mm{origin_mm.x + far_mm, origin_mm.y + far_mm, origin_mm.z + far_mm}};
}

} // namespace

void InfiniteWorldStreamer::apply_chunk_edit(ChunkCoord3D c, const geometry::SdfEditDelta& delta) {
    std::lock_guard<std::mutex> edit_lk(edit_apply_mtx_);
    // Global edit center & radius/extents so edits straddling chunk borders update BOTH neighbor chunks + halos
    // (AP2-B6)
    const Vec3Mm g_center{c.x * kChunkExtentMm + delta.local_center_mm.x,
                          c.y * kChunkExtentMm + delta.local_center_mm.y,
                          c.z * kChunkExtentMm + delta.local_center_mm.z};
    std::int64_t ex = 0, ey = 0, ez = 0;
    if (delta.kind == geometry::SdfEditKind::CarveSphere || delta.kind == geometry::SdfEditKind::DepositTalus ||
        delta.kind == geometry::SdfEditKind::ChalkBlaze) {
        ex = ey = ez = std::max<std::int64_t>(1LL, delta.radius_mm);
    } else {
        ex = std::max<std::int64_t>(1LL, delta.half_extents_mm.x);
        ey = std::max<std::int64_t>(1LL, delta.half_extents_mm.y);
        ez = std::max<std::int64_t>(1LL, delta.half_extents_mm.z);
    }

    constexpr std::int64_t kEditPadMm = 256LL;
    const std::int64_t ex0 = floor_div(g_center.x - (ex + kEditPadMm), kChunkExtentMm);
    const std::int64_t ex1 = floor_div(g_center.x + (ex + kEditPadMm), kChunkExtentMm);
    const std::int64_t ey0 = floor_div(g_center.y - (ey + kEditPadMm), kChunkExtentMm);
    const std::int64_t ey1 = floor_div(g_center.y + (ey + kEditPadMm), kChunkExtentMm);
    const std::int64_t ez0 = floor_div(g_center.z - (ez + kEditPadMm), kChunkExtentMm);
    const std::int64_t ez1 = floor_div(g_center.z + (ez + kEditPadMm), kChunkExtentMm);

    std::vector<std::pair<ChunkCoord3D, std::shared_ptr<geometry::SparseChunkVolume>>> staged_edits;
    for (std::int64_t ecz = ez0; ecz <= ez1; ++ecz) {
        for (std::int64_t ecy = ey0; ecy <= ey1; ++ecy) {
            for (std::int64_t ecx = ex0; ecx <= ex1; ++ecx) {
                const ChunkCoord3D ec{ecx, ecy, ecz};
                const Vec3Mm origin_mm{ec.x * kChunkExtentMm, ec.y * kChunkExtentMm, ec.z * kChunkExtentMm};
                const AabbMm around_mm = around_chunk_mm(origin_mm, kEditPadMm);
                const auto nb = gather_neighbors_3x3x3_for_domain(ec.x, ec.y, ec.z, &around_mm, false);
                geometry::SdfEditDelta translated = delta;
                translated.local_center_mm =
                    Vec3Mm{g_center.x - origin_mm.x, g_center.y - origin_mm.y, g_center.z - origin_mm.z};

                std::shared_ptr<const geometry::SparseChunkVolume> prev_vol;
                {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    prev_vol = edits_of_locked(ec);
                }
                auto next_vol = prev_vol ? prev_vol->clone() : std::make_shared<geometry::SparseChunkVolume>();
                ChunkEvalAccelerator edit_accel;
                edit_accel.build(world_key_, macro_shift_, nb, around_mm);
                // The bricks that the edit touches
                const std::int64_t reach = std::max({ex, ey, ez}) + kEditPadMm + kBrickExtentMm;
                const auto from = [&](std::int64_t mid) {
                    return std::clamp<std::int64_t>(mid - reach, 0LL, kChunkExtentMm - 1LL);
                };
                const auto to = [&](std::int64_t mid) {
                    return std::clamp<std::int64_t>(mid + reach, 0LL, kChunkExtentMm - 1LL);
                };
                const Vec3Mm& mid = translated.local_center_mm;
                edit_accel.prune_cells_in(
                    AabbMm{Vec3Mm{origin_mm.x + from(mid.x), origin_mm.y + from(mid.y), origin_mm.z + from(mid.z)},
                           Vec3Mm{origin_mm.x + to(mid.x), origin_mm.y + to(mid.y), origin_mm.z + to(mid.z)}});
                next_vol->apply_edit(
                    translated,
                    [&](Vec3Mm local_mm) -> std::int64_t {
                        const Vec3Mm g_mm{origin_mm.x + local_mm.x, origin_mm.y + local_mm.y, origin_mm.z + local_mm.z};
                        return static_cast<std::int64_t>(std::llround(edit_accel.eval_mm_d_impl<false>(g_mm)));
                    },
                    &jobs_);
                staged_edits.emplace_back(ec, std::move(next_vol));
            }
        }
    }

    // Invalidate all chunks whose Surface Nets halo overlaps the edit (seam + normal gradient consistency)
    constexpr std::int64_t kHaloPadMm = 4500LL;
    const std::int64_t ix0 = floor_div(g_center.x - (ex + kHaloPadMm), kChunkExtentMm);
    const std::int64_t ix1 = floor_div(g_center.x + (ex + kHaloPadMm), kChunkExtentMm);
    const std::int64_t iy0 = floor_div(g_center.y - (ey + kHaloPadMm), kChunkExtentMm);
    const std::int64_t iy1 = floor_div(g_center.y + (ey + kHaloPadMm), kChunkExtentMm);
    const std::int64_t iz0 = floor_div(g_center.z - (ez + kHaloPadMm), kChunkExtentMm);
    const std::int64_t iz1 = floor_div(g_center.z + (ez + kHaloPadMm), kChunkExtentMm);

    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (auto& [ec, vol] : staged_edits)
        put_edits_locked(ec, std::move(vol));
    for (std::int64_t icz = iz0; icz <= iz1; ++icz) {
        for (std::int64_t icy = iy0; icy <= iy1; ++icy) {
            for (std::int64_t icx = ix0; icx <= ix1; ++icx) {
                outdate_meshes_locked(ChunkCoord3D{icx, icy, icz});
            }
        }
    }
}

void InfiniteWorldStreamer::reset_chunk_edits(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits) {
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        sparse_edits_.erase(c);
        packed_edits_.erase(c);
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    outdate_meshes_locked(ChunkCoord3D{c.x + dx, c.y + dy, c.z + dz});
                }
            }
        }
    }
    for (const auto& delta : edits) {
        apply_chunk_edit(c, delta);
    }
}

void InfiniteWorldStreamer::spawn_fracture_shard_props_locked(ChunkCoord3D hc, std::uint32_t cluster_id,
                                                              std::span<const physics::JoltShardState> shards,
                                                              std::size_t most_things) {
    for (std::size_t si = 0; si < shards.size() && population().things.size() < most_things; ++si) {
        const auto& st = shards[si];
        LivePhysicsProp spall{};
        spall.home_chunk = hc;
        spall.level = world::RealizationTier::R4;
        spall.kind = PhysicsPropKind::SpallBoulder;
        spall.jolt_driven = true;
        spall.fracture_cluster_id = cluster_id;
        spall.fracture_shard_index = static_cast<std::uint32_t>(si);
        spall.body.id = next_phys_prop_id_++;
        spall.body.shape = physics::RigidShapeKind::Sphere;
        const std::int64_t r_shard = std::clamp<std::int64_t>(
            simulation::structure::volume_conserved_dome_radius_mm(st.volume_mm3), 120LL, 480LL);
        spall.body.half_extents_mm = {r_shard, r_shard, r_shard};
        spall.body.mass_g = static_cast<std::int32_t>(std::clamp<std::int64_t>(st.mass_g, 100LL, 0x7FFFFFFFLL));
        spall.body.inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(spall.body);
        spall.body.restitution_u16 = 6'554;
        spall.body.friction_u16 = 42'598;
        spall.body.cross_section_cm2 = static_cast<std::int32_t>((r_shard * r_shard * 314LL) / 10'000LL);
        spall.body.pos_mm = st.pos_mm;
        spall.body.prev_pos_mm = st.pos_mm;
        spall.body.vel_mm_s = st.vel_mm_s;
        population().things.push_back(spall);
    }
}

void InfiniteWorldStreamer::add_heap_locked(ChunkCoord3D chunk, Vec3Mm at_mm, std::int64_t radius_mm) {
    auto& heaps = population().heaps;
    if (std::ranges::any_of(heaps, [&](const auto& h) { return h.chunk == chunk && h.pos_mm == at_mm; })) return;
    constexpr std::int64_t kRockKgPerM3 = 2'600;
    const std::int64_t volume_mm3 = simulation::structure::dome_volume_mm3(static_cast<std::int32_t>(radius_mm));
    heaps.push_back(world::RubbleHeap{chunk, at_mm, radius_mm, volume_mm3 / 1'000 * kRockKgPerM3});
}

void InfiniteWorldStreamer::commit_baked_talus_to_world(ChunkCoord3D chunk, StableId collapse_id,
                                                        const geometry::SdfEditDelta& talus_edit, Vec3Mm talus_world_mm,
                                                        std::uint32_t cluster_id, bool enqueue_rebuilds) {
    apply_chunk_edit(chunk, talus_edit);
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        add_heap_locked(chunk, talus_world_mm, talus_edit.radius_mm);
        std::erase_if(population().things, [cluster_id](const LivePhysicsProp& pp) {
            return pp.jolt_driven && pp.fracture_cluster_id == cluster_id;
        });
    }
    if (attached_world_ != nullptr) {
        simulation::RecordedCommand ccmd{};
        ccmd.command_type = "collapse_talus";
        ccmd.chunk = chunk;
        ccmd.arg0 = talus_edit.local_center_mm.x;
        ccmd.arg1 = talus_edit.local_center_mm.y;
        ccmd.arg2 = talus_edit.local_center_mm.z;
        ccmd.arg3 = talus_edit.radius_mm;
        if (!collapse_id.is_null()) {
            ccmd.tag = std::to_string(collapse_id.hi) + "," + std::to_string(collapse_id.lo);
        }
        dispatch_world_command(*attached_world_, std::move(ccmd));
        auto& surf = attached_world_->M.chunks[chunk];
        surf.chunk = chunk;
        surf.soot_u16 = static_cast<std::uint16_t>(std::min<std::uint32_t>(65'535u, surf.soot_u16 + 4'096u));
        auto& psi = attached_world_->Psi.chunks[chunk];
        psi.chunk = chunk;
        psi.mean_absorption = std::min(0.85f, psi.mean_absorption + 0.04f);
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            applied_dcal_counts_[chunk] = attached_world_->Dcal.sdf_edits[chunk].size();
        }
        if (attached_world_->Dcal.sdf_edits[chunk].size() > geometry::kMaxDeltaChainLength) {
            (void)compact_chunk_deltas(*attached_world_, chunk);
        }
    }
    if (enqueue_rebuilds) {
        constexpr std::int64_t r_reb = 6'200LL;
        for (std::int64_t rz = floor_div(talus_world_mm.z - r_reb, kChunkExtentMm);
             rz <= floor_div(talus_world_mm.z + r_reb, kChunkExtentMm); ++rz) {
            for (std::int64_t ry = floor_div(talus_world_mm.y - r_reb, kChunkExtentMm);
                 ry <= floor_div(talus_world_mm.y + r_reb, kChunkExtentMm); ++ry) {
                for (std::int64_t rx = floor_div(talus_world_mm.x - r_reb, kChunkExtentMm);
                     rx <= floor_div(talus_world_mm.x + r_reb, kChunkExtentMm); ++rx) {
                    enqueue_chunk_mesh_rebuild(ChunkCoord3D{rx, ry, rz}, 0u);
                }
            }
        }
    }
}

InfiniteWorldStreamer::PrebakedDcalBatch InfiniteWorldStreamer::compute_dcal_batch_pure(
    ChunkCoord3D cc, MacroCoord macro_snap, std::size_t base_count,
    const std::vector<geometry::SdfEditDelta>& pending_edits,
    const std::vector<std::pair<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>>>& base_vols) {
    PrebakedDcalBatch batch{};
    batch.macro_shift = macro_snap;
    batch.base_count = base_count;
    batch.target_count = base_count + pending_edits.size();
    batch.base_vols = base_vols;

    std::map<ChunkCoord3D, std::shared_ptr<geometry::SparseChunkVolume>> staged_map;
    for (const auto& [ec, bvol] : base_vols) {
        if (bvol) {
            staged_map[ec] = bvol->clone();
        }
    }
    std::map<ChunkCoord3D, ChunkEvalAccelerator> accel_cache;
    std::set<ChunkCoord3D> halo_set;
    std::set<ChunkCoord3D> modified_set;

    constexpr std::int64_t kEditPadMm = 256LL;
    constexpr std::int64_t kHaloPadMm = 4500LL;
    for (const auto& delta : pending_edits) {
        const Vec3Mm g_center{cc.x * kChunkExtentMm + delta.local_center_mm.x,
                              cc.y * kChunkExtentMm + delta.local_center_mm.y,
                              cc.z * kChunkExtentMm + delta.local_center_mm.z};
        std::int64_t ex = 0, ey = 0, ez = 0;
        if (delta.kind == geometry::SdfEditKind::CarveSphere || delta.kind == geometry::SdfEditKind::DepositTalus ||
            delta.kind == geometry::SdfEditKind::ChalkBlaze) {
            ex = ey = ez = std::max<std::int64_t>(1LL, delta.radius_mm);
        } else {
            ex = std::max<std::int64_t>(1LL, delta.half_extents_mm.x);
            ey = std::max<std::int64_t>(1LL, delta.half_extents_mm.y);
            ez = std::max<std::int64_t>(1LL, delta.half_extents_mm.z);
        }
        const std::int64_t ex0 = floor_div(g_center.x - (ex + kEditPadMm), kChunkExtentMm);
        const std::int64_t ex1 = floor_div(g_center.x + (ex + kEditPadMm), kChunkExtentMm);
        const std::int64_t ey0 = floor_div(g_center.y - (ey + kEditPadMm), kChunkExtentMm);
        const std::int64_t ey1 = floor_div(g_center.y + (ey + kEditPadMm), kChunkExtentMm);
        const std::int64_t ez0 = floor_div(g_center.z - (ez + kEditPadMm), kChunkExtentMm);
        const std::int64_t ez1 = floor_div(g_center.z + (ez + kEditPadMm), kChunkExtentMm);

        for (std::int64_t ecz = ez0; ecz <= ez1; ++ecz) {
            for (std::int64_t ecy = ey0; ecy <= ey1; ++ecy) {
                for (std::int64_t ecx = ex0; ecx <= ex1; ++ecx) {
                    const ChunkCoord3D ec{ecx, ecy, ecz};
                    const Vec3Mm origin_mm{ec.x * kChunkExtentMm, ec.y * kChunkExtentMm, ec.z * kChunkExtentMm};
                    auto ait = accel_cache.find(ec);
                    if (ait == accel_cache.end()) {
                        const AabbMm around_mm = around_chunk_mm(origin_mm, kEditPadMm);
                        const auto nb = gather_neighbors_3x3x3_for_domain(ec.x, ec.y, ec.z, &around_mm, false);
                        ChunkEvalAccelerator edit_accel;
                        edit_accel.build(world_key_, macro_snap, nb, around_mm);
                        ait = accel_cache.emplace(ec, std::move(edit_accel)).first;
                    }
                    auto& vol = staged_map[ec];
                    if (!vol) {
                        vol = std::make_shared<geometry::SparseChunkVolume>();
                    }
                    geometry::SdfEditDelta translated = delta;
                    translated.local_center_mm =
                        Vec3Mm{g_center.x - origin_mm.x, g_center.y - origin_mm.y, g_center.z - origin_mm.z};
                    const ChunkEvalAccelerator& acc = ait->second;
                    vol->apply_edit(translated, [&](Vec3Mm local_mm) -> std::int64_t {
                        const Vec3Mm g_mm{origin_mm.x + local_mm.x, origin_mm.y + local_mm.y, origin_mm.z + local_mm.z};
                        return static_cast<std::int64_t>(std::llround(acc.eval_mm_d_impl<false>(g_mm)));
                    });
                    modified_set.insert(ec);
                }
            }
        }

        const std::int64_t ix0 = floor_div(g_center.x - (ex + kHaloPadMm), kChunkExtentMm);
        const std::int64_t ix1 = floor_div(g_center.x + (ex + kHaloPadMm), kChunkExtentMm);
        const std::int64_t iy0 = floor_div(g_center.y - (ey + kHaloPadMm), kChunkExtentMm);
        const std::int64_t iy1 = floor_div(g_center.y + (ey + kHaloPadMm), kChunkExtentMm);
        const std::int64_t iz0 = floor_div(g_center.z - (ez + kHaloPadMm), kChunkExtentMm);
        const std::int64_t iz1 = floor_div(g_center.z + (ez + kHaloPadMm), kChunkExtentMm);
        for (std::int64_t icz = iz0; icz <= iz1; ++icz) {
            for (std::int64_t icy = iy0; icy <= iy1; ++icy) {
                for (std::int64_t icx = ix0; icx <= ix1; ++icx) {
                    halo_set.insert(ChunkCoord3D{icx, icy, icz});
                }
            }
        }
    }

    for (const auto& ec : modified_set) {
        batch.staged_vols.emplace_back(ec, std::move(staged_map[ec]));
    }
    batch.halo_chunks.assign(halo_set.begin(), halo_set.end());
    return batch;
}

void InfiniteWorldStreamer::apply_edits_from(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits,
                                             std::size_t first) {
    for (std::size_t i = first; i < edits.size(); ++i) {
        apply_chunk_edit(c, edits[i]);
        if (edits[i].kind == geometry::SdfEditKind::DepositTalus) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            const Vec3Mm g_pos{c.x * kChunkExtentMm + edits[i].local_center_mm.x,
                               c.y * kChunkExtentMm + edits[i].local_center_mm.y,
                               c.z * kChunkExtentMm + edits[i].local_center_mm.z};
            add_heap_locked(c, g_pos, std::max<std::int64_t>(800LL, edits[i].radius_mm));
            chunk_collapsed_[c] = true;
        }
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    applied_dcal_counts_[c] = std::max(applied_dcal_counts_[c], edits.size());
}

// What the world has done to the rock of a room since the streamer last looked there, such as a roof that came down,
// goes before what the player does to it.
void InfiniteWorldStreamer::catch_up_with_edits(ChunkCoord3D c) {
    if (attached_world_ == nullptr) return;
    const auto edits = attached_world_->Dcal.sdf_edits.find(c);
    if (edits == attached_world_->Dcal.sdf_edits.end()) return;
    std::size_t applied = 0;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        dcal_due_tick_.erase(c);
        prebaked_dcal_.erase(c);
        if (const auto it = applied_dcal_counts_.find(c); it != applied_dcal_counts_.end()) applied = it->second;
    }
    if (applied < edits->second.size()) apply_edits_from(c, edits->second, applied);
}

void InfiniteWorldStreamer::sync_world_edits_from_dcal(const world::World& w, bool force_reset, std::uint64_t sim_tick,
                                                       bool deterministic_defer, bool far_too) {
    if (!force_reset && &w == attached_world_) bring_down_roofs();
    if (force_reset) {
        flush_streaming();
        forget_walk_tiles();
        recent_sounds_ = {};
        recent_web_steps_ = {};
        {
            std::lock_guard<std::mutex> flk(fracture_mtx_);
            active_fracture_debris_.clear();
            baked_talus_count_ = 0u;
            last_baked_talus_volume_mm3_ = 0LL;
            last_baked_talus_radius_mm_ = 0;
        }
        std::vector<ChunkCoord3D> cleared;
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const auto& [cc, vol] : sparse_edits_) {
                (void)vol;
                cleared.push_back(cc);
            }
            for (const auto& [cc, packed] : packed_edits_)
                cleared.push_back(cc);
            sparse_edits_.clear();
            packed_edits_.clear();
            for (const auto& [vcc, vvol] : w.V.chunks) {
                if (vvol && vvol->compaction_count() > 0u) {
                    sparse_edits_[vcc] = vvol->clone();
                    cleared.push_back(vcc);
                }
            }
            applied_dcal_counts_.clear();
            in_flight_terrain_accels_.clear();
            in_flight_dcal_prebakes_.clear();
            dcal_due_tick_.clear();
            prebaked_dcal_.clear();
            synced_speleothem_chunks_.clear();
            hero_lod_mesh_.reset();
            ready_hero_lod_mesh_.reset();
            hero_lod_in_flight_ = false;
            hero_lod_desired_ = false;
            outdated_meshes_.clear();
            pending_gpu_clear_all_ = true;
            pending_gpu_evictions_.clear();
            if (&w != attached_world_) population().heaps.clear();
            chalk_blazes_.clear();
            guideline_anchors_.clear();
            shoring_posts_.clear();
            explored_nodes_.clear();
            has_breadcrumb_ = false;
            beacon_active_ = false;
            beacon_path_mm_.clear();
            beacon_path_length_m_ = 0.0f;
            chunk_excavations_.clear();
            chunk_shoring_count_.clear();
            chunk_collapsed_.clear();
            fall_dust_.clear();
            std::erase_if(population().things, [](const LivePhysicsProp& pp) { return pp.jolt_driven; });
            for (const auto& sp : w.Rho.spans) {
                if (sp.collapsed) chunk_collapsed_[sp.chunk] = true;
            }
            for (const auto& pc : w.Rho.pending_collapses) {
                chunk_collapsed_[pc.chunk] = true;
            }
            sluice_water_deltas_.clear();
            sluice_target_deltas_.clear();
            sluice_built_deltas_.clear();
            projectiles_.clear();
            std::set<ChunkCoord3D> touched_nb;
            for (const auto& cc : cleared) {
                for (std::int64_t dz = -1; dz <= 1; ++dz) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        for (std::int64_t dx = -1; dx <= 1; ++dx) {
                            touched_nb.insert(ChunkCoord3D{cc.x + dx, cc.y + dy, cc.z + dz});
                        }
                    }
                }
            }
            for (const auto& nc : touched_nb) {
                ++chunk_edit_epoch_[nc];
                for (std::uint8_t lod = 0u; lod < 3u; ++lod) {
                    meshes_.erase(MeshKey{nc, lod});
                    director_.invalidate(mesh_stream_key(nc, lod));
                }
            }
        }
        // Re-apply chalk blazes and guidelines from persistent Dcal (AP2-A1, AP5-A4)
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            for (const auto& cb : w.Dcal.chalk_blazes) {
                if (chalk_blazes_.size() >= 64u) break;
                ChalkBlazeMark m{};
                m.chunk = cb.chunk;
                m.lx = static_cast<float>(cb.local_mm.x) * 0.001f;
                m.ly = static_cast<float>(cb.local_mm.y) * 0.001f;
                m.lz = static_cast<float>(cb.local_mm.z) * 0.001f;
                m.nx = 0.0f;
                m.ny = 0.0f;
                m.nz = 1.0f;
                m.symbol = chalk_blaze_symbol_from_name(cb.symbol);
                m.symbol_tag = cb.symbol;
                m.player_placed = true;
                m.placement_seq = next_chalk_blaze_seq_++;
                chalk_blazes_.push_back(m);
            }
            for (const auto& gl : w.Dcal.guidelines) {
                if (guideline_anchors_.size() >= 48u) break;
                guideline_anchors_.push_back(GuidelineAnchor{gl.end_mm});
            }
            // Restore sluice gate water offsets from Dcal.sluice_apertures
            for (const auto& [sid, ap] : w.Dcal.sluice_apertures) {
                if (sid.hi == 0x5101CEull && sid.lo < w.Hcal.conduits.size()) {
                    const auto& cd = w.Hcal.conduits[static_cast<std::size_t>(sid.lo)];
                    if (cd.node_b < w.Hcal.chambers.size()) {
                        const ChunkCoord3D sc = w.Hcal.chambers[cd.node_b].chunk;
                        const float delta = (ap > 32768u) ? +0.46f : -0.34f;
                        sluice_water_deltas_[sc] = delta;
                        sluice_target_deltas_[sc] = delta;
                        sluice_built_deltas_[sc] = delta;
                    }
                }
            }
            // Restore portcullis gates, traps, hoist lifts & inactive entities from Dcal/E/Gamma (AP2-D24, 2.9)
            gate_open_states_.clear();
            gates_moving_.clear();
            reconcile_spawn_window_locked();
            std::set<ChunkCoord3D> gated;
            for (auto& e : population().inhabitants) {
                if (e.kind == InteractiveKind::PortcullisLever) gated.insert(e.home_chunk);
                restore_saved_state(w, e);
            }
            auto seized = [&](ChunkCoord3D c) { // The portcullis stands in the passage to the north
                const ChunkCoord3D north{c.x, c.y, c.z - 1};
                return std::any_of(w.Gamma.edges.begin(), w.Gamma.edges.end(), [&](const auto& edge) {
                    if (!edge.has_door || !edge.blocked || edge.door_open) return false;
                    if (std::max(edge.from, edge.to) >= w.Gamma.nodes.size()) return false;
                    const ChunkCoord3D a = w.Gamma.nodes[edge.from].chunk, b = w.Gamma.nodes[edge.to].chunk;
                    return (a == c && b == north) || (a == north && b == c);
                });
            };
            for (const ChunkCoord3D c : gated)
                set_gate_open_locked(c, saved_gate_open_locked(w, c).value_or(false) && !seized(c));
            // Restore ONLY explicitly player-placed timber shoring posts from authoritative Dcal.shoring_posts (N1).
            // Never fabricate posts from genesis/Delver-mine Rho.spans shoring_support_mm.
            for (const auto& sp : w.Dcal.shoring_posts) {
                if (shoring_posts_.size() < 64u) {
                    shoring_posts_.push_back(TimberShoringPost{sp.chunk, sp.base_mm, sp.ceil_y_mm});
                }
                ++chunk_shoring_count_[sp.chunk];
            }
            // Restore breadcrumb and explored chunk graph ONLY from the player's AgentKnowledge in Kappa (N2).
            // Never merge NPC agents' visited chunks and restore recorded player positions instead of synthetic
            // centers.
            ObjectId player_id{1ull, 1ull};
            for (const auto& ent : w.E.entities) {
                if (ent.kind == world::EntityKind::Player) {
                    player_id = ent.id;
                    break;
                }
            }
            constexpr StableId kBreadcrumbSubj{0xB4EAD001ull, 1ull};
            constexpr std::uint64_t kExploredPosHi = 0xE7C00001ull;
            if (auto kit = w.Kappa.agent_knowledge.find(player_id); kit != w.Kappa.agent_knowledge.end()) {
                const auto& pak = kit->second;
                std::map<ChunkCoord3D, Vec3Mm> recorded_pos_by_chunk;
                for (const auto& bl : pak.beliefs) {
                    if (bl.subject_id == kBreadcrumbSubj && !bl.claim.empty()) {
                        const std::size_t c1 = bl.claim.find(',');
                        const std::size_t c2 =
                            (c1 != std::string::npos) ? bl.claim.find(',', c1 + 1u) : std::string::npos;
                        if (c1 != std::string::npos && c2 != std::string::npos) {
                            std::int64_t bx = 0, by = 0, bz = 0;
                            auto r1 = std::from_chars(bl.claim.data(), bl.claim.data() + c1, bx);
                            auto r2 = std::from_chars(bl.claim.data() + c1 + 1u, bl.claim.data() + c2, by);
                            auto r3 = std::from_chars(bl.claim.data() + c2 + 1u, bl.claim.data() + bl.claim.size(), bz);
                            if (r1.ec == std::errc{} && r2.ec == std::errc{} && r3.ec == std::errc{}) {
                                has_breadcrumb_ = true;
                                breadcrumb_chunk_ = bl.believed_chunk;
                                breadcrumb_mm_ = Vec3Mm{bx, by, bz};
                            }
                        }
                    } else if (bl.subject_id.hi == kExploredPosHi && bl.claim.starts_with("explored_pos:")) {
                        const std::string_view sv(bl.claim.data() + 13u, bl.claim.size() - 13u);
                        const std::size_t c1 = sv.find(',');
                        const std::size_t c2 =
                            (c1 != std::string_view::npos) ? sv.find(',', c1 + 1u) : std::string_view::npos;
                        if (c1 != std::string_view::npos && c2 != std::string_view::npos) {
                            std::int64_t ex = 0, ey = 0, ez = 0;
                            auto r1 = std::from_chars(sv.data(), sv.data() + c1, ex);
                            auto r2 = std::from_chars(sv.data() + c1 + 1u, sv.data() + c2, ey);
                            auto r3 = std::from_chars(sv.data() + c2 + 1u, sv.data() + sv.size(), ez);
                            if (r1.ec == std::errc{} && r2.ec == std::errc{} && r3.ec == std::errc{}) {
                                recorded_pos_by_chunk[bl.believed_chunk] = Vec3Mm{ex, ey, ez};
                            }
                        }
                    }
                }
                for (const auto& ec : pak.visited_chunks) {
                    if (explored_nodes_.size() >= 4096u) break;
                    bool present = false;
                    for (const auto& nd : explored_nodes_) {
                        const ChunkCoord3D nc{floor_div(nd.pos_mm.x, kChunkExtentMm),
                                              floor_div(nd.pos_mm.y, kChunkExtentMm),
                                              floor_div(nd.pos_mm.z, kChunkExtentMm)};
                        if (nc == ec) {
                            present = true;
                            break;
                        }
                    }
                    if (!present) {
                        ExploredNavNode gn{};
                        if (auto pit = recorded_pos_by_chunk.find(ec); pit != recorded_pos_by_chunk.end()) {
                            gn.pos_mm = pit->second;
                        } else if (has_breadcrumb_ && breadcrumb_chunk_ == ec) {
                            gn.pos_mm = breadcrumb_mm_;
                        } else {
                            // Legacy WLD3 fallback without recorded_pos: place on walkable chunk floor, never rock
                            // center
                            gn.pos_mm = Vec3Mm{ec.x * kChunkExtentMm + 16'384LL, ec.y * kChunkExtentMm + 10'900LL,
                                               ec.z * kChunkExtentMm + 16'384LL};
                        }
                        explored_nodes_.push_back(std::move(gn));
                    }
                }
            }
        }
        hold_gates_over_bodies();
    }

    // Apply any newly appended Dcal.sdf_edits (including simulation RoofCollapse breakouts/talus, AP4-D3)
    ChunkCoord3D cur_oc{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        cur_oc = origin_chunk_;
    }
    const bool live_async = !force_reset && in_async_frame_loop_.load(std::memory_order_relaxed);
    auto cheb_dist = [](ChunkCoord3D a, ChunkCoord3D b) noexcept -> std::int64_t {
        return std::max({std::llabs(a.x - b.x), std::llabs(a.y - b.y), std::llabs(a.z - b.z)});
    };

    if (live_async) {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto it = dcal_due_tick_.begin(); it != dcal_due_tick_.end();) {
            if (cheb_dist(it->first, cur_oc) > 1 && !sparse_edits_.contains(it->first) &&
                !packed_edits_.contains(it->first)) {
                prebaked_dcal_.erase(it->first);
                it = dcal_due_tick_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::set<ChunkCoord3D> dirty_chunks;
    for (const auto& [cc, edits] : w.Dcal.sdf_edits) {
        std::size_t already = 0;
        bool near_or_resident = true;
        MacroCoord macro_snap{};
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            macro_snap = macro_shift_;
            if (auto it = applied_dcal_counts_.find(cc); it != applied_dcal_counts_.end()) {
                already = it->second;
            }
            if (live_async && !far_too && cheb_dist(cc, cur_oc) > 1) {
                near_or_resident = sparse_edits_.contains(cc) || packed_edits_.contains(cc);
            }
        }
        if (live_async && !near_or_resident) continue;
        if (edits.size() <= already) continue;

        if (live_async && deterministic_defer && cc != cur_oc && cheb_dist(cc, cur_oc) == 1) {
            std::uint64_t due_tick = 0u;
            bool should_launch_prebake = false;
            std::shared_ptr<CancellationToken> tok;
            std::vector<std::pair<ChunkCoord3D, std::shared_ptr<const geometry::SparseChunkVolume>>> base_vols;
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                auto [dit, inserted] = dcal_due_tick_.emplace(cc, sim_tick + kDcalSyncLeadTicks);
                (void)inserted;
                due_tick = dit->second;
                if (sim_tick < due_tick) {
                    const auto pbit = prebaked_dcal_.find(cc);
                    const bool have_match =
                        (pbit != prebaked_dcal_.end() && pbit->second.macro_shift == macro_snap &&
                         pbit->second.base_count == already && pbit->second.target_count == edits.size());
                    if (!have_match && in_flight_dcal_prebakes_.count(cc) == 0u) {
                        std::set<ChunkCoord3D> touched_ec;
                        constexpr std::int64_t kEditPadMm = 256LL;
                        for (std::size_t i = already; i < edits.size(); ++i) {
                            const auto& delta = edits[i];
                            const Vec3Mm g_center{cc.x * kChunkExtentMm + delta.local_center_mm.x,
                                                  cc.y * kChunkExtentMm + delta.local_center_mm.y,
                                                  cc.z * kChunkExtentMm + delta.local_center_mm.z};
                            std::int64_t ex = 0, ey = 0, ez = 0;
                            if (delta.kind == geometry::SdfEditKind::CarveSphere ||
                                delta.kind == geometry::SdfEditKind::DepositTalus ||
                                delta.kind == geometry::SdfEditKind::ChalkBlaze) {
                                ex = ey = ez = std::max<std::int64_t>(1LL, delta.radius_mm);
                            } else {
                                ex = std::max<std::int64_t>(1LL, delta.half_extents_mm.x);
                                ey = std::max<std::int64_t>(1LL, delta.half_extents_mm.y);
                                ez = std::max<std::int64_t>(1LL, delta.half_extents_mm.z);
                            }
                            const std::int64_t ex0 = floor_div(g_center.x - (ex + kEditPadMm), kChunkExtentMm);
                            const std::int64_t ex1 = floor_div(g_center.x + (ex + kEditPadMm), kChunkExtentMm);
                            const std::int64_t ey0 = floor_div(g_center.y - (ey + kEditPadMm), kChunkExtentMm);
                            const std::int64_t ey1 = floor_div(g_center.y + (ey + kEditPadMm), kChunkExtentMm);
                            const std::int64_t ez0 = floor_div(g_center.z - (ez + kEditPadMm), kChunkExtentMm);
                            const std::int64_t ez1 = floor_div(g_center.z + (ez + kEditPadMm), kChunkExtentMm);
                            for (std::int64_t ecz = ez0; ecz <= ez1; ++ecz) {
                                for (std::int64_t ecy = ey0; ecy <= ey1; ++ecy) {
                                    for (std::int64_t ecx = ex0; ecx <= ex1; ++ecx) {
                                        touched_ec.insert(ChunkCoord3D{ecx, ecy, ecz});
                                    }
                                }
                            }
                        }
                        base_vols.reserve(touched_ec.size());
                        for (const auto& ec : touched_ec)
                            base_vols.emplace_back(ec, edits_of_locked(ec));
                        in_flight_dcal_prebakes_.insert(cc);
                        tok = cancel_token_;
                        should_launch_prebake = true;
                    }
                } else {
                    dcal_due_tick_.erase(dit);
                }
            }
            if (sim_tick < due_tick) {
                if (should_launch_prebake) {
                    std::vector<geometry::SdfEditDelta> pending(edits.begin() + static_cast<std::ptrdiff_t>(already),
                                                                edits.end());
                    const std::size_t base_count = already;
                    jobs_.enqueue([this, cc, macro_snap, base_count, pending = std::move(pending),
                                   base_vols = std::move(base_vols), tok]() mutable {
                        ScopedAsyncJobFlag async_guard;
                        maybe_delay_async_worker(cc);
                        if (!(tok && tok->stop_requested())) {
                            PrebakedDcalBatch batch =
                                compute_dcal_batch_pure(cc, macro_snap, base_count, pending, base_vols);
                            std::lock_guard<std::mutex> lk(cache_mtx_);
                            const auto ait = applied_dcal_counts_.find(cc);
                            const std::size_t applied_now = (ait != applied_dcal_counts_.end()) ? ait->second : 0u;
                            const bool still_pending =
                                !(tok && tok->stop_requested()) && (macro_shift_ == batch.macro_shift) &&
                                (dcal_due_tick_.count(cc) > 0u) && (applied_now == batch.base_count) &&
                                (applied_now < batch.target_count);
                            if (still_pending) {
                                prebaked_dcal_[cc] = std::move(batch);
                            }
                            in_flight_dcal_prebakes_.erase(cc);
                        } else {
                            std::lock_guard<std::mutex> lk(cache_mtx_);
                            in_flight_dcal_prebakes_.erase(cc);
                        }
                    });
                }
                continue;
            }
        }

        bool committed_prebaked = false;
        {
            std::scoped_lock lk(edit_apply_mtx_, cache_mtx_);
            dcal_due_tick_.erase(cc);
            if (auto pbit = prebaked_dcal_.find(cc); pbit != prebaked_dcal_.end()) {
                PrebakedDcalBatch batch = std::move(pbit->second);
                prebaked_dcal_.erase(pbit);
                bool valid = (batch.macro_shift == macro_shift_ && batch.base_count == already &&
                              batch.target_count == edits.size());
                if (valid) {
                    for (const auto& [ec, expected_ptr] : batch.base_vols) {
                        if (edits_of_locked(ec) != expected_ptr) {
                            valid = false;
                            break;
                        }
                    }
                }
                if (valid) {
                    for (auto& [ec, vol] : batch.staged_vols)
                        put_edits_locked(ec, std::move(vol));
                    for (const auto& ic : batch.halo_chunks)
                        outdate_meshes_locked(ic);
                    for (std::size_t i = already; i < edits.size(); ++i) {
                        if (edits[i].kind == geometry::SdfEditKind::DepositTalus) {
                            const Vec3Mm g_pos{cc.x * kChunkExtentMm + edits[i].local_center_mm.x,
                                               cc.y * kChunkExtentMm + edits[i].local_center_mm.y,
                                               cc.z * kChunkExtentMm + edits[i].local_center_mm.z};
                            add_heap_locked(cc, g_pos, std::max<std::int64_t>(800LL, edits[i].radius_mm));
                            chunk_collapsed_[cc] = true;
                        }
                    }
                    applied_dcal_counts_[cc] = std::max(applied_dcal_counts_[cc], edits.size());
                    dirty_chunks.insert(cc);
                    committed_prebaked = true;
                }
            }
        }
        if (committed_prebaked) continue;

        apply_edits_from(cc, edits, already);
        dirty_chunks.insert(cc);
    }

    // Re-queue mesh rebuilds for modified chunks (sync if force_reset during load, async during live play)
    for (const auto& dc : dirty_chunks) {
        if (force_reset) {
            const auto rebuilt = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(dc.x, dc.y, dc.z, 0u));
            std::lock_guard<std::mutex> lk(cache_mtx_);
            meshes_[MeshKey{dc, 0u}] = rebuilt;
            director_.mark_resident(mesh_stream_key(dc, 0u), mesh_entry_bytes(*rebuilt), true);
        } else {
            bool want_rebuild = (cheb_dist(dc, cur_oc) <= 2);
            if (!want_rebuild) {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                want_rebuild = (meshes_.count(MeshKey{dc, 0u}) > 0u);
            }
            if (want_rebuild) {
                enqueue_chunk_mesh_rebuild(dc, 0u);
            }
        }
    }

    // Re-spawn any mid-fall fracture debris clusters persisted in Rho.pending_collapses so stepping settles them
    // into permanent DepositTalus (§9.3.2).
    if (force_reset && !w.Rho.pending_collapses.empty()) {
        for (const auto& pc : w.Rho.pending_collapses) {
            simulation::structure::ActiveFractureEvent fev{};
            fev.span_id = pc.collapse_id;
            fev.chunk = pc.chunk;
            fev.detached_slab_mm = pc.detached_slab_mm;
            fev.floor_target_mm = pc.floor_target_mm;
            fev.density_kg_m3 = pc.density_kg_m3;
            fev.requested_shards = pc.requested_shards;
            fev.is_rockburst = pc.is_rockburst;
            if (fev.is_rockburst) fev.initial_vel_mm_s = burst_velocity_mm_s(pc.detached_slab_mm, pc.floor_target_mm);
            auto debris =
                simulation::structure::LiveFractureDebris::spawn(w.Omega.world_key, fev, WorldTime{pc.spawn_tick});
            if (!debris || debris->fracture.shards.empty()) continue;
            const auto initial_shards = debris->snapshot_shards();
            std::uint32_t cluster_id = 0u;
            {
                std::lock_guard<std::mutex> flk(fracture_mtx_);
                cluster_id = next_fracture_cluster_id_++;
                LiveClusterEntry entry{};
                entry.cluster_id = cluster_id;
                entry.collapse_id = pc.collapse_id;
                entry.chunk = pc.chunk;
                entry.breakout_local_mm = pc.breakout_local_mm;
                entry.breakout_radius_mm = pc.breakout_radius_mm;
                entry.debris = std::move(debris);
                active_fracture_debris_.push_back(std::move(entry));
            }
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                spawn_fracture_shard_props_locked(pc.chunk, cluster_id, initial_shards);
            }
        }
    }
}

void InfiniteWorldStreamer::set_macro_shift_for_load(MacroCoord ms) {
    if (ms == macro_shift_) return;
    shift_macro(ms.x - macro_shift_.x, ms.y - macro_shift_.y, ms.z - macro_shift_.z, false);
    auth_body_synced_ = false;
}

void InfiniteWorldStreamer::restore_breadcrumb(bool has_bc, ChunkCoord3D bc_chunk, Vec3Mm bc_mm) {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    has_breadcrumb_ = has_bc;
    breadcrumb_chunk_ = bc_chunk;
    breadcrumb_mm_ = bc_mm;
    beacon_active_ = false;
    beacon_path_mm_.clear();
    beacon_path_length_m_ = 0.0f;
}

void InfiniteWorldStreamer::restore_visited_chunks(const std::vector<ChunkCoord3D>& visited_chunks) {
    // 2.15: Restore PLS2/PLS3 visited_chunks into explored_nodes_ without duplicating existing chunk entries
    std::set<ChunkCoord3D> present;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& nd : explored_nodes_) {
            present.insert(ChunkCoord3D{floor_div(nd.pos_mm.x, kChunkExtentMm), floor_div(nd.pos_mm.y, kChunkExtentMm),
                                        floor_div(nd.pos_mm.z, kChunkExtentMm)});
        }
    }
    for (const auto& ec : visited_chunks) {
        if (present.count(ec) > 0u) continue;
        const auto ep = ensure_plan(ec.x, ec.y, ec.z);
        const std::int64_t hx_mm =
            ep ? static_cast<std::int64_t>(std::llround(static_cast<double>(ep->hub_lx) * 1000.0)) : 16'384LL;
        const std::int64_t hy_mm =
            ep ? static_cast<std::int64_t>(std::llround(static_cast<double>(ep->floor_ly + 1.5f) * 1000.0)) : 12'000LL;
        const std::int64_t hz_mm =
            ep ? static_cast<std::int64_t>(std::llround(static_cast<double>(ep->hub_lz) * 1000.0)) : 16'384LL;
        ExploredNavNode nd{};
        nd.pos_mm = Vec3Mm{ec.x * kChunkExtentMm + hx_mm, ec.y * kChunkExtentMm + hy_mm, ec.z * kChunkExtentMm + hz_mm};
        nd.climb_or_swim = ep ? ep->has_water : false;
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (explored_nodes_.size() < 2048u) {
            explored_nodes_.push_back(nd);
            present.insert(ec);
        }
    }
}

void InfiniteWorldStreamer::restore_authoritative_character_body(const QuantizedWorldPoint& pos, const Vec3Mm& vel_mm_s,
                                                                 std::uint8_t posture, std::int32_t stamina_ticks,
                                                                 std::int32_t pulmonary_o2_ticks,
                                                                 std::int32_t eye_offset_mm, bool grounded) {
    // 1.4: Restore exact authoritative integer-mm CharacterBody pos/vel/vitals without float eye drift
    auth_char_body_.pos = pos;
    auth_char_body_.vel_mm_s = vel_mm_s;
    auth_char_body_.push_mm_s = Vec3Mm{};
    auth_char_body_.mode = static_cast<physics::LocomotionMode>(std::min<std::uint8_t>(posture, 6u));
    auth_char_body_.stamina_ticks = std::clamp<std::int32_t>(stamina_ticks, 0, 1'200'000);
    auth_char_body_.pulmonary_o2_ticks = std::clamp<std::int32_t>(pulmonary_o2_ticks, 0, 5'400'000);
    auth_char_body_.eye_offset_mm = std::clamp<std::int32_t>(eye_offset_mm, 400, 2'000);
    auth_char_body_.grounded = grounded;
    auth_char_body_.mantling = false;
    last_synced_auth_feet_mm_ = Vec3Mm{pos.x_mm, pos.y_mm, pos.z_mm};
    auth_body_synced_ = true;
    hold_gates_over_bodies();
}

bool InfiniteWorldStreamer::get_breadcrumb(ChunkCoord3D& chunk_out, Vec3Mm& mm_out) const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (!has_breadcrumb_) return false;
    chunk_out = breadcrumb_chunk_;
    mm_out = breadcrumb_mm_;
    return true;
}

std::vector<ChunkCoord3D> InfiniteWorldStreamer::snapshot_visited_chunks() const {
    std::set<ChunkCoord3D> uniq;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (const auto& nd : explored_nodes_) {
            uniq.insert(ChunkCoord3D{floor_div(nd.pos_mm.x, kChunkExtentMm), floor_div(nd.pos_mm.y, kChunkExtentMm),
                                     floor_div(nd.pos_mm.z, kChunkExtentMm)});
        }
    }
    return std::vector<ChunkCoord3D>(uniq.begin(), uniq.end());
}

std::vector<TimberShoringPost> InfiniteWorldStreamer::snapshot_shoring_posts() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return shoring_posts_;
}

std::vector<Vec3Mm> InfiniteWorldStreamer::snapshot_explored_node_positions() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::vector<Vec3Mm> out;
    out.reserve(explored_nodes_.size());
    for (const auto& nd : explored_nodes_)
        out.push_back(nd.pos_mm);
    return out;
}

Blake3Hash hash_chunk_mesh_entry(const ChunkMeshEntry& mesh) {
    std::vector<std::uint8_t> buf;
    buf.reserve(16u + mesh.vertices.size() * 24u + mesh.indices.size() * 4u);
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.vertices.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.indices.size()));
    append_u32_le(buf, static_cast<std::uint32_t>(mesh.lod));
    for (const auto& v : mesh.vertices) {
        append_u32_le(buf, canonical_f32_bits_mesh(v.x));
        append_u32_le(buf, canonical_f32_bits_mesh(v.y));
        append_u32_le(buf, canonical_f32_bits_mesh(v.z));
        append_u32_le(buf, canonical_f32_bits_mesh(v.nx));
        append_u32_le(buf, canonical_f32_bits_mesh(v.ny));
        append_u32_le(buf, canonical_f32_bits_mesh(v.nz));
    }
    for (const auto idx : mesh.indices)
        append_u32_le(buf, idx);
    return blake3_hash(buf);
}

geometry::SurfaceNetMesh InfiniteWorldStreamer::extract_chunk_raw_surface(ChunkCoord3D chunk, std::uint8_t lod,
                                                                          geometry::SurfaceExtractionStats* stats_out) {
    const Vec3Mm origin_mm{chunk.x * kChunkExtentMm, chunk.y * kChunkExtentMm, chunk.z * kChunkExtentMm};
    const std::int64_t delta_mm = (lod == 0u) ? static_cast<std::int64_t>(kContourCellMm)
                                              : ((lod == 1u) ? (static_cast<std::int64_t>(kContourCellMm) * 2LL)
                                                             : (static_cast<std::int64_t>(kContourCellMm) * 4LL));
    const std::int64_t halo_mm = delta_mm * 3LL;
    const AabbMm domain_mm{Vec3Mm{origin_mm.x - halo_mm, origin_mm.y - halo_mm, origin_mm.z - halo_mm},
                           Vec3Mm{origin_mm.x + kChunkExtentMm + halo_mm, origin_mm.y + kChunkExtentMm + halo_mm,
                                  origin_mm.z + kChunkExtentMm + halo_mm}};
    const auto nb = gather_neighbors_3x3x3_for_domain(chunk.x, chunk.y, chunk.z, &domain_mm, false);
    const auto& self_plan = nb[13];
    ChunkEvalAccelerator accel;
    accel.build(world_key_, macro_shift_, nb, domain_mm);

    EditsAround edits;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        edits = edits_around_locked(chunk);
    }
    const bool any_edits = unpack_around(edits);

    struct RawFieldCtx {
        const detail::ChunkEvalAccelerator* accel;
        const std::array<std::shared_ptr<const geometry::SparseChunkVolume>, 27>* nb_edits;
        const ChunkPlan* self_plan;
        ChunkCoord3D c;
        bool any_edits;
        detail::ChunkEvalAccelerator::CellMasks scope_masks{};
        bool has_scope{false};

        static void set_box_scope(void* ctx, const AabbMm* box_mm) {
            auto* r = static_cast<RawFieldCtx*>(ctx);
            r->has_scope = (box_mm != nullptr) && r->accel->build_box_masks(*box_mm, r->scope_masks);
        }
        static bool cert_box(void* ctx, const AabbMm* box_mm, float* out_val) {
            const auto* r = static_cast<const RawFieldCtx*>(ctx);
            if (box_mm == nullptr || out_val == nullptr) return false;
            if (r->any_edits) {
                const std::int64_t cx0 = floor_div(box_mm->min.x, kChunkExtentMm);
                const std::int64_t cy0 = floor_div(box_mm->min.y, kChunkExtentMm);
                const std::int64_t cz0 = floor_div(box_mm->min.z, kChunkExtentMm);
                const std::int64_t cx1 = floor_div(box_mm->max.x, kChunkExtentMm);
                const std::int64_t cy1 = floor_div(box_mm->max.y, kChunkExtentMm);
                const std::int64_t cz1 = floor_div(box_mm->max.z, kChunkExtentMm);
                for (std::int64_t ncz = cz0; ncz <= cz1; ++ncz) {
                    const std::int64_t dz = ncz - r->c.z;
                    if (dz < -1 || dz > 1) continue;
                    for (std::int64_t ncy = cy0; ncy <= cy1; ++ncy) {
                        const std::int64_t dy = ncy - r->c.y;
                        if (dy < -1 || dy > 1) continue;
                        for (std::int64_t ncx = cx0; ncx <= cx1; ++ncx) {
                            const std::int64_t dx = ncx - r->c.x;
                            if (dx < -1 || dx > 1) continue;
                            if ((*r->nb_edits)[static_cast<std::size_t>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1))]) {
                                return false;
                            }
                        }
                    }
                }
            }
            const auto [lo_mm, hi_mm] = r->accel->brick_interval_mm(*box_mm);
            if (hi_mm < 0LL) {
                *out_val = -16.384f;
                return true;
            }
            if (lo_mm > 0LL) {
                *out_val = 16.384f;
                return true;
            }
            return false;
        }
        static bool edit_lookup(void* ctx, Vec3Mm g_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept {
            const auto* r = static_cast<const RawFieldCtx*>(ctx);
            const std::int64_t dx = floor_div(g_mm.x, kChunkExtentMm) - r->c.x;
            const std::int64_t dy = floor_div(g_mm.y, kChunkExtentMm) - r->c.y;
            const std::int64_t dz = floor_div(g_mm.z, kChunkExtentMm) - r->c.z;
            if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1 && dz >= -1 && dz <= 1) {
                const auto& ev = (*r->nb_edits)[static_cast<std::size_t>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1))];
                if (ev) {
                    const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                                     floor_mod(g_mm.z, kChunkExtentMm)};
                    const std::int64_t sampled = ev->sample_mm(loc, base_mm);
                    if (sampled != base_mm) {
                        *out_mm = sampled;
                        return true;
                    }
                }
            }
            return false;
        }
        static float eval(void* ctx, Vec3Mm g_mm) {
            auto* r = static_cast<RawFieldCtx*>(ctx);
            const detail::SdfEditEvalHook hook =
                r->any_edits ? detail::SdfEditEvalHook{&RawFieldCtx::edit_lookup, r} : detail::SdfEditEvalHook{};
            if (r->has_scope) return r->accel->eval_mm_scoped(g_mm, r->scope_masks, hook);
            return static_cast<float>(r->accel->eval_mm_d(g_mm, nullptr, hook) * 0.001);
        }
        static geometry::SurfaceMaterialSample eval_mat(void* ctx, Vec3Mm g_mm, float, float, float) {
            const auto* r = static_cast<const RawFieldCtx*>(ctx);
            return surface_material(*r->accel, *r->self_plan, r->c, r->any_edits ? r->nb_edits : nullptr, g_mm);
        }
    };

    RawFieldCtx fctx{&accel, &edits.whole, self_plan.get(), chunk, any_edits};
    return geometry::extract_chunk_surface(chunk, origin_mm, lod, &RawFieldCtx::eval, &fctx, &RawFieldCtx::eval_mat,
                                           &fctx, &RawFieldCtx::set_box_scope, &RawFieldCtx::cert_box, stats_out);
}

geometry::SurfaceNetMesh InfiniteWorldStreamer::extract_hero_lod_region(ChunkCoord3D chunk, Vec3Mm local_origin_mm,
                                                                        int cells_per_axis,
                                                                        geometry::SurfaceExtractionStats* stats_out) {
    const Vec3Mm chunk_origin_mm{chunk.x * kChunkExtentMm, chunk.y * kChunkExtentMm, chunk.z * kChunkExtentMm};
    const Vec3Mm region_origin_mm{chunk_origin_mm.x + local_origin_mm.x, chunk_origin_mm.y + local_origin_mm.y,
                                  chunk_origin_mm.z + local_origin_mm.z};
    const std::int64_t span_mm = static_cast<std::int64_t>(std::max(1, cells_per_axis)) * geometry::kHeroLodCellMm;
    const std::int64_t halo_mm = geometry::kHeroLodCellMm * 3LL;
    const AabbMm domain_mm{
        Vec3Mm{region_origin_mm.x - halo_mm, region_origin_mm.y - halo_mm, region_origin_mm.z - halo_mm},
        Vec3Mm{region_origin_mm.x + span_mm + halo_mm, region_origin_mm.y + span_mm + halo_mm,
               region_origin_mm.z + span_mm + halo_mm}};
    const auto nb = gather_neighbors_3x3x3_for_domain(chunk.x, chunk.y, chunk.z, &domain_mm, false);
    const auto& self_plan = nb[13];
    ChunkEvalAccelerator accel;
    accel.build(world_key_, macro_shift_, nb, domain_mm);

    EditsAround edits;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        edits = edits_around_locked(chunk);
    }
    const bool any_edits = unpack_around(edits);

    struct HeroFieldCtx {
        const detail::ChunkEvalAccelerator* accel;
        const std::array<std::shared_ptr<const geometry::SparseChunkVolume>, 27>* nb_edits;
        const ChunkPlan* self_plan;
        ChunkCoord3D c;
        bool any_edits;

        static bool cert_box(void* ctx, const AabbMm* box_mm, float* out_val) {
            const auto* h = static_cast<const HeroFieldCtx*>(ctx);
            if (box_mm == nullptr || out_val == nullptr || h->any_edits) return false;
            const auto [lo_mm, hi_mm] = h->accel->brick_interval_mm(*box_mm);
            if (hi_mm < 0LL) {
                *out_val = -16.384f;
                return true;
            }
            if (lo_mm > 0LL) {
                *out_val = 16.384f;
                return true;
            }
            return false;
        }
        static bool edit_lookup(void* ctx, Vec3Mm g_mm, std::int64_t base_mm, std::int64_t* out_mm) noexcept {
            const auto* h = static_cast<const HeroFieldCtx*>(ctx);
            const std::int64_t dx = floor_div(g_mm.x, kChunkExtentMm) - h->c.x;
            const std::int64_t dy = floor_div(g_mm.y, kChunkExtentMm) - h->c.y;
            const std::int64_t dz = floor_div(g_mm.z, kChunkExtentMm) - h->c.z;
            if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1 && dz >= -1 && dz <= 1) {
                const auto& ev = (*h->nb_edits)[static_cast<std::size_t>((dz + 1) * 9 + (dy + 1) * 3 + (dx + 1))];
                if (ev) {
                    const Vec3Mm loc{floor_mod(g_mm.x, kChunkExtentMm), floor_mod(g_mm.y, kChunkExtentMm),
                                     floor_mod(g_mm.z, kChunkExtentMm)};
                    const std::int64_t sampled = ev->sample_mm(loc, base_mm);
                    if (sampled != base_mm) {
                        *out_mm = sampled;
                        return true;
                    }
                }
            }
            return false;
        }
        static float eval(void* ctx, Vec3Mm g_mm) {
            auto* h = static_cast<HeroFieldCtx*>(ctx);
            const detail::SdfEditEvalHook hook =
                h->any_edits ? detail::SdfEditEvalHook{&HeroFieldCtx::edit_lookup, h} : detail::SdfEditEvalHook{};
            return static_cast<float>(h->accel->eval_mm_d(g_mm, nullptr, hook) * 0.001);
        }
        static geometry::SurfaceMaterialSample eval_mat(void* ctx, Vec3Mm g_mm, float, float, float) {
            const auto* h = static_cast<const HeroFieldCtx*>(ctx);
            return surface_material(*h->accel, *h->self_plan, h->c, h->any_edits ? h->nb_edits : nullptr, g_mm);
        }
    };

    HeroFieldCtx fctx{&accel, &edits.whole, self_plan.get(), chunk, any_edits};
    return geometry::extract_hero_lod_surface(chunk, region_origin_mm, cells_per_axis, &HeroFieldCtx::eval, &fctx,
                                              &HeroFieldCtx::eval_mat, &fctx, nullptr, &HeroFieldCtx::cert_box,
                                              stats_out);
}

bool InfiniteWorldStreamer::compact_chunk_deltas(world::World& w, ChunkCoord3D c) {
    auto it = w.Dcal.sdf_edits.find(c);
    if (it == w.Dcal.sdf_edits.end() || it->second.size() <= geometry::kMaxDeltaChainLength) {
        return false;
    }
    const auto nb = gather_neighbors_3x3x3(c.x, c.y, c.z);
    const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
    ChunkEvalAccelerator accel;
    accel.build(world_key_, macro_shift_, nb,
                AabbMm{Vec3Mm{origin_mm.x - 256LL, origin_mm.y - 256LL, origin_mm.z - 256LL},
                       Vec3Mm{origin_mm.x + kChunkExtentMm + 256LL, origin_mm.y + kChunkExtentMm + 256LL,
                              origin_mm.z + kChunkExtentMm + 256LL}});

    std::shared_ptr<geometry::SparseChunkVolume> vol;
    std::size_t start_idx = 0u;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto ait = applied_dcal_counts_.find(c); ait != applied_dcal_counts_.end() && ait->second > 0u) {
            if (const auto edits = edits_of_locked(c)) {
                vol = edits->clone();
                start_idx = std::min(ait->second, it->second.size());
            }
        }
    }
    if (!vol) {
        if (auto vit = w.V.chunks.find(c); vit != w.V.chunks.end() && vit->second) {
            vol = vit->second->clone();
        }
    }
    if (!vol) {
        vol = std::make_shared<geometry::SparseChunkVolume>();
        vol->certify_bricks_interval_hierarchical([&](const AabbMm& local_box) {
            return accel.brick_interval_mm(AabbMm{
                Vec3Mm{origin_mm.x + local_box.min.x, origin_mm.y + local_box.min.y, origin_mm.z + local_box.min.z},
                Vec3Mm{origin_mm.x + local_box.max.x, origin_mm.y + local_box.max.y, origin_mm.z + local_box.max.z}});
        });
    }
    auto base_eval = [&](Vec3Mm local_mm) -> std::int64_t {
        const Vec3Mm g_mm{origin_mm.x + local_mm.x, origin_mm.y + local_mm.y, origin_mm.z + local_mm.z};
        return static_cast<std::int64_t>(std::llround(accel.eval_mm_d_impl<false>(g_mm)));
    };
    for (std::size_t di = start_idx; di < it->second.size(); ++di) {
        vol->apply_edit(it->second[di], base_eval);
    }
    vol->compact_delta_chain();
    it->second.clear();
    w.V.chunks[c] = vol->clone();
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        put_edits_locked(c, std::move(vol));
        applied_dcal_counts_[c] = 0u;
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    outdate_meshes_locked(ChunkCoord3D{c.x + dx, c.y + dy, c.z + dz});
                }
            }
        }
    }
    return true;
}

bool InfiniteWorldStreamer::compact_overflowing_dcal_chunks(world::World& w) {
    std::vector<ChunkCoord3D> dirty;
    for (const auto& [cc, chain] : w.Dcal.sdf_edits) {
        if (chain.size() > geometry::kMaxDeltaChainLength) {
            dirty.push_back(cc);
        }
    }
    bool compacted_any = false;
    for (const ChunkCoord3D& cc : dirty) {
        if (compact_chunk_deltas(w, cc)) compacted_any = true;
    }
    return compacted_any;
}

std::optional<Vec3Mm> InfiniteWorldStreamer::changed_rock_around_locked(float lx_m, float ly_m, float lz_m) const {
    constexpr std::int64_t kStepMm = 2LL * geometry::kHeroLodCellMm;
    constexpr std::int64_t kBesideMm = kBrickExtentMm / 2LL; // So that no brick slips between two corners
    const Vec3Mm eye{std::llround(static_cast<double>(lx_m) * 1000.0), std::llround(static_cast<double>(ly_m) * 1000.0),
                     std::llround(static_cast<double>(lz_m) * 1000.0)};
    bool changed = false;
    for (int corner = 0; corner < 8 && !changed; ++corner) {
        const Vec3Mm at{eye.x + ((corner & 1) != 0 ? kBesideMm : -kBesideMm),
                        eye.y + ((corner & 2) != 0 ? kBesideMm : -kBesideMm),
                        eye.z + ((corner & 4) != 0 ? kBesideMm : -kBesideMm)};
        const ChunkCoord3D in{floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm),
                              floor_div(at.z, kChunkExtentMm)};
        const auto edits = edits_of_locked({origin_chunk_.x + in.x, origin_chunk_.y + in.y, origin_chunk_.z + in.z});
        std::int64_t d_mm = 0;
        changed = edits &&
                  edits->try_sample_override_mm(
                      {at.x - in.x * kChunkExtentMm, at.y - in.y * kChunkExtentMm, at.z - in.z * kChunkExtentMm}, d_mm);
    }
    if (!changed) return std::nullopt;
    const auto step = [](std::int64_t at) { return floor_div(at + kStepMm / 2LL, kStepMm) * kStepMm; };
    return Vec3Mm{step(eye.x), step(eye.y), step(eye.z)};
}

bool InfiniteWorldStreamer::has_fine_patch_locked() const {
    return hero_lod_mesh_ && hero_lod_mesh_->coord == origin_chunk_ &&
           hero_lod_mesh_->edit_epoch == chunk_self_epoch(chunk_edit_epoch_, origin_chunk_) &&
           hero_lod_mesh_->changed_around_mm == changed_around_mm_;
}

InfiniteWorldStreamer::HeroLodMeshEntry
InfiniteWorldStreamer::build_hero_lod_mesh_entry(ChunkCoord3D c, std::optional<Vec3Mm> changed_around_mm) {
    HeroLodMeshEntry entry{};
    entry.coord = c;
    entry.changed_around_mm = changed_around_mm;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        entry.edit_epoch = chunk_self_epoch(chunk_edit_epoch_, c);
    }
    const auto plan = ensure_plan(c.x, c.y, c.z);
    if (!plan) return entry;

    Vec3Mm focus_mm{};
    bool has_focus = changed_around_mm.has_value();
    if (has_focus) {
        focus_mm = *changed_around_mm;
    } else if (!plan->solid_speleothems.empty()) {
        const auto& sp = plan->solid_speleothems.front();
        focus_mm = Vec3Mm{math::fast_llround_i64(static_cast<double>(sp.ax) * 1000.0),
                          math::fast_llround_i64(static_cast<double>(sp.ay) * 1000.0),
                          math::fast_llround_i64(static_cast<double>(sp.az) * 1000.0)};
        has_focus = true;
    } else if (plan->csg_root != geometry::SdfGraph::kInvalidNode) {
        focus_mm = Vec3Mm{(plan->csg_bounds_mm.min.x + plan->csg_bounds_mm.max.x) / 2LL,
                          (plan->csg_bounds_mm.min.y + plan->csg_bounds_mm.max.y) / 2LL,
                          (plan->csg_bounds_mm.min.z + plan->csg_bounds_mm.max.z) / 2LL};
        has_focus = true;
    }
    if (!has_focus) return entry;

    constexpr int kHeroCells = 16;
    constexpr std::int64_t kHalfSpanMm = (kHeroCells * geometry::kHeroLodCellMm) / 2LL;
    auto snap_origin_axis = [&](std::int64_t center_mm) noexcept -> std::int64_t {
        const std::int64_t snapped =
            floor_div(center_mm - kHalfSpanMm, geometry::kHeroLodCellMm) * geometry::kHeroLodCellMm;
        if (changed_around_mm) return snapped; // It may reach into the next chunk, as what the player digs does.
        return std::clamp<std::int64_t>(snapped, 2'048LL,
                                        kChunkExtentMm - kHeroCells * geometry::kHeroLodCellMm - 2'048LL);
    };
    entry.local_origin_mm =
        Vec3Mm{snap_origin_axis(focus_mm.x), snap_origin_axis(focus_mm.y), snap_origin_axis(focus_mm.z)};

    const auto sn = extract_hero_lod_region(c, entry.local_origin_mm, kHeroCells);
    if (sn.vertices.empty() || sn.indices.empty()) return entry;

    const float ox_m = static_cast<float>(entry.local_origin_mm.x) * 0.001f;
    const float oy_m = static_cast<float>(entry.local_origin_mm.y) * 0.001f;
    const float oz_m = static_cast<float>(entry.local_origin_mm.z) * 0.001f;
    entry.vertices.reserve(sn.vertices.size());
    for (const auto& v : sn.vertices) {
        entry.vertices.push_back(render::GpuPresentationVertex{
            ox_m + v.x + v.nx * 0.003f, oy_m + v.y + v.ny * 0.003f, oz_m + v.z + v.nz * 0.003f, v.nx, v.ny, v.nz,
            100.0f + static_cast<float>(v.mat_id), v.ao, v.r, v.g, v.b, v.a});
    }
    entry.indices = sn.indices;
    return entry;
}

std::size_t InfiniteWorldStreamer::resident_hero_lod_vertex_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return hero_lod_mesh_ ? hero_lod_mesh_->vertices.size() : 0u;
}

WorldGeometryHashReport hash_canonical_world_geometry(const Seed128& seed) {
    InfiniteWorldStreamer streamer(seed, 0u);
    const std::array<ChunkCoord3D, 4> chunks = {{{0, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}}};
    std::vector<std::uint8_t> sdf_bytes;
    std::array<std::vector<std::uint8_t>, 3> lod_hashes{};
    std::vector<std::uint8_t> walk_hashes;
    WorldGeometryHashReport report{};
    report.chunks = static_cast<std::int64_t>(chunks.size());

    for (const auto& c : chunks) {
        std::array<std::shared_ptr<const ChunkPlan>, 27> nb{};
        int nidx = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    nb[static_cast<std::size_t>(nidx++)] = streamer.ensure_plan(c.x + dx, c.y + dy, c.z + dz);
                }
            }
        }
        const std::int64_t ox_mm = c.x * kChunkExtentMm;
        const std::int64_t oy_mm = c.y * kChunkExtentMm;
        const std::int64_t oz_mm = c.z * kChunkExtentMm;
        for (int iz = 0; iz < 5; ++iz) {
            for (int iy = 0; iy < 5; ++iy) {
                for (int ix = 0; ix < 5; ++ix) {
                    std::uint16_t mat_id = 0;
                    const Vec3Mm pt_mm{ox_mm + static_cast<std::int64_t>(ix) * 8192LL,
                                       oy_mm + static_cast<std::int64_t>(iy) * 8192LL,
                                       oz_mm + static_cast<std::int64_t>(iz) * 8192LL};
                    const float d = streamer.eval_world_sdf_mm(pt_mm, nb, &mat_id);
                    append_u32_le(sdf_bytes, canonical_f32_bits_mesh(d));
                    append_u16_le(sdf_bytes, mat_id);
                }
            }
        }
        for (std::uint8_t lod = 0; lod < 3u; ++lod) {
            const auto mesh = streamer.build_chunk_mesh(c.x, c.y, c.z, lod);
            const Blake3Hash mh = hash_chunk_mesh_entry(mesh);
            lod_hashes[lod].insert(lod_hashes[lod].end(), mh.begin(), mh.end());
            report.lod_verts[lod] += static_cast<std::int64_t>(mesh.vertices.size());
            report.lod_tris[lod] += static_cast<std::int64_t>(mesh.indices.size() / 3u);
        }
        const auto tile = streamer.build_walk_tile(streamer.walk_ground_of(c));
        const Blake3Hash th = tile->hash();
        walk_hashes.insert(walk_hashes.end(), th.begin(), th.end());
        report.walk_polygons += static_cast<std::int64_t>(tile->polygons.size());
    }
    report.walk_tile_hash = blake3_hash(walk_hashes);
    report.sdf_hash = blake3_hash(sdf_bytes);
    for (std::size_t lod = 0; lod < 3u; ++lod) {
        report.lod_mesh_hashes[lod] = blake3_hash(lod_hashes[lod]);
    }
    return report;
}

} // namespace islwe::runtime
