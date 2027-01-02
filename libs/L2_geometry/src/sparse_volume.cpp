#include "islwe/geometry/sparse_volume.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <string>
#include <utility>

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
    edit_touched_.fill(0u);
}

void SparseChunkVolume::clear() {
    tags_.fill(BrickTag::ProceduralImplicit);
    edit_touched_.fill(0u);
    for (auto& b : bricks_)
        b.reset();
    materialized_count_ = 0;
    compaction_count_ = 0;
    compacted_edit_count_ = 0;
    edit_log_.clear();
    compacted_hash_.reset();
}

std::shared_ptr<SparseChunkVolume> SparseChunkVolume::clone() const {
    auto copy = std::make_shared<SparseChunkVolume>();
    copy->tags_ = tags_;
    copy->edit_touched_ = edit_touched_;
    copy->materialized_count_ = materialized_count_;
    copy->compaction_count_ = compaction_count_;
    copy->compacted_edit_count_ = compacted_edit_count_;
    copy->edit_log_ = edit_log_;
    for (std::size_t i = 0; i < kBricksPerChunk; ++i) {
        if (bricks_[i]) {
            copy->bricks_[i] = std::make_unique<VoxelBrick>(*bricks_[i]);
        }
    }
    return copy;
}

std::size_t SparseChunkVolume::certified_solid_brick_count() const noexcept {
    std::size_t count = 0;
    for (const auto tag : tags_) {
        if (tag == BrickTag::ConstantSolid) ++count;
    }
    return count;
}

std::size_t SparseChunkVolume::certified_void_brick_count() const noexcept {
    std::size_t count = 0;
    for (const auto tag : tags_) {
        if (tag == BrickTag::ConstantVoid) ++count;
    }
    return count;
}

std::size_t SparseChunkVolume::procedural_brick_count() const noexcept {
    std::size_t count = 0;
    for (const auto tag : tags_) {
        if (tag == BrickTag::ProceduralImplicit) ++count;
    }
    return count;
}

void SparseChunkVolume::certify_bricks(const ProceduralEvalFn& base_eval, std::int64_t lipschitz_q16) {
    compacted_hash_.reset();
    if (!base_eval) return;
    const std::int64_t l_q16 = std::max<std::int64_t>(lipschitz_q16, 65536LL);
    const std::int64_t cert_margin_mm = ((kBrickHalfDiagCeilMm * l_q16 + 65535LL) >> 16) + 1LL;
    for (int bz = 0; bz < kBricksPerChunkAxis; ++bz) {
        for (int by = 0; by < kBricksPerChunkAxis; ++by) {
            for (int bx = 0; bx < kBricksPerChunkAxis; ++bx) {
                const std::size_t bi = brick_index(bx, by, bz);
                if (tags_[bi] != BrickTag::ProceduralImplicit || edit_touched_[bi] != 0u) continue;
                const Vec3Mm center{static_cast<std::int64_t>(bx * kBrickExtentMm + kBrickExtentMm / 2),
                                    static_cast<std::int64_t>(by * kBrickExtentMm + kBrickExtentMm / 2),
                                    static_cast<std::int64_t>(bz * kBrickExtentMm + kBrickExtentMm / 2)};
                const std::int64_t d_c = base_eval(center);
                if (d_c < -cert_margin_mm) {
                    tags_[bi] = BrickTag::ConstantSolid;
                } else if (d_c > cert_margin_mm) {
                    tags_[bi] = BrickTag::ConstantVoid;
                }
            }
        }
    }
}

void SparseChunkVolume::certify_bricks_interval(const BrickIntervalFn& interval_fn) {
    compacted_hash_.reset();
    if (!interval_fn) return;
    for (int bz = 0; bz < kBricksPerChunkAxis; ++bz) {
        for (int by = 0; by < kBricksPerChunkAxis; ++by) {
            for (int bx = 0; bx < kBricksPerChunkAxis; ++bx) {
                const std::size_t bi = brick_index(bx, by, bz);
                if (tags_[bi] != BrickTag::ProceduralImplicit || edit_touched_[bi] != 0u) continue;
                const Vec3Mm bmin{static_cast<std::int64_t>(bx * kBrickExtentMm),
                                  static_cast<std::int64_t>(by * kBrickExtentMm),
                                  static_cast<std::int64_t>(bz * kBrickExtentMm)};
                const Vec3Mm bmax{bmin.x + kBrickExtentMm, bmin.y + kBrickExtentMm, bmin.z + kBrickExtentMm};
                const auto [d_min, d_max] = interval_fn(AabbMm{bmin, bmax});
                if (d_max < 0LL) {
                    tags_[bi] = BrickTag::ConstantSolid;
                } else if (d_min > 0LL) {
                    tags_[bi] = BrickTag::ConstantVoid;
                }
            }
        }
    }
}

