#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace islwe::geometry {

inline constexpr std::int64_t kHeroLodCellMm = 256LL; // Near-field architecture / speleothem HeroLOD (§7.2 #1)

struct CanonicalEdgeKey {
    Vec3Mm lower_endpoint_mm{};
    std::uint8_t axis{0}; // 0 = +X, 1 = +Y, 2 = +Z
    std::uint8_t lod{0};

    [[nodiscard]] constexpr bool operator==(const CanonicalEdgeKey& o) const noexcept {
        return lower_endpoint_mm.x == o.lower_endpoint_mm.x && lower_endpoint_mm.y == o.lower_endpoint_mm.y &&
               lower_endpoint_mm.z == o.lower_endpoint_mm.z && axis == o.axis && lod == o.lod;
    }

    [[nodiscard]] constexpr bool operator<(const CanonicalEdgeKey& o) const noexcept {
        if (axis != o.axis) return axis < o.axis;
        if (lower_endpoint_mm.z != o.lower_endpoint_mm.z) return lower_endpoint_mm.z < o.lower_endpoint_mm.z;
        if (lower_endpoint_mm.y != o.lower_endpoint_mm.y) return lower_endpoint_mm.y < o.lower_endpoint_mm.y;
        if (lower_endpoint_mm.x != o.lower_endpoint_mm.x) return lower_endpoint_mm.x < o.lower_endpoint_mm.x;
        return lod < o.lod;
    }
};

using EdgeParamQ24 = std::uint32_t; // 24-bit fixed-point root parameter in [0, 2^24] (§7.2 #2)

struct HermiteEdgeCrossing {
    CanonicalEdgeKey key{};
    EdgeParamQ24 param_q24{0};
    Vec3Mm pos_mm{};
    double nx{0.0};
    double ny{1.0};
    double nz{0.0};
};

struct QefSolveResult {
    Vec3Mm local_mm{};
    double residual{0.0};
    std::uint8_t rank{0};
    bool clamped{false};
};

struct SurfaceNetVertex {
    float x{}, y{}, z{};                          // Chunk-local meters (origin_mm subtracted)
    float nx{}, ny{}, nz{};                       // Unit outward rock-to-void normal (+grad D, pointing into D > 0)
    float ao{1.0f};                               // Hemispherical SDF ambient occlusion in [0.18, 1.0]
    std::uint16_t mat_id{0};                      // Surface material tag
    float r{0.55f}, g{0.52f}, b{0.48f}, a{0.25f}; // Base RGB + wetness/SSS
};

struct SurfaceNetMesh {
    std::vector<SurfaceNetVertex> vertices;
    std::vector<std::uint32_t> indices;
    ChunkCoord3D chunk{};
    Vec3Mm origin_mm{};
    bool has_origin_mm{false};
    std::uint8_t lod{0};
};

struct SurfaceMaterialSample {
    std::uint16_t mat_id{0};
    float r{0.55f}, g{0.52f}, b{0.48f}, a{0.25f};
};

using SurfaceFieldFn = std::function<float(Vec3Mm global_mm)>;
using SurfaceMaterialFn = std::function<SurfaceMaterialSample(Vec3Mm global_mm, float nx, float ny, float nz)>;
using SurfaceFieldRawFn = float (*)(void* ctx, Vec3Mm global_mm);
using SurfaceMaterialRawFn = SurfaceMaterialSample (*)(void* ctx, Vec3Mm global_mm, float nx, float ny, float nz);
using SurfaceBoxScopeRawFn = void (*)(void* ctx, const AabbMm* box_mm);
using SurfaceBoxCertRawFn = bool (*)(void* ctx, const AabbMm* box_mm, float* certified_val_out);
using SurfaceEvalBlockRawFn = void (*)(void* ctx, Vec3Mm origin_mm, std::int64_t delta_mm, int i0, int i1, int j0,
                                       int j1, int k0, int k1, int corner_stride, float* corners, std::uint8_t* sampled,
                                       std::uint32_t* eval_count_out);
using SurfaceBisectEdgeRawFn = HermiteEdgeCrossing (*)(void* ctx, const CanonicalEdgeKey& key, std::int64_t delta_mm,
                                                       float d0, float d1);

namespace detail {

[[nodiscard]] constexpr Vec3Mm shift_axis_mm(Vec3Mm p, std::uint8_t axis, std::int64_t delta_mm) noexcept {
    if (axis == 0u) return Vec3Mm{p.x + delta_mm, p.y, p.z};
    if (axis == 1u) return Vec3Mm{p.x, p.y + delta_mm, p.z};
    return Vec3Mm{p.x, p.y, p.z + delta_mm};
}

} // namespace detail

