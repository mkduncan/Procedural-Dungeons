#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/types.hpp"

#include <algorithm>
#include <compare>
#include <cstdint>

namespace islwe {

// Exact Power-of-Two Unbounded 3D Spatial Hierarchy (§3.5)
inline constexpr std::int32_t kBrickVoxelMm = 128;      // 2^7  mm (0.128 m)
inline constexpr std::int32_t kHeroContourCellMm = 256; // 2^8  mm (0.256 m near-field hero LOD)
inline constexpr std::int32_t kContourCellMm = 1'024;   // 2^10 mm (1.024 m = 32^3 per chunk)
inline constexpr std::int32_t kSurfaceNetCellMm = kContourCellMm;
inline constexpr std::int32_t kBrickExtentMm = 2'048;           // 2^11 mm (2.048 m = 16^3 voxels)
inline constexpr std::int32_t kBricksPerChunkAxis = 16;         // 16 * 2048 mm = 32768 mm
inline constexpr std::int32_t kChunkExtentMm = 32'768;          // 2^15 mm (32.768 m = 16^3 bricks)
inline constexpr std::int32_t kCellExtentMm = 65'536;           // 2^16 mm (65.536 m = 2^3 chunks)
inline constexpr std::int32_t kDistrictExtentMm = 524'288;      // 2^19 mm (524.288 m = 16^3 chunks)
inline constexpr std::int32_t kRegionExtentMm = 4'194'304;      // 2^22 mm (4,194.304 m = 8^3 districts)
inline constexpr std::int32_t kChunksPerMacroAxis = 32'768;     // 2^15 chunks per macro axis
inline constexpr std::int32_t kCellsPerMacroAxis = 16'384;      // 2^14 cells per macro axis
inline constexpr std::int32_t kDistrictsPerMacroAxis = 2'048;   // 2^11 districts per macro axis
inline constexpr std::int32_t kRegionsPerMacroAxis = 256;       // 2^8 regions per macro axis
inline constexpr std::int64_t kMacroExtentMm = 1'073'741'824LL; // 2^30 mm (~1,073.74 km province)
inline constexpr std::int64_t kMaxRebaseMacroDelta = 1LL << 33; // §3.5.1 safe 64-bit mm delta bound

static_assert(kMacroExtentMm == static_cast<std::int64_t>(kChunksPerMacroAxis) * kChunkExtentMm);
static_assert(kMacroExtentMm == static_cast<std::int64_t>(kCellsPerMacroAxis) * kCellExtentMm);
static_assert(kMacroExtentMm == static_cast<std::int64_t>(kDistrictsPerMacroAxis) * kDistrictExtentMm);
static_assert(kMacroExtentMm == static_cast<std::int64_t>(kRegionsPerMacroAxis) * kRegionExtentMm);
static_assert(kRegionExtentMm == 8 * kDistrictExtentMm);
static_assert(kDistrictExtentMm == 16 * kChunkExtentMm);
static_assert(kCellExtentMm == 2 * kChunkExtentMm);
static_assert(kChunkExtentMm == 32 * kContourCellMm);
static_assert(kChunkExtentMm == 16 * kBrickExtentMm);
static_assert(kBrickExtentMm == 16 * kBrickVoxelMm);
static_assert(kContourCellMm == 4 * kHeroContourCellMm);

struct MacroCoord {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(MacroCoord, MacroCoord) noexcept = default;
    friend constexpr auto operator<=>(MacroCoord, MacroCoord) noexcept = default;
};

struct RegionCoord3D {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(RegionCoord3D, RegionCoord3D) noexcept = default;
    friend constexpr auto operator<=>(RegionCoord3D, RegionCoord3D) noexcept = default;
};

struct DistrictCoord3D {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(DistrictCoord3D, DistrictCoord3D) noexcept = default;
    friend constexpr auto operator<=>(DistrictCoord3D, DistrictCoord3D) noexcept = default;
};

struct ChunkCoord3D {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(ChunkCoord3D, ChunkCoord3D) noexcept = default;
    friend constexpr auto operator<=>(ChunkCoord3D, ChunkCoord3D) noexcept = default;
};

struct BrickKey {
    ChunkCoord3D chunk{};
    std::uint8_t bx{}, by{}, bz{};
    friend constexpr bool operator==(BrickKey, BrickKey) noexcept = default;
    friend constexpr auto operator<=>(BrickKey, BrickKey) noexcept = default;
};

struct OriginAnchor {
    MacroCoord macro{};
    ChunkCoord3D chunk{};
    friend constexpr bool operator==(OriginAnchor, OriginAnchor) noexcept = default;
    friend constexpr auto operator<=>(OriginAnchor, OriginAnchor) noexcept = default;
};

struct CellCoord {
    std::int32_t x{}, y{}, z{}; // Canonical range [0, 16384)
    friend constexpr bool operator==(CellCoord, CellCoord) noexcept = default;
    friend constexpr auto operator<=>(CellCoord, CellCoord) noexcept = default;
};

struct LocalMillimeters {
    std::int32_t x{}, y{}, z{}; // Canonical range [0, 65536)
    friend constexpr bool operator==(LocalMillimeters, LocalMillimeters) noexcept = default;
    friend constexpr auto operator<=>(LocalMillimeters, LocalMillimeters) noexcept = default;
};

struct WorldPosition {
    MacroCoord macro{};
    CellCoord cell{};
    LocalMillimeters local_mm{};
    friend constexpr bool operator==(WorldPosition, WorldPosition) noexcept = default;
    friend constexpr auto operator<=>(WorldPosition, WorldPosition) noexcept = default;
};

struct Vec3Mm {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(Vec3Mm, Vec3Mm) noexcept = default;
    friend constexpr auto operator<=>(Vec3Mm, Vec3Mm) noexcept = default;
};

struct QuantizedWorldPoint {
    std::int64_t x_mm{}, y_mm{}, z_mm{};
    friend constexpr bool operator==(QuantizedWorldPoint, QuantizedWorldPoint) noexcept = default;
    friend constexpr auto operator<=>(QuantizedWorldPoint, QuantizedWorldPoint) noexcept = default;
};

struct AabbMm {
    Vec3Mm min{};
    Vec3Mm max{};

