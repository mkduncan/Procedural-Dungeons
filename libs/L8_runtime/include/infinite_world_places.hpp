#pragma once

#include "infinite_world_geom_helpers.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace islwe::runtime::detail {

// The buildings of a settlement, the frames of a mine and the braziers of a dungeon, in worlds of 3.7.0 and later
// (§10.3, §12.1). A place is made of numbered pieces. build_places() decides once, in the plan, which of them stand and
// where; the mesh, the wheel that turns in every picture and the bodies that stop a player all go through
// build_place_piece().

constexpr float kWheelAxleM = 0.58f; // Above the floor
constexpr float kWheelX = 5.8f;      // From the middle of the plaza
constexpr float kWheelZ = 0.90f;
constexpr float kForgeZ = 3.80f;

enum : int {
    kHoldBridge = 0, // The first settlement: each bit as build_settlement_districts() counts them
    kHoldHall = 1,
    kHoldForge = 2,
    kHoldTerrace = 3,
    kHoldCistern = 4,
    kHoldBastion = 5,
    kHoldWheel = 6,
    kHoldSiphon = 7, // Goes with the cistern, when that is at its own place beside the canal.

    kMarketPaving = 0, // Beside the first settlement
    kMarketPillar = 1, // and five more
    kMarketStall = 7,  // and one more
    kMarketBlock = 9,
    kMarketBrazier = 10, // and one more
    kMarketBridge = 12,

    kTownBridge = 0, // Alone
    kTownWheel = 1,
    kTownSluice = 2,
    kTownPlot = 3, // and the others, up to the end of the mask

    kMineFrame = 0, // and two more
    kMineRails = 3,
    kMineBrattice = 4,
    kMineGutter = 5,

    kDungeonBrazier = 0, // and one more

    kPlacePieces = 16,
};

[[nodiscard]] inline bool stands(const ChunkPlan& p, int piece) noexcept {
    return ((p.place_pieces >> piece) & 1u) != 0u;
}

// Where a plot of a settlement stands, in metres in its chunk
struct PlotGround {
    float x{}, y{}, z{}, hx{}, hz{};
};

[[nodiscard]] inline PlotGround plot_ground(const ChunkPlan& p, const generation::constructed::CityDistrictPlot& d) {
    const auto local_m = [](std::int64_t lo, std::int64_t hi, std::int64_t chunk, std::int64_t macro) {
        const std::int64_t origin = (chunk + macro * static_cast<std::int64_t>(kChunksPerMacroAxis)) * kChunkExtentMm;
        return static_cast<float>((lo + hi) / 2 - origin) * 0.001f;
    };
    return {
        local_m(d.bounds.min.x, d.bounds.max.x, p.coord.x, p.macro_shift.x),
        std::clamp(local_m(d.bounds.min.y, d.bounds.min.y, p.coord.y, p.macro_shift.y), p.floor_ly, p.floor_ly + 3.2f),
        local_m(d.bounds.min.z, d.bounds.max.z, p.coord.z, p.macro_shift.z),
        static_cast<float>(d.bounds.max.x - d.bounds.min.x) * 0.0005f,
        static_cast<float>(d.bounds.max.z - d.bounds.min.z) * 0.0005f};
}

[[nodiscard]] inline bool wheel_drives_hammer(const ChunkPlan& p) noexcept {
    const auto& forge = p.hold_shift_m[kHoldForge];
    return p.settlement_district_role == 0u && stands(p, kHoldForge) && forge[0] == 0.0f && forge[1] == 0.0f;
}

// Mill-race piers of the wheel
template <class Parts> void build_wheel_piers(Parts& out, float x, float floor_y, float z, std::uint8_t lod) {
    for (float sx : {-0.76f, 0.76f}) {
        out.box(x + sx, floor_y - 0.10f, z, 0.20f, 1.35f, 0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.52f, lod);
    }
}

