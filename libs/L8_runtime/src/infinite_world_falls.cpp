#include "infinite_world_internal.hpp"
#include "infinite_world_roofs.hpp"

#include "islwe/core/crypto.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace islwe::runtime {

using namespace detail;

namespace {

constexpr Vec3Mm kRoofSlabHalfMm{1'100LL, 450LL, 1'100LL};
constexpr Vec3Mm kBurstSlabHalfMm{450LL, 325LL, 450LL};

Vec3Mm from_chunk(ChunkCoord3D c, Vec3Mm local) noexcept {
    return {c.x * kChunkExtentMm + local.x, c.y * kChunkExtentMm + local.y, c.z * kChunkExtentMm + local.z};
}

Vec3Mm in_chunk(ChunkCoord3D c, Vec3Mm world) noexcept {
    return {world.x - c.x * kChunkExtentMm, world.y - c.y * kChunkExtentMm, world.z - c.z * kChunkExtentMm};
}

// The places round a middle that are tried one after the other, `step_mm` further out in each ring
template <class Try> bool try_around(Vec3Mm middle, int rings, std::int64_t step_mm, Try&& here) {
    if (here(middle)) return true;
    for (int ring = 1; ring <= rings; ++ring) {
        for (int turn = 0; turn < 8; ++turn) {
            const float angle = static_cast<float>(turn) * kPiF / 4.0f + ((ring % 2 == 0) ? 0.0f : kPiF / 8.0f);
            const auto out = static_cast<float>(step_mm * ring);
            if (here(Vec3Mm{middle.x + std::llround(static_cast<double>(det_cos_f(angle) * out)), middle.y,
                            middle.z + std::llround(static_cast<double>(det_sin_f(angle) * out))}))
                return true;
        }
    }
    return false;
}

} // namespace

// From a place in the air straight up or down to rock that nothing else stands before
std::optional<std::int64_t> InfiniteWorldStreamer::rock_along_y(Vec3Mm from_mm, std::int64_t to, std::int64_t reach_mm,
                                                                CollisionSurroundings& around) {
    Vec3Mm p = from_mm;
    while (std::llabs(p.y - from_mm.y) <= reach_mm) {
        const std::int64_t free_mm = eval_collision_sdf_mm(p, around);
        if (free_mm <= 5LL) {
            if (p.y == from_mm.y || eval_world_sdf_global_mm(p) > 0.06f) return std::nullopt;
            return p.y;
        }
        p.y += to * std::clamp<std::int64_t>(free_mm * 6 / 10, 10LL, 500LL);
    }
    return std::nullopt;
}

