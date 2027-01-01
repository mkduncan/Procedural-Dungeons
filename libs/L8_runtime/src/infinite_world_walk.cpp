#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

// The ground of the real world for the walkable tiles of ALG-NAV-WALK-RECAST-v3 (§12.3.1)
namespace islwe::runtime {

using namespace detail;

namespace {

// How far a tile looks at the ground around its chunk (§12.3.1)
constexpr std::int64_t kWalkSideMm = 1'024;
constexpr std::int64_t kWalkBelowMm = 1'024;
constexpr std::int64_t kWalkAboveMm = 3'072;
constexpr std::int64_t kBrickMm = kBrickExtentMm;

constexpr std::int64_t kWalkTilesFrom = 2; // Chunks from the player to where tiles are begun
constexpr std::int64_t kWalkTilesKept = 3; // and to where they are kept
constexpr float kWaterRestsM = 0.004f;     // As in step_living_entities
constexpr float kWaterStepM = 0.25f; // A tile is built again when the water differs by so much, or has come to rest.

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

ChunkCoord3D neighbour(ChunkCoord3D chunk, std::size_t i) noexcept {
    const auto n = static_cast<std::int64_t>(i);
    return ChunkCoord3D{chunk.x + n % 3 - 1, chunk.y + n / 3 % 3 - 1, chunk.z + n / 9 - 1};
}

std::int64_t chunks_between(ChunkCoord3D a, ChunkCoord3D b) noexcept {
    return std::max({std::llabs(a.x - b.x), std::llabs(a.y - b.y), std::llabs(a.z - b.z)});
}

AabbMm walk_domain_of(ChunkCoord3D chunk) noexcept {
    const Vec3Mm low{chunk.x * kChunkExtentMm, chunk.y * kChunkExtentMm, chunk.z * kChunkExtentMm};
    return AabbMm{Vec3Mm{low.x - kWalkSideMm, low.y - kWalkBelowMm, low.z - kWalkSideMm},
                  Vec3Mm{low.x + kChunkExtentMm + kWalkSideMm, low.y + kChunkExtentMm + kWalkAboveMm,
                         low.z + kChunkExtentMm + kWalkSideMm}};
}

} // namespace

WalkGroundSnapshot InfiniteWorldStreamer::walk_ground_of(ChunkCoord3D chunk) const {
    WalkGroundSnapshot s;
    s.chunk = chunk;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    s.macro_shift = macro_shift_;
    s.edits = edits_around_locked(chunk);
    for (std::size_t i = 0; i < s.water_rise_m.size(); ++i) {
        const ChunkCoord3D c = neighbour(chunk, i);
        if (const auto rise = sluice_water_deltas_.find(c); rise != sluice_water_deltas_.end())
            s.water_rise_m[i] = rise->second;
    }
    return s;
}

std::shared_ptr<const navigation::WalkTile> InfiniteWorldStreamer::build_walk_tile(const WalkGroundSnapshot& s,
                                                                                   const WalkTileBuild& how) {
    ScopedDeterministicFp fp;
    AabbMm domain = walk_domain_of(s.chunk);
    if (how.before && !how.changed_mm.empty()) {
        Vec3Mm low = domain.max, high = domain.min;
        for (const AabbMm& b : how.changed_mm) {
            low = {std::min(low.x, b.min.x), low.y, std::min(low.z, b.min.z)};
            high = {std::max(high.x, b.max.x), high.y, std::max(high.z, b.max.z)};
        }
        domain.min = {std::max(domain.min.x, low.x), domain.min.y, std::max(domain.min.z, low.z)};
        domain.max = {std::min(domain.max.x, high.x), domain.max.y, std::min(domain.max.z, high.z)};
    }
    const auto plans = gather_neighbors_3x3x3_for_domain(s.chunk.x, s.chunk.y, s.chunk.z, &domain, true);
    std::array<std::int64_t, 27> water_mm{};
    for (std::size_t i = 0; i < plans.size(); ++i) {
        const bool wet = plans[i] && plans[i]->has_water;
        water_mm[i] = !wet ? std::numeric_limits<std::int64_t>::min() / 4
                           : plans[i]->coord.y * kChunkExtentMm +
                                 std::llround(static_cast<double>(plans[i]->water_ly + s.water_rise_m[i]) * 1000.0);
    }
    ChunkEvalAccelerator accel;
    ReliefAxisMemo memo;
    if (!how.before || !how.changed_mm.empty()) accel.build(world_key_, s.macro_shift, plans, domain);
    EditsAround edits = s.edits;
    (void)unpack_around(edits);
    const auto slot = [&](Vec3Mm p) {
        const ChunkCoord3D c = chunk_at(p);
        return static_cast<std::size_t>((c.z - s.chunk.z + 1) * 9 + (c.y - s.chunk.y + 1) * 3 + (c.x - s.chunk.x + 1));
    };

    navigation::WalkGround ground;
    ground.stop = how.stop;
    ground.rock_mm = [&](Vec3Mm p) {
        const auto& edit = edits.whole[slot(p)];
        std::int64_t edited_mm = 0;
        if (edit && edit->try_sample_override_mm(in_chunk(p), edited_mm)) return edited_mm;
        const double d_mm = accel.eval_mm_d_ray(p, &memo);
        return d_mm <= 0.0 ? std::int64_t{0} : std::max<std::int64_t>(1, static_cast<std::int64_t>(d_mm));
    };
    ground.block = [&](const AabbMm& box) {
        if (const auto& edit = edits.whole[slot(box.min)])
            if (const auto block = edited_block(*edit, box)) return *block;
        const auto [low_mm, high_mm] = accel.brick_interval_mm(box);
        return low_mm > 0    ? navigation::WalkGround::Block::Open
               : high_mm < 0 ? navigation::WalkGround::Block::Solid
                             : navigation::WalkGround::Block::Mixed;
    };
    ground.water_y_mm = [&](Vec3Mm feet) { return water_mm[slot(feet)]; };
    if (how.before) {
        ground.solids = how.before->solids;
    } else {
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
    }

    auto base = std::make_shared<WalkTileBase>();
    navigation::WalkBuild build;
    build.rock_out = &base->rock;
    build.floors_out = how.floors_out;
    if (how.before) {
        build.before = &how.before->rock;
        build.changed_mm = &how.changed_mm;
    }
    auto tile = navigation::build_walk_tile(s.chunk, ground, build);
    if (!tile && !(how.stop && how.stop())) {
        auto nothing = std::make_shared<navigation::WalkTile>();
        nothing->chunk = s.chunk;
        tile = std::move(nothing);
    }
    base->solids = std::move(ground.solids);
    if (how.base_out != nullptr) *how.base_out = std::move(base);
    return tile;
}

void InfiniteWorldStreamer::set_walk_tiles(bool on) {
    if (!on) forget_walk_tiles();
    walk_tiles_on_ = on;
}

void InfiniteWorldStreamer::drop_walk_task(WalkLane& lane) {
    lane.task->unwanted = true;
    std::unique_lock<std::mutex> lk(walk_mtx_);
    walk_cv_.wait(lk, [&] { return lane.task->done; });
    lane.task.reset();
    lane.taken = false;
}

void InfiniteWorldStreamer::forget_walk_tiles() {
    for (WalkLane& lane : walk_lanes_) {
        if (lane.task) drop_walk_task(lane);
    }
    walk_mesh_.clear();
    walk_residents_.clear();
    walk_wanted_.clear();
    std::lock_guard<std::mutex> lk(cache_mtx_); // The worker that packs rock uses it too.
    walk_edits_seen_.clear();
}

void InfiniteWorldStreamer::work_in_walk_lane(WalkLane& lane) {
    detail::g_in_async_job_dispatch = true;
    for (;;) {
        std::shared_ptr<WalkTask> task;
        {
            std::unique_lock<std::mutex> lk(walk_mtx_);
            walk_cv_.wait(lk, [&] { return walk_stop_ || (lane.task && !lane.taken); });
            if (walk_stop_) return;
            lane.taken = true;
            task = lane.task;
        }
        maybe_delay_async_worker(task->ground.chunk);
        const auto begun = std::chrono::steady_clock::now();
        std::shared_ptr<const WalkTileBase> base;
        task->how.base_out = &base;
        auto tile = build_walk_tile(task->ground, task->how);
        const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - begun;
        {
            std::lock_guard<std::mutex> lk(walk_mtx_);
            task->tile = std::move(tile);
            task->base = std::move(base);
            task->build_ms = took.count();
            task->done = true;
        }
        walk_cv_.notify_all();
    }
}

void InfiniteWorldStreamer::begin_walk_task(WalkLane& lane, ChunkCoord3D chunk, std::uint64_t lead_steps,
                                            const std::array<float, 27>* water_rise_m) {
    auto task = std::make_shared<WalkTask>();
    task->ground = walk_ground_of(chunk);
    if (water_rise_m != nullptr) task->ground.water_rise_m = *water_rise_m;
    task->due_step = senses_step_ + lead_steps;
    task->how.stop = [flag = &task->unwanted] { return flag->load(std::memory_order_relaxed); };
    if (const auto it = walk_residents_.find(chunk); it != walk_residents_.end() && &lane != &walk_lanes_[2]) {
        task->how.before = it->second.base;
        task->how.changed_mm = std::exchange(it->second.changed_mm, {});
        it->second.water_changed = false;
    }
    {
        std::lock_guard<std::mutex> lk(walk_mtx_);
        lane.task = std::move(task);
        lane.taken = false;
    }
    if (!lane.worker.joinable()) lane.worker = std::thread([this, &lane] { work_in_walk_lane(lane); });
    walk_cv_.notify_all();
}

bool InfiniteWorldStreamer::walk_water_changed(ChunkCoord3D chunk, const std::array<float, 27>& rise_m) const {
    for (std::size_t i = 0; i < rise_m.size(); ++i) {
        const ChunkCoord3D c = neighbour(chunk, i);
        const auto now = sluice_water_deltas_.find(c);
        if (now == sluice_water_deltas_.end() || now->second == rise_m[i]) continue;
        const auto goal = sluice_target_deltas_.find(c);
        const bool rests = goal == sluice_target_deltas_.end() || std::fabs(goal->second - now->second) <= kWaterRestsM;
        if (rests || std::fabs(now->second - rise_m[i]) >= kWaterStepM) return true;
    }
    return false;
}

// A save holds the tiles, but not what makes it quick to build one again when its ground changes. This is found again
// from the ground, the nearest to the player first. When it is there changes nothing but how long that takes.
void InfiniteWorldStreamer::find_bases_of_walk_tiles(ChunkCoord3D here) {
    WalkLane& lane = walk_lanes_[2];
    if (lane.task) {
        std::lock_guard<std::mutex> lk(walk_mtx_);
        if (!lane.task->done) return;
        const auto it = walk_residents_.find(lane.task->ground.chunk);
        if (it != walk_residents_.end() && !it->second.base) it->second.base = lane.task->base;
        lane.task.reset();
        lane.taken = false;
    }
    const auto* next = static_cast<const ChunkCoord3D*>(nullptr);
    for (const auto& [chunk, resident] : walk_residents_)
        if (!resident.base && resident.changed_mm.empty() &&
            (next == nullptr || chunks_between(chunk, here) < chunks_between(*next, here)))
            next = &chunk;
    if (next != nullptr) begin_walk_task(lane, *next, 0);
}

// Where the ground has changed since the last call, nothing walks until the tile is built again.
void InfiniteWorldStreamer::notice_changed_ground() {
    struct Edited {
        ChunkCoord3D chunk{};
        std::shared_ptr<const geometry::SparseChunkVolume> before, after;
    };
    std::vector<Edited> edited;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        auto a = walk_edits_seen_.cbegin();
        auto b = sparse_edits_.cbegin();
        while (a != walk_edits_seen_.cend() || b != sparse_edits_.cend()) {
            const bool only_a = b == sparse_edits_.cend() || (a != walk_edits_seen_.cend() && a->first < b->first);
            const bool only_b = !only_a && (a == walk_edits_seen_.cend() || b->first < a->first);
            if (only_a || only_b || a->second != b->second)
                edited.push_back(
                    {only_b ? b->first : a->first, only_b ? nullptr : a->second, only_a ? nullptr : b->second});
            if (!only_b) ++a;
            if (!only_a) ++b;
        }
        if (!edited.empty()) walk_edits_seen_ = sparse_edits_;
    }
    static const geometry::SparseChunkVolume kUntouched;
    for (const Edited& e : edited) {
        const auto& before = e.before ? *e.before : kUntouched;
        const auto& after = e.after ? *e.after : kUntouched;
        for (int i = 0; i < 16 * 16 * 16; ++i) {
            const int x = i & 15, y = (i >> 4) & 15, z = i >> 8;
            if (before.same_edited_ground(after, x, y, z)) continue;
            const Vec3Mm low{e.chunk.x * kChunkExtentMm + x * kBrickMm, e.chunk.y * kChunkExtentMm + y * kBrickMm,
                             e.chunk.z * kChunkExtentMm + z * kBrickMm};
            const AabbMm brick{low, Vec3Mm{low.x + kBrickMm, low.y + kBrickMm, low.z + kBrickMm}};
            for (auto& [chunk, resident] : walk_residents_) {
                if (chunks_between(chunk, e.chunk) > 1 || !walk_domain_of(chunk).intersects(brick)) continue;
                walk_mesh_.close(chunk, brick);
                resident.changed_mm.push_back(brick);
            }
            for (const WalkLane& lane : {std::cref(walk_lanes_[0]), std::cref(walk_lanes_[1])}) {
                if (lane.task && chunks_between(lane.task->ground.chunk, e.chunk) <= 1 &&
                    walk_domain_of(lane.task->ground.chunk).intersects(brick)) {
                    lane.task->changed_mm.push_back(brick);
                }
            }
        }
    }
}

