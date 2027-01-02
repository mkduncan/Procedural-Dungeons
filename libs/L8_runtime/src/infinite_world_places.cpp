#include "infinite_world_places.hpp"

#include "infinite_world_internal.hpp"

#include <cmath>
#include <cstdlib>
#include <limits>
#include <span>
#include <vector>

namespace islwe::runtime::detail {

namespace {

constexpr float kPlazaHalfM = 12.0f; // The plaza of a settlement is 12.4 m in the rock to each side.
constexpr float kCanalHalfM = 2.35f;
constexpr float kStepM = 0.45f;  // What a foot passes over (§12.1)
constexpr float kAlleyM = 1.00f; // Between buildings: a body is 0.68 m wide.

// Gives each part that is drawn a body of the same extent. What leans becomes a stair of parts that stand straight.
struct SolidParts {
    std::vector<SolidColliderMm>& bodies;

    void add(ColliderShape shape, float cx, float cy, float cz, float hx, float hy, float hz, std::uint16_t mat_id) {
        bodies.push_back(SolidColliderMm::from_local_meters(
            shape, static_cast<double>(cx), static_cast<double>(cy), static_cast<double>(cz), static_cast<double>(hx),
            static_cast<double>(hy), static_cast<double>(hz), (mat_id == 2u || mat_id == 3u) ? mat_id : 1u));
    }
    void box(float cx, float cy, float cz, float hx, float hy, float hz, std::uint16_t mat_id, float, float, float,
             float, std::uint8_t = 0u) {
        add(ColliderShape::Box, cx, cy, cz, hx, hy, hz, mat_id);
    }
    // One of the axes u and w is level and lies along x or z; the other may rise.
    void oriented_box(float cx, float cy, float cz, float ux, float uy, float uz, float, float vy, float, float wx,
                      float wy, float wz, float hu, float hv, float hw, std::uint16_t mat_id, float, float, float,
                      float, std::uint8_t = 0u) {
        const bool u_rises = std::fabs(uy) > std::fabs(wy);
        const float ax = u_rises ? ux : wx, ay = u_rises ? uy : wy, az = u_rises ? uz : wz;
        const float bx = u_rises ? wx : ux, bz = u_rises ? wz : uz;
        const float ha = u_rises ? hu : hw, hb = u_rises ? hw : hu;
        const int slices = std::max(1, static_cast<int>(std::ceil(2.0f * ha * std::fabs(ay) / 0.2f)));
        const float half = ha / static_cast<float>(slices);
        for (int i = 0; i < slices; ++i) {
            const float along = -ha + half * static_cast<float>(2 * i + 1);
            add(ColliderShape::Box, cx + ax * along, cy + ay * along, cz + az * along,
                std::fabs(ax) * half + std::fabs(bx) * hb, hv / std::max(vy, 0.5f),
                std::fabs(az) * half + std::fabs(bz) * hb, mat_id);
        }
    }
    void underfoot(float, float, float, float, float, float, std::uint16_t, float, float, float, float,
                   std::uint8_t = 0u) {}
    void mushrooms(float, float, float) {}
    void brazier(float x, float floor_y, float z) {
        add(ColliderShape::CylinderY, x, floor_y + 0.18f, z, 0.40f, 0.18f, 0.40f, 3u);
        add(ColliderShape::CylinderY, x, floor_y + 0.64f, z, 0.17f, 0.30f, 0.17f, 3u);
        // The bowl begins at 0.92 m, where a body is asked at its middle whether it stands free.
        add(ColliderShape::CylinderY, x, floor_y + 1.17f, z, 0.50f, 0.25f, 0.50f, 3u);
    }
    // The disc that its rims and paddles pass through, its axle, and the shaft to the forge
    void wheel(float x, float axle_y, float z, float forge_z) {
        constexpr float kHalfWidth = 0.52f;
        constexpr std::array<std::array<float, 2>, 3> kInDisc = {
            {{1.776f, 0.646f}, {1.336f, 1.336f}, {0.646f, 1.776f}}};
        for (const auto& [hz, hy] : kInDisc)
            add(ColliderShape::Box, x, axle_y, z, kHalfWidth, hy, hz, 2u);
        add(ColliderShape::Box, x, axle_y, z, kHalfWidth + 0.38f, 0.11f, 0.11f, 3u);
        const float z0 = std::min(z - 0.4f, forge_z), z1 = std::max(z + 0.4f, forge_z);
        add(ColliderShape::Box, x + kHalfWidth + 0.24f, axle_y, 0.5f * (z0 + z1), 0.09f, 0.09f, 0.5f * (z1 - z0), 3u);
    }
    // The whole way of its beam and of its head
    void trip_hammer(float x, float floor_y, float z) {
        add(ColliderShape::Box, x, floor_y + 1.27f, z - 0.23f, 0.09f, 0.22f, 0.68f, 2u);
        add(ColliderShape::Box, x, floor_y + 1.11f, z + 0.33f, 0.16f, 0.40f, 0.20f, 3u);
    }
};

// A piece of floor, in metres in the chunk
struct Ground {
    float x0{1e9f}, z0{1e9f}, x1{-1e9f}, z1{-1e9f};
};

struct Round {
    float x{}, z{}, r{};
};

float gap_m(const Ground& a, const Ground& b) noexcept {
    return std::max(std::max(a.x0 - b.x1, b.x0 - a.x1), std::max(a.z0 - b.z1, b.z0 - a.z1));
}

float gap_m(const Ground& a, const Round& b) noexcept {
    const float dx = std::max({a.x0 - b.x, b.x - a.x1, 0.0f}), dz = std::max({a.z0 - b.z, b.z - a.z1, 0.0f});
    return det_hypot_f(dx, dz) - b.r;
}

Ground around(float x, float z, float hx, float hz) noexcept {
    return {x - hx, z - hz, x + hx, z + hz};
}

// What has to stay free: the shafts and a way around each, the stairs and their feet, and the mouths of the passages
struct Ways {
    std::vector<Round> shafts;
    std::vector<Round> stairs;
    std::vector<Ground> mouths;
};

Ways ways_of(const ChunkPlan& p) {
    Ways w;
    const auto add_connection = [&](float sx, float sz, float r) {
        w.shafts.push_back({sx, sz, r + 1.1f});
        // As the stairs are cut in build_plan_core(): in the corner opposite of the shaft
        const float to_x = (sx >= 16.384f) ? -1.0f : 1.0f, to_z = (sz >= 16.384f) ? -1.0f : 1.0f;
        w.stairs.push_back({16.384f + to_x * 9.8f, 16.384f + to_z * 9.8f, 5.15f});
        w.stairs.push_back({16.384f + to_x * 5.6f, 16.384f + to_z * 5.6f, 1.6f});
    };
    if (p.portal_down) add_connection(p.down_shaft_lx, p.down_shaft_lz, p.down_shaft_r);
    if (p.portal_up) add_connection(p.up_shaft_lx, p.up_shaft_lz, p.up_shaft_r);
    if (p.archetype != ChunkArchetype::SubterraneanSettlement) return w;
    // Where the straight passages from the middle leave the plaza, which ends 12.4 m from it; they go 19.584 m
    const auto at_wall = [](float hub, float port) { return hub + (port - hub) * (12.4f / 19.584f); };
    const auto add_mouth = [&](float x, float z) { w.mouths.push_back(around(x, z, 1.6f, 1.6f)); };
    if (p.portal_w) add_mouth(p.hub_lx - 11.4f, at_wall(p.hub_lz, p.portal_w_u));
    if (p.portal_e) add_mouth(p.hub_lx + 11.4f, at_wall(p.hub_lz, p.portal_e_u));
    if (p.portal_n) add_mouth(at_wall(p.hub_lx, p.portal_n_u), p.hub_lz - 11.4f);
    if (p.portal_s) add_mouth(at_wall(p.hub_lx, p.portal_s_u), p.hub_lz + 11.4f);
    return w;
}

bool on_a_way(const Ways& w, const Ground& g) {
    const auto touches = [&](const auto& way) { return gap_m(g, way) < 0.0f; };
    return std::ranges::any_of(w.shafts, touches) || std::ranges::any_of(w.stairs, touches) ||
           std::ranges::any_of(w.mouths, touches);
}

// The floor under a piece, from its bodies
Ground ground_of(const std::vector<SolidColliderMm>& bodies) {
    Ground g;
    for (const auto& b : bodies) {
        const auto m = [](std::int64_t mm) { return static_cast<float>(mm) * 0.001f; };
        const float hz = m((b.shape == ColliderShape::CylinderY) ? b.half_extents_mm.x : b.half_extents_mm.z);
        g.x0 = std::min(g.x0, m(b.local_mm.x - b.half_extents_mm.x));
        g.x1 = std::max(g.x1, m(b.local_mm.x + b.half_extents_mm.x));
        g.z0 = std::min(g.z0, m(b.local_mm.z) - hz);
        g.z1 = std::max(g.z1, m(b.local_mm.z) + hz);
    }
    return g;
}

std::vector<SolidColliderMm> bodies_of(const ChunkPlan& p, int piece) {
    std::vector<SolidColliderMm> bodies;
    SolidParts parts{bodies};
    build_place_piece(parts, p, piece, 0u);
    return bodies;
}

// The nearest place on the plaza for a building of this size, an alley away from everything that stands
std::optional<std::array<float, 2>> find_plot(const ChunkPlan& p, const Ways& ways, const std::vector<Ground>& taken,
                                              float x, float z, float hx, float hz) {
    const auto fits = [&](float at_x, float at_z) {
        const Ground g = around(at_x, at_z, hx, hz);
        if (g.x0 < p.hub_lx - kPlazaHalfM || g.x1 > p.hub_lx + kPlazaHalfM || g.z0 < p.hub_lz - kPlazaHalfM ||
            g.z1 > p.hub_lz + kPlazaHalfM)
            return false;
        if (p.has_water && g.z0 < p.hub_lz + kCanalHalfM + kAlleyM && g.z1 > p.hub_lz - kCanalHalfM - kAlleyM)
            return false;
        // Whoever comes to the middle has room there, under the lantern that hangs beside it.
        return gap_m(g, Round{p.hub_lx, p.hub_lz, 2.6f}) >= 0.0f && !on_a_way(ways, g) &&
               std::ranges::all_of(taken, [&](const Ground& t) { return gap_m(g, t) >= kAlleyM; });
    };
    if (fits(x, z)) return std::array{x, z};
    std::optional<std::array<float, 2>> best;
    float best_d2 = std::numeric_limits<float>::max();
    for (int iz = -20; iz <= 20; ++iz) {
        for (int ix = -20; ix <= 20; ++ix) {
            const float at_x = p.hub_lx + 0.6f * static_cast<float>(ix);
            const float at_z = p.hub_lz + 0.6f * static_cast<float>(iz);
            const float d2 = (at_x - x) * (at_x - x) + (at_z - z) * (at_z - z);
            if (d2 < best_d2 && fits(at_x, at_z)) {
                best_d2 = d2;
                best = {at_x, at_z};
            }
        }
    }
    return best;
}

void set_stands(ChunkPlan& p, int piece) noexcept {
    p.place_pieces = static_cast<std::uint16_t>(p.place_pieces | (1u << piece));
}

// A fixed piece stands where no way is. Returns the floor that it takes.
std::optional<Ground> put(ChunkPlan& p, const Ways& ways, int piece) {
    const Ground g = ground_of(bodies_of(p, piece));
    if (on_a_way(ways, g)) return std::nullopt;
    set_stands(p, piece);
    return g;
}

// The bridge crosses the canal in the middle of the plaza, or at the next place along it that no shaft, no stair and
// nothing in `taken` has. Returns its ground with the feet of both its ends.
std::optional<Ground> put_bridge(ChunkPlan& p, const Ways& ways, int piece, const std::vector<Ground>& taken,
                                 const RockMm& rock_mm) {
    auto& shift = p.hold_shift_m[kHoldBridge][0];
    const Ground middle = ground_of(bodies_of(p, piece));
    const auto ends_on_the_floor = [&](const Ground& g) {
        for (const float z : {g.z0 - 0.8f, g.z0 - 0.4f, g.z1 + 0.4f, g.z1 + 0.8f})
            for (const float side : {-0.5f, 0.5f}) {
                const auto floor = rock_from(rock_mm, 0.5f * (g.x0 + g.x1) + side, p.floor_ly + 1.5f, z, -1.0, 3.0);
                if (!floor || std::fabs(*floor - p.floor_ly) > 0.3f) return false;
            }
        return true;
    };
    constexpr int kPlaces = 41;
    for (int k = 0; k < 2 * kPlaces; ++k) {
        // At first where both its feet stand on the level floor, beside a stair too, then where no stair is near
        const bool on_the_floor = k < kPlaces;
        const int i = k % kPlaces, out = (i + 1) / 2;
        const float dx = ((i % 2 == 0) ? 0.4f : -0.4f) * static_cast<float>(out);
        const Ground g{middle.x0 + dx, middle.z0, middle.x1 + dx, middle.z1};
        const Ground with_feet{g.x0, g.z0 - 0.8f, g.x1, g.z1 + 0.8f};
        const auto in_reach = [&](const auto& other) { return gap_m(with_feet, other) < 0.0f; };
        if (on_a_way(ways, g) || std::ranges::any_of(ways.shafts, in_reach) || std::ranges::any_of(taken, in_reach) ||
            (on_the_floor ? !ends_on_the_floor(g) : std::ranges::any_of(ways.stairs, in_reach)))
            continue;
        shift = dx;
        set_stands(p, piece);
        return with_feet;
    }
    return std::nullopt;
}

// What a foot passes over may lie on a way, but not over a shaft.
void put_low(ChunkPlan& p, const Ways& ways, int piece, std::initializer_list<Ground> grounds) {
    for (const Ground& g : grounds)
        if (std::ranges::any_of(ways.shafts, [&](const Round& r) { return gap_m(g, r) < -0.8f; })) return;
    set_stands(p, piece);
}

void put_hold(ChunkPlan& p, const Ways& ways, const RockMm& rock_mm) {
    std::vector<Ground> taken;
    const bool wheel = p.city_plan_v3.hydraulics.has_undershot_waterwheel;
    std::optional<Ground> bridge;
    if (p.city_plan_v3.hydraulics.has_arched_bridge)
        bridge =
            put_bridge(p, ways, kHoldBridge, wheel ? std::vector{ground_of(bodies_of(p, kHoldWheel))} : taken, rock_mm);
    if (bridge) taken.push_back(*bridge);
    if (p.city_plan_v3.hydraulics.has_inverted_u_siphon) set_stands(p, kHoldSiphon);
    std::vector<int> crowded;
    for (const int piece : {kHoldForge, kHoldHall, kHoldCistern, kHoldTerrace, kHoldBastion}) {
        const Ground g = ground_of(bodies_of(p, piece));
        if (on_a_way(ways, g) || (bridge && gap_m(g, *bridge) < 0.0f)) {
            crowded.push_back(piece);
        } else {
            set_stands(p, piece);
            taken.push_back(g);
        }
    }
    if (wheel) {
        if (const auto g = put(p, ways, kHoldWheel)) taken.push_back(*g);
    }
    if (!stands(p, kHoldCistern)) p.place_pieces = static_cast<std::uint16_t>(p.place_pieces & ~(1u << kHoldSiphon));
    for (const int piece : crowded) {
        const Ground g = ground_of(bodies_of(p, piece));
        const float x = 0.5f * (g.x0 + g.x1), z = 0.5f * (g.z0 + g.z1);
        const float hx = 0.5f * (g.x1 - g.x0), hz = 0.5f * (g.z1 - g.z0);
        const auto at = find_plot(p, ways, taken, x, z, hx, hz);
        if (!at) continue;
        p.hold_shift_m[static_cast<std::size_t>(piece)] = {(*at)[0] - x, (*at)[1] - z};
        set_stands(p, piece);
        taken.push_back(around((*at)[0], (*at)[1], hx, hz));
    }
}

void put_market(ChunkPlan& p, const Ways& ways, const RockMm& rock_mm) {
    const bool planned = p.city_plan_v3.hydraulics.has_arched_bridge;
    const auto bridge = planned ? put_bridge(p, ways, kMarketBridge, {}, rock_mm) : std::nullopt;
    const bool in_the_middle = p.hold_shift_m[kHoldBridge][0] == 0.0f;
    put_low(p, ways, kMarketPaving,
            {around(p.hub_lx, p.hub_lz - 3.6f, 6.2f, 1.6f), around(p.hub_lx, p.hub_lz + 3.6f, 6.2f, 1.6f)});
    for (int piece = kMarketPillar; piece < kMarketBridge; ++piece) {
        // In the middle the bridge ends between two stalls, where a pillar would be at its foot.
        if (planned && in_the_middle && piece == kMarketPillar + 2) continue;
        if (bridge && !in_the_middle && gap_m(ground_of(bodies_of(p, piece)), *bridge) < 0.0f) continue;
        (void)put(p, ways, piece);
    }
}

// A town on its own grew before its rooms, stairs and canal were cut. A plot that is in the way goes to the next free
// place, a little smaller where it is narrow, and is given up when there is none.
void put_town(ChunkPlan& p, const Ways& ways, const RockMm& rock_mm) {
    std::vector<Ground> taken;
    const auto& works = p.city_plan_v3.hydraulics;
    if (works.has_undershot_waterwheel) {
        if (const auto g = put(p, ways, kTownWheel)) taken.push_back(*g);
    }
    if (works.has_sluice_gate) {
        if (const auto g = put(p, ways, kTownSluice)) taken.push_back(*g);
    }
    if (works.has_arched_bridge) {
        if (const auto g = put_bridge(p, ways, kTownBridge, taken, rock_mm)) taken.push_back(*g);
    }
    auto& plots = p.city_plan_v3.districts;
    const Vec3Mm origin{
        (p.coord.x + p.macro_shift.x * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm, 0LL,
        (p.coord.z + p.macro_shift.z * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm};
    std::vector<bool> placed(plots.size(), false);
    for (const float scale : {1.0f, 0.8f, 0.65f}) {
        for (std::size_t i = 0; i < plots.size(); ++i) {
            if (placed[i]) continue;
            const PlotGround g = plot_ground(p, plots[i]);
            const float hx = 1.14f * std::clamp(g.hx * scale * 0.72f, 1.1f, 2.4f);
            const float hz = 1.14f * std::clamp(g.hz * scale * 0.72f, 1.1f, 2.4f);
            const auto at = find_plot(p, ways, taken, g.x, g.z, hx, hz);
            if (!at) continue;
            placed[i] = true;
            taken.push_back(around((*at)[0], (*at)[1], hx, hz));
            const auto mm = [](float m) { return std::llround(static_cast<double>(m) * 1000.0); };
            auto& b = plots[i].bounds;
            const std::int64_t half_x = mm(g.hx * scale), half_z = mm(g.hz * scale);
            b.min.x = origin.x + mm((*at)[0]) - half_x;
            b.max.x = b.min.x + 2 * half_x;
            b.min.z = origin.z + mm((*at)[1]) - half_z;
            b.max.z = b.min.z + 2 * half_z;
            plots[i].motif.origin_mm = b.min;
            plots[i].motif.world_bounds = b;
        }
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < plots.size(); ++i) {
        if (!placed[i]) continue;
        if (kept != i) plots[kept] = std::move(plots[i]);
        ++kept;
    }
    plots.resize(kept);
    for (std::size_t i = 0; i < plots.size() && kTownPlot + static_cast<int>(i) < kPlacePieces; ++i)
        set_stands(p, kTownPlot + static_cast<int>(i));
}

void put_dungeon(ChunkPlan& p, const Ways& ways, const RockMm& rock_mm) {
    for (int piece = kDungeonBrazier; piece < kDungeonBrazier + 2; ++piece) {
        const auto i = static_cast<std::size_t>(piece);
        const auto [x, z] = dungeon_brazier_at(p, piece);
        const Ground stand = around(x, z, 0.0f, 0.0f);
        if (std::ranges::any_of(ways.shafts, [&](const Round& r) { return gap_m(stand, r) < 0.1f; })) continue;
        const auto floor = rock_from(rock_mm, x, p.floor_ly + 2.5f, z, -1.0, 4.0);
        if (!floor) continue;
        p.brazier_ly[i] = *floor;
        set_stands(p, piece);
    }
}

void put_mine(ChunkPlan& p, const Ways& ways, const RockMm& rock_mm) {
    const auto& mine = p.mine_plan_v3.base;
    const auto rock_at = [&](float x, float y, float z, double to, double reach) {
        return rock_from(rock_mm, x, y, z, to, reach);
    };
    // Something that stands on the floor at both ends and has its middle under the roof
    const auto stand = [&](int piece, std::size_t frame, Ground ends, float most_m) {
        const float from = p.floor_ly + 2.2f;
        float floor = 1e9f, roof = 1e9f;
        for (const float part : {0.0f, 0.5f, 1.0f}) {
            const float x = ends.x0 + (ends.x1 - ends.x0) * part, z = ends.z0 + (ends.z1 - ends.z0) * part;
            const auto under = rock_at(x, from, z, -1.0, 5.0), over = rock_at(x, from, z, 1.0, 8.0);
            if (!under || !over) return;
            if (part != 0.5f) floor = std::min(floor, *under);
            roof = std::min(roof, *over);
        }
        const float height = roof - floor - 0.15f;
        if (height < 2.4f) return;
        p.mine_frames[frame] = {floor, std::min(height, most_m)};
        (void)put(p, ways, piece);
    };
    for (int i = 0; i < 3 && (!p.has_mine_plan || mine.has_oak_shoring); ++i) {
        const float z = p.hub_lz + 4.6f * static_cast<float>(i - 1);
        stand(kMineFrame + i, static_cast<std::size_t>(i), {p.hub_lx - 3.5f, z, p.hub_lx + 3.5f, z}, 5.4f);
    }
    if (p.has_mine_plan && mine.has_ventilation_brattices)
        stand(kMineBrattice, 3u, {p.hub_lx + 2.65f, p.hub_lz - 2.55f, p.hub_lx + 2.65f, p.hub_lz + 0.15f}, 2.5f);
    // The longest stretch of floor along z where something lies level, at least 4 m. Over a lake, and where no stretch
    // is level, rails lie on a bank that fills the hollows.
    const auto lie = [&](int piece, std::size_t lane, float x, float half_width, bool on_a_bank) {
        constexpr int kHalf = 6;
        using Sides = std::array<float, 2>; // The lower and the higher one
        std::array<std::optional<Sides>, 2u * kHalf + 1u> floors{};
        std::vector<float> known;
        for (std::size_t n = 0; n < floors.size(); ++n) {
            const float z = p.hub_lz + static_cast<float>(static_cast<int>(n) - kHalf);
            const auto left = rock_at(x - half_width, p.floor_ly + 1.5f, z, -1.0, 3.0);
            const auto right = rock_at(x + half_width, p.floor_ly + 1.5f, z, -1.0, 3.0);
            if (!left || !right) continue;
            known.push_back(0.5f * (*left + *right));
            floors[n] = Sides{std::min(*left, *right), std::max(*left, *right)};
        }
        if (known.empty()) return;
        std::ranges::sort(known);
        int from = 0, longest = 0;
        const auto look = [&](const auto& fits) {
            for (int k = 0, start = 0; k <= 2 * kHalf + 1; ++k) {
                const auto sides = (k <= 2 * kHalf) ? floors[static_cast<std::size_t>(k)] : std::nullopt;
                if (sides && fits(*sides)) continue;
                if (k - start > longest) {
                    longest = k - start;
                    from = start;
                }
                start = k + 1;
            }
        };
        float level = known[known.size() / 2u], bank = 0.0f;
        if (!on_a_bank || !p.has_water)
            look([&](const Sides& f) {
                return f[1] - f[0] <= 0.2f && std::fabs(0.5f * (f[0] + f[1]) - level) <= 0.15f;
            });
        if (longest < 4 && on_a_bank) {
            level = p.has_water ? p.floor_ly : known[known.size() * 3u / 4u];
            longest = 0;
            look([&](const Sides& f) { return f[1] <= level + 0.15f && f[0] >= level - 1.5f; });
            for (int k = from; k < from + longest; ++k)
                bank = std::max(bank, level - (*floors[static_cast<std::size_t>(k)])[0] + 0.2f);
        }
        if (longest < 4) return;
        const float z0 = p.hub_lz + static_cast<float>(from - kHalf) - 0.3f;
        p.mine_lanes[lane] = {level, z0, z0 + static_cast<float>(longest - 1) + 0.6f, bank};
        put_low(p, ways, piece, {{x - half_width, z0, x + half_width, p.mine_lanes[lane].z1}});
    };
    if (!p.has_mine_plan || mine.has_minecart_rails) lie(kMineRails, 0u, mine_rail_x(p), 0.56f, true);
    if (p.has_mine_plan && mine.has_gravity_sough) lie(kMineGutter, 1u, p.hub_lx - 1.45f, 0.18f, false);
}

// Finds what burns or glows among the parts of a place, and puts a light there, free of the parts themselves.
struct LitParts {
    std::vector<WorldLightPoint>& lights;

    void box(float cx, float cy, float cz, float hx, float, float, std::uint16_t mat_id, float r, float g, float b,
             float, std::uint8_t = 0u) {
        if (std::max({r, g, b}) <= 1.05f) return;
        if (mat_id == 6u)
            lights.push_back({cx - 0.65f, cy + 0.25f, cz + 0.35f, PlaceLight::Forge}); // Before the mouth of its hood
        else
            lights.push_back({cx - hx - 0.25f, cy, cz, PlaceLight::Window});
    }
    void oriented_box(float, float, float, float, float, float, float, float, float, float, float, float, float, float,
                      float, std::uint16_t, float, float, float, float, std::uint8_t = 0u) {}
    void underfoot(float, float, float, float, float, float, std::uint16_t, float, float, float, float,
                   std::uint8_t = 0u) {}
    void mushrooms(float x, float floor_y, float z) { lights.push_back({x, floor_y + 0.9f, z, PlaceLight::Mushrooms}); }
    void brazier(float x, float floor_y, float z) { lights.push_back({x, floor_y + 1.9f, z, PlaceLight::Fire}); }
    void wheel(float, float, float, float) {}
    void trip_hammer(float, float, float) {}
};

// The fires of worlds before 3.7.0, which stand where the mesh of their chunk has them
void light_older_place(ChunkPlan& p, const RockMm& rock_mm) {
    const Ways ways = ways_of(p);
    const auto in_a_shaft = [&](float x, float z, float margin) {
        const Ground stand = around(x, z, 0.0f, 0.0f);
        return std::ranges::any_of(ways.shafts, [&](const Round& r) { return gap_m(stand, r) < margin; });
    };
    LitParts lit{p.lights};
    if (p.archetype == ChunkArchetype::AncientDungeon) {
        for (int piece = kDungeonBrazier; piece < kDungeonBrazier + 2; ++piece) {
            const auto [x, z] = dungeon_brazier_at(p, piece);
            const auto floor = rock_from(rock_mm, x, p.floor_ly + 2.5f, z, -1.0, 4.0);
            if (floor && !in_a_shaft(x, z, 1.2f)) lit.brazier(x, *floor, z);
        }
    } else if (p.archetype != ChunkArchetype::SubterraneanSettlement) {
        return;
    } else if (p.settlement_district_role == 0u) {
        build_settlement_districts(lit, p.hub_lx, p.floor_ly, p.hub_lz, 0u, false, false);
    } else if (p.settlement_district_role == 2u && !p.city_plan_v3.districts.empty()) {
        for (const auto& d : p.city_plan_v3.districts) {
            const PlotGround g = plot_ground(p, d);
            const float x = std::clamp(g.x, 4.5f, 28.2f), z = std::clamp(g.z, 4.5f, 28.2f);
            if (!in_a_shaft(x, z, 1.8f))
                build_city_district_structure(lit, d.kind, x, g.y, p.floor_ly, z, g.hx, g.hz, false, 0u);
        }
    } else {
        for (const float side : {-1.0f, 1.0f})
            lit.brazier(p.hub_lx + side * 3.6f, p.floor_ly, p.hub_lz + side * 2.4f);
    }
}

} // namespace

std::optional<float> rock_from(const RockMm& rock_mm, float x, float y, float z, double to, double reach) {
    for (double way = 0.0; way < reach;) {
        const double free_m =
            rock_mm(static_cast<double>(x), static_cast<double>(y) + to * way, static_cast<double>(z)) * 0.001;
        if (free_m <= 0.005) return (way > 0.0) ? std::optional{y + static_cast<float>(to * way)} : std::nullopt;
        way += std::clamp(free_m * 0.5, 0.01, 0.5);
    }
    return std::nullopt;
}

void build_places(ChunkPlan& plan, const RockMm& rock_mm) {
    const Ways ways = ways_of(plan);
    if (plan.archetype == ChunkArchetype::DelverMine) {
        put_mine(plan, ways, rock_mm);
    } else if (plan.archetype == ChunkArchetype::AncientDungeon) {
        put_dungeon(plan, ways, rock_mm);
    } else if (plan.settlement_district_role == 0u) {
        put_hold(plan, ways, rock_mm);
    } else if (plan.settlement_district_role == 1u) {
        put_market(plan, ways, rock_mm);
    } else {
        put_town(plan, ways, rock_mm);
    }
    std::vector<SolidColliderMm> bodies;
    SolidParts parts{bodies};
    build_place(parts, plan, 0u);
    // A part that is wholly inside another adds nothing.
    const auto inside = [](const SolidColliderMm& a, const SolidColliderMm& b) {
        const Vec3Mm &h = b.half_extents_mm, &i = a.half_extents_mm;
        const std::int64_t dx = std::abs(a.local_mm.x - b.local_mm.x), dy = std::abs(a.local_mm.y - b.local_mm.y),
                           dz = std::abs(a.local_mm.z - b.local_mm.z);
        return b.shape == ColliderShape::Box && dx + i.x <= h.x && dy + i.y <= h.y && dz + i.z <= h.z;
    };
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        bool hidden = false;
        for (std::size_t j = 0; j < bodies.size() && !hidden; ++j)
            hidden = j != i && inside(bodies[i], bodies[j]) && (j < i || !inside(bodies[j], bodies[i]));
        if (!hidden) plan.prop_colliders.push_back(bodies[i]);
    }
}

void light_places(ChunkPlan& plan, const RockMm& rock_mm, std::span<const std::array<float, 3>> stairs,
                  bool built_in_pieces) {
    if (built_in_pieces) {
        LitParts lit{plan.lights};
        build_place(lit, plan, 0u);
    } else {
        light_older_place(plan, rock_mm);
    }
    // Lanterns hang from the roof on a chain, over the heads of those who walk below.
    const auto hang = [&](float x, float floor_y, float z) {
        const auto floor = rock_from(rock_mm, x, floor_y + 2.0f, z, -1.0, 4.0);
        const auto roof = rock_from(rock_mm, x, floor_y + 2.0f, z, 1.0, 12.0);
        if (floor && roof && *roof - *floor >= 2.9f)
            plan.lights.push_back({x, std::min(*roof - 0.5f, *floor + 2.8f), z, PlaceLight::Lantern, *roof});
    };
    for (const auto& [x, y, z] : stairs)
        hang(x, y, z);
    if (plan.archetype == ChunkArchetype::DelverMine) {
        for (const float dz : {-3.0f, 3.0f})
            hang(plan.hub_lx, plan.floor_ly, plan.hub_lz + dz);
    } else if (plan.archetype == ChunkArchetype::SubterraneanSettlement) {
        hang(plan.hub_lx, plan.floor_ly, plan.hub_lz);
    }
}

std::optional<Vec3Mm> free_place_mm(const ChunkPlan& plan, Vec3Mm at, std::int64_t clear_mm) {
    const Ways ways = ways_of(plan);
    const auto floor_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(plan.floor_ly) * 1000.0));
    const auto step_mm = static_cast<std::int64_t>(std::llround(static_cast<double>(kStepM) * 1000.0));
    // Nobody and nothing stands in the way of who comes to the bridge.
    const int bridge_piece = (plan.settlement_district_role == 1u) ? kMarketBridge : kHoldBridge;
    Ground at_the_bridge;
    if (stands(plan, bridge_piece)) {
        at_the_bridge = ground_of(bodies_of(plan, bridge_piece));
        at_the_bridge.z0 -= 1.6f;
        at_the_bridge.z1 += 1.6f;
    }
    const auto place = [&](std::int64_t x_mm, std::int64_t z_mm) -> std::optional<Vec3Mm> {
        const float x = static_cast<float>(x_mm) * 0.001f, z = static_cast<float>(z_mm) * 0.001f;
        const Ground g = around(x, z, 0.0f, 0.0f);
        if (std::fabs(x - plan.hub_lx) > kPlazaHalfM - 0.4f || std::fabs(z - plan.hub_lz) > kPlazaHalfM - 0.4f ||
            (plan.has_water && std::fabs(z - plan.hub_lz) < kCanalHalfM + 0.2f) || on_a_way(ways, g) ||
            gap_m(g, at_the_bridge) < 0.0f)
            return std::nullopt;
        std::int64_t ground_mm = floor_mm;
        for (const auto& b : plan.prop_colliders) {
            const std::int64_t top = b.local_mm.y + b.half_extents_mm.y;
            if (b.shape == ColliderShape::Box && top > ground_mm && top <= floor_mm + step_mm &&
                std::abs(x_mm - b.local_mm.x) <= b.half_extents_mm.x &&
                std::abs(z_mm - b.local_mm.z) <= b.half_extents_mm.z)
                ground_mm = top;
        }
        for (const std::int64_t up : {150LL, 600LL, 1'100LL, 1'600LL}) {
            const Vec3Mm body{x_mm, ground_mm + up, z_mm};
            for (const auto& b : plan.prop_colliders) {
                if (b.local_mm.y + b.half_extents_mm.y <= ground_mm) continue;
                if (eval_collider_mm_d(b, body) < static_cast<double>(clear_mm)) return std::nullopt;
            }
        }
        return Vec3Mm{x_mm, ground_mm, z_mm};
    };
    if (const auto here = place(at.x, at.z)) return here;
    std::optional<Vec3Mm> best;
    std::int64_t best_d2 = 8'000LL * 8'000LL;
    for (std::int64_t dz = -8'000LL; dz <= 8'000LL; dz += 400LL) {
        for (std::int64_t dx = -8'000LL; dx <= 8'000LL; dx += 400LL) {
            const std::int64_t d2 = dx * dx + dz * dz;
            if (d2 >= best_d2) continue;
            if (const auto next = place(at.x + dx, at.z + dz)) {
                best = next;
                best_d2 = d2;
            }
        }
    }
    return best;
}

} // namespace islwe::runtime::detail
