#include "islwe/geometry/sparse_volume.hpp"

#include <algorithm>
#include <limits>

namespace islwe::geometry {

namespace {

inline std::int16_t clamp_dist16(std::int64_t d) noexcept {
    return static_cast<std::int16_t>(std::clamp<std::int64_t>(d, -32767LL, 32767LL));
}

// Returns V3 solid-negative signed distance for primitive: > 0 inside primitive, < 0 outside.
inline std::int64_t eval_edit_primitive_mm(const SdfEditDelta& delta, Vec3Mm p) noexcept {
    const std::int64_t dx = p.x - delta.local_center_mm.x;
    const std::int64_t dy = p.y - delta.local_center_mm.y;
    const std::int64_t dz = p.z - delta.local_center_mm.z;
    if (delta.kind == SdfEditKind::CarveBox || delta.kind == SdfEditKind::PlaceMasonry) {
        const std::int64_t qx = (dx < 0 ? -dx : dx) - delta.half_extents_mm.x;
        const std::int64_t qy = (dy < 0 ? -dy : dy) - delta.half_extents_mm.y;
        const std::int64_t qz = (dz < 0 ? -dz : dz) - delta.half_extents_mm.z;
        const std::int64_t ox = std::max<std::int64_t>(qx, 0LL);
        const std::int64_t oy = std::max<std::int64_t>(qy, 0LL);
        const std::int64_t oz = std::max<std::int64_t>(qz, 0LL);
        const WideInt128 sq = wide_add(wide_add(wide_mul_i64(ox, ox), wide_mul_i64(oy, oy)), wide_mul_i64(oz, oz));
        return -(static_cast<std::int64_t>(isqrt128(sq)) + std::min<std::int64_t>(std::max({qx, qy, qz}), 0LL));
    }
    const WideInt128 sq = wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
    return static_cast<std::int64_t>(delta.radius_mm) - static_cast<std::int64_t>(isqrt128(sq));
}

} // namespace

SparseChunkVolume::SparseChunkVolume() {
    tags_.fill(BrickTag::ProceduralImplicit);
}

void SparseChunkVolume::clear() {
    tags_.fill(BrickTag::ProceduralImplicit);
    for (auto& b : bricks_)
        b.reset();
    materialized_count_ = 0;
    edit_log_.clear();
}

std::shared_ptr<SparseChunkVolume> SparseChunkVolume::clone() const {
    auto copy = std::make_shared<SparseChunkVolume>();
    copy->tags_ = tags_;
    copy->materialized_count_ = materialized_count_;
    copy->edit_log_ = edit_log_;
    for (std::size_t i = 0; i < kBricksPerChunk; ++i) {
        if (bricks_[i]) {
            copy->bricks_[i] = std::make_unique<VoxelBrick>(*bricks_[i]);
        }
    }
    return copy;
}

BrickTag SparseChunkVolume::brick_tag(int bx, int by, int bz) const noexcept {
    if (bx < 0 || bx >= kBricksPerChunkAxis || by < 0 || by >= kBricksPerChunkAxis || bz < 0 ||
        bz >= kBricksPerChunkAxis) {
        return BrickTag::HomogeneousSolid;
    }
    return tags_[brick_index(bx, by, bz)];
}

void SparseChunkVolume::apply_edit(const SdfEditDelta& delta, const ProceduralEvalFn& base_eval) {
    edit_log_.push_back(delta);

    const std::int64_t pad =
        (delta.kind == SdfEditKind::CarveBox || delta.kind == SdfEditKind::PlaceMasonry)
            ? (std::max({delta.half_extents_mm.x, delta.half_extents_mm.y, delta.half_extents_mm.z}) + 256LL)
            : (static_cast<std::int64_t>(delta.radius_mm) + 256LL);

    const int bx0 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.x - pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));
    const int bx1 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.x + pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));
    const int by0 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.y - pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));
    const int by1 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.y + pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));
    const int bz0 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.z - pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));
    const int bz1 = static_cast<int>(std::clamp<std::int64_t>(floor_div(delta.local_center_mm.z + pad, kBrickExtentMm),
                                                              0LL, kBricksPerChunkAxis - 1LL));

    for (int bz = bz0; bz <= bz1; ++bz) {
        for (int by = by0; by <= by1; ++by) {
            for (int bx = bx0; bx <= bx1; ++bx) {
                const std::size_t bi = brick_index(bx, by, bz);
                if (tags_[bi] != BrickTag::Materialized) {
                    const BrickTag prev_tag = tags_[bi];
                    bricks_[bi] = std::make_unique<VoxelBrick>();
                    VoxelBrick& br = *bricks_[bi];
                    if (prev_tag == BrickTag::HomogeneousSolid || prev_tag == BrickTag::HomogeneousVoid) {
                        const std::int16_t fill_d = (prev_tag == BrickTag::HomogeneousSolid) ? -16384 : 16384;
                        br.dist_mm.fill(fill_d);
                        br.mat_id.fill(0);
                    } else {
                        for (int vz = 0; vz < kVoxelsPerBrickAxis; ++vz) {
                            for (int vy = 0; vy < kVoxelsPerBrickAxis; ++vy) {
                                for (int vx = 0; vx < kVoxelsPerBrickAxis; ++vx) {
                                    const Vec3Mm vp{static_cast<std::int64_t>(bx * kBrickExtentMm + vx * kBrickVoxelMm +
                                                                              kBrickVoxelMm / 2),
                                                    static_cast<std::int64_t>(by * kBrickExtentMm + vy * kBrickVoxelMm +
                                                                              kBrickVoxelMm / 2),
                                                    static_cast<std::int64_t>(bz * kBrickExtentMm + vz * kBrickVoxelMm +
                                                                              kBrickVoxelMm / 2)};
                                    const std::size_t vi = voxel_index(vx, vy, vz);
                                    br.dist_mm[vi] = clamp_dist16(base_eval ? base_eval(vp) : -16384LL);
                                    br.mat_id[vi] = 0;
                                }
                            }
                        }
                    }
                    tags_[bi] = BrickTag::Materialized;
                    ++materialized_count_;
                }

                VoxelBrick& br = *bricks_[bi];
                for (int vz = 0; vz < kVoxelsPerBrickAxis; ++vz) {
                    for (int vy = 0; vy < kVoxelsPerBrickAxis; ++vy) {
                        for (int vx = 0; vx < kVoxelsPerBrickAxis; ++vx) {
                            const Vec3Mm vp{
                                static_cast<std::int64_t>(bx * kBrickExtentMm + vx * kBrickVoxelMm + kBrickVoxelMm / 2),
                                static_cast<std::int64_t>(by * kBrickExtentMm + vy * kBrickVoxelMm + kBrickVoxelMm / 2),
                                static_cast<std::int64_t>(bz * kBrickExtentMm + vz * kBrickVoxelMm +
                                                          kBrickVoxelMm / 2)};
                            const std::int64_t d_prim = eval_edit_primitive_mm(delta, vp);
                            const std::size_t vi = voxel_index(vx, vy, vz);
                            const std::int64_t d_cur = br.dist_mm[vi];
                            switch (delta.kind) {
                            case SdfEditKind::CarveSphere:
                            case SdfEditKind::CarveBox:
                                // Carve void (d > 0): max(d_cur, d_prim)
                                if (d_prim > d_cur) {
                                    br.dist_mm[vi] = clamp_dist16(d_prim);
                                    if (delta.mat_id != 0) br.mat_id[vi] = delta.mat_id;
                                }
                                break;
                            case SdfEditKind::DepositTalus:
                            case SdfEditKind::PlaceMasonry: {
                                // Deposit solid (d < 0): min(d_cur, -d_prim) turns void (d>0) into solid (d<0) inside
                                // prim
                                const std::int64_t d_solid = -d_prim;
                                if (d_solid < d_cur) {
                                    br.dist_mm[vi] = clamp_dist16(d_solid);
                                    br.mat_id[vi] = delta.mat_id;
                                }
                                break;
                            }
                            case SdfEditKind::ChalkBlaze:
                                if (d_prim >= 0) {
                                    br.mat_id[vi] = delta.mat_id;
                                }
                                break;
                            }
                        }
                    }
                }

                // Collapse uniform far-solid (<= -16384) / far-void (>= +16384) bricks and free RAM (§7.1)
                bool all_solid = true;
                bool all_void = true;
                for (std::size_t vi = 0; vi < br.dist_mm.size(); ++vi) {
                    if (br.mat_id[vi] != 0) {
                        all_solid = false;
                        all_void = false;
                        break;
                    }
                    if (br.dist_mm[vi] > -16384) all_solid = false;
                    if (br.dist_mm[vi] < 16384) all_void = false;
                    if (!all_solid && !all_void) break;
                }
                if (all_solid || all_void) {
                    bricks_[bi].reset();
                    tags_[bi] = all_solid ? BrickTag::HomogeneousSolid : BrickTag::HomogeneousVoid;
                    if (materialized_count_ > 0) --materialized_count_;
                }
            }
        }
    }
}

