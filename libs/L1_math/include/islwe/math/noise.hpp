#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace islwe::math {

struct GradNoise3Sample {
    std::int64_t value_q16{};
    std::int64_t dx_q16{};
    std::int64_t dy_q16{};
    std::int64_t dz_q16{};
};

struct Worley3Sample {
    std::int64_t f1_q16{};          // Nearest feature Euclidean distance in Q16.16 cell units
    std::int64_t f2_minus_f1_q16{}; // Edge distance (F2 - F1) in Q16.16
    std::uint32_t cell_hash{};      // Deterministic winning cell hash
};

// 3D lattice gradient noise + analytical derivative in Q16.16 (§3.6)
[[nodiscard]] GradNoise3Sample grad_noise3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                               std::int64_t wavelength_mm) noexcept;

// Of three of these noises at one place only the values, as what bends a place by them needs
[[nodiscard]] std::array<std::int64_t, 3> grad_noise3_values_q16(const WorldKey& key,
                                                                 const std::array<std::uint32_t, 3>& salts,
                                                                 Vec3Mm pos_mm, std::int64_t wavelength_mm) noexcept;

// 3D lattice value noise in [-65536, +65536]
[[nodiscard]] std::int64_t value_noise3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                            std::int64_t wavelength_mm) noexcept;

// Multi-octave fractal Brownian motion (octaves <= 8) in Q16.16
[[nodiscard]] std::int64_t fbm_gradient_noise3(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                               std::int64_t base_wavelength_mm, int octaves = 4,
                                               std::int64_t persistence_q16 = 32768LL) noexcept;

// 3D Worley cellular field over 3x3x3 neighborhood (§3.6)
[[nodiscard]] Worley3Sample worley3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                        std::int64_t cell_size_mm) noexcept;

namespace detail {

inline constexpr std::array<std::array<std::int64_t, 3>, 12> kGrad12 = {{
    {1, 1, 0},
    {-1, 1, 0},
    {1, -1, 0},
    {-1, -1, 0},
    {1, 0, 1},
    {-1, 0, 1},
    {1, 0, -1},
    {-1, 0, -1},
    {0, 1, 1},
    {0, -1, 1},
    {0, 1, -1},
    {0, -1, -1},
}};

struct alignas(4) Grad12Vec {
    std::int8_t x{};
    std::int8_t y{};
    std::int8_t z{};
    std::int8_t pad{};
};

inline constexpr std::array<Grad12Vec, 12> kGrad12Vec = {{
    {1, 1, 0, 0},
    {-1, 1, 0, 0},
    {1, -1, 0, 0},
    {-1, -1, 0, 0},
    {1, 0, 1, 0},
    {-1, 0, 1, 0},
    {1, 0, -1, 0},
    {-1, 0, -1, 0},
    {0, 1, 1, 0},
    {0, -1, 1, 0},
    {0, 1, -1, 0},
    {0, -1, -1, 0},
}};

constexpr std::int64_t mul_q16_fast(std::int64_t a, std::int64_t b) noexcept {
    return (a * b + 32768LL) >> 16;
}

constexpr std::int64_t lerp_q16_fast(std::int64_t a, std::int64_t b, std::int64_t t_q16) noexcept {
    return a + mul_q16_fast(b - a, t_q16);
}

constexpr std::int64_t fade_q16(std::int64_t u) noexcept {
    const std::int64_t u2 = mul_q16_fast(u, u);
    const std::int64_t u3 = mul_q16_fast(u2, u);
    const std::int64_t inner = mul_q16_fast(u, mul_q16_fast(u, 6LL * kOneQ16) - 15LL * kOneQ16) + 10LL * kOneQ16;
    return mul_q16_fast(u3, inner);
}

constexpr std::int64_t fade_deriv_q16(std::int64_t u) noexcept {
    const std::int64_t um1 = u - kOneQ16;
    const std::int64_t u2 = mul_q16_fast(u, u);
    const std::int64_t um1_2 = mul_q16_fast(um1, um1);
    return 30LL * mul_q16_fast(u2, um1_2);
}

constexpr void fade_and_deriv_q16(std::int64_t u, std::int64_t& s_out, std::int64_t& ds_out) noexcept {
    const std::int64_t u2 = mul_q16_fast(u, u);
    const std::int64_t u3 = mul_q16_fast(u2, u);
    const std::int64_t inner = mul_q16_fast(u, mul_q16_fast(u, 6LL * kOneQ16) - 15LL * kOneQ16) + 10LL * kOneQ16;
    s_out = mul_q16_fast(u3, inner);
    const std::int64_t um1 = u - kOneQ16;
    const std::int64_t um1_2 = mul_q16_fast(um1, um1);
    ds_out = 30LL * mul_q16_fast(u2, um1_2);
}

inline std::array<std::uint32_t, 4> noise_lattice_hash(PhiloxKey pk, std::int64_t ix, std::int64_t iy,
                                                       std::int64_t iz) noexcept {
    const auto ux = static_cast<std::uint64_t>(ix);
    const auto uy = static_cast<std::uint64_t>(iy);
    const auto uz = static_cast<std::uint64_t>(iz);
    const PhiloxCounter ctr{
        static_cast<std::uint32_t>(ux), static_cast<std::uint32_t>(uy), static_cast<std::uint32_t>(uz),
        static_cast<std::uint32_t>((ux >> 32) ^ ((uy >> 32) * 0x85EBCA6Bu) ^ ((uz >> 32) * 0xC2B2AE35u))};
    return philox4x32_10(ctr, pk);
}

inline GradNoise3Sample eval_grad_noise3_corners(const std::array<std::array<std::int64_t, 3>, 8>& g, std::int64_t ux,
                                                 std::int64_t uy, std::int64_t uz) noexcept {
    const std::int64_t sx = fade_q16(ux), dsx = fade_deriv_q16(ux);
    const std::int64_t sy = fade_q16(uy), dsy = fade_deriv_q16(uy);
    const std::int64_t sz = fade_q16(uz), dsz = fade_deriv_q16(uz);

    std::array<std::int64_t, 8> n{};
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const auto uidx = static_cast<std::size_t>((dz << 2) | (dy << 1) | dx);
                const auto& gv = g[uidx];
                const std::int64_t fx = ux - static_cast<std::int64_t>(dx) * kOneQ16;
                const std::int64_t fy = uy - static_cast<std::int64_t>(dy) * kOneQ16;
                const std::int64_t fz = uz - static_cast<std::int64_t>(dz) * kOneQ16;
                n[uidx] = gv[0] * fx + gv[1] * fy + gv[2] * fz;
            }
        }
    }

    const std::int64_t k0 = n[0];
    const std::int64_t k1 = n[1] - n[0];
    const std::int64_t k2 = n[2] - n[0];
    const std::int64_t k3 = n[4] - n[0];
    const std::int64_t k4 = n[0] - n[1] - n[2] + n[3];
    const std::int64_t k5 = n[0] - n[2] - n[4] + n[6];
    const std::int64_t k6 = n[0] - n[1] - n[4] + n[5];
    const std::int64_t k7 = -n[0] + n[1] + n[2] - n[3] + n[4] - n[5] - n[6] + n[7];

    const std::int64_t sxsy = mul_q16_fast(sx, sy);
    const std::int64_t sysz = mul_q16_fast(sy, sz);
    const std::int64_t sxsz = mul_q16_fast(sx, sz);
    const std::int64_t sxsysz = mul_q16_fast(sxsy, sz);

    const std::int64_t val = k0 + mul_q16_fast(k1, sx) + mul_q16_fast(k2, sy) + mul_q16_fast(k3, sz) +
                             mul_q16_fast(k4, sxsy) + mul_q16_fast(k5, sysz) + mul_q16_fast(k6, sxsz) +
                             mul_q16_fast(k7, sxsysz);

    auto trilerp_grad = [&](std::size_t axis) -> std::int64_t {
        const std::int64_t c00 = lerp_q16_fast(g[0][axis] * kOneQ16, g[1][axis] * kOneQ16, sx);
        const std::int64_t c10 = lerp_q16_fast(g[2][axis] * kOneQ16, g[3][axis] * kOneQ16, sx);
        const std::int64_t c01 = lerp_q16_fast(g[4][axis] * kOneQ16, g[5][axis] * kOneQ16, sx);
        const std::int64_t c11 = lerp_q16_fast(g[6][axis] * kOneQ16, g[7][axis] * kOneQ16, sx);
        return lerp_q16_fast(lerp_q16_fast(c00, c10, sy), lerp_q16_fast(c01, c11, sy), sz);
    };

    const std::int64_t dval_dx =
        trilerp_grad(0) + mul_q16_fast(dsx, k1 + mul_q16_fast(k4, sy) + mul_q16_fast(k6, sz) + mul_q16_fast(k7, sysz));
    const std::int64_t dval_dy =
        trilerp_grad(1) + mul_q16_fast(dsy, k2 + mul_q16_fast(k5, sz) + mul_q16_fast(k4, sx) + mul_q16_fast(k7, sxsz));
    const std::int64_t dval_dz =
        trilerp_grad(2) + mul_q16_fast(dsz, k3 + mul_q16_fast(k6, sx) + mul_q16_fast(k5, sy) + mul_q16_fast(k7, sxsy));

    return GradNoise3Sample{val, dval_dx, dval_dy, dval_dz};
}

