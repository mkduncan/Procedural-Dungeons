#include "islwe/math/noise.hpp"

#include <algorithm>
#include <array>

namespace islwe::math {

namespace {

// 12 cube-edge gradient vectors (§3.6)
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

inline PhiloxKey noise_key_from_world(const WorldKey& key, std::uint32_t salt) noexcept {
    const std::uint32_t k0 = decode_u32_le(key.data() + 0) ^ salt ^ 0xA511E9B3u;
    const std::uint32_t k1 = decode_u32_le(key.data() + 4) ^ (salt * 0x9E3779B9u);
    return PhiloxKey{k0, k1};
}

inline std::array<std::uint32_t, 4> lattice_hash(PhiloxKey pk, std::int64_t ix, std::int64_t iy,
                                                 std::int64_t iz) noexcept {
    const auto ux = static_cast<std::uint64_t>(ix);
    const auto uy = static_cast<std::uint64_t>(iy);
    const auto uz = static_cast<std::uint64_t>(iz);
    const PhiloxCounter ctr{
        static_cast<std::uint32_t>(ux), static_cast<std::uint32_t>(uy), static_cast<std::uint32_t>(uz),
        static_cast<std::uint32_t>((ux >> 32) ^ ((uy >> 32) * 0x85EBCA6Bu) ^ ((uz >> 32) * 0xC2B2AE35u))};
    return philox4x32_10(ctr, pk);
}

// Bit-identical fast Q16.16 multiply/lerp for bounded noise intermediates (|a|,|b| <= 2^24 -> zero overflow)
constexpr std::int64_t mul_q16_fast(std::int64_t a, std::int64_t b) noexcept {
    return (a * b + 32768LL) >> 16;
}

constexpr std::int64_t lerp_q16_fast(std::int64_t a, std::int64_t b, std::int64_t t_q16) noexcept {
    return a + mul_q16_fast(b - a, t_q16);
}

// Quintic C2 fade s(u) = u^3 (6u^2 - 15u + 10) in Q16.16
constexpr std::int64_t fade_q16(std::int64_t u) noexcept {
    const std::int64_t u2 = mul_q16_fast(u, u);
    const std::int64_t u3 = mul_q16_fast(u2, u);
    const std::int64_t inner = mul_q16_fast(u, mul_q16_fast(u, 6LL * kOneQ16) - 15LL * kOneQ16) + 10LL * kOneQ16;
    return mul_q16_fast(u3, inner);
}

// Analytical derivative s'(u) = 30 u^2 (u - 1)^2 in Q16.16
constexpr std::int64_t fade_deriv_q16(std::int64_t u) noexcept {
    const std::int64_t um1 = u - kOneQ16;
    const std::int64_t u2 = mul_q16_fast(u, u);
    const std::int64_t um1_2 = mul_q16_fast(um1, um1);
    return 30LL * mul_q16_fast(u2, um1_2);
}

constexpr std::int64_t frac_q16(std::int64_t coord_mm, std::int64_t wave_mm, std::int64_t& cell_out) noexcept {
    cell_out = floor_div(coord_mm, wave_mm);
    const std::int64_t rem = floor_mod(coord_mm, wave_mm);
    // Bit-identical 64-bit fast path whenever rem * 65536 fits in uint64_t (rem < 2^48)
    const auto urem = static_cast<std::uint64_t>(rem);
    const auto uwave = static_cast<std::uint64_t>(wave_mm);
    if (urem < (1ull << 48)) {
        return static_cast<std::int64_t>((urem << 16) / uwave);
    }
    // Overflow-free fallback via WideInt128 for astronomical wavelengths
    const WideInt128 num = wide_shl(wide_from_u64(urem), 16);
    return static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(uwave)).lo);
}

} // namespace

