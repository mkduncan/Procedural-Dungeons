#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/simulation/rock_mechanics.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace islwe::simulation {

namespace {

// What has held up a room for ages does not go in the minutes that somebody is near. In new worlds only posts rust that
// came on top of the timber of a room (§9.3). Fire also takes the frames of mines and settlements (§9.2); a cave has
// none.
std::int32_t lasting_timber_mm(const world::World& w, bool in_fire) noexcept {
    return w.generator() >= config::WorldGenerator::V370 ? structure::timber_of_room_mm(!in_fire) : 0;
}

// Molar masses (g/mol * 100) for buoyancy sorting against standard air (28.97 g/mol = 2897) (§9.1, 3.0.7)
inline constexpr std::array<std::int32_t, 8> kMolarMassCenti = {
    2801,  // N2 (exempt bulk air)
    3200,  // O2 (exempt bulk air)
    4401,  // CO2 (heavy -> Zone 0)
    1604,  // CH4 (light -> Zone 2)
    2801,  // CO (slightly buoyant warm -> Zone 2)
    3408,  // H2S (heavy -> Zone 0)
    1802,  // H2O_vapor (light -> Zone 2, §9.1)
    22200, // Radon_Spores (heavy -> Zone 0, §9.1)
};

inline constexpr std::uint32_t icbrt64(std::uint64_t x) noexcept {
    if (x == 0ull) return 0u;
    std::uint32_t lo = 0u;
    std::uint32_t hi = 2'642'245u; // floor(cbrt(UINT64_MAX))
    while (lo < hi) {
        const std::uint32_t mid = lo + (hi - lo + 1u) / 2u;
        const std::uint64_t m = static_cast<std::uint64_t>(mid);
        const std::uint64_t m2 = m * m;
        if (m2 <= x / m) {
            lo = mid;
        } else {
            hi = mid - 1u;
        }
    }
    return lo;
}

inline constexpr std::int64_t signed_div_trunc_128(WideInt128 num, std::uint64_t den) noexcept {
    if (den == 0ull) return 0LL;
    const bool neg = wide_is_neg(num);
    const WideInt128 mag = neg ? wide_neg(num) : num;
    std::uint64_t qlo = 0ull;
    if (mag.hi == 0ull) {
        qlo = (den == 1ull) ? mag.lo : (mag.lo / den);
    } else {
        const WideInt128 q = wide_div_u(mag, wide_from_u64(den));
        if (q.hi != 0ull) return neg ? (-0x7FFFFFFFFFFFFFFFLL - 1LL) : 0x7FFFFFFFFFFFFFFFLL;
        qlo = q.lo;
    }
    if (qlo > 0x7FFFFFFFFFFFFFFFull) {
        return neg ? (-0x7FFFFFFFFFFFFFFFLL - 1LL) : 0x7FFFFFFFFFFFFFFFLL;
    }
    const std::int64_t sq = static_cast<std::int64_t>(qlo);
    return neg ? -sq : sq;
}

inline std::int64_t chamber_water_level_for_mm(const world::HydroChamberNode& c, std::int64_t test_water_mL) noexcept {
    if (c.capacity_mL <= 0) return c.floor_y_mm;
    const std::int64_t h = std::max<std::int64_t>(1000LL, c.ceil_y_mm - c.floor_y_mm);
    const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, test_water_mL)),
                                        static_cast<std::uint64_t>(h));
    const std::int64_t fill_mm =
        static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(c.capacity_mL))).lo);
    return c.floor_y_mm + std::min(h, fill_mm);
}

inline std::int64_t chamber_water_level_mm(const world::HydroChamberNode& c) noexcept {
    return chamber_water_level_for_mm(c, c.water_mL);
}

inline std::int64_t chamber_piezo_head_mm(const world::HydroChamberNode& c) noexcept {
    // H_i = z_i + h_water + (P_gas - P_atm) / (rho * g), rho*g ~= 9.81 Pa/mm
    const std::int64_t p_head_mm = (static_cast<std::int64_t>(c.pressure_Pa) - 101'325LL) * 100LL / 981LL;
    return chamber_water_level_mm(c) + p_head_mm;
}

inline world::SpatialGasGrid* find_active_gas_grid_for_chamber(world::World& w, std::uint32_t chamber_idx) noexcept {
    if (chamber_idx >= w.Hcal.chambers.size() || w.Hcal.gas_grids.empty()) return nullptr;
    if (auto it = w.Hcal.gas_grids.find(w.Hcal.chambers[chamber_idx].chunk);
        it != w.Hcal.gas_grids.end() && it->second.active && it->second.parent_chamber_idx == chamber_idx) {
        return &it->second;
    }
    for (auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        if (grid.active && grid.parent_chamber_idx == chamber_idx) return &grid;
    }
    return nullptr;
}

inline std::array<std::int64_t, 8> sum_grid_layer_all(const world::SpatialGasGrid& g, int y) noexcept {
    std::array<std::int64_t, 8> sums{};
    if (y < 0 || y >= world::SpatialGasGrid::kDimY) return sums;
    constexpr std::size_t count =
        static_cast<std::size_t>(world::SpatialGasGrid::kDimX) * static_cast<std::size_t>(world::SpatialGasGrid::kDimZ);
    const std::size_t base = static_cast<std::size_t>(y) * count;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& cell = g.gas_umol[base + i];
        for (std::size_t s = 0; s < 8u; ++s) {
            if (cell[s] > 0) sums[s] += cell[s];
        }
    }
    return sums;
}

inline std::int64_t sum_grid_layer_umol(const world::SpatialGasGrid& g, int y, std::size_t s) noexcept {
    if (y < 0 || y >= world::SpatialGasGrid::kDimY || s >= 8u) return 0LL;
    constexpr std::size_t count =
        static_cast<std::size_t>(world::SpatialGasGrid::kDimX) * static_cast<std::size_t>(world::SpatialGasGrid::kDimZ);
    const std::size_t base = static_cast<std::size_t>(y) * count;
    std::int64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::int64_t v = g.gas_umol[base + i][s];
        if (v > 0) sum += v;
    }
    return sum;
}

inline std::int64_t sum_grid_zone_total(const world::SpatialGasGrid& g, int y) noexcept {
    if (y < 0 || y >= world::SpatialGasGrid::kDimY) return 0LL;
    std::int64_t sum = 0;
    for (int z = 0; z < world::SpatialGasGrid::kDimZ; ++z) {
        for (int x = 0; x < world::SpatialGasGrid::kDimX; ++x) {
            const auto& cell = g.gas_umol[world::SpatialGasGrid::cell_index(x, y, z)];
            for (std::size_t s = 0; s < 8u; ++s) {
                sum += std::max<std::int64_t>(0LL, cell[s]);
            }
        }
    }
    return sum;
}

inline std::int64_t add_umol_to_grid_layer(world::SpatialGasGrid& g, int y, std::size_t s, std::int64_t delta,
                                           std::int64_t known_layer_sum = -1LL) noexcept {
    if (delta == 0 || y < 0 || y >= world::SpatialGasGrid::kDimY || s >= 8u) return 0LL;
    constexpr std::size_t kHorizCount =
        static_cast<std::size_t>(world::SpatialGasGrid::kDimX) * static_cast<std::size_t>(world::SpatialGasGrid::kDimZ);
    constexpr std::int64_t kHorizCells = static_cast<std::int64_t>(kHorizCount);
    const std::size_t base = static_cast<std::size_t>(y) * kHorizCount;
    if (delta > 0) {
        const std::int64_t per = delta / kHorizCells;
        const std::int64_t rem = delta - per * kHorizCells;
        if (per > 0) {
            for (std::size_t i = 0; i < kHorizCount; ++i) {
                g.gas_umol[base + i][s] += per;
            }
        }
        g.gas_umol[base][s] += rem;
        return delta;
    }

    const std::int64_t want = -delta;
    const std::int64_t layer_sum = (known_layer_sum >= 0LL) ? known_layer_sum : sum_grid_layer_umol(g, y, s);
    const std::int64_t take = std::min<std::int64_t>(want, layer_sum);
    if (take <= 0) return 0LL;

    const std::uint64_t u_take = static_cast<std::uint64_t>(take);
    const std::uint64_t u_lsum = static_cast<std::uint64_t>(layer_sum);
    const WideInt128 w_lsum = wide_from_u64(u_lsum);
    std::int64_t removed = 0;
    std::int64_t prev_cv = -1LL;
    std::int64_t prev_clamped = 0LL;
    for (std::size_t i = 0; i < kHorizCount; ++i) {
        auto& cv = g.gas_umol[base + i][s];
        if (cv <= 0) continue;
        std::int64_t clamped = 0;
        if (cv == prev_cv) {
            clamped = prev_clamped;
        } else {
            const WideInt128 prod = wide_mul_u64(static_cast<std::uint64_t>(cv), u_take);
            const std::uint64_t q = (prod.hi == 0ull) ? (prod.lo / u_lsum) : wide_div_u(prod, w_lsum).lo;
            clamped = (q < static_cast<std::uint64_t>(cv)) ? static_cast<std::int64_t>(q) : cv;
            prev_cv = cv;
            prev_clamped = clamped;
        }
        cv -= clamped;
        removed += clamped;
    }
    std::int64_t rem = take - removed;
    for (std::size_t i = 0; i < kHorizCount && rem > 0; ++i) {
        auto& cv = g.gas_umol[base + i][s];
        if (cv <= 0) continue;
        const std::int64_t step = std::min<std::int64_t>(cv, rem);
        cv -= step;
        rem -= step;
        removed += step;
    }
    return -removed;
}

inline std::int64_t chamber_gas_total_umol(const world::World& w, std::uint32_t ci,
                                           const world::HydroChamberNode& c) noexcept {
    std::int64_t n_tot_umol = 0;
    for (std::size_t z = 0; z < 3u; ++z) {
        for (std::size_t s = 0; s < 8u; ++s) {
            n_tot_umol += std::max<std::int64_t>(0LL, c.gas_umol[z][s]);
        }
    }
    for (const auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        if (!grid.active || grid.parent_chamber_idx != ci) continue;
        for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
            n_tot_umol += sum_grid_zone_total(grid, y);
        }
    }
    return n_tot_umol;
}

inline std::int32_t sealed_air_bell_pressure_for_water(const world::HydroChamberNode& c, std::int64_t n_tot_umol,
                                                       std::int64_t test_water_mL) noexcept {
    if (!c.sealed || c.vented) {
        return 101'325;
    }
    const std::int64_t v_min = std::max<std::int64_t>(1'000LL, c.capacity_mL / 20LL);
    const std::int64_t v_gas = std::max(v_min, c.capacity_mL - std::max<std::int64_t>(0LL, test_water_mL));

    // True Boyle's / Ideal Gas Law (§8.1, AP4-B3):
    // P [Pa] = (n_tot [umol] * R [8.31446 J/(mol*K)] * T [mK]) / (V_gas [mL] * 1,000)
    //        = (n_tot_umol * 8314 * T_mK) / (V_gas_mL * 1,000,000)
    std::int64_t p_raw = 101'325LL;
    if (n_tot_umol > 0) {
        const std::uint64_t t_mK =
            static_cast<std::uint64_t>(std::clamp<std::int32_t>(c.temperature_mK, 200'000, 2'000'000));
        const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(n_tot_umol), 8314ull * t_mK);
        const WideInt128 den = wide_mul_u64(static_cast<std::uint64_t>(v_gas), 1'000'000ull);
        const WideInt128 q = wide_div_u(num, den);
        p_raw = (q.hi != 0 || q.lo > 2'000'000ull) ? 2'000'000LL : static_cast<std::int64_t>(q.lo);
    } else {
        const std::int64_t v_ref = std::max<std::int64_t>(v_min, c.capacity_mL / 2LL);
        const WideInt128 num = wide_mul_u64(101'325ull, static_cast<std::uint64_t>(v_ref));
        p_raw = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(v_gas))).lo);
    }
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(p_raw, 40'000LL, 2'000'000LL));
}

inline std::int64_t chamber_piezo_head_for_water_mm(const world::HydroChamberNode& c, std::int64_t n_tot_umol,
                                                    std::int64_t test_water_mL) noexcept {
    const std::int32_t p_pa = sealed_air_bell_pressure_for_water(c, n_tot_umol, test_water_mL);
    const std::int64_t p_head_mm = (static_cast<std::int64_t>(p_pa) - 101'325LL) * 100LL / 981LL;
    return chamber_water_level_for_mm(c, test_water_mL) + p_head_mm;
}

inline void update_sealed_air_bell_pressure(const world::World& w, std::uint32_t ci,
                                            world::HydroChamberNode& c) noexcept {
    if (!c.sealed || c.vented) {
        c.pressure_Pa = 101'325;
        return;
    }
    const std::int64_t n_tot_umol = chamber_gas_total_umol(w, ci, c);
    c.pressure_Pa = sealed_air_bell_pressure_for_water(c, n_tot_umol, c.water_mL);
}

inline std::int64_t zone_total_umol(const world::HydroChamberNode& c, std::uint8_t zone) noexcept {
    std::int64_t sum = 0;
    for (std::size_t s = 0; s < 8u; ++s)
        sum += std::max<std::int64_t>(0LL, c.gas_umol[zone][s]);
    return sum;
}

inline StableId make_hydro_flux_tx(world::World& w, std::string_view tag, std::uint32_t ci) {
    std::array<std::uint8_t, 16> scope{};
    encode_u32_le(scope.data(), ci);
    encode_i64_le(scope.data() + 4u, w.Omega.now.ticks);
    return derive_stable_id_v3(w.Omega.world_key, tag, 10u, scope, w.next_flux_tx_ordinal++);
}

inline bool ensure_flux_owner_seeded(world::World& w, StableId oid, tx::ConservedQuantity qty, std::uint32_t subtype_id,
                                     std::int64_t pre_amount) {
    if (oid.is_null()) return false;
    if (!w.flux_gate.has_balance(oid, qty, subtype_id)) {
        return w.flux_gate.set_balance(oid, qty, subtype_id, std::max<std::int64_t>(0LL, pre_amount)).has_value();
    }
    return true;
}

inline bool ensure_water_owner_seeded(world::World& w, StableId oid, std::int64_t pre_water_mL) {
    return ensure_flux_owner_seeded(w, oid, tx::ConservedQuantity::WaterMilliliters, 0u, pre_water_mL);
}

inline StableId ice_melt_heat_sink_owner(StableId ch_oid) noexcept {
    return StableId{0x4D454C54ull, (ch_oid.lo ^ ch_oid.hi) | 1ull};
}

inline std::int64_t sum_grid_thermal_mJ(const world::SpatialGasGrid& g) noexcept {
    std::int64_t sum = 0LL;
    for (std::int64_t q : g.thermal_mJ) {
        if (q > 0LL) sum += q;
    }
    return sum;
}

inline std::int64_t add_energy_to_grid_cells(world::SpatialGasGrid& g, int only_layer_y, std::int64_t delta) noexcept {
    if (delta == 0LL) return 0LL;
    constexpr std::size_t kLayerCount =
        static_cast<std::size_t>(world::SpatialGasGrid::kDimX) * static_cast<std::size_t>(world::SpatialGasGrid::kDimZ);
    const std::size_t begin = (only_layer_y >= 0 && only_layer_y < world::SpatialGasGrid::kDimY)
                                  ? static_cast<std::size_t>(only_layer_y) * kLayerCount
                                  : 0u;
    const std::size_t count = (only_layer_y >= 0 && only_layer_y < world::SpatialGasGrid::kDimY)
                                  ? kLayerCount
                                  : world::SpatialGasGrid::kCellCount;
    if (delta > 0LL) {
        const std::int64_t icount = static_cast<std::int64_t>(count);
        const std::int64_t per = delta / icount;
        const std::int64_t rem = delta - per * icount;
        if (per > 0LL) {
            for (std::size_t i = 0u; i < count; ++i)
                g.thermal_mJ[begin + i] += per;
        }
        g.thermal_mJ[begin] += rem;
        return delta;
    }
    const std::int64_t want = -delta;
    std::int64_t avail = 0LL;
    for (std::size_t i = 0u; i < count; ++i) {
        if (g.thermal_mJ[begin + i] > 0LL) avail += g.thermal_mJ[begin + i];
    }
    const std::int64_t take = std::min<std::int64_t>(want, avail);
    if (take <= 0LL) return 0LL;
    const std::uint64_t u_take = static_cast<std::uint64_t>(take);
    const WideInt128 w_avail = wide_from_u64(static_cast<std::uint64_t>(avail));
    std::int64_t removed = 0LL;
    for (std::size_t i = 0u; i < count; ++i) {
        auto& cv = g.thermal_mJ[begin + i];
        if (cv <= 0LL) continue;
        const WideInt128 prod = wide_mul_u64(static_cast<std::uint64_t>(cv), u_take);
        const std::uint64_t q = (prod.hi == 0ull) ? (prod.lo / w_avail.lo) : wide_div_u(prod, w_avail).lo;
        const std::int64_t step = std::min<std::int64_t>(cv, static_cast<std::int64_t>(q));
        cv -= step;
        removed += step;
    }
    std::int64_t rem = take - removed;
    for (std::size_t i = 0u; i < count && rem > 0LL; ++i) {
        auto& cv = g.thermal_mJ[begin + i];
        if (cv <= 0LL) continue;
        const std::int64_t step = std::min<std::int64_t>(cv, rem);
        cv -= step;
        rem -= step;
        removed += step;
    }
    return -removed;
}

inline std::int64_t chamber_energy_exact(std::int64_t cap, std::int32_t raw_t_mK, std::int64_t raw_rem_mJ) noexcept {
    const std::int64_t t_mK = std::clamp<std::int64_t>(raw_t_mK, 1'000LL, 5'000'000LL);
    const std::int64_t rem = std::clamp<std::int64_t>(raw_rem_mJ, 0LL, cap - 1LL);
    return cap * t_mK + rem;
}

inline std::int64_t chamber_gas_energy_mJ_exact(const world::HydroChamberNode& c) noexcept {
    return chamber_energy_exact(chamber_gas_heat_capacity_mJ_per_mK(c), c.temperature_mK, c.gas_heat_rem_mJ);
}

inline std::int64_t chamber_wall_energy_mJ_exact(const world::HydroChamberNode& c) noexcept {
    return chamber_energy_exact(chamber_wall_heat_capacity_mJ_per_mK(c), c.wall_temperature_mK, c.wall_heat_rem_mJ);
}

inline std::int64_t apply_chamber_heat_delta(std::int64_t cap, std::int32_t& t_mK_out, std::int64_t& rem_out,
                                             std::int64_t dQ_mJ) noexcept {
    const std::int64_t cur = chamber_energy_exact(cap, t_mK_out, rem_out);
    const std::int64_t next = std::clamp<std::int64_t>(cur + dQ_mJ, cap * 1'000LL, cap * 5'000'000LL);
    t_mK_out = static_cast<std::int32_t>(floor_div(next, cap));
    rem_out = floor_mod(next, cap);
    return next - cur;
}

inline std::int64_t apply_chamber_gas_heat_delta_mJ(world::HydroChamberNode& c, std::int64_t dQ_mJ) noexcept {
    return apply_chamber_heat_delta(chamber_gas_heat_capacity_mJ_per_mK(c), c.temperature_mK, c.gas_heat_rem_mJ, dQ_mJ);
}

inline std::int64_t apply_chamber_wall_heat_delta_mJ(world::HydroChamberNode& c, std::int64_t dQ_mJ) noexcept {
    return apply_chamber_heat_delta(chamber_wall_heat_capacity_mJ_per_mK(c), c.wall_temperature_mK, c.wall_heat_rem_mJ,
                                    dQ_mJ);
}

inline std::int64_t heat_transfer_toward_eq_mJ(std::int64_t e_a, std::int64_t c_a, std::int64_t e_b, std::int64_t c_b,
                                               std::int64_t alpha_bp) noexcept {
    if (alpha_bp <= 0LL || c_a <= 0LL || c_b <= 0LL) return 0LL;
    const std::uint64_t sum_c = static_cast<std::uint64_t>(c_a) + static_cast<std::uint64_t>(c_b);
    const WideInt128 sum_e = wide_from_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, e_a)) +
                                           static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, e_b)));
    const WideInt128 eq_a_w =
        wide_div_u(wide_mul(sum_e, wide_from_u64(static_cast<std::uint64_t>(c_a))), wide_from_u64(sum_c));
    const std::int64_t eq_a = static_cast<std::int64_t>(eq_a_w.lo);
    const std::int64_t gap = e_a - eq_a; // > 0 means a is hotter -> transfer a -> b
    if (gap == 0LL) return 0LL;
    const bool neg = (gap < 0LL);
    const std::int64_t abs_gap = neg ? -gap : gap;
    std::int64_t mag = static_cast<std::int64_t>(
        wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(abs_gap), static_cast<std::uint64_t>(alpha_bp)),
                   wide_from_u64(10'000ull))
            .lo);
    if (mag == 0LL && abs_gap > 0LL) mag = 1LL;
    mag = std::min(mag, abs_gap);
    return neg ? -mag : mag;
}

inline void sync_chamber_temp_from_grids(world::World& w, std::uint32_t ci) noexcept {
    if (ci >= w.Hcal.chambers.size()) return;
    std::int64_t sum_q = 0LL;
    bool found_any = false;
    for (const auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        if (!grid.active || grid.parent_chamber_idx != ci) continue;
        found_any = true;
        sum_q += sum_grid_thermal_mJ(grid);
    }
    if (!found_any || sum_q <= 0LL) return;
    auto& ch = w.Hcal.chambers[ci];
    const std::int64_t cap = chamber_gas_heat_capacity_mJ_per_mK(ch);
    ch.temperature_mK =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(floor_div(sum_q, cap), 1'000LL, 5'000'000LL));
    ch.gas_heat_rem_mJ = floor_mod(sum_q, cap);
}

inline void emit_flux_checked(world::World& w, std::vector<tx::FluxReceipt>& flux_vec, std::string_view tag,
                              std::uint32_t scope_ci, StableId from_oid, StableId to_oid, tx::ConservedQuantity qty,
                              std::uint32_t subtype_id, std::int64_t amount) {
    if (amount <= 0LL || (from_oid.is_null() && to_oid.is_null()) || from_oid == to_oid) return;
    flux_vec.push_back(tx::FluxReceipt{make_hydro_flux_tx(w, tag, scope_ci), to_oid.is_null() ? from_oid : to_oid,
                                       from_oid, to_oid, w.Omega.now.ticks, qty, subtype_id, amount});
}

inline void emit_gas_flux_checked(world::World& w, std::vector<tx::FluxReceipt>& flux_vec, std::string_view tag,
                                  std::uint32_t scope_ci, StableId from_oid, StableId to_oid, world::GasSpecies sp,
                                  std::int64_t amount) {
    emit_flux_checked(w, flux_vec, tag, scope_ci, from_oid, to_oid, tx::ConservedQuantity::GasMicromoles,
                      static_cast<std::uint32_t>(sp), amount);
}

inline void emit_heat_flux_checked(world::World& w, std::vector<tx::FluxReceipt>& flux_vec, std::string_view tag,
                                   std::uint32_t scope_ci, StableId from_oid, StableId to_oid, std::int64_t amount) {
    emit_flux_checked(w, flux_vec, tag, scope_ci, from_oid, to_oid, tx::ConservedQuantity::EnergyMilliJ,
                      kEnergySubtypeThermal, amount);
}

inline std::int64_t total_ch_sp(const world::HydroChamberNode& ch, std::size_t s) noexcept {
    return std::max<std::int64_t>(0LL, ch.gas_umol[0][s]) + std::max<std::int64_t>(0LL, ch.gas_umol[1][s]) +
           std::max<std::int64_t>(0LL, ch.gas_umol[2][s]);
}

inline std::int64_t total_gg_sp(const world::SpatialGasGrid& g, std::size_t s) noexcept {
    std::int64_t sum = 0LL;
    for (const auto& cell : g.gas_umol) {
        if (cell[s] > 0LL) sum += cell[s];
    }
    return sum;
}

inline void flush_chamber_gas_with_flux(world::World& w, std::vector<tx::FluxReceipt>& flux_vec, std::uint32_t ci,
                                        world::HydroChamberNode& ch, world::SpatialGasGrid& g) {
    const StableId ch_oid = hydro_chamber_flux_owner(w, ci);
    const StableId gg_oid = gas_grid_flux_owner(g.chunk);
    for (std::size_t s = 0u; s < 8u; ++s) {
        const std::int64_t ch_tot = total_ch_sp(ch, s);
        if (ch_tot <= 0LL) continue;
        (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s),
                                       ch_tot);
        (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::GasMicromoles, static_cast<std::uint32_t>(s),
                                       total_gg_sp(g, s));
        std::int64_t moved = 0LL;
        for (int y = 0; y < 3; ++y) {
            const std::int64_t v = ch.gas_umol[static_cast<std::size_t>(y)][s];
            if (v > 0LL) {
                (void)add_umol_to_grid_layer(g, y, s, v);
                ch.gas_umol[static_cast<std::size_t>(y)][s] = 0LL;
                moved += v;
            }
        }
        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/GAS-FLUSH", ci, ch_oid, gg_oid,
                              static_cast<world::GasSpecies>(s), moved);
    }
}

