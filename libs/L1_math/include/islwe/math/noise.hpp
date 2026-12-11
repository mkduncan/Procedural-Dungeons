#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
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

// Bit-identical domain-cached lattice evaluators (0 ULP identical to grad_noise3_q16 / value_noise3_q16)
struct CachedGradNoise3 {
    WorldKey key{};
    std::uint32_t salt{0};
    std::int64_t wavelength_mm{1};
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
    std::vector<std::uint8_t> grad_idx;

    void build(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm);

    [[nodiscard]] inline GradNoise3Sample sample(Vec3Mm pos_mm) const noexcept {
        if (wavelength_mm <= 0) return {};
        if (grad_idx.empty() || inv_wave_q48 == 0ull || pos_mm.x < base_x_mm || pos_mm.y < base_y_mm ||
            pos_mm.z < base_z_mm) {
            return grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto rx = static_cast<std::uint64_t>(pos_mm.x - base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y - base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z - base_z_mm);
        if (rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
            return grad_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto w = static_cast<std::uint64_t>(wavelength_mm);
        std::size_t lx = 0, ly = 0, lz = 0;
        const std::int64_t ux = detail::fast_cell_frac(rx, w, inv_wave_q32, inv_wave_q48, lx);
        const std::int64_t uy = detail::fast_cell_frac(ry, w, inv_wave_q32, inv_wave_q48, ly);
        const std::int64_t uz = detail::fast_cell_frac(rz, w, inv_wave_q32, inv_wave_q48, lz);

        const auto sy_stride = static_cast<std::size_t>(nx);
        const auto sz_stride = sy_stride * static_cast<std::size_t>(ny);
        const std::uint8_t* base = grad_idx.data() + lz * sz_stride + ly * sy_stride + lx;

        std::array<std::array<std::int64_t, 3>, 8> g{};
        g[0] = detail::kGrad12[base[0]];
        g[1] = detail::kGrad12[base[1]];
        g[2] = detail::kGrad12[base[sy_stride]];
        g[3] = detail::kGrad12[base[sy_stride + 1u]];
        g[4] = detail::kGrad12[base[sz_stride]];
        g[5] = detail::kGrad12[base[sz_stride + 1u]];
        g[6] = detail::kGrad12[base[sz_stride + sy_stride]];
        g[7] = detail::kGrad12[base[sz_stride + sy_stride + 1u]];

        return detail::eval_grad_noise3_corners(g, ux, uy, uz);
    }
};

struct CachedValueNoise3 {
    WorldKey key{};
    std::uint32_t salt{0};
    std::int64_t wavelength_mm{1};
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

    [[nodiscard]] inline std::int64_t sample(Vec3Mm pos_mm) const noexcept {
        if (wavelength_mm <= 0) return 0;
        if (corner_q16.empty() || inv_wave_q48 == 0ull || pos_mm.x < base_x_mm || pos_mm.y < base_y_mm ||
            pos_mm.z < base_z_mm) {
            return value_noise3_q16(key, salt, pos_mm, wavelength_mm);
        }
        const auto rx = static_cast<std::uint64_t>(pos_mm.x - base_x_mm);
        const auto ry = static_cast<std::uint64_t>(pos_mm.y - base_y_mm);
        const auto rz = static_cast<std::uint64_t>(pos_mm.z - base_z_mm);
        if (rx >= span_x_mm || ry >= span_y_mm || rz >= span_z_mm) {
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
};

} // namespace islwe::math