// The rails of a mine keep away from its shafts, its gutter, its brattice and the posts of its frames.
[[nodiscard]] inline float mine_rail_x(const ChunkPlan& p) noexcept {
    const auto free = [&](float off) {
        const float x = p.hub_lx + off;
        return (!p.portal_down || std::fabs(x - p.down_shaft_lx) >= p.down_shaft_r + 1.4f) &&
               (!p.portal_up || std::fabs(x - p.up_shaft_lx) >= p.up_shaft_r + 1.4f) &&
               std::fabs(std::fabs(off) - 3.5f) >= 1.3f && std::fabs(off + 1.45f) >= 1.2f &&
               std::fabs(off - 2.65f) >= 1.1f;
    };
    for (int i = 0; i <= 52; ++i) { // Up to 6.5 m to each side
        const float off = ((i % 2 == 0) ? 0.25f : -0.25f) * static_cast<float>((i + 1) / 2);
        if (free(off)) return p.hub_lx + off;
    }
    return p.hub_lx;
}

template <class Parts> void build_mine_piece(Parts& out, const ChunkPlan& p, int piece, std::uint8_t lod) {
    const float cx = p.hub_lx, cz = p.hub_lz;
    if (piece < kMineRails) {
        const MineFrame& frame = p.mine_frames[static_cast<std::size_t>(piece)];
        build_mine_shoring_bent(out, cx, frame.floor_ly, cz + 4.6f * static_cast<float>(piece - 1), 3.5f,
                                frame.height_m, lod);
    } else if (piece == kMineRails) {
        const MineLane& lane = p.mine_lanes[0];
        const float rail_x = mine_rail_x(p), fl = lane.floor_ly, half = 0.5f * (lane.z1 - lane.z0);
        if (lane.bank_m > 0.0f)
            out.box(rail_x, fl - 0.5f * lane.bank_m, lane.z0 + half, 1.0f, 0.5f * lane.bank_m, half, 1u, 0.50f, 0.46f,
                    0.40f, 0.26f, lod);
        for (float side : {-0.49f, 0.49f}) // As far apart as the wheels of a cart
            out.underfoot(rail_x + side, fl + 0.22f, lane.z0 + half, 0.045f, 0.065f, half, 3u, 0.58f, 0.61f, 0.66f,
                          0.14f, lod);
        for (int tie = 0; lod == 0 && lane.z0 + 0.2f + 0.95f * static_cast<float>(tie) < lane.z1; ++tie) {
            out.underfoot(rail_x, fl + 0.02f, lane.z0 + 0.2f + 0.95f * static_cast<float>(tie), 0.92f, 0.15f, 0.11f, 2u,
                          0.38f, 0.27f, 0.18f, 0.30f, lod);
        }
    } else if (piece == kMineBrattice) {
        const MineFrame& wall = p.mine_frames[3];
        out.box(cx + 2.65f, wall.floor_ly + 0.5f * wall.height_m, cz - 1.2f, 0.10f, 0.5f * wall.height_m, 1.45f, 2u,
                0.42f, 0.30f, 0.18f, 0.28f, lod);
    } else if (piece == kMineGutter) {
        const MineLane& lane = p.mine_lanes[1];
        const float half = 0.5f * (lane.z1 - lane.z0);
        out.underfoot(cx - 1.45f, lane.floor_ly + 0.09f, lane.z0 + half, 0.18f, 0.12f, half, 2u, 0.34f, 0.25f, 0.16f,
                      0.32f, lod);
    }
}

[[nodiscard]] inline std::array<float, 2> dungeon_brazier_at(const ChunkPlan& p, int piece) noexcept {
    const float side = (piece == kDungeonBrazier) ? -1.0f : 1.0f;
    return {p.hub_lx + side * 3.4f, p.hub_lz + side * 3.2f};
}

