#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/types.hpp"

#include <algorithm>
#include <compare>
#include <cstdint>

namespace islwe {

// Exact Power-of-Two Unbounded 3D Spatial Hierarchy (§3.6)
inline constexpr std::int32_t kBrickVoxelMm       = 128;             // 2^7  mm (0.128 m)
inline constexpr std::int32_t kSurfaceNetCellMm   = 1'024;           // 2^10 mm (1.024 m = 32^3 per chunk)
inline constexpr std::int32_t kBrickExtentMm      = 2'048;           // 2^11 mm (2.048 m = 16^3 voxels)
inline constexpr std::int32_t kChunkExtentMm      = 32'768;          // 2^15 mm (32.768 m = 16^3 bricks)
inline constexpr std::int32_t kCellExtentMm       = 65'536;          // 2^16 mm (65.536 m = 2^3 chunks)
inline constexpr std::int32_t kChunksPerMacroAxis = 32'768;          // 2^15 chunks per macro axis
inline constexpr std::int32_t kCellsPerMacroAxis  = 16'384;          // 2^14 cells per macro axis
inline constexpr std::int64_t kMacroExtentMm      = 1'073'741'824LL; // 2^30 mm (~1,073.74 km province)

static_assert(kMacroExtentMm == static_cast<std::int64_t>(kChunksPerMacroAxis) * kChunkExtentMm);
static_assert(kMacroExtentMm == static_cast<std::int64_t>(kCellsPerMacroAxis) * kCellExtentMm);
static_assert(kCellExtentMm == 2 * kChunkExtentMm);
static_assert(kChunkExtentMm == 32 * kSurfaceNetCellMm);
static_assert(kChunkExtentMm == 16 * kBrickExtentMm);
static_assert(kBrickExtentMm == 16 * kBrickVoxelMm);

struct MacroCoord {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(MacroCoord, MacroCoord) noexcept = default;
    friend constexpr auto operator<=>(MacroCoord, MacroCoord) noexcept = default;
};

struct ChunkCoord3D {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(ChunkCoord3D, ChunkCoord3D) noexcept = default;
    friend constexpr auto operator<=>(ChunkCoord3D, ChunkCoord3D) noexcept = default;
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

    [[nodiscard]] constexpr bool empty() const noexcept {
        return min.x > max.x || min.y > max.y || min.z > max.z;
    }

    [[nodiscard]] constexpr bool contains(Vec3Mm p) const noexcept {
        return p.x >= min.x && p.x <= max.x &&
               p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }

    [[nodiscard]] constexpr bool intersects(const AabbMm& o) const noexcept {
        return min.x <= o.max.x && max.x >= o.min.x &&
               min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }

    [[nodiscard]] constexpr std::int64_t distance_lower_bound_mm(Vec3Mm p) const noexcept {
        const std::int64_t dx = (p.x < min.x) ? (min.x - p.x) : ((p.x > max.x) ? (p.x - max.x) : 0LL);
        const std::int64_t dy = (p.y < min.y) ? (min.y - p.y) : ((p.y > max.y) ? (p.y - max.y) : 0LL);
        const std::int64_t dz = (p.z < min.z) ? (min.z - p.z) : ((p.z > max.z) ? (p.z - max.z) : 0LL);
        // Exact Euclidean distance lower bound via isqrt128 when non-zero
        if (dx == 0 && dy == 0 && dz == 0) return 0LL;
        const WideInt128 sq = wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)),
                                       wide_mul_i64(dz, dz));
        return static_cast<std::int64_t>(isqrt128(sq));
    }

    [[nodiscard]] static constexpr AabbMm unite(const AabbMm& a, const AabbMm& b) noexcept {
        return AabbMm{
            Vec3Mm{std::min(a.min.x, b.min.x), std::min(a.min.y, b.min.y), std::min(a.min.z, b.min.z)},
            Vec3Mm{std::max(a.max.x, b.max.x), std::max(a.max.y, b.max.y), std::max(a.max.z, b.max.z)}
        };
    }

    [[nodiscard]] constexpr AabbMm expand(std::int64_t pad_mm) const noexcept {
        return AabbMm{
            Vec3Mm{min.x - pad_mm, min.y - pad_mm, min.z - pad_mm},
            Vec3Mm{max.x + pad_mm, max.y + pad_mm, max.z + pad_mm}
        };
    }
};