inline void commit_local_flux_if_needed(world::World& w, const std::vector<tx::FluxReceipt>* out_flux,
                                        const std::vector<tx::FluxReceipt>& local_flux) {
    if (out_flux != nullptr || local_flux.empty()) return;
    if (w.flux_gate.commit_batch(local_flux, w.flux_gate.revision(), 0u).has_value()) {
        if (auto upgx = tx::serialize_upgx_batch(local_flux)) {
            w.last_upgx_batch = std::move(*upgx);
        }
    }
}

} // namespace

StableId hydro_chamber_flux_owner(const world::World& w, std::uint32_t ci) noexcept {
    if (ci < w.Hcal.chambers.size() && !w.Hcal.chambers[ci].id.is_null()) {
        return w.Hcal.chambers[ci].id;
    }
    return StableId{0x4843414Cull, static_cast<std::uint64_t>(ci) + 1ull};
}

StableId surge_grid_flux_owner(ChunkCoord3D cc) noexcept {
    return chunk_flux_owner(0x53475244ull, cc);
}

StableId gas_grid_flux_owner(ChunkCoord3D cc) noexcept {
    return chunk_flux_owner(0x47475244ull, cc);
}

StableId chamber_wall_flux_owner(const world::World& w, std::uint32_t ci) noexcept {
    const StableId ch_oid = hydro_chamber_flux_owner(w, ci);
    return StableId{0x57414C4Cull, (ch_oid.lo ^ (ch_oid.hi * 0x9E3779B97F4A7C15ull)) | 1ull};
}

std::int64_t chamber_gas_heat_capacity_mJ_per_mK(const world::HydroChamberNode& c) noexcept {
    const std::uint64_t cap_mL = static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, c.capacity_mL));
    const WideInt128 q = wide_div_u(wide_mul_u64(cap_mL, 1'206ull), wide_from_u64(1'000'000ull));
    return std::max<std::int64_t>(1'000LL, static_cast<std::int64_t>(q.lo));
}

std::int64_t chamber_wall_heat_capacity_mJ_per_mK(const world::HydroChamberNode& c) noexcept {
    return 10LL * chamber_gas_heat_capacity_mJ_per_mK(c);
}

std::int64_t total_hydro_thermal_energy_mJ(const world::World& w) noexcept {
    std::int64_t total = 0LL;
    for (const auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        if (grid.active) total += sum_grid_thermal_mJ(grid);
    }
    for (std::size_t ci = 0u; ci < w.Hcal.chambers.size(); ++ci) {
        const auto& ch = w.Hcal.chambers[ci];
        total += chamber_wall_energy_mJ_exact(ch);
        bool has_grid = false;
        for (const auto& [cc, grid] : w.Hcal.gas_grids) {
            (void)cc;
            if (grid.active && grid.parent_chamber_idx == ci) {
                has_grid = true;
                break;
            }
        }
        if (!has_grid) total += chamber_gas_energy_mJ_exact(ch);
    }
    return total;
}

std::int64_t total_hydro_water_mL(const world::World& w) noexcept {
    std::int64_t total = 0;
    for (const auto& ch : w.Hcal.chambers)
        total += ch.water_mL;
    for (const auto& [cc, grid] : w.Hcal.surge_grids) {
        for (std::int64_t cell_mL : grid.water_mL)
            total += cell_mL;
    }
    return total;
}

std::int64_t total_hydro_dissolved_mass_mg(const world::World& w) noexcept {
    std::int64_t total = 0;
    for (const auto& ch : w.Hcal.chambers)
        total += ch.dissolved_mass_mg;
    return total;
}

std::int64_t total_hydro_water_and_ice_mass_mg(const world::World& w) noexcept {
    std::int64_t total_mg = total_hydro_water_mL(w) * 1'000LL;
    for (const auto& ch : w.Hcal.chambers)
        total_mg += ch.ice_mass_mg;
    return total_mg;
}

void step_hydrology(world::World& w, std::int32_t dt_ticks, std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    const std::size_t n_ch = w.Hcal.chambers.size();
    const std::size_t n_ed = w.Hcal.conduits.size();

    // Pass 1: Update Boyle's-law sealed air-bell pressures, settle silt, and capture immutable chamber snapshot (§8.1)
    const std::int32_t silt_settle = static_cast<std::int32_t>(
        std::max<std::int64_t>(1LL, (121'242LL * static_cast<std::int64_t>(dt_ticks) + 1'500'000LL) / 3'000'000LL));
    std::vector<std::int64_t> snap_water(n_ch, 0LL);
    std::vector<std::int64_t> snap_level(n_ch, 0LL);
    std::vector<std::int64_t> snap_head(n_ch, 0LL);
    std::vector<std::int64_t> snap_room(n_ch, 0LL);
    std::vector<std::int32_t> snap_silt(n_ch, 0);
    std::vector<std::int64_t> snap_gas(n_ch, 0LL);
    std::vector<std::int64_t> snap_dissolved(n_ch, 0LL);
    std::vector<std::int32_t> snap_pH(n_ch, 1894);

    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(n_ch); ++ci) {
        auto& ch = w.Hcal.chambers[ci];
        if (ch.sealed && !ch.vented) {
            const std::int64_t n_tot = chamber_gas_total_umol(w, ci, ch);
            snap_gas[ci] = n_tot;
            ch.pressure_Pa = sealed_air_bell_pressure_for_water(ch, n_tot, ch.water_mL);
        } else {
            ch.pressure_Pa = 101'325;
        }
        if (ch.silt_turbidity_q16 > 0) {
            ch.silt_turbidity_q16 = std::max<std::int32_t>(0, ch.silt_turbidity_q16 - silt_settle);
        }
        snap_water[ci] = std::max<std::int64_t>(0LL, ch.water_mL);
        snap_level[ci] = chamber_water_level_for_mm(ch, snap_water[ci]);
        snap_head[ci] = chamber_piezo_head_mm(ch);
        snap_room[ci] = std::max<std::int64_t>(0LL, ch.capacity_mL - snap_water[ci]);
        snap_silt[ci] = ch.silt_turbidity_q16;
        snap_dissolved[ci] = std::max<std::int64_t>(0LL, ch.dissolved_mass_mg);
        snap_pH[ci] = ch.pH_q8;
    }

    // Pass 2: Snapshot-simultaneous evaluation of all 5 hydraulic edge models in ascending ConnectionId order
    struct PendingEdgeFlux {
        std::uint32_t donor_ci{0u};
        std::uint32_t recv_ci{0u};
        std::int64_t raw_mL{0LL};
        std::int64_t transfer_mL{0LL};
        bool a_to_b{true};
        bool sluice_surge_r4{false};
        bool active{false};
    };
    std::vector<PendingEdgeFlux> pending(n_ed);
    std::vector<WideInt128> sum_out(n_ch, wide_from_u64(0ull));
    std::vector<WideInt128> sum_in(n_ch, wide_from_u64(0ull));

    for (std::size_t ei = 0; ei < n_ed; ++ei) {
        auto& edge = w.Hcal.conduits[ei];
        if (edge.node_a >= n_ch || edge.node_b >= n_ch) continue;
        const auto& a = w.Hcal.chambers[edge.node_a];
        const auto& b = w.Hcal.chambers[edge.node_b];

        const std::int64_t dh = snap_head[edge.node_a] - snap_head[edge.node_b];
        if (dh == 0) {
            edge.last_water_flux_mL = 0;
            continue;
        }

        const bool a_to_b = (dh > 0);
        const std::uint32_t donor_ci = a_to_b ? edge.node_a : edge.node_b;
        const std::uint32_t recv_ci = a_to_b ? edge.node_b : edge.node_a;
        const auto& donor = a_to_b ? a : b;
        const auto& recv = a_to_b ? b : a;
        const std::int64_t abs_dh = a_to_b ? dh : -dh;

        const std::int64_t base_c = std::max<std::int64_t>(0LL, edge.conductance);
        const std::int64_t eff_c =
            (edge.aperture_u16 < 65535u)
                ? static_cast<std::int64_t>(wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(base_c),
                                                                    static_cast<std::uint64_t>(edge.aperture_u16)),
                                                       wide_from_u64(65535ull))
                                                .lo)
                : base_c;

        std::int64_t q_rate = 0;
        if (eff_c > 0) {
            switch (edge.model) {
            case world::HydraulicEdgeModelId::FreeSurfaceWeir: {
                const std::int64_t h_up = snap_level[donor_ci] - edge.crest_y_mm;
                if (h_up > 0) {
                    const std::uint64_t sq = static_cast<std::uint64_t>(isqrt64(static_cast<std::uint64_t>(h_up)));
                    const WideInt128 num =
                        wide_mul(wide_mul_u64(static_cast<std::uint64_t>(eff_c), static_cast<std::uint64_t>(h_up)),
                                 wide_from_u64(sq));
                    const WideInt128 q = wide_div_u(num, wide_from_u64(1000ull));
                    q_rate = (q.hi != 0ull || q.lo > 0x7FFFFFFFFFFFFFFFull) ? 0x7FFFFFFFFFFFFFFFLL
                                                                            : static_cast<std::int64_t>(q.lo);
                }
                break;
            }
            case world::HydraulicEdgeModelId::SubmergedOrifice:
            case world::HydraulicEdgeModelId::PressurizedPipe:
            case world::HydraulicEdgeModelId::SluiceGate: {
                const std::uint64_t sq = static_cast<std::uint64_t>(isqrt64(static_cast<std::uint64_t>(abs_dh)));
                const WideInt128 q = wide_mul_u64(static_cast<std::uint64_t>(eff_c), sq);
                q_rate = (q.hi != 0ull || q.lo > 0x7FFFFFFFFFFFFFFFull) ? 0x7FFFFFFFFFFFFFFFLL
                                                                        : static_cast<std::int64_t>(q.lo);
                break;
            }
            case world::HydraulicEdgeModelId::DarcySeepage: {
                // Laminar porous seepage: q = -K * grad H (linear in |dH|, scaled per 1,000 mm head)
                const WideInt128 num =
                    wide_mul_u64(static_cast<std::uint64_t>(eff_c), static_cast<std::uint64_t>(abs_dh));
                const WideInt128 q = wide_div_u(num, wide_from_u64(1000ull));
                q_rate = (q.hi != 0ull || q.lo > 0x7FFFFFFFFFFFFFFFull) ? 0x7FFFFFFFFFFFFFFFLL
                                                                        : static_cast<std::int64_t>(q.lo);
                break;
            }
            }
        }

        const WideInt128 vol_num = wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, q_rate)),
                                                static_cast<std::uint64_t>(dt_ticks));
        const WideInt128 vol_q = wide_div_u(vol_num, wide_from_u64(static_cast<std::uint64_t>(kWorldTicksPerSecond)));
        std::int64_t raw_mL = (vol_q.hi != 0ull || vol_q.lo > 0x7FFFFFFFFFFFFFFFull)
                                  ? 0x7FFFFFFFFFFFFFFFLL
                                  : static_cast<std::int64_t>(vol_q.lo);
        raw_mL = std::clamp<std::int64_t>(raw_mL, 0LL, std::min(snap_water[donor_ci], snap_room[recv_ci]));

        // Equilibrium / sealed Boyle's-law air-bell back-pressure clamp (§8.1):
        // Prevent transferring more water than equalizes total piezometric head H_recv <= H_donor.
        if (raw_mL > 0) {
            const std::int64_t d_w0 = snap_water[donor_ci];
            const std::int64_t r_w0 = snap_water[recv_ci];
            const std::int64_t h_d_post = chamber_piezo_head_for_water_mm(donor, snap_gas[donor_ci], d_w0 - raw_mL);
            const std::int64_t h_r_post = chamber_piezo_head_for_water_mm(recv, snap_gas[recv_ci], r_w0 + raw_mL);
            if (h_r_post > h_d_post) {
                std::int64_t lo = 0LL;
                std::int64_t hi = raw_mL;
                for (int iter = 0; iter < 40 && lo < hi; ++iter) {
                    const std::int64_t mid = lo + (hi - lo + 1LL) / 2LL;
                    const std::int64_t hd = chamber_piezo_head_for_water_mm(donor, snap_gas[donor_ci], d_w0 - mid);
                    const std::int64_t hr = chamber_piezo_head_for_water_mm(recv, snap_gas[recv_ci], r_w0 + mid);
                    if (hr <= hd) {
                        lo = mid;
                    } else {
                        hi = mid - 1LL;
                    }
                }
                raw_mL = lo;
            }
        }

        const bool sluice_surge = (edge.model == world::HydraulicEdgeModelId::SluiceGate && edge.aperture_u16 > 0u &&
                                   abs_dh > 350LL && raw_mL > 0);
        bool recv_is_r4 = false;
        if (sluice_surge) {
            if (auto rit = w.Rcal.regions.find(recv.chunk);
                rit != w.Rcal.regions.end() && rit->second.tier == world::RealizationTier::R4) {
                recv_is_r4 = true;
            } else if (w.Hcal.surge_grids.count(recv.chunk)) {
                recv_is_r4 = true;
            }
        }

        pending[ei] = PendingEdgeFlux{donor_ci, recv_ci, raw_mL, raw_mL, a_to_b, sluice_surge && recv_is_r4, true};
        if (raw_mL > 0) {
            sum_out[donor_ci] = wide_add(sum_out[donor_ci], wide_from_u64(static_cast<std::uint64_t>(raw_mL)));
            if (!(sluice_surge && recv_is_r4)) {
                sum_in[recv_ci] = wide_add(sum_in[recv_ci], wide_from_u64(static_cast<std::uint64_t>(raw_mL)));
            }
        }
    }

    // Pass 3: Proportional scaling in ascending ConnectionId order so no donor goes negative and no receiver overflows
    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(n_ch); ++ci) {
        const WideInt128 avail_w = wide_from_u64(static_cast<std::uint64_t>(snap_water[ci]));
        if (wide_cmp_u(sum_out[ci], avail_w) <= 0) continue;
        std::int64_t assigned = 0LL;
        for (std::size_t ei = 0; ei < n_ed; ++ei) {
            auto& p = pending[ei];
            if (!p.active || p.donor_ci != ci || p.transfer_mL <= 0) continue;
            const WideInt128 scaled =
                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(p.transfer_mL)), avail_w), sum_out[ci]);
            p.transfer_mL = static_cast<std::int64_t>(scaled.lo);
            assigned += p.transfer_mL;
        }
        std::int64_t rem = snap_water[ci] - assigned;
        for (std::size_t ei = 0; ei < n_ed && rem > 0; ++ei) {
            auto& p = pending[ei];
            if (!p.active || p.donor_ci != ci || p.raw_mL <= p.transfer_mL) continue;
            const std::int64_t add = std::min<std::int64_t>(rem, p.raw_mL - p.transfer_mL);
            p.transfer_mL += add;
            rem -= add;
        }
    }

    // Recompute sum_in after donor scaling before applying receiver capacity scaling
    std::fill(sum_in.begin(), sum_in.end(), wide_from_u64(0ull));
    for (std::size_t ei = 0; ei < n_ed; ++ei) {
        const auto& p = pending[ei];
        if (!p.active || p.transfer_mL <= 0 || p.sluice_surge_r4) continue;
        sum_in[p.recv_ci] = wide_add(sum_in[p.recv_ci], wide_from_u64(static_cast<std::uint64_t>(p.transfer_mL)));
    }
    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(n_ch); ++ci) {
        const WideInt128 room_w = wide_from_u64(static_cast<std::uint64_t>(snap_room[ci]));
        if (wide_cmp_u(sum_in[ci], room_w) <= 0) continue;
        std::int64_t assigned = 0LL;
        std::vector<std::int64_t> pre_recv_cap(n_ed, 0LL);
        for (std::size_t ei = 0; ei < n_ed; ++ei) {
            auto& p = pending[ei];
            if (!p.active || p.recv_ci != ci || p.sluice_surge_r4 || p.transfer_mL <= 0) continue;
            pre_recv_cap[ei] = p.transfer_mL;
            const WideInt128 scaled =
                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(p.transfer_mL)), room_w), sum_in[ci]);
            p.transfer_mL = static_cast<std::int64_t>(scaled.lo);
            assigned += p.transfer_mL;
        }
        std::int64_t rem = snap_room[ci] - assigned;
        for (std::size_t ei = 0; ei < n_ed && rem > 0; ++ei) {
            auto& p = pending[ei];
            if (!p.active || p.recv_ci != ci || p.sluice_surge_r4 || pre_recv_cap[ei] <= p.transfer_mL) continue;
            const std::int64_t add = std::min<std::int64_t>(rem, pre_recv_cap[ei] - p.transfer_mL);
            p.transfer_mL += add;
            rem -= add;
        }
    }

    // Pass 4: Seed ConservationGate from pre-commit snapshot, commit transfers & FluxReceipts in ascending ei order
    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(n_ch); ++ci) {
        (void)ensure_water_owner_seeded(w, hydro_chamber_flux_owner(w, ci), snap_water[ci]);
    }
    for (std::size_t ei = 0; ei < n_ed; ++ei) {
        auto& edge = w.Hcal.conduits[ei];
        const auto& p = pending[ei];
        if (!p.active) continue;
        if (p.transfer_mL <= 0) {
            edge.last_water_flux_mL = 0;
            continue;
        }
        auto& donor = w.Hcal.chambers[p.donor_ci];
        auto& recv = w.Hcal.chambers[p.recv_ci];
        const std::int64_t transfer_mL = p.transfer_mL;

        // Advect suspended silt proportionally to water transfer (AP5-A1)
        if (snap_silt[p.donor_ci] > 0 && snap_water[p.donor_ci] > 0 && donor.silt_turbidity_q16 > 0) {
            const std::int64_t raw_silt =
                (static_cast<std::int64_t>(snap_silt[p.donor_ci]) * transfer_mL) / snap_water[p.donor_ci];
            const std::int64_t adv_silt = std::min<std::int64_t>(donor.silt_turbidity_q16, raw_silt);
            donor.silt_turbidity_q16 =
                std::max<std::int32_t>(0, donor.silt_turbidity_q16 - static_cast<std::int32_t>(adv_silt));
            recv.silt_turbidity_q16 =
                std::min<std::int32_t>(121'242, recv.silt_turbidity_q16 + static_cast<std::int32_t>(adv_silt));
        }

        if (p.sluice_surge_r4) {
            if (inject_flash_flood_surge(w, p.donor_ci, recv.chunk, 16, 16, transfer_mL, p.recv_ci, &flux_vec)) {
                edge.last_water_flux_mL = p.a_to_b ? transfer_mL : -transfer_mL;
            } else {
                edge.last_water_flux_mL = 0;
            }
        } else {
            const StableId d_oid = hydro_chamber_flux_owner(w, p.donor_ci);
            const StableId r_oid = hydro_chamber_flux_owner(w, p.recv_ci);
            const std::int64_t recv_water_pre = std::max<std::int64_t>(0LL, recv.water_mL);
            if (snap_dissolved[p.donor_ci] > 0 && snap_water[p.donor_ci] > 0 && donor.dissolved_mass_mg > 0) {
                const WideInt128 mnum = wide_mul_u64(static_cast<std::uint64_t>(snap_dissolved[p.donor_ci]),
                                                     static_cast<std::uint64_t>(transfer_mL));
                const WideInt128 mq =
                    wide_div_u(mnum, wide_from_u64(static_cast<std::uint64_t>(snap_water[p.donor_ci])));
                const std::int64_t raw_mg = (mq.hi != 0ull || mq.lo > 0x7FFFFFFFFFFFFFFFull)
                                                ? donor.dissolved_mass_mg
                                                : static_cast<std::int64_t>(mq.lo);
                const std::int64_t adv_mg = std::min<std::int64_t>(donor.dissolved_mass_mg, raw_mg);
                if (adv_mg > 0) {
                    (void)ensure_flux_owner_seeded(w, d_oid, tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd,
                                                   snap_dissolved[p.donor_ci]);
                    (void)ensure_flux_owner_seeded(w, r_oid, tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd,
                                                   snap_dissolved[p.recv_ci]);
                    flux_vec.push_back(tx::FluxReceipt{
                        make_hydro_flux_tx(w, "ISLWE/FLUX/AMD-ADV", static_cast<std::uint32_t>(ei)),
                        StableId{0x434F4E44ull, static_cast<std::uint64_t>(ei) + 1ull}, d_oid, r_oid, w.Omega.now.ticks,
                        tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd, adv_mg});
                    donor.dissolved_mass_mg -= adv_mg;
                    recv.dissolved_mass_mg += adv_mg;
                }
            }
            if (snap_pH[p.donor_ci] != recv.pH_q8) {
                const std::int64_t den = recv_water_pre + transfer_mL;
                if (den > 0) {
                    const WideInt128 w_num = wide_add(
                        wide_mul_u64(static_cast<std::uint64_t>(recv_water_pre),
                                     static_cast<std::uint64_t>(std::max<std::int32_t>(0, recv.pH_q8))),
                        wide_mul_u64(static_cast<std::uint64_t>(transfer_mL),
                                     static_cast<std::uint64_t>(std::max<std::int32_t>(0, snap_pH[p.donor_ci]))));
                    const WideInt128 w_avg = wide_div_u(w_num, wide_from_u64(static_cast<std::uint64_t>(den)));
                    recv.pH_q8 = std::clamp<std::int32_t>(static_cast<std::int32_t>(w_avg.lo), 563, 3584);
                }
            }
            flux_vec.push_back(
                tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/HYDRO", static_cast<std::uint32_t>(ei)),
                                StableId{0x434F4E44ull, static_cast<std::uint64_t>(ei) + 1ull}, d_oid, r_oid,
                                w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, transfer_mL});
            donor.water_mL -= transfer_mL;
            recv.water_mL += transfer_mL;
            edge.last_water_flux_mL = p.a_to_b ? transfer_mL : -transfer_mL;
        }
    }

    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(n_ch); ++ci) {
        update_sealed_air_bell_pressure(w, ci, w.Hcal.chambers[ci]);
    }

    if (out_flux == nullptr && !local_flux.empty()) {
        if (w.flux_gate.commit_batch(local_flux, w.flux_gate.revision(), 0u).has_value()) {
            if (auto upgx = tx::serialize_upgx_batch(local_flux)) {
                w.last_upgx_batch = std::move(*upgx);
            }
        }
    }
}

bool inject_flash_flood_surge(world::World& w, std::uint32_t donor_chamber_idx, ChunkCoord3D chunk, int cell_x,
                              int cell_z, std::int64_t volume_mL, std::uint32_t target_sump_idx,
                              std::vector<tx::FluxReceipt>* out_flux) {
    if (donor_chamber_idx >= w.Hcal.chambers.size() || target_sump_idx >= w.Hcal.chambers.size()) return false;
    auto& donor = w.Hcal.chambers[donor_chamber_idx];
    const std::int64_t take = std::clamp<std::int64_t>(volume_mL, 0LL, donor.water_mL);
    if (take <= 0) return false;

    auto& grid = w.Hcal.surge_grids[chunk];
    std::int64_t pre_grid_mL = 0LL;
    for (std::int64_t c : grid.water_mL)
        pre_grid_mL += std::max<std::int64_t>(0LL, c);

    const StableId d_oid = hydro_chamber_flux_owner(w, donor_chamber_idx);
    const StableId sg_oid = surge_grid_flux_owner(chunk);
    const bool seeded_ok =
        ensure_water_owner_seeded(w, d_oid, donor.water_mL) && ensure_water_owner_seeded(w, sg_oid, pre_grid_mL);

    grid.chunk = chunk;
    grid.target_sump_node = target_sump_idx;
    grid.active = true;
    const int cx = std::clamp(cell_x, 0, 31);
    const int cz = std::clamp(cell_z, 0, 31);
    donor.water_mL -= take;
    grid.water_mL[static_cast<std::size_t>(cz) * 32u + static_cast<std::size_t>(cx)] += take;

    const tx::FluxReceipt rc{make_hydro_flux_tx(w, "ISLWE/FLUX/SURGE-IN", donor_chamber_idx),
                             sg_oid,
                             d_oid,
                             sg_oid,
                             w.Omega.now.ticks,
                             tx::ConservedQuantity::WaterMilliliters,
                             0u,
                             take};
    if (out_flux != nullptr) {
        out_flux->push_back(rc);
    } else if (seeded_ok) {
        const std::array<tx::FluxReceipt, 1> batch{rc};
        if (w.flux_gate.commit_batch(batch, w.flux_gate.revision(), 0u).has_value()) {
            if (auto upgx = tx::serialize_upgx_batch(batch)) {
                w.last_upgx_batch = std::move(*upgx);
            }
        }
    }
    return true;
}

