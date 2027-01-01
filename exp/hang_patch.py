import sys
p = "apps/islwe_game/scripted_walk.cpp"
s = open(p, encoding="utf-8").read()
s = s.replace('#include <algorithm>\n', '#include "infinite_world_internal.hpp"\n\n#include <algorithm>\n#include <cstdio>\n', 1)
head = "void ScriptedWalk::steer(platform::InputState& in, const world::World& w, runtime::InfiniteWorldStreamer& streamer,"
assert s.count(head) == 1
s = s.replace(head, r'''static void what_is_there(runtime::InfiniteWorldStreamer& streamer, std::int64_t step, Vec3Mm eye, Vec3Mm feet, const PlayState& st, const char* why) {
    std::printf("HANG step %lld %s eye %lld %lld %lld feet_y %lld stance %.2f vy %.2f\n", (long long)step, why, (long long)eye.x, (long long)eye.y, (long long)eye.z, (long long)feet.y, (double)st.fps_ctrl.eye_height_m, (double)st.fps_ctrl.vy);
    const std::int64_t cx = floor_div(eye.x, kChunkExtentMm), cy = floor_div(eye.y, kChunkExtentMm), cz = floor_div(eye.z, kChunkExtentMm);
    for (const std::int64_t up : {-200LL, 0LL, 350LL, 900LL, 1300LL, 1680LL}) {
        const Vec3Mm q{eye.x, feet.y + up, eye.z};
        std::uint16_t mat = 0;
        const auto d = streamer.eval_collision_sdf_mm(q, &mat);
        std::printf("  at %lld: solid %lld mat %u, rock %.0f;", (long long)up, (long long)d, (unsigned)mat, (double)streamer.eval_world_sdf_global_mm(q) * 1000.0);
        for (int k = 0; k < 8; ++k) {
            const double a = k * 0.785398;
            const Vec3Mm r{q.x + std::llround(350.0 * std::sin(a)), q.y, q.z - std::llround(350.0 * std::cos(a))};
            std::uint16_t m2 = 0;
            const auto e = streamer.eval_collision_sdf_mm(r, &m2);
            std::printf(" %lld/%.0f/%u", (long long)e, (double)streamer.eval_world_sdf_global_mm(r) * 1000.0, (unsigned)m2);
        }
        std::printf("\n");
    }
    for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (int dz = -1; dz <= 1; ++dz) {
        const auto plan = streamer.ensure_plan(cx + dx, cy + dy, cz + dz);
        if (dx == 0 && dy == 0 && dz == 0) std::printf("  room %lld %lld %lld %s\n", (long long)cx, (long long)cy, (long long)cz, std::string(runtime::chunk_archetype_name(plan->archetype)).c_str());
        for (const auto& c : plan->prop_colliders) {
            double least = 1e9;
            for (std::int64_t up = 0; up <= 1700; up += 100) {
                const Vec3Mm rel{eye.x - plan->coord.x * kChunkExtentMm, feet.y + up - plan->coord.y * kChunkExtentMm, eye.z - plan->coord.z * kChunkExtentMm};
                least = std::min(least, runtime::detail::eval_collider_mm_d(c, rel));
            }
            if (least < 700.0) std::printf("  body of (%d %d %d) shape %d mat %u climb %d half %lld %lld %lld at %lld %lld %lld: %.0f mm from the player\n", dx, dy, dz, (int)c.shape, (unsigned)c.mat_id, (int)c.climbable, (long long)c.half_extents_mm.x, (long long)c.half_extents_mm.y, (long long)c.half_extents_mm.z, (long long)(c.local_mm.x + plan->coord.x * kChunkExtentMm), (long long)(c.local_mm.y + plan->coord.y * kChunkExtentMm), (long long)(c.local_mm.z + plan->coord.z * kChunkExtentMm), least);
        }
    }
    for (const auto& e : streamer.snapshot_entities()) {
        const double away = std::hypot((double)(e.pos_mm.x - eye.x), (double)(e.pos_mm.z - eye.z));
        if (e.active && away < 1500.0 && std::llabs(e.pos_mm.y - feet.y) < 2500) std::printf("  entity kind %d %.0f mm away, %lld up\n", (int)e.kind, away, (long long)(e.pos_mm.y - feet.y));
    }
    std::fflush(stdout);
}

''' + head, 1)
old = '''        note("hangs at the rock", eye, "falls, and does not get lower, for three seconds");
'''
assert s.count(old) == 1
s = s.replace(old, old + '''        what_is_there(streamer, step_, eye, feet, st, "hangs");
''', 1)
old = '''    if (step_ % 200 == 0) {
'''
assert s.count(old) == 1
s = s.replace(old, r'''    if (step_ % 20 == 0 && step_ >= 24'000 && step_ < 26'800)
        std::printf("WAY %lld eye %lld %lld %lld on_ground %d way %zu of %zu lost %lld stuck %lld confined %lld goal %d dig %lld digs %lld dead %d\n", (long long)step_, (long long)eye.x, (long long)eye.y, (long long)eye.z, (int)st.fps_ctrl.grounded, at_, way_.size(), (long long)lost_, (long long)stuck_, (long long)confined_, (int)goal_.has_value(), (long long)dig_left_, (long long)digs_, (int)st.fps_ctrl.is_dead);
''' + old, 1)
open(p, "w", encoding="utf-8").write(s)