[[nodiscard]] inline GradNoise3Sample eval_grad_noise3_pre_faded(const Grad12Vec g[8], std::int64_t ux, std::int64_t uy,
                                                                 std::int64_t uz, std::int64_t sx, std::int64_t dsx,
                                                                 std::int64_t sy, std::int64_t dsy, std::int64_t sz,
                                                                 std::int64_t dsz) noexcept {
    const std::int64_t ux1 = ux - kOneQ16;
    const std::int64_t uy1 = uy - kOneQ16;
    const std::int64_t uz1 = uz - kOneQ16;

    const std::int64_t n0 = static_cast<std::int64_t>(g[0].x) * ux + static_cast<std::int64_t>(g[0].y) * uy +
                            static_cast<std::int64_t>(g[0].z) * uz;
    const std::int64_t n1 = static_cast<std::int64_t>(g[1].x) * ux1 + static_cast<std::int64_t>(g[1].y) * uy +
                            static_cast<std::int64_t>(g[1].z) * uz;
    const std::int64_t n2 = static_cast<std::int64_t>(g[2].x) * ux + static_cast<std::int64_t>(g[2].y) * uy1 +
                            static_cast<std::int64_t>(g[2].z) * uz;
    const std::int64_t n3 = static_cast<std::int64_t>(g[3].x) * ux1 + static_cast<std::int64_t>(g[3].y) * uy1 +
                            static_cast<std::int64_t>(g[3].z) * uz;
    const std::int64_t n4 = static_cast<std::int64_t>(g[4].x) * ux + static_cast<std::int64_t>(g[4].y) * uy +
                            static_cast<std::int64_t>(g[4].z) * uz1;
    const std::int64_t n5 = static_cast<std::int64_t>(g[5].x) * ux1 + static_cast<std::int64_t>(g[5].y) * uy +
                            static_cast<std::int64_t>(g[5].z) * uz1;
    const std::int64_t n6 = static_cast<std::int64_t>(g[6].x) * ux + static_cast<std::int64_t>(g[6].y) * uy1 +
                            static_cast<std::int64_t>(g[6].z) * uz1;
    const std::int64_t n7 = static_cast<std::int64_t>(g[7].x) * ux1 + static_cast<std::int64_t>(g[7].y) * uy1 +
                            static_cast<std::int64_t>(g[7].z) * uz1;

    const std::int64_t k0 = n0;
    const std::int64_t k1 = n1 - n0;
    const std::int64_t k2 = n2 - n0;
    const std::int64_t k3 = n4 - n0;
    const std::int64_t k4 = n0 - n1 - n2 + n3;
    const std::int64_t k5 = n0 - n2 - n4 + n6;
    const std::int64_t k6 = n0 - n1 - n4 + n5;
    const std::int64_t k7 = -n0 + n1 + n2 - n3 + n4 - n5 - n6 + n7;

    const std::int64_t sxsy = mul_q16_fast(sx, sy);
    const std::int64_t sysz = mul_q16_fast(sy, sz);
    const std::int64_t sxsz = mul_q16_fast(sx, sz);
    const std::int64_t sxsysz = mul_q16_fast(sxsy, sz);

    const std::int64_t val = k0 + mul_q16_fast(k1, sx) + mul_q16_fast(k2, sy) + mul_q16_fast(k3, sz) +
                             mul_q16_fast(k4, sxsy) + mul_q16_fast(k5, sysz) + mul_q16_fast(k6, sxsz) +
                             mul_q16_fast(k7, sxsysz);

    auto trilerp_grad = [&](std::int8_t g0, std::int8_t g1, std::int8_t g2, std::int8_t g3, std::int8_t g4,
                            std::int8_t g5, std::int8_t g6, std::int8_t g7) -> std::int64_t {
        const std::int64_t c00 = static_cast<std::int64_t>(g0) * kOneQ16 + static_cast<std::int64_t>(g1 - g0) * sx;
        const std::int64_t c10 = static_cast<std::int64_t>(g2) * kOneQ16 + static_cast<std::int64_t>(g3 - g2) * sx;
        const std::int64_t c01 = static_cast<std::int64_t>(g4) * kOneQ16 + static_cast<std::int64_t>(g5 - g4) * sx;
        const std::int64_t c11 = static_cast<std::int64_t>(g6) * kOneQ16 + static_cast<std::int64_t>(g7 - g6) * sx;
        return lerp_q16_fast(lerp_q16_fast(c00, c10, sy), lerp_q16_fast(c01, c11, sy), sz);
    };

    const std::int64_t dval_dx =
        trilerp_grad(g[0].x, g[1].x, g[2].x, g[3].x, g[4].x, g[5].x, g[6].x, g[7].x) +
        mul_q16_fast(dsx, k1 + mul_q16_fast(k4, sy) + mul_q16_fast(k6, sz) + mul_q16_fast(k7, sysz));
    const std::int64_t dval_dy =
        trilerp_grad(g[0].y, g[1].y, g[2].y, g[3].y, g[4].y, g[5].y, g[6].y, g[7].y) +
        mul_q16_fast(dsy, k2 + mul_q16_fast(k5, sz) + mul_q16_fast(k4, sx) + mul_q16_fast(k7, sxsz));
    const std::int64_t dval_dz =
        trilerp_grad(g[0].z, g[1].z, g[2].z, g[3].z, g[4].z, g[5].z, g[6].z, g[7].z) +
        mul_q16_fast(dsz, k3 + mul_q16_fast(k6, sx) + mul_q16_fast(k5, sy) + mul_q16_fast(k7, sxsy));

    return GradNoise3Sample{val, dval_dx, dval_dy, dval_dz};
}

