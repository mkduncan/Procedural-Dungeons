#pragma once

#include "islwe/core/checked_math.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>

namespace islwe::generation::hydrology {

inline constexpr std::int64_t kMaxChamberCapacityMl = 4'000'000'000'000LL; // 4 billion litres cap

// Exact 128-bit Chamber Capacity (§8.1):
// V_mL = min(V_max, max(1, floor(4189 * r_mm^3 / 1,000,000)))
[[nodiscard]] constexpr std::int64_t sphere_capacity_mL(std::int64_t r_mm) noexcept {
    if (r_mm <= 0) return 1LL;
    const std::uint64_t r = static_cast<std::uint64_t>(r_mm);
    const WideInt128 r2 = wide_mul_u64(r, r);
    const WideInt128 r3 = wide_mul(r2, wide_from_u64(r));
    const WideInt128 num = wide_mul(r3, wide_from_u64(4189ull));
    const WideInt128 q = wide_div_u(num, wide_from_u64(1'000'000ull));
    if (q.hi != 0 || q.lo > static_cast<std::uint64_t>(kMaxChamberCapacityMl)) {
        return kMaxChamberCapacityMl;
    }
    const std::int64_t val = static_cast<std::int64_t>(q.lo);
    return (val < 1LL) ? 1LL : val;
}

struct HydrologySample {
    std::int64_t water_surface_y_mm{-12'000};
    bool has_standing_water{false};
    bool has_river_channel{false};
    bool is_phreatic_siphon{false};
    std::int32_t river_width_mm{0};
    std::int32_t river_depth_mm{0};
    std::int32_t pH_q8{1894}; // 7.40 * 256
    bool amd_prone{false};
};

[[nodiscard]] HydrologySample sample_hydrology(const geology::GeologyContext& ctx,
                                               const WorldPosition& pos,
                                               const geology::GeologySample& geo,
                                               const speleogenesis::CaveSample& cave) noexcept;

// Initializes a deterministic 3-zone gas + conserved water chamber in Hcal
[[nodiscard]] world::HydroChamberNode make_hydro_chamber(const WorldKey& world_key,
                                                         ChunkCoord3D chunk,
                                                         std::int64_t floor_y_mm,
                                                         std::int64_t ceil_y_mm,
                                                         std::int64_t radius_mm,
                                                         std::int64_t fill_fraction_q16,
                                                         bool sealed_air_bell,
                                                         const geology::GeologySample& geo) noexcept;

} // namespace islwe::generation::hydrology