// The bridge of a market ends between its stalls, which stand a little further out then.
template <class Parts> void build_market_piece(Parts& out, const ChunkPlan& p, int piece, std::uint8_t lod) {
    const float cx = p.hub_lx, cz = p.hub_lz, fl = p.floor_ly;
    const float out_z = p.city_plan_v3.hydraulics.has_arched_bridge ? 0.6f : 0.0f;
    if (piece == kMarketPaving) {
        for (float dz : {-3.6f, 3.6f})
            out.box(cx, fl - 0.18f, cz + dz, 6.2f, 0.24f, 1.6f, 1u, 0.56f, 0.52f, 0.45f, 0.18f, lod);
    } else if (piece < kMarketStall) {
        const int i = piece - kMarketPillar;
        out.box(cx - 4.8f + 4.8f * static_cast<float>(i / 2), fl + 2.2f, cz + ((i % 2 == 0) ? -4.4f : 4.4f), 0.42f,
                2.3f, 0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.16f, lod);
    } else if (piece == kMarketStall) {
        out.box(cx - 2.6f, fl + 0.65f, cz - 4.0f - out_z, 1.55f, 0.65f, 0.85f, 2u, 0.48f, 0.35f, 0.22f, 0.20f, lod);
    } else if (piece == kMarketStall + 1) {
        out.box(cx + 2.6f, fl + 0.65f, cz - 4.0f - out_z, 1.55f, 0.65f, 0.85f, 2u, 0.46f, 0.33f, 0.20f, 0.20f, lod);
    } else if (piece == kMarketBlock) {
        out.box(cx + 1.8f, fl + 1.05f, cz + 4.2f + out_z, 1.85f, 1.05f, 1.05f, 1u, 0.52f, 0.48f, 0.42f, 0.18f, lod);
    } else if (piece < kMarketBridge) {
        const float side = (piece == kMarketBrazier) ? -1.0f : 1.0f;
        if (lod == 0) out.brazier(cx + side * 3.6f, fl, cz + side * 2.4f);
    } else if (piece == kMarketBridge) {
        build_parabolic_arched_bridge(out, cx + p.hold_shift_m[kHoldBridge][0], fl, cz, 3.55f, 1.70f, 0.56f, lod);
    }
}

// Closes the basin of build_city_district_structure() at its two open ends, and stands the pipe on its long walls.
template <class Parts> void build_cistern_ends(Parts& out, const PlotGround& g, bool pipe, std::uint8_t lod) {
    const float ux = std::clamp(g.hx * 0.72f, 1.1f, 2.4f), uz = std::clamp(g.hz * 0.72f, 1.1f, 2.4f);
    for (float side : {-1.0f, 1.0f}) {
        out.box(g.x + side * ux * 0.86f, g.y + 0.42f, g.z, 0.18f, 0.48f, uz * 0.8f, 1u, 0.58f, 0.55f, 0.49f, 0.48f,
                lod);
        if (pipe)
            out.box(g.x, g.y + 1.70f, g.z + side * uz * 0.8f, 0.14f, 0.95f, 0.14f, 3u, 0.44f, 0.47f, 0.50f, 0.45f, lod);
    }
    if (pipe) out.box(g.x, g.y + 2.65f, g.z, 0.16f, 0.16f, uz * 0.8f + 0.16f, 3u, 0.48f, 0.50f, 0.54f, 0.32f, lod);
}

