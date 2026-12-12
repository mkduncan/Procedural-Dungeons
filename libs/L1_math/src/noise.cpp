#include "islwe/math/noise.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace islwe::math {

namespace {

inline PhiloxKey noise_key_from_world(const WorldKey& key, std::uint32_t salt) noexcept {
    // §3.6.1 verbatim stream keying via derive_philox_stream(world_key, "ISLWE/NOISE", salt)
    // Pure thread-local 16-slot direct-mapped memo cache (zero shared state, bit-identical to uncached derivation).
    struct MemoSlot {
        WorldKey world_key{};
        std::uint32_t salt{0u};
        PhiloxKey pk{};
        bool valid{false};
    };
    thread_local std::array<MemoSlot, 16u> cache{};
    const std::size_t slot_idx = (static_cast<std::size_t>(salt) ^ static_cast<std::size_t>(key[0]) ^
                                  (static_cast<std::size_t>(key[31]) << 4u)) &
                                 15u;
    MemoSlot& slot = cache[slot_idx];
    if (!slot.valid || slot.salt != salt || slot.world_key != key) {
        slot.world_key = key;
        slot.salt = salt;
        slot.pk = derive_philox_stream(key, "ISLWE/NOISE", {}, static_cast<std::uint64_t>(salt)).key;
        slot.valid = true;
    }
    return slot.pk;
}

inline std::array<std::uint32_t, 4> lattice_hash(PhiloxKey pk, std::int64_t ix, std::int64_t iy,
                                                 std::int64_t iz) noexcept {
    return detail::noise_lattice_hash(pk, ix, iy, iz);
}

template <class GridT>
bool setup_cached_grid(GridT& g, const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm,
                       const AabbMm& domain_mm, PhiloxKey (*key_fn)(const WorldKey&, std::uint32_t),
                       std::int64_t& total_out) noexcept {
    g.key = wk;
    g.salt = salt_in;
    g.wavelength_mm = wave_mm;
    g.pk = PhiloxKey{};
    g.nx = g.ny = g.nz = 0;
    g.base_x_mm = g.base_y_mm = g.base_z_mm = 0;
    g.span_x_mm = g.span_y_mm = g.span_z_mm = 0;
    g.inv_wave_q32 = g.inv_wave_q48 = 0;
    total_out = 0;
    if (wave_mm <= 0 || wave_mm >= 65536LL) return false;

    g.ix0 = floor_div(domain_mm.min.x, wave_mm);
    g.iy0 = floor_div(domain_mm.min.y, wave_mm);
    g.iz0 = floor_div(domain_mm.min.z, wave_mm);
    const std::int64_t cnx = (floor_div(domain_mm.max.x, wave_mm) + 1LL) - g.ix0 + 1LL;
    const std::int64_t cny = (floor_div(domain_mm.max.y, wave_mm) + 1LL) - g.iy0 + 1LL;
    const std::int64_t cnz = (floor_div(domain_mm.max.z, wave_mm) + 1LL) - g.iz0 + 1LL;
    if (cnx <= 1 || cny <= 1 || cnz <= 1 || cnx > 128 || cny > 128 || cnz > 128) return false;
    const std::int64_t total = cnx * cny * cnz;
    if (total > 65536LL) return false;

    g.nx = static_cast<int>(cnx);
    g.ny = static_cast<int>(cny);
    g.nz = static_cast<int>(cnz);
    g.base_x_mm = g.ix0 * wave_mm;
    g.base_y_mm = g.iy0 * wave_mm;
    g.base_z_mm = g.iz0 * wave_mm;
    g.span_x_mm = static_cast<std::uint64_t>(cnx - 1LL) * static_cast<std::uint64_t>(wave_mm);
    g.span_y_mm = static_cast<std::uint64_t>(cny - 1LL) * static_cast<std::uint64_t>(wave_mm);
    g.span_z_mm = static_cast<std::uint64_t>(cnz - 1LL) * static_cast<std::uint64_t>(wave_mm);
    g.inv_wave_q32 = (1ull << 32) / static_cast<std::uint64_t>(wave_mm);
    g.inv_wave_q48 = (1ull << 48) / static_cast<std::uint64_t>(wave_mm);
    g.pk = key_fn(wk, salt_in);
    total_out = total;
    return true;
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

    const PhiloxKey pk = noise_key_from_world(key, salt);

    std::array<std::array<std::int64_t, 3>, 8> g{};
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const auto uidx = static_cast<std::size_t>((dz << 2) | (dy << 1) | dx);
                const auto h = lattice_hash(pk, ix + dx, iy + dy, iz + dz);
                g[uidx] = detail::kGrad12[h[0] % 12u];
            }
        }
    }

    return detail::eval_grad_noise3_corners(g, ux, uy, uz);
}

