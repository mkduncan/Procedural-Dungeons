#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>

// The ground of the real world for the walkable tiles of ALG-NAV-WALK-RECAST-v3 (§12.3.1)
namespace islwe::runtime {

using namespace detail;

namespace {

// How far a tile looks at the ground around its chunk (§12.3.1)
constexpr std::int64_t kWalkSideMm = 1'024;
constexpr std::int64_t kWalkBelowMm = 1'024;
constexpr std::int64_t kWalkAboveMm = 3'072;
constexpr std::int64_t kBrickMm = geometry::kBrickExtentMm;

ChunkCoord3D chunk_at(Vec3Mm p) noexcept {
    return ChunkCoord3D{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm), floor_div(p.z, kChunkExtentMm)};
}

Vec3Mm in_chunk(Vec3Mm p) noexcept {
    return Vec3Mm{floor_mod(p.x, kChunkExtentMm), floor_mod(p.y, kChunkExtentMm), floor_mod(p.z, kChunkExtentMm)};
}

// What the edits of a chunk say about a box in it. Mixed: they say something about a part of it only, or nothing.
std::optional<navigation::WalkGround::Block> edited_block(const geometry::SparseChunkVolume& edit, const AabbMm& box) {
    using Block = navigation::WalkGround::Block;
    const Vec3Mm low = in_chunk(box.min);
    const std::int64_t size = box.max.x - box.min.x;
    const auto brick = [](std::int64_t mm) { return static_cast<int>(mm / kBrickMm); };
    const auto of_brick = [&](int x, int y, int z) -> std::optional<Block> {
        std::int64_t unused_mm = 0;
        if (!edit.try_sample_override_mm(Vec3Mm{x * kBrickMm, y * kBrickMm, z * kBrickMm}, unused_mm)) return {};
        switch (edit.brick_tag(x, y, z)) {
        case geometry::BrickTag::HomogeneousSolid:
            return Block::Solid;
        case geometry::BrickTag::HomogeneousVoid:
            return Block::Open;
        default:
            return Block::Edited;
        }
    };
    if (size <= kBrickMm) return of_brick(brick(low.x), brick(low.y), brick(low.z));
    for (int z = brick(low.z); z < brick(low.z + size); ++z)
        for (int y = brick(low.y); y < brick(low.y + size); ++y)
            for (int x = brick(low.x); x < brick(low.x + size); ++x)
                if (of_brick(x, y, z)) return Block::Mixed;
    return {};
}

} // namespace

WalkGroundSnapshot InfiniteWorldStreamer::walk_ground_of(ChunkCoord3D chunk) {
    const Vec3Mm low{chunk.x * kChunkExtentMm, chunk.y * kChunkExtentMm, chunk.z * kChunkExtentMm};
    WalkGroundSnapshot s;
    s.chunk = chunk;
    s.domain_mm = AabbMm{Vec3Mm{low.x - kWalkSideMm, low.y - kWalkBelowMm, low.z - kWalkSideMm},
                         Vec3Mm{low.x + kChunkExtentMm + kWalkSideMm, low.y + kChunkExtentMm + kWalkAboveMm,
                                low.z + kChunkExtentMm + kWalkSideMm}};
    s.plans = gather_neighbors_3x3x3_for_domain(chunk.x, chunk.y, chunk.z, &s.domain_mm, true);
    s.water_mm.fill(std::numeric_limits<std::int64_t>::min() / 4);
    for (std::size_t i = 0; i < s.plans.size(); ++i)
        if (s.plans[i] && s.plans[i]->has_water) s.water_mm[i] = effective_chunk_water_mm(*s.plans[i]);
    std::lock_guard<std::mutex> lk(cache_mtx_);
    s.macro_shift = macro_shift_;
    for (std::size_t i = 0; i < s.edits.size(); ++i) {
        const auto n = static_cast<std::int64_t>(i);
        const auto it =
            sparse_edits_.find(ChunkCoord3D{chunk.x + n % 3 - 1, chunk.y + n / 3 % 3 - 1, chunk.z + n / 9 - 1});
        if (it != sparse_edits_.end()) s.edits[i] = it->second;
    }
    return s;
}

std::shared_ptr<const navigation::WalkTile>
InfiniteWorldStreamer::build_walk_tile(const WalkGroundSnapshot& s, navigation::WalkFloors* floors_out) const {
    ScopedDeterministicFp fp;
    ChunkEvalAccelerator accel;
    accel.build(world_key_, s.macro_shift, s.plans, s.domain_mm);
    ReliefAxisMemo memo;
    const auto slot = [&](Vec3Mm p) {
        const ChunkCoord3D c = chunk_at(p);
        return static_cast<std::size_t>((c.z - s.chunk.z + 1) * 9 + (c.y - s.chunk.y + 1) * 3 + (c.x - s.chunk.x + 1));
    };

    navigation::WalkGround ground;
    ground.rock_mm = [&](Vec3Mm p) {
        const auto& edit = s.edits[slot(p)];
        std::int64_t edited_mm = 0;
        if (edit && edit->try_sample_override_mm(in_chunk(p), edited_mm)) return edited_mm;
        const double d_mm = accel.eval_mm_d_ray(p, &memo);
        return d_mm <= 0.0 ? std::int64_t{0} : std::max<std::int64_t>(1, static_cast<std::int64_t>(d_mm));
    };
    ground.block = [&](const AabbMm& box) {
        if (const auto& edit = s.edits[slot(box.min)])
            if (const auto block = edited_block(*edit, box)) return *block;
        const auto [low_mm, high_mm] = accel.brick_interval_mm(box);
        return low_mm > 0    ? navigation::WalkGround::Block::Open
               : high_mm < 0 ? navigation::WalkGround::Block::Solid
                             : navigation::WalkGround::Block::Mixed;
    };
    ground.water_y_mm = [&](Vec3Mm feet) { return s.water_mm[slot(feet)]; };
    for (const auto& group : accel.prop_groups) {
        for (const SolidColliderMm& c : group.colliders) {
            using Shape = navigation::WalkSolid::Shape;
            const Shape shape = c.shape == ColliderShape::Box         ? Shape::Box
                                : c.shape == ColliderShape::CylinderY ? Shape::CylinderY
                                                                      : Shape::Sphere;
            ground.solids.push_back(
                navigation::WalkSolid{shape,
                                      Vec3Mm{group.origin_mm.x + c.local_mm.x, group.origin_mm.y + c.local_mm.y,
                                             group.origin_mm.z + c.local_mm.z},
                                      c.half_extents_mm, c.is_gate});
        }
    }
    return navigation::build_walk_tile(s.chunk, ground, floors_out);
}

} // namespace islwe::runtime