namespace detail {
[[nodiscard]] constexpr bool normalize_axis(std::int64_t macro_in,
                                            std::int64_t cell_in,
                                            std::int64_t local_in,
                                            std::int64_t& macro_out,
                                            std::int32_t& cell_out,
                                            std::int32_t& local_out) noexcept
{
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
        !detail::normalize_axis(in.macro.z, in.cell.z, in.local_mm.z, out.macro.z, out.cell.z, out.local_mm.z))
    {
        return std::unexpected(Error{FailureKind::OverflowFailure, "WorldPosition macro overflow", "normalize_world_position"});
    }
    return out;
}

[[nodiscard]] inline Result<WorldPosition> offset_world_position(const WorldPosition& base, Vec3Mm delta_mm) {
    WorldPosition out{};
    std::int64_t lx = 0, ly = 0, lz = 0;
    if (!checked_add(static_cast<std::int64_t>(base.local_mm.x), delta_mm.x, &lx) ||
        !checked_add(static_cast<std::int64_t>(base.local_mm.y), delta_mm.y, &ly) ||
        !checked_add(static_cast<std::int64_t>(base.local_mm.z), delta_mm.z, &lz))
    {
        return std::unexpected(Error{FailureKind::OverflowFailure, "local_mm offset overflow", "offset_world_position"});
    }
    if (!detail::normalize_axis(base.macro.x, base.cell.x, lx, out.macro.x, out.cell.x, out.local_mm.x) ||
        !detail::normalize_axis(base.macro.y, base.cell.y, ly, out.macro.y, out.cell.y, out.local_mm.y) ||
        !detail::normalize_axis(base.macro.z, base.cell.z, lz, out.macro.z, out.cell.z, out.local_mm.z))
    {
        return std::unexpected(Error{FailureKind::OverflowFailure, "WorldPosition macro overflow", "offset_world_position"});
    }
    return out;
}

// Exact Integer chunk_to_world_center (§3.6) - zero floating-point or <cmath>
[[nodiscard]] inline Result<WorldPosition> chunk_to_world_center(MacroCoord m_base, ChunkCoord3D c) {
    WorldPosition out{};
    auto build_axis = [&](std::int64_t m0, std::int64_t ci,
                          std::int64_t& m_out, std::int32_t& cell_out, std::int32_t& loc_out) -> bool {
        const std::int64_t cell_a = floor_div(ci, 2LL);
        const std::int64_t half_a = floor_mod(ci, 2LL);
        const std::int64_t loc_a = half_a * static_cast<std::int64_t>(kChunkExtentMm) +
                                   static_cast<std::int64_t>(kChunkExtentMm / 2);
        return detail::normalize_axis(m0, cell_a, loc_a, m_out, cell_out, loc_out);
    };
    if (!build_axis(m_base.x, c.x, out.macro.x, out.cell.x, out.local_mm.x) ||
        !build_axis(m_base.y, c.y, out.macro.y, out.cell.y, out.local_mm.y) ||
        !build_axis(m_base.z, c.z, out.macro.z, out.cell.z, out.local_mm.z))
    {
        return std::unexpected(Error{FailureKind::OverflowFailure, "chunk_to_world_center overflow", "chunk_to_world_center"});
    }
    return out;
}

