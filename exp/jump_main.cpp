#include "infinite_world.hpp"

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

void list(const char* kind, const std::vector<SdfCapsule3f>& all, double lx, double ly, double lz) {
    int i = 0;
    for (const auto& c : all) {
        const auto& b = c.bounds;
        const bool near = lx > b.min_x - 1.0f && lx < b.max_x + 1.0f && ly > b.min_y - 1.0f && ly < b.max_y + 1.0f &&
                          lz > b.min_z - 1.0f && lz < b.max_z + 1.0f;
        if (near)
            std::printf("  %s %d a %.3f %.3f %.3f b %.3f %.3f %.3f r %.3f %.3f floor %d %.3f %.3f mat %d bounds %.3f..%.3f %.3f..%.3f %.3f..%.3f\n",
                        kind, i, c.ax, c.ay, c.az, c.bx, c.by, c.bz, c.ra, c.rb, c.has_floor ? 1 : 0, c.floor_a,
                        c.floor_b, static_cast<int>(c.mat_id), b.min_x, b.max_x, b.min_y, b.max_y, b.min_z, b.max_z);
        ++i;
    }
}

} // namespace

int main() {
    for (const auto generator : {config::WorldGenerator::V370, config::WorldGenerator::V300}) {
        WorldSource source(seed128_from_u64(0x1517E2026ull, 777u));
        source.generator = generator;
        auto s = std::make_unique<InfiniteWorldStreamer>(source, 1u, 32u, 400u);
        const auto p = s->ensure_plan(3, -1, -6);
        std::printf("== generator %u archetype %s roof care %d at %.2f %.2f r %.2f\n", static_cast<unsigned>(generator),
                    chunk_archetype_name(p->archetype), static_cast<int>(p->roof_care), p->roof_care_lx,
                    p->roof_care_lz, p->roof_care_r);
        std::printf("  hub %.2f %.2f %.2f radii %.2f %.2f %.2f floor %.2f water %.2f csg %lld..%lld %lld..%lld %lld..%lld\n",
                    p->hub_lx, p->hub_ly, p->hub_lz, p->hub_rx, p->hub_ry, p->hub_rz, p->floor_ly, p->water_ly,
                    static_cast<long long>(p->csg_bounds_mm.min.x), static_cast<long long>(p->csg_bounds_mm.max.x),
                    static_cast<long long>(p->csg_bounds_mm.min.y), static_cast<long long>(p->csg_bounds_mm.max.y),
                    static_cast<long long>(p->csg_bounds_mm.min.z), static_cast<long long>(p->csg_bounds_mm.max.z));
        for (std::int64_t dz = -1; dz <= 1; ++dz)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    const auto n = s->ensure_plan(3 + dx, -1 + dy, -6 + dz);
                    const double lx = 24.589 - 32.768 * static_cast<double>(dx),
                                 ly = 12.203 - 32.768 * static_cast<double>(dy),
                                 lz = 28.569 - 32.768 * static_cast<double>(dz);
                    std::printf(" plan %lld %lld %lld\n", static_cast<long long>(dx), static_cast<long long>(dy),
                                static_cast<long long>(dz));
                    list("way", n->horiz_capsules, lx, ly, lz);
                    list("ramp", n->spiral_ramps, lx, ly, lz);
                    list("shaft", n->vertical_shafts, lx, ly, lz);
                    list("stone", n->solid_speleothems, lx, ly, lz);
                }
        for (const std::int64_t y : {-21'020, -20'640, -20'565, -20'547})
            for (const std::int64_t z : {-168'039, -167'990}) {
                std::printf("  y %lld z %lld:", static_cast<long long>(y), static_cast<long long>(z));
                for (std::int64_t x = 122'400; x <= 123'600; x += 40) {
                    std::uint16_t mat = 0;
                    const float with = s->eval_world_sdf_global_mm({x, y, z}, &mat);
                    const float bare = s->eval_world_sdf_global_mm({x, y, z}, nullptr, false);
                    std::printf(" %lld:%.3f/%.3f/%d", static_cast<long long>(x - 122'000), static_cast<double>(with),
                                static_cast<double>(bare), static_cast<int>(mat));
                }
                std::printf("\n");
            }
    }
    return 0;
}
