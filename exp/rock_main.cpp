// How far the rock goes from one point to the next, in the worlds of each set of generators, and what a world is made of
#include "infinite_world.hpp"
#include "infinite_world_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"

using namespace islwe;
using namespace islwe::runtime;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s\n", #x); std::abort(); } } while (0)

namespace {

// Whole numbers of a world, for one hash
struct Numbers {
    std::vector<std::uint8_t> bytes;

    void whole(std::int64_t v) {
        for (int i = 0; i < 8; ++i)
            bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(v) >> (8 * i)));
    }
    template <typename... T> void fine(T... v) { (whole(std::llround(static_cast<double>(v) * 1000.0)), ...); }
    void at(const Vec3Mm& p) {
        whole(p.x);
        whole(p.y);
        whole(p.z);
    }
    void box(const AabbMm& b) {
        at(b.min);
        at(b.max);
    }
    [[nodiscard]] std::string hash() const { return hex_encode(blake3_hash(bytes)); }
};

// The places and openings that the plan of a room has
void add_plan(Numbers& n, const runtime::ChunkPlan& p) {
    n.whole(static_cast<std::int64_t>(p.archetype));
    for (const bool open : {p.portal_w, p.portal_e, p.portal_down, p.portal_up, p.portal_n, p.portal_s})
        n.whole(open);
    n.fine(p.portal_w_u, p.portal_w_v, p.portal_w_r, p.portal_e_u, p.portal_e_v, p.portal_e_r);
    n.fine(p.portal_n_u, p.portal_n_v, p.portal_n_r, p.portal_s_u, p.portal_s_v, p.portal_s_r);
    n.fine(p.down_shaft_lx, p.down_shaft_lz, p.down_shaft_r, p.up_shaft_lx, p.up_shaft_lz, p.up_shaft_r);
    n.fine(p.hub_lx, p.hub_ly, p.hub_lz, p.hub_rx, p.hub_ry, p.hub_rz, p.floor_ly, p.water_ly);
    for (const bool has : {p.has_water, p.gas_hazard, p.has_portcullis_gate, p.has_secret_vault, p.has_settlement,
                           p.has_dungeon_plan, p.has_mine_plan, p.has_grammar_expansion, p.has_cave_skeleton,
                           p.has_boundary_contract, p.in_mega_cavern, p.is_quiet_transit})
        n.whole(has);
    n.fine(p.secret_vault_lx, p.secret_vault_ly, p.secret_vault_lz, p.secret_vault_r);
    n.whole(p.primary_mat_id);
    for (const Vec3Mm& lever : p.gate_levers_mm)
        n.at(lever);
    for (const Vec3Mm& thing : p.lock_things_mm)
        n.at(thing);
    for (const Vec3Mm& trap : p.room_traps_mm)
        n.at(trap);
    n.at(p.sluice_wheel_mm);
    n.box(p.csg_bounds_mm);
    for (const auto& lobe : p.secondary_lobes)
        n.fine(lobe.cx, lobe.cy, lobe.cz, lobe.rx, lobe.ry, lobe.rz);
    for (const auto* capsules : {&p.horiz_capsules, &p.spiral_ramps, &p.vertical_shafts, &p.solid_speleothems})
        for (const auto& c : *capsules)
            n.fine(c.ax, c.ay, c.az, c.bx, c.by, c.bz, c.ra, c.rb, c.floor_a, c.floor_b);
    for (const auto& s : p.speleothems) {
        n.at(s.anchor_mm);
        n.at(s.tip_mm);
        n.whole(s.base_radius_mm);
    }
    for (const auto& c : p.prop_colliders) {
        n.whole(static_cast<std::int64_t>(c.shape));
        n.at(c.local_mm);
        n.at(c.half_extents_mm);
    }
    for (const auto& l : p.lights)
        n.fine(l.lx, l.ly, l.lz, l.radius, l.r, l.g, l.b, l.intensity);
}