[[nodiscard]] inline Result<WorldPosition> chunk_to_world_origin(MacroCoord m_base, ChunkCoord3D c) {
    WorldPosition out{};
    auto build_axis = [&](std::int64_t m0, std::int64_t ci,
                          std::int64_t& m_out, std::int32_t& cell_out, std::int32_t& loc_out) -> bool {
        const std::int64_t cell_a = floor_div(ci, 2LL);
        const std::int64_t half_a = floor_mod(ci, 2LL);
        const std::int64_t loc_a = half_a * static_cast<std::int64_t>(kChunkExtentMm);
        return detail::normalize_axis(m0, cell_a, loc_a, m_out, cell_out, loc_out);
    };
    if (!build_axis(m_base.x, c.x, out.macro.x, out.cell.x, out.local_mm.x) ||
        !build_axis(m_base.y, c.y, out.macro.y, out.cell.y, out.local_mm.y) ||
        !build_axis(m_base.z, c.z, out.macro.z, out.cell.z, out.local_mm.z))
    {
        return std::unexpected(Error{FailureKind::OverflowFailure, "chunk_to_world_origin overflow", "chunk_to_world_origin"});
    }
    return out;
}

// Compute exact millimetre delta (target - origin) when expressible in int64_t mm
[[nodiscard]] constexpr bool world_position_delta_mm(const WorldPosition& target,
                                                     const WorldPosition& origin,
                                                     Vec3Mm* out) noexcept
{
    auto axis_delta = [](std::int64_t mt, std::int32_t ct, std::int32_t lt,
                         std::int64_t mo, std::int32_t co, std::int32_t lo,
                         std::int64_t* res) -> bool {
        std::int64_t dm = 0;
        if (!checked_sub(mt, mo, &dm)) return false;
        std::int64_t dm_mm = 0;
        if (!checked_mul(dm, kMacroExtentMm, &dm_mm)) return false;
        const std::int64_t dc_mm = (static_cast<std::int64_t>(ct) - static_cast<std::int64_t>(co)) *
                                   static_cast<std::int64_t>(kCellExtentMm);
        const std::int64_t dl_mm = static_cast<std::int64_t>(lt) - static_cast<std::int64_t>(lo);
        std::int64_t t1 = 0, t2 = 0;
        if (!checked_add(dm_mm, dc_mm, &t1)) return false;
        if (!checked_add(t1, dl_mm, &t2)) return false;
        *res = t2;
        return true;
    };
    Vec3Mm d{};
    if (!axis_delta(target.macro.x, target.cell.x, target.local_mm.x,
                    origin.macro.x, origin.cell.x, origin.local_mm.x, &d.x) ||
        !axis_delta(target.macro.y, target.cell.y, target.local_mm.y,
                    origin.macro.y, origin.cell.y, origin.local_mm.y, &d.y) ||
        !axis_delta(target.macro.z, target.cell.z, target.local_mm.z,
                    origin.macro.z, origin.cell.z, origin.local_mm.z, &d.z))
    {
        return false;
    }
    if (out) *out = d;
    return true;
}

// Convert global integer position within moderate range (|macro| <= 8,000,000) to Vec3Mm
[[nodiscard]] constexpr bool world_position_to_mm(const WorldPosition& p, Vec3Mm* out) noexcept {
    return world_position_delta_mm(p, WorldPosition{}, out);
}

// 3D Floating-Origin Rebasing (§15.3) in exact chunk units (32.768 m)
struct RebaseResult3D {
    ChunkCoord3D delta_chunk{};
    bool rebased{false};
};

inline RebaseResult3D rebase_origin(ChunkCoord3D& origin_chunk,
                                    double& lx_m, double& ly_m, double& lz_m) noexcept
{
    constexpr double kChunkM = static_cast<double>(kChunkExtentMm) * 0.001; // 32.768 exact in binary? Wait: 32768/1000
    auto rebase_axis = [&](double& l, std::int64_t& oc) -> std::int64_t {
        // Integer floor without std::floor (<cmath> free!)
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

inline RebaseResult3D rebase_origin_mm(ChunkCoord3D& origin_chunk,
                                       std::int64_t& lx_mm, std::int64_t& ly_mm, std::int64_t& lz_mm) noexcept
{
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