template <class Parts> void build_place_piece(Parts& out, const ChunkPlan& p, int piece, std::uint8_t lod) {
    const float cx = p.hub_lx, cz = p.hub_lz, fl = p.floor_ly;
    const auto& works = p.city_plan_v3.hydraulics;
    if (p.archetype == ChunkArchetype::DelverMine) {
        build_mine_piece(out, p, piece, lod);
    } else if (p.archetype == ChunkArchetype::AncientDungeon) {
        const auto at = dungeon_brazier_at(p, piece);
        if (lod == 0) out.brazier(at[0], p.brazier_ly[static_cast<std::size_t>(piece)], at[1]);
    } else if (p.settlement_district_role == 1u) {
        build_market_piece(out, p, piece, lod);
    } else if (p.settlement_district_role == 0u && piece < kHoldWheel) {
        const auto& shift = p.hold_shift_m[static_cast<std::size_t>(piece)];
        build_settlement_districts(out, cx + shift[0], fl, cz + shift[1], lod, stands(p, kHoldSiphon), false,
                                   1u << piece);
    } else if (p.settlement_district_role == 0u && piece == kHoldWheel) {
        build_wheel_piers(out, cx + kWheelX, fl, cz + kWheelZ, lod);
        const bool hammer = wheel_drives_hammer(p);
        out.wheel(cx + kWheelX, fl + kWheelAxleM, cz + kWheelZ, cz + (hammer ? kForgeZ : kWheelZ));
        if (hammer) out.trip_hammer(cx + kWheelX, fl, cz + kForgeZ);
    } else if (p.settlement_district_role != 2u) {
        return;
    } else if (piece == kTownBridge) {
        build_parabolic_arched_bridge(out, cx + p.hold_shift_m[kHoldBridge][0], fl, cz, 3.55f, 1.70f, 0.56f, lod);
    } else if (piece == kTownWheel) {
        build_wheel_piers(out, cx + kWheelX, fl, cz + kWheelZ, lod);
        out.wheel(cx + kWheelX, fl + kWheelAxleM, cz + kWheelZ, cz + kWheelZ);
    } else if (piece == kTownSluice) {
        for (float sx : {-0.52f, 0.52f}) {
            out.box(cx + 3.6f + sx, fl + 0.52f, cz - 4.2f, 0.16f, 0.62f, 0.46f, 1u, 0.56f, 0.52f, 0.46f, 0.36f, lod);
        }
    } else if (const auto i = static_cast<std::size_t>(piece - kTownPlot); i < p.city_plan_v3.districts.size()) {
        const auto& d = p.city_plan_v3.districts[i];
        const PlotGround g = plot_ground(p, d);
        const bool cistern = d.kind == generation::constructed::CityDistrictKind::CisternWaterworks;
        build_city_district_structure(out, d.kind, g.x, g.y, fl, g.z, g.hx, g.hz, false, lod);
        if (cistern) build_cistern_ends(out, g, works.has_inverted_u_siphon, lod);
    }
}

// Every piece that stands
template <class Parts> void build_place(Parts& out, const ChunkPlan& p, std::uint8_t lod) {
    for (int piece = 0; piece < kPlacePieces; ++piece) {
        if (stands(p, piece)) build_place_piece(out, p, piece, lod);
    }
}

[[nodiscard]] inline bool has_wheel(const ChunkPlan& p) noexcept {
    return p.archetype == ChunkArchetype::SubterraneanSettlement &&
           ((p.settlement_district_role == 0u && stands(p, kHoldWheel)) ||
            (p.settlement_district_role == 2u && stands(p, kTownWheel)));
}

// The distance to the rock in millimetres, more than 0 in the air, at a place in metres in the chunk
using RockMm = std::function<double(double, double, double)>;

// Where the rock is above (`to` 1) or below (-1) a place in the air, if it is no farther than `reach` metres
[[nodiscard]] std::optional<float> rock_from(const RockMm& rock_mm, float x, float y, float z, double to, double reach);

// Decides what stands, moves buildings off the ways, and gives all of it a body.
void build_places(ChunkPlan& plan, const RockMm& rock_mm);

// The lights of a mine, a dungeon or a settlement, in worlds of any age: where a fire, a window or mushrooms are drawn,
// and lanterns over the stairs, whose steps are given, the workings of a mine and the plaza.
void light_places(ChunkPlan& plan, const RockMm& rock_mm, std::span<const std::array<float, 3>> stairs,
                  bool built_in_pieces);

// The next place to `at` (millimetres in the chunk) where a person or a thing stands on the floor of a settlement, or
// on a plinth that is no higher than a step, with `clear_mm` free around it. Nothing when there is none within 8 m.
[[nodiscard]] std::optional<Vec3Mm> free_place_mm(const ChunkPlan& plan, Vec3Mm at, std::int64_t clear_mm);

} // namespace islwe::runtime::detail
