#include "infinite_world_places.hpp"
#include <cstdlib>
#include <iomanip>
#include <sstream>
namespace islwe::tests {
namespace {
std::string list(const std::vector<float>& v) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(1);
    for (const float f : v) o << f << " ";
    return o.str();
}
}
void places_probe(std::uint64_t first, std::uint64_t last) {
    using namespace runtime;
    using namespace runtime::detail;
    std::map<std::string, std::array<int, 20>> sums;
    for (std::uint64_t s = first; s <= last; ++s) {
        const Seed128 seed = seed128_from_u64(0x1517E2026ull, s);
        InfiniteWorldStreamer st(seed, 1u, 0u, 2'048u);
        for (std::int64_t y = -2; y <= 1; ++y)
            for (std::int64_t z = -3; z <= 3; ++z)
                for (std::int64_t x = -3; x <= 3; ++x) {
                    const auto p = st.ensure_plan(x, y, z);
                    const bool mine = p->archetype == ChunkArchetype::DelverMine;
                    const bool town = p->archetype == ChunkArchetype::SubterraneanSettlement;
                    const bool dungeon = p->archetype == ChunkArchetype::AncientDungeon;
                    if (!mine && !town && !dungeon) continue;
                    const std::string kind = mine ? (p->has_water ? "mine with water" : "mine") : dungeon ? "dungeon" : "settlement " + std::to_string(p->settlement_district_role);
                    auto& n = sums[kind];
                    ++n[19];
                    for (int i = 0; i < 16; ++i)
                        if (stands(*p, i)) ++n[static_cast<std::size_t>(i)];
                    if (town && p->city_plan_v3.hydraulics.has_arched_bridge) ++n[18];
                    if (mine) {
                        const auto& m = p->mine_plan_v3.base;
                        n[11] += p->mine_lanes[0].bank_m > 0.0f && stands(*p, kMineRails);
                        n[12] += !p->has_mine_plan || m.has_minecart_rails;
                        n[13] += !p->has_mine_plan || m.has_oak_shoring;
                        n[14] += p->has_mine_plan && m.has_ventilation_brattices;
                        n[15] += p->has_mine_plan && m.has_gravity_sough;
                        if ((!p->has_mine_plan || m.has_minecart_rails) && !stands(*p, kMineRails))
                            std::cout << "[NORAIL] seed " << s << " (" << x << "," << y << "," << z << ") water " << p->has_water << " lane " << p->mine_lanes[0].floor_ly - p->floor_ly << " " << p->mine_lanes[0].z0 - p->hub_lz << " " << p->mine_lanes[0].z1 - p->hub_lz << " rail x " << mine_rail_x(*p) - p->hub_lx << " down " << p->down_shaft_lx - p->hub_lx << " " << p->down_shaft_lz - p->hub_lz << " up " << p->up_shaft_lx - p->hub_lx << " " << p->up_shaft_lz - p->hub_lz << std::endl;
                    }
                    if (town && p->has_water) ++n[17];
                    if (town) n[16] += static_cast<int>(p->city_plan_v3.districts.size());
                    const auto rock = [&](float lx, float ly, float lz) {
                        const auto g = [](std::int64_t c, float m) { return c * kChunkExtentMm + std::llround(static_cast<double>(m) * 1000.0); };
                        return st.eval_world_sdf_global_mm(Vec3Mm{g(x, lx), g(y, ly), g(z, lz)}, nullptr, false);
                    };
                    const auto from = [&](float lx, float ly, float lz, float to, float reach) {
                        for (float way = 0.0f; way < reach;) {
                            const float d = rock(lx, ly + to * way, lz);
                            if (d <= 0.005f) return to * way + ly - p->floor_ly;
                            way += std::clamp(0.5f * d, 0.02f, 0.5f);
                        }
                        return 99.0f;
                    };
                    std::cout << "[PLACE] seed " << s << " (" << x << "," << y << "," << z << ") " << kind << " pieces " << p->place_pieces << " hub " << p->hub_lx << " " << p->hub_lz << " r " << p->hub_rx << " " << p->hub_ry << " " << p->hub_rz << " hub_ly-floor " << p->hub_ly - p->floor_ly << " lobes " << p->secondary_lobes.size()
                              << " down " << (p->portal_down ? p->down_shaft_lx - p->hub_lx : 99.0f) << " " << (p->portal_down ? p->down_shaft_lz - p->hub_lz : 99.0f) << " r " << p->down_shaft_r << " up " << (p->portal_up ? p->up_shaft_lx - p->hub_lx : 99.0f) << " " << (p->portal_up ? p->up_shaft_lz - p->hub_lz : 99.0f)
                              << " bridge " << (town && p->city_plan_v3.hydraulics.has_arched_bridge) << std::endl;
                    if (!mine) continue;
                    if (s > first + 1u) continue;
                    for (const float dx : {-5.0f, -3.5f, -2.5f, -1.45f, 0.0f, 1.0f, 2.65f, 3.5f, 5.0f}) {
                        std::vector<float> under, over;
                        for (const float dz : {-7.0f, -6.0f, -5.0f, -4.6f, -3.0f, -2.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f, 4.6f, 5.0f, 6.0f, 7.0f}) {
                            under.push_back(from(p->hub_lx + dx, p->floor_ly + 2.2f, p->hub_lz + dz, -1.0f, 8.0f));
                            over.push_back(from(p->hub_lx + dx, p->floor_ly + 2.2f, p->hub_lz + dz, 1.0f, 16.0f));
                        }
                        std::cout << "[MINE]   dx " << dx << " floor " << list(under) << "| roof " << list(over) << std::endl;
                    }
                }
    }
    for (const auto& [kind, n] : sums) {
        std::cout << "[SUM] " << kind << ": " << n[19] << " rooms, pieces";
        for (int i = 0; i < 16; ++i) std::cout << " " << i << ":" << n[static_cast<std::size_t>(i)];
        std::cout << " plots " << n[16] << " water " << n[17] << " bridges planned " << n[18] << std::endl;
    }
}
void octree_probe(const Seed128& seed, Vec3Mm g) {
    runtime::InfiniteWorldStreamer st(seed, 1u, 16u, 320u);
    const ChunkCoord3D c{floor_div(g.x, kChunkExtentMm), floor_div(g.y, kChunkExtentMm), floor_div(g.z, kChunkExtentMm)};
    const auto p = st.ensure_plan(c.x, c.y, c.z);
    std::cout << "[OCTREE] at " << g.x - c.x * kChunkExtentMm << " " << g.y - c.y * kChunkExtentMm << " " << g.z - c.z * kChunkExtentMm << " archetype " << static_cast<int>(p->archetype) << " floor " << p->floor_ly << " hub " << p->hub_lx << " " << p->hub_lz << " pieces " << p->place_pieces
              << " all " << st.eval_collision_sdf_mm(g) << " rock " << st.eval_world_sdf_global_mm(g) * 1000.0f << " without stones " << st.eval_world_sdf_global_mm(g, nullptr, false) * 1000.0f;
    const Vec3Mm rel{g.x - c.x * kChunkExtentMm, g.y - c.y * kChunkExtentMm, g.z - c.z * kChunkExtentMm};
    double least = 1e9;
    for (const auto& b : p->prop_colliders) least = std::min(least, runtime::detail::eval_collider_mm_d(b, rel));
    std::cout << " bodies " << least;
    for (const std::int64_t n : {0LL, 1LL, 2LL, 3LL}) {
        const std::int64_t e = 512LL << n;
        const Vec3Mm m{floor_div(g.x, e) * e + e / 2, floor_div(g.y, e) * e + e / 2, floor_div(g.z, e) * e + e / 2};
        std::cout << " | block " << e << ": " << st.eval_collision_sdf_mm(m) << " rock " << st.eval_world_sdf_global_mm(m) * 1000.0f << " without " << st.eval_world_sdf_global_mm(m, nullptr, false) * 1000.0f;
    }
    std::cout << std::endl;
}
} // namespace islwe::tests