// Once in each step, before the creatures look for ways
void InfiniteWorldStreamer::step_walk_tiles(ChunkCoord3D here) {
    if (!walk_tiles_on_) return;
    notice_changed_ground();

    for (auto it = walk_residents_.begin(); it != walk_residents_.end();) {
        if (chunks_between(it->first, here) > kWalkTilesKept) {
            walk_mesh_.remove_tile(it->first);
            it = walk_residents_.erase(it);
            continue;
        }
        if (senses_step_ % 20u == 0u && !it->second.water_changed)
            it->second.water_changed = walk_water_changed(it->first, it->second.water_rise_m);
        ++it;
    }

    WalkLane& new_lane = walk_lanes_[0];
    WalkLane& changed_lane = walk_lanes_[1];
    for (WalkLane* lane : {&new_lane, &changed_lane}) {
        if (!lane->task || senses_step_ < lane->task->due_step) continue;
        std::shared_ptr<WalkTask> task;
        {
            std::unique_lock<std::mutex> lk(walk_mtx_);
            if (!lane->task->done) {
                const auto begun = std::chrono::steady_clock::now();
                walk_cv_.wait(lk, [&] { return lane->task->done; });
                const std::chrono::duration<double, std::milli> waited = std::chrono::steady_clock::now() - begun;
                walk_numbers_.longest_wait_ms = std::max(walk_numbers_.longest_wait_ms, waited.count());
            }
            task = std::move(lane->task);
            lane->task.reset();
            lane->taken = false;
        }
        walk_numbers_.longest_build_ms = std::max(walk_numbers_.longest_build_ms, task->build_ms);
        const ChunkCoord3D chunk = task->ground.chunk;
        const bool again = lane == &changed_lane;
        if (chunks_between(chunk, here) > kWalkTilesKept || walk_residents_.contains(chunk) != again) continue;
        walk_mesh_.set_tile(task->tile);
        for (const AabbMm& brick : task->changed_mm)
            walk_mesh_.close(chunk, brick);
        walk_residents_[chunk] =
            WalkResident{std::move(task->base), task->ground.water_rise_m, std::move(task->changed_mm), false};
        walk_wanted_.erase(chunk);
        ++(again ? walk_numbers_.joined_again : walk_numbers_.joined);
    }

    find_bases_of_walk_tiles(here);

    // The nearest to the player first
    const auto nearer = [here](ChunkCoord3D a, ChunkCoord3D b) {
        return std::pair{chunks_between(a, here), a} < std::pair{chunks_between(b, here), b};
    };
    if (!changed_lane.task) {
        std::optional<ChunkCoord3D> next;
        for (const auto& [chunk, resident] : walk_residents_)
            if ((!resident.changed_mm.empty() || resident.water_changed) && (!next || nearer(chunk, *next)))
                next = chunk;
        if (next) begin_walk_task(changed_lane, *next, kChangedTileSteps);
    }
    if (!new_lane.task) {
        std::erase_if(walk_wanted_, [&](ChunkCoord3D c) {
            return chunks_between(c, here) > kWalkTilesFrom || walk_residents_.contains(c);
        });
        const auto next = std::min_element(walk_wanted_.begin(), walk_wanted_.end(), nearer);
        if (next != walk_wanted_.end()) begin_walk_task(new_lane, *next, kNewTileSteps);
    }
}

} // namespace islwe::runtime