std::int64_t SparseChunkVolume::sample_mm(Vec3Mm local_mm, std::int64_t procedural_d_mm,
                                          std::uint16_t* mat_id_out) const noexcept {
    if (local_mm.x < 0 || local_mm.x >= kChunkExtentMm || local_mm.y < 0 || local_mm.y >= kChunkExtentMm ||
        local_mm.z < 0 || local_mm.z >= kChunkExtentMm) {
        return procedural_d_mm;
    }
    const int bx = static_cast<int>(floor_div(local_mm.x, kBrickExtentMm));
    const int by = static_cast<int>(floor_div(local_mm.y, kBrickExtentMm));
    const int bz = static_cast<int>(floor_div(local_mm.z, kBrickExtentMm));
    const std::size_t bi = brick_index(bx, by, bz);

    switch (tags_[bi]) {
    case BrickTag::ProceduralImplicit:
        return procedural_d_mm;
    case BrickTag::HomogeneousSolid:
        return -16'384LL;
    case BrickTag::HomogeneousVoid:
        return 16'384LL;
    case BrickTag::Materialized: {
        const int vx = static_cast<int>(floor_div(floor_mod(local_mm.x, kBrickExtentMm), kBrickVoxelMm));
        const int vy = static_cast<int>(floor_div(floor_mod(local_mm.y, kBrickExtentMm), kBrickVoxelMm));
        const int vz = static_cast<int>(floor_div(floor_mod(local_mm.z, kBrickExtentMm), kBrickVoxelMm));
        const std::size_t vi = voxel_index(vx, vy, vz);
        if (mat_id_out && bricks_[bi]->mat_id[vi] != 0) {
            *mat_id_out = bricks_[bi]->mat_id[vi];
        }
        return static_cast<std::int64_t>(bricks_[bi]->dist_mm[vi]);
    }
    }
    return procedural_d_mm;
}

} // namespace islwe::geometry