[[nodiscard]] inline GradNoise3Sample eval_grad_noise3_vecs(const Grad12Vec g[8], std::int64_t ux, std::int64_t uy,
                                                            std::int64_t uz) noexcept {
    std::int64_t sx = 0, dsx = 0, sy = 0, dsy = 0, sz = 0, dsz = 0;
    fade_and_deriv_q16(ux, sx, dsx);
    fade_and_deriv_q16(uy, sy, dsy);
    fade_and_deriv_q16(uz, sz, dsz);
    return eval_grad_noise3_pre_faded(g, ux, uy, uz, sx, dsx, sy, dsy, sz, dsz);
}

// Zero-IDIV exact cell + Q16.16 fraction decomposition for rel < span < 2^32 and wave < 65536
inline std::int64_t fast_cell_frac(std::uint64_t rel, std::uint64_t w, std::uint64_t inv32, std::uint64_t inv48,
                                   std::size_t& cell_out) noexcept {
    std::uint64_t q = (rel * inv32) >> 32;
    std::uint64_t r = rel - q * w;
    if (r >= w) {
        r -= w;
        ++q;
    }
    cell_out = static_cast<std::size_t>(q);
    std::uint64_t u = (r * inv48) >> 32;
    if ((u + 1ull) * w <= (r << 16)) {
        ++u;
    }
    return static_cast<std::int64_t>(u);
}

} // namespace detail

// Stack-local per-axis & corner memo for CachedGradNoise3 (0 ULP bit-identical, thread-safe per call stack).
struct GradNoise3AxisMemo {
    std::int64_t last_x, last_y, last_z;
    bool has_x, has_y, has_z, has_cell;
    bool has_yz;
    std::size_t lx, ly, lz;
    std::int64_t ux, sx, dsx;
    std::int64_t uy, sy, dsy;
    std::int64_t uz, sz, dsz;
    std::int64_t sysz;
    std::size_t cell_lx, cell_ly, cell_lz;
    detail::Grad12Vec g[8];
    std::int64_t by[8];

    GradNoise3AxisMemo() noexcept : has_x(false), has_y(false), has_z(false), has_cell(false), has_yz(false) {}
};

// Stack-local 8-corner cell memo for CachedValueNoise3 (0 ULP bit-identical).
struct ValueNoise3CellMemo {
    bool has_cell;
    std::size_t lx, ly, lz;
    std::int64_t c[8];

    ValueNoise3CellMemo() noexcept : has_cell(false) {}
};