// Where a slab can come down through `air_mm`: real rock to break out of above, and level ground below
std::optional<InfiniteWorldStreamer::FallPlace> InfiniteWorldStreamer::fall_place(const ChunkPlan& plan, Vec3Mm air_mm,
                                                                                  std::int64_t least_height_mm,
                                                                                  CollisionSurroundings& around) {
    const Vec3Mm in = in_chunk(plan.coord, air_mm);
    constexpr std::int64_t kFromEdge = 2'100LL;
    if (std::min(in.x, in.z) < kFromEdge || std::max(in.x, in.z) > kChunkExtentMm - kFromEdge || in.y < 0LL ||
        in.y >= kChunkExtentMm)
        return std::nullopt;
    const float x = static_cast<float>(in.x) * 0.001f, z = static_cast<float>(in.z) * 0.001f;
    for (const auto& [open, sx, sz, r] :
         {std::tuple{plan.portal_down, plan.down_shaft_lx, plan.down_shaft_lz, plan.down_shaft_r},
          std::tuple{plan.portal_up, plan.up_shaft_lx, plan.up_shaft_lz, plan.up_shaft_r}})
        if (open && det_hypot_f(x - sx, z - sz) < r + 1.6f) return std::nullopt;
    if (eval_collision_sdf_mm(air_mm, around) <= 5LL) return std::nullopt;
    const auto roof = rock_along_y(air_mm, +1, 14'000LL, around);
    if (!roof || *roof > plan.coord.y * kChunkExtentMm + kChunkExtentMm - 1'900LL ||
        eval_world_sdf_global_mm({air_mm.x, *roof + 700LL, air_mm.z}) > 0.0f ||
        eval_world_sdf_global_mm({air_mm.x, *roof + 1'750LL, air_mm.z}) > 0.0f)
        return std::nullopt;
    const std::int64_t roof_mm = *roof;
    std::int64_t lowest = std::numeric_limits<std::int64_t>::max(), highest = std::numeric_limits<std::int64_t>::min();
    for (const auto& [dx, dz] :
         std::array<std::array<std::int64_t, 2>, 5>{{{0, 0}, {900, 0}, {-900, 0}, {0, 900}, {0, -900}}}) {
        const Vec3Mm p{air_mm.x + dx, air_mm.y, air_mm.z + dz};
        if (eval_collision_sdf_mm(p, around) <= 5LL) return std::nullopt;
        const auto ground = rock_along_y(p, -1, 5'000LL, around);
        if (!ground) return std::nullopt;
        lowest = std::min(lowest, *ground);
        highest = std::max(highest, *ground);
    }
    if (highest - lowest > 700LL || roof_mm - highest < least_height_mm) return std::nullopt;
    return FallPlace{{air_mm.x, roof_mm, air_mm.z}, lowest};
}

// Breaks a slab out of the rock and lets its pieces fall. They become a heap when they lie still (§9.3.2).
InfiniteWorldStreamer::FallingPieces InfiniteWorldStreamer::let_fall(const LooseRock& rock, WorldTime now) {
    FallingPieces out{};
    const ChunkCoord3D c = rock.chunk;
    const Vec3Mm middle = from_chunk(c, rock.middle_mm), h = rock.half_mm;

    geometry::SdfEditDelta breakout{};
    breakout.kind = geometry::SdfEditKind::CarveSphere;
    breakout.local_center_mm = rock.middle_mm;
    breakout.radius_mm = simulation::structure::volume_conserved_dome_radius_mm(8LL * h.x * h.y * h.z);
    breakout.tick = now.ticks;
    apply_chunk_edit(c, breakout);

    simulation::structure::ActiveFractureEvent fev{};
    fev.span_id = rock.id;
    fev.chunk = c;
    fev.detached_slab_mm = AabbMm{Vec3Mm{middle.x - h.x, middle.y - h.y, middle.z - h.z},
                                  Vec3Mm{middle.x + h.x, middle.y + h.y, middle.z + h.z}};
    fev.floor_target_mm = rock.target_mm;
    fev.density_kg_m3 = rock.density_kg_m3;
    fev.requested_shards = 12u;
    fev.is_rockburst = rock.is_rockburst;
    if (fev.is_rockburst) fev.initial_vel_mm_s = burst_velocity_mm_s(fev.detached_slab_mm, fev.floor_target_mm);

    auto debris = simulation::structure::LiveFractureDebris::spawn(world_key_, fev, now);
    const auto initial_shards = debris ? debris->snapshot_shards() : std::vector<physics::JoltShardState>{};
    if (debris) {
        out.count = static_cast<std::uint32_t>(debris->fracture.shards.size());
        out.source_volume_mm3 = debris->fracture.source_volume_mm3;
        out.volume_mm3 = debris->fracture.shard_volume_sum_mm3;
        out.all_watertight = debris->fracture.all_watertight;
    }

    // The broken roof and the record of what is falling are in the world at once, so that a save taken before the
    // pieces lie still has both.
    if (attached_world_ != nullptr) {
        simulation::RecordedCommand bcmd{};
        bcmd.command_type = rock.undermined ? "collapse_breakout" : "rock_breakout";
        bcmd.chunk = c;
        bcmd.arg0 = breakout.local_center_mm.x;
        bcmd.arg1 = breakout.local_center_mm.y;
        bcmd.arg2 = breakout.local_center_mm.z;
        bcmd.arg3 = breakout.radius_mm;
        if (debris && !debris->fracture.shards.empty()) {
            const auto& slab = fev.detached_slab_mm;
            bcmd.tag = std::to_string(fev.span_id.hi) + "," + std::to_string(fev.span_id.lo);
            for (const std::int64_t v :
                 {slab.min.x, slab.min.y, slab.min.z, slab.max.x, slab.max.y, slab.max.z, fev.floor_target_mm.x,
                  fev.floor_target_mm.y, fev.floor_target_mm.z, static_cast<std::int64_t>(fev.density_kg_m3),
                  static_cast<std::int64_t>(fev.requested_shards), now.ticks,
                  static_cast<std::int64_t>(fev.is_rockburst ? 1 : 0)})
                bcmd.tag += "," + std::to_string(v);
        }
        dispatch_world_command(*attached_world_, std::move(bcmd));
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            applied_dcal_counts_[c] = attached_world_->Dcal.sdf_edits[c].size();
        }
        if (attached_world_->Dcal.sdf_edits[c].size() > geometry::kMaxDeltaChainLength) {
            (void)compact_chunk_deltas(*attached_world_, c);
        }
    }

    std::uint32_t cluster_id = 0u;
    LiveClusterEntry evicted{};
    if (debris && !debris->fracture.shards.empty()) {
        std::lock_guard<std::mutex> flk(fracture_mtx_);
        cluster_id = next_fracture_cluster_id_++;
        if (active_fracture_debris_.size() >= 8u) {
            evicted = std::move(active_fracture_debris_.front());
            active_fracture_debris_.erase(active_fracture_debris_.begin());
        }
        LiveClusterEntry entry{};
        entry.cluster_id = cluster_id;
        entry.collapse_id = fev.span_id;
        entry.chunk = c;
        entry.breakout_local_mm = breakout.local_center_mm;
        entry.breakout_radius_mm = breakout.radius_mm;
        entry.debris = std::move(debris);
        active_fracture_debris_.push_back(std::move(entry));
    }
    if (evicted.debris) {
        const auto talus = evicted.debris->build_conserved_talus_edit(now, 0u);
        const std::int64_t volume = evicted.debris->baked_volume_mm3 > 0LL
                                        ? evicted.debris->baked_volume_mm3
                                        : evicted.debris->fracture.shard_volume_sum_mm3;
        {
            std::lock_guard<std::mutex> flk(fracture_mtx_);
            ++baked_talus_count_;
            last_baked_talus_volume_mm3_ = volume;
            last_baked_talus_radius_mm_ = talus.radius_mm;
        }
        commit_baked_talus_to_world(evicted.chunk, evicted.collapse_id, talus,
                                    from_chunk(evicted.chunk, talus.local_center_mm), evicted.cluster_id, true);
    }
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        spawn_fracture_shard_props_locked(c, cluster_id, initial_shards);
        if (generator() >= config::WorldGenerator::V370)
            fall_dust_.push_back({Vec3Mm{middle.x, middle.y - h.y, middle.z}, rock.target_mm.y, 0.0f, rock.undermined});
    }
    out.cluster_id = cluster_id;
    return out;
}

// A burst throws its slab to where `floor_target_mm` is.
Vec3Mm InfiniteWorldStreamer::burst_velocity_mm_s(const AabbMm& slab_mm, Vec3Mm target_mm) noexcept {
    const std::int64_t middle_x = (slab_mm.min.x + slab_mm.max.x) / 2, middle_z = (slab_mm.min.z + slab_mm.max.z) / 2;
    const double dx = static_cast<double>(target_mm.x - middle_x), dz = static_cast<double>(target_mm.z - middle_z);
    const double far = std::max(std::sqrt(dx * dx + dz * dz), 1.0);
    return {std::llround(dx / far * 6'500.0), -1'500LL, std::llround(dz / far * 6'500.0)};
}

// Nobody is there to see it: the hole and the heap are there at once.
void InfiniteWorldStreamer::lay_down(const LooseRock& rock, WorldTime now) {
    const std::int64_t volume_mm3 = 8LL * rock.half_mm.x * rock.half_mm.y * rock.half_mm.z;
    geometry::SdfEditDelta edit{};
    edit.kind = geometry::SdfEditKind::CarveSphere;
    edit.local_center_mm = rock.middle_mm;
    edit.radius_mm = simulation::structure::volume_conserved_dome_radius_mm(volume_mm3);
    edit.tick = now.ticks;
    apply_chunk_edit(rock.chunk, edit);
    simulation::RecordedCommand hole{};
    hole.command_type = "rock_breakout";
    hole.chunk = rock.chunk;
    hole.arg0 = edit.local_center_mm.x;
    hole.arg1 = edit.local_center_mm.y;
    hole.arg2 = edit.local_center_mm.z;
    hole.arg3 = edit.radius_mm;
    dispatch_world_command(*attached_world_, std::move(hole));
    edit.kind = geometry::SdfEditKind::DepositTalus;
    edit.local_center_mm = in_chunk(rock.chunk, rock.target_mm);
    commit_baked_talus_to_world(rock.chunk, rock.id, edit, rock.target_mm, 0u, true);
}

void InfiniteWorldStreamer::lay_heaps_down(world::World& w, ChunkCoord3D c, std::size_t first) {
    const auto found = w.Dcal.sdf_edits.find(c);
    if (generator() < config::WorldGenerator::V370 || found == w.Dcal.sdf_edits.end()) return;
    const auto plan = ensure_plan(c.x, c.y, c.z);
    std::shared_ptr<const geometry::SparseChunkVolume> dug;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        dug = edits_of_locked(c);
    }
    std::vector<simulation::RecordedCommand> moves;
    for (std::size_t i = found->second.size(); i-- > first;) {
        const auto& heap = found->second[i];
        // What fell in play has neither a time before the world began nor a motif.
        if (heap.kind != geometry::SdfEditKind::DepositTalus || (heap.tick >= 0 && heap.flags == 0u) ||
            (heap.flags & simulation::kHeapLies) != 0u)
            continue;
        simulation::RecordedCommand move{};
        move.command_type = "lay_heap";
        move.chunk = c;
        move.arg0 = -1; // Cleared away, when the room has no place for it
        move.arg3 = static_cast<std::int64_t>(i);
        const std::int64_t foot_mm = static_cast<std::int64_t>(heap.radius_mm) * 6 / 10;
        Vec3Mm start = heap.local_center_mm;
        start.y = std::llround(static_cast<double>(plan->floor_ly) * 1000.0) + 1'200LL;
        constexpr int kRings = 7;
        constexpr std::int64_t kRingMm = 1'200LL;
        const std::int64_t deepest = start.y - 3'500LL, out = kRings * kRingMm + foot_mm;
        const AabbMm asked{from_chunk(c, {start.x - out, deepest, start.z - out}),
                           from_chunk(c, {start.x + out, start.y, start.z + out})};
        const auto plans = gather_neighbors_3x3x3_for_domain(c.x, c.y, c.z, &asked, false);
        (void)try_around(start, kRings, kRingMm, [&](Vec3Mm at) {
            const float x = static_cast<float>(at.x) * 0.001f, z = static_cast<float>(at.z) * 0.001f;
            if (room_for_care_m(*plan, x, z) < static_cast<float>(foot_mm) * 0.001f) return false;
            std::int64_t lowest = start.y, highest = 0LL;
            for (const auto& [dx, dz] :
                 std::array<std::array<std::int64_t, 2>, 5>{{{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
                Vec3Mm p{at.x + dx * foot_mm, at.y, at.z + dz * foot_mm};
                while (p.y > deepest) { // By 50 mm, and while there is room by half of it
                    const double free_mm = rock_distance_mm(from_chunk(c, p), c, plans, dug.get());
                    if (free_mm <= 0.0) break;
                    p.y -= 50LL * std::max<std::int64_t>(static_cast<std::int64_t>(free_mm) / 100LL, 1LL);
                }
                lowest = std::min(lowest, p.y);
                highest = std::max(highest, p.y);
                if (highest == start.y || lowest <= deepest || highest - lowest > 600LL) return false;
            }
            const Vec3Mm lies{at.x, lowest, at.z};
            if (std::ranges::any_of(plan->prop_colliders, [&](const SolidColliderMm& s) {
                    return eval_collider_mm_d(s, lies) < static_cast<double>(heap.radius_mm);
                }))
                return false;
            move.arg0 = lies.x, move.arg1 = lies.y, move.arg2 = lies.z;
            return true;
        });
        moves.push_back(std::move(move));
    }
    for (auto& move : moves)
        dispatch_world_command(w, std::move(move));
}

// The roofs that gave way and the walls that burst since the last step come down where the rooms have them: as pieces
// that fall when they are in the room of the player or beside it, and at once elsewhere (§9.3.1, §9.3.2).
void InfiniteWorldStreamer::bring_down_roofs() {
    if (attached_world_ == nullptr || attached_world_->Rho.falls.empty()) return;
    const auto falls = std::exchange(attached_world_->Rho.falls, {});
    const WorldTime now = attached_world_->Omega.now;
    for (const world::RoofFall& fall : falls) {
        if (fall.span_index >= attached_world_->Rho.spans.size()) continue;
        const auto span = attached_world_->Rho.spans[fall.span_index];
        const ChunkCoord3D c = span.chunk;
        const auto plan = ensure_plan(c.x, c.y, c.z);
        catch_up_with_edits(c);
        const Vec3Mm room = from_chunk(
            c, chunk_local_f_to_mm({}, plan->hub_lx, plan->floor_ly + (fall.is_rockburst ? 1.6f : 2.3f), plan->hub_lz));
        CollisionSurroundings around;
        around.may_use_prepared = true;
        LooseRock rock{};
        rock.chunk = c;
        rock.density_kg_m3 = generation::geology::rock_unit_by_id(plan->geo.rock_id).density_kg_m3;
        rock.is_rockburst = fall.is_rockburst;
        rock.half_mm = fall.is_rockburst ? kBurstSlabHalfMm : kRoofSlabHalfMm;
        std::array<std::uint8_t, 24> scope{};
        encode_u64_le(scope.data(), span.id.hi);
        encode_u64_le(scope.data() + 8, span.id.lo);
        encode_u64_le(scope.data() + 16, fall.is_rockburst ? 1ull : 0ull);
        rock.id = derive_stable_id(world_key_, "ISLWE/ROCK/FALL", scope, static_cast<std::uint64_t>(now.ticks));
        bool found = false;
        if (fall.is_rockburst) {
            // The wall where somebody dug last, or the next one that is hit
            Vec3Mm towards{1'000LL, 0LL, 0LL};
            if (const auto it = attached_world_->Dcal.sdf_edits.find(c); it != attached_world_->Dcal.sdf_edits.end()) {
                for (const auto& e : it->second)
                    if (e.kind == geometry::SdfEditKind::CarveSphere) {
                        const Vec3Mm dug = from_chunk(c, e.local_center_mm);
                        towards = {dug.x - room.x, 0LL, dug.z - room.z};
                    }
            }
            const float first = det_atan2_f(static_cast<float>(towards.z), static_cast<float>(towards.x));
            for (int turn = 0; turn < 16 && !found; ++turn) {
                const int out = (turn + 1) / 2;
                const float angle = first + ((turn % 2 == 0) ? 1.0f : -1.0f) * static_cast<float>(out) * kPiF / 8.0f;
                const double ux = static_cast<double>(det_cos_f(angle)), uz = static_cast<double>(det_sin_f(angle));
                const auto at = [&](double out_mm) {
                    return Vec3Mm{room.x + std::llround(ux * out_mm), room.y, room.z + std::llround(uz * out_mm)};
                };
                double out_mm = 0.0;
                std::int64_t free_mm = 0;
                while (out_mm < 13'000.0 && (free_mm = eval_collision_sdf_mm(at(out_mm), around)) > 5LL)
                    out_mm += static_cast<double>(std::clamp<std::int64_t>(free_mm * 6 / 10, 10LL, 500LL));
                if (free_mm > 5LL || out_mm < 2'600.0 || eval_world_sdf_global_mm(at(out_mm)) > 0.06f ||
                    eval_world_sdf_global_mm(at(out_mm + 1'300.0)) > 0.0f)
                    continue;
                const auto ground = rock_along_y(at(out_mm - 2'200.0), -1, 4'000LL, around);
                const Vec3Mm middle = at(out_mm + 200.0), in = in_chunk(c, middle);
                if (!ground || std::min(in.x, in.z) < 1'000LL || std::max(in.x, in.z) > kChunkExtentMm - 1'000LL)
                    continue;
                rock.middle_mm = in;
                rock.target_mm = at(out_mm - 2'200.0);
                rock.target_mm.y = *ground;
                found = true;
            }
        } else {
            found = try_around(room, 4, 1'500LL, [&](Vec3Mm at) {
                const auto place = fall_place(*plan, at, 2'600LL, around);
                if (!place) return false;
                set_roof_slab(rock, *place);
                return true;
            });
        }
        if (!found) continue;
        const ChunkCoord3D here = origin_chunk();
        const bool seen = std::max({std::llabs(c.x - here.x), std::llabs(c.y - here.y), std::llabs(c.z - here.z)}) <= 1;
        if (seen) {
            (void)let_fall(rock, now);
        } else {
            lay_down(rock, now);
        }
        if (!fall.is_rockburst) {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            chunk_collapsed_[c] = true;
        }
        const Vec3Mm middle = from_chunk(c, rock.middle_mm);
        constexpr std::int64_t kReachMm = 6'200LL;
        for (std::int64_t z = floor_div(middle.z - kReachMm, kChunkExtentMm);
             z <= floor_div(middle.z + kReachMm, kChunkExtentMm); ++z)
            for (std::int64_t y = floor_div(middle.y - kReachMm, kChunkExtentMm);
                 y <= floor_div(middle.y + kReachMm, kChunkExtentMm); ++y)
                for (std::int64_t x = floor_div(middle.x - kReachMm, kChunkExtentMm);
                     x <= floor_div(middle.x + kReachMm, kChunkExtentMm); ++x)
                    enqueue_chunk_mesh_rebuild(ChunkCoord3D{x, y, z}, 0u);
    }
}

void InfiniteWorldStreamer::fall_on_player(Vec3Mm player_mm, FpsControllerState& ctrl, float dt,
                                           LivingWorldAudioEvents* out_events) {
    std::optional<Vec3Mm> hit_from;
    float hit_mps = 0.0f;
    if (!ctrl.is_dead && !ctrl.free_fly) {
        std::lock_guard<std::mutex> flk(fracture_mtx_);
        const std::int64_t feet = player_mm.y - std::llround(static_cast<double>(ctrl.eye_height_m) * 1000.0);
        for (auto& falling : active_fracture_debris_) {
            if (!falling.debris || falling.hit_player) continue;
            for (const auto& piece : falling.debris->snapshot_shards()) {
                const auto v = [&](std::int64_t mm_s) { return static_cast<float>(mm_s) * 0.001f; };
                const float mps =
                    std::sqrt(v(piece.vel_mm_s.x) * v(piece.vel_mm_s.x) + v(piece.vel_mm_s.y) * v(piece.vel_mm_s.y) +
                              v(piece.vel_mm_s.z) * v(piece.vel_mm_s.z));
                if (mps < 2.5f || mps <= hit_mps) continue;
                const std::int64_t half = std::clamp<std::int64_t>(
                    simulation::structure::volume_conserved_dome_radius_mm(piece.volume_mm3), 120LL, 480LL);
                const std::int64_t dx = piece.pos_mm.x - player_mm.x, dz = piece.pos_mm.z - player_mm.z;
                const std::int64_t reach = 300LL + half;
                if (dx * dx + dz * dz > reach * reach || piece.pos_mm.y < feet || piece.pos_mm.y > player_mm.y + half)
                    continue;
                falling.hit_player = true;
                hit_mps = mps;
                hit_from = piece.pos_mm;
            }
        }
    }
    if (hit_from) {
        apply_player_damage(ctrl, std::clamp(2.2f * hit_mps, 8.0f, 24.0f), "Rock that fell from the roof",
                            HitSource{HitKind::FallingRock, *hit_from});
        ctrl.stagger_timer_s = 0.55f;
        ctrl.camera_dip_vel += 3.6f;
        ctrl.camera_roll_rad = 0.15f;
        if (out_events) out_events->hit_by_rock = true;
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    for (auto& cloud : fall_dust_) {
        if (!cloud.heard && out_events && !out_events->roof_fell) {
            cloud.heard = true;
            out_events->roof_fell = true;
            out_events->roof_fell_mm = cloud.roof_mm;
        }
        cloud.age_s += dt;
    }
    std::erase_if(fall_dust_, [](const FallDust& cloud) { return cloud.age_s > kFallDustSeconds; });
}

void InfiniteWorldStreamer::set_roof_slab(LooseRock& rock, const FallPlace& place) const noexcept {
    // Its underside hangs a hand below the roof.
    rock.half_mm = kRoofSlabHalfMm;
    rock.middle_mm = in_chunk(rock.chunk, place.roof_mm);
    rock.middle_mm.y += kRoofSlabHalfMm.y - 100LL;
    rock.target_mm = {place.roof_mm.x, place.floor_mm, place.roof_mm.z};
}

} // namespace islwe::runtime