template <bool HasEval = true, class EvalFn>
[[nodiscard]] inline HermiteEdgeCrossing bisect_canonical_edge_12_inline(const CanonicalEdgeKey& key,
                                                                         std::int64_t delta_mm, float d0, float d1,
                                                                         EvalFn&& eval_fn) {
    HermiteEdgeCrossing out{};
    out.key = key;
    const std::int64_t safe_delta = std::max<std::int64_t>(2LL, delta_mm);

    EdgeParamQ24 lo_q24 = 0u;
    EdgeParamQ24 hi_q24 = (1u << 24);
    std::int64_t lo_mm = 0LL;
    std::int64_t hi_mm = safe_delta;
    EdgeParamQ24 lo_eval_q24 = 0u;
    EdgeParamQ24 hi_eval_q24 = (1u << 24);
    double d_lo = static_cast<double>(d0);
    double d_hi = static_cast<double>(d1);
    const bool pos0 = (d0 > 0.0f);

    // 12 fixed bisection steps (EdgeParamQ24) (§7.2 #2)
    for (int step = 0; step < 12; ++step) {
        const EdgeParamQ24 mid_q24 = (lo_q24 + hi_q24) >> 1u;
        const std::int64_t off_mm = static_cast<std::int64_t>(
            (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(mid_q24)) >> 24);
        if constexpr (HasEval) {
            if (off_mm > lo_mm && off_mm < hi_mm) {
                const Vec3Mm p_mid = detail::shift_axis_mm(key.lower_endpoint_mm, key.axis, off_mm);
                const double d_mid = static_cast<double>(eval_fn(p_mid));
                if ((d_mid > 0.0) == pos0) {
                    lo_q24 = mid_q24;
                    lo_mm = off_mm;
                    lo_eval_q24 = mid_q24;
                    d_lo = d_mid;
                } else {
                    hi_q24 = mid_q24;
                    hi_mm = off_mm;
                    hi_eval_q24 = mid_q24;
                    d_hi = d_mid;
                }
                continue;
            }
        }
        const EdgeParamQ24 span = std::max<EdgeParamQ24>(1u, hi_eval_q24 - lo_eval_q24);
        const double frac = static_cast<double>(mid_q24 - lo_eval_q24) / static_cast<double>(span);
        const double d_mid = d_lo + (d_hi - d_lo) * frac;
        if ((d_mid > 0.0) == pos0) {
            lo_q24 = mid_q24;
        } else {
            hi_q24 = mid_q24;
        }
    }

    out.param_q24 = (lo_q24 + hi_q24) >> 1u;
    const std::int64_t final_off_mm = static_cast<std::int64_t>(
        (static_cast<std::uint64_t>(safe_delta) * static_cast<std::uint64_t>(out.param_q24) + (1ull << 23)) >> 24);
    out.pos_mm =
        detail::shift_axis_mm(key.lower_endpoint_mm, key.axis, std::clamp<std::int64_t>(final_off_mm, 0LL, safe_delta));

    // Symmetric central-difference outward rock-to-void unit gradient +grad D(p_e) / ||grad D(p_e)||_2 (§7.2 #2)
    if constexpr (HasEval) {
        const std::int64_t h_mm = std::max<std::int64_t>(16LL, safe_delta / 32LL);
        const double gx = static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x + h_mm, out.pos_mm.y, out.pos_mm.z})) -
                          static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x - h_mm, out.pos_mm.y, out.pos_mm.z}));
        const double gy = static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x, out.pos_mm.y + h_mm, out.pos_mm.z})) -
                          static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x, out.pos_mm.y - h_mm, out.pos_mm.z}));
        const double gz = static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z + h_mm})) -
                          static_cast<double>(eval_fn(Vec3Mm{out.pos_mm.x, out.pos_mm.y, out.pos_mm.z - h_mm}));
        const double len = math::fast_sqrt_d(gx * gx + gy * gy + gz * gz);
        if (len > 1e-12) {
            out.nx = gx / len;
            out.ny = gy / len;
            out.nz = gz / len;
            return out;
        }
    }

    const double sgn = pos0 ? -1.0 : 1.0;
    out.nx = (key.axis == 0u) ? sgn : 0.0;
    out.ny = (key.axis == 1u) ? sgn : 0.0;
    out.nz = (key.axis == 2u) ? sgn : 0.0;
    return out;
}

struct SurfaceExtractionStats {
    std::uint32_t multi_component_cells{0};
    std::uint32_t checkerboard_faces{0};
    std::uint32_t saddle_pinch_fans{0};
    std::uint32_t certified_skipped_corners{0};
    std::uint32_t evaluated_corners{0};
};

// 12-Step Fixed-Work Hermite Edge Bisection & Symmetric Central-Difference Outward Gradient (§7.2 #2)
[[nodiscard]] HermiteEdgeCrossing bisect_canonical_edge_12(const CanonicalEdgeKey& key, std::int64_t delta_mm, float d0,
                                                           float d1, const SurfaceFieldFn& field_fn);