GradNoise3Sample grad_noise3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                 std::int64_t wavelength_mm) noexcept {
    if (wavelength_mm <= 0) return {};
    std::int64_t ix = 0, iy = 0, iz = 0;
    const std::int64_t ux = frac_q16(pos_mm.x, wavelength_mm, ix);
    const std::int64_t uy = frac_q16(pos_mm.y, wavelength_mm, iy);
    const std::int64_t uz = frac_q16(pos_mm.z, wavelength_mm, iz);

    const std::int64_t sx = fade_q16(ux), dsx = fade_deriv_q16(ux);
    const std::int64_t sy = fade_q16(uy), dsy = fade_deriv_q16(uy);
    const std::int64_t sz = fade_q16(uz), dsz = fade_deriv_q16(uz);

    const PhiloxKey pk = noise_key_from_world(key, salt);

    std::array<std::int64_t, 8> n{};
    std::array<std::array<std::int64_t, 3>, 8> g{};
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const int idx = (dz << 2) | (dy << 1) | dx;
                const auto h = lattice_hash(pk, ix + dx, iy + dy, iz + dz);
                const auto& gv = kGrad12[h[0] % 12u];
                const auto uidx = static_cast<std::size_t>(idx);
                g[uidx] = gv;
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

std::int64_t value_noise3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                              std::int64_t wavelength_mm) noexcept {
    if (wavelength_mm <= 0) return 0;
    std::int64_t ix = 0, iy = 0, iz = 0;
    const std::int64_t sx = fade_q16(frac_q16(pos_mm.x, wavelength_mm, ix));
    const std::int64_t sy = fade_q16(frac_q16(pos_mm.y, wavelength_mm, iy));
    const std::int64_t sz = fade_q16(frac_q16(pos_mm.z, wavelength_mm, iz));
    const PhiloxKey pk = noise_key_from_world(key, salt);

    auto corner_val = [&](std::int64_t x, std::int64_t y, std::int64_t z) -> std::int64_t {
        const auto h = lattice_hash(pk, x, y, z);
        // Map uint32 -> [-65536, +65536]
        const std::int64_t v = static_cast<std::int64_t>(h[0] >> 15) - kOneQ16;
        return std::clamp<std::int64_t>(v, -kOneQ16, kOneQ16);
    };

    const std::int64_t c000 = corner_val(ix, iy, iz);
    const std::int64_t c100 = corner_val(ix + 1, iy, iz);
    const std::int64_t c010 = corner_val(ix, iy + 1, iz);
    const std::int64_t c110 = corner_val(ix + 1, iy + 1, iz);
    const std::int64_t c001 = corner_val(ix, iy, iz + 1);
    const std::int64_t c101 = corner_val(ix + 1, iy, iz + 1);
    const std::int64_t c011 = corner_val(ix, iy + 1, iz + 1);
    const std::int64_t c111 = corner_val(ix + 1, iy + 1, iz + 1);

    const std::int64_t x00 = lerp_q16_fast(c000, c100, sx);
    const std::int64_t x10 = lerp_q16_fast(c010, c110, sx);
    const std::int64_t x01 = lerp_q16_fast(c001, c101, sx);
    const std::int64_t x11 = lerp_q16_fast(c011, c111, sx);
    return lerp_q16_fast(lerp_q16_fast(x00, x10, sy), lerp_q16_fast(x01, x11, sy), sz);
}

std::int64_t fbm_gradient_noise3(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                                 std::int64_t base_wavelength_mm, int octaves, std::int64_t persistence_q16) noexcept {
    const int k = std::clamp(octaves, 1, 8);
    std::int64_t sum = 0;
    std::int64_t norm = 0;
    std::int64_t amp = kOneQ16;
    std::int64_t wave = std::max<std::int64_t>(base_wavelength_mm, 1LL);

    for (int i = 0; i < k; ++i) {
        const auto s = grad_noise3_q16(key, salt + static_cast<std::uint32_t>(i) * 7919u, pos_mm, wave);
        sum += mul_q16(s.value_q16, amp);
        norm += amp;
        amp = mul_q16(amp, persistence_q16);
        wave = std::max<std::int64_t>(1LL, wave >> 1);
    }
    return (norm > 0) ? div_q16(sum, norm) : 0LL;
}

Worley3Sample worley3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm, std::int64_t cell_size_mm) noexcept {
    if (cell_size_mm <= 0) return {};
    std::int64_t cx = 0, cy = 0, cz = 0;
    const std::int64_t fx = frac_q16(pos_mm.x, cell_size_mm, cx);
    const std::int64_t fy = frac_q16(pos_mm.y, cell_size_mm, cy);
    const std::int64_t fz = frac_q16(pos_mm.z, cell_size_mm, cz);

    const PhiloxKey pk = noise_key_from_world(key, salt);

    std::uint64_t best1_sq = ~0ull;
    std::uint64_t best2_sq = ~0ull;
    std::uint32_t best_hash = 0u;

    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const auto h = lattice_hash(pk, cx + dx, cy + dy, cz + dz);
                // Jitter point within [0.125, 0.875] of cell to prevent degeneracies
                const std::int64_t jx = 8192LL + static_cast<std::int64_t>((h[0] >> 16) * 49152ull / 65536ull);
                const std::int64_t jy = 8192LL + static_cast<std::int64_t>((h[1] >> 16) * 49152ull / 65536ull);
                const std::int64_t jz = 8192LL + static_cast<std::int64_t>((h[2] >> 16) * 49152ull / 65536ull);

                const std::int64_t ddx = static_cast<std::int64_t>(dx) * kOneQ16 + jx - fx;
                const std::int64_t ddy = static_cast<std::int64_t>(dy) * kOneQ16 + jy - fy;
                const std::int64_t ddz = static_cast<std::int64_t>(dz) * kOneQ16 + jz - fz;

                const std::uint64_t dist_sq = static_cast<std::uint64_t>(ddx * ddx) +
                                              static_cast<std::uint64_t>(ddy * ddy) +
                                              static_cast<std::uint64_t>(ddz * ddz);

                if (dist_sq < best1_sq) {
                    best2_sq = best1_sq;
                    best1_sq = dist_sq;
                    best_hash = h[3];
                } else if (dist_sq < best2_sq) {
                    best2_sq = dist_sq;
                }
            }
        }
    }

    const std::int64_t f1 = static_cast<std::int64_t>(isqrt64(best1_sq));
    const std::int64_t f2 = static_cast<std::int64_t>(isqrt64(best2_sq));
    return Worley3Sample{f1, std::max<std::int64_t>(0LL, f2 - f1), best_hash};
}

} // namespace islwe::math