    [[nodiscard]] constexpr bool empty() const noexcept { return min.x > max.x || min.y > max.y || min.z > max.z; }

    [[nodiscard]] constexpr bool contains(Vec3Mm p) const noexcept {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr bool intersects(const AabbMm& o) const noexcept {
        return min.x <= o.max.x && max.x >= o.min.x && min.y <= o.max.y && max.y >= o.min.y && min.z <= o.max.z &&
               max.z >= o.min.z;
    }

    [[nodiscard]] constexpr std::int64_t distance_lower_bound_mm(Vec3Mm p) const noexcept {
        const std::int64_t dx = (p.x < min.x) ? (min.x - p.x) : ((p.x > max.x) ? (p.x - max.x) : 0LL);
        const std::int64_t dy = (p.y < min.y) ? (min.y - p.y) : ((p.y > max.y) ? (p.y - max.y) : 0LL);
        const std::int64_t dz = (p.z < min.z) ? (min.z - p.z) : ((p.z > max.z) ? (p.z - max.z) : 0LL);
        // Exact Euclidean distance lower bound via isqrt128 when non-zero
        if (dx == 0 && dy == 0 && dz == 0) return 0LL;
        const WideInt128 sq = wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
        return static_cast<std::int64_t>(isqrt128(sq));
    }

    [[nodiscard]] static constexpr AabbMm unite(const AabbMm& a, const AabbMm& b) noexcept {
        return AabbMm{Vec3Mm{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)},
                      Vec3Mm{std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)}};
    }

    [[nodiscard]] constexpr AabbMm expand(std::int64_t pad_mm) const noexcept {
        return AabbMm{Vec3Mm{min.x - pad_mm, min.y - pad_mm, min.z - pad_mm},
                      Vec3Mm{max.x + pad_mm, max.y + pad_mm, max.z + pad_mm}};
    }
};

namespace detail {
[[nodiscard]] constexpr bool normalize_axis(std::int64_t macro_in, std::int64_t cell_in, std::int64_t local_in,
                                            std::int64_t& macro_out, std::int32_t& cell_out,
                                            std::int32_t& local_out) noexcept {
    const std::int64_t carry_cell = floor_div(local_in, static_cast<std::int64_t>(kCellExtentMm));
    local_out = static_cast<std::int32_t>(floor_mod(local_in, static_cast<std::int64_t>(kCellExtentMm)));

    std::int64_t tot_cell = 0;
    if (!checked_add(cell_in, carry_cell, &tot_cell)) return false;

    const std::int64_t carry_macro = floor_div(tot_cell, static_cast<std::int64_t>(kCellsPerMacroAxis));
    cell_out = static_cast<std::int32_t>(floor_mod(tot_cell, static_cast<std::int64_t>(kCellsPerMacroAxis)));

    return checked_add(macro_in, carry_macro, &macro_out);
}
} // namespace detail

