// Puts a body where the walks stuck, says what is around it, and lets it walk and jump in eight directions for two
// seconds each.
#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
    {42, {-18'287, 11'838, 48'544}, "beside the rail bank"},
    {42, {-302'289, 110'944, 12'544}, "rock alone"},
    {42, {-514'449, 109'274, -39'657}, "rock alone, after digging"},
    {42, {-545'700, 79'400, -71'100}, "between two crystals"},
    {2026, {124'270, 12'657, 19'669}, "rock alone"},
    {2026, {124'124, 12'657, 18'607}, "rock alone, a metre on"},
    {2026, {-25'332, 12'355, -10'216}, "rock alone"},
    {777, {-708'639, 143'644, 533'610}, "rock alone"},
    {777, {-647'504, 143'454, 515'004}, "something built"},
    {777, {-699'270, 208'818, 731'282}, "six seconds"},
    {777, {-698'702, 208'905, 731'208}, "six seconds, half a metre on"},
    {777, {93'900, -60'500, -43'500}, "does not get out (3.6.0)"},
    {777, {-134'366, 14'007, 13'239}, "does not get out"},
    {777, {122'890, -20'570, -168'040}, "head in the rock"},
    {777, {122'960, -20'570, -168'040}, "head beside the rock"},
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
            if (first_out < 0 && body.grounded && (far > 1'000.0 || at.y < eye.y - 1'720 - 1'000)) first_out = i;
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

int main() {
    std::vector<config::WorldGenerator> all{config::WorldGenerator::V370, config::WorldGenerator::V300};
    if (config::kNewestGenerator != config::WorldGenerator::V370) all.push_back(config::kNewestGenerator);
    for (const auto generator : all) {
        std::unique_ptr<InfiniteWorldStreamer> s;
        std::uint64_t seed = 0;
        for (const auto& p : kPlaces) {
            if (!s || seed != p.seed) {
                WorldSource source(seed128_from_u64(0x1517E2026ull, p.seed));
                source.generator = generator;
                s = std::make_unique<InfiniteWorldStreamer>(source, 1u, 0u, 400u);
                seed = p.seed;
            }
            const ChunkCoord3D c{floor_div(p.eye.x, kChunkExtentMm), floor_div(p.eye.y, kChunkExtentMm),
                                 floor_div(p.eye.z, kChunkExtentMm)};
            float lx = 16.0f, ly = 12.0f, lz = 16.0f;
            s->teleport_to_chunk(c.x, c.y, c.z, lx, ly, lz, false);
            std::printf("== generator %u seed %llu at %lld %lld %lld (%s)\n", static_cast<unsigned>(generator),
                        (unsigned long long)p.seed, (long long)p.eye.x, (long long)p.eye.y, (long long)p.eye.z,
                        p.name);
            look(*s, p, c);
            int out = 0, deepest = 1000;
            go(*s, p.eye, c, 120, false, out, deepest);
            std::printf("  gets out in %d of 16 ways, eye at least %d mm from the rock\n", out, deepest);
            // The notes name some places to 0.1 m only: each place around with room for a body
            int n = 0, none = 0;
            for (int ix = -2; ix <= 2; ++ix)
                for (int iz = -2; iz <= 2; ++iz)
                    for (int iy = -1; iy <= 1; ++iy) {
                        const Vec3Mm e{p.eye.x + ix * 100, p.eye.y + iy * 60, p.eye.z + iz * 100};
                        bool room = true;
                        for (const std::int64_t up : {350, 900, 1'680})
                            room = room && s->eval_collision_sdf_mm({e.x, e.y - 1'720 + up, e.z}) >= 130;
                        if (!room) continue;
                        ++n;
                        int o = 0, d = 1000;
                        go(*s, e, c, 120, true, o, d);
                        if (o == 0) ++none;
                        if (o == 0)
                            std::printf("  from %+d %+d %+d: no way out, eye %d\n", ix * 100, iy * 60, iz * 100, d);
                    }
            std::printf("  around it: %d places with room, no way out of %d\n", n, none);
            std::fflush(stdout);
        }
    }
    return 0;
}
