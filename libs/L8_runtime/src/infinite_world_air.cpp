#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace islwe::runtime {

using namespace detail;

// The one place that says what the air is somewhere. Whatever burns, breathes or measures there asks here (§9.1, §9.2).
std::optional<simulation::SafetyLampReading> InfiniteWorldStreamer::air_at(ChunkCoord3D c, float lx, float ly, float lz,
                                                                           bool lying) {
    if (attached_world_ == nullptr) return std::nullopt;
    const std::uint8_t zone = gas_zone_at(*ensure_plan(c.x, c.y, c.z), ly, lying);
    auto air = simulation::air_at(*attached_world_, c, lx, zone, lz);
    if (!air && !(c == origin_chunk())) {
        sync_chunk_to_world(*attached_world_, c); // Nobody has been in this room yet
        air = simulation::air_at(*attached_world_, c, lx, zone, lz);
    }
    return air;
}

// A flame or a spark that is not behind gauze. Returns whether the air there exploded.
bool InfiniteWorldStreamer::set_off_firedamp(Vec3Mm at_mm) {
    if (attached_world_ == nullptr || !attached_world_->Omega.rules.gameplay.enable_firedamp_deflagration) return false;
    const ChunkCoord3D c{floor_div(at_mm.x, kChunkExtentMm), floor_div(at_mm.y, kChunkExtentMm),
                         floor_div(at_mm.z, kChunkExtentMm)};
    const auto at = mm_to_chunk_local_f(at_mm, c);
    const auto air = air_at(c, at[0], at[1], at[2]);
    if (!air || !air->explosive_envelope) return false;
    simulation::RecordedCommand cmd{};
    cmd.command_type = "ignite_fire";
    cmd.chunk = c;
    cmd.arg0 = gas_zone_at(*ensure_plan(c.x, c.y, c.z), at[1]);
    cmd.arg1 = 250LL;
    cmd.arg2 = 1'650'000LL;
    cmd.arg3 = 1LL;
    cmd.tag = std::to_string(at_mm.x) + "," + std::to_string(at_mm.y) + "," + std::to_string(at_mm.z);
    dispatch_world_command(*attached_world_, std::move(cmd));
    return true;
}

// Every explosion since the last step, whoever lit it, is heard, and hurts and throws whoever it reaches (§9.2, §12.1).
void InfiniteWorldStreamer::feel_blasts(Vec3Mm body_mm, FpsControllerState& ctrl, LivingWorldAudioEvents* out_events) {
    if (attached_world_ == nullptr) return;
    std::vector<Vec3Mm> blasts;
    const auto& events = attached_world_->Theta.events;
    for (auto e = events.rbegin(); e != events.rend() && e->sequence >= blasts_felt_up_to_; ++e)
        if (e->type == world::WorldEventType::FiredampBlast) blasts.push_back(e->location_mm);
    blasts_felt_up_to_ = attached_world_->Theta.next_seq;
    CollisionSurroundings around;
    around.may_use_prepared = true;
    for (auto blast = blasts.rbegin(); blast != blasts.rend(); ++blast) {
        const Vec3Mm at = *blast;
        const float dx = static_cast<float>(body_mm.x - at.x) * 0.001f;
        const float dy = static_cast<float>(body_mm.y - at.y) * 0.001f;
        const float dz = static_cast<float>(body_mm.z - at.z) * 0.001f;
        const float flat_m = det_hypot_f(dx, dz);
        const float away_m = std::max(det_hypot_f(flat_m, dy), 0.5f);
        if (out_events && away_m < 80.0f) {
            out_events->firedamp_deflagration = true;
            out_events->firedamp_mm = at;
        }
        if (!ctrl.free_fly && !ctrl.is_dead && away_m < 10.0f &&
            simulation::clear_line(
                at, body_mm, [&](Vec3Mm p) { return eval_collision_sdf_mm(p, around); }, last_perception_.work)) {
            apply_player_damage(ctrl, 42.0f * (1.0f - away_m / 10.0f), "Firedamp CH4 deflagration",
                                HitSource{HitKind::Blast, at});
            if (!ctrl.is_dead && flat_m > 1e-3f) {
                constexpr double kMaxBlastPushMmS = 6'000.0; // §12.1
                const double push_mm_s = std::min(kMaxBlastPushMmS, 12'000.0 / static_cast<double>(away_m));
                const std::int64_t push_x =
                    std::llround((static_cast<double>(dx) / static_cast<double>(flat_m)) * push_mm_s);
                const std::int64_t push_z =
                    std::llround((static_cast<double>(dz) / static_cast<double>(flat_m)) * push_mm_s);
                physics::PhysicsWorld::push_character(auth_char_body_, push_x, push_z);
                ctrl.vx += static_cast<float>(push_x) * 0.001f;
                ctrl.vz += static_cast<float>(push_z) * 0.001f;
            }
            ctrl.camera_roll_rad = 0.16f;
        }
        const ChunkCoord3D room{floor_div(at.x, kChunkExtentMm), floor_div(at.y, kChunkExtentMm),
                                floor_div(at.z, kChunkExtentMm)};
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& thing : population().things) {
            if (!thing.active || thing.home_chunk != room) continue;
            const float px = static_cast<float>(thing.body.pos_mm.x - at.x) * 0.001f;
            const float pz = static_cast<float>(thing.body.pos_mm.z - at.z) * 0.001f;
            const float pd = std::max(det_hypot_f(px, pz), 0.4f);
            if (pd >= 11.0f) continue;
            const float imp_mm_s = 8500.0f / pd;
            thing.body.vel_mm_s.x += static_cast<std::int64_t>((px / pd) * imp_mm_s);
            thing.body.vel_mm_s.y += 2600LL;
            thing.body.vel_mm_s.z += static_cast<std::int64_t>((pz / pd) * imp_mm_s);
            thing.body.sleeping = false;
        }
    }
}

} // namespace islwe::runtime