[[nodiscard]] inline Result<WorldPosition> normalize_world_position(const WorldPosition& in) {
    WorldPosition out{};
    if (!detail::normalize_axis(in.macro.x, in.cell.x, in.local_mm.x, out.macro.x, out.cell.x, out.local_mm.x) ||
        !detail::normalize_axis(in.macro.y, in.cell.y, in.local_mm.y, out.macro.y, out.cell.y, out.local_mm.y) ||
        !detail::normalize_axis(in.macro.z, in.cell.z, in.local_mm.z, out.macro.z, out.cell.z, out.local_mm.z)) {
        return std::unexpected(
            Error{FailureKind::Overflow, "normalize_world_position", "WorldPosition macro overflow"});
    }
    return out;
}

[[nodiscard]] inline Result<WorldPosition> offset_world_position(const WorldPosition& base, Vec3Mm delta_mm) {
    WorldPosition out{};
    std::int64_t lx = 0, ly = 0, lz = 0;
    if (!checked_add(static_cast<std::int64_t>(base.local_mm.x), delta_mm.x, &lx) ||
        !checked_add(static_cast<std::int64_t>(base.local_mm.y), delta_mm.y, &ly) ||
        !checked_add(static_cast<std::int64_t>(base.local_mm.z), delta_mm.z, &lz)) {
        return std::unexpected(Error{FailureKind::Overflow, "offset_world_position", "local_mm offset overflow"});
    }
    if (!detail::normalize_axis(base.macro.x, base.cell.x, lx, out.macro.x, out.cell.x, out.local_mm.x) ||
        !detail::normalize_axis(base.macro.y, base.cell.y, ly, out.macro.y, out.cell.y, out.local_mm.y) ||
        !detail::normalize_axis(base.macro.z, base.cell.z, lz, out.macro.z, out.cell.z, out.local_mm.z)) {
        return std::unexpected(Error{FailureKind::Overflow, "offset_world_position", "WorldPosition macro overflow"});
    }
    return out;
}

// Exact Integer chunk_to_world_center (§3.5) - zero floating-point or <cmath>
[[nodiscard]] inline Result<WorldPosition> chunk_to_world_center(MacroCoord m_base, ChunkCoord3D c) {
    WorldPosition out{};
    auto build_axis = [&](std::int64_t m0, std::int64_t ci, std::int64_t& m_out, std::int32_t& cell_out,
                          std::int32_t& loc_out) -> bool {
        const std::int64_t cell_a = floor_div(ci, 2LL);
        const std::int64_t half_a = floor_mod(ci, 2LL);
        const std::int64_t loc_a =
            half_a * static_cast<std::int64_t>(kChunkExtentMm) + static_cast<std::int64_t>(kChunkExtentMm / 2);
        return detail::normalize_axis(m0, cell_a, loc_a, m_out, cell_out, loc_out);
    };
    if (!build_axis(m_base.x, c.x, out.macro.x, out.cell.x, out.local_mm.x) ||
        !build_axis(m_base.y, c.y, out.macro.y, out.cell.y, out.local_mm.y) ||
        !build_axis(m_base.z, c.z, out.macro.z, out.cell.z, out.local_mm.z)) {
        return std::unexpected(Error{FailureKind::Overflow, "chunk_to_world_center", "chunk_to_world_center overflow"});
    }
    return out;
}

[[nodiscard]] inline Result<WorldPosition> chunk_to_world_origin(MacroCoord m_base, ChunkCoord3D c) {
    WorldPosition out{};
    auto build_axis = [&](std::int64_t m0, std::int64_t ci, std::int64_t& m_out, std::int32_t& cell_out,
                          std::int32_t& loc_out) -> bool {
        const std::int64_t cell_a = floor_div(ci, 2LL);
        const std::int64_t half_a = floor_mod(ci, 2LL);
        const std::int64_t loc_a = half_a * static_cast<std::int64_t>(kChunkExtentMm);
        return detail::normalize_axis(m0, cell_a, loc_a, m_out, cell_out, loc_out);
    };
    if (!build_axis(m_base.x, c.x, out.macro.x, out.cell.x, out.local_mm.x) ||
        !build_axis(m_base.y, c.y, out.macro.y, out.cell.y, out.local_mm.y) ||
        !build_axis(m_base.z, c.z, out.macro.z, out.cell.z, out.local_mm.z)) {
        return std::unexpected(Error{FailureKind::Overflow, "chunk_to_world_origin", "chunk_to_world_origin overflow"});
    }
    return out;
}