std::int64_t value_noise3_q16(const WorldKey& key, std::uint32_t salt, Vec3Mm pos_mm,
                              std::int64_t wavelength_mm) noexcept {
    if (wavelength_mm <= 0) return 0;
    std::int64_t ix = 0, iy = 0, iz = 0;
    const std::int64_t sx = detail::fade_q16(frac_q16(pos_mm.x, wavelength_mm, ix));
    const std::int64_t sy = detail::fade_q16(frac_q16(pos_mm.y, wavelength_mm, iy));
    const std::int64_t sz = detail::fade_q16(frac_q16(pos_mm.z, wavelength_mm, iz));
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

    const std::int64_t x00 = detail::lerp_q16_fast(c000, c100, sx);
    const std::int64_t x10 = detail::lerp_q16_fast(c010, c110, sx);
    const std::int64_t x01 = detail::lerp_q16_fast(c001, c101, sx);
    const std::int64_t x11 = detail::lerp_q16_fast(c011, c111, sx);
    return detail::lerp_q16_fast(detail::lerp_q16_fast(x00, x10, sy), detail::lerp_q16_fast(x01, x11, sy), sz);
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

void CachedGradNoise3::build(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm, const AabbMm& domain_mm) {
    grad_vec.clear();
    is_lazy = false;
    std::int64_t total = 0;
    if (!setup_cached_grid(*this, wk, salt_in, wave_mm, domain_mm, &noise_key_from_world, total)) return;
    grad_vec.resize(static_cast<std::size_t>(total));
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            const std::size_t row =
                (static_cast<std::size_t>(z) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(y)) *
                static_cast<std::size_t>(nx);
            for (int x = 0; x < nx; ++x) {
                const auto h = lattice_hash(pk, ix0 + x, iy0 + y, iz0 + z);
                grad_vec[row + static_cast<std::size_t>(x)] = detail::kGrad12Vec[h[0] % 12u];
            }
        }
    }
}

void CachedGradNoise3::init_lazy(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm,
                                 const AabbMm& domain_mm) {
    grad_vec.clear();
    is_lazy = true;
    std::int64_t total = 0;
    if (!setup_cached_grid(*this, wk, salt_in, wave_mm, domain_mm, &noise_key_from_world, total)) return;
    grad_vec.assign(static_cast<std::size_t>(total), detail::Grad12Vec{0, 0, 0, 1});
}

void CachedValueNoise3::build(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm,
                              const AabbMm& domain_mm) {
    corner_q16.clear();
    std::int64_t total = 0;
    if (!setup_cached_grid(*this, wk, salt_in, wave_mm, domain_mm, &noise_key_from_world, total)) return;
    corner_q16.resize(static_cast<std::size_t>(total));
    for (int z = 0; z < nz; ++z) {
        for (int y = 0; y < ny; ++y) {
            const std::size_t row =
                (static_cast<std::size_t>(z) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(y)) *
                static_cast<std::size_t>(nx);
            for (int x = 0; x < nx; ++x) {
                const auto h = lattice_hash(pk, ix0 + x, iy0 + y, iz0 + z);
                const std::int64_t v = static_cast<std::int64_t>(h[0] >> 15) - kOneQ16;
                corner_q16[row + static_cast<std::size_t>(x)] =
                    static_cast<std::int32_t>(std::clamp<std::int64_t>(v, -kOneQ16, kOneQ16));
            }
        }
    }
}

void CachedValueNoise3::init_lazy(const WorldKey& wk, std::uint32_t salt_in, std::int64_t wave_mm,
                                  const AabbMm& domain_mm) {
    corner_q16.clear();
    std::int64_t total = 0;
    if (!setup_cached_grid(*this, wk, salt_in, wave_mm, domain_mm, &noise_key_from_world, total)) return;
    corner_q16.assign(static_cast<std::size_t>(total), std::numeric_limits<std::int32_t>::min());
}

} // namespace islwe::math