void SparseChunkVolume::certify_bricks_interval_hierarchical(const BrickIntervalFn& interval_fn) {
    compacted_hash_.reset();
    if (!interval_fn) return;
    constexpr int kOctExtentMm = kBrickExtentMm * 4;
    constexpr int kSuperExtentMm = kBrickExtentMm * 2;
    for (int obz = 0; obz < kBricksPerChunkAxis; obz += 4) {
        for (int oby = 0; oby < kBricksPerChunkAxis; oby += 4) {
            for (int obx = 0; obx < kBricksPerChunkAxis; obx += 4) {
                bool oct_candidate = true;
                for (int dz = 0; dz < 4 && oct_candidate; ++dz) {
                    for (int dy = 0; dy < 4 && oct_candidate; ++dy) {
                        for (int dx = 0; dx < 4; ++dx) {
                            const std::size_t bi = brick_index(obx + dx, oby + dy, obz + dz);
                            if (tags_[bi] != BrickTag::ProceduralImplicit || edit_touched_[bi] != 0u) {
                                oct_candidate = false;
                                break;
                            }
                        }
                    }
                }
                if (oct_candidate) {
                    const Vec3Mm omin{static_cast<std::int64_t>(obx * kBrickExtentMm),
                                      static_cast<std::int64_t>(oby * kBrickExtentMm),
                                      static_cast<std::int64_t>(obz * kBrickExtentMm)};
                    const Vec3Mm omax{omin.x + kOctExtentMm, omin.y + kOctExtentMm, omin.z + kOctExtentMm};
                    const auto [od_min, od_max] = interval_fn(AabbMm{omin, omax});
                    if (od_max < 0LL || od_min > 0LL) {
                        const BrickTag tag = (od_max < 0LL) ? BrickTag::ConstantSolid : BrickTag::ConstantVoid;
                        for (int dz = 0; dz < 4; ++dz) {
                            for (int dy = 0; dy < 4; ++dy) {
                                for (int dx = 0; dx < 4; ++dx) {
                                    tags_[brick_index(obx + dx, oby + dy, obz + dz)] = tag;
                                }
                            }
                        }
                        continue;
                    }
                }
                for (int sbz = obz; sbz < obz + 4; sbz += 2) {
                    for (int sby = oby; sby < oby + 4; sby += 2) {
                        for (int sbx = obx; sbx < obx + 4; sbx += 2) {
                            bool all_candidate = true;
                            for (int dz = 0; dz < 2 && all_candidate; ++dz) {
                                for (int dy = 0; dy < 2 && all_candidate; ++dy) {
                                    for (int dx = 0; dx < 2; ++dx) {
                                        const std::size_t bi = brick_index(sbx + dx, sby + dy, sbz + dz);
                                        if (tags_[bi] != BrickTag::ProceduralImplicit || edit_touched_[bi] != 0u) {
                                            all_candidate = false;
                                            break;
                                        }
                                    }
                                }
                            }
                            if (all_candidate) {
                                const Vec3Mm smin{static_cast<std::int64_t>(sbx * kBrickExtentMm),
                                                  static_cast<std::int64_t>(sby * kBrickExtentMm),
                                                  static_cast<std::int64_t>(sbz * kBrickExtentMm)};
                                const Vec3Mm smax{smin.x + kSuperExtentMm, smin.y + kSuperExtentMm,
                                                  smin.z + kSuperExtentMm};
                                const auto [sd_min, sd_max] = interval_fn(AabbMm{smin, smax});
                                if (sd_max < 0LL || sd_min > 0LL) {
                                    const BrickTag tag =
                                        (sd_max < 0LL) ? BrickTag::ConstantSolid : BrickTag::ConstantVoid;
                                    for (int dz = 0; dz < 2; ++dz) {
                                        for (int dy = 0; dy < 2; ++dy) {
                                            for (int dx = 0; dx < 2; ++dx) {
                                                tags_[brick_index(sbx + dx, sby + dy, sbz + dz)] = tag;
                                            }
                                        }
                                    }
                                    continue;
                                }
                            }
                            for (int dz = 0; dz < 2; ++dz) {
                                for (int dy = 0; dy < 2; ++dy) {
                                    for (int dx = 0; dx < 2; ++dx) {
                                        const int bx = sbx + dx;
                                        const int by = sby + dy;
                                        const int bz = sbz + dz;
                                        const std::size_t bi = brick_index(bx, by, bz);
                                        if (tags_[bi] != BrickTag::ProceduralImplicit || edit_touched_[bi] != 0u)
                                            continue;
                                        const Vec3Mm bmin{static_cast<std::int64_t>(bx * kBrickExtentMm),
                                                          static_cast<std::int64_t>(by * kBrickExtentMm),
                                                          static_cast<std::int64_t>(bz * kBrickExtentMm)};
                                        const Vec3Mm bmax{bmin.x + kBrickExtentMm, bmin.y + kBrickExtentMm,
                                                          bmin.z + kBrickExtentMm};
                                        const auto [d_min, d_max] = interval_fn(AabbMm{bmin, bmax});
                                        if (d_max < 0LL) {
                                            tags_[bi] = BrickTag::ConstantSolid;
                                        } else if (d_min > 0LL) {
                                            tags_[bi] = BrickTag::ConstantVoid;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

bool SparseChunkVolume::same_edited_ground(const SparseChunkVolume& other, int bx, int by, int bz) const noexcept {
    const std::size_t bi = brick_index(bx, by, bz);
    // As in try_sample_override_mm: a brick that was only certified says nothing.
    const auto edited = [bi](const SparseChunkVolume& v) {
        const BrickTag tag = v.tags_[bi];
        const bool certified = tag != BrickTag::Materialized && v.edit_touched_[bi] == 0u;
        return certified ? BrickTag::ProceduralImplicit : tag;
    };
    const BrickTag tag = edited(*this);
    if (tag != edited(other)) return false;
    return tag != BrickTag::Materialized || bricks_[bi]->dist_mm == other.bricks_[bi]->dist_mm;
}

bool SparseChunkVolume::is_brick_certified_constant(Vec3Mm local_mm, std::int64_t* certified_dist_mm) const noexcept {
    if (local_mm.x < 0 || local_mm.x >= kChunkExtentMm || local_mm.y < 0 || local_mm.y >= kChunkExtentMm ||
        local_mm.z < 0 || local_mm.z >= kChunkExtentMm) {
        return false;
    }
    const int bx = static_cast<int>(floor_div(local_mm.x, kBrickExtentMm));
    const int by = static_cast<int>(floor_div(local_mm.y, kBrickExtentMm));
    const int bz = static_cast<int>(floor_div(local_mm.z, kBrickExtentMm));
    const BrickTag t = tags_[brick_index(bx, by, bz)];
    if (t == BrickTag::ConstantSolid) {
        if (certified_dist_mm) *certified_dist_mm = -16'384LL;
        return true;
    }
    if (t == BrickTag::ConstantVoid) {
        if (certified_dist_mm) *certified_dist_mm = 16'384LL;
        return true;
    }
    return false;
}

void SparseChunkVolume::try_collapse_brick(std::size_t bi) noexcept {
    if (tags_[bi] != BrickTag::Materialized || !bricks_[bi]) return;
    const VoxelBrick& br = *bricks_[bi];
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

void SparseChunkVolume::compact_delta_chain() {
    compacted_hash_.reset();
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if (tags_[bi] == BrickTag::Materialized) {
            try_collapse_brick(bi);
        }
    }
    compacted_edit_count_ += edit_log_.size();
    edit_log_.clear();
    ++compaction_count_;
}

BrickTag SparseChunkVolume::brick_tag(int bx, int by, int bz) const noexcept {
    if (bx < 0 || bx >= kBricksPerChunkAxis || by < 0 || by >= kBricksPerChunkAxis || bz < 0 ||
        bz >= kBricksPerChunkAxis) {
        return BrickTag::HomogeneousSolid;
    }
    return tags_[brick_index(bx, by, bz)];
}

void SparseChunkVolume::apply_edit(const SdfEditDelta& delta, const ProceduralEvalFn& base_eval, JobSystem* jobs) {
    compacted_hash_.reset();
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

    struct TouchedBrick {
        std::size_t bi{0};
        Vec3Mm first_voxel_mm{};
        bool from_base{false};
    };
    std::vector<TouchedBrick> touched;
    for (int bz = bz0; bz <= bz1; ++bz) {
        for (int by = by0; by <= by1; ++by) {
            for (int bx = bx0; bx <= bx1; ++bx) {
                const std::size_t bi = brick_index(bx, by, bz);
                TouchedBrick brick{bi, Vec3Mm{bx * kBrickExtentMm + kBrickVoxelMm / 2,
                                              by * kBrickExtentMm + kBrickVoxelMm / 2,
                                              bz * kBrickExtentMm + kBrickVoxelMm / 2}};
                if (tags_[bi] != BrickTag::Materialized) {
                    const BrickTag prev_tag = tags_[bi];
                    const bool prev_from_edit = (edit_touched_[bi] != 0u);
                    bricks_[bi] = std::make_unique<VoxelBrick>();
                    if ((prev_tag == BrickTag::HomogeneousSolid || prev_tag == BrickTag::HomogeneousVoid) &&
                        (prev_from_edit || !base_eval)) {
                        bricks_[bi]->dist_mm.fill((prev_tag == BrickTag::HomogeneousSolid) ? -16384 : 16384);
                    } else {
                        brick.from_base = true;
                    }
                    tags_[bi] = BrickTag::Materialized;
                    ++materialized_count_;
                }
                edit_touched_[bi] = 1u;
                touched.push_back(brick);
            }
        }
    }

    // A ball changes a voxel only within some distance of its middle, which shows without a square root.
    constexpr std::int64_t kFarMm = 1'000'000'000LL;
    const bool is_ball = delta.kind != SdfEditKind::CarveBox && delta.kind != SdfEditKind::PlaceMasonry &&
                         std::max({std::abs(delta.local_center_mm.x), std::abs(delta.local_center_mm.y),
                                   std::abs(delta.local_center_mm.z)}) < kFarMm;
    const auto out_of_reach = [&](Vec3Mm vp, std::int64_t d_cur) {
        const std::int64_t dx = vp.x - delta.local_center_mm.x;
        const std::int64_t dy = vp.y - delta.local_center_mm.y;
        const std::int64_t dz = vp.z - delta.local_center_mm.z;
        const std::int64_t reach = delta.radius_mm + ((delta.kind == SdfEditKind::CarveSphere)    ? -d_cur
                                                      : (delta.kind == SdfEditKind::DepositTalus) ? d_cur
                                                                                                  : 1LL);
        return reach <= 0LL || dx * dx + dy * dy + dz * dz >= reach * reach;
    };
    // No voxel depends on another one.
    const std::function<void(std::size_t)> edit_layer = [&](std::size_t layer) {
        const TouchedBrick& brick = touched[layer / kVoxelsPerBrickAxis];
        const int vz = static_cast<int>(layer % kVoxelsPerBrickAxis);
        VoxelBrick& br = *bricks_[brick.bi];
        for (int vy = 0; vy < kVoxelsPerBrickAxis; ++vy) {
            for (int vx = 0; vx < kVoxelsPerBrickAxis; ++vx) {
                const Vec3Mm vp{brick.first_voxel_mm.x + vx * kBrickVoxelMm,
                                brick.first_voxel_mm.y + vy * kBrickVoxelMm,
                                brick.first_voxel_mm.z + vz * kBrickVoxelMm};
                const std::size_t vi = voxel_index(vx, vy, vz);
                if (brick.from_base) br.dist_mm[vi] = clamp_dist16(base_eval ? base_eval(vp) : -16384LL);
                const std::int64_t d_cur = br.dist_mm[vi];
                if (is_ball && out_of_reach(vp, d_cur)) continue;
                const std::int64_t d_prim = eval_edit_primitive_mm(delta, vp);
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
                    // Deposit solid (d < 0): min(d_cur, -d_prim) turns void (d>0) into solid (d<0) inside prim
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
    };
    const std::size_t layers = touched.size() * kVoxelsPerBrickAxis;
    if (jobs != nullptr) {
        jobs->parallel_for_deterministic(layers, edit_layer);
    } else {
        for (std::size_t layer = 0; layer < layers; ++layer)
            edit_layer(layer);
    }

    // Collapse uniform far-solid (<= -16384) / far-void (>= +16384) bricks and free RAM (§7.1)
    for (const TouchedBrick& brick : touched)
        try_collapse_brick(brick.bi);

    if (edit_log_.size() > kMaxDeltaChainLength) {
        compact_delta_chain();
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
        return (edit_touched_[bi] != 0u) ? -16'384LL : procedural_d_mm;
    case BrickTag::HomogeneousVoid:
        return (edit_touched_[bi] != 0u) ? 16'384LL : procedural_d_mm;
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

namespace {

// What the distance of a voxel would be if distances grew evenly along all three axes
std::uint16_t from_its_neighbours(const std::array<std::int16_t, kVoxelsPerBrick>& d, std::size_t i) noexcept {
    const auto at = [&](std::size_t back_x, std::size_t back_y, std::size_t back_z) -> std::uint32_t {
        if ((i & 15u) < back_x || ((i >> 4u) & 15u) < back_y || (i >> 8u) < back_z) return 0u;
        return static_cast<std::uint16_t>(d[i - back_x - back_y * 16u - back_z * 256u]);
    };
    return static_cast<std::uint16_t>(at(1u, 0u, 0u) + at(0u, 1u, 0u) + at(0u, 0u, 1u) - at(1u, 1u, 0u) -
                                      at(1u, 0u, 1u) - at(0u, 1u, 1u) + at(1u, 1u, 1u));
}

} // namespace

std::vector<std::uint8_t> SparseChunkVolume::pack() const {
    std::vector<std::uint8_t> out;
    out.reserve(64u + 2u * kBricksPerChunk + edit_log_.size() * 74u + materialized_count_ * 4u * kVoxelsPerBrick);
    for (const BrickTag tag : tags_)
        out.push_back(static_cast<std::uint8_t>(tag));
    out.insert(out.end(), edit_touched_.begin(), edit_touched_.end());
    append_u32_le(out, compaction_count_);
    append_u64_le(out, compacted_edit_count_);
    append_u64_le(out, edit_log_.size());
    for (const SdfEditDelta& e : edit_log_) {
        out.push_back(static_cast<std::uint8_t>(e.kind));
        for (const Vec3Mm& v : {e.local_center_mm, e.half_extents_mm}) {
            append_i64_le(out, v.x);
            append_i64_le(out, v.y);
            append_i64_le(out, v.z);
        }
        append_i64_le(out, e.radius_mm);
        append_u16_le(out, e.mat_id);
        append_u32_le(out, e.flags);
        append_i64_le(out, e.tick);
    }
    // Low bytes and high bytes apart: most of the high ones are 0.
    std::array<std::uint16_t, kVoxelsPerBrick> words{};
    const auto append_words = [&] {
        for (const std::uint16_t w : words)
            out.push_back(static_cast<std::uint8_t>(w & 0xFFu));
        for (const std::uint16_t w : words)
            out.push_back(static_cast<std::uint8_t>(w >> 8u));
    };
    for (const auto& brick : bricks_) {
        if (!brick) continue;
        for (std::size_t i = 0; i < kVoxelsPerBrick; ++i) {
            const std::uint32_t is = static_cast<std::uint16_t>(brick->dist_mm[i]);
            const std::uint32_t off = (is - from_its_neighbours(brick->dist_mm, i)) & 0xFFFFu;
            words[i] = static_cast<std::uint16_t>((off << 1u) ^ (off >= 0x8000u ? 0xFFFFu : 0u));
        }
        append_words();
        words = brick->mat_id;
        append_words();
    }
    return out;
}

std::shared_ptr<SparseChunkVolume> SparseChunkVolume::unpack(std::span<const std::uint8_t> packed) {
    auto vol = std::make_shared<SparseChunkVolume>();
    const std::uint8_t* at = packed.data();
    const auto u16 = [&] { return decode_u16_le(std::exchange(at, at + 2)); };
    const auto u32 = [&] { return decode_u32_le(std::exchange(at, at + 4)); };
    const auto u64 = [&] { return decode_u64_le(std::exchange(at, at + 8)); };
    const auto i64 = [&] { return decode_i64_le(std::exchange(at, at + 8)); };
    for (BrickTag& tag : vol->tags_)
        tag = static_cast<BrickTag>(*at++);
    for (std::uint8_t& touched : vol->edit_touched_)
        touched = *at++;
    vol->compaction_count_ = u32();
    vol->compacted_edit_count_ = static_cast<std::size_t>(u64());
    vol->edit_log_.resize(static_cast<std::size_t>(u64()));
    for (SdfEditDelta& e : vol->edit_log_) {
        e.kind = static_cast<SdfEditKind>(*at++);
        for (Vec3Mm* v : {&e.local_center_mm, &e.half_extents_mm}) {
            v->x = i64();
            v->y = i64();
            v->z = i64();
        }
        e.radius_mm = static_cast<std::int32_t>(i64());
        e.mat_id = u16();
        e.flags = u32();
        e.tick = i64();
    }
    std::array<std::uint16_t, kVoxelsPerBrick> words{};
    const auto take_words = [&] {
        for (std::size_t i = 0; i < kVoxelsPerBrick; ++i)
            words[i] = static_cast<std::uint16_t>(at[i] | (at[kVoxelsPerBrick + i] << 8));
        at += 2u * kVoxelsPerBrick;
    };
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if (vol->tags_[bi] != BrickTag::Materialized) continue;
        auto brick = std::make_unique<VoxelBrick>();
        take_words();
        for (std::size_t i = 0; i < kVoxelsPerBrick; ++i) {
            const std::uint32_t word = words[i];
            const std::uint32_t off = (word >> 1u) ^ ((word & 1u) != 0u ? 0xFFFFu : 0u);
            brick->dist_mm[i] =
                static_cast<std::int16_t>(static_cast<std::uint16_t>(off + from_its_neighbours(brick->dist_mm, i)));
        }
        take_words();
        brick->mat_id = words;
        vol->bricks_[bi] = std::move(brick);
        ++vol->materialized_count_;
    }
    return vol;
}

std::vector<std::uint8_t> SparseChunkVolume::serialize_compacted_bricks(ChunkCoord3D chunk) const {
    std::uint32_t mat_bricks = 0u;
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if (bricks_[bi]) ++mat_bricks;
    }
    std::vector<std::uint8_t> out;
    out.reserve(44u + kBricksPerChunk * 2u + static_cast<std::size_t>(mat_bricks) * (2u + kVoxelsPerBrick * 4u));
    out.push_back(static_cast<std::uint8_t>('S'));
    out.push_back(static_cast<std::uint8_t>('B'));
    out.push_back(static_cast<std::uint8_t>('K'));
    out.push_back(static_cast<std::uint8_t>('3'));
    append_i64_le(out, chunk.x);
    append_i64_le(out, chunk.y);
    append_i64_le(out, chunk.z);
    append_u32_le(out, compaction_count_);
    append_u64_le(out, static_cast<std::uint64_t>(compacted_edit_count_));
    for (const auto tag : tags_) {
        out.push_back(static_cast<std::uint8_t>(tag));
    }
    for (const auto touched : edit_touched_) {
        out.push_back(touched);
    }
    append_u32_le(out, mat_bricks);
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if (!bricks_[bi]) continue;
        append_u16_le(out, static_cast<std::uint16_t>(bi));
        const VoxelBrick& br = *bricks_[bi];
        for (const std::int16_t d : br.dist_mm) {
            append_u16_le(out, static_cast<std::uint16_t>(d));
        }
        for (const std::uint16_t m : br.mat_id) {
            append_u16_le(out, m);
        }
    }
    return out;
}

Result<std::pair<ChunkCoord3D, std::shared_ptr<SparseChunkVolume>>>
SparseChunkVolume::deserialize_compacted_bricks(std::span<const std::uint8_t> bytes) {
    constexpr std::size_t kHeaderSize = 4u + 24u + 4u + 8u + kBricksPerChunk * 2u + 4u;
    if (bytes.size() < kHeaderSize || bytes[0] != static_cast<std::uint8_t>('S') ||
        bytes[1] != static_cast<std::uint8_t>('B') || bytes[2] != static_cast<std::uint8_t>('K') ||
        bytes[3] != static_cast<std::uint8_t>('3')) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks", "invalid SBK3 header/magic"});
    }
    std::size_t pos = 4u;
    ChunkCoord3D chunk{};
    chunk.x = decode_i64_le(bytes.data() + pos);
    pos += 8u;
    chunk.y = decode_i64_le(bytes.data() + pos);
    pos += 8u;
    chunk.z = decode_i64_le(bytes.data() + pos);
    pos += 8u;
    const std::uint32_t comp_cnt = decode_u32_le(bytes.data() + pos);
    pos += 4u;
    const std::uint64_t comp_edits = decode_u64_le(bytes.data() + pos);
    pos += 8u;

    auto vol = std::make_shared<SparseChunkVolume>();
    vol->compaction_count_ = comp_cnt;
    vol->compacted_edit_count_ = static_cast<std::size_t>(comp_edits);
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        const std::uint8_t t = bytes[pos++];
        if (t > static_cast<std::uint8_t>(BrickTag::Materialized)) {
            return std::unexpected(
                Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks", "invalid BrickTag value"});
        }
        vol->tags_[bi] = static_cast<BrickTag>(t);
    }
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        vol->edit_touched_[bi] = (bytes[pos++] != 0u) ? 1u : 0u;
    }
    const std::uint32_t mat_bricks = decode_u32_le(bytes.data() + pos);
    pos += 4u;
    if (mat_bricks > kBricksPerChunk) {
        return std::unexpected(Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks",
                                     "materialized brick count exceeds kBricksPerChunk"});
    }
    const std::size_t kBrickPayloadBytes = 2u + kVoxelsPerBrick * 4u;
    if (bytes.size() - pos != static_cast<std::size_t>(mat_bricks) * kBrickPayloadBytes) {
        return std::unexpected(
            Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks", "SBK3 payload byte length mismatch"});
    }
    for (std::uint32_t mi = 0; mi < mat_bricks; ++mi) {
        const std::uint16_t bi = decode_u16_le(bytes.data() + pos);
        pos += 2u;
        if (bi >= kBricksPerChunk || vol->bricks_[bi] != nullptr) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks",
                                         "invalid or duplicate materialized brick index"});
        }
        auto br = std::make_unique<VoxelBrick>();
        for (std::size_t vi = 0; vi < kVoxelsPerBrick; ++vi) {
            br->dist_mm[vi] = static_cast<std::int16_t>(decode_u16_le(bytes.data() + pos));
            pos += 2u;
        }
        for (std::size_t vi = 0; vi < kVoxelsPerBrick; ++vi) {
            br->mat_id[vi] = decode_u16_le(bytes.data() + pos);
            pos += 2u;
        }
        vol->bricks_[bi] = std::move(br);
    }
    std::size_t actual_mat = 0u;
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if ((vol->tags_[bi] == BrickTag::Materialized) != (vol->bricks_[bi] != nullptr)) {
            return std::unexpected(Error{FailureKind::SchemaMismatch, "deserialize_compacted_bricks",
                                         "tag/payload mismatch in SBK3 brick table"});
        }
        if (vol->bricks_[bi]) ++actual_mat;
    }
    vol->materialized_count_ = actual_mat;
    return std::make_pair(chunk, std::move(vol));
}

Blake3Hash SparseChunkVolume::compute_compacted_hash() const {
    const std::lock_guard lock(hash_mutex_);
    if (compacted_hash_) return *compacted_hash_;
    std::vector<std::uint8_t> buf;
    buf.reserve(64u + materialized_count_ * (4u + kVoxelsPerBrick * 4u));
    append_u32_le(buf, compaction_count_);
    append_u64_le(buf, static_cast<std::uint64_t>(compacted_edit_count_));
    for (std::size_t bi = 0; bi < kBricksPerChunk; ++bi) {
        if (edit_touched_[bi] == 0u) continue;
        append_u16_le(buf, static_cast<std::uint16_t>(bi));
        buf.push_back(static_cast<std::uint8_t>(tags_[bi]));
        if (tags_[bi] == BrickTag::Materialized && bricks_[bi]) {
            const VoxelBrick& br = *bricks_[bi];
            for (const std::int16_t d : br.dist_mm) {
                append_u16_le(buf, static_cast<std::uint16_t>(d));
            }
            for (const std::uint16_t m : br.mat_id) {
                append_u16_le(buf, m);
            }
        }
    }
    return compacted_hash_.emplace(blake3_hash(buf));
}

} // namespace islwe::geometry