[[nodiscard]] constexpr DistrictCoord3D chunk_to_district(ChunkCoord3D c) noexcept {
    return DistrictCoord3D{floor_div(c.x, 16LL), floor_div(c.y, 16LL), floor_div(c.z, 16LL)};
}

[[nodiscard]] constexpr RegionCoord3D district_to_region(DistrictCoord3D d) noexcept {
    return RegionCoord3D{floor_div(d.x, 8LL), floor_div(d.y, 8LL), floor_div(d.z, 8LL)};
}

[[nodiscard]] constexpr RegionCoord3D chunk_to_region(ChunkCoord3D c) noexcept {
    return district_to_region(chunk_to_district(c));
}

[[nodiscard]] constexpr ChunkCoord3D world_position_to_chunk(const WorldPosition& p) noexcept {
    return ChunkCoord3D{
        p.macro.x * kChunksPerMacroAxis + static_cast<std::int64_t>(p.cell.x) * 2LL +
            floor_div(static_cast<std::int64_t>(p.local_mm.x), static_cast<std::int64_t>(kChunkExtentMm)),
        p.macro.y * kChunksPerMacroAxis + static_cast<std::int64_t>(p.cell.y) * 2LL +
            floor_div(static_cast<std::int64_t>(p.local_mm.y), static_cast<std::int64_t>(kChunkExtentMm)),
        p.macro.z * kChunksPerMacroAxis + static_cast<std::int64_t>(p.cell.z) * 2LL +
            floor_div(static_cast<std::int64_t>(p.local_mm.z), static_cast<std::int64_t>(kChunkExtentMm)),
    };
}

[[nodiscard]] constexpr DistrictCoord3D world_position_to_district(const WorldPosition& p) noexcept {
    return chunk_to_district(world_position_to_chunk(p));
}

[[nodiscard]] constexpr RegionCoord3D world_position_to_region(const WorldPosition& p) noexcept {
    return chunk_to_region(world_position_to_chunk(p));
}

[[nodiscard]] constexpr BrickKey world_position_to_brick_key(const WorldPosition& p) noexcept {
    const ChunkCoord3D c = world_position_to_chunk(p);
    const std::int64_t lx =
        floor_mod(static_cast<std::int64_t>(p.local_mm.x), static_cast<std::int64_t>(kChunkExtentMm));
    const std::int64_t ly =
        floor_mod(static_cast<std::int64_t>(p.local_mm.y), static_cast<std::int64_t>(kChunkExtentMm));
    const std::int64_t lz =
        floor_mod(static_cast<std::int64_t>(p.local_mm.z), static_cast<std::int64_t>(kChunkExtentMm));
    return BrickKey{
        c,
        static_cast<std::uint8_t>(floor_div(lx, static_cast<std::int64_t>(kBrickExtentMm))),
        static_cast<std::uint8_t>(floor_div(ly, static_cast<std::int64_t>(kBrickExtentMm))),
        static_cast<std::uint8_t>(floor_div(lz, static_cast<std::int64_t>(kBrickExtentMm))),
    };
}

