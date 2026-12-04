#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/math/fixed_point.hpp"

#include <cstdint>

namespace islwe::math {

struct GradNoise3Sample {
    std::int64_t value_q16{};
    std::int64_t dx_q16{};
    std::int64_t dy_q16{};
    std::int64_t dz_q16{};
};

struct Worley3Sample {
    std::int64_t f1_q16{};         // Nearest feature Euclidean distance in Q16.16 cell units
    std::int64_t f2_minus_f1_q16{}; // Edge distance (F2 - F1) in Q16.16
    std::uint32_t cell_hash{};     // Deterministic winning cell hash
};

// 3D lattice gradient noise + analytical derivative in Q16.16 (§3.7)
[[nodiscard]] GradNoise3Sample grad_noise3_q16(const WorldKey& key,
                                               std::uint32_t salt,
                                               Vec3Mm pos_mm,
                                               std::int64_t wavelength_mm) noexcept;

// 3D lattice value noise in [-65536, +65536]
[[nodiscard]] std::int64_t value_noise3_q16(const WorldKey& key,
                                            std::uint32_t salt,
                                            Vec3Mm pos_mm,
                                            std::int64_t wavelength_mm) noexcept;

// Multi-octave fractal Brownian motion (octaves <= 8) in Q16.16
[[nodiscard]] std::int64_t fbm_gradient_noise3(const WorldKey& key,
                                               std::uint32_t salt,
                                               Vec3Mm pos_mm,
                                               std::int64_t base_wavelength_mm,
                                               int octaves = 4,
                                               std::int64_t persistence_q16 = 32768LL) noexcept;

// 3D Worley cellular field over 3x3x3 neighborhood (§3.7)
[[nodiscard]] Worley3Sample worley3_q16(const WorldKey& key,
                                        std::uint32_t salt,
                                        Vec3Mm pos_mm,
                                        std::int64_t cell_size_mm) noexcept;

} // namespace islwe::math
