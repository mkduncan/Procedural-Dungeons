// Where a step of the rock comes from: what each part of a room gives on both sides of it
#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"

using namespace islwe;
using namespace islwe::runtime;

int main(int argc, char** argv) {
    ScopedDeterministicFp fp;
    std::FILE* f = std::fopen(argc > 1 ? argv[1] : "steps.txt", "r");
    unsigned long long high = 0, seed = 0;
    long long x = 0, y = 0, z = 0;
    int axis = 0;
    std::unique_ptr<InfiniteWorldStreamer> st;
    unsigned long long had_high = 1, had_seed = 0;
    while (f && std::fscanf(f, "%llu %llu %lld %lld %lld %d", &high, &seed, &x, &y, &z, &axis) == 6) {
        if (!st || high != had_high || seed != had_seed) {
            WorldSource source(seed128_from_u64(high, seed));
            source.generator = config::kNewestGenerator;
            st = std::make_unique<InfiniteWorldStreamer>(source, 0u, 0u, 1'024u);
            had_high = high;
            had_seed = seed;
        }
        const Vec3Mm q{x, y, z};
        const Vec3Mm p{x - 10 * (axis == 0), y - 10 * (axis == 1), z - 10 * (axis == 2)};
        const ChunkCoord3D c{floor_div(p.x, kChunkExtentMm), floor_div(p.y, kChunkExtentMm), floor_div(p.z, kChunkExtentMm)};
        std::array<std::shared_ptr<const ChunkPlan>, 27> nb{};
        for (std::int64_t i = 0; i < 27; ++i)
            nb[i] = st->ensure_plan(c.x + i % 3 - 1, c.y + i / 3 % 3 - 1, c.z + i / 9 - 1);
        std::printf("== seed %llu at (%lld, %lld, %lld) axis %d, room %s of (%lld %lld %lld), in it (%lld, %lld, %lld)\n", seed, x, y, z,
                    axis, chunk_archetype_name(nb[13]->archetype), (long long)c.x, (long long)c.y, (long long)c.z,
                    (long long)(x - c.x * kChunkExtentMm), (long long)(y - c.y * kChunkExtentMm), (long long)(z - c.z * kChunkExtentMm));
        for (const Vec3Mm& at : {p, q}) {
            runtime::detail::g_trace = true;
            const double d = st->eval_world_sdf_mm_exact(at, nb);
            runtime::detail::g_trace = false;
            std::printf("    is %.0f\n", d);
        }
    }
    return 0;
}