bool trigger_aquifer_flood(world::World& w, std::uint32_t donor_chamber_idx, ChunkCoord3D target_chunk,
                           std::int64_t volume_mL, std::uint32_t target_sump_idx) {
    if (donor_chamber_idx >= w.Hcal.chambers.size() || target_sump_idx >= w.Hcal.chambers.size()) return false;
    const Vec3Mm loc_mm{target_chunk.x * kChunkExtentMm + 16'384LL, target_chunk.y * kChunkExtentMm + 12'000LL,
                        target_chunk.z * kChunkExtentMm + 16'384LL};
    w.Theta.append_event(w.Omega.now, world::WorldEventType::AquiferFlood, StableId{},
                         w.Hcal.chambers[donor_chamber_idx].id, target_chunk, loc_mm,
                         "Aquifer flood breach surged into subterranean chamber");
    w.M.chunks[target_chunk].chunk = target_chunk;
    w.M.chunks[target_chunk].wetness_u16 = 65535u;
    bool is_r4 = w.Hcal.surge_grids.count(target_chunk) > 0u;
    if (!is_r4) {
        if (auto rit = w.Rcal.regions.find(target_chunk);
            rit != w.Rcal.regions.end() && rit->second.tier == world::RealizationTier::R4) {
            is_r4 = true;
        }
    }
    if (is_r4) {
        return inject_flash_flood_surge(w, donor_chamber_idx, target_chunk, 16, 16, volume_mL, target_sump_idx);
    }
    auto& donor = w.Hcal.chambers[donor_chamber_idx];
    auto& recv = w.Hcal.chambers[target_sump_idx];
    const std::int64_t room = std::max<std::int64_t>(0LL, recv.capacity_mL - recv.water_mL);
    const std::int64_t take = std::clamp<std::int64_t>(volume_mL, 0LL, std::min(donor.water_mL, room));
    if (take > 0) {
        const StableId d_oid = hydro_chamber_flux_owner(w, donor_chamber_idx);
        const StableId r_oid = hydro_chamber_flux_owner(w, target_sump_idx);
        const bool seeded_ok =
            ensure_water_owner_seeded(w, d_oid, donor.water_mL) && ensure_water_owner_seeded(w, r_oid, recv.water_mL);
        donor.water_mL -= take;
        recv.water_mL += take;
        if (seeded_ok) {
            const std::array<tx::FluxReceipt, 1> batch{
                tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/AQUIFER", donor_chamber_idx), r_oid, d_oid, r_oid,
                                w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, take}};
            if (w.flux_gate.commit_batch(batch, w.flux_gate.revision(), 0u).has_value()) {
                if (auto upgx = tx::serialize_upgx_batch(batch)) {
                    w.last_upgx_batch = std::move(*upgx);
                }
            }
        }
    }
    return take > 0;
}

world::FlashFloodGrid& enable_coupled_surge_grid(world::World& w, ChunkCoord3D chunk, std::uint32_t target_sump_idx) {
    auto& grid = w.Hcal.surge_grids[chunk];
    grid.chunk = chunk;
    grid.target_sump_node = target_sump_idx;
    grid.active = true;
    return grid;
}