// What one sees of a world around a room, without digging: 200 rooms with their places and openings, and 27 points of
// the rock in each
std::string rock_around(InfiniteWorldStreamer& st, ChunkCoord3D home) {
    Numbers n;
    std::size_t rooms = 0;
    for (std::int64_t z = home.z - 2; z <= home.z + 2; ++z)
        for (std::int64_t y = home.y - 2; y <= home.y + 2; ++y)
            for (std::int64_t x = home.x - 4; x <= home.x + 3; ++x) {
                const auto plan = st.ensure_plan(x, y, z);
                CHECK(plan != nullptr);
                if (!plan) return {};
                add_plan(n, *plan);
                ++rooms;
                for (std::int64_t i = 0; i < 27; ++i) {
                    std::uint16_t stone = 0u;
                    const Vec3Mm p{x * kChunkExtentMm + 5'461 + i % 3 * 10'923,
                                   y * kChunkExtentMm + 5'461 + i / 3 % 3 * 10'923,
                                   z * kChunkExtentMm + 5'461 + i / 9 * 10'923};
                    n.fine(st.eval_world_sdf_global_mm(p, &stone));
                    n.whole(stone);
                }
            }
    CHECK(rooms == 200u);
    return n.hash();
}


struct Spot {
    std::uint64_t high, seed;
    ChunkCoord3D home;
};

// Steps of 10 mm in each of the three directions, from points within 0.7 m of the face of the rock
void steps(std::string& out, InfiniteWorldStreamer& st, ChunkCoord3D home, std::int64_t reach, int points) {
    char line[400];
    std::uint64_t s = 0x9E3779B97F4A7C15ull;
    const auto next = [&s](std::int64_t n) {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::int64_t>((s >> 33) % static_cast<std::uint64_t>(n));
    };
    std::size_t near = 0, over30 = 0, over50 = 0, over100 = 0, over300 = 0, mats = 0, unlike = 0, compared = 0;
    struct Worst {
        double by;
        Vec3Mm p;
        int axis;
        double a, b;
        std::uint16_t ma, mb;
    };
    std::vector<Worst> worst;
    for (std::int64_t z = home.z - reach; z <= home.z + reach; ++z)
        for (std::int64_t y = home.y - reach; y <= home.y + reach; ++y)
            for (std::int64_t x = home.x - reach; x <= home.x + reach; ++x) {
                std::array<std::shared_ptr<const ChunkPlan>, 27> nb{};
                for (std::int64_t i = 0; i < 27; ++i)
                    nb[i] = st.ensure_plan(x + i % 3 - 1, y + i / 3 % 3 - 1, z + i / 9 - 1);
                const Vec3Mm lo{x * kChunkExtentMm, y * kChunkExtentMm, z * kChunkExtentMm};
                runtime::detail::ChunkEvalAccelerator prepared;
                prepared.build(st.world_key(), st.macro_shift(), nb,
                               AabbMm{Vec3Mm{lo.x - 256, lo.y - 256, lo.z - 256},
                                      Vec3Mm{lo.x + kChunkExtentMm + 256, lo.y + kChunkExtentMm + 256,
                                             lo.z + kChunkExtentMm + 256}});
                for (int k = 0; k < points; ++k) {
                    const Vec3Mm p{lo.x + next(kChunkExtentMm), lo.y + next(kChunkExtentMm), lo.z + next(kChunkExtentMm)};
                    std::uint16_t m0 = 0;
                    const double d0 = st.eval_world_sdf_mm_exact(p, nb, &m0);
                    std::uint16_t mp = 0;
                    const double dp = prepared.eval_mm_d(p, &mp);
                    if (prepared.same_as_plans) {
                        ++compared;
                        unlike += std::bit_cast<std::uint64_t>(d0) != std::bit_cast<std::uint64_t>(dp) || m0 != mp;
                    }
                    if (std::fabs(d0) > 700.0) continue;
                    ++near;
                    for (int axis = 0; axis < 3; ++axis) {
                        // A line of 400 mm, so that a step is met often enough
                        double last = d0;
                        std::uint16_t lm = m0;
                        for (int i = 1; i <= 40; ++i) {
                            const Vec3Mm q{p.x + (axis == 0) * 10 * i, p.y + (axis == 1) * 10 * i, p.z + (axis == 2) * 10 * i};
                            std::uint16_t m1 = 0;
                            const double d1 = st.eval_world_sdf_mm_exact(q, nb, &m1);
                            const double by = std::fabs(d1 - last);
                            over30 += by > 30.0;
                            over50 += by > 50.0;
                            over100 += by > 100.0;
                            over300 += by > 300.0;
                            mats += m1 != lm;
                            if (by > 30.0) worst.push_back({by, q, axis, last, d1, lm, m1});
                            last = d1;
                            lm = m1;
                        }
                    }
                }
            }
    std::snprintf(line, sizeof line,
                  "  %zu points near the rock, %zu steps of 10 mm; farther than 30 mm: %zu, 50: %zu, 100: %zu, 300: %zu; "
                  "other material: %zu; the prepared one differs at %zu of %zu\n",
                  near, near * 120, over30, over50, over100, over300, mats, unlike, compared);
    out += line;
    std::sort(worst.begin(), worst.end(), [](const Worst& a, const Worst& b) { return a.by > b.by; });
    for (std::size_t i = 0; i < worst.size() && i < 12; ++i) {
        const auto& w = worst[i];
        std::snprintf(line, sizeof line, "    %.0f mm at (%lld, %lld, %lld) axis %d: %.0f %u to %.0f %u\n", w.by,
                      (long long)w.p.x, (long long)w.p.y, (long long)w.p.z, w.axis, w.a, (unsigned)w.ma, w.b,
                      (unsigned)w.mb);
        out += line;
    }
}

} // namespace

