// Puts a body where the walks stuck, says what is around it, and lets it walk and jump in eight directions for two
// seconds each.
#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"

using namespace islwe;
using namespace islwe::runtime;

namespace {

struct Place {
    std::uint64_t seed;
    Vec3Mm eye;
    const char* name;
};

const Place kPlaces[] = {
    {777, {207'359, 33'962, -61'183}, "holds the player in the hour walk"},
};

struct Body {
    float lx{0}, ly{0}, lz{0};
    FpsControllerState ctrl{};
};

Body put(InfiniteWorldStreamer& s, Vec3Mm eye, ChunkCoord3D c) {
    Body b{};
    b.lx = static_cast<float>(eye.x - c.x * kChunkExtentMm) * 0.001f;
    b.ly = static_cast<float>(eye.y - c.y * kChunkExtentMm) * 0.001f;
    b.lz = static_cast<float>(eye.z - c.z * kChunkExtentMm) * 0.001f;
    b.ctrl.eye_height_m = 1.72f;
    s.sync_authoritative_body_from_local(b.lx, b.ly, b.lz, b.ctrl);
    return b;
}

void look(InfiniteWorldStreamer& s, const Place& p, ChunkCoord3D c) {
    const Vec3Mm feet{p.eye.x, p.eye.y - 1'720, p.eye.z};
    for (const std::int64_t up : {-400LL, -200LL, -50LL, 0LL, 100LL, 350LL, 600LL, 900LL, 1300LL, 1680LL, 1720LL, 2100LL, 2600LL}) {
        const Vec3Mm q{feet.x, feet.y + up, feet.z};
        std::uint16_t mat = 0;
        const auto d = s.eval_collision_sdf_mm(q, &mat);
        std::printf("  %5lld: solid %5lld mat %2u, rock %5.0f;", (long long)up, (long long)d, (unsigned)mat,
                    (double)s.eval_world_sdf_global_mm(q) * 1000.0);
        for (int k = 0; k < 8; ++k) {
            const double a = k * 0.785398;
            const Vec3Mm r{q.x + std::llround(350.0 * std::sin(a)), q.y, q.z - std::llround(350.0 * std::cos(a))};
            std::uint16_t m2 = 0;
            const auto e = s.eval_collision_sdf_mm(r, &m2);
            std::printf(" %lld/%.0f/%u", (long long)e, (double)s.eval_world_sdf_global_mm(r) * 1000.0, (unsigned)m2);
        }
        std::printf("\n");
    }
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
                const auto plan = s.ensure_plan(c.x + dx, c.y + dy, c.z + dz);
                if (dx == 0 && dy == 0 && dz == 0) std::printf("  room %s\n", chunk_archetype_name(plan->archetype));
                for (const auto& k : plan->prop_colliders) {
                    double least = 1e9;
                    for (std::int64_t up = 0; up <= 1700; up += 100) {
                        const Vec3Mm rel{feet.x - plan->coord.x * kChunkExtentMm,
                                         feet.y + up - plan->coord.y * kChunkExtentMm,
                                         feet.z - plan->coord.z * kChunkExtentMm};
                        least = std::min(least, runtime::detail::eval_collider_mm_d(k, rel));
                    }
                    if (least < 900.0)
                        std::printf("  body of (%d %d %d) shape %d mat %u climb %d half %lld %lld %lld at %lld %lld "
                                    "%lld: %.0f mm away\n",
                                    dx, dy, dz, (int)k.shape, (unsigned)k.mat_id, (int)k.climbable,
                                    (long long)k.half_extents_mm.x, (long long)k.half_extents_mm.y,
                                    (long long)k.half_extents_mm.z,
                                    (long long)(k.local_mm.x + plan->coord.x * kChunkExtentMm),
                                    (long long)(k.local_mm.y + plan->coord.y * kChunkExtentMm),
                                    (long long)(k.local_mm.z + plan->coord.z * kChunkExtentMm), least);
                }
            }
}

void go(InfiniteWorldStreamer& s, Vec3Mm eye, ChunkCoord3D c, int steps, bool quiet, int& out, int& deepest) {
    for (int way = -1; way < 16; ++way) {
        Body b = put(s, eye, c);
        const double a = (way % 8) * 0.785398;
        const float wx = way < 0 ? 0.0f : (float)std::sin(a), wz = way < 0 ? 0.0f : -(float)std::cos(a);
        const bool jumps = way >= 8;
        int in_air = 0, most_in_air = 0, eye_in_rock = 0, first_out = -1;
        Vec3Mm last = eye;
        for (int i = 0; i < steps; ++i) {
            s.step_fps_controller(b.lx, b.ly, b.lz, b.ctrl, wx, wz, 0.0f, false, jumps && i % 20 < 10, false, false,
                                  1.0f / 60.0f);
            const auto& body = s.authoritative_character_body();
            const Vec3Mm at{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm};
            const bool still = at.x == last.x && at.y == last.y && at.z == last.z;
            in_air = (!body.grounded && still) ? in_air + 1 : 0;
            most_in_air = std::max(most_in_air, in_air);
            last = at;
            const auto v = s.view_from(b.lx, b.ly - b.ctrl.camera_dip_m, b.lz);
            const double room = (double)s.eval_local_sdf(v[0], v[1], v[2]) * 1000.0;
            deepest = std::min(deepest, (int)room);
            if (room < 0.0) ++eye_in_rock;
            const double far = std::hypot((double)(at.x - eye.x), (double)(at.z - eye.z));
            if (first_out < 0 && (far > 1'000.0 || at.y < eye.y - 1'720 - 1'000)) first_out = i;
        }
        if (first_out >= 0 && way >= 0) ++out;
        if (quiet) continue;
        const auto& body = s.authoritative_character_body();
        std::printf("  %s %d: moved %lld %lld %lld, ground %d mode %d, hangs %d, out at %d, eye in rock %d\n",
                    way < 0 ? "stands" : (jumps ? "jumps" : "walks"), way < 0 ? 0 : way % 8 * 45,
                    (long long)(body.pos.x_mm - eye.x), (long long)(body.pos.y_mm - eye.y + 1'720),
                    (long long)(body.pos.z_mm - eye.z), (int)body.grounded, (int)body.mode, most_in_air, first_out,
                    eye_in_rock);
    }
}

} // namespace

// A walk without a picture: runs, turns, jumps and crouches at random from the middle of a room on, and says where the
// body stays although it is moved into every direction.
struct Random {
    std::uint64_t s;
    std::uint32_t operator()() {
        s ^= s << 13, s ^= s >> 7, s ^= s << 17;
        return static_cast<std::uint32_t>(s >> 32);
    }
};

int main(int argc, char** argv) {
    const std::uint64_t seed = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 777u;
    const int rooms = argc > 2 ? std::atoi(argv[2]) : 40, seconds = argc > 3 ? std::atoi(argv[3]) : 120;
    for (const auto generator : {config::kNewestGenerator, config::WorldGenerator::V370}) {
        WorldSource source(seed128_from_u64(0x1517E2026ull, seed));
        source.generator = generator;
        auto s = std::make_unique<InfiniteWorldStreamer>(source, 1u, 0u, 400u);
        const auto enter = [&](ChunkCoord3D c) {
            float lx = 16.0f, ly = 12.0f, lz = 16.0f;
            s->teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
            return Vec3Mm{c.x * kChunkExtentMm + std::llround((double)lx * 1000.0), c.y * kChunkExtentMm + std::llround((double)ly * 1000.0),
                          c.z * kChunkExtentMm + std::llround((double)lz * 1000.0)};
        };
        for (const auto& p : kPlaces) {
            if (p.seed != seed) continue;
            const ChunkCoord3D c{floor_div(p.eye.x, kChunkExtentMm), floor_div(p.eye.y, kChunkExtentMm), floor_div(p.eye.z, kChunkExtentMm)};
            (void)enter(c);
            std::printf("== generator %u seed %llu at %lld %lld %lld (%s)\n", static_cast<unsigned>(generator), (unsigned long long)p.seed,
                        (long long)p.eye.x, (long long)p.eye.y, (long long)p.eye.z, p.name);
            look(*s, p, c);
            int out = 0, deepest = 1000;
            go(*s, p.eye, c, 120, false, out, deepest);
            std::printf("  gets out in %d of 16 ways, eye at least %d mm from the rock\n", out, deepest);
        }
        Random draw{seed * 977u + 12'345u};
        std::int64_t all_steps = 0, held = 0, hangs = 0, in_rock = 0, far_mm = 0, by_side = 0;
        for (int r = 0; r < rooms; ++r) {
            const ChunkCoord3D first{static_cast<std::int64_t>(draw() % 41u) - 20, static_cast<std::int64_t>(draw() % 9u) - 4,
                                     static_cast<std::int64_t>(draw() % 41u) - 20};
            const Vec3Mm from = enter(first);
            ChunkCoord3D c = first;
            Body b = put(*s, from, c);
            Vec3Mm last{}, anchor = from;
            int still = 0, air = 0, left = 0, within = 0;
            float wx = 0, wz = 0;
            bool jumps = false, low = false;
            int shown = 0;
            for (int i = 0; i < seconds * 60; ++i, ++all_steps) {
                if (left-- <= 0) {
                    left = 20 + static_cast<int>(draw() % 160u);
                    const double a = static_cast<double>(draw() % 360u) * 0.0174533;
                    wx = (float)std::sin(a), wz = -(float)std::cos(a);
                    jumps = draw() % 3u == 0u;
                    low = draw() % 6u == 0u;
                }
                s->step_fps_controller(b.lx, b.ly, b.lz, b.ctrl, wx, wz, 0.0f, draw() % 2u == 0u, jumps && i % 20 < 10, low, false, 1.0f / 60.0f);
                const ChunkCoord3D now_in = s->origin_chunk();
                const auto& body = s->authoritative_character_body();
                const Vec3Mm at{body.pos.x_mm, body.pos.y_mm, body.pos.z_mm};
                c = now_in;
                far_mm += std::llround(std::hypot((double)(at.x - last.x), (double)(at.z - last.z))) * (last.x != 0);
                const bool same = at.x == last.x && at.y == last.y && at.z == last.z;
                last = at;
                air = same && !body.grounded ? air + 1 : 0;
                still = same ? still + 1 : 0;
                if (air == 60) {
                    ++hangs;
                    std::printf("HANGS gen %u at %lld %lld %lld mode %d\n", (unsigned)generator, (long long)at.x, (long long)at.y, (long long)at.z, (int)body.mode);
                }
                const auto v = s->view_from(b.lx, b.ly - b.ctrl.camera_dip_m, b.lz);
                if (s->eval_local_sdf(v[0], v[1], v[2]) < 0.0f) {
                    if (in_rock++ < 5) std::printf("EYE gen %u at %lld %lld %lld\n", (unsigned)generator, (long long)at.x, (long long)at.y, (long long)at.z);
                }
                // Within half a metre for twelve seconds, in which it went about ten ways
                if (std::hypot((double)(at.x - anchor.x), (double)(at.z - anchor.z)) > 500.0 || std::llabs(at.y - anchor.y) > 900) {
                    anchor = at;
                    within = 0;
                } else if (++within == 720) {
                    within = 0;
                    const Vec3Mm eye{at.x, at.y + 1'720, at.z};
                    int out = 0, deepest = 1000;
                    const int height = body.height_mm, mode = (int)body.mode;
                    go(*s, eye, c, 240, true, out, deepest);
                    std::printf("KEPT gen %u at %lld %lld %lld height %d mode %d: %d of 16 ways out in 4 s, still %d\n", (unsigned)generator, (long long)at.x,
                                (long long)at.y, (long long)at.z, height, mode, out, still);
                    if (out == 0) {
                        ++held;
                        if (shown++ < 1) {
                            look(*s, Place{seed, eye, ""}, c);
                            go(*s, eye, c, 240, false, out, deepest);
                        }
                        break;
                    }
                    b = put(*s, eye, c);
                }
                if (still == 30 && body.grounded) ++by_side;
                if (b.ctrl.is_dead) break;
            }
            std::fflush(stdout);
        }
        std::printf("SUM gen %u seed %llu: %lld steps, %lld m, held for good %lld, hangs %lld, rests %lld, steps with the eye in rock %lld\n", (unsigned)generator,
                    (unsigned long long)seed, (long long)all_steps, (long long)(far_mm / 1000), (long long)held, (long long)hangs, (long long)by_side, (long long)in_rock);
    }
    return 0;
}