// Compute exact millimetre delta (target - origin) failing closed if |delta macro| > 2^33 or on 64-bit overflow
// (§3.5.1)
[[nodiscard]] constexpr bool world_position_delta_mm(const WorldPosition& target, const WorldPosition& origin,
                                                     Vec3Mm* out) noexcept {
    auto axis_delta = [](std::int64_t mt, std::int32_t ct, std::int32_t lt, std::int64_t mo, std::int32_t co,
                         std::int32_t lo, std::int64_t* res) -> bool {
        std::int64_t dm = 0;
        if (!checked_sub(mt, mo, &dm)) return false;
        if (dm > kMaxRebaseMacroDelta || dm < -kMaxRebaseMacroDelta) return false;
        std::int64_t dm_mm = 0;
        if (!checked_mul(dm, kMacroExtentMm, &dm_mm)) return false;
        const std::int64_t dc_mm =
            (static_cast<std::int64_t>(ct) - static_cast<std::int64_t>(co)) * static_cast<std::int64_t>(kCellExtentMm);
        const std::int64_t dl_mm = static_cast<std::int64_t>(lt) - static_cast<std::int64_t>(lo);
        std::int64_t t1 = 0, t2 = 0;
        if (!checked_add(dm_mm, dc_mm, &t1)) return false;
        if (!checked_add(t1, dl_mm, &t2)) return false;
        *res = t2;
        return true;
    };
    Vec3Mm d{};
    if (!axis_delta(target.macro.x, target.cell.x, target.local_mm.x, origin.macro.x, origin.cell.x, origin.local_mm.x,
                    &d.x) ||
        !axis_delta(target.macro.y, target.cell.y, target.local_mm.y, origin.macro.y, origin.cell.y, origin.local_mm.y,
                    &d.y) ||
        !axis_delta(target.macro.z, target.cell.z, target.local_mm.z, origin.macro.z, origin.cell.z, origin.local_mm.z,
                    &d.z)) {
        return false;
    }
    if (out) *out = d;
    return true;
}

[[nodiscard]] inline Result<Vec3Mm> rebase_origin_mm(const WorldPosition& origin, const WorldPosition& target) {
    Vec3Mm d{};
    if (!world_position_delta_mm(target, origin, &d)) {
        return std::unexpected(Error{FailureKind::Overflow, "rebase_origin_mm",
                                     "Origin rebase delta exceeds signed 64-bit / 2^33 macro bound"});
    }
    return d;
}

// Convert global integer position within moderate range (|macro| <= 8,000,000) to Vec3Mm
[[nodiscard]] constexpr bool world_position_to_mm(const WorldPosition& p, Vec3Mm* out) noexcept {
    return world_position_delta_mm(p, WorldPosition{}, out);
}

// 3D Floating-Origin Rebasing (§3.5.1) in exact chunk units (32.768 m)
struct RebaseResult3D {
    ChunkCoord3D delta_chunk{};
    bool rebased{false};
};

inline RebaseResult3D rebase_origin(ChunkCoord3D& origin_chunk, double& lx_m, double& ly_m, double& lz_m) noexcept {
    constexpr double kChunkM = static_cast<double>(kChunkExtentMm) * 0.001; // 32.768 exact in binary? Wait: 32768/1000
    auto rebase_axis = [&](double& l, std::int64_t& oc) -> std::int64_t {
        // Integer floor without std::floor (<cmath> free)
        const double scaled = l / kChunkM;
        auto q = static_cast<std::int64_t>(scaled);
        if (static_cast<double>(q) > scaled) --q;
        if (q != 0) {
            oc += q;
            l -= static_cast<double>(q) * kChunkM;
        }
        return q;
    };
    RebaseResult3D r{};
    r.delta_chunk.x = rebase_axis(lx_m, origin_chunk.x);
    r.delta_chunk.y = rebase_axis(ly_m, origin_chunk.y);
    r.delta_chunk.z = rebase_axis(lz_m, origin_chunk.z);
    r.rebased = (r.delta_chunk.x != 0 || r.delta_chunk.y != 0 || r.delta_chunk.z != 0);
    return r;
}

inline RebaseResult3D rebase_origin_mm(ChunkCoord3D& origin_chunk, std::int64_t& lx_mm, std::int64_t& ly_mm,
                                       std::int64_t& lz_mm) noexcept {
    RebaseResult3D r{};
    const std::int64_t dx = floor_div(lx_mm, kChunkExtentMm);
    const std::int64_t dy = floor_div(ly_mm, kChunkExtentMm);
    const std::int64_t dz = floor_div(lz_mm, kChunkExtentMm);
    if (dx != 0 || dy != 0 || dz != 0) {
        origin_chunk.x += dx;
        origin_chunk.y += dy;
        origin_chunk.z += dz;
        lx_mm -= dx * kChunkExtentMm;
        ly_mm -= dy * kChunkExtentMm;
        lz_mm -= dz * kChunkExtentMm;
        r.delta_chunk = ChunkCoord3D{dx, dy, dz};
        r.rebased = true;
    }
    return r;
}

} // namespace islwe