namespace detail {

struct GradNoise3ValOnlyState {
    std::int64_t val{};
    std::int64_t k1{}, k2{}, k3{}, k4{}, k5{}, k6{}, k7{};
    std::int64_t sxsy{}, sxsz{};
    bool from_memo{false};
    GradNoise3Sample full_fallback{};
};

[[nodiscard]] ISLWE_FORCEINLINE GradNoise3ValOnlyState
eval_grad_noise3_val_only_memo(GradNoise3AxisMemo& memo) noexcept {
    if (!memo.has_yz) {
        const std::int64_t uy0 = memo.uy;
        const std::int64_t uy1 = memo.uy - kOneQ16;
        const std::int64_t uz0 = memo.uz;
        const std::int64_t uz1 = memo.uz - kOneQ16;
        memo.by[0] = static_cast<std::int64_t>(memo.g[0].y) * uy0 + static_cast<std::int64_t>(memo.g[0].z) * uz0;
        memo.by[1] = static_cast<std::int64_t>(memo.g[1].y) * uy0 + static_cast<std::int64_t>(memo.g[1].z) * uz0;
        memo.by[2] = static_cast<std::int64_t>(memo.g[2].y) * uy1 + static_cast<std::int64_t>(memo.g[2].z) * uz0;
        memo.by[3] = static_cast<std::int64_t>(memo.g[3].y) * uy1 + static_cast<std::int64_t>(memo.g[3].z) * uz0;
        memo.by[4] = static_cast<std::int64_t>(memo.g[4].y) * uy0 + static_cast<std::int64_t>(memo.g[4].z) * uz1;
        memo.by[5] = static_cast<std::int64_t>(memo.g[5].y) * uy0 + static_cast<std::int64_t>(memo.g[5].z) * uz1;
        memo.by[6] = static_cast<std::int64_t>(memo.g[6].y) * uy1 + static_cast<std::int64_t>(memo.g[6].z) * uz1;
        memo.by[7] = static_cast<std::int64_t>(memo.g[7].y) * uy1 + static_cast<std::int64_t>(memo.g[7].z) * uz1;
        memo.sysz = mul_q16_fast(memo.sy, memo.sz);
        memo.has_yz = true;
    }

    const std::int64_t ux = memo.ux;
    const std::int64_t ux1 = ux - kOneQ16;
    const std::int64_t n0 = static_cast<std::int64_t>(memo.g[0].x) * ux + memo.by[0];
    const std::int64_t n1 = static_cast<std::int64_t>(memo.g[1].x) * ux1 + memo.by[1];
    const std::int64_t n2 = static_cast<std::int64_t>(memo.g[2].x) * ux + memo.by[2];
    const std::int64_t n3 = static_cast<std::int64_t>(memo.g[3].x) * ux1 + memo.by[3];
    const std::int64_t n4 = static_cast<std::int64_t>(memo.g[4].x) * ux + memo.by[4];
    const std::int64_t n5 = static_cast<std::int64_t>(memo.g[5].x) * ux1 + memo.by[5];
    const std::int64_t n6 = static_cast<std::int64_t>(memo.g[6].x) * ux + memo.by[6];
    const std::int64_t n7 = static_cast<std::int64_t>(memo.g[7].x) * ux1 + memo.by[7];

    const std::int64_t sx = memo.sx;
    const std::int64_t sy = memo.sy;
    const std::int64_t sz = memo.sz;
    GradNoise3ValOnlyState st{};
    st.from_memo = true;
    st.k1 = n1 - n0;
    st.k2 = n2 - n0;
    st.k3 = n4 - n0;
    st.k4 = n0 - n1 - n2 + n3;
    st.k5 = n0 - n2 - n4 + n6;
    st.k6 = n0 - n1 - n4 + n5;
    st.k7 = -n0 + n1 + n2 - n3 + n4 - n5 - n6 + n7;

    st.sxsy = mul_q16_fast(sx, sy);
    st.sxsz = mul_q16_fast(sx, sz);
    const std::int64_t sxsysz = mul_q16_fast(st.sxsy, sz);

    st.val = n0 + mul_q16_fast(st.k1, sx) + mul_q16_fast(st.k2, sy) + mul_q16_fast(st.k3, sz) +
             mul_q16_fast(st.k4, st.sxsy) + mul_q16_fast(st.k5, memo.sysz) + mul_q16_fast(st.k6, st.sxsz) +
             mul_q16_fast(st.k7, sxsysz);
    return st;
}

[[nodiscard]] ISLWE_FORCEINLINE GradNoise3Sample complete_grad_noise3_memo(const GradNoise3AxisMemo& memo,
                                                                           const GradNoise3ValOnlyState& st) noexcept {
    if (!st.from_memo) return st.full_fallback;
    const std::int64_t sx = memo.sx;
    const std::int64_t sy = memo.sy;
    const std::int64_t sz = memo.sz;
    auto trilerp_grad = [&](std::int8_t g0, std::int8_t g1, std::int8_t g2, std::int8_t g3, std::int8_t g4,
                            std::int8_t g5, std::int8_t g6, std::int8_t g7) noexcept -> std::int64_t {
        const std::int64_t c00 = static_cast<std::int64_t>(g0) * kOneQ16 + static_cast<std::int64_t>(g1 - g0) * sx;
        const std::int64_t c10 = static_cast<std::int64_t>(g2) * kOneQ16 + static_cast<std::int64_t>(g3 - g2) * sx;
        const std::int64_t c01 = static_cast<std::int64_t>(g4) * kOneQ16 + static_cast<std::int64_t>(g5 - g4) * sx;
        const std::int64_t c11 = static_cast<std::int64_t>(g6) * kOneQ16 + static_cast<std::int64_t>(g7 - g6) * sx;
        return lerp_q16_fast(lerp_q16_fast(c00, c10, sy), lerp_q16_fast(c01, c11, sy), sz);
    };
    const std::int64_t dval_dx = trilerp_grad(memo.g[0].x, memo.g[1].x, memo.g[2].x, memo.g[3].x, memo.g[4].x,
                                              memo.g[5].x, memo.g[6].x, memo.g[7].x) +
                                 mul_q16_fast(memo.dsx, st.k1 + mul_q16_fast(st.k4, sy) + mul_q16_fast(st.k6, sz) +
                                                            mul_q16_fast(st.k7, memo.sysz));
    const std::int64_t dval_dy = trilerp_grad(memo.g[0].y, memo.g[1].y, memo.g[2].y, memo.g[3].y, memo.g[4].y,
                                              memo.g[5].y, memo.g[6].y, memo.g[7].y) +
                                 mul_q16_fast(memo.dsy, st.k2 + mul_q16_fast(st.k5, sz) + mul_q16_fast(st.k4, sx) +
                                                            mul_q16_fast(st.k7, st.sxsz));
    const std::int64_t dval_dz = trilerp_grad(memo.g[0].z, memo.g[1].z, memo.g[2].z, memo.g[3].z, memo.g[4].z,
                                              memo.g[5].z, memo.g[6].z, memo.g[7].z) +
                                 mul_q16_fast(memo.dsz, st.k3 + mul_q16_fast(st.k6, sx) + mul_q16_fast(st.k5, sy) +
                                                            mul_q16_fast(st.k7, st.sxsy));
    return GradNoise3Sample{st.val, dval_dx, dval_dy, dval_dz};
}

[[nodiscard]] ISLWE_FORCEINLINE GradNoise3Sample eval_grad_noise3_memo(GradNoise3AxisMemo& memo) noexcept {
    if (!memo.has_yz) {
        const std::int64_t uy0 = memo.uy;
        const std::int64_t uy1 = memo.uy - kOneQ16;
        const std::int64_t uz0 = memo.uz;
        const std::int64_t uz1 = memo.uz - kOneQ16;
        memo.by[0] = static_cast<std::int64_t>(memo.g[0].y) * uy0 + static_cast<std::int64_t>(memo.g[0].z) * uz0;
        memo.by[1] = static_cast<std::int64_t>(memo.g[1].y) * uy0 + static_cast<std::int64_t>(memo.g[1].z) * uz0;
        memo.by[2] = static_cast<std::int64_t>(memo.g[2].y) * uy1 + static_cast<std::int64_t>(memo.g[2].z) * uz0;
        memo.by[3] = static_cast<std::int64_t>(memo.g[3].y) * uy1 + static_cast<std::int64_t>(memo.g[3].z) * uz0;
        memo.by[4] = static_cast<std::int64_t>(memo.g[4].y) * uy0 + static_cast<std::int64_t>(memo.g[4].z) * uz1;
        memo.by[5] = static_cast<std::int64_t>(memo.g[5].y) * uy0 + static_cast<std::int64_t>(memo.g[5].z) * uz1;
        memo.by[6] = static_cast<std::int64_t>(memo.g[6].y) * uy1 + static_cast<std::int64_t>(memo.g[6].z) * uz1;
        memo.by[7] = static_cast<std::int64_t>(memo.g[7].y) * uy1 + static_cast<std::int64_t>(memo.g[7].z) * uz1;
        memo.sysz = mul_q16_fast(memo.sy, memo.sz);
        memo.has_yz = true;
    }

    const std::int64_t ux = memo.ux;
    const std::int64_t ux1 = ux - kOneQ16;
    const std::int64_t n0 = static_cast<std::int64_t>(memo.g[0].x) * ux + memo.by[0];
    const std::int64_t n1 = static_cast<std::int64_t>(memo.g[1].x) * ux1 + memo.by[1];
    const std::int64_t n2 = static_cast<std::int64_t>(memo.g[2].x) * ux + memo.by[2];
    const std::int64_t n3 = static_cast<std::int64_t>(memo.g[3].x) * ux1 + memo.by[3];
    const std::int64_t n4 = static_cast<std::int64_t>(memo.g[4].x) * ux + memo.by[4];
    const std::int64_t n5 = static_cast<std::int64_t>(memo.g[5].x) * ux1 + memo.by[5];
    const std::int64_t n6 = static_cast<std::int64_t>(memo.g[6].x) * ux + memo.by[6];
    const std::int64_t n7 = static_cast<std::int64_t>(memo.g[7].x) * ux1 + memo.by[7];

    const std::int64_t sx = memo.sx;
    const std::int64_t sy = memo.sy;
    const std::int64_t sz = memo.sz;
    const std::int64_t k0 = n0;
    const std::int64_t k1 = n1 - n0;
    const std::int64_t k2 = n2 - n0;
    const std::int64_t k3 = n4 - n0;
    const std::int64_t k4 = n0 - n1 - n2 + n3;
    const std::int64_t k5 = n0 - n2 - n4 + n6;
    const std::int64_t k6 = n0 - n1 - n4 + n5;
    const std::int64_t k7 = -n0 + n1 + n2 - n3 + n4 - n5 - n6 + n7;

    const std::int64_t sxsy = mul_q16_fast(sx, sy);
    const std::int64_t sysz = memo.sysz;
    const std::int64_t sxsz = mul_q16_fast(sx, sz);
    const std::int64_t sxsysz = mul_q16_fast(sxsy, sz);

    const std::int64_t val = k0 + mul_q16_fast(k1, sx) + mul_q16_fast(k2, sy) + mul_q16_fast(k3, sz) +
                             mul_q16_fast(k4, sxsy) + mul_q16_fast(k5, sysz) + mul_q16_fast(k6, sxsz) +
                             mul_q16_fast(k7, sxsysz);

    auto trilerp_grad = [&](std::int8_t g0, std::int8_t g1, std::int8_t g2, std::int8_t g3, std::int8_t g4,
                            std::int8_t g5, std::int8_t g6, std::int8_t g7) noexcept -> std::int64_t {
        const std::int64_t c00 = static_cast<std::int64_t>(g0) * kOneQ16 + static_cast<std::int64_t>(g1 - g0) * sx;
        const std::int64_t c10 = static_cast<std::int64_t>(g2) * kOneQ16 + static_cast<std::int64_t>(g3 - g2) * sx;
        const std::int64_t c01 = static_cast<std::int64_t>(g4) * kOneQ16 + static_cast<std::int64_t>(g5 - g4) * sx;
        const std::int64_t c11 = static_cast<std::int64_t>(g6) * kOneQ16 + static_cast<std::int64_t>(g7 - g6) * sx;
        return lerp_q16_fast(lerp_q16_fast(c00, c10, sy), lerp_q16_fast(c01, c11, sy), sz);
    };

    const std::int64_t dval_dx =
        trilerp_grad(memo.g[0].x, memo.g[1].x, memo.g[2].x, memo.g[3].x, memo.g[4].x, memo.g[5].x, memo.g[6].x,
                     memo.g[7].x) +
        mul_q16_fast(memo.dsx, k1 + mul_q16_fast(k4, sy) + mul_q16_fast(k6, sz) + mul_q16_fast(k7, sysz));
    const std::int64_t dval_dy =
        trilerp_grad(memo.g[0].y, memo.g[1].y, memo.g[2].y, memo.g[3].y, memo.g[4].y, memo.g[5].y, memo.g[6].y,
                     memo.g[7].y) +
        mul_q16_fast(memo.dsy, k2 + mul_q16_fast(k5, sz) + mul_q16_fast(k4, sx) + mul_q16_fast(k7, sxsz));
    const std::int64_t dval_dz =
        trilerp_grad(memo.g[0].z, memo.g[1].z, memo.g[2].z, memo.g[3].z, memo.g[4].z, memo.g[5].z, memo.g[6].z,
                     memo.g[7].z) +
        mul_q16_fast(memo.dsz, k3 + mul_q16_fast(k6, sx) + mul_q16_fast(k5, sy) + mul_q16_fast(k7, sxsy));

    return GradNoise3Sample{val, dval_dx, dval_dy, dval_dz};
}

} // namespace detail

