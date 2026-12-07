#include "test_harness.hpp"

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/math/predicates.hpp"

#include <cstdint>
#include <iostream>
#include <limits>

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
        CHECK(!normalize_world_position(p_ovf).has_value());

        WorldPosition p_und{};
        p_und.macro = MacroCoord{std::numeric_limits<std::int64_t>::min(), 0, 0};
        p_und.cell = CellCoord{-1, 0, 0}; // Triggers -1 borrow onto INT64_MIN macro.x!
        CHECK(!normalize_world_position(p_und).has_value());

        // Full-range orient2d_mm (> 2^40 mm breaking IEEE-754 double precision)
        constexpr std::int64_t kBig2 = 1'000'000'000'000'000LL; // 10^15 mm
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2 - 1, kBig2) == 1);
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2, kBig2 - 1) == -1);
        CHECK(math::orient2d_mm(0, 0, kBig2, kBig2, kBig2 / 2, kBig2 / 2) == 0);
    }
}

} // namespace islwe::tests