int main() {
    constexpr std::uint64_t kHigh = 0x1517E2026ull; // What the game puts before a seed of 64 bits
    const std::vector<Spot> spots = {{0, 42, {0, 0, 0}}, {0, 777, {0, 0, 0}}, {0, 2026, {0, 0, 0}},
                                     {kHigh, 42, {0, 0, 0}}, {kHigh, 777, {3, -1, -6}}, {kHigh, 777, {-21, 4, 16}},
                                     {kHigh, 42, {-16, 3, -2}}, {kHigh, 2026, {3, 0, 0}}, {kHigh, 134, {0, 0, 0}}};
    std::vector<config::WorldGenerator> all{config::WorldGenerator::V300, config::WorldGenerator::V370};
    if (config::kNewestGenerator != config::WorldGenerator::V370) all.push_back(config::kNewestGenerator);
    std::vector<std::string> said(spots.size() * all.size());
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < 4; ++t)
        threads.emplace_back([&, t] {
            ScopedDeterministicFp fp;
            for (std::size_t i = t; i < said.size(); i += 4) {
                const Spot& sp = spots[i / all.size()];
                const auto g = all[i % all.size()];
                WorldSource source(seed128_from_u64(sp.high, sp.seed));
                source.generator = g;
                InfiniteWorldStreamer st(source, 0u, 0u, 1'024u);
                said[i] = "== seed " + std::string(sp.high ? "of the game " : "") + std::to_string(sp.seed) + " around (" + std::to_string(sp.home.x) + ", " +
                          std::to_string(sp.home.y) + ", " + std::to_string(sp.home.z) + "), generator " +
                          std::to_string(static_cast<unsigned>(g)) + ": rock " + rock_around(st, sp.home) + "\n";
                steps(said[i], st, sp.home, 1, 600);
            }
        });
    for (auto& t : threads) t.join();
    for (const auto& s : said) std::fputs(s.c_str(), stdout);
    return 0;
}