Vec3Mm compute_surge_drag_force_mN(const world::FlashFloodGrid& grid, int cell_x, int cell_z, Vec3Mm entity_vel_mm_s,
                                   std::int32_t cross_section_cm2) noexcept {
    if (!grid.active || cross_section_cm2 <= 0) return Vec3Mm{};
    const int cx = std::clamp(cell_x, 0, 31);
    const int cz = std::clamp(cell_z, 0, 31);
    const std::size_t idx = static_cast<std::size_t>(cz) * 32u + static_cast<std::size_t>(cx);
    const std::int64_t cell_mL = grid.water_mL[idx];
    const std::int64_t h_um = surge_volume_mL_to_h_um(cell_mL);
    if (h_um <= 1'000LL) return Vec3Mm{}; // <= 1 mm film exerts negligible drag

    const std::int64_t depth_mm = std::max<std::int64_t>(1LL, h_um / 1'000LL);
    std::int64_t vw_x = 0LL;
    std::int64_t vw_z = 0LL;
    if (grid.hu_mm2_s[idx] != 0LL || grid.hv_mm2_s[idx] != 0LL) {
        const std::uint64_t h_den = static_cast<std::uint64_t>(std::max<std::int64_t>(1'000LL, h_um));
        vw_x = std::clamp<std::int64_t>(signed_div_trunc_128(wide_mul_i64(grid.hu_mm2_s[idx], 1'000LL), h_den),
                                        -12'000LL, 12'000LL);
        vw_z = std::clamp<std::int64_t>(signed_div_trunc_128(wide_mul_i64(grid.hv_mm2_s[idx], 1'000LL), h_den),
                                        -12'000LL, 12'000LL);
    } else {
        // Legacy fallback when pre-5B WLD5 momentum fields are zero
        const std::int64_t net_fx_mL =
            static_cast<std::int64_t>(grid.flux_e_mL[idx]) - static_cast<std::int64_t>(grid.flux_w_mL[idx]);
        const std::int64_t net_fz_mL =
            static_cast<std::int64_t>(grid.flux_s_mL[idx]) - static_cast<std::int64_t>(grid.flux_n_mL[idx]);
        const std::int64_t denom_h = std::max<std::int64_t>(50LL, depth_mm);
        vw_x = std::clamp<std::int64_t>((net_fx_mL * 20LL) / denom_h, -12'000LL, 12'000LL);
        vw_z = std::clamp<std::int64_t>((net_fz_mL * 20LL) / denom_h, -12'000LL, 12'000LL);
    }

    const std::int64_t dv_x = vw_x - entity_vel_mm_s.x;
    const std::int64_t dv_y = -entity_vel_mm_s.y;
    const std::int64_t dv_z = vw_z - entity_vel_mm_s.z;
    const std::uint64_t speed2 = static_cast<std::uint64_t>(dv_x * dv_x + dv_y * dv_y + dv_z * dv_z);
    const std::int64_t speed_mm_s = static_cast<std::int64_t>(isqrt64(speed2));
    if (speed_mm_s <= 0) return Vec3Mm{};

    // Scale submerged cross-section up to full area at 1,200 mm submergence
    const std::int64_t sub_num = std::min<std::int64_t>(1200LL, depth_mm);
    const std::int64_t a_eff_cm2 =
        std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(cross_section_cm2) * sub_num) / 1200LL);

    // F_mN = 0.5 * rho(1000) * Cd(1.1) * A_m2 * |dv| * dv = (55 * A_cm2 * |dv|_mm_s * dv_mm_s) / 1,000,000
    const std::int64_t coeff = 55LL * a_eff_cm2 * speed_mm_s;
    auto scale_axis = [coeff](std::int64_t dv_axis) noexcept -> std::int64_t {
        const bool neg = (dv_axis < 0);
        const std::uint64_t abs_dv = static_cast<std::uint64_t>(neg ? -dv_axis : dv_axis);
        const WideInt128 prod = wide_mul_u64(static_cast<std::uint64_t>(coeff), abs_dv);
        const std::int64_t mag = static_cast<std::int64_t>(wide_div_u(prod, wide_from_u64(1'000'000ull)).lo);
        return neg ? -mag : mag;
    };
    return Vec3Mm{scale_axis(dv_x), scale_axis(dv_y), scale_axis(dv_z)};
}

std::uint32_t apply_surge_drag_to_jolt_bodies(const world::World& w, physics::JoltDebrisWorld& debris,
                                              std::int32_t dt_ticks) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.surge_grids.empty() || debris.dynamic_shard_count() == 0u) return 0u;

    const auto shards = debris.snapshot_shards();
    std::uint32_t affected = 0u;
    for (const auto& st : shards) {
        if (st.mass_g <= 0 || st.volume_mm3 <= 0) continue;
        const ChunkCoord3D cc{floor_div(st.pos_mm.x, kChunkExtentMm), floor_div(st.pos_mm.y, kChunkExtentMm),
                              floor_div(st.pos_mm.z, kChunkExtentMm)};
        const auto git = w.Hcal.surge_grids.find(cc);
        if (git == w.Hcal.surge_grids.end() || !git->second.active) continue;
        const auto& grid = git->second;
        const std::int64_t lx_mm = floor_mod(st.pos_mm.x, kChunkExtentMm);
        const std::int64_t lz_mm = floor_mod(st.pos_mm.z, kChunkExtentMm);
        const int gx = std::clamp(static_cast<int>(lx_mm / 1024LL), 0, 31);
        const int gz = std::clamp(static_cast<int>(lz_mm / 1024LL), 0, 31);
        const std::size_t idx = static_cast<std::size_t>(gz) * 32u + static_cast<std::size_t>(gx);
        const std::int64_t h_um = surge_volume_mL_to_h_um(grid.water_mL[idx]);
        if (h_um <= 1'000LL) continue;
        const std::int64_t depth_mm = h_um / 1'000LL;
        const std::int64_t floor_y_mm = cc.y * kChunkExtentMm + static_cast<std::int64_t>(grid.floor_mm[idx]);
        if (st.pos_mm.y > floor_y_mm + depth_mm + 1'000LL) continue;

        // Cross-sectional area estimate from cube root of shard volume: L_mm^2 / 100 -> cm^2
        const std::int64_t side_mm =
            static_cast<std::int64_t>(icbrt64(static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, st.volume_mm3))));
        const std::int32_t area_cm2 =
            static_cast<std::int32_t>(std::clamp<std::int64_t>((side_mm * side_mm) / 100LL, 10LL, 50'000LL));
        const Vec3Mm f_mN = compute_surge_drag_force_mN(grid, gx, gz, st.vel_mm_s, area_cm2);
        if (f_mN.x == 0 && f_mN.y == 0 && f_mN.z == 0) continue;

        // Fluid velocity in mm/s for non-overshoot impulse clamp
        std::int64_t vw_x = 0LL;
        std::int64_t vw_z = 0LL;
        if (grid.hu_mm2_s[idx] != 0LL || grid.hv_mm2_s[idx] != 0LL) {
            const std::uint64_t h_den = static_cast<std::uint64_t>(std::max<std::int64_t>(1'000LL, h_um));
            vw_x = std::clamp<std::int64_t>(signed_div_trunc_128(wide_mul_i64(grid.hu_mm2_s[idx], 1'000LL), h_den),
                                            -12'000LL, 12'000LL);
            vw_z = std::clamp<std::int64_t>(signed_div_trunc_128(wide_mul_i64(grid.hv_mm2_s[idx], 1'000LL), h_den),
                                            -12'000LL, 12'000LL);
        }

        auto clamp_imp = [&](std::int64_t f_axis_mN, std::int64_t dv_axis_mm_s) noexcept -> std::int64_t {
            const std::int64_t raw_imp = signed_div_trunc_128(wide_mul_i64(f_axis_mN, dt_ticks),
                                                              static_cast<std::uint64_t>(kWorldTicksPerSecond));
            const std::int64_t max_imp = static_cast<std::int64_t>(
                wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(st.mass_g),
                                        static_cast<std::uint64_t>(dv_axis_mm_s < 0 ? -dv_axis_mm_s : dv_axis_mm_s)),
                           wide_from_u64(1'000ull))
                    .lo);
            return std::clamp<std::int64_t>(raw_imp, -max_imp, max_imp);
        };
        const Vec3Mm imp_mNs{clamp_imp(f_mN.x, vw_x - st.vel_mm_s.x), clamp_imp(f_mN.y, -st.vel_mm_s.y),
                             clamp_imp(f_mN.z, vw_z - st.vel_mm_s.z)};
        if (imp_mNs.x != 0 || imp_mNs.y != 0 || imp_mNs.z != 0) {
            if (debris.apply_linear_impulse_mNs(st.object_id, imp_mNs)) {
                ++affected;
            }
        }
    }
    return affected;
}

namespace {

inline constexpr std::int64_t kMaxHllDepthUm = 200'000'000LL; // 200 m safety cap
inline constexpr std::int64_t kMaxHllVelMmS = 12'000LL;       // 12 m/s safety cap
inline constexpr std::int64_t kHllGravityMmS2 = 9'810LL;      // g = 9.81 m/s^2
inline constexpr std::int64_t kHllHalfGravityMmS2 = 4'905LL;

struct HllFaceResult {
    std::int64_t dV_mL{0LL};   // positive: L -> R across face
    std::int64_t F_hun{0LL};   // normal momentum flux (mm^3/s^2)
    std::int64_t F_hut{0LL};   // tangential momentum flux (mm^3/s^2)
    std::int64_t hL_s_um{0LL}; // Audusse reconstructed left depth (um)
    std::int64_t hR_s_um{0LL}; // Audusse reconstructed right depth (um)
};

inline std::int64_t hll_pressure_mm3_s2(std::int64_t h_um) noexcept {
    if (h_um <= 0) return 0LL;
    const std::uint64_t uh = static_cast<std::uint64_t>(std::min<std::int64_t>(h_um, kMaxHllDepthUm));
    const WideInt128 h2 = wide_mul_u64(uh, uh);
    const WideInt128 p = wide_mul(wide_from_u64(static_cast<std::uint64_t>(kHllHalfGravityMmS2)), h2);
    if (p.hi == 0ull) return static_cast<std::int64_t>(p.lo / 1'000'000ull);
    return static_cast<std::int64_t>(wide_div_u(p, wide_from_u64(1'000'000ull)).lo);
}

inline std::int64_t hll_wave_speed_mm_s(std::int64_t h_um) noexcept {
    if (h_um <= 0) return 0LL;
    const std::uint64_t uh = static_cast<std::uint64_t>(std::min<std::int64_t>(h_um, kMaxHllDepthUm));
    // c [mm/s] = sqrt(g_mm_s2 * h_mm) = isqrt(9810 * h_um * 1000) / 1000
    const WideInt128 arg = wide_mul_u64(static_cast<std::uint64_t>(kHllGravityMmS2) * 1'000ull, uh);
    return static_cast<std::int64_t>(isqrt128(arg) / 1'000ull);
}

inline std::int64_t hll_vel_mm_s(std::int64_t h_um, std::int64_t q_mm2_s) noexcept {
    if (h_um < 1'000LL || q_mm2_s == 0LL) return 0LL; // Dry-cell desingularization (<= 1 mm) & zero fast path
    return std::clamp<std::int64_t>(
        signed_div_trunc_128(wide_mul_i64(q_mm2_s, 1'000LL), static_cast<std::uint64_t>(h_um)), -kMaxHllVelMmS,
        kMaxHllVelMmS);
}

inline HllFaceResult eval_hll_face(std::int64_t zL_um, std::int64_t hL_um, std::int64_t unL, std::int64_t utL,
                                   std::int64_t zR_um, std::int64_t hR_um, std::int64_t unR, std::int64_t utR,
                                   std::int64_t dt_sub_ticks) noexcept {
    HllFaceResult out{};
    if (hL_um <= 0 && hR_um <= 0) return out;

    // Audusse hydrostatic reconstruction (exact lake-at-rest over arbitrary bed steps)
    const std::int64_t z_star = std::max(zL_um, zR_um);
    const std::int64_t hL_s = std::clamp<std::int64_t>(zL_um + hL_um - z_star, 0LL, kMaxHllDepthUm);
    const std::int64_t hR_s = std::clamp<std::int64_t>(zR_um + hR_um - z_star, 0LL, kMaxHllDepthUm);
    out.hL_s_um = hL_s;
    out.hR_s_um = hR_s;
    if (hL_s <= 0 && hR_s <= 0) return out;

    const std::int64_t cL = hll_wave_speed_mm_s(hL_s);
    const std::int64_t cR = hll_wave_speed_mm_s(hR_s);
    std::int64_t sL = 0LL;
    std::int64_t sR = 0LL;
    if (hL_s == 0) {
        sL = unR - 2LL * cR;
        sR = unR + cR;
    } else if (hR_s == 0) {
        sL = unL - cL;
        sR = unL + 2LL * cL;
    } else {
        sL = std::min(unL - cL, unR - cR);
        sR = std::max(unL + cL, unR + cR);
    }

    const std::int64_t f_hL = (hL_s > 0) ? signed_div_trunc_128(wide_mul_i64(hL_s, unL), 1'000ull) : 0LL;
    const std::int64_t f_hR = (hR_s > 0) ? signed_div_trunc_128(wide_mul_i64(hR_s, unR), 1'000ull) : 0LL;
    const std::int64_t pL = hll_pressure_mm3_s2(hL_s);
    const std::int64_t pR = hll_pressure_mm3_s2(hR_s);
    const std::int64_t f_hunL = (hL_s > 0) ? (signed_div_trunc_128(wide_mul_i64(f_hL, unL), 1ull) + pL) : 0LL;
    const std::int64_t f_hunR = (hR_s > 0) ? (signed_div_trunc_128(wide_mul_i64(f_hR, unR), 1ull) + pR) : 0LL;
    const std::int64_t f_hutL = (hL_s > 0) ? signed_div_trunc_128(wide_mul_i64(f_hL, utL), 1ull) : 0LL;
    const std::int64_t f_hutR = (hR_s > 0) ? signed_div_trunc_128(wide_mul_i64(f_hR, utR), 1ull) : 0LL;

    std::int64_t F_h = 0LL;
    if (sL >= 0) {
        F_h = f_hL;
        out.F_hun = f_hunL;
        out.F_hut = f_hutL;
    } else if (sR <= 0) {
        F_h = f_hR;
        out.F_hun = f_hunR;
        out.F_hut = f_hutR;
    } else {
        const std::uint64_t denom = static_cast<std::uint64_t>(sR - sL);
        const WideInt128 sL_sR = wide_mul_i64(sL, sR);
        // Mass flux F_h (mm^2/s)
        const WideInt128 fh_lin = wide_sub(wide_mul_i64(sR, f_hL), wide_mul_i64(sL, f_hR));
        const std::int64_t fh_diff_mm = signed_div_trunc_128(wide_mul_i64(hR_s - hL_s, 1LL), 1'000ull);
        const WideInt128 fh_num = wide_add(fh_lin, wide_mul_i64(signed_div_trunc_128(sL_sR, 1ull), fh_diff_mm));
        F_h = signed_div_trunc_128(fh_num, denom);
        // Normal momentum flux F_hun (mm^3/s^2)
        const WideInt128 fn_lin = wide_sub(wide_mul_i64(sR, f_hunL), wide_mul_i64(sL, f_hunR));
        const WideInt128 fn_num = wide_add(fn_lin, wide_mul_i64(signed_div_trunc_128(sL_sR, 1ull), f_hR - f_hL));
        out.F_hun = signed_div_trunc_128(fn_num, denom);
        // Tangential momentum flux F_hut (mm^3/s^2)
        const std::int64_t hutL = (hL_s > 0) ? signed_div_trunc_128(wide_mul_i64(hL_s, utL), 1'000ull) : 0LL;
        const std::int64_t hutR = (hR_s > 0) ? signed_div_trunc_128(wide_mul_i64(hR_s, utR), 1'000ull) : 0LL;
        const WideInt128 ft_lin = wide_sub(wide_mul_i64(sR, f_hutL), wide_mul_i64(sL, f_hutR));
        const WideInt128 ft_num = wide_add(ft_lin, wide_mul_i64(signed_div_trunc_128(sL_sR, 1ull), hutR - hutL));
        out.F_hut = signed_div_trunc_128(ft_num, denom);
    }

    // dV_mL = F_h [mm^2/s] * 1024 [mm] * dt_sub_ticks / (1000 * 120,000)
    out.dV_mL = signed_div_trunc_128(wide_mul_i64(F_h, 1'024LL * dt_sub_ticks), 120'000'000ull);
    return out;
}

} // namespace

void step_flash_flood_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                            std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.surge_grids.empty()) return;

    // Parallel Jacobi snapshot across all resident surge grids: workers read strictly from immutable
    // grid snapshots and emit per-grid delta/spill buffers merged in canonical sorted ChunkCoord3D order
    // (100% bit-identical across 1T..NT and exact 1 mL conservation, §8.1).
    std::vector<ChunkCoord3D> keys;
    std::vector<world::FlashFloodGrid*> grids;
    keys.reserve(w.Hcal.surge_grids.size());
    grids.reserve(w.Hcal.surge_grids.size());
    bool any_active = false;
    for (auto& [cc, grid] : w.Hcal.surge_grids) {
        keys.push_back(cc);
        grids.push_back(&grid);
        if (grid.active) any_active = true;
    }
    if (!any_active) return;

    // Clear per-tick acoustic steam-hiss flag on resident Psi entries for active surge grids
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        if (!grids[gi]->active) continue;
        if (auto pit = w.Psi.chunks.find(keys[gi]); pit != w.Psi.chunks.end()) {
            pit->second.steam_hiss_this_tick = false;
        }
    }

    // Seed F2 FlashFloodGrid accounts ONCE from pre-step balances before mutating any cells (§4.2)
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        std::int64_t pre_sum = 0LL;
        for (std::int64_t v : grids[gi]->water_mL)
            pre_sum += std::max<std::int64_t>(0LL, v);
        (void)ensure_water_owner_seeded(w, surge_grid_flux_owner(keys[gi]), pre_sum);
    }

    // Compute global max wave speed for CFL <= 0.45 substepping (dx = 1024 mm, 1 s = 120,000 ticks -> 0.45*dx*120k =
    // 55,296,000)
    std::int64_t max_wave_mm_s = 1LL;
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        const auto& grid = *grids[gi];
        if (!grid.active) continue;
        for (std::size_t idx = 0u; idx < 32u * 32u; ++idx) {
            const std::int64_t mL = grid.water_mL[idx];
            if (mL <= 0) continue;
            const std::int64_t h_um = surge_volume_mL_to_h_um(mL);
            const std::int64_t c = hll_wave_speed_mm_s(h_um);
            const std::int64_t u = hll_vel_mm_s(h_um, grid.hu_mm2_s[idx]);
            const std::int64_t v = hll_vel_mm_s(h_um, grid.hv_mm2_s[idx]);
            const std::int64_t wmax = std::max(u < 0 ? -u : u, v < 0 ? -v : v) + c;
            if (wmax > max_wave_mm_s) max_wave_mm_s = wmax;
        }
    }
    const std::int64_t dt_cfl_ticks = std::max<std::int64_t>(1LL, 55'296'000LL / max_wave_mm_s);
    const int substeps = std::clamp<int>(
        static_cast<int>((static_cast<std::int64_t>(dt_ticks) + dt_cfl_ticks - 1LL) / dt_cfl_ticks), 1, 16);
    const std::int64_t dt_base = static_cast<std::int64_t>(dt_ticks) / substeps;
    const std::int64_t dt_rem = static_cast<std::int64_t>(dt_ticks) % substeps;

    struct SpillDelta {
        ChunkCoord3D target_cc{};
        std::size_t target_idx{0};
        std::int64_t amount_mL{0};
    };
    struct GridScratch {
        std::array<std::int64_t, 32 * 32> self_delta{};
        std::array<std::int64_t, 32 * 32> next_hu{};
        std::array<std::int64_t, 32 * 32> next_hv{};
        std::array<std::int64_t, 32 * 32> acc_flux_n{};
        std::array<std::int64_t, 32 * 32> acc_flux_s{};
        std::array<std::int64_t, 32 * 32> acc_flux_e{};
        std::array<std::int64_t, 32 * 32> acc_flux_w{};
        std::vector<SpillDelta> external_spills;
    };
    std::vector<GridScratch> scratches(grids.size());
    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;
    std::vector<std::map<ChunkCoord3D, std::int64_t>> sub_spills(grids.size());

    // Clear per-grid flux accumulators once for the full step
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        if (!grids[gi]->active) continue;
        grids[gi]->flux_n_mL.fill(0);
        grids[gi]->flux_s_mL.fill(0);
        grids[gi]->flux_e_mL.fill(0);
        grids[gi]->flux_w_mL.fill(0);
    }

    // Pre-fetch 4 horizontal neighbor surge grids (+X, -X, +Z, -Z) once per grid (eliminates map::find in cell loop)
    struct SurgeNeighbors {
        std::array<const world::FlashFloodGrid*, 4> gptr{};
    };
    std::vector<SurgeNeighbors> surge_nbs(grids.size());
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        const ChunkCoord3D cc = keys[gi];
        const std::array<ChunkCoord3D, 4> tccs = {
            {ChunkCoord3D{cc.x + 1, cc.y, cc.z}, ChunkCoord3D{cc.x - 1, cc.y, cc.z}, ChunkCoord3D{cc.x, cc.y, cc.z + 1},
             ChunkCoord3D{cc.x, cc.y, cc.z - 1}}};
        for (std::size_t d = 0u; d < 4u; ++d) {
            if (auto it = w.Hcal.surge_grids.find(tccs[d]); it != w.Hcal.surge_grids.end()) {
                surge_nbs[gi].gptr[d] = &it->second;
            }
        }
    }

    for (int sub = 0; sub < substeps; ++sub) {
        const std::int64_t dt_sub_ticks = dt_base + ((sub < dt_rem) ? 1LL : 0LL);
        if (dt_sub_ticks <= 0) continue;

        auto eval_grid = [&](std::size_t gi) {
            const ChunkCoord3D cc = keys[gi];
            const auto& grid = *grids[gi];
            const auto& snb = surge_nbs[gi];
            auto& sc = scratches[gi];
            sc.self_delta.fill(0LL);
            sc.external_spills.clear();
            if (!grid.active) {
                sc.next_hu = grid.hu_mm2_s;
                sc.next_hv = grid.hv_mm2_s;
                return;
            }

            auto sample_cell = [&](int nx, int nz, bool is_x_face, std::int64_t z_self_um, std::int64_t h_self_um,
                                   std::int64_t un_self, std::int64_t ut_self, ChunkCoord3D& out_cc,
                                   std::size_t& out_idx, bool& out_valid, std::int64_t& out_z_um,
                                   std::int64_t& out_h_um, std::int64_t& out_un, std::int64_t& out_ut) {
                ChunkCoord3D ncc = cc;
                int tx = nx;
                int tz = nz;
                const world::FlashFloodGrid* ngrid = &grid;
                if (tx < 0) {
                    --ncc.x;
                    tx = 31;
                    ngrid = snb.gptr[1];
                } else if (tx > 31) {
                    ++ncc.x;
                    tx = 0;
                    ngrid = snb.gptr[0];
                } else if (tz < 0) {
                    --ncc.z;
                    tz = 31;
                    ngrid = snb.gptr[3];
                } else if (tz > 31) {
                    ++ncc.z;
                    tz = 0;
                    ngrid = snb.gptr[2];
                }
                if (ngrid == nullptr) {
                    // Reflective closed wall boundary when no neighbor chunk surge grid is resident
                    out_valid = false;
                    out_cc = cc;
                    out_idx = 0u;
                    out_z_um = z_self_um;
                    out_h_um = h_self_um;
                    out_un = -un_self;
                    out_ut = ut_self;
                    return;
                }
                const std::size_t ni = static_cast<std::size_t>(tz) * 32u + static_cast<std::size_t>(tx);
                out_valid = true;
                out_cc = ncc;
                out_idx = ni;
                out_z_um = static_cast<std::int64_t>(ngrid->floor_mm[ni]) * 1'000LL;
                out_h_um = surge_volume_mL_to_h_um(ngrid->water_mL[ni]);
                const std::int64_t u_nb = hll_vel_mm_s(out_h_um, ngrid->hu_mm2_s[ni]);
                const std::int64_t v_nb = hll_vel_mm_s(out_h_um, ngrid->hv_mm2_s[ni]);
                out_un = is_x_face ? u_nb : v_nb;
                out_ut = is_x_face ? v_nb : u_nb;
            };

            for (int z = 0; z < 32; ++z) {
                for (int x = 0; x < 32; ++x) {
                    const std::size_t idx = static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x);
                    const std::int64_t cur_mL = std::max<std::int64_t>(0LL, grid.water_mL[idx]);
                    const std::int64_t z_self_um = static_cast<std::int64_t>(grid.floor_mm[idx]) * 1'000LL;
                    const std::int64_t h_self_um = surge_volume_mL_to_h_um(cur_mL);
                    const std::int64_t u_self = hll_vel_mm_s(h_self_um, grid.hu_mm2_s[idx]);
                    const std::int64_t v_self = hll_vel_mm_s(h_self_um, grid.hv_mm2_s[idx]);

                    // Fast dry-interior skip: check if cell and all 4 immediate neighbors are dry
                    ChunkCoord3D e_cc{}, w_cc{}, s_cc{}, n_cc{};
                    std::size_t e_idx = 0, w_idx = 0, s_idx = 0, n_idx = 0;
                    bool e_ok = false, w_ok = false, s_ok = false, n_ok = false;
                    std::int64_t ez = 0, eh = 0, eu = 0, ev = 0;
                    std::int64_t wz = 0, wh = 0, wu = 0, wv = 0;
                    std::int64_t sz = 0, sh = 0, sv = 0, su = 0;
                    std::int64_t nz = 0, nh = 0, nv = 0, nu = 0;
                    sample_cell(x + 1, z, true, z_self_um, h_self_um, u_self, v_self, e_cc, e_idx, e_ok, ez, eh, eu,
                                ev);
                    sample_cell(x - 1, z, true, z_self_um, h_self_um, u_self, v_self, w_cc, w_idx, w_ok, wz, wh, wu,
                                wv);
                    sample_cell(x, z + 1, false, z_self_um, h_self_um, v_self, u_self, s_cc, s_idx, s_ok, sz, sh, sv,
                                su);
                    sample_cell(x, z - 1, false, z_self_um, h_self_um, v_self, u_self, n_cc, n_idx, n_ok, nz, nh, nv,
                                nu);

                    if (h_self_um == 0 && eh == 0 && wh == 0 && sh == 0 && nh == 0) {
                        sc.next_hu[idx] = 0LL;
                        sc.next_hv[idx] = 0LL;
                        continue;
                    }

                    const HllFaceResult fe =
                        eval_hll_face(z_self_um, h_self_um, u_self, v_self, ez, eh, eu, ev, dt_sub_ticks);
                    const HllFaceResult fw =
                        eval_hll_face(wz, wh, wu, wv, z_self_um, h_self_um, u_self, v_self, dt_sub_ticks);
                    const HllFaceResult fs =
                        eval_hll_face(z_self_um, h_self_um, v_self, u_self, sz, sh, sv, su, dt_sub_ticks);
                    const HllFaceResult fn =
                        eval_hll_face(nz, nh, nv, nu, z_self_um, h_self_um, v_self, u_self, dt_sub_ticks);

                    // Donor-owned positivity-preserving mass outflow transfer
                    if (cur_mL > 0) {
                        std::int64_t out_e = (e_ok && fe.dV_mL > 0) ? fe.dV_mL : 0LL;
                        std::int64_t out_w = (w_ok && fw.dV_mL < 0) ? -fw.dV_mL : 0LL;
                        std::int64_t out_s = (s_ok && fs.dV_mL > 0) ? fs.dV_mL : 0LL;
                        std::int64_t out_n = (n_ok && fn.dV_mL < 0) ? -fn.dV_mL : 0LL;
                        const std::int64_t sum_out = out_e + out_w + out_s + out_n;
                        if (sum_out > cur_mL) {
                            const WideInt128 scale_num = wide_from_u64(static_cast<std::uint64_t>(cur_mL));
                            const WideInt128 scale_den = wide_from_u64(static_cast<std::uint64_t>(sum_out));
                            out_e = static_cast<std::int64_t>(
                                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(out_e)), scale_num),
                                           scale_den)
                                    .lo);
                            out_w = static_cast<std::int64_t>(
                                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(out_w)), scale_num),
                                           scale_den)
                                    .lo);
                            out_s = static_cast<std::int64_t>(
                                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(out_s)), scale_num),
                                           scale_den)
                                    .lo);
                            out_n = static_cast<std::int64_t>(
                                wide_div_u(wide_mul(wide_from_u64(static_cast<std::uint64_t>(out_n)), scale_num),
                                           scale_den)
                                    .lo);
                        }
                        const std::int64_t actual = out_e + out_w + out_s + out_n;
                        sc.self_delta[idx] -= actual;
                        auto add_to = [&](ChunkCoord3D tcc, std::size_t tidx, std::int64_t amt) {
                            if (amt <= 0) return;
                            if (tcc == cc) {
                                sc.self_delta[tidx] += amt;
                            } else {
                                sc.external_spills.push_back(SpillDelta{tcc, tidx, amt});
                            }
                        };
                        add_to(e_cc, e_idx, out_e);
                        add_to(w_cc, w_idx, out_w);
                        add_to(s_cc, s_idx, out_s);
                        add_to(n_cc, n_idx, out_n);
                        sc.acc_flux_e[idx] += out_e;
                        sc.acc_flux_w[idx] += out_w;
                        sc.acc_flux_s[idx] += out_s;
                        sc.acc_flux_n[idx] += out_n;
                    }

                    // Well-balanced Audusse momentum update: identically 0 at lake-at-rest over arbitrary uneven beds
                    const std::int64_t p_self = hll_pressure_mm3_s2(h_self_um);
                    const std::int64_t F_E_L = fe.F_hun + (p_self - hll_pressure_mm3_s2(fe.hL_s_um));
                    const std::int64_t F_W_R = fw.F_hun + (p_self - hll_pressure_mm3_s2(fw.hR_s_um));
                    const std::int64_t F_S_L = fs.F_hun + (p_self - hll_pressure_mm3_s2(fs.hL_s_um));
                    const std::int64_t F_N_R = fn.F_hun + (p_self - hll_pressure_mm3_s2(fn.hR_s_um));
                    const std::int64_t net_fx = (F_E_L - F_W_R) + (fs.F_hut - fn.F_hut);
                    const std::int64_t net_fz = (F_S_L - F_N_R) + (fe.F_hut - fw.F_hut);
                    constexpr std::uint64_t kMomDenom = 1'024ull * static_cast<std::uint64_t>(kWorldTicksPerSecond);
                    const std::int64_t d_hu = -signed_div_trunc_128(wide_mul_i64(net_fx, dt_sub_ticks), kMomDenom);
                    const std::int64_t d_hv = -signed_div_trunc_128(wide_mul_i64(net_fz, dt_sub_ticks), kMomDenom);
                    sc.next_hu[idx] = grid.hu_mm2_s[idx] + d_hu;
                    sc.next_hv[idx] = grid.hv_mm2_s[idx] + d_hv;
                }
            }
        };

        if (jobs && jobs->worker_count() > 1u && grids.size() > 1u) {
            jobs->parallel_for_deterministic(grids.size(), eval_grid);
        } else {
            for (std::size_t gi = 0; gi < grids.size(); ++gi)
                eval_grid(gi);
        }

        // Canonical deterministic merge in sorted ChunkCoord3D order
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            sub_spills[gi].clear();
        }
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            auto& grid = *grids[gi];
            const auto& sc = scratches[gi];
            for (std::size_t idx = 0; idx < 32u * 32u; ++idx) {
                grid.water_mL[idx] += sc.self_delta[idx];
            }
            for (const auto& sp : sc.external_spills) {
                auto& dst_grid = w.Hcal.surge_grids[sp.target_cc];
                dst_grid.water_mL[sp.target_idx] += sp.amount_mL;
                if (sp.amount_mL > 0) {
                    dst_grid.active = true;
                    sub_spills[gi][sp.target_cc] += sp.amount_mL;
                }
            }
        }
        // Emit per-substep cross-chunk F2-SPILL FluxReceipts so multi-substep pass-through stays non-negative in
        // ConservationGate
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            const StableId src_sg = surge_grid_flux_owner(keys[gi]);
            for (const auto& [tcc, amt] : sub_spills[gi]) {
                if (amt <= 0) continue;
                const StableId dst_sg = surge_grid_flux_owner(tcc);
                flux_vec.push_back(tx::FluxReceipt{
                    make_hydro_flux_tx(w, "ISLWE/FLUX/F2-SPILL", static_cast<std::uint32_t>(gi)), dst_sg, src_sg,
                    dst_sg, w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, amt});
            }
        }

        // Semi-implicit Manning bed friction (n = 0.035) & dry-cell / velocity-cap clamp
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            auto& grid = *grids[gi];
            const auto& sc = scratches[gi];
            if (!grid.active) continue;
            for (std::size_t idx = 0; idx < 32u * 32u; ++idx) {
                const std::int64_t h_um = surge_volume_mL_to_h_um(grid.water_mL[idx]);
                if (h_um < 1'000LL) {
                    grid.hu_mm2_s[idx] = 0LL;
                    grid.hv_mm2_s[idx] = 0LL;
                    continue;
                }
                const std::int64_t raw_hu = sc.next_hu[idx];
                const std::int64_t raw_hv = sc.next_hv[idx];
                if (raw_hu == 0LL && raw_hv == 0LL) {
                    grid.hu_mm2_s[idx] = 0LL;
                    grid.hv_mm2_s[idx] = 0LL;
                    continue;
                }
                const std::int64_t u = hll_vel_mm_s(h_um, raw_hu);
                const std::int64_t v = hll_vel_mm_s(h_um, raw_hv);
                const std::uint64_t sp2 = static_cast<std::uint64_t>(u * u + v * v);
                const std::int64_t speed_mm_s = static_cast<std::int64_t>(isqrt64(sp2));
                const std::int64_t h_mm = std::max<std::int64_t>(1LL, h_um / 1'000LL);
                const std::int64_t h13 = static_cast<std::int64_t>(
                    std::max<std::uint32_t>(1u, icbrt64(static_cast<std::uint64_t>(h_mm) * 1'000ull)));
                // g * n^2 = 9.81 * 0.035^2 = 0.01201725 -> 788 / 65536; factor = (788 * dt_sub * |v|) / (1200 * h *
                // h^(1/3))
                const WideInt128 f_num = wide_mul_u64(788ull * static_cast<std::uint64_t>(dt_sub_ticks),
                                                      static_cast<std::uint64_t>(speed_mm_s));
                const std::uint64_t f_den =
                    1'200ull * static_cast<std::uint64_t>(h_mm) * static_cast<std::uint64_t>(h13);
                const std::int64_t friction_q16 = static_cast<std::int64_t>(wide_div_u(f_num, wide_from_u64(f_den)).lo);
                const std::int64_t denom_q16 = 65'536LL + std::max<std::int64_t>(0LL, friction_q16);
                const std::int64_t hu_d =
                    signed_div_trunc_128(wide_mul_i64(raw_hu, 65'536LL), static_cast<std::uint64_t>(denom_q16));
                const std::int64_t hv_d =
                    signed_div_trunc_128(wide_mul_i64(raw_hv, 65'536LL), static_cast<std::uint64_t>(denom_q16));
                const std::int64_t max_q =
                    static_cast<std::int64_t>(wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(h_um),
                                                                      static_cast<std::uint64_t>(kMaxHllVelMmS)),
                                                         wide_from_u64(1'000ull))
                                                  .lo);
                grid.hu_mm2_s[idx] = std::clamp<std::int64_t>(hu_d, -max_q, max_q);
                grid.hv_mm2_s[idx] = std::clamp<std::int64_t>(hv_d, -max_q, max_q);
            }
        }
    }

    // Populate legacy directional flux diagnostics from substep totals
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        auto& grid = *grids[gi];
        auto& sc = scratches[gi];
        if (!grid.active) continue;
        for (std::size_t idx = 0; idx < 32u * 32u; ++idx) {
            grid.flux_n_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(sc.acc_flux_n[idx], 0x7FFFFFFFLL));
            grid.flux_s_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(sc.acc_flux_s[idx], 0x7FFFFFFFLL));
            grid.flux_e_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(sc.acc_flux_e[idx], 0x7FFFFFFFLL));
            grid.flux_w_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(sc.acc_flux_w[idx], 0x7FFFFFFFLL));
            sc.acc_flux_n[idx] = 0LL;
            sc.acc_flux_s[idx] = 0LL;
            sc.acc_flux_e[idx] = 0LL;
            sc.acc_flux_w[idx] = 0LL;
        }
    }

    // All per-substep F2-SPILL receipts were already emitted in canonical sorted (gi, tcc) order.

    for (auto& [cc, grid] : w.Hcal.surge_grids) {
        auto& nw = grid.water_mL;
        // Drain conservatively from lowest sump corner (31, 31) into receiving HydroGraph sump node
        if (grid.target_sump_node < w.Hcal.chambers.size() && nw[31u * 32u + 31u] > 0) {
            auto& sump = w.Hcal.chambers[grid.target_sump_node];
            const std::size_t drain_idx = 31u * 32u + 31u;
            const std::int64_t room = std::max<std::int64_t>(0LL, sump.capacity_mL - sump.water_mL);
            const std::int64_t drain =
                std::min({nw[drain_idx], room, std::max<std::int64_t>(1000LL, nw[drain_idx] / 4)});
            if (drain > 0) {
                std::int64_t pre_grid = 0LL;
                for (std::int64_t v : nw)
                    pre_grid += std::max<std::int64_t>(0LL, v);
                const std::int64_t prev_cell = nw[drain_idx];
                const std::int64_t rem_cell = prev_cell - drain;
                const StableId sg_oid = surge_grid_flux_owner(cc);
                const StableId sump_oid = hydro_chamber_flux_owner(w, grid.target_sump_node);
                (void)ensure_water_owner_seeded(w, sg_oid, pre_grid);
                (void)ensure_water_owner_seeded(w, sump_oid, sump.water_mL);
                nw[drain_idx] = rem_cell;
                if (prev_cell > 0) {
                    grid.hu_mm2_s[drain_idx] = signed_div_trunc_128(wide_mul_i64(grid.hu_mm2_s[drain_idx], rem_cell),
                                                                    static_cast<std::uint64_t>(prev_cell));
                    grid.hv_mm2_s[drain_idx] = signed_div_trunc_128(wide_mul_i64(grid.hv_mm2_s[drain_idx], rem_cell),
                                                                    static_cast<std::uint64_t>(prev_cell));
                }
                sump.water_mL += drain;
                flux_vec.push_back(tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/F2-DRAIN", grid.target_sump_node),
                                                   sump_oid, sg_oid, sump_oid, w.Omega.now.ticks,
                                                   tx::ConservedQuantity::WaterMilliliters, 0u, drain});
            }
        }

        std::int64_t total_rem = 0;
        for (std::int64_t v : nw)
            total_rem += v;
        if (total_rem > 0) {
            grid.active = true;
            bool extinguished_any = false;
            for (auto& fire : w.Rho.fires) {
                if (!fire.active || fire.gas_zone != 0) continue;
                const bool same_sump = (fire.chamber_index == grid.target_sump_node);
                const bool same_chunk =
                    (fire.chamber_index < w.Hcal.chambers.size() && w.Hcal.chambers[fire.chamber_index].chunk == cc);
                if (same_sump || same_chunk) {
                    fire.active = false;
                    extinguished_any = true;
                }
            }
            if (extinguished_any) {
                auto& psi = w.Psi.chunks[cc];
                psi.chunk = cc;
                psi.steam_hiss_this_tick = true;
                auto& surf = w.M.chunks[cc];
                surf.chunk = cc;
                surf.wetness_u16 = 65535u;
            }
        } else {
            grid.active = false;
            grid.hu_mm2_s.fill(0LL);
            grid.hv_mm2_s.fill(0LL);
        }
    }
    if (out_flux == nullptr && !local_flux.empty()) {
        if (w.flux_gate.commit_batch(local_flux, w.flux_gate.revision(), 0u).has_value()) {
            if (auto upgx = tx::serialize_upgx_batch(local_flux)) {
                w.last_upgx_batch = std::move(*upgx);
            }
        }
    }
}

world::SpatialGasGrid& enable_spatial_gas_grid(world::World& w, ChunkCoord3D chunk, std::uint32_t parent_chamber_idx,
                                               std::int32_t draft_vx_mm_s, std::int32_t draft_vz_mm_s) {
    auto it = w.Hcal.gas_grids.find(chunk);
    if (it != w.Hcal.gas_grids.end() && it->second.active) {
        it->second.draft_vx_mm_s = draft_vx_mm_s;
        it->second.draft_vz_mm_s = draft_vz_mm_s;
        return it->second;
    }
    bool parent_already_has_grid = false;
    for (const auto& [cc, existing] : w.Hcal.gas_grids) {
        if (cc == chunk) continue;
        if (existing.active && existing.parent_chamber_idx == parent_chamber_idx) {
            parent_already_has_grid = true;
            break;
        }
    }

    auto& grid = w.Hcal.gas_grids[chunk];
    grid.chunk = chunk;
    grid.parent_chamber_idx = parent_chamber_idx;
    grid.draft_vx_mm_s = draft_vx_mm_s;
    grid.draft_vz_mm_s = draft_vz_mm_s;
    grid.active = true;

    std::array<std::array<std::int64_t, 8>, 3> base_zones{};
    std::int64_t e_gas = 0LL;
    if (parent_chamber_idx < w.Hcal.chambers.size()) {
        // Move parent chamber gas into the R4 spatial grid without duplicating moles (exact 1 umol conservation).
        base_zones = w.Hcal.chambers[parent_chamber_idx].gas_umol;
        w.Hcal.chambers[parent_chamber_idx].gas_umol = {};
        if (!parent_already_has_grid) {
            e_gas = chamber_gas_energy_mJ_exact(w.Hcal.chambers[parent_chamber_idx]);
            const std::int64_t per = e_gas / static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
            const std::int64_t rem = e_gas - per * static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
            grid.thermal_mJ.fill(per);
            grid.thermal_mJ[0] += rem;
        } else {
            grid.thermal_mJ.fill(0LL);
        }
    } else {
        for (int y = 0; y < 3; ++y) {
            base_zones[static_cast<std::size_t>(y)] = {780'000, 209'000, 10'000, 1'000, 0, 0, 0, 0};
        }
        constexpr std::int64_t kStandaloneE = 1'206LL * 286'000LL;
        constexpr std::int64_t kPer = kStandaloneE / static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
        constexpr std::int64_t kRem =
            kStandaloneE - kPer * static_cast<std::int64_t>(world::SpatialGasGrid::kCellCount);
        grid.thermal_mJ.fill(kPer);
        grid.thermal_mJ[0] += kRem;
    }

    for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
        for (std::size_t s = 0; s < 8u; ++s) {
            const std::int64_t total = std::max<std::int64_t>(0LL, base_zones[static_cast<std::size_t>(y)][s]);
            if (total > 0) {
                (void)add_umol_to_grid_layer(grid, y, s, total);
            }
        }
    }

    const bool gate_active = (w.Omega.now.ticks > 0LL || w.flux_gate.revision() > w.level_bookings);
    if (gate_active && parent_chamber_idx < w.Hcal.chambers.size()) {
        const StableId ch_oid = hydro_chamber_flux_owner(w, parent_chamber_idx);
        const StableId gg_oid = gas_grid_flux_owner(chunk);
        std::vector<tx::FluxReceipt> promo_flux;
        for (std::size_t s = 0u; s < 8u; ++s) {
            const std::int64_t s_tot = std::max<std::int64_t>(0LL, base_zones[0][s]) +
                                       std::max<std::int64_t>(0LL, base_zones[1][s]) +
                                       std::max<std::int64_t>(0LL, base_zones[2][s]);
            if (s_tot > 0LL && !ch_oid.is_null()) {
                (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::GasMicromoles,
                                               static_cast<std::uint32_t>(s), s_tot);
                (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::GasMicromoles,
                                               static_cast<std::uint32_t>(s), 0LL);
                emit_gas_flux_checked(w, promo_flux, "ISLWE/FLUX/R4-GAS-IN", parent_chamber_idx, ch_oid, gg_oid,
                                      static_cast<world::GasSpecies>(s), s_tot);
            }
        }
        if (!parent_already_has_grid && e_gas > 0LL && !ch_oid.is_null()) {
            (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                           e_gas);
            (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, 0LL);
            const std::int64_t ch_bal =
                w.flux_gate.balance(ch_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal);
            const bool has_exo_or_latent =
                (w.flux_gate.balance(ch_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeAmdExotherm) > 0LL ||
                 w.flux_gate.balance(ch_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeLatentFusion) > 0LL);
            if (ch_bal < e_gas && has_exo_or_latent) {
                // Both receipts take the same number. No save keeps the balances, so a loaded world books one receipt
                // here where one that was not left books two, and the next number is part of the hash of the world.
                const std::uint64_t number = w.next_flux_tx_ordinal;
                if (ch_bal > 0LL) {
                    emit_heat_flux_checked(w, promo_flux, "ISLWE/FLUX/R4-HEAT-IN", parent_chamber_idx, ch_oid, gg_oid,
                                           ch_bal);
                }
                w.next_flux_tx_ordinal = number;
                emit_heat_flux_checked(w, promo_flux, "ISLWE/FLUX/R4-HEAT-EXO", parent_chamber_idx, StableId{}, gg_oid,
                                       e_gas - ch_bal);
            } else {
                emit_heat_flux_checked(w, promo_flux, "ISLWE/FLUX/R4-HEAT-IN", parent_chamber_idx, ch_oid, gg_oid,
                                       e_gas);
            }
        } else if (parent_already_has_grid) {
            (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, 0LL);
        }
        commit_local_flux_if_needed(w, nullptr, promo_flux);
    }
    return grid;
}

std::int64_t total_spatial_gas_umol(const world::World& w, world::GasSpecies sp) noexcept {
    const std::size_t si = static_cast<std::size_t>(sp);
    if (si >= 8u) return 0LL;
    std::int64_t tot = 0;
    for (const auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        for (const auto& cell : grid.gas_umol)
            tot += cell[si];
    }
    return tot;
}

std::int64_t total_world_gas_umol(const world::World& w, world::GasSpecies sp) noexcept {
    const std::size_t si = static_cast<std::size_t>(sp);
    if (si >= 8u) return 0LL;
    std::int64_t tot = 0;
    for (const auto& ch : w.Hcal.chambers) {
        for (int z = 0; z < 3; ++z) {
            tot += ch.gas_umol[static_cast<std::size_t>(z)][si];
        }
    }
    return tot + total_spatial_gas_umol(w, sp);
}

void step_spatial_gas_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                            std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.gas_grids.empty()) return;
    const std::int64_t dt_ms = std::max<std::int64_t>(1LL, floor_div(dt_ticks, kTicksPerMillisecond));

    std::vector<ChunkCoord3D> keys;
    std::vector<world::SpatialGasGrid*> grids;
    keys.reserve(w.Hcal.gas_grids.size());
    grids.reserve(w.Hcal.gas_grids.size());
    for (auto& [cc, grid] : w.Hcal.gas_grids) {
        keys.push_back(cc);
        grids.push_back(&grid);
    }

    struct GasBoundarySpill {
        ChunkCoord3D target_cc{};
        std::size_t target_idx{0};
        std::uint8_t species{0};
        std::int64_t amount_umol{0};
    };
    struct HeatBoundarySpill {
        ChunkCoord3D target_cc{};
        std::size_t target_idx{0};
        std::int64_t amount_mJ{0};
    };
    struct GasGridScratch {
        std::array<std::array<std::int64_t, 8>, world::SpatialGasGrid::kCellCount> self_delta{};
        std::array<std::int64_t, world::SpatialGasGrid::kCellCount> heat_delta{};
        std::vector<GasBoundarySpill> external_spills;
        std::vector<HeatBoundarySpill> external_heat_spills;
    };
    // Stack-allocate scratch when only one grid is resident (avoids a ~55 KiB heap alloc/free every tick).
    GasGridScratch single_scratch{};
    std::vector<GasGridScratch> multi_scratches;
    GasGridScratch* scratches_ptr = &single_scratch;
    if (grids.size() > 1u) {
        multi_scratches.resize(grids.size());
        scratches_ptr = multi_scratches.data();
    }

    constexpr int kDX = world::SpatialGasGrid::kDimX;
    constexpr int kDY = world::SpatialGasGrid::kDimY;
    constexpr int kDZ = world::SpatialGasGrid::kDimZ;
    constexpr std::size_t kLayerStride = static_cast<std::size_t>(kDX) * static_cast<std::size_t>(kDZ);

    // Precompute vertical buoyancy constants once per tick (exempt bulk air N2/O2, AP4-B2).
    std::array<std::int64_t, 8> buoy_bp_tbl{};
    std::array<int, 8> buoy_dy_tbl{};
    for (std::size_t si = 0; si < 8u; ++si) {
        const bool is_bulk_air = (si == static_cast<std::size_t>(world::GasSpecies::N2) ||
                                  si == static_cast<std::size_t>(world::GasSpecies::O2));
        const std::int32_t dm = kMolarMassCenti[si] - 2897;
        const std::int32_t abs_dm = (dm < 0) ? -dm : dm;
        if (!is_bulk_air && abs_dm >= 50) {
            buoy_bp_tbl[si] = std::min<std::int64_t>(1600LL, (static_cast<std::int64_t>(abs_dm) * dt_ms) / 80LL);
            buoy_dy_tbl[si] = (dm > 0) ? -1 : 1;
        }
    }

    auto find_active_nb = [&](ChunkCoord3D tcc) noexcept -> const world::SpatialGasGrid* {
        if (grids.size() == 1u) return nullptr;
        const auto it = w.Hcal.gas_grids.find(tcc);
        return (it != w.Hcal.gas_grids.end() && it->second.active) ? &it->second : nullptr;
    };

    // Pre-fetch all 6 chunk face neighbors (+X, -X, +Z, -Z, +Y, -Y) once per grid.
    struct GridNeighbors {
        std::array<ChunkCoord3D, 6> tcc{};
        std::array<const world::SpatialGasGrid*, 6> gptr{};
    };
    GridNeighbors single_nb{};
    std::vector<GridNeighbors> multi_nbs;
    GridNeighbors* nbs_ptr = &single_nb;
    if (grids.size() > 1u) {
        multi_nbs.resize(grids.size());
        nbs_ptr = multi_nbs.data();
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            const ChunkCoord3D cc = keys[gi];
            nbs_ptr[gi].tcc = {{ChunkCoord3D{cc.x + 1, cc.y, cc.z}, ChunkCoord3D{cc.x - 1, cc.y, cc.z},
                                ChunkCoord3D{cc.x, cc.y, cc.z + 1}, ChunkCoord3D{cc.x, cc.y, cc.z - 1},
                                ChunkCoord3D{cc.x, cc.y + 1, cc.z}, ChunkCoord3D{cc.x, cc.y - 1, cc.z}}};
            for (std::size_t d = 0; d < 6u; ++d) {
                nbs_ptr[gi].gptr[d] = find_active_nb(nbs_ptr[gi].tcc[d]);
            }
        }
    } else {
        const ChunkCoord3D cc = keys[0];
        single_nb.tcc = {{ChunkCoord3D{cc.x + 1, cc.y, cc.z}, ChunkCoord3D{cc.x - 1, cc.y, cc.z},
                          ChunkCoord3D{cc.x, cc.y, cc.z + 1}, ChunkCoord3D{cc.x, cc.y, cc.z - 1},
                          ChunkCoord3D{cc.x, cc.y + 1, cc.z}, ChunkCoord3D{cc.x, cc.y - 1, cc.z}}};
    }

    auto eval_gas_grid = [&](std::size_t gi) {
        const auto& grid = *grids[gi];
        auto& sc = scratches_ptr[gi];
        if (!grid.active) return;
        const auto& gnb = nbs_ptr[gi];

        // Horizontal upwind draft fraction (in basis points / 10000) + isotropic diffusion
        const std::int64_t diff_bp = std::min<std::int64_t>(250LL, std::max<std::int64_t>(20LL, (dt_ms * 2LL)));
        const std::int64_t adv_x_bp =
            std::clamp<std::int64_t>((static_cast<std::int64_t>(grid.draft_vx_mm_s) * dt_ms) / 205LL, -1200LL, 1200LL);
        const std::int64_t adv_z_bp =
            std::clamp<std::int64_t>((static_cast<std::int64_t>(grid.draft_vz_mm_s) * dt_ms) / 205LL, -1200LL, 1200LL);
        const std::array<std::int64_t, 4> adv_bp = {{
            adv_x_bp > 0 ? adv_x_bp : 0LL,
            adv_x_bp < 0 ? -adv_x_bp : 0LL,
            adv_z_bp > 0 ? adv_z_bp : 0LL,
            adv_z_bp < 0 ? -adv_z_bp : 0LL,
        }};

        const bool has_adv = (adv_x_bp != 0LL || adv_z_bp != 0LL);

        for (int y = 0; y < kDY; ++y) {
            const bool y_ext_up = (y + 1 == kDY && gnb.gptr[4] != nullptr);
            const bool y_ext_dn = (y == 0 && gnb.gptr[5] != nullptr);
            std::array<std::int64_t, 8> v_bp_y{};
            for (std::size_t si = 0; si < 8u; ++si) {
                const int dy = buoy_dy_tbl[si];
                if ((dy < 0 && (y > 0 || y_ext_dn)) || (dy > 0 && (y + 1 < kDY || y_ext_up))) {
                    v_bp_y[si] = buoy_bp_tbl[si];
                }
            }
            for (int z = 0; z < kDZ; ++z) {
                const bool z_int = (z > 0 && z + 1 < kDZ);
                for (int x = 0; x < kDX; ++x) {
                    const std::size_t ci = world::SpatialGasGrid::cell_index(x, y, z);
                    const auto& cell_gas = grid.gas_umol[ci];
                    const std::int64_t cur_q = grid.thermal_mJ[ci];
                    if (z_int && x > 0 && x + 1 < kDX && !has_adv && !y_ext_up && !y_ext_dn) {
                        const auto& c_px = grid.gas_umol[ci + 1u];
                        const auto& c_nx = grid.gas_umol[ci - 1u];
                        const auto& c_pz = grid.gas_umol[ci + static_cast<std::size_t>(kDX)];
                        const auto& c_nz = grid.gas_umol[ci - static_cast<std::size_t>(kDX)];
                        for (std::size_t si = 0; si < 8u; ++si) {
                            const std::int64_t cur = cell_gas[si];
                            if (cur <= 0) continue;
                            const std::int64_t px = c_px[si];
                            const std::int64_t nx = c_nx[si];
                            const std::int64_t pz = c_pz[si];
                            const std::int64_t nz = c_nz[si];
                            const std::int64_t vbp = v_bp_y[si];
                            const bool h_uniform = (((cur ^ px) | (cur ^ nx) | (cur ^ pz) | (cur ^ nz)) == 0LL);
                            if (h_uniform && vbp == 0LL) continue;
                            // When !has_adv, 4 * diff_bp + max_buoy_bp <= 4*250 + 1600 = 2600 <= 10000, so sum_out <=
                            // cur.
                            std::int64_t sum_out = 0LL;
                            if (!h_uniform) {
                                if (cur > px) {
                                    const std::int64_t r0 = ((cur - px) * diff_bp) / 10000LL;
                                    if (r0 > 0) {
                                        sc.self_delta[ci + 1u][si] += r0;
                                        sum_out += r0;
                                    }
                                }
                                if (cur > nx) {
                                    const std::int64_t r1 = ((cur - nx) * diff_bp) / 10000LL;
                                    if (r1 > 0) {
                                        sc.self_delta[ci - 1u][si] += r1;
                                        sum_out += r1;
                                    }
                                }
                                if (cur > pz) {
                                    const std::int64_t r2 = ((cur - pz) * diff_bp) / 10000LL;
                                    if (r2 > 0) {
                                        sc.self_delta[ci + static_cast<std::size_t>(kDX)][si] += r2;
                                        sum_out += r2;
                                    }
                                }
                                if (cur > nz) {
                                    const std::int64_t r3 = ((cur - nz) * diff_bp) / 10000LL;
                                    if (r3 > 0) {
                                        sc.self_delta[ci - static_cast<std::size_t>(kDX)][si] += r3;
                                        sum_out += r3;
                                    }
                                }
                            }
                            if (vbp > 0LL) {
                                const std::int64_t rv = (cur * vbp) / 10000LL;
                                if (rv > 0) {
                                    sc.self_delta[(buoy_dy_tbl[si] < 0) ? (ci - kLayerStride) : (ci + kLayerStride)]
                                                 [si] += rv;
                                    sum_out += rv;
                                }
                            }
                            if (sum_out > 0) sc.self_delta[ci][si] -= sum_out;
                        }
                        if (cur_q > 0LL) {
                            const std::int64_t q_px = grid.thermal_mJ[ci + 1u];
                            const std::int64_t q_nx = grid.thermal_mJ[ci - 1u];
                            const std::int64_t q_pz = grid.thermal_mJ[ci + static_cast<std::size_t>(kDX)];
                            const std::int64_t q_nz = grid.thermal_mJ[ci - static_cast<std::size_t>(kDX)];
                            const std::int64_t q_py = (y + 1 < kDY) ? grid.thermal_mJ[ci + kLayerStride] : cur_q;
                            const std::int64_t q_ny = (y > 0) ? grid.thermal_mJ[ci - kLayerStride] : cur_q;
                            const bool q_uniform = (((cur_q ^ q_px) | (cur_q ^ q_nx) | (cur_q ^ q_pz) | (cur_q ^ q_nz) |
                                                     (cur_q ^ q_py) | (cur_q ^ q_ny)) == 0LL);
                            if (!q_uniform) {
                                std::int64_t q_out = 0LL;
                                auto push_q = [&](std::size_t tidx, std::int64_t nq) {
                                    if (cur_q > nq) {
                                        const std::int64_t r = ((cur_q - nq) * diff_bp) / 10000LL;
                                        if (r > 0LL) {
                                            sc.heat_delta[tidx] += r;
                                            q_out += r;
                                        }
                                    }
                                };
                                push_q(ci + 1u, q_px);
                                push_q(ci - 1u, q_nx);
                                push_q(ci + static_cast<std::size_t>(kDX), q_pz);
                                push_q(ci - static_cast<std::size_t>(kDX), q_nz);
                                if (y + 1 < kDY) push_q(ci + kLayerStride, q_py);
                                if (y > 0) push_q(ci - kLayerStride, q_ny);
                                if (q_out > 0LL) sc.heat_delta[ci] -= q_out;
                            }
                        }
                        continue;
                    }
                    std::array<const std::array<std::int64_t, 8>*, 6> nb_cells{};
                    std::array<std::int64_t, 6> nb_q{};
                    std::array<bool, 6> nb_has_q{};
                    std::array<std::size_t, 6> nb_tidx{};
                    std::array<bool, 6> nb_local{};

                    auto set_nb = [&](std::size_t d, bool local_ok, std::size_t local_idx, std::size_t ext_idx) {
                        if (local_ok) {
                            nb_local[d] = true;
                            nb_tidx[d] = local_idx;
                            nb_cells[d] = &grid.gas_umol[local_idx];
                            nb_q[d] = grid.thermal_mJ[local_idx];
                            nb_has_q[d] = true;
                        } else if (gnb.gptr[d]) {
                            nb_tidx[d] = ext_idx;
                            nb_cells[d] = &gnb.gptr[d]->gas_umol[ext_idx];
                            nb_q[d] = gnb.gptr[d]->thermal_mJ[ext_idx];
                            nb_has_q[d] = true;
                        }
                    };
                    set_nb(0u, x + 1 < kDX, ci + 1u, world::SpatialGasGrid::cell_index(0, y, z));
                    set_nb(1u, x > 0, ci - 1u, world::SpatialGasGrid::cell_index(kDX - 1, y, z));
                    set_nb(2u, z + 1 < kDZ, ci + static_cast<std::size_t>(kDX),
                           world::SpatialGasGrid::cell_index(x, y, 0));
                    set_nb(3u, z > 0, ci - static_cast<std::size_t>(kDX),
                           world::SpatialGasGrid::cell_index(x, y, kDZ - 1));
                    set_nb(4u, y + 1 < kDY, ci + kLayerStride, world::SpatialGasGrid::cell_index(x, 0, z));
                    set_nb(5u, y > 0, ci - kLayerStride, world::SpatialGasGrid::cell_index(x, kDY - 1, z));

                    for (std::size_t si = 0; si < 8u; ++si) {
                        const std::int64_t cur = cell_gas[si];
                        if (cur <= 0) continue;

                        std::array<std::int64_t, 4> raw_h{};
                        std::int64_t sum_out = 0;
                        for (std::size_t d = 0; d < 4u; ++d) {
                            if (!nb_cells[d]) continue;
                            const std::int64_t nb_val = (*nb_cells[d])[si];
                            const std::int64_t diff_out = (cur > nb_val) ? (((cur - nb_val) * diff_bp) / 10000LL) : 0LL;
                            const std::int64_t adv_out = (adv_bp[d] > 0) ? ((cur * adv_bp[d]) / 10000LL) : 0LL;
                            raw_h[d] = diff_out + adv_out;
                            sum_out += raw_h[d];
                        }

                        std::int64_t raw_v = 0;
                        std::size_t vd = 6u;
                        const int dy = buoy_dy_tbl[si];
                        if (dy < 0 && nb_cells[5]) {
                            vd = 5u;
                            raw_v = (cur * buoy_bp_tbl[si]) / 10000LL;
                            sum_out += raw_v;
                        } else if (dy > 0 && nb_cells[4]) {
                            vd = 4u;
                            raw_v = (cur * buoy_bp_tbl[si]) / 10000LL;
                            sum_out += raw_v;
                        }

                        if (sum_out <= 0) continue;
                        const bool exact_unscaled = (sum_out <= cur);
                        std::int64_t sent = 0;
                        for (std::size_t d = 0; d < 4u; ++d) {
                            if (raw_h[d] <= 0 || !nb_cells[d]) continue;
                            const std::int64_t amt = exact_unscaled ? raw_h[d] : ((raw_h[d] * cur) / sum_out);
                            if (amt <= 0) continue;
                            sent += amt;
                            if (nb_local[d]) {
                                sc.self_delta[nb_tidx[d]][si] += amt;
                            } else {
                                sc.external_spills.push_back(
                                    GasBoundarySpill{gnb.tcc[d], nb_tidx[d], static_cast<std::uint8_t>(si), amt});
                            }
                        }
                        if (raw_v > 0 && vd < 6u) {
                            const std::int64_t vamt = exact_unscaled ? raw_v : ((raw_v * cur) / sum_out);
                            if (vamt > 0) {
                                sent += vamt;
                                if (nb_local[vd]) {
                                    sc.self_delta[nb_tidx[vd]][si] += vamt;
                                } else {
                                    sc.external_spills.push_back(GasBoundarySpill{gnb.tcc[vd], nb_tidx[vd],
                                                                                  static_cast<std::uint8_t>(si), vamt});
                                }
                            }
                        }
                        sc.self_delta[ci][si] -= sent;
                    }

                    if (cur_q > 0LL) {
                        std::array<std::int64_t, 6> raw_q{};
                        std::int64_t sum_q_out = 0LL;
                        for (std::size_t d = 0u; d < 6u; ++d) {
                            if (!nb_has_q[d]) continue;
                            const std::int64_t diff_q =
                                (cur_q > nb_q[d]) ? (((cur_q - nb_q[d]) * diff_bp) / 10000LL) : 0LL;
                            const std::int64_t adv_q =
                                (d < 4u && adv_bp[d] > 0LL) ? ((cur_q * adv_bp[d]) / 10000LL) : 0LL;
                            raw_q[d] = diff_q + adv_q;
                            sum_q_out += raw_q[d];
                        }
                        if (sum_q_out > 0LL) {
                            const bool exact_q = (sum_q_out <= cur_q);
                            std::int64_t sent_q = 0LL;
                            for (std::size_t d = 0u; d < 6u; ++d) {
                                if (raw_q[d] <= 0LL || !nb_has_q[d]) continue;
                                const std::int64_t qamt =
                                    exact_q ? raw_q[d]
                                            : static_cast<std::int64_t>(
                                                  wide_div_u(wide_mul_u64(static_cast<std::uint64_t>(raw_q[d]),
                                                                          static_cast<std::uint64_t>(cur_q)),
                                                             wide_from_u64(static_cast<std::uint64_t>(sum_q_out)))
                                                      .lo);
                                if (qamt <= 0LL) continue;
                                sent_q += qamt;
                                if (nb_local[d]) {
                                    sc.heat_delta[nb_tidx[d]] += qamt;
                                } else {
                                    sc.external_heat_spills.push_back(HeatBoundarySpill{gnb.tcc[d], nb_tidx[d], qamt});
                                }
                            }
                            sc.heat_delta[ci] -= sent_q;
                        }
                    }
                }
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && grids.size() > 1u) {
        jobs->parallel_for_deterministic(grids.size(), eval_gas_grid);
    } else {
        for (std::size_t gi = 0; gi < grids.size(); ++gi)
            eval_gas_grid(gi);
    }

    // Check if any cross-chunk spills occurred before seeding ConservationGate
    bool any_spill = false;
    for (std::size_t gi = 0; gi < grids.size() && !any_spill; ++gi) {
        const auto& sc = scratches_ptr[gi];
        if (!sc.external_spills.empty() || !sc.external_heat_spills.empty()) any_spill = true;
    }

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    if (any_spill) {
        // Seed pre-step grid balances ONCE before applying spills
        for (std::size_t gi = 0; gi < grids.size(); ++gi) {
            const auto& grid = *grids[gi];
            const StableId gg_oid = gas_grid_flux_owner(keys[gi]);
            std::array<std::int64_t, 8> pre_sp{};
            for (const auto& cell : grid.gas_umol) {
                for (std::size_t s = 0; s < 8u; ++s) {
                    if (cell[s] > 0LL) pre_sp[s] += cell[s];
                }
            }
            for (std::size_t s = 0; s < 8u; ++s) {
                (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::GasMicromoles,
                                               static_cast<std::uint32_t>(s), pre_sp[s]);
            }
            (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                           sum_grid_thermal_mJ(grid));
        }
    }

    std::vector<std::uint8_t> touched_parents(w.Hcal.chambers.size(), 0u);
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        auto& grid = *grids[gi];
        const auto& sc = scratches_ptr[gi];
        if (grid.active && grid.parent_chamber_idx < touched_parents.size()) {
            touched_parents[grid.parent_chamber_idx] = 1u;
        }
        for (std::size_t ci = 0; ci < world::SpatialGasGrid::kCellCount; ++ci) {
            for (std::size_t s = 0; s < 8u; ++s) {
                grid.gas_umol[ci][s] += sc.self_delta[ci][s];
            }
            grid.thermal_mJ[ci] += sc.heat_delta[ci];
        }
        std::map<std::pair<ChunkCoord3D, std::uint8_t>, std::int64_t> gas_spill_agg;
        for (const auto& sp : sc.external_spills) {
            auto& dst_g = w.Hcal.gas_grids[sp.target_cc];
            dst_g.gas_umol[sp.target_idx][sp.species] += sp.amount_umol;
            if (sp.amount_umol > 0LL) {
                gas_spill_agg[{sp.target_cc, sp.species}] += sp.amount_umol;
            }
        }
        std::map<ChunkCoord3D, std::int64_t> heat_spill_agg;
        for (const auto& hs : sc.external_heat_spills) {
            auto& dst_g = w.Hcal.gas_grids[hs.target_cc];
            dst_g.thermal_mJ[hs.target_idx] += hs.amount_mJ;
            if (hs.amount_mJ > 0LL) {
                heat_spill_agg[hs.target_cc] += hs.amount_mJ;
            }
        }
        if (any_spill) {
            const StableId src_oid = gas_grid_flux_owner(keys[gi]);
            for (const auto& [key, amt] : gas_spill_agg) {
                emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/GAS-SPILL", static_cast<std::uint32_t>(gi), src_oid,
                                      gas_grid_flux_owner(key.first), static_cast<world::GasSpecies>(key.second), amt);
            }
            for (const auto& [tcc, amt] : heat_spill_agg) {
                emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/HEAT-SPILL", static_cast<std::uint32_t>(gi), src_oid,
                                       gas_grid_flux_owner(tcc), amt);
            }
        }
    }

    for (std::uint32_t ci = 0u; ci < static_cast<std::uint32_t>(touched_parents.size()); ++ci) {
        if (touched_parents[ci] != 0u) sync_chamber_temp_from_grids(w, ci);
    }

    commit_local_flux_if_needed(w, out_flux, local_flux);
}