// 12-Sweep Jacobi Eigendecomposition Constrained QEF (binary64, Tikhonov lambda = 0.08, integer-mm snap) (§7.2 #3)
[[nodiscard]] QefSolveResult solve_qef_jacobi_12(Vec3Mm cell_origin_mm, std::int64_t delta_mm,
                                                 std::span<const HermiteEdgeCrossing> crossings);

// Arbitrary-resolution 6-Face Haloed Asymptotic-Decider QEF Dual-Feature Extraction (ALG-MESH-DUAL-CONTOUR-v3)
[[nodiscard]] SurfaceNetMesh extract_surface_grid(ChunkCoord3D chunk, Vec3Mm origin_mm, int cells_per_axis,
                                                  std::int64_t delta_mm, std::uint8_t lod_tag,
                                                  const SurfaceFieldFn& field_fn, const SurfaceMaterialFn& mat_fn = {},
                                                  bool emit_lod_skirts = false,
                                                  SurfaceExtractionStats* stats_out = nullptr);

[[nodiscard]] SurfaceNetMesh
extract_surface_grid(ChunkCoord3D chunk, Vec3Mm origin_mm, int cells_per_axis, std::int64_t delta_mm,
                     std::uint8_t lod_tag, SurfaceFieldRawFn field_fn, void* field_ctx,
                     SurfaceMaterialRawFn mat_fn = nullptr, void* mat_ctx = nullptr, bool emit_lod_skirts = false,
                     SurfaceBoxScopeRawFn scope_fn = nullptr, SurfaceBoxCertRawFn cert_fn = nullptr,
                     SurfaceExtractionStats* stats_out = nullptr, SurfaceEvalBlockRawFn eval_block_fn = nullptr,
                     SurfaceBisectEdgeRawFn bisect_edge_fn = nullptr);

// Near-field 256 mm HeroLOD extraction (§7.2 #1)
[[nodiscard]] SurfaceNetMesh
extract_hero_lod_surface(ChunkCoord3D chunk, Vec3Mm region_origin_mm, int cells_per_axis, SurfaceFieldRawFn field_fn,
                         void* field_ctx, SurfaceMaterialRawFn mat_fn = nullptr, void* mat_ctx = nullptr,
                         SurfaceBoxScopeRawFn scope_fn = nullptr, SurfaceBoxCertRawFn cert_fn = nullptr,
                         SurfaceExtractionStats* stats_out = nullptr, SurfaceEvalBlockRawFn eval_block_fn = nullptr,
                         SurfaceBisectEdgeRawFn bisect_edge_fn = nullptr);

[[nodiscard]] SurfaceNetMesh extract_hero_lod_surface(ChunkCoord3D chunk, Vec3Mm region_origin_mm, int cells_per_axis,
                                                      const SurfaceFieldFn& field_fn,
                                                      const SurfaceMaterialFn& mat_fn = {},
                                                      SurfaceExtractionStats* stats_out = nullptr);

// 6-Face Haloed QEF Dual-Feature Surface Extraction for standard 32.768 m Chunks (§7.2)
// Evaluates field_fn(global_mm) in metres (<0 solid rock, 0 surface, >0 open void) on global
// integer millimetre coordinates p_{i,j,k} = chunk_origin_mm + ((i-2)*delta, (j-2)*delta, (k-2)*delta).
// Produces 100% watertight, crack-free 2-manifold meshes across all 6 faces (+-X, +-Y, +-Z) of adjacent chunks.
[[nodiscard]] SurfaceNetMesh
extract_chunk_surface(ChunkCoord3D chunk, Vec3Mm chunk_origin_mm,
                      std::uint8_t lod, // 0 -> N=32 (1024mm), 1 -> N=16 (2048mm), 2 -> N=8 (4096mm)
                      const SurfaceFieldFn& field_fn, const SurfaceMaterialFn& mat_fn = {},
                      SurfaceExtractionStats* stats_out = nullptr);

[[nodiscard]] SurfaceNetMesh
extract_chunk_surface(ChunkCoord3D chunk, Vec3Mm chunk_origin_mm, std::uint8_t lod, SurfaceFieldRawFn field_fn,
                      void* field_ctx, SurfaceMaterialRawFn mat_fn = nullptr, void* mat_ctx = nullptr,
                      SurfaceBoxScopeRawFn scope_fn = nullptr, SurfaceBoxCertRawFn cert_fn = nullptr,
                      SurfaceExtractionStats* stats_out = nullptr, SurfaceEvalBlockRawFn eval_block_fn = nullptr,
                      SurfaceBisectEdgeRawFn bisect_edge_fn = nullptr);

} // namespace islwe::geometry