// Bit-identical domain-cached lattice evaluators (0 ULP identical to grad_noise3_q16 / value_noise3_q16)
struct CachedGradNoise3 {
    WorldKey key{};
    std::uint32_t salt{0};
    std::int64_t wavelength_mm{1};
    PhiloxKey pk{};
    bool is_lazy{false};
    std::int64_t ix0{0};
    std::int64_t iy0{0};
    std::int64_t iz0{0};
    std::int64_t base_x_mm{0};
    std::int64_t base_y_mm{0};
    std::int64_t base_z_mm{0};
    std::uint64_t span_x_mm{0};
    std::uint64_t span_y_mm{0};
    std::uint64_t span_z_mm{0};
    std::uint64_t inv_wave_q32{0};
    std::uint64_t inv_wave_q48{0};
    int nx{0};
    int ny{0};
    int nz{0};
    std::vector<detail::Grad12Vec> grad_vec;

    void build(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm);
    void init_lazy(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm);

    [[nodiscard]] inline GradNoise3Sample sample(Vec3Mm pos_mm) const noexcept {
        if (wavelength_mm <= 0) return {};
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (grad_vec.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t ux = detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx);
        const std::int64_t uy = detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly);
        const std::int64_t uz = detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz);

        const auto sy_stride = static_cast<std::size_t>(nx);
        const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
        const detail::Grad12Vec* base = grad_vec.data() + lz * sz_stride + ly * sy_stride + lx;

        const detail::Grad12Vec g[8] = {base[0],
                                        base[1],
                                        base[sy_stride],
                                        base[sy_stride + 1u],
                                        base[sz_stride],
                                        base[sz_stride + 1u],
                                        base[sz_stride + sy_stride],
                                        base[sz_stride + sy_stride + 1u]};

        return detail::eval_grad_noise3_vecs(g, ux, uy, uz);
    }

    [[nodiscard]] inline detail::GradNoise3ValOnlyState sample_val_only_memo(Vec3Mm pos_mm,
                                                                             GradNoise3AxisMemo& memo) const noexcept {
        if (wavelength_mm <= 0) return {};
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (grad_vec.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            detail::GradNoise3ValOnlyState fb{};
            fb.full_fallback = grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
            fb.val = fb.full_fallback.value_q16;
            return fb;
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        if (!memo.has_x || pos_mm.x != memo.last_x) {
            memo.has_x = true;
            memo.last_x = pos_mm.x;
            memo.ux = detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, memo.lx);
            detail::fade_and_deriv_q16(memo.ux, memo.sx, memo.dsx);
        }
        if (!memo.has_y || pos_mm.y != memo.last_y) {
            memo.has_y = true;
            memo.last_y = pos_mm.y;
            memo.uy = detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, memo.ly);
            detail::fade_and_deriv_q16(memo.uy, memo.sy, memo.dsy);
            memo.has_yz = false;
        }
        if (!memo.has_z || pos_mm.z != memo.last_z) {
            memo.has_z = true;
            memo.last_z = pos_mm.z;
            memo.uz = detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, memo.lz);
            detail::fade_and_deriv_q16(memo.uz, memo.sz, memo.dsz);
            memo.has_yz = false;
        }
        if (!memo.has_cell || memo.lx != memo.cell_lx || memo.ly != memo.cell_ly || memo.lz != memo.cell_lz) {
            memo.has_cell = true;
            memo.cell_lx = memo.lx;
            memo.cell_ly = memo.ly;
            memo.cell_lz = memo.lz;
            memo.has_yz = false;
            const auto sy_stride = static_cast<std::size_t>(nx);
            const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
            const detail::Grad12Vec* base = grad_vec.data() + memo.lz * sz_stride + memo.ly * sy_stride + memo.lx;
            memo.g[0] = base[0];
            memo.g[1] = base[1];
            memo.g[2] = base[sy_stride];
            memo.g[3] = base[sy_stride + 1u];
            memo.g[4] = base[sz_stride];
            memo.g[5] = base[sz_stride + 1u];
            memo.g[6] = base[sz_stride + sy_stride];
            memo.g[7] = base[sz_stride + sy_stride + 1u];
        }
        return detail::eval_grad_noise3_val_only_memo(memo);
    }

    [[nodiscard]] inline GradNoise3Sample sample_memo(Vec3Mm pos_mm, GradNoise3AxisMemo& memo) const noexcept {
        if (wavelength_mm <= 0) return {};
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (grad_vec.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        if (!memo.has_x || pos_mm.x != memo.last_x) {
            memo.has_x = true;
            memo.last_x = pos_mm.x;
            memo.ux = detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, memo.lx);
            detail::fade_and_deriv_q16(memo.ux, memo.sx, memo.dsx);
        }
        if (!memo.has_y || pos_mm.y != memo.last_y) {
            memo.has_y = true;
            memo.last_y = pos_mm.y;
            memo.uy = detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, memo.ly);
            detail::fade_and_deriv_q16(memo.uy, memo.sy, memo.dsy);
            memo.has_yz = false;
        }
        if (!memo.has_z || pos_mm.z != memo.last_z) {
            memo.has_z = true;
            memo.last_z = pos_mm.z;
            memo.uz = detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, memo.lz);
            detail::fade_and_deriv_q16(memo.uz, memo.sz, memo.dsz);
            memo.has_yz = false;
        }
        if (!memo.has_cell || memo.lx != memo.cell_lx || memo.ly != memo.cell_ly || memo.lz != memo.cell_lz) {
            memo.has_cell = true;
            memo.cell_lx = memo.lx;
            memo.cell_ly = memo.ly;
            memo.cell_lz = memo.lz;
            memo.has_yz = false;
            const auto sy_stride = static_cast<std::size_t>(nx);
            const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
            const detail::Grad12Vec* base = grad_vec.data() + memo.lz * sz_stride + memo.ly * sy_stride + memo.lx;
            memo.g[0] = base[0];
            memo.g[1] = base[1];
            memo.g[2] = base[sy_stride];
            memo.g[3] = base[sy_stride + 1u];
            memo.g[4] = base[sz_stride];
            memo.g[5] = base[sz_stride + 1u];
            memo.g[6] = base[sz_stride + sy_stride];
            memo.g[7] = base[sz_stride + sy_stride + 1u];
        }
        return detail::eval_grad_noise3_memo(memo);
    }

    [[nodiscard]] inline GradNoise3Sample sample_lazy_memo(Vec3Mm pos_mm, GradNoise3AxisMemo& memo) noexcept {
        if (wavelength_mm <= 0) return {};
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (grad_vec.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        if (!memo.has_x || pos_mm.x != memo.last_x) {
            memo.has_x = true;
            memo.last_x = pos_mm.x;
            memo.ux = detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, memo.lx);
            detail::fade_and_deriv_q16(memo.ux, memo.sx, memo.dsx);
        }
        if (!memo.has_y || pos_mm.y != memo.last_y) {
            memo.has_y = true;
            memo.last_y = pos_mm.y;
            memo.uy = detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, memo.ly);
            detail::fade_and_deriv_q16(memo.uy, memo.sy, memo.dsy);
            memo.has_yz = false;
        }
        if (!memo.has_z || pos_mm.z != memo.last_z) {
            memo.has_z = true;
            memo.last_z = pos_mm.z;
            memo.uz = detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, memo.lz);
            detail::fade_and_deriv_q16(memo.uz, memo.sz, memo.dsz);
            memo.has_yz = false;
        }
        if (!memo.has_cell || memo.lx != memo.cell_lx || memo.ly != memo.cell_ly || memo.lz != memo.cell_lz) {
            memo.has_cell = true;
            memo.cell_lx = memo.lx;
            memo.cell_ly = memo.ly;
            memo.cell_lz = memo.lz;
            memo.has_yz = false;
            const auto sy_stride = static_cast<std::size_t>(nx);
            const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
            detail::Grad12Vec* base = grad_vec.data() + memo.lz * sz_stride + memo.ly * sy_stride + memo.lx;
            const std::int64_t gx0 = ix0 + static_cast<std::int64_t>(memo.lx);
            const std::int64_t gy0 = iy0 + static_cast<std::int64_t>(memo.ly);
            const std::int64_t gz0 = iz0 + static_cast<std::int64_t>(memo.lz);
            auto fetch = [&](std::size_t off, std::int64_t dx, std::int64_t dy,
                             std::int64_t dz) noexcept -> detail::Grad12Vec {
                detail::Grad12Vec v = base[off];
                if (v.pad != 0) {
                    const auto h = detail::noise_lattice_hash(pk, gx0 + dx, gy0 + dy, gz0 + dz);
                    v = detail::kGrad12Vec[h[0] % 12u];
                    base[off] = v;
                }
                return v;
            };
            memo.g[0] = fetch(0u, 0, 0, 0);
            memo.g[1] = fetch(1u, 1, 0, 0);
            memo.g[2] = fetch(sy_stride, 0, 1, 0);
            memo.g[3] = fetch(sy_stride + 1u, 1, 1, 0);
            memo.g[4] = fetch(sz_stride, 0, 0, 1);
            memo.g[5] = fetch(sz_stride + 1u, 1, 0, 1);
            memo.g[6] = fetch(sz_stride + sy_stride, 0, 1, 1);
            memo.g[7] = fetch(sz_stride + sy_stride + 1u, 1, 1, 1);
        }
        return detail::eval_grad_noise3_memo(memo);
    }
};