SafetyLampReading sample_spatial_gas_lamp(const world::SpatialGasGrid& grid, float local_x_m, std::uint8_t gas_zone,
                                          float local_z_m) noexcept {
    const int cx = std::clamp(static_cast<int>(local_x_m / 2.048f), 0, world::SpatialGasGrid::kDimX - 1);
    const int cz = std::clamp(static_cast<int>(local_z_m / 2.048f), 0, world::SpatialGasGrid::kDimZ - 1);
    const int cy = std::clamp(static_cast<int>(gas_zone), 0, world::SpatialGasGrid::kDimY - 1);
    world::HydroChamberNode tmp{};
    tmp.gas_umol[static_cast<std::size_t>(cy)] = grid.gas_umol[world::SpatialGasGrid::cell_index(cx, cy, cz)];
    return evaluate_safety_lamp(tmp, static_cast<std::uint8_t>(cy));
}

void step_acid_mine_drainage(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                             std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;
    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    const std::size_t n = w.Hcal.chambers.size();
    struct AmdMark {
        bool reacted{false};
        bool damp{false};
        bool acidic{false};
        ChunkCoord3D chunk{};
        std::int64_t grid_o2_debit{0};
        std::int64_t pre_ch_o2{0};
        std::int64_t ch_o2_debit{0};
        std::int64_t pre_dissolved_mg{0};
        std::int64_t dissolved_add_mg{0};
        std::int64_t exotherm_mJ{0};
        std::uint32_t ochre_inc{0};
    };
    std::vector<AmdMark> marks(n);
    std::vector<std::int64_t> grid_floor_o2(n, 0LL);
    for (const auto& [cc, grid] : w.Hcal.gas_grids) {
        (void)cc;
        if (grid.active && grid.parent_chamber_idx < n) {
            grid_floor_o2[grid.parent_chamber_idx] +=
                sum_grid_layer_umol(grid, 0, static_cast<std::size_t>(world::GasSpecies::O2));
        }
    }

    const std::int64_t base_units = (static_cast<std::int64_t>(dt_ticks) * 20LL) / kWorldTicksPerSecond;
    constexpr std::int64_t kO2UmolPerUnit = 15LL;
    constexpr std::int64_t kDissolvedMgPerUnit = 12LL;
    constexpr std::int64_t kExothermMjPerUnit = 5'760LL;
    constexpr std::int32_t kAmdFloorPhQ8 = 563; // pH 2.20 (§8.2)

    auto eval_ch = [&](std::size_t i) {
        auto& ch = w.Hcal.chambers[i];
        const bool is_damp = (ch.water_mL > 0);
        if (!ch.exposes_sulfide && !ch.exposes_coal) {
            marks[i] = AmdMark{false, is_damp, is_damp && ch.pH_q8 < 1152, ch.chunk};
            return;
        }
        if (ch.water_mL <= 0) {
            marks[i] = AmdMark{false, false, false, ch.chunk};
            return;
        }
        std::int64_t& ch_o2 = ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)];
        const std::int64_t avail_o2 = std::max<std::int64_t>(0LL, ch_o2) + grid_floor_o2[i];
        const std::int64_t eff_units = (base_units > 0 && avail_o2 >= kO2UmolPerUnit)
                                           ? std::min<std::int64_t>(base_units, avail_o2 / kO2UmolPerUnit)
                                           : 0LL;
        if (eff_units <= 0) {
            marks[i] = AmdMark{false, is_damp, ch.pH_q8 < 1152, ch.chunk};
            return;
        }

        // Stoichiometric pyrite oxidation: FeS2 + 15/4 O2 + 7/2 H2O -> Fe(OH)3 + 2 H2SO4 + dH (§8.2)
        // Exact step-size invariance: 20x6000 == 1x120000 (AP4-E9, 2.19)
        const std::int64_t o2_need = eff_units * kO2UmolPerUnit;
        const std::int64_t pre_ch_o2_z0 = std::max<std::int64_t>(0LL, ch_o2);
        const std::int64_t pre_ch_o2 =
            pre_ch_o2_z0 +
            std::max<std::int64_t>(0LL, ch.gas_umol[1][static_cast<std::size_t>(world::GasSpecies::O2)]) +
            std::max<std::int64_t>(0LL, ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::O2)]);
        const std::int64_t from_ch_o2 = std::min<std::int64_t>(pre_ch_o2_z0, o2_need);
        ch_o2 -= from_ch_o2;
        const std::int64_t grid_o2_debit = o2_need - from_ch_o2;

        if (ch.pH_q8 > kAmdFloorPhQ8) {
            const std::int32_t drop = static_cast<std::int32_t>(std::min<std::int64_t>(4096LL, eff_units * 2LL));
            ch.pH_q8 = std::max<std::int32_t>(kAmdFloorPhQ8, ch.pH_q8 - drop);
        }
        const std::int32_t heat_inc = static_cast<std::int32_t>(std::min<std::int64_t>(50'000LL, eff_units));
        ch.temperature_mK = std::min<std::int32_t>(330'000, ch.temperature_mK + heat_inc);

        const std::int64_t pre_mg = std::max<std::int64_t>(0LL, ch.dissolved_mass_mg);
        const std::int64_t add_mg = eff_units * kDissolvedMgPerUnit;
        ch.dissolved_mass_mg = pre_mg + add_mg;

        AmdMark mk{};
        mk.reacted = true;
        mk.damp = true;
        mk.acidic = (ch.pH_q8 < 1152);
        mk.chunk = ch.chunk;
        mk.grid_o2_debit = grid_o2_debit;
        mk.pre_ch_o2 = pre_ch_o2;
        mk.ch_o2_debit = from_ch_o2;
        mk.pre_dissolved_mg = pre_mg;
        mk.dissolved_add_mg = add_mg;
        mk.exotherm_mJ = eff_units * kExothermMjPerUnit;
        mk.ochre_inc = static_cast<std::uint32_t>(std::min<std::int64_t>(65535LL, eff_units * 256LL));
        marks[i] = mk;
    };

    if (jobs && jobs->worker_count() > 1u && n >= 64u) {
        jobs->parallel_for_deterministic(n, eval_ch);
    } else {
        for (std::size_t i = 0; i < n; ++i)
            eval_ch(i);
    }

    const std::int32_t base_corr =
        static_cast<std::int32_t>(std::min<std::int64_t>(65535LL, std::max<std::int64_t>(0LL, base_units)));
    const std::int32_t bolt_decay = std::max<std::int32_t>(0, base_corr * 2);
    const std::int32_t lasts_mm = lasting_timber_mm(w, false);
    for (std::size_t i = 0; i < n; ++i) {
        const StableId ch_oid = hydro_chamber_flux_owner(w, static_cast<std::uint32_t>(i));
        if (marks[i].ch_o2_debit > 0) {
            (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::GasMicromoles,
                                           static_cast<std::uint32_t>(world::GasSpecies::O2), marks[i].pre_ch_o2);
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/AMD-O2", static_cast<std::uint32_t>(i), ch_oid, StableId{},
                                  world::GasSpecies::O2, marks[i].ch_o2_debit);
        }
        if (marks[i].grid_o2_debit > 0) {
            std::int64_t rem = marks[i].grid_o2_debit;
            for (auto& [cc, grid] : w.Hcal.gas_grids) {
                if (rem <= 0) break;
                if (!grid.active || grid.parent_chamber_idx != i) continue;
                const std::int64_t avail =
                    sum_grid_layer_umol(grid, 0, static_cast<std::size_t>(world::GasSpecies::O2));
                const std::int64_t take = std::min<std::int64_t>(avail, rem);
                if (take > 0) {
                    const StableId gg_oid = gas_grid_flux_owner(cc);
                    std::int64_t pre_tot = 0LL;
                    for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
                        pre_tot += sum_grid_layer_umol(grid, y, static_cast<std::size_t>(world::GasSpecies::O2));
                    }
                    (void)ensure_flux_owner_seeded(w, gg_oid, tx::ConservedQuantity::GasMicromoles,
                                                   static_cast<std::uint32_t>(world::GasSpecies::O2), pre_tot);
                    (void)add_umol_to_grid_layer(grid, 0, static_cast<std::size_t>(world::GasSpecies::O2), -take);
                    emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/AMD-O2", static_cast<std::uint32_t>(i), gg_oid,
                                          StableId{}, world::GasSpecies::O2, take);
                    rem -= take;
                }
            }
        }
        if (marks[i].reacted) {
            if (marks[i].dissolved_add_mg > 0) {
                (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::MassMg, kMassSubtypeDissolvedAmd,
                                               marks[i].pre_dissolved_mg);
                flux_vec.push_back(
                    tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/AMD-GEN", static_cast<std::uint32_t>(i)), ch_oid,
                                    StableId{}, ch_oid, w.Omega.now.ticks, tx::ConservedQuantity::MassMg,
                                    kMassSubtypeDissolvedAmd, marks[i].dissolved_add_mg});
            }
            if (marks[i].exotherm_mJ > 0) {
                flux_vec.push_back(
                    tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/AMD-HEAT", static_cast<std::uint32_t>(i)), ch_oid,
                                    StableId{}, ch_oid, w.Omega.now.ticks, tx::ConservedQuantity::EnergyMilliJ,
                                    kEnergySubtypeAmdExotherm, marks[i].exotherm_mJ});
            }
        }
        if (marks[i].reacted && marks[i].ochre_inc > 0u) {
            // Precipitate yellowboy ochre crust onto surface channel M (dt_ms-scaled: 256 per 50 ms tick)
            auto& surf = w.M.chunks[marks[i].chunk];
            surf.chunk = marks[i].chunk;
            surf.yellowboy_ochre_u16 = static_cast<std::uint16_t>(std::min<std::uint32_t>(
                65535u, static_cast<std::uint32_t>(surf.yellowboy_ochre_u16) + marks[i].ochre_inc));
        }

        // Baseline moist iron corrosion (1x) + 6x acidic acceleration when pH < 4.5 (pH_q8 < 1152) (§9.3.1, AP4-C4)
        if (marks[i].damp && base_corr > 0) {
            const std::int32_t corr_step = marks[i].acidic ? (base_corr * 6) : base_corr;
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk != marks[i].chunk) continue;
                sp.iron_corrosion_u16 = std::min<std::int32_t>(65535, sp.iron_corrosion_u16 + corr_step);
                if (sp.iron_corrosion_u16 >= 49'152) {
                    // Severe iron corrosion (>= 75%) seizes iron portcullis gates in sp.chunk & weakens corroded bolts
                    // (AP4-C4, 2.9)
                    for (auto& edge : w.Gamma.edges) {
                        const bool in_chunk =
                            (edge.from < w.Gamma.nodes.size() && w.Gamma.nodes[edge.from].chunk == sp.chunk) ||
                            (edge.to < w.Gamma.nodes.size() && w.Gamma.nodes[edge.to].chunk == sp.chunk);
                        if (in_chunk && edge.has_door) {
                            if (edge.door_open || !edge.blocked) ++w.N.version;
                            edge.door_open = false;
                            edge.blocked = true;
                        }
                    }
                    for (const auto& ent : w.E.entities) {
                        const ChunkCoord3D ec{floor_div(ent.pos.x_mm, kChunkExtentMm),
                                              floor_div(ent.pos.y_mm, kChunkExtentMm),
                                              floor_div(ent.pos.z_mm, kChunkExtentMm)};
                        if (ec != sp.chunk) continue;
                        if (w.Dcal.door_states.find(ent.id) != w.Dcal.door_states.end() ||
                            ent.tag.find("portcullis") != std::string::npos ||
                            ent.tag.find("door") != std::string::npos || ent.tag.find("gate") != std::string::npos) {
                            w.Dcal.door_states[ent.id] = false;
                        }
                    }
                    if (!sp.collapsed && sp.shoring_support_mm > lasts_mm && bolt_decay > 0) {
                        sp.shoring_support_mm = std::max(lasts_mm, sp.shoring_support_mm - bolt_decay);
                    }
                }
            }
        }
    }

    if (out_flux == nullptr && !local_flux.empty()) {
        if (w.flux_gate.commit_batch(local_flux, w.flux_gate.revision(), 0u).has_value()) {
            if (auto upgx = tx::serialize_upgx_batch(local_flux)) {
                w.last_upgx_batch = std::move(*upgx);
            }
        }
    }
}

