#include "test_harness.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/render/render_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <tuple>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 2: Power-of-Two 3D Spatial Hierarchy & Exact 256-Bit Predicates
// =============================================================================
void gate_2_spatial_and_predicates() {
    std::cout << "[Gate 2] Power-of-Two 3D Spatial Hierarchy & Exact 256-Bit Predicates...\n";

    static_assert(kMacroExtentMm == 32768LL * kChunkExtentMm);
    static_assert(kCellExtentMm == 2 * kChunkExtentMm);
    static_assert(kChunkExtentMm == 32 * kSurfaceNetCellMm);
    static_assert(kChunkExtentMm == 16 * kBrickExtentMm);
    static_assert(kBrickExtentMm == 16 * kBrickVoxelMm);

    // Negative floor_div / floor_mod carry-borrow
    CHECK(floor_div(-1LL, 65536LL) == -1LL);
    CHECK(floor_mod(-1LL, 65536LL) == 65535LL);
    CHECK(floor_div(-65536LL, 65536LL) == -1LL);
    CHECK(floor_mod(-65536LL, 65536LL) == 0LL);

    // WorldPosition carry-borrow across MacroCoord boundary
    WorldPosition origin{};
    const auto step_neg = offset_world_position(origin, Vec3Mm{-1, -1, -1});
    CHECK(step_neg.has_value());
    CHECK(step_neg->macro == (MacroCoord{-1, -1, -1}));
    CHECK(step_neg->cell == (CellCoord{kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1}));
    CHECK(step_neg->local_mm == (LocalMillimeters{kCellExtentMm - 1, kCellExtentMm - 1, kCellExtentMm - 1}));
    const auto back = offset_world_position(*step_neg, Vec3Mm{1, 1, 1});
    CHECK(back.has_value() && *back == origin);

    // Exact integer chunk_to_world_center for negative vertical chunk cy = -3
    const auto c_neg = chunk_to_world_center(MacroCoord{0, 0, 0}, ChunkCoord3D{0, -3, -1});
    CHECK(c_neg.has_value());
    Vec3Mm c_mm{};
    CHECK(world_position_to_mm(*c_neg, &c_mm));
    CHECK(c_mm.x == 16'384LL);
    CHECK(c_mm.y == -3LL * kChunkExtentMm + 16'384LL);
    CHECK(c_mm.z == -1LL * kChunkExtentMm + 16'384LL);

    // 3D (X, Y, Z) floating-origin rebasing
    ChunkCoord3D oc{0, 0, 0};
    double lx = 34.0, ly = -2.5, lz = -33.0;
    const auto reb = rebase_origin(oc, lx, ly, lz);
    CHECK(reb.rebased);
    CHECK(oc == (ChunkCoord3D{1, -1, -2}));
    CHECK(lx >= 0.0 && lx < 32.768);
    CHECK(ly >= 0.0 && ly < 32.768);
    CHECK(lz >= 0.0 && lz < 32.768);

    // Exact orient2d_mm & 256-bit orient3d_mm (including huge coordinates breaking IEEE double)
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, 5) == 1);
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, -5) == -1);
    CHECK(math::orient2d_mm(0, 0, 10, 0, 5, 0) == 0);

    // Adversarial huge-coordinate nearly-coplanar test (double has only 53 bits, loses 1 mm perturbation at 10^15)
    const std::int64_t B = 1'000'000'000'000LL; // 10^12 mm (det ~ 10^36 -> needs > 120 bits)
    const Vec3Mm a{0, 0, 0};
    const Vec3Mm b{B, 0, 0};
    const Vec3Mm c{0, B, 0};
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, 1}) == 1);
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, -1}) == -1);
    CHECK(math::orient3d_mm(a, b, c, Vec3Mm{B / 2, B / 2, 0}) == 0);

    // AP1-E11: Direct normalize_world_position tests (carries, borrows & int64 macro overflow) + full-range orient2d_mm
    {
        WorldPosition p_carry{};
        p_carry.cell = CellCoord{kCellsPerMacroAxis - 1, 0, 0};
        p_carry.local_mm = LocalMillimeters{kCellExtentMm + 123, -1, 2 * kCellExtentMm + 7};
        const auto n_ok = normalize_world_position(p_carry);
        CHECK(n_ok.has_value());
        CHECK(n_ok->macro == (MacroCoord{1, -1, 0}));
        CHECK(n_ok->cell == (CellCoord{0, kCellsPerMacroAxis - 1, 2}));
        CHECK(n_ok->local_mm == (LocalMillimeters{123, kCellExtentMm - 1, 7}));

        WorldPosition p_ovf{};
        p_ovf.macro = MacroCoord{std::numeric_limits<std::int64_t>::max(), 0, 0};
        p_ovf.cell = CellCoord{kCellsPerMacroAxis, 0, 0}; // Triggers +1 carry onto INT64_MAX macro.x!
        const auto n_ovf = normalize_world_position(p_ovf);
        CHECK(!n_ovf.has_value() && n_ovf.error().kind == FailureKind::Overflow);

        WorldPosition p_und{};
        p_und.macro = MacroCoord{std::numeric_limits<std::int64_t>::min(), 0, 0};
        p_und.cell = CellCoord{-1, 0, 0}; // Triggers -1 borrow onto INT64_MIN macro.x!
        const auto n_und = normalize_world_position(p_und);
        CHECK(!n_und.has_value() && n_und.error().kind == FailureKind::Overflow);

        // Full-range orient2d_mm (> 2^40 mm breaking IEEE-754 double precision)
        constexpr std::int64_t kBig2 = 1'000'000'000'000'000LL; // 10^15 mm
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2 - 1, kBig2) == 1);
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2, kBig2 - 1) == -1);
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2 / 2, kBig2 / 2) == 0);
    }

    // §3.5 Complete Hierarchy Constants, District/Region/BrickKey Zero-FP Conversions, & Rebase Bounds
    {
        static_assert(kHeroContourCellMm == 256);
        static_assert(kContourCellMm == 1'024);
        static_assert(kDistrictExtentMm == 524'288);
        static_assert(kRegionExtentMm == 4'194'304);
        static_assert(kBricksPerChunkAxis == 16);

        const WorldPosition wp_neg{MacroCoord{-1, -1, 0}, CellCoord{kCellsPerMacroAxis - 1, 0, 1},
                                   LocalMillimeters{kChunkExtentMm + 123, 2'048 + 7, 32'768 - 1}};
        const ChunkCoord3D ck = world_position_to_chunk(wp_neg);
        const DistrictCoord3D dk = world_position_to_district(wp_neg);
        const RegionCoord3D rk = world_position_to_region(wp_neg);
        const BrickKey bk = world_position_to_brick_key(wp_neg);
        CHECK(ck == (ChunkCoord3D{-1LL, -kChunksPerMacroAxis, 2LL}));
        CHECK(dk == chunk_to_district(ck) && dk == (DistrictCoord3D{-1LL, -kDistrictsPerMacroAxis, 0LL}));
        CHECK(rk == district_to_region(dk) && rk == (RegionCoord3D{-1LL, -kRegionsPerMacroAxis, 0LL}));
        CHECK(bk.chunk == ck && bk.bx == 0u && bk.by == 1u && bk.bz == 15u);

        const OriginAnchor anchor{MacroCoord{100, -50, 25}, ChunkCoord3D{1, 2, -3}};
        CHECK(anchor.macro.x == 100 && anchor.chunk.z == -3);

        // rebase_origin_mm(origin, target) exact delta at +/-10^12 m and overflow bound at |delta macro| > 2^33
        const WorldPosition wp_a{MacroCoord{1'000'000, 0, 0}, CellCoord{10, 20, 30}, LocalMillimeters{400, 500, 600}};
        const WorldPosition wp_b{MacroCoord{1'000'002, -1, 0}, CellCoord{12, 20, 30}, LocalMillimeters{450, 400, 600}};
        const auto reb_ok = rebase_origin_mm(wp_a, wp_b);
        CHECK(reb_ok.has_value());
        CHECK(reb_ok->x == 2LL * kMacroExtentMm + 2LL * kCellExtentMm + 50LL);
        CHECK(reb_ok->y == -kMacroExtentMm - 100LL);
        CHECK(reb_ok->z == 0LL);

        const WorldPosition wp_bound{MacroCoord{kMaxRebaseMacroDelta + 1LL, 0, 0}, CellCoord{}, LocalMillimeters{}};
        const auto reb_ovf = rebase_origin_mm(WorldPosition{}, wp_bound);
        CHECK(!reb_ovf.has_value() && reb_ovf.error().kind == FailureKind::Overflow);
        const WorldPosition wp_i64max{MacroCoord{std::numeric_limits<std::int64_t>::max(), 0, 0}, CellCoord{},
                                      LocalMillimeters{}};
        const WorldPosition wp_i64min{MacroCoord{std::numeric_limits<std::int64_t>::min(), 0, 0}, CellCoord{},
                                      LocalMillimeters{}};
        const auto reb_extremal = rebase_origin_mm(wp_i64min, wp_i64max);
        CHECK(!reb_extremal.has_value() && reb_extremal.error().kind == FailureKind::Overflow);
    }

    // §3.6 Exact insphere_mm, orient3d_sos_mm, insphere_sos_mm, & 3D Bowyer-Watson Delaunay
    {
        // Regular positive simplex insphere sign checks (+1 inside, 0 on-sphere, -1 outside)
        const Vec3Mm sa{0, 0, 0}, sb{100, 0, 0}, sc{0, 100, 0}, sd{0, 0, 100};
        CHECK(math::orient3d_mm(sa, sb, sc, sd) == 1);
        CHECK(math::insphere_mm(sa, sb, sc, sd, Vec3Mm{50, 50, 50}) == 1);
        CHECK(math::insphere_mm(sa, sb, sc, sd, Vec3Mm{100, 100, 0}) == 0);
        CHECK(math::insphere_mm(sa, sb, sc, sd, Vec3Mm{200, 200, 200}) == -1);

        // Coplanar SoS antisymmetry: orient3d_mm == 0 while orient3d_sos_mm != 0 and swaps flip sign
        const StableId i1{0, 1}, i2{0, 2}, i3{0, 3}, i4{0, 4}, i5{0, 5};
        const Vec3Mm ca{0, 0, 0}, cb{100, 0, 0}, cc{0, 100, 0}, cd{100, 100, 0}, ce{0, 0, 100};
        CHECK(math::orient3d_mm(ca, cb, cc, cd) == 0);
        const int s_orig = math::orient3d_sos_mm(ca, i1, cb, i2, cc, i3, cd, i4);
        CHECK(s_orig == 1 || s_orig == -1);
        CHECK(math::orient3d_sos_mm(cb, i2, ca, i1, cc, i3, cd, i4) == -s_orig);
        CHECK(math::orient3d_sos_mm(cb, i2, cc, i3, ca, i1, cd, i4) == s_orig);

        // Cospherical unit cube insphere_mm == 0 while insphere_sos_mm != 0 and swaps flip sign
        CHECK(math::insphere_mm(ca, cb, cc, cd, ce) == 0);
        const int is_orig = math::insphere_sos_mm(ca, i1, cb, i2, cc, i3, cd, i4, ce, i5);
        CHECK(is_orig == 1 || is_orig == -1);
        CHECK(math::insphere_sos_mm(cb, i2, ca, i1, cc, i3, cd, i4, ce, i5) == -is_orig);

        // 8-vertex cospherical cube [0, 1000]^3: exact volume conservation + empty circumsphere property
        constexpr std::int64_t L = 1000LL;
        std::vector<math::DelaunayVertex3D> cube_verts;
        for (int z = 0; z < 2; ++z) {
            for (int y = 0; y < 2; ++y) {
                for (int x = 0; x < 2; ++x) {
                    const std::uint64_t idx = static_cast<std::uint64_t>((z << 2) | (y << 1) | x) + 1ull;
                    cube_verts.push_back(math::DelaunayVertex3D{Vec3Mm{x * L, y * L, z * L}, StableId{1ull, idx}});
                }
            }
        }
        const auto cube_tets = math::delaunay_tetrahedralize_3d(cube_verts);
        CHECK(cube_tets.size() >= 5u && cube_tets.size() <= 6u);
        std::int64_t det_sum = 0;
        for (const auto& t : cube_tets) {
            const Vec3Mm& p0 = cube_verts[t.v[0]].pos;
            const Vec3Mm& p1 = cube_verts[t.v[1]].pos;
            const Vec3Mm& p2 = cube_verts[t.v[2]].pos;
            const Vec3Mm& p3 = cube_verts[t.v[3]].pos;
            CHECK(math::orient3d_mm(p0, p1, p2, p3) == 1);
            const Vec3Mm u{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
            const Vec3Mm v{p2.x - p0.x, p2.y - p0.y, p2.z - p0.z};
            const Vec3Mm w{p3.x - p0.x, p3.y - p0.y, p3.z - p0.z};
            const std::int64_t det =
                u.x * (v.y * w.z - v.z * w.y) - u.y * (v.x * w.z - v.z * w.x) + u.z * (v.x * w.y - v.y * w.x);
            CHECK(det > 0LL);
            det_sum += det;
            for (std::uint32_t q = 0u; q < static_cast<std::uint32_t>(cube_verts.size()); ++q) {
                if (q == t.v[0] || q == t.v[1] || q == t.v[2] || q == t.v[3]) continue;
                CHECK(math::insphere_sos_mm(p0, cube_verts[t.v[0]].id, p1, cube_verts[t.v[1]].id, p2,
                                            cube_verts[t.v[2]].id, p3, cube_verts[t.v[3]].id, cube_verts[q].pos,
                                            cube_verts[q].id) < 0);
            }
        }
        CHECK_MSG(det_sum == 6LL * L * L * L, "Delaunay cube partition volume mismatch");

        // 20-point degenerate point set: invariant under shuffled vertex input orders + empty circumsphere
        std::vector<math::DelaunayVertex3D> pts20 = cube_verts;
        // Add 6 face centers, 5 edge midpoints, and 1 center point (20 points total)
        const std::array<Vec3Mm, 12> extra_coords = {{
            {500, 500, 0},
            {500, 500, 1000},
            {500, 0, 500},
            {500, 1000, 500},
            {0, 500, 500},
            {1000, 500, 500},
            {500, 0, 0},
            {0, 500, 0},
            {0, 0, 500},
            {1000, 500, 0},
            {500, 1000, 0},
            {500, 500, 500},
        }};
        for (std::size_t k = 0u; k < extra_coords.size(); ++k) {
            pts20.push_back(
                math::DelaunayVertex3D{extra_coords[k], StableId{2ull, static_cast<std::uint64_t>(k + 1u)}});
        }
        auto extract_id_tets = [](const std::vector<math::DelaunayVertex3D>& vs,
                                  const std::vector<math::DelaunayTet3D>& ts) {
            std::vector<std::array<StableId, 4>> out;
            out.reserve(ts.size());
            for (const auto& t : ts) {
                out.push_back({vs[t.v[0]].id, vs[t.v[1]].id, vs[t.v[2]].id, vs[t.v[3]].id});
            }
            return out;
        };
        const auto ts0 = math::delaunay_tetrahedralize_3d(pts20);
        CHECK(!ts0.empty());
        const auto sig0 = extract_id_tets(pts20, ts0);
        for (const auto& t : ts0) {
            for (std::uint32_t q = 0u; q < static_cast<std::uint32_t>(pts20.size()); ++q) {
                if (q == t.v[0] || q == t.v[1] || q == t.v[2] || q == t.v[3]) continue;
                CHECK(math::insphere_sos_mm(pts20[t.v[0]].pos, pts20[t.v[0]].id, pts20[t.v[1]].pos, pts20[t.v[1]].id,
                                            pts20[t.v[2]].pos, pts20[t.v[2]].id, pts20[t.v[3]].pos, pts20[t.v[3]].id,
                                            pts20[q].pos, pts20[q].id) < 0);
            }
        }
        // Permute pts20 cleanly in 2 additional distinct orders and verify identical tetrahedra
        std::vector<math::DelaunayVertex3D> pts_rev(pts20.rbegin(), pts20.rend());
        CHECK(extract_id_tets(pts_rev, math::delaunay_tetrahedralize_3d(pts_rev)) == sig0);
        std::vector<math::DelaunayVertex3D> pts_rot = pts20;
        std::rotate(pts_rot.begin(), pts_rot.begin() + 7, pts_rot.end());
        std::reverse(pts_rot.begin(), pts_rot.begin() + 10);
        CHECK(extract_id_tets(pts_rot, math::delaunay_tetrahedralize_3d(pts_rot)) == sig0);
    }

    // 7. Binary64 filter boundary (+/- 5e13 mm), near-degenerate fallback, & sign agreement with exact Int256/Int512
    {
        constexpr std::int64_t kMaxF = 50'000'000'000'000LL;
        const std::array<std::int64_t, 3> offs{std::int64_t{0}, kMaxF - std::int64_t{10'000}, kMaxF + std::int64_t{1}};
        for (const std::int64_t off : offs) {
            const Vec3Mm p0{off, off, off};
            const Vec3Mm p1{off + 10'000, off, off};
            const Vec3Mm p2{off, off + 10'000, off};
            const Vec3Mm p3{off, off, off + 10'000};
            const Vec3Mm pe_in{off + 2'500, off + 2'500, off + 2'500};
            const Vec3Mm pe_out{off + 25'000, off + 25'000, off + 25'000};
            const Vec3Mm pe_on{off + 10'000, off + 10'000, off + 10'000};

            CHECK(math::orient3d_mm(p0, p1, p2, p3) == 1);
            CHECK(math::orient3d_mm(p1, p0, p2, p3) == -1);
            CHECK(math::orient3d_mm(p0, p1, p2, pe_in) == 1);
            CHECK(math::orient3d_mm(p0, p1, p2, Vec3Mm{off + 3'000, off + 4'000, off}) == 0);
            CHECK(math::insphere_mm(p0, p1, p2, p3, pe_in) == 1);
            CHECK(math::insphere_mm(p0, p1, p2, p3, pe_out) == -1);
            CHECK(math::insphere_mm(p0, p1, p2, p3, pe_on) == 0);
        }

        // Near-degenerate configurations where |det| << 1e-10 * perm force exact Int256 / Int512 fallback
        constexpr std::int64_t kHuge = 10'000'000'000'000LL; // 1e13 mm
        const Vec3Mm na{0, 0, 0};
        const Vec3Mm nb{kHuge, 0, 0};
        const Vec3Mm nc{kHuge, 1, 0};
        const Vec3Mm nd{0, 0, kHuge};
        CHECK(math::orient3d_mm(na, nb, nc, nd) == 1);
        CHECK(math::orient3d_mm(nb, na, nc, nd) == -1);
        CHECK(math::orient3d_mm(na, nb, nc, Vec3Mm{0, 0, 0}) == 0);

        const Vec3Mm sa{0, 0, 0};
        const Vec3Mm sb{1'000'000LL, 0, 0};
        const Vec3Mm sc{0, 1'000'000LL, 0};
        const Vec3Mm sd{0, 0, 1'000'000LL};
        const Vec3Mm se_on{1'000'000LL, 1'000'000LL, 1'000'000LL};
        CHECK(math::insphere_mm(sa, sb, sc, sd, se_on) == 0);
        CHECK(math::insphere_mm(sa, sb, sc, sd, Vec3Mm{999'999LL, 1'000'000LL, 1'000'000LL}) == 1);
        CHECK(math::insphere_mm(sa, sb, sc, sd, Vec3Mm{1'000'001LL, 1'000'000LL, 1'000'000LL}) == -1);
    }

    // 1.2-R1c: Right-handed camera basis: forward = -Z (North), right = +X (East), up = +Y at yaw=0, pitch=0
    {
        const auto id_v = render::make_look_at(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f);
        CHECK(std::fabs(id_v[0] - 1.0f) < 1e-6f && std::fabs(id_v[4]) < 1e-6f && std::fabs(id_v[8]) < 1e-6f);
        CHECK(std::fabs(id_v[1]) < 1e-6f && std::fabs(id_v[5] - 1.0f) < 1e-6f && std::fabs(id_v[9]) < 1e-6f);
        CHECK(std::fabs(id_v[2]) < 1e-6f && std::fabs(id_v[6]) < 1e-6f && std::fabs(id_v[10] - 1.0f) < 1e-6f);
        CHECK(std::fabs(id_v[12]) < 1e-6f && std::fabs(id_v[13]) < 1e-6f && std::fabs(id_v[14]) < 1e-6f &&
              std::fabs(id_v[15] - 1.0f) < 1e-6f);
        // Facing +X (East) -> right = +Z (South), -forward = -X
        const auto east_v = render::make_look_at(0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
        CHECK(std::fabs(east_v[0]) < 1e-6f && std::fabs(east_v[8] - 1.0f) < 1e-6f &&
              std::fabs(east_v[2] + 1.0f) < 1e-6f && std::fabs(east_v[10]) < 1e-6f);
        // Non-zero eye translation (-2, -3, -4)
        const auto tr_v = render::make_look_at(2.0f, 3.0f, 4.0f, 2.0f, 3.0f, 3.0f, 0.0f, 1.0f, 0.0f);
        CHECK(std::fabs(tr_v[12] + 2.0f) < 1e-6f && std::fabs(tr_v[13] + 3.0f) < 1e-6f &&
              std::fabs(tr_v[14] + 4.0f) < 1e-6f);
    }
}

} // namespace islwe::tests