struct CachedValueNoise3 {
    WorldKey key{};
    std::uint32_t salt{0};
    std::int64_t wavelength_mm{1};
    PhiloxKey pk{};
    std::int64_t ix0{0};
    std::int64_t iy0{0};
    std::int64_t iz0{0};
    std::int64_t base_x_mm{0};
    std::int64_t base_y_mm{0};
    std::int64_t base_z_mm{0};
    std::uint64_t span_x_mm{0};
    std::uint64_t span_y_mm{0};
    std::uint64_t span_z_mm{0};
    std::uint64_t inv_wave_q32{0};
    std::uint64_t inv_wave_q48{0};
    int nx{0};
    int ny{0};
    int nz{0};
    std::vector<std::int32_t> corner_q16;

    void build(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm);
    void init_lazy(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm);

    [[nodiscard]] inline std::int64_t sample(Vec3Mm pos_mm) const noexcept {
        if (wavelength_mm <= 0) return 0;
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (corner_q16.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return value_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t sx = detail::fade_q16(detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx));
        const std::int64_t sy = detail::fade_q16(detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly));
        const std::int64_t sz = detail::fade_q16(detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz));

        const auto sy_stride = static_cast<std::size_t>(nx);
        const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
        const std::int32_t* base = corner_q16.data() + lz * sz_stride + ly * sy_stride + lx;

        const std::int64_t x00 = detail::lerp_q16_fast(base[0], base[1], sx);
        const std::int64_t x10 = detail::lerp_q16_fast(base[sy_stride], base[sy_stride + 1u], sx);
        const std::int64_t x01 = detail::lerp_q16_fast(base[sz_stride], base[sz_stride + 1u], sx);
        const std::int64_t x11 =
            detail::lerp_q16_fast(base[sz_stride + sy_stride], base[sz_stride + sy_stride + 1u], sx);
        return detail::lerp_q16_fast(detail::lerp_q16_fast(x00, x10, sy), detail::lerp_q16_fast(x01, x11, sy), sz);
    }

    [[nodiscard]] inline std::int64_t sample_lazy(Vec3Mm pos_mm) noexcept {
        if (wavelength_mm <= 0) return 0;
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (corner_q16.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return value_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t sx = detail::fade_q16(detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx));
        const std::int64_t sy = detail::fade_q16(detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly));
        const std::int64_t sz = detail::fade_q16(detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz));

        const auto sy_stride = static_cast<std::size_t>(nx);
        const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
        std::int32_t* base = corner_q16.data() + lz * sz_stride + ly * sy_stride + lx;
        const std::int64_t gx0 = ix0 + static_cast<std::int64_t>(lx);
        const std::int64_t gy0 = iy0 + static_cast<std::int64_t>(ly);
        const std::int64_t gz0 = iz0 + static_cast<std::int64_t>(lz);
        auto fetch = [&](std::size_t off, std::int64_t dx, std::int64_t dy, std::int64_t dz) noexcept -> std::int64_t {
            std::int32_t v = base[off];
            if (v == std::numeric_limits<std::int32_t>::min()) {
                const auto h = detail::noise_lattice_hash(pk, gx0 + dx, gy0 + dy, gz0 + dz);
                const std::int64_t nv =
                    std::clamp<std::int64_t>(static_cast<std::int64_t>(h[0] >> 15) - kOneQ16, -kOneQ16, kOneQ16);
                v = static_cast<std::int32_t>(nv);
                base[off] = v;
            }
            return static_cast<std::int64_t>(v);
        };

        const std::int64_t x00 = detail::lerp_q16_fast(fetch(0u, 0, 0, 0), fetch(1u, 1, 0, 0), sx);
        const std::int64_t x10 = detail::lerp_q16_fast(fetch(sy_stride, 0, 1, 0), fetch(sy_stride + 1u, 1, 1, 0), sx);
        const std::int64_t x01 = detail::lerp_q16_fast(fetch(sz_stride, 0, 0, 1), fetch(sz_stride + 1u, 1, 0, 1), sx);
        const std::int64_t x11 = detail::lerp_q16_fast(fetch(sz_stride + sy_stride, 0, 1, 1),
                                                       fetch(sz_stride + sy_stride + 1u, 1, 1, 1), sx);
        return detail::lerp_q16_fast(detail::lerp_q16_fast(x00, x10, sy), detail::lerp_q16_fast(x01, x11, sy), sz);
    }

    [[nodiscard]] inline std::int64_t sample_memo(Vec3Mm pos_mm, ValueNoise3CellMemo& memo) const noexcept {
        if (wavelength_mm <= 0) return 0;
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (corner_q16.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return value_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t sx = detail::fade_q16(detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx));
        const std::int64_t sy = detail::fade_q16(detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly));
        const std::int64_t sz = detail::fade_q16(detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz));
        if (!memo.has_cell || lx != memo.lx || ly != memo.ly || lz != memo.lz) {
            memo.has_cell = true;
            memo.lx = lx;
            memo.ly = ly;
            memo.lz = lz;
            const auto sy_stride = static_cast<std::size_t>(nx);
            const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
            const std::int32_t* base = corner_q16.data() + lz * sz_stride + ly * sy_stride + lx;
            memo.c[0] = base[0];
            memo.c[1] = base[1];
            memo.c[2] = base[sy_stride];
            memo.c[3] = base[sy_stride + 1u];
            memo.c[4] = base[sz_stride];
            memo.c[5] = base[sz_stride + 1u];
            memo.c[6] = base[sz_stride + sy_stride];
            memo.c[7] = base[sz_stride + sy_stride + 1u];
        }
        const std::int64_t x00 = detail::lerp_q16_fast(memo.c[0], memo.c[1], sx);
        const std::int64_t x10 = detail::lerp_q16_fast(memo.c[2], memo.c[3], sx);
        const std::int64_t x01 = detail::lerp_q16_fast(memo.c[4], memo.c[5], sx);
        const std::int64_t x11 = detail::lerp_q16_fast(memo.c[6], memo.c[7], sx);
        return detail::lerp_q16_fast(detail::lerp_q16_fast(x00, x10, sy), detail::lerp_q16_fast(x01, x11, sy), sz);
    }

    [[nodiscard]] inline std::int64_t sample_lazy_memo(Vec3Mm pos_mm, ValueNoise3CellMemo& memo) noexcept {
        if (wavelength_mm <= 0) return 0;
        const auto rx = static_cast<std::uint64_t>(pos_mm.x) - static_cast<std::uint64_t>(base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y) - static_cast<std::uint64_t>(base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z) - static_cast<std::uint64_t>(base_z_mm);
        if (corner_q16.empty() || inv_wave_q48 == 0ull || rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return value_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t sx = detail::fade_q16(detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx));
        const std::int64_t sy = detail::fade_q16(detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly));
        const std::int64_t sz = detail::fade_q16(detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz));
        if (!memo.has_cell || lx != memo.lx || ly != memo.ly || lz != memo.lz) {
            memo.has_cell = true;
            memo.lx = lx;
            memo.ly = ly;
            memo.lz = lz;
            const auto sy_stride = static_cast<std::size_t>(nx);
            const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
            std::int32_t* base = corner_q16.data() + lz * sz_stride + ly * sy_stride + lx;
            const std::int64_t gx0 = ix0 + static_cast<std::int64_t>(lx);
            const std::int64_t gy0 = iy0 + static_cast<std::int64_t>(ly);
            const std::int64_t gz0 = iz0 + static_cast<std::int64_t>(lz);
            auto fetch = [&](std::size_t off, std::int64_t dx, std::int64_t dy,
                             std::int64_t dz) noexcept -> std::int64_t {
                std::int32_t v = base[off];
                if (v == std::numeric_limits<std::int32_t>::min()) {
                    const auto h = detail::noise_lattice_hash(pk, gx0 + dx, gy0 + dy, gz0 + dz);
                    const std::int64_t nv =
                        std::clamp<std::int64_t>(static_cast<std::int64_t>(h[0] >> 15) - kOneQ16, -kOneQ16, kOneQ16);
                    v = static_cast<std::int32_t>(nv);
                    base[off] = v;
                }
                return static_cast<std::int64_t>(v);
            };
            memo.c[0] = fetch(0u, 0, 0, 0);
            memo.c[1] = fetch(1u, 1, 0, 0);
            memo.c[2] = fetch(sy_stride, 0, 1, 0);
            memo.c[3] = fetch(sy_stride + 1u, 1, 1, 0);
            memo.c[4] = fetch(sz_stride, 0, 0, 1);
            memo.c[5] = fetch(sz_stride + 1u, 1, 0, 1);
            memo.c[6] = fetch(sz_stride + sy_stride, 0, 1, 1);
            memo.c[7] = fetch(sz_stride + sy_stride + 1u, 1, 1, 1);
        }
        const std::int64_t x00 = detail::lerp_q16_fast(memo.c[0], memo.c[1], sx);
        const std::int64_t x10 = detail::lerp_q16_fast(memo.c[2], memo.c[3], sx);
        const std::int64_t x01 = detail::lerp_q16_fast(memo.c[4], memo.c[5], sx);
        const std::int64_t x11 = detail::lerp_q16_fast(memo.c[6], memo.c[7], sx);
        return detail::lerp_q16_fast(detail::lerp_q16_fast(x00, x10, sy), detail::lerp_q16_fast(x01, x11, sy), sz);
    }
};

} // namespace islwe::math