void step_freeze_thaw_phase_coupling(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                                     std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;

    const auto ice_k = generation::geology::glacial_ice_constants();
    const std::int32_t kFreezeMk = ice_k.freezing_point_mK;                       // 273,150 mK (0.0 C)
    const std::int64_t kLatentMjPerMl = ice_k.latent_heat_fusion_mJ_kg / 1'000LL; // 334,000 mJ/mL

    // O(N) fast skip when no chamber can freeze or thaw (zero overhead on warm genesis worlds).
    bool any_active = false;
    for (const auto& ch : w.Hcal.chambers) {
        if ((ch.temperature_mK < kFreezeMk && ch.water_mL > 0LL) ||
            (ch.temperature_mK > kFreezeMk && ch.ice_mass_mg >= 1'000LL)) {
            any_active = true;
            break;
        }
    }
    if (!any_active) return;

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    const std::size_t n = w.Hcal.chambers.size();
    struct PhaseMark {
        bool froze{false};
        bool thawed{false};
        bool cycle_completed{false};
        std::int64_t dm_mL{0};
        std::int64_t q_latent_mJ{0};
        std::int64_t pre_water_mL{0};
        std::int64_t pre_ice_mg{0};
        ChunkCoord3D chunk{};
    };
    std::vector<PhaseMark> marks(n);
    const std::int64_t step_ticks = std::min<std::int64_t>(dt_ticks, kWorldTicksPerSecond);

    auto eval_ch = [&](std::size_t i) {
        auto& ch = w.Hcal.chambers[i];
        const std::int64_t water_cap = (std::max<std::int64_t>(0LL, ch.water_mL) * 4'184LL) / 1'000LL;
        const std::int64_t ice_cap = ((std::max<std::int64_t>(0LL, ch.ice_mass_mg) / 1'000LL) * 2'090LL) / 1'000LL;
        const std::int64_t c_ch = std::max<std::int64_t>(kLatentMjPerMl, water_cap + ice_cap);
        const std::int64_t max_safe_mL = 0x7FFFFFFFFFFFFFFFLL / kLatentMjPerMl;

        if (ch.temperature_mK < kFreezeMk && ch.water_mL > 0LL) {
            const std::int64_t dT = static_cast<std::int64_t>(kFreezeMk - ch.temperature_mK);
            const WideInt128 q_max = wide_mul_u64(static_cast<std::uint64_t>(c_ch), static_cast<std::uint64_t>(dT));
            const WideInt128 q_step = wide_div_u(wide_mul(q_max, wide_from_u64(static_cast<std::uint64_t>(step_ticks))),
                                                 wide_from_u64(static_cast<std::uint64_t>(kWorldTicksPerSecond)));
            const WideInt128 dm_q = wide_div_u(q_step, wide_from_u64(static_cast<std::uint64_t>(kLatentMjPerMl)));
            const std::int64_t dm_from_q = (dm_q.hi != 0ull || dm_q.lo > static_cast<std::uint64_t>(max_safe_mL))
                                               ? max_safe_mL
                                               : static_cast<std::int64_t>(dm_q.lo);
            const std::int64_t dm_mL = std::min<std::int64_t>(ch.water_mL, dm_from_q);
            if (dm_mL > 0LL) {
                const WideInt128 q_lat_w =
                    wide_mul_u64(static_cast<std::uint64_t>(dm_mL), static_cast<std::uint64_t>(kLatentMjPerMl));
                const std::int64_t q_latent = static_cast<std::int64_t>(q_lat_w.lo);
                const std::int64_t dT_warm = std::min<std::int64_t>(
                    dT,
                    static_cast<std::int64_t>(wide_div_u(q_lat_w, wide_from_u64(static_cast<std::uint64_t>(c_ch))).lo));
                const std::int64_t pre_water = ch.water_mL;
                const std::int64_t pre_ice = ch.ice_mass_mg;
                ch.water_mL -= dm_mL;
                ch.ice_mass_mg += dm_mL * 1'000LL;
                ch.temperature_mK =
                    std::min<std::int32_t>(kFreezeMk, ch.temperature_mK + static_cast<std::int32_t>(dT_warm));
                ch.freeze_thaw_was_frozen = true;
                marks[i] = PhaseMark{true, false, false, dm_mL, q_latent, pre_water, pre_ice, ch.chunk};
            }
        } else if (ch.temperature_mK > kFreezeMk && ch.ice_mass_mg >= 1'000LL) {
            const std::int64_t dT = static_cast<std::int64_t>(ch.temperature_mK - kFreezeMk);
            const std::int64_t avail_ice_mL = ch.ice_mass_mg / 1'000LL;
            const std::int64_t room_mL = std::max<std::int64_t>(0LL, ch.capacity_mL - ch.water_mL);
            const WideInt128 q_max = wide_mul_u64(static_cast<std::uint64_t>(c_ch), static_cast<std::uint64_t>(dT));
            const WideInt128 q_step = wide_div_u(wide_mul(q_max, wide_from_u64(static_cast<std::uint64_t>(step_ticks))),
                                                 wide_from_u64(static_cast<std::uint64_t>(kWorldTicksPerSecond)));
            const WideInt128 dm_q = wide_div_u(q_step, wide_from_u64(static_cast<std::uint64_t>(kLatentMjPerMl)));
            const std::int64_t dm_from_q = (dm_q.hi != 0ull || dm_q.lo > static_cast<std::uint64_t>(max_safe_mL))
                                               ? max_safe_mL
                                               : static_cast<std::int64_t>(dm_q.lo);
            const std::int64_t dm_mL = std::min({avail_ice_mL, room_mL, dm_from_q});
            if (dm_mL > 0LL) {
                const WideInt128 q_lat_w =
                    wide_mul_u64(static_cast<std::uint64_t>(dm_mL), static_cast<std::uint64_t>(kLatentMjPerMl));
                const std::int64_t q_latent = static_cast<std::int64_t>(q_lat_w.lo);
                const std::int64_t dT_cool = std::min<std::int64_t>(
                    dT,
                    static_cast<std::int64_t>(wide_div_u(q_lat_w, wide_from_u64(static_cast<std::uint64_t>(c_ch))).lo));
                const std::int64_t pre_water = ch.water_mL;
                const std::int64_t pre_ice = ch.ice_mass_mg;
                ch.ice_mass_mg -= dm_mL * 1'000LL;
                ch.water_mL += dm_mL;
                ch.temperature_mK =
                    std::max<std::int32_t>(kFreezeMk, ch.temperature_mK - static_cast<std::int32_t>(dT_cool));
                bool completed = false;
                if (ch.freeze_thaw_was_frozen) {
                    ch.freeze_thaw_was_frozen = false;
                    ch.freeze_thaw_cycles += 1;
                    completed = true;
                }
                marks[i] = PhaseMark{false, true, completed, dm_mL, q_latent, pre_water, pre_ice, ch.chunk};
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && n >= 64u) {
        jobs->parallel_for_deterministic(n, eval_ch);
    } else {
        for (std::size_t i = 0; i < n; ++i)
            eval_ch(i);
    }

    for (std::size_t i = 0; i < n; ++i) {
        const auto& mk = marks[i];
        if (!mk.froze && !mk.thawed) continue;
        const StableId ch_oid = hydro_chamber_flux_owner(w, static_cast<std::uint32_t>(i));
        const std::int64_t ice_dm_mg = mk.dm_mL * 1'000LL;
        if (mk.froze) {
            (void)ensure_water_owner_seeded(w, ch_oid, mk.pre_water_mL);
            (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce,
                                           mk.pre_ice_mg);
            flux_vec.push_back(tx::FluxReceipt{
                make_hydro_flux_tx(w, "ISLWE/FLUX/FREEZE-W", static_cast<std::uint32_t>(i)), ch_oid, ch_oid, StableId{},
                w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, mk.dm_mL});
            flux_vec.push_back(tx::FluxReceipt{
                make_hydro_flux_tx(w, "ISLWE/FLUX/FREEZE-I", static_cast<std::uint32_t>(i)), ch_oid, StableId{}, ch_oid,
                w.Omega.now.ticks, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce, ice_dm_mg});
            flux_vec.push_back(tx::FluxReceipt{
                make_hydro_flux_tx(w, "ISLWE/FLUX/FREEZE-Q", static_cast<std::uint32_t>(i)), ch_oid, StableId{}, ch_oid,
                w.Omega.now.ticks, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeLatentFusion, mk.q_latent_mJ});
        } else {
            (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce,
                                           mk.pre_ice_mg);
            (void)ensure_water_owner_seeded(w, ch_oid, mk.pre_water_mL);
            flux_vec.push_back(tx::FluxReceipt{
                make_hydro_flux_tx(w, "ISLWE/FLUX/THAW-I", static_cast<std::uint32_t>(i)), ch_oid, ch_oid, StableId{},
                w.Omega.now.ticks, tx::ConservedQuantity::MassMg, kMassSubtypeGlacialIce, ice_dm_mg});
            flux_vec.push_back(tx::FluxReceipt{
                make_hydro_flux_tx(w, "ISLWE/FLUX/THAW-W", static_cast<std::uint32_t>(i)), ch_oid, StableId{}, ch_oid,
                w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, mk.dm_mL});
            flux_vec.push_back(
                tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/THAW-Q", static_cast<std::uint32_t>(i)), ch_oid,
                                StableId{}, ice_melt_heat_sink_owner(ch_oid), w.Omega.now.ticks,
                                tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeLatentFusion, mk.q_latent_mJ});
        }
        if (mk.cycle_completed) {
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk != mk.chunk || sp.collapsed) continue;
                sp.gsi = std::max<std::int32_t>(15, sp.gsi - 2);
                sp.safety_factor_q16 = structure::compute_hoek_brown_sf_q16(sp);
            }
        }
    }

    if (out_flux == nullptr && !local_flux.empty()) {
        if (w.flux_gate.commit_batch(local_flux, w.flux_gate.revision(), 0u).has_value()) {
            if (auto upgx = tx::serialize_upgx_batch(local_flux)) {
                w.last_upgx_batch = std::move(*upgx);
            }
        }
    }
}

void inject_chamber_scent(world::World& w, ChunkCoord3D chunk, std::int32_t intensity_q16) {
    const std::int32_t clamped = std::clamp<std::int32_t>(intensity_q16, 0, 65536);
    for (auto& ch : w.Hcal.chambers) {
        if (ch.chunk == chunk) {
            ch.scent_intensity_q16 = std::max(ch.scent_intensity_q16, clamped);
            ch.scent_source_chunk = chunk;
            return;
        }
    }
}

std::int32_t sample_advected_scent_q16(const world::World& w, ChunkCoord3D observer_chunk,
                                       ChunkCoord3D* source_chunk_out) noexcept {
    for (const auto& ch : w.Hcal.chambers) {
        if (ch.chunk == observer_chunk) {
            if (source_chunk_out) *source_chunk_out = ch.scent_source_chunk;
            return ch.scent_intensity_q16;
        }
    }
    return 0;
}

void step_three_zone_gases_and_wind(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                                    std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;
    w.Hcal.barometric_phase_ticks += dt_ticks;
    const std::int64_t dt_ms = std::max<std::int64_t>(1LL, floor_div(dt_ticks, kTicksPerMillisecond));

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    // Clear per-tick Helmholtz wind whistle fields on resident Psi entries (§9.1)
    for (auto& [cc, psi] : w.Psi.chunks) {
        (void)cc;
        psi.wind_speed_mps = 0.0f;
        psi.wind_whistle_hz = 0.0f;
        psi.wind_whistle_gain = 0.0f;
    }

    // 0. Ensure any residual gas in R4-promoted chambers is flushed into their active SpatialGasGrid
    // so chamber gas and spatial grid gas never split into separate pools.
    const std::size_t nc = w.Hcal.chambers.size();
    std::vector<world::SpatialGasGrid*> chamber_grids(nc, nullptr);
    for (std::size_t ci = 0; ci < nc; ++ci) {
        chamber_grids[ci] = find_active_gas_grid_for_chamber(w, static_cast<std::uint32_t>(ci));
        if (chamber_grids[ci] != nullptr) {
            flush_chamber_gas_with_flux(w, flux_vec, static_cast<std::uint32_t>(ci), w.Hcal.chambers[ci],
                                        *chamber_grids[ci]);
        }
    }

    // 1. Quiescent vertical buoyancy stratification across Zone 0 (Floor), Zone 1 (Mid), Zone 2 (Ceiling Dome) (§9.1)
    // Conserves exact total umol per species. Each chamber is strictly independent -> data-parallel.
    const std::int64_t gas_scale = static_cast<std::int64_t>(w.Omega.rules.gameplay.gas_emission_scale_u16);
    std::vector<std::int64_t> coal_emits(nc, 0LL);
    std::vector<std::int64_t> coal_pre_ch4(nc, 0LL);
    auto stratify_ch = [&, gas_scale](std::size_t ci) {
        auto& ch = w.Hcal.chambers[ci];
        // Desorb CH4 firedamp in coal-measure chambers into Zone 2, scaled by gameplay.gas_emission_scale_u16 (AP1-C3)
        if (ch.exposes_coal && gas_scale > 0) {
            const std::int64_t emit =
                (static_cast<std::int64_t>(dt_ticks) * 8LL * gas_scale) / (32768LL * kTicksPerMillisecond);
            if (emit > 0) {
                coal_pre_ch4[ci] = total_ch_sp(ch, static_cast<std::size_t>(world::GasSpecies::CH4));
                ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] += emit;
                coal_emits[ci] = emit;
            }
        }
        // Gentle scent decay over time
        if (ch.scent_intensity_q16 > 0) {
            const std::int32_t decay = static_cast<std::int32_t>(
                std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(ch.scent_intensity_q16) * dt_ticks) /
                                                (120'000LL * kTicksPerMillisecond)));
            ch.scent_intensity_q16 = std::max<std::int32_t>(0, ch.scent_intensity_q16 - decay);
        }

        // Chambers promoted to R4 stratify vertically inside step_spatial_gas_grids instead.
        if (chamber_grids[ci] != nullptr) return;

        for (int s = 0; s < 8; ++s) {
            // Exempt bulk atmospheric N2 and O2 from buoyant sorting (AP4-B2: air does not self-separate)
            if (s == static_cast<int>(world::GasSpecies::N2) || s == static_cast<int>(world::GasSpecies::O2)) continue;
            const std::int32_t dm = kMolarMassCenti[static_cast<std::size_t>(s)] - 2897;
            const std::int32_t abs_dm = (dm < 0) ? -dm : dm;
            if (abs_dm < 50) continue;

            // Rate scaled in per-10000 units (up to 4% per second for very heavy/light gases)
            const std::int64_t rate_bp =
                std::min<std::int64_t>(400LL, (static_cast<std::int64_t>(abs_dm) * dt_ms) / 4000LL);
            if (rate_bp <= 0) continue;

            const auto us = static_cast<std::size_t>(s);
            if (dm > 0) {
                // Heavy gas (CO2, H2S, Radon_Spores): sinks Zone 2 -> Zone 1 -> Zone 0
                const std::int64_t d21 = (ch.gas_umol[2][us] * rate_bp) / 10000LL;
                const std::int64_t d10 = (ch.gas_umol[1][us] * rate_bp) / 10000LL;
                ch.gas_umol[2][us] -= d21;
                ch.gas_umol[1][us] += d21 - d10;
                ch.gas_umol[0][us] += d10;
            } else {
                // Light gas (CH4, CO, H2O_vapor): rises Zone 0 -> Zone 1 -> Zone 2
                const std::int64_t d01 = (ch.gas_umol[0][us] * rate_bp) / 10000LL;
                const std::int64_t d12 = (ch.gas_umol[1][us] * rate_bp) / 10000LL;
                ch.gas_umol[0][us] -= d01;
                ch.gas_umol[1][us] += d01 - d12;
                ch.gas_umol[2][us] += d12;
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && nc >= 64u) {
        jobs->parallel_for_deterministic(nc, stratify_ch);
    } else {
        for (std::size_t ci = 0; ci < nc; ++ci)
            stratify_ch(ci);
    }

    // Emit COAL-CH4 source receipts & flush emitted CH4 into active SpatialGasGrids.
    for (std::size_t ci = 0; ci < nc; ++ci) {
        if (coal_emits[ci] > 0LL) {
            const StableId ch_oid = hydro_chamber_flux_owner(w, static_cast<std::uint32_t>(ci));
            (void)ensure_flux_owner_seeded(w, ch_oid, tx::ConservedQuantity::GasMicromoles,
                                           static_cast<std::uint32_t>(world::GasSpecies::CH4), coal_pre_ch4[ci]);
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/COAL-CH4", static_cast<std::uint32_t>(ci), StableId{},
                                  ch_oid, world::GasSpecies::CH4, coal_emits[ci]);
        }
        if (chamber_grids[ci] != nullptr) {
            flush_chamber_gas_with_flux(w, flux_vec, static_cast<std::uint32_t>(ci), w.Hcal.chambers[ci],
                                        *chamber_grids[ci]);
        }
    }

    // 2. Barometric tide (surface-linked chambers only) & antisymmetric thermal chimney-effect wind (§9.1, AP4-B6)
    const std::int64_t baro_sin =
        math::sin_q16(floor_mod(floor_div(w.Hcal.barometric_phase_ticks, 12'000LL), math::kTwoPiQ16));
    const std::int64_t baro_Pa = math::mul_q16(baro_sin, 180LL);

    for (std::size_t ei = 0u; ei < w.Hcal.conduits.size(); ++ei) {
        auto& edge = w.Hcal.conduits[ei];
        if (edge.node_a >= w.Hcal.chambers.size() || edge.node_b >= w.Hcal.chambers.size()) continue;
        auto& a = w.Hcal.chambers[edge.node_a];
        auto& b = w.Hcal.chambers[edge.node_b];

        // Surface-linked epikarst chambers feel planetary barometric oscillation; strictly node-order invariant
        const bool surf_a = (a.vented && !a.sealed && a.ceil_y_mm >= -180'000LL);
        const bool surf_b = (b.vented && !b.sealed && b.ceil_y_mm >= -180'000LL);
        const std::int64_t dp_baro = (surf_a ? baro_Pa : 0LL) - (surf_b ? baro_Pa : 0LL);

        // Antisymmetric thermal stack effect: warm air above ambient (286 K) rises toward higher elevation
        const std::int64_t dz_m = (b.floor_y_mm - a.floor_y_mm) / 1000LL;
        const std::int64_t avg_T_K = ((static_cast<std::int64_t>(a.temperature_mK) + b.temperature_mK) / 2000LL);
        const std::int64_t dp_chimney = ((avg_T_K - 286LL) * dz_m) / 25LL;
        const std::int64_t dp_total = (static_cast<std::int64_t>(a.pressure_Pa) - b.pressure_Pa) + dp_chimney + dp_baro;

        const std::int64_t abs_dp = (dp_total < 0) ? -dp_total : dp_total;
        const std::int64_t eff_air_c =
            (edge.aperture_u16 < 65535u)
                ? ((edge.air_conductance * static_cast<std::int64_t>(edge.aperture_u16)) / 65535LL)
                : edge.air_conductance;
        const std::int64_t q_air = (dp_total >= 0 ? 1LL : -1LL) * eff_air_c *
                                   static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(abs_dp)));
        edge.last_air_flux_mL = q_air;

        // Multi-chamber wind gas & spore/smoke advection across conduits (§9.1):
        // Conserves exact integer umol and thermal energy (mJ) across connected chambers and active R4 SpatialGasGrids.
        world::SpatialGasGrid* ga = chamber_grids[edge.node_a];
        world::SpatialGasGrid* gb = chamber_grids[edge.node_b];
        if (q_air != 0 && edge.node_a != edge.node_b && !(ga != nullptr && ga == gb)) {
            const std::uint32_t donor_ci = (q_air > 0) ? edge.node_a : edge.node_b;
            const std::uint32_t recv_ci = (q_air > 0) ? edge.node_b : edge.node_a;
            auto& donor = w.Hcal.chambers[donor_ci];
            auto& recv = w.Hcal.chambers[recv_ci];
            world::SpatialGasGrid* g_donor = (q_air > 0) ? ga : gb;
            world::SpatialGasGrid* g_recv = (q_air > 0) ? gb : ga;
            const StableId donor_oid =
                (g_donor != nullptr) ? gas_grid_flux_owner(g_donor->chunk) : hydro_chamber_flux_owner(w, donor_ci);
            const StableId recv_oid =
                (g_recv != nullptr) ? gas_grid_flux_owner(g_recv->chunk) : hydro_chamber_flux_owner(w, recv_ci);
            const std::int64_t abs_q = (q_air > 0) ? q_air : -q_air;
            const std::int64_t air_vol_mL = (abs_q * static_cast<std::int64_t>(dt_ticks)) / kWorldTicksPerSecond;
            const std::int64_t donor_gas_vol_mL = std::max<std::int64_t>(10'000LL, donor.capacity_mL - donor.water_mL);
            const std::int64_t adv_ppm =
                std::clamp<std::int64_t>((air_vol_mL * 1'000'000LL) / donor_gas_vol_mL, 0LL, 250'000LL);
            if (adv_ppm > 0) {
                const std::array<std::int64_t, 8> donor_sums =
                    (g_donor != nullptr) ? sum_grid_layer_all(*g_donor, 1) : std::array<std::int64_t, 8>{};
                for (std::size_t s = 0; s < 8u; ++s) {
                    const std::int64_t avail =
                        (g_donor != nullptr) ? donor_sums[s] : std::max<std::int64_t>(0LL, donor.gas_umol[1][s]);
                    const std::int64_t adv_umol = (avail * adv_ppm) / 1'000'000LL;
                    if (adv_umol <= 0) continue;
                    const std::int64_t pre_d_tot =
                        (g_donor != nullptr) ? total_gg_sp(*g_donor, s) : total_ch_sp(donor, s);
                    const std::int64_t pre_r_tot = (g_recv != nullptr) ? total_gg_sp(*g_recv, s) : total_ch_sp(recv, s);
                    std::int64_t moved = 0;
                    if (g_donor != nullptr) {
                        moved = -add_umol_to_grid_layer(*g_donor, 1, s, -adv_umol, avail);
                    } else {
                        moved = std::min<std::int64_t>(donor.gas_umol[1][s], adv_umol);
                        donor.gas_umol[1][s] -= moved;
                    }
                    if (moved > 0) {
                        if (g_recv != nullptr) {
                            (void)add_umol_to_grid_layer(*g_recv, 1, s, moved);
                        } else {
                            recv.gas_umol[1][s] += moved;
                        }
                        (void)ensure_flux_owner_seeded(w, donor_oid, tx::ConservedQuantity::GasMicromoles,
                                                       static_cast<std::uint32_t>(s), pre_d_tot);
                        (void)ensure_flux_owner_seeded(w, recv_oid, tx::ConservedQuantity::GasMicromoles,
                                                       static_cast<std::uint32_t>(s), pre_r_tot);
                        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/GAS-WIND", static_cast<std::uint32_t>(ei),
                                              donor_oid, recv_oid, static_cast<world::GasSpecies>(s), moved);
                    }
                }
                // Advective sensible heat transport across conduit (equilibrium-clamped, exact 0 mJ drift)
                const std::int64_t c_d = chamber_gas_heat_capacity_mJ_per_mK(donor);
                const std::int64_t c_r = chamber_gas_heat_capacity_mJ_per_mK(recv);
                const std::int64_t e_d =
                    (g_donor != nullptr) ? sum_grid_thermal_mJ(*g_donor) : chamber_gas_energy_mJ_exact(donor);
                const std::int64_t e_r =
                    (g_recv != nullptr) ? sum_grid_thermal_mJ(*g_recv) : chamber_gas_energy_mJ_exact(recv);
                const std::int64_t dQ_signed =
                    heat_transfer_toward_eq_mJ(e_d, c_d, e_r, c_r, (adv_ppm * 10'000LL) / 1'000'000LL);
                if (dQ_signed != 0LL) {
                    const bool d_to_r = (dQ_signed > 0LL);
                    const std::int64_t dQ = d_to_r ? dQ_signed : -dQ_signed;
                    world::SpatialGasGrid* g_hot = d_to_r ? g_donor : g_recv;
                    world::SpatialGasGrid* g_cold = d_to_r ? g_recv : g_donor;
                    auto& ch_hot = d_to_r ? donor : recv;
                    auto& ch_cold = d_to_r ? recv : donor;
                    const StableId hot_oid = d_to_r ? donor_oid : recv_oid;
                    const StableId cold_oid = d_to_r ? recv_oid : donor_oid;
                    const std::int64_t pre_hot_e = d_to_r ? e_d : e_r;
                    const std::int64_t pre_cold_e = d_to_r ? e_r : e_d;
                    std::int64_t applied = 0LL;
                    if (g_hot != nullptr) {
                        applied = -add_energy_to_grid_cells(*g_hot, 1, -dQ);
                        if (applied < dQ) {
                            applied += -add_energy_to_grid_cells(*g_hot, -1, -(dQ - applied));
                        }
                    } else {
                        applied = -apply_chamber_gas_heat_delta_mJ(ch_hot, -dQ);
                    }
                    if (applied > 0LL) {
                        if (g_cold != nullptr) {
                            (void)add_energy_to_grid_cells(*g_cold, 1, applied);
                        } else {
                            (void)apply_chamber_gas_heat_delta_mJ(ch_cold, applied);
                        }
                        if (g_hot != nullptr) sync_chamber_temp_from_grids(w, d_to_r ? donor_ci : recv_ci);
                        if (g_cold != nullptr) sync_chamber_temp_from_grids(w, d_to_r ? recv_ci : donor_ci);
                        (void)ensure_flux_owner_seeded(w, hot_oid, tx::ConservedQuantity::EnergyMilliJ,
                                                       kEnergySubtypeThermal, pre_hot_e);
                        (void)ensure_flux_owner_seeded(w, cold_oid, tx::ConservedQuantity::EnergyMilliJ,
                                                       kEnergySubtypeThermal, pre_cold_e);
                        emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/HEAT-WIND", static_cast<std::uint32_t>(ei),
                                               hot_oid, cold_oid, applied);
                    }
                }
            }
            // Advect olfaction scent plume strictly downwind along conduit air flux (§11.4, AP4-C6)
            // A room cannot smell stronger than the air that comes in: it takes over the share of the difference that
            // the wind carries through its length in this step.
            if (donor.scent_intensity_q16 > recv.scent_intensity_q16) {
                const std::int64_t more = donor.scent_intensity_q16 - recv.scent_intensity_q16;
                const std::int64_t wind_mm_s = std::min<std::int64_t>(20'000LL, abs_q * 2LL);
                const std::int64_t came = std::min<std::int64_t>(
                    more, (more * wind_mm_s * dt_ticks) / (kChunkExtentMm * 1'000LL * kTicksPerMillisecond));
                if (came > 0) {
                    recv.scent_intensity_q16 += static_cast<std::int32_t>(came);
                    recv.scent_source_chunk = donor.scent_source_chunk;
                }
            }
        }

        // Reynolds / Richardson turbulent vertical mixing (§9.1, AP4-B8):
        // Re = v_air * D_h / nu_air (D_h = 2,000 mm, nu_air = 15 mm^2/s); mixing triggers when Re > 2,300
        // and scales inversely with buoyancy Richardson stability number Ri = g*H*(delta_rho/rho) / v^2.
        const std::int64_t abs_q_air = (q_air >= 0) ? q_air : -q_air;
        const std::int64_t v_air_mm_s = std::min<std::int64_t>(20'000LL, abs_q_air * 2LL);

        // Excite Psi Helmholtz / waveguide cave-throat wind whistle (§9.1)
        if (v_air_mm_s >= 1'500LL) {
            const float v_mps = static_cast<float>(v_air_mm_s) * 0.001f;
            const float d_throat_m = std::clamp(2.0f * (static_cast<float>(edge.aperture_u16) / 65535.0f), 0.15f, 2.0f);
            const float whistle_hz = std::clamp(0.20f * v_mps / d_throat_m, 60.0f, 1200.0f);
            const float whistle_gain = std::clamp((v_mps - 1.5f) / 10.0f, 0.0f, 1.0f);
            auto excite_psi = [&](ChunkCoord3D cc) {
                auto& psi = w.Psi.chunks[cc];
                psi.chunk = cc;
                if (v_mps > psi.wind_speed_mps) psi.wind_speed_mps = v_mps;
                if (whistle_gain >= psi.wind_whistle_gain) {
                    psi.wind_whistle_gain = whistle_gain;
                    psi.wind_whistle_hz = whistle_hz;
                }
            };
            excite_psi(a.chunk);
            excite_psi(b.chunk);
        }

        const std::int64_t reynolds = (v_air_mm_s * 2'000LL) / 15LL;
        if (reynolds > 2'300LL) {
            const std::int64_t re_ratio_q16 = std::min<std::int64_t>((reynolds * 65536LL) / 2'300LL, 65536LL * 256LL);
            const std::int64_t shear_q16 = math::sqrt_q16(re_ratio_q16);
            auto mix_chamber = [&](world::HydroChamberNode& ch, world::SpatialGasGrid* cg) {
                const std::array<std::int64_t, 8> s0 = (cg != nullptr) ? sum_grid_layer_all(*cg, 0) : ch.gas_umol[0];
                const std::array<std::int64_t, 8> s2 = (cg != nullptr) ? sum_grid_layer_all(*cg, 2) : ch.gas_umol[2];
                auto zone_molar_centi = [](const std::array<std::int64_t, 8>& vals) noexcept -> std::int64_t {
                    std::int64_t tot = 0, weighted = 0;
                    for (std::size_t s = 0; s < 8u; ++s) {
                        const std::int64_t m = std::max<std::int64_t>(0LL, vals[s]);
                        tot += m;
                        weighted += m * kMolarMassCenti[s];
                    }
                    return (tot > 0) ? (weighted / tot) : 2897LL;
                };
                const std::int64_t m0 = zone_molar_centi(s0);
                const std::int64_t m2 = zone_molar_centi(s2);
                const std::int64_t delta_m = std::max<std::int64_t>(0LL, m0 - m2); // Positive when stably stratified
                const std::int64_t h_m = std::clamp<std::int64_t>((ch.ceil_y_mm - ch.floor_y_mm) / 1000LL, 2LL, 40LL);
                const std::int64_t v2_scaled = std::max<std::int64_t>(100LL, (v_air_mm_s * v_air_mm_s) / 1000LL);
                // Ri_q16 = g(9.81) * H_m * (delta_m / 2897) / v_m_s^2 * 65536
                const std::int64_t ri_q16 =
                    std::min<std::int64_t>(655'360LL, (9'810LL * h_m * delta_m * 65536LL) / (2'897LL * v2_scaled));
                // Miles-Howard damping: full shear mixing for Ri < 0.25 (16384), attenuated by 1/(1 + 4*Ri) above
                const std::int64_t damp_den = 65536LL + ((ri_q16 > 16384LL) ? (4LL * (ri_q16 - 16384LL)) : 0LL);
                const std::int64_t eff_shear_q16 = (shear_q16 * 65536LL) / damp_den;
                const std::int64_t mix_bp = std::clamp<std::int64_t>(
                    (eff_shear_q16 * static_cast<std::int64_t>(dt_ms)) / 120'000LL, 0LL, 500LL);
                if (mix_bp <= 0) return;
                const std::array<std::int64_t, 8> s1 = (cg != nullptr) ? sum_grid_layer_all(*cg, 1) : ch.gas_umol[1];
                for (std::size_t s = 0; s < 8u; ++s) {
                    const std::int64_t g0 = s0[s];
                    const std::int64_t g1 = s1[s];
                    const std::int64_t g2 = s2[s];
                    const std::int64_t avg = (g0 + g1 + g2) / 3LL;
                    std::int64_t d0 = ((avg - g0) * mix_bp) / 10000LL;
                    std::int64_t d2 = ((avg - g2) * mix_bp) / 10000LL;
                    if (g0 + d0 < 0) d0 = -g0;
                    if (g2 + d2 < 0) d2 = -g2;
                    if (d0 + d2 > g1) {
                        const std::int64_t excess = (d0 + d2) - g1;
                        if (d0 >= excess) {
                            d0 -= excess;
                        } else {
                            d2 -= (excess - d0);
                            d0 = 0;
                        }
                    }
                    if (cg != nullptr) {
                        const std::int64_t applied0 = add_umol_to_grid_layer(*cg, 0, s, d0, g0);
                        const std::int64_t applied2 = add_umol_to_grid_layer(*cg, 2, s, d2, g2);
                        (void)add_umol_to_grid_layer(*cg, 1, s, -(applied0 + applied2), g1);
                    } else {
                        ch.gas_umol[0][s] += d0;
                        ch.gas_umol[2][s] += d2;
                        ch.gas_umol[1][s] -= (d0 + d2); // Exact umol conservation.
                    }
                }
            };
            mix_chamber(a, ga);
            mix_chamber(b, gb);
        }
    }

    commit_local_flux_if_needed(w, out_flux, local_flux);
}

void step_thermal_conduction(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                             std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    const std::size_t n = w.Hcal.chambers.size();
    std::vector<world::SpatialGasGrid*> ch_grids(n, nullptr);
    for (std::size_t i = 0u; i < n; ++i) {
        ch_grids[i] = find_active_gas_grid_for_chamber(w, static_cast<std::uint32_t>(i));
    }

    struct CondDelta {
        std::int64_t dQ_gas_to_wall{0LL};
        std::int64_t pre_gas_e{0LL};
        std::int64_t pre_wall_e{0LL};
    };
    std::vector<CondDelta> deltas(n);

    // Pass 1: Per-chamber gas <-> rock/ice wall Fourier heat conduction (data-parallel when n >= 64)
    auto eval_wall_gas = [&](std::size_t i) {
        auto& ch = w.Hcal.chambers[i];
        auto* g = ch_grids[i];
        const std::int64_t c_gas = chamber_gas_heat_capacity_mJ_per_mK(ch);
        const std::int64_t c_wall = chamber_wall_heat_capacity_mJ_per_mK(ch);
        const std::int64_t e_gas = (g != nullptr) ? sum_grid_thermal_mJ(*g) : chamber_gas_energy_mJ_exact(ch);
        const std::int64_t e_wall = chamber_wall_energy_mJ_exact(ch);
        const std::int64_t t_gas = floor_div(e_gas, c_gas);
        if (g == nullptr && t_gas == static_cast<std::int64_t>(ch.wall_temperature_mK) && ch.gas_heat_rem_mJ == 0LL &&
            ch.wall_heat_rem_mJ == 0LL) {
            return;
        }

        const bool is_ice = (ch.ice_mass_mg > 0LL || t_gas <= 273'150LL || ch.wall_temperature_mK <= 273'150);
        const std::int64_t k_mW_mK = is_ice ? 2'200LL : 2'800LL;
        const std::int64_t alpha_bp = std::clamp<std::int64_t>(
            (k_mW_mK * static_cast<std::int64_t>(dt_ticks)) / (120'000LL * 40LL), 1LL, 2'500LL);
        const std::int64_t dQ = heat_transfer_toward_eq_mJ(e_gas, c_gas, e_wall, c_wall, alpha_bp);
        if (dQ == 0LL) return;

        deltas[i] = CondDelta{dQ, e_gas, e_wall};
        if (dQ > 0LL) {
            const std::int64_t actual =
                (g != nullptr) ? -add_energy_to_grid_cells(*g, -1, -dQ) : -apply_chamber_gas_heat_delta_mJ(ch, -dQ);
            (void)apply_chamber_wall_heat_delta_mJ(ch, actual);
            deltas[i].dQ_gas_to_wall = actual;
        } else {
            const std::int64_t actual = -apply_chamber_wall_heat_delta_mJ(ch, dQ);
            if (g != nullptr) {
                (void)add_energy_to_grid_cells(*g, -1, actual);
            } else {
                (void)apply_chamber_gas_heat_delta_mJ(ch, actual);
            }
            deltas[i].dQ_gas_to_wall = -actual;
        }
    };

    if (jobs && jobs->worker_count() > 1u && n >= 64u) {
        jobs->parallel_for_deterministic(n, eval_wall_gas);
    } else {
        for (std::size_t i = 0u; i < n; ++i)
            eval_wall_gas(i);
    }

    for (std::size_t i = 0u; i < n; ++i) {
        const auto& d = deltas[i];
        if (d.dQ_gas_to_wall == 0LL) continue;
        if (ch_grids[i] != nullptr) sync_chamber_temp_from_grids(w, static_cast<std::uint32_t>(i));
        const StableId gas_oid = (ch_grids[i] != nullptr) ? gas_grid_flux_owner(ch_grids[i]->chunk)
                                                          : hydro_chamber_flux_owner(w, static_cast<std::uint32_t>(i));
        const StableId wall_oid = chamber_wall_flux_owner(w, static_cast<std::uint32_t>(i));
        (void)ensure_flux_owner_seeded(w, gas_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                       d.pre_gas_e);
        (void)ensure_flux_owner_seeded(w, wall_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                       d.pre_wall_e);
        if (d.dQ_gas_to_wall > 0LL) {
            emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/WALL-COND", static_cast<std::uint32_t>(i), gas_oid,
                                   wall_oid, d.dQ_gas_to_wall);
        } else {
            emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/WALL-COND", static_cast<std::uint32_t>(i), wall_oid,
                                   gas_oid, -d.dQ_gas_to_wall);
        }
    }

    // Pass 2: Cross-chunk / cross-chamber wall <-> wall rock/ice Fourier heat conduction in canonical conduit order
    for (std::size_t ei = 0u; ei < w.Hcal.conduits.size(); ++ei) {
        const auto& edge = w.Hcal.conduits[ei];
        if (edge.node_a >= n || edge.node_b >= n || edge.node_a == edge.node_b) continue;
        auto& a = w.Hcal.chambers[edge.node_a];
        auto& b = w.Hcal.chambers[edge.node_b];
        if (a.wall_temperature_mK == b.wall_temperature_mK && a.wall_heat_rem_mJ == b.wall_heat_rem_mJ) continue;

        const std::int64_t c_wa = chamber_wall_heat_capacity_mJ_per_mK(a);
        const std::int64_t c_wb = chamber_wall_heat_capacity_mJ_per_mK(b);
        const std::int64_t e_wa = chamber_wall_energy_mJ_exact(a);
        const std::int64_t e_wb = chamber_wall_energy_mJ_exact(b);
        const bool is_ice = (a.ice_mass_mg > 0LL || b.ice_mass_mg > 0LL || a.wall_temperature_mK <= 273'150 ||
                             b.wall_temperature_mK <= 273'150);
        const std::int64_t k_mW_mK = is_ice ? 2'200LL : 2'800LL;
        const std::int64_t alpha_bp = std::clamp<std::int64_t>(
            (k_mW_mK * static_cast<std::int64_t>(dt_ticks)) / (120'000LL * 100LL), 1LL, 1'000LL);
        const std::int64_t dQ = heat_transfer_toward_eq_mJ(e_wa, c_wa, e_wb, c_wb, alpha_bp);
        if (dQ == 0LL) continue;

        const StableId wa_oid = chamber_wall_flux_owner(w, edge.node_a);
        const StableId wb_oid = chamber_wall_flux_owner(w, edge.node_b);
        (void)ensure_flux_owner_seeded(w, wa_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, e_wa);
        (void)ensure_flux_owner_seeded(w, wb_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal, e_wb);
        if (dQ > 0LL) {
            const std::int64_t actual = -apply_chamber_wall_heat_delta_mJ(a, -dQ);
            (void)apply_chamber_wall_heat_delta_mJ(b, actual);
            emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/ROCK-COND", static_cast<std::uint32_t>(ei), wa_oid, wb_oid,
                                   actual);
        } else {
            const std::int64_t actual = -apply_chamber_wall_heat_delta_mJ(b, dQ);
            (void)apply_chamber_wall_heat_delta_mJ(a, actual);
            emit_heat_flux_checked(w, flux_vec, "ISLWE/FLUX/ROCK-COND", static_cast<std::uint32_t>(ei), wb_oid, wa_oid,
                                   actual);
        }
    }

    commit_local_flux_if_needed(w, out_flux, local_flux);
}

SafetyLampReading evaluate_safety_lamp(const world::HydroChamberNode& chamber, std::uint8_t gas_zone) noexcept {
    SafetyLampReading r{};
    const std::uint8_t z = std::min<std::uint8_t>(gas_zone, 2u);
    const std::int64_t tot = zone_total_umol(chamber, z);
    if (tot <= 0) {
        r.o2_permille = 0;
        r.flame_dim_red = true;
        r.flame_extinguished = true;
        r.flame_state = SafetyLampFlameState::Extinguished;
        return r;
    }

    const std::int64_t o2 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)];
    const std::int64_t ch4 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)];
    const std::int64_t co2 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)];

    r.o2_permille = static_cast<std::int32_t>((o2 * 1000LL) / tot);
    r.ch4_permille = static_cast<std::int32_t>((ch4 * 1000LL) / tot);
    r.co2_permille = static_cast<std::int32_t>((co2 * 1000LL) / tot);

    // §9.2 exact thresholds:
    // X_O2 < 0.165 -> dim/redden; X_O2 < 0.125 -> extinguished
    r.flame_dim_red = (r.o2_permille < 165);
    r.flame_extinguished = (r.o2_permille < 125);

    // X_CH4 in [0.010, 0.049] -> pale cyan-blue methane aureole cap proportional to CH4;
    // X_CH4 >= 0.050 (while !extinguished) -> gauze fills with blue flame and hisses audible warning.
    if (!r.flame_extinguished && r.ch4_permille >= 10 && r.ch4_permille <= 49) {
        r.methane_halo_q16 = static_cast<std::int32_t>(((r.ch4_permille - 9) * 65536LL) / 40LL);
        r.flame_state = SafetyLampFlameState::CyanHalo;
    } else if (!r.flame_extinguished && r.ch4_permille >= 50) {
        r.methane_halo_q16 = 65536;
        r.gauze_blue_flame = true;
        r.audible_hiss = true;
        r.flame_state = SafetyLampFlameState::GauzeBlueFlameHiss;
    } else if (r.flame_extinguished) {
        r.flame_state = SafetyLampFlameState::Extinguished;
    } else if (r.flame_dim_red) {
        r.flame_state = SafetyLampFlameState::DimRed;
    } else {
        r.flame_state = SafetyLampFlameState::Normal;
    }

    // Explosive firedamp envelope: CH4 in [5.0%, 15.0%] and O2 >= 12.0%
    r.explosive_envelope = (r.ch4_permille >= 50 && r.ch4_permille <= 150 && r.o2_permille >= 120);
    return r;
}

std::optional<SafetyLampReading> air_at(const world::World& w, ChunkCoord3D chunk, float local_x_m,
                                        std::uint8_t gas_zone, float local_z_m) noexcept {
    if (const auto it = w.Hcal.gas_grids.find(chunk); it != w.Hcal.gas_grids.end() && it->second.active)
        return sample_spatial_gas_lamp(it->second, local_x_m, gas_zone, local_z_m);
    for (const auto& ch : w.Hcal.chambers)
        if (ch.chunk == chunk) return evaluate_safety_lamp(ch, gas_zone);
    return std::nullopt;
}

namespace {

// The cells of a layer through which a flame runs from the one it stands in: all that touch and can burn (§9.2)
std::vector<std::size_t> cells_that_burn(const world::SpatialGasGrid& grid, Vec3Mm flame_mm, std::uint8_t layer) {
    constexpr int kDX = world::SpatialGasGrid::kDimX, kDZ = world::SpatialGasGrid::kDimZ;
    const auto cell_of = [](std::int64_t mm, std::int64_t chunk, int cells) {
        return std::clamp(static_cast<int>((mm - chunk * kChunkExtentMm) / 2'048LL), 0, cells - 1);
    };
    std::array<bool, static_cast<std::size_t>(kDX) * static_cast<std::size_t>(kDZ)> seen{};
    std::vector<std::size_t> burning;
    std::vector<std::array<int, 2>> next{
        {cell_of(flame_mm.x, grid.chunk.x, kDX), cell_of(flame_mm.z, grid.chunk.z, kDZ)}};
    while (!next.empty()) {
        const auto [x, z] = next.back();
        next.pop_back();
        if (x < 0 || x >= kDX || z < 0 || z >= kDZ) continue;
        bool& here = seen[static_cast<std::size_t>(z) * static_cast<std::size_t>(kDX) + static_cast<std::size_t>(x)];
        if (std::exchange(here, true)) continue;
        world::HydroChamberNode air{};
        const std::size_t cell = world::SpatialGasGrid::cell_index(x, layer, z);
        air.gas_umol[layer] = grid.gas_umol[cell];
        if (!evaluate_safety_lamp(air, layer).explosive_envelope) continue;
        burning.push_back(cell);
        for (const auto& [dx, dz] : std::array<std::array<int, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}})
            next.push_back({x + dx, z + dz});
    }
    return burning;
}

} // namespace

FireStepReport step_fire_and_deflagration(world::World& w, std::int32_t dt_ticks,
                                          std::vector<tx::FluxReceipt>* out_flux, physics::JoltDebrisWorld* debris) {
    ScopedDeterministicFp fp_guard;
    FireStepReport rep{};
    if (dt_ticks <= 0) return rep;

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    for (auto& [cc, psi] : w.Psi.chunks) {
        (void)cc;
        psi.blast_shockwave_this_tick = false;
        psi.blast_overpressure_Pa = 0;
    }

    // A flame that has just met firedamp, which is the last one, comes first: where the air of a room is known only as
    // a whole, a fire that stands in the layer would burn it otherwise, and the blast would not be where the flame is.
    const std::size_t n_fires = w.Rho.fires.size();
    const std::size_t first = (n_fires > 0u && w.Rho.fires.back().met_firedamp_mm) ? n_fires - 1u : 0u;
    for (std::size_t k = 0; k < n_fires; ++k) {
        auto& fire = w.Rho.fires[(first + k) % n_fires];
        if (!fire.active || fire.chamber_index >= w.Hcal.chambers.size()) continue;
        auto& ch = w.Hcal.chambers[fire.chamber_index];
        world::SpatialGasGrid* fg = find_active_gas_grid_for_chamber(w, fire.chamber_index);
        const StableId ch_oid = hydro_chamber_flux_owner(w, fire.chamber_index);
        const StableId gas_oid = (fg != nullptr) ? gas_grid_flux_owner(fg->chunk) : ch_oid;
        if (fg != nullptr) {
            flush_chamber_gas_with_flux(w, flux_vec, fire.chamber_index, ch, *fg);
        }
        const std::uint8_t z = std::min<std::uint8_t>(fire.gas_zone, 2u);
        const std::int64_t tot = (fg != nullptr) ? sum_grid_zone_total(*fg, z) : zone_total_umol(ch, z);
        if (tot <= 0) {
            fire.active = false;
            ++rep.fires_extinguished_low_o2;
            continue;
        }

        auto get_zone_species = [&](world::GasSpecies sp) noexcept -> std::int64_t {
            const std::size_t si = static_cast<std::size_t>(sp);
            return (fg != nullptr) ? sum_grid_layer_umol(*fg, z, si) : ch.gas_umol[z][si];
        };
        auto get_owner_species = [&](world::GasSpecies sp) noexcept -> std::int64_t {
            const std::size_t si = static_cast<std::size_t>(sp);
            return (fg != nullptr) ? total_gg_sp(*fg, si) : total_ch_sp(ch, si);
        };
        auto seed_species = [&](world::GasSpecies sp) {
            (void)ensure_flux_owner_seeded(w, gas_oid, tx::ConservedQuantity::GasMicromoles,
                                           static_cast<std::uint32_t>(sp), get_owner_species(sp));
        };
        auto add_zone_species = [&](world::GasSpecies sp, std::int64_t delta) noexcept {
            const std::size_t si = static_cast<std::size_t>(sp);
            if (fg != nullptr) {
                (void)add_umol_to_grid_layer(*fg, z, si, delta);
            } else {
                ch.gas_umol[z][si] = std::max<std::int64_t>(0LL, ch.gas_umol[z][si] + delta);
            }
        };
        auto add_fire_heat_mK = [&](std::int32_t heat_add_mK, std::int32_t cap_mK, std::string_view tag) {
            if (heat_add_mK <= 0 || ch.temperature_mK >= cap_mK) return;
            const std::int64_t c_gas = chamber_gas_heat_capacity_mJ_per_mK(ch);
            const std::int64_t pre_e = (fg != nullptr) ? sum_grid_thermal_mJ(*fg) : chamber_gas_energy_mJ_exact(ch);
            const std::int32_t actual_dT = std::min<std::int32_t>(heat_add_mK, cap_mK - ch.temperature_mK);
            const std::int64_t dQ_mJ = static_cast<std::int64_t>(actual_dT) * c_gas;
            if (dQ_mJ <= 0LL) return;
            (void)ensure_flux_owner_seeded(w, gas_oid, tx::ConservedQuantity::EnergyMilliJ, kEnergySubtypeThermal,
                                           pre_e);
            if (fg != nullptr) {
                (void)add_energy_to_grid_cells(*fg, z, dQ_mJ);
                sync_chamber_temp_from_grids(w, fire.chamber_index);
            } else {
                (void)apply_chamber_gas_heat_delta_mJ(ch, dQ_mJ);
            }
            emit_heat_flux_checked(w, flux_vec, tag, fire.chamber_index, StableId{}, gas_oid, dQ_mJ);
        };

        const std::int64_t o2_avail = get_zone_species(world::GasSpecies::O2);
        const std::int64_t ch4_avail = get_zone_species(world::GasSpecies::CH4);
        const std::int64_t o2_permille = (o2_avail * 1000LL) / tot;
        const std::int64_t ch4_permille = (ch4_avail * 1000LL) / tot;
        // A flame that met firedamp at a place burns what touches it there, whatever the rest of the layer holds.
        const std::vector<std::size_t> pocket = (fg != nullptr && fire.met_firedamp_mm)
                                                    ? cells_that_burn(*fg, *fire.met_firedamp_mm, z)
                                                    : std::vector<std::size_t>{};

        // Self-extinguishes below 12.0% O2 or out of fuel (§9.1)
        if (pocket.empty() && (o2_permille < 120 || fire.fuel_g <= 0 || fire.temperature_mK < 520'000)) {
            fire.active = false;
            if (o2_permille < 120) ++rep.fires_extinguished_low_o2;
            continue;
        }

        // Unshielded flame inside 5.0%-15.0% CH4 firedamp envelope triggers stoichiometric deflagration.
        // Shielded Davy/Geordie safety lamp NEVER ignites CH4 while intact (§9.2, §9.2.1).
        // Where the air is known cell by cell, the mean of a layer lights nothing: a flame has to meet firedamp.
        if (!fire.shielded_safety_lamp && w.Omega.rules.gameplay.enable_firedamp_deflagration &&
            (!pocket.empty() || (fg == nullptr && ch4_permille >= 50 && ch4_permille <= 150 && o2_permille >= 120))) {
            // Exact stoichiometric balance: CH4 + 2 O2 -> CO2 + 2 H2O_vapor (0 umol drift)
            std::int64_t react_ch4 = 0LL;
            seed_species(world::GasSpecies::CH4);
            seed_species(world::GasSpecies::O2);
            seed_species(world::GasSpecies::CO2);
            seed_species(world::GasSpecies::H2O_vapor);
            for (const std::size_t ci : pocket) {
                auto& cell = fg->gas_umol[ci];
                auto& ch4 = cell[static_cast<std::size_t>(world::GasSpecies::CH4)];
                auto& o2 = cell[static_cast<std::size_t>(world::GasSpecies::O2)];
                const std::int64_t burns = std::min<std::int64_t>(ch4, o2 / 2LL);
                ch4 -= burns;
                o2 -= burns * 2LL;
                cell[static_cast<std::size_t>(world::GasSpecies::CO2)] += burns;
                cell[static_cast<std::size_t>(world::GasSpecies::H2O_vapor)] += burns * 2LL;
                react_ch4 += burns;
            }
            if (pocket.empty()) {
                react_ch4 = std::min<std::int64_t>(ch4_avail, o2_avail / 2LL);
                add_zone_species(world::GasSpecies::CH4, -react_ch4);
                add_zone_species(world::GasSpecies::O2, -(react_ch4 * 2LL));
                add_zone_species(world::GasSpecies::CO2, react_ch4);
                add_zone_species(world::GasSpecies::H2O_vapor, react_ch4 * 2LL);
            }
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/BLAST-CH4", fire.chamber_index, gas_oid, StableId{},
                                  world::GasSpecies::CH4, react_ch4);
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/BLAST-O2", fire.chamber_index, gas_oid, StableId{},
                                  world::GasSpecies::O2, react_ch4 * 2LL);
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/BLAST-CO2", fire.chamber_index, StableId{}, gas_oid,
                                  world::GasSpecies::CO2, react_ch4);
            emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/BLAST-H2O", fire.chamber_index, StableId{}, gas_oid,
                                  world::GasSpecies::H2O_vapor, react_ch4 * 2LL);

            ch.pressure_Pa = std::min<std::int32_t>(650'000, ch.pressure_Pa + 240'000);
            add_fire_heat_mK(850'000, 1'800'000, "ISLWE/FLUX/BLAST-Q");

            // Damage timber shoring in Rho spans inside that chunk
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == ch.chunk) {
                    sp.shoring_support_mm /= 2;
                    sp.gsi = std::max<std::int32_t>(15, sp.gsi - 10);
                }
            }
            // Deposit soot onto M & emit acoustic shockwave impulse into Psi (AP4-A3)
            w.M.chunks[ch.chunk].soot_u16 = 65535u;
            {
                auto& psi = w.Psi.chunks[ch.chunk];
                psi.chunk = ch.chunk;
                psi.last_echo_delay_s = 0.045f;
                psi.last_drumminess_ratio = 0.35f;
                psi.blast_shockwave_this_tick = true;
                psi.blast_overpressure_Pa = std::max<std::int32_t>(psi.blast_overpressure_Pa, 240'000);
            }

            // Track chambers already pulsed by direct Hcal conduit propagation
            std::vector<std::uint8_t> pulsed_ch(w.Hcal.chambers.size(), 0u);
            pulsed_ch[fire.chamber_index] = 1u;

            // Propagate attenuated blast overpressure & afterdamp H2O_vapor across open Hcal conduits (§9.2.1)
            for (const auto& edge : w.Hcal.conduits) {
                const bool from_a = (edge.node_a == fire.chamber_index && edge.node_b < w.Hcal.chambers.size());
                const bool from_b = (edge.node_b == fire.chamber_index && edge.node_a < w.Hcal.chambers.size());
                if (!from_a && !from_b) continue;
                if (edge.model == world::HydraulicEdgeModelId::DarcySeepage || edge.aperture_u16 == 0u) continue;
                const std::uint32_t adj_idx = from_a ? edge.node_b : edge.node_a;
                auto& adj = w.Hcal.chambers[adj_idx];
                const std::int32_t pulse_Pa = (edge.aperture_u16 < 65535u)
                                                  ? static_cast<std::int32_t>((65'000LL * edge.aperture_u16) / 65535LL)
                                                  : 65'000;
                adj.pressure_Pa = std::min<std::int32_t>(550'000, adj.pressure_Pa + pulse_Pa);
                pulsed_ch[adj_idx] = 1u;
                const std::int64_t vapor_push = get_zone_species(world::GasSpecies::H2O_vapor) / 8LL;
                if (vapor_push > 0) {
                    world::SpatialGasGrid* adj_g = find_active_gas_grid_for_chamber(w, adj_idx);
                    const StableId adj_oid =
                        (adj_g != nullptr) ? gas_grid_flux_owner(adj_g->chunk) : hydro_chamber_flux_owner(w, adj_idx);
                    const std::int64_t pre_adj_v =
                        (adj_g != nullptr) ? total_gg_sp(*adj_g, static_cast<std::size_t>(world::GasSpecies::H2O_vapor))
                                           : total_ch_sp(adj, static_cast<std::size_t>(world::GasSpecies::H2O_vapor));
                    (void)ensure_flux_owner_seeded(w, adj_oid, tx::ConservedQuantity::GasMicromoles,
                                                   static_cast<std::uint32_t>(world::GasSpecies::H2O_vapor), pre_adj_v);
                    add_zone_species(world::GasSpecies::H2O_vapor, -vapor_push);
                    if (adj_g != nullptr) {
                        (void)add_umol_to_grid_layer(*adj_g, 1, static_cast<std::size_t>(world::GasSpecies::H2O_vapor),
                                                     vapor_push);
                    } else {
                        adj.gas_umol[1][static_cast<std::size_t>(world::GasSpecies::H2O_vapor)] += vapor_push;
                    }
                    emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/BLAST-PUSH", adj_idx, gas_oid, adj_oid,
                                          world::GasSpecies::H2O_vapor, vapor_push);
                }
            }

            // Multi-hop Gamma_G shockwave propagation (<= 4 hops, blocked by closed doors / blocked edges, §9.2)
            if (!w.Gamma.nodes.empty() && !w.Gamma.edges.empty()) {
                const std::size_t gnn = w.Gamma.nodes.size();
                std::vector<std::int32_t> node_hop(gnn, -1);
                std::vector<std::uint32_t> queue;
                for (std::uint32_t ni = 0u; ni < static_cast<std::uint32_t>(gnn); ++ni) {
                    if (w.Gamma.nodes[ni].chunk == ch.chunk) {
                        node_hop[ni] = 0;
                        queue.push_back(ni);
                    }
                }
                for (std::size_t qhead = 0u; qhead < queue.size(); ++qhead) {
                    const std::uint32_t cur_n = queue[qhead];
                    const std::int32_t next_h = node_hop[cur_n] + 1;
                    if (next_h > 4) continue;
                    for (const auto& ge : w.Gamma.edges) {
                        if (ge.blocked || (ge.has_door && !ge.door_open)) continue;
                        std::uint32_t nb_n = static_cast<std::uint32_t>(gnn);
                        if (ge.from == cur_n && ge.to < gnn) {
                            nb_n = ge.to;
                        } else if (ge.to == cur_n && ge.from < gnn) {
                            nb_n = ge.from;
                        } else {
                            continue;
                        }
                        if (node_hop[nb_n] >= 0 && node_hop[nb_n] <= next_h) continue;
                        node_hop[nb_n] = next_h;
                        queue.push_back(nb_n);
                    }
                }
                std::map<ChunkCoord3D, std::int32_t> reached_chunk_hop;
                for (std::size_t ni = 0u; ni < gnn; ++ni) {
                    if (node_hop[ni] <= 0) continue;
                    const ChunkCoord3D rc = w.Gamma.nodes[ni].chunk;
                    if (rc == ch.chunk) continue;
                    auto it = reached_chunk_hop.find(rc);
                    if (it == reached_chunk_hop.end() || node_hop[ni] < it->second) {
                        reached_chunk_hop[rc] = node_hop[ni];
                    }
                }
                for (const auto& [rc, hop] : reached_chunk_hop) {
                    const std::int32_t dp_hop = 240'000 >> hop;
                    auto& psi = w.Psi.chunks[rc];
                    psi.chunk = rc;
                    psi.blast_shockwave_this_tick = true;
                    psi.blast_overpressure_Pa = std::max<std::int32_t>(psi.blast_overpressure_Pa, dp_hop);
                    for (std::size_t ci = 0u; ci < w.Hcal.chambers.size(); ++ci) {
                        if (w.Hcal.chambers[ci].chunk == rc && pulsed_ch[ci] == 0u) {
                            w.Hcal.chambers[ci].pressure_Pa =
                                std::min<std::int32_t>(550'000, w.Hcal.chambers[ci].pressure_Pa + dp_hop / 2);
                            pulsed_ch[ci] = 1u;
                        }
                    }
                    if (hop == 1) {
                        for (auto& sp : w.Rho.spans) {
                            if (sp.chunk == rc) {
                                sp.shoring_support_mm = (sp.shoring_support_mm * 3) / 4;
                                sp.gsi = std::max<std::int32_t>(15, sp.gsi - 3);
                            }
                        }
                    }
                }
            }

            const Vec3Mm blast_pos =
                fire.met_firedamp_mm.value_or(Vec3Mm{ch.chunk.x * kChunkExtentMm + 16'384LL, ch.floor_y_mm + 2'000LL,
                                                     ch.chunk.z * kChunkExtentMm + 16'384LL});
            rep.blast_impulses.push_back(BlastImpulseEvent{blast_pos, 16'000LL, 250'000LL, ch.chunk});
            if (debris != nullptr) {
                debris->apply_blast_impulse_mm(blast_pos, 16'000LL, 250'000LL);
            }
            w.Theta.append_event(w.Omega.now, world::WorldEventType::FiredampBlast, fire.id, ch.id, ch.chunk, blast_pos,
                                 "Stoichiometric CH4 firedamp deflagration");
            ++rep.firedamp_deflagrations;
            // A flame that met firedamp is over with its blast. What goes on burning there asks the air again itself.
            if (fire.met_firedamp_mm) fire.active = false;
            continue;
        }

        // Standard stoichiometric combustion (2.7: realistic rates by source intensity;
        // shielded safety lamps and contained iron floor braziers < 900,000 mK do NOT strip ceiling timber shoring!)
        const bool is_uncontrolled_blaze = (!fire.shielded_safety_lamp && fire.temperature_mK >= 900'000);
        const std::int64_t burn_g =
            std::min<std::int64_t>(fire.fuel_g, std::max<std::int64_t>(1LL, dt_ticks / kEnvStepTicks20Hz));
        fire.fuel_g -= burn_g;
        const std::int64_t o2_demand_umol =
            fire.shielded_safety_lamp
                ? std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(dt_ticks) * 120LL) / kEnvStepTicks20Hz)
                : (is_uncontrolled_blaze ? (burn_g * 30'000LL)
                                         : std::max<std::int64_t>(1LL, (static_cast<std::int64_t>(dt_ticks) * 1'500LL) /
                                                                           kEnvStepTicks20Hz));
        const std::int64_t o2_burn_umol = std::min<std::int64_t>(o2_avail, o2_demand_umol);
        const std::int64_t co2_add = (o2_burn_umol * 90LL) / 100LL;
        const std::int64_t co_add = (o2_burn_umol * 8LL) / 100LL;
        const std::int64_t h2o_add = o2_burn_umol - co2_add - co_add; // Exact 0 umol balance!
        seed_species(world::GasSpecies::O2);
        seed_species(world::GasSpecies::CO2);
        seed_species(world::GasSpecies::CO);
        seed_species(world::GasSpecies::H2O_vapor);
        add_zone_species(world::GasSpecies::O2, -o2_burn_umol);
        add_zone_species(world::GasSpecies::CO2, co2_add);
        add_zone_species(world::GasSpecies::CO, co_add);
        add_zone_species(world::GasSpecies::H2O_vapor, h2o_add);
        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/FIRE-O2", fire.chamber_index, gas_oid, StableId{},
                              world::GasSpecies::O2, o2_burn_umol);
        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/FIRE-CO2", fire.chamber_index, StableId{}, gas_oid,
                              world::GasSpecies::CO2, co2_add);
        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/FIRE-CO", fire.chamber_index, StableId{}, gas_oid,
                              world::GasSpecies::CO, co_add);
        emit_gas_flux_checked(w, flux_vec, "ISLWE/FLUX/FIRE-H2O", fire.chamber_index, StableId{}, gas_oid,
                              world::GasSpecies::H2O_vapor, h2o_add);
        {
            auto& surf = w.M.chunks[ch.chunk];
            surf.chunk = ch.chunk;
            const std::uint32_t soot_inc = is_uncontrolled_blaze ? 512u : 32u;
            surf.soot_u16 = static_cast<std::uint16_t>(std::min<std::uint32_t>(65535u, surf.soot_u16 + soot_inc));
        }
        const std::int32_t heat_add = is_uncontrolled_blaze ? static_cast<std::int32_t>(burn_g * 80) : 2;
        add_fire_heat_mK(heat_add, 950'000, "ISLWE/FLUX/FIRE-Q");
        // Uncontrolled mine fires / flares (>= 900 K) gradually burn overhead oak timber shoring (§9.2.1, AP4-A4, 2.7)
        if (is_uncontrolled_blaze) {
            const std::int32_t burn_shoring_mm =
                static_cast<std::int32_t>(std::max<std::int64_t>(1LL, dt_ticks / 3'000LL));
            const std::int32_t lasts_mm = lasting_timber_mm(w, true);
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == ch.chunk && !sp.collapsed && sp.shoring_support_mm > lasts_mm) {
                    sp.shoring_support_mm = std::max(lasts_mm, sp.shoring_support_mm - burn_shoring_mm);
                }
            }
        }
        ++rep.fires_burned;
    }

    commit_local_flux_if_needed(w, out_flux, local_flux);
    return rep;
}

std::uint32_t apply_firedamp_blasts_to_jolt_bodies(const FireStepReport& rep, physics::JoltDebrisWorld& debris) {
    ScopedDeterministicFp fp_guard;
    if (rep.blast_impulses.empty() || debris.dynamic_shard_count() == 0u) return 0u;
    std::uint32_t count = 0u;
    for (const auto& b : rep.blast_impulses) {
        debris.apply_blast_impulse_mm(b.origin_mm, b.radius_mm, b.peak_impulse_mNs);
        ++count;
    }
    return count;
}

} // namespace islwe::simulation
