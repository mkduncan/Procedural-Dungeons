#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace islwe::simulation {

namespace {

// Molar masses (g/mol * 100) for buoyancy sorting against standard air (28.97 g/mol = 2897)
inline constexpr std::array<std::int32_t, 8> kMolarMassCenti = {
    2801,  // N2
    3200,  // O2
    4401,  // CO2 (heavy -> Zone 0)
    1604,  // CH4 (light -> Zone 2)
    2801,  // CO (slightly buoyant warm -> Zone 2)
    3408,  // H2S (heavy -> Zone 0)
    22200, // RadonTrace (very heavy -> Zone 0)
    2400   // SmokeSpores (warm buoyant smoke/spores -> Zone 2, §9.1, 2.17)
};

inline std::int64_t chamber_water_level_mm(const world::HydroChamberNode& c) noexcept {
    if (c.capacity_mL <= 0) return c.floor_y_mm;
    const std::int64_t h = std::max<std::int64_t>(1000LL, c.ceil_y_mm - c.floor_y_mm);
    const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, c.water_mL)),
                                        static_cast<std::uint64_t>(h));
    const std::int64_t fill_mm =
        static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(c.capacity_mL))).lo);
    return c.floor_y_mm + std::min(h, fill_mm);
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

inline void flush_chamber_gas_to_grid(world::HydroChamberNode& ch, world::SpatialGasGrid& g) noexcept {
    for (int y = 0; y < 3; ++y) {
        for (std::size_t s = 0; s < 8u; ++s) {
            const std::int64_t v = ch.gas_umol[static_cast<std::size_t>(y)][s];
            if (v > 0) {
                (void)add_umol_to_grid_layer(g, y, s, v);
                ch.gas_umol[static_cast<std::size_t>(y)][s] = 0;
            }
        }
    }
}

inline void update_sealed_air_bell_pressure(const world::World& w, std::uint32_t ci,
                                            world::HydroChamberNode& c) noexcept {
    if (!c.sealed || c.vented) {
        c.pressure_Pa = 101'325;
        return;
    }
    const std::int64_t v_min = std::max<std::int64_t>(1'000LL, c.capacity_mL / 20LL);
    const std::int64_t v_gas = std::max(v_min, c.capacity_mL - c.water_mL);

    // True Boyle's / Ideal Gas Law (§8.1, AP4-B3):
    // P [Pa] = (n_tot [umol] * R [8.31446 J/(mol*K)] * T [mK]) / (V_gas [mL] * 1,000)
    //        = (n_tot_umol * 8314 * T_mK) / (V_gas_mL * 1,000,000)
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
    std::int64_t p_raw = 101'325LL;
    if (n_tot_umol > 0) {
        const std::uint64_t t_mK =
            static_cast<std::uint64_t>(std::clamp<std::int32_t>(c.temperature_mK, 200'000, 2'000'000));
        const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(n_tot_umol), 8314ull * t_mK);
        const WideInt128 den = wide_mul_u64(static_cast<std::uint64_t>(v_gas), 1'000'000ull);
        const WideInt128 q = wide_div_u(num, den);
        p_raw = (q.hi != 0 || q.lo > 500'000ull) ? 500'000LL : static_cast<std::int64_t>(q.lo);
    } else {
        const std::int64_t v_ref = std::max<std::int64_t>(v_min, c.capacity_mL / 2LL);
        const WideInt128 num = wide_mul_u64(101'325ull, static_cast<std::uint64_t>(v_ref));
        p_raw = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(v_gas))).lo);
    }
    c.pressure_Pa = static_cast<std::int32_t>(std::clamp<std::int64_t>(p_raw, 40'000LL, 500'000LL));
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

inline bool ensure_water_owner_seeded(world::World& w, StableId oid, std::int64_t pre_water_mL) {
    if (oid.is_null()) return false;
    if (!w.flux_gate.has_balance(oid, tx::ConservedQuantity::WaterMilliliters, 0u)) {
        return w.flux_gate
            .set_balance(oid, tx::ConservedQuantity::WaterMilliliters, 0u, std::max<std::int64_t>(0LL, pre_water_mL))
            .has_value();
    }
    return true;
}

} // namespace

StableId hydro_chamber_flux_owner(const world::World& w, std::uint32_t ci) noexcept {
    if (ci < w.Hcal.chambers.size() && !w.Hcal.chambers[ci].id.is_null()) {
        return w.Hcal.chambers[ci].id;
    }
    return StableId{0x4843414Cull, static_cast<std::uint64_t>(ci) + 1ull};
}

StableId surge_grid_flux_owner(ChunkCoord3D cc) noexcept {
    const std::uint64_t h = (static_cast<std::uint64_t>(cc.x) * 0x9E3779B97F4A7C15ull) ^
                            (static_cast<std::uint64_t>(cc.y) * 0xBF58476D1CE4E5B9ull) ^
                            (static_cast<std::uint64_t>(cc.z) * 0x94D049BB133111EBull);
    return StableId{0x53475244ull, h | 1ull};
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

void step_hydrology(world::World& w, std::int32_t dt_ticks, std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    // 1. Update Boyle's-law sealed air-bell pressures & settle suspended underwater silt over 3,000,000 ticks (25 s)
    const std::int32_t silt_settle = static_cast<std::int32_t>(
        std::max<std::int64_t>(1LL, (121'242LL * static_cast<std::int64_t>(dt_ticks) + 1'500'000LL) / 3'000'000LL));
    for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(w.Hcal.chambers.size()); ++ci) {
        auto& ch = w.Hcal.chambers[ci];
        update_sealed_air_bell_pressure(w, ci, ch);
        if (ch.silt_turbidity_q16 > 0) {
            ch.silt_turbidity_q16 = std::max<std::int32_t>(0, ch.silt_turbidity_q16 - silt_settle);
        }
    }

    // 2. Evaluate hydraulic conductance edges with exact integer mL conservation
    for (std::size_t ei = 0; ei < w.Hcal.conduits.size(); ++ei) {
        auto& edge = w.Hcal.conduits[ei];
        if (edge.node_a >= w.Hcal.chambers.size() || edge.node_b >= w.Hcal.chambers.size()) continue;
        auto& a = w.Hcal.chambers[edge.node_a];
        auto& b = w.Hcal.chambers[edge.node_b];

        const std::int64_t ha = chamber_piezo_head_mm(a);
        const std::int64_t hb = chamber_piezo_head_mm(b);
        const std::int64_t dh = ha - hb;
        if (dh == 0) {
            edge.last_water_flux_mL = 0;
            continue;
        }

        const bool a_to_b = (dh > 0);
        const std::uint32_t donor_ci = a_to_b ? edge.node_a : edge.node_b;
        const std::uint32_t recv_ci = a_to_b ? edge.node_b : edge.node_a;
        auto& donor = a_to_b ? a : b;
        auto& recv = a_to_b ? b : a;
        const std::int64_t abs_dh = a_to_b ? dh : -dh;

        std::int64_t q_rate = 0;
        switch (edge.model) {
        case world::HydraulicEdgeModelId::FreeSurfaceWeir: {
            const std::int64_t h_up = chamber_water_level_mm(donor) - edge.crest_y_mm;
            if (h_up > 0) {
                const std::int64_t sq = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(h_up)));
                q_rate = (edge.conductance * h_up * sq) / 1000LL;
            }
            break;
        }
        case world::HydraulicEdgeModelId::SubmergedOrifice:
        case world::HydraulicEdgeModelId::PressurizedPipe: {
            const std::int64_t sq = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(abs_dh)));
            q_rate = edge.conductance * sq;
            break;
        }
        case world::HydraulicEdgeModelId::SluiceGate: {
            const std::int64_t eff_c = (edge.conductance * static_cast<std::int64_t>(edge.aperture_u16)) / 65535LL;
            const std::int64_t sq = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(abs_dh)));
            q_rate = eff_c * sq;
            break;
        }
        }

        std::int64_t transfer_mL = (q_rate * static_cast<std::int64_t>(dt_ticks)) / kWorldTicksPerSecond;
        // Clamp to exact physical bounds (prevent overshoot past head equilibrium or capacity)
        const std::int64_t max_room = std::max<std::int64_t>(0LL, recv.capacity_mL - recv.water_mL);
        transfer_mL =
            std::clamp<std::int64_t>(transfer_mL, 0LL, std::min({donor.water_mL, max_room, donor.water_mL / 2 + 1}));

        // Advect suspended silt proportionally to water transfer (AP5-A1)
        if (transfer_mL > 0 && donor.silt_turbidity_q16 > 0 && donor.water_mL > 0) {
            const std::int64_t adv_silt = std::min<std::int64_t>(
                donor.silt_turbidity_q16, (static_cast<std::int64_t>(donor.silt_turbidity_q16) * transfer_mL) /
                                              std::max<std::int64_t>(1LL, donor.water_mL));
            donor.silt_turbidity_q16 =
                std::max<std::int32_t>(0, donor.silt_turbidity_q16 - static_cast<std::int32_t>(adv_silt));
            recv.silt_turbidity_q16 =
                std::min<std::int32_t>(121'242, recv.silt_turbidity_q16 + static_cast<std::int32_t>(adv_silt));
        }

        const bool sluice_surge = (edge.model == world::HydraulicEdgeModelId::SluiceGate && edge.aperture_u16 > 0u &&
                                   abs_dh > 350LL && transfer_mL > 0);
        bool recv_is_r4 = false;
        if (sluice_surge) {
            if (auto rit = w.Rcal.regions.find(recv.chunk);
                rit != w.Rcal.regions.end() && rit->second.tier == world::RealizationTier::R4) {
                recv_is_r4 = true;
            } else if (w.Hcal.surge_grids.count(recv.chunk)) {
                recv_is_r4 = true;
            }
        }

        if (sluice_surge && recv_is_r4) {
            // Route conserved volume through local R4 FlashFloodGrid surge wave into receiving sump (AP4-A1)
            if (inject_flash_flood_surge(w, donor_ci, recv.chunk, 16, 16, transfer_mL, recv_ci, &flux_vec)) {
                edge.last_water_flux_mL = a_to_b ? transfer_mL : -transfer_mL;
            } else {
                edge.last_water_flux_mL = 0;
            }
        } else {
            if (transfer_mL > 0) {
                const StableId d_oid = hydro_chamber_flux_owner(w, donor_ci);
                const StableId r_oid = hydro_chamber_flux_owner(w, recv_ci);
                (void)ensure_water_owner_seeded(w, d_oid, donor.water_mL);
                (void)ensure_water_owner_seeded(w, r_oid, recv.water_mL);
                flux_vec.push_back(
                    tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/HYDRO", static_cast<std::uint32_t>(ei)),
                                    StableId{0x434F4E44ull, static_cast<std::uint64_t>(ei) + 1ull}, d_oid, r_oid,
                                    w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, transfer_mL});
            }
            donor.water_mL -= transfer_mL;
            recv.water_mL += transfer_mL;
            edge.last_water_flux_mL = a_to_b ? transfer_mL : -transfer_mL;
        }

        update_sealed_air_bell_pressure(w, a_to_b ? edge.node_a : edge.node_b, donor);
        update_sealed_air_bell_pressure(w, a_to_b ? edge.node_b : edge.node_a, recv);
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
    if (cell_mL <= 1049LL) return Vec3Mm{}; // < 1 mm film exerts negligible drag

    const std::int64_t depth_mm = std::max<std::int64_t>(1LL, cell_mL / 1049LL);
    // Estimate horizontal water velocity (mm/s) from net pipe volumetric flux (mL per 50 ms step)
    const std::int64_t net_fx_mL =
        static_cast<std::int64_t>(grid.flux_e_mL[idx]) - static_cast<std::int64_t>(grid.flux_w_mL[idx]);
    const std::int64_t net_fz_mL =
        static_cast<std::int64_t>(grid.flux_s_mL[idx]) - static_cast<std::int64_t>(grid.flux_n_mL[idx]);
    const std::int64_t denom_h = std::max<std::int64_t>(50LL, depth_mm);
    const std::int64_t vw_x = std::clamp<std::int64_t>((net_fx_mL * 20LL) / denom_h, -12'000LL, 12'000LL);
    const std::int64_t vw_z = std::clamp<std::int64_t>((net_fz_mL * 20LL) / denom_h, -12'000LL, 12'000LL);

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

void step_flash_flood_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs,
                            std::vector<tx::FluxReceipt>* out_flux) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.surge_grids.empty()) return;
    const std::int64_t dt_ms = std::max<std::int64_t>(1LL, floor_div(dt_ticks, kTicksPerMillisecond));

    // Parallel Jacobi snapshot across all resident surge grids: workers read strictly from immutable
    // grid snapshots and emit per-grid delta/spill buffers merged in canonical sorted ChunkCoord3D order
    // (100% bit-identical across 1T.NT and exact 1 mL conservation, §8.1).
    std::vector<ChunkCoord3D> keys;
    std::vector<world::FlashFloodGrid*> grids;
    keys.reserve(w.Hcal.surge_grids.size());
    grids.reserve(w.Hcal.surge_grids.size());
    for (auto& [cc, grid] : w.Hcal.surge_grids) {
        keys.push_back(cc);
        grids.push_back(&grid);
    }

    struct SpillDelta {
        ChunkCoord3D target_cc{};
        std::size_t target_idx{0};
        std::int64_t amount_mL{0};
    };
    struct GridScratch {
        std::array<std::int64_t, 32 * 32> self_delta{};
        std::vector<SpillDelta> external_spills;
    };
    std::vector<GridScratch> scratches(grids.size());

    auto eval_grid = [&](std::size_t gi) {
        const ChunkCoord3D cc = keys[gi];
        auto& grid = *grids[gi];
        auto& sc = scratches[gi];
        if (!grid.active) return;

        // Hydrostatic virtual-pipe shallow-water dynamics with persistent pipe flux momentum,
        // bed friction damping, and gravity wave speed c = sqrt(g * h) (§8.1, AP4-B4).
        const std::int64_t damp_permille = std::clamp<std::int64_t>(1000LL - (dt_ms * 8LL) / 5LL, 720LL, 980LL);

        for (int z = 0; z < 32; ++z) {
            for (int x = 0; x < 32; ++x) {
                const std::size_t idx = static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x);
                const std::int64_t cur_mL = grid.water_mL[idx];
                if (cur_mL <= 0) {
                    grid.flux_n_mL[idx] = 0;
                    grid.flux_s_mL[idx] = 0;
                    grid.flux_e_mL[idx] = 0;
                    grid.flux_w_mL[idx] = 0;
                    continue;
                }

                // 1 cell = 1.024 m x 1.024 m ~= 1.048576 m^2 -> 1 mm depth ~= 1049 mL
                const std::int64_t depth_mm = std::max<std::int64_t>(1LL, cur_mL / 1049LL);
                const std::int64_t h_self = static_cast<std::int64_t>(grid.floor_mm[idx]) + depth_mm;
                // Gravity wave speed c = sqrt(g * h) in mm/s (g = 9810 mm/s^2)
                const std::int64_t wave_c_mm_s =
                    static_cast<std::int64_t>(isqrt64(9810ull * static_cast<std::uint64_t>(depth_mm)));
                // Max pipe outflow per step bounded by shallow-water wave transport (c * h * dx * dt)
                const std::int64_t cfl_pipe_mL = std::max<std::int64_t>(
                    1LL, (wave_c_mm_s * depth_mm * static_cast<std::int64_t>(dt_ticks)) / kWorldTicksPerSecond);

                struct NeighborTarget {
                    ChunkCoord3D target_cc{};
                    std::size_t target_idx{0};
                    std::int64_t raw_out_mL{0};
                    bool valid{false};
                };

                auto eval_neighbor = [&](int nx, int nz, std::int32_t prev_flux_mL) -> NeighborTarget {
                    NeighborTarget nt{};
                    ChunkCoord3D ncc = cc;
                    int tx = nx;
                    int tz = nz;
                    if (tx < 0) {
                        --ncc.x;
                        tx = 31;
                    } else if (tx > 31) {
                        ++ncc.x;
                        tx = 0;
                    }
                    if (tz < 0) {
                        --ncc.z;
                        tz = 31;
                    } else if (tz > 31) {
                        ++ncc.z;
                        tz = 0;
                    }

                    const world::FlashFloodGrid* ngrid = &grid;
                    if (!(ncc == cc)) {
                        auto it = w.Hcal.surge_grids.find(ncc);
                        if (it == w.Hcal.surge_grids.end()) return nt;
                        ngrid = &it->second;
                    }
                    const std::size_t ni = static_cast<std::size_t>(tz) * 32u + static_cast<std::size_t>(tx);
                    const std::int64_t h_nb =
                        static_cast<std::int64_t>(ngrid->floor_mm[ni]) + (ngrid->water_mL[ni] / 1049LL);
                    nt.target_cc = ncc;
                    nt.target_idx = ni;
                    nt.valid = true;

                    // Persistent virtual-pipe update: f_next = max(0, damp * f_prev + accel(dh, c = sqrt(g*h), dt))
                    const std::int64_t dh_mm = h_self - h_nb;
                    const std::int64_t decayed =
                        (static_cast<std::int64_t>(std::max<std::int32_t>(0, prev_flux_mL)) * damp_permille) / 1000LL;
                    const std::int64_t accel =
                        (dh_mm * wave_c_mm_s * static_cast<std::int64_t>(dt_ticks)) / (4096LL * kTicksPerMillisecond);
                    nt.raw_out_mL = std::clamp<std::int64_t>(decayed + accel, 0LL, cfl_pipe_mL);
                    return nt;
                };

                const NeighborTarget nb_n = eval_neighbor(x, z - 1, grid.flux_n_mL[idx]);
                const NeighborTarget nb_s = eval_neighbor(x, z + 1, grid.flux_s_mL[idx]);
                const NeighborTarget nb_e = eval_neighbor(x + 1, z, grid.flux_e_mL[idx]);
                const NeighborTarget nb_w = eval_neighbor(x - 1, z, grid.flux_w_mL[idx]);

                const std::int64_t sum_out = nb_n.raw_out_mL + nb_s.raw_out_mL + nb_e.raw_out_mL + nb_w.raw_out_mL;
                if (sum_out > 0) {
                    const std::int64_t cap_out = std::min<std::int64_t>(cur_mL, sum_out);
                    auto scale = [&](std::int64_t o) -> std::int64_t { return (o * cap_out) / sum_out; };
                    const std::int64_t fn = scale(nb_n.raw_out_mL);
                    const std::int64_t fs = scale(nb_s.raw_out_mL);
                    const std::int64_t fe = scale(nb_e.raw_out_mL);
                    const std::int64_t fw = scale(nb_w.raw_out_mL);
                    const std::int64_t actual = fn + fs + fe + fw;
                    sc.self_delta[idx] -= actual;
                    auto add_to = [&](const NeighborTarget& nt, std::int64_t amt) {
                        if (amt <= 0 || !nt.valid) return;
                        if (nt.target_cc == cc) {
                            sc.self_delta[nt.target_idx] += amt;
                        } else {
                            sc.external_spills.push_back(SpillDelta{nt.target_cc, nt.target_idx, amt});
                        }
                    };
                    add_to(nb_n, fn);
                    add_to(nb_s, fs);
                    add_to(nb_e, fe);
                    add_to(nb_w, fw);
                    grid.flux_n_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(fn, 0x7FFFFFFFLL));
                    grid.flux_s_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(fs, 0x7FFFFFFFLL));
                    grid.flux_e_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(fe, 0x7FFFFFFFLL));
                    grid.flux_w_mL[idx] = static_cast<std::int32_t>(std::min<std::int64_t>(fw, 0x7FFFFFFFLL));
                } else {
                    grid.flux_n_mL[idx] = 0;
                    grid.flux_s_mL[idx] = 0;
                    grid.flux_e_mL[idx] = 0;
                    grid.flux_w_mL[idx] = 0;
                }
            }
        }
    };

    if (jobs && jobs->worker_count() > 1u && grids.size() > 1u) {
        jobs->parallel_for_deterministic(grids.size(), eval_grid);
    } else {
        for (std::size_t gi = 0; gi < grids.size(); ++gi)
            eval_grid(gi);
    }

    std::vector<tx::FluxReceipt> local_flux;
    std::vector<tx::FluxReceipt>& flux_vec = (out_flux != nullptr) ? *out_flux : local_flux;

    // Seed F2 FlashFloodGrid accounts from pre-merge balances before mutating any cells (§4.2)
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        std::int64_t pre_sum = 0LL;
        for (std::int64_t v : grids[gi]->water_mL)
            pre_sum += std::max<std::int64_t>(0LL, v);
        (void)ensure_water_owner_seeded(w, surge_grid_flux_owner(keys[gi]), pre_sum);
    }

    // Canonical deterministic merge in sorted ChunkCoord3D order
    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        auto& grid = *grids[gi];
        const auto& sc = scratches[gi];
        for (std::size_t idx = 0; idx < 32u * 32u; ++idx) {
            grid.water_mL[idx] += sc.self_delta[idx];
        }
        std::map<ChunkCoord3D, std::int64_t> spill_by_target;
        for (const auto& sp : sc.external_spills) {
            w.Hcal.surge_grids[sp.target_cc].water_mL[sp.target_idx] += sp.amount_mL;
            if (sp.amount_mL > 0) {
                spill_by_target[sp.target_cc] += sp.amount_mL;
            }
        }
        const StableId src_sg = surge_grid_flux_owner(keys[gi]);
        for (const auto& [tcc, amt] : spill_by_target) {
            if (amt <= 0) continue;
            const StableId dst_sg = surge_grid_flux_owner(tcc);
            flux_vec.push_back(
                tx::FluxReceipt{make_hydro_flux_tx(w, "ISLWE/FLUX/F2-SPILL", static_cast<std::uint32_t>(gi)), dst_sg,
                                src_sg, dst_sg, w.Omega.now.ticks, tx::ConservedQuantity::WaterMilliliters, 0u, amt});
        }
    }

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
                const StableId sg_oid = surge_grid_flux_owner(cc);
                const StableId sump_oid = hydro_chamber_flux_owner(w, grid.target_sump_node);
                (void)ensure_water_owner_seeded(w, sg_oid, pre_grid);
                (void)ensure_water_owner_seeded(w, sump_oid, sump.water_mL);
                nw[drain_idx] -= drain;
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
            for (auto& fire : w.Rho.fires) {
                if (fire.active && fire.gas_zone == 0 && fire.chamber_index == grid.target_sump_node) {
                    fire.active = false;
                }
            }
        } else {
            grid.active = false;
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
    auto& grid = w.Hcal.gas_grids[chunk];
    grid.chunk = chunk;
    grid.parent_chamber_idx = parent_chamber_idx;
    grid.draft_vx_mm_s = draft_vx_mm_s;
    grid.draft_vz_mm_s = draft_vz_mm_s;
    grid.active = true;

    std::array<std::array<std::int64_t, 8>, 3> base_zones{};
    if (parent_chamber_idx < w.Hcal.chambers.size()) {
        // Move parent chamber gas into the R4 spatial grid without duplicating moles (exact 1 umol conservation).
        base_zones = w.Hcal.chambers[parent_chamber_idx].gas_umol;
        w.Hcal.chambers[parent_chamber_idx].gas_umol = {};
    } else {
        for (int y = 0; y < 3; ++y) {
            base_zones[static_cast<std::size_t>(y)] = {780'000, 209'000, 10'000, 1'000, 0, 0, 0, 0};
        }
    }

    for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
        for (std::size_t s = 0; s < 8u; ++s) {
            const std::int64_t total = std::max<std::int64_t>(0LL, base_zones[static_cast<std::size_t>(y)][s]);
            if (total > 0) {
                (void)add_umol_to_grid_layer(grid, y, s, total);
            }
        }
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

void step_spatial_gas_grids(world::World& w, std::int32_t dt_ticks, JobSystem* jobs) {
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
    struct GasGridScratch {
        std::array<std::array<std::int64_t, 8>, world::SpatialGasGrid::kCellCount> self_delta{};
        std::vector<GasBoundarySpill> external_spills;
    };
    // Stack-allocate scratch when only one grid is resident (avoids a 49 KiB heap alloc/free every tick).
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

    // Pre-fetch the 4 horizontal chunk neighbors once per grid (avoids per-cell std::map lookups).
    struct GridNeighbors {
        std::array<ChunkCoord3D, 4> tcc{};
        std::array<const world::SpatialGasGrid*, 4> gptr{};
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
                                ChunkCoord3D{cc.x, cc.y, cc.z + 1}, ChunkCoord3D{cc.x, cc.y, cc.z - 1}}};
            for (std::size_t d = 0; d < 4u; ++d) {
                nbs_ptr[gi].gptr[d] = find_active_nb(nbs_ptr[gi].tcc[d]);
            }
        }
    } else {
        const ChunkCoord3D cc = keys[0];
        single_nb.tcc = {{ChunkCoord3D{cc.x + 1, cc.y, cc.z}, ChunkCoord3D{cc.x - 1, cc.y, cc.z},
                          ChunkCoord3D{cc.x, cc.y, cc.z + 1}, ChunkCoord3D{cc.x, cc.y, cc.z - 1}}};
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
            std::array<std::int64_t, 8> v_bp_y{};
            for (std::size_t si = 0; si < 8u; ++si) {
                const int dy = buoy_dy_tbl[si];
                if ((dy < 0 && y > 0) || (dy > 0 && y + 1 < kDY)) v_bp_y[si] = buoy_bp_tbl[si];
            }
            for (int z = 0; z < kDZ; ++z) {
                const bool z_int = (z > 0 && z + 1 < kDZ);
                for (int x = 0; x < kDX; ++x) {
                    const std::size_t ci = world::SpatialGasGrid::cell_index(x, y, z);
                    const auto& cell_gas = grid.gas_umol[ci];
                    if (z_int && x > 0 && x + 1 < kDX && !has_adv) {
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
                        continue;
                    }
                    std::array<const std::array<std::int64_t, 8>*, 4> nb_cells{};
                    std::array<std::size_t, 4> nb_tidx{};
                    std::array<bool, 4> nb_local{};

                    if (x + 1 < kDX) {
                        nb_local[0] = true;
                        nb_tidx[0] = ci + 1u;
                        nb_cells[0] = &grid.gas_umol[ci + 1u];
                    } else if (gnb.gptr[0]) {
                        nb_tidx[0] = world::SpatialGasGrid::cell_index(0, y, z);
                        nb_cells[0] = &gnb.gptr[0]->gas_umol[nb_tidx[0]];
                    }
                    if (x > 0) {
                        nb_local[1] = true;
                        nb_tidx[1] = ci - 1u;
                        nb_cells[1] = &grid.gas_umol[ci - 1u];
                    } else if (gnb.gptr[1]) {
                        nb_tidx[1] = world::SpatialGasGrid::cell_index(kDX - 1, y, z);
                        nb_cells[1] = &gnb.gptr[1]->gas_umol[nb_tidx[1]];
                    }
                    if (z + 1 < kDZ) {
                        nb_local[2] = true;
                        nb_tidx[2] = ci + static_cast<std::size_t>(kDX);
                        nb_cells[2] = &grid.gas_umol[nb_tidx[2]];
                    } else if (gnb.gptr[2]) {
                        nb_tidx[2] = world::SpatialGasGrid::cell_index(x, y, 0);
                        nb_cells[2] = &gnb.gptr[2]->gas_umol[nb_tidx[2]];
                    }
                    if (z > 0) {
                        nb_local[3] = true;
                        nb_tidx[3] = ci - static_cast<std::size_t>(kDX);
                        nb_cells[3] = &grid.gas_umol[nb_tidx[3]];
                    } else if (gnb.gptr[3]) {
                        nb_tidx[3] = world::SpatialGasGrid::cell_index(x, y, kDZ - 1);
                        nb_cells[3] = &gnb.gptr[3]->gas_umol[nb_tidx[3]];
                    }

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
                        int vy = y;
                        const int dy = buoy_dy_tbl[si];
                        if (dy < 0 && y > 0) {
                            vy = y - 1;
                            raw_v = (cur * buoy_bp_tbl[si]) / 10000LL;
                            sum_out += raw_v;
                        } else if (dy > 0 && y + 1 < kDY) {
                            vy = y + 1;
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
                        if (raw_v > 0 && vy != y) {
                            const std::int64_t vamt = exact_unscaled ? raw_v : ((raw_v * cur) / sum_out);
                            if (vamt > 0) {
                                sent += vamt;
                                const std::size_t vidx = (dy < 0) ? (ci - kLayerStride) : (ci + kLayerStride);
                                sc.self_delta[vidx][si] += vamt;
                            }
                        }
                        sc.self_delta[ci][si] -= sent;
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

    for (std::size_t gi = 0; gi < grids.size(); ++gi) {
        auto& grid = *grids[gi];
        const auto& sc = scratches_ptr[gi];
        for (std::size_t ci = 0; ci < world::SpatialGasGrid::kCellCount; ++ci) {
            for (std::size_t s = 0; s < 8u; ++s) {
                grid.gas_umol[ci][s] += sc.self_delta[ci][s];
            }
        }
        for (const auto& sp : sc.external_spills) {
            w.Hcal.gas_grids[sp.target_cc].gas_umol[sp.target_idx][sp.species] += sp.amount_umol;
        }
    }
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

void step_acid_mine_drainage(world::World& w, std::int32_t dt_ticks, JobSystem* jobs) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;
    const std::size_t n = w.Hcal.chambers.size();
    struct AmdMark {
        bool reacted{false};
        bool damp{false};
        bool acidic{false};
        ChunkCoord3D chunk{};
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
        const std::int64_t o2 = ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] + grid_floor_o2[i];
        if (o2 <= 0) {
            marks[i] = AmdMark{false, is_damp, ch.pH_q8 < 1152, ch.chunk};
            return;
        }

        // Pyrite oxidation lowers pH_q8 linearly with dt_ticks (exact step-size invariance: 20x6000 == 1x120000,
        // AP4-E9)
        const std::int32_t target_pH_q8 = ch.exposes_sulfide ? 640 : 960; // 2.50 vs 3.75
        if (ch.pH_q8 > target_pH_q8) {
            const std::int32_t drop =
                static_cast<std::int32_t>((static_cast<std::int64_t>(dt_ticks) * 40LL) / kWorldTicksPerSecond);
            ch.pH_q8 = std::max(target_pH_q8, ch.pH_q8 - drop);
        }
        const std::int32_t heat_inc =
            static_cast<std::int32_t>((static_cast<std::int64_t>(dt_ticks) * 20LL) / kWorldTicksPerSecond);
        ch.temperature_mK = std::min<std::int32_t>(330'000, ch.temperature_mK + heat_inc);
        marks[i] = AmdMark{true, true, ch.pH_q8 < 1152, ch.chunk};
    };

    if (jobs && jobs->worker_count() > 1u && n >= 64u) {
        jobs->parallel_for_deterministic(n, eval_ch);
    } else {
        for (std::size_t i = 0; i < n; ++i)
            eval_ch(i);
    }

    const std::int32_t base_corr =
        static_cast<std::int32_t>((static_cast<std::int64_t>(dt_ticks) * 20LL) / kWorldTicksPerSecond);
    const std::uint32_t ochre_inc = static_cast<std::uint32_t>(
        std::max<std::int64_t>(0LL, (static_cast<std::int64_t>(dt_ticks) * 5120LL) / kWorldTicksPerSecond));
    const std::int32_t bolt_decay = std::max<std::int32_t>(0, base_corr * 2);
    for (std::size_t i = 0; i < n; ++i) {
        if (marks[i].reacted && ochre_inc > 0u) {
            // Precipitate yellowboy ochre crust onto surface channel M (dt_ms-scaled: 256 per 50 ms tick)
            auto& surf = w.M.chunks[marks[i].chunk];
            surf.chunk = marks[i].chunk;
            surf.yellowboy_ochre_u16 = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(surf.yellowboy_ochre_u16) + ochre_inc));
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
                    if (!sp.collapsed && sp.shoring_support_mm > 0 && bolt_decay > 0) {
                        sp.shoring_support_mm = std::max<std::int32_t>(0, sp.shoring_support_mm - bolt_decay);
                    }
                }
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

void step_three_zone_gases_and_wind(world::World& w, std::int32_t dt_ticks, JobSystem* jobs) {
    ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0 || w.Hcal.chambers.empty()) return;
    w.Hcal.barometric_phase_ticks += dt_ticks;
    const std::int64_t dt_ms = std::max<std::int64_t>(1LL, floor_div(dt_ticks, kTicksPerMillisecond));

    // 0. Ensure any residual gas in R4-promoted chambers is flushed into their active SpatialGasGrid
    // so chamber gas and spatial grid gas never split into separate pools.
    const std::size_t nc = w.Hcal.chambers.size();
    std::vector<world::SpatialGasGrid*> chamber_grids(nc, nullptr);
    for (std::size_t ci = 0; ci < nc; ++ci) {
        chamber_grids[ci] = find_active_gas_grid_for_chamber(w, static_cast<std::uint32_t>(ci));
        if (chamber_grids[ci] != nullptr) {
            flush_chamber_gas_to_grid(w.Hcal.chambers[ci], *chamber_grids[ci]);
        }
    }

    // 1. Quiescent vertical buoyancy stratification across Zone 0 (Floor), Zone 1 (Mid), Zone 2 (Ceiling Dome) (§9.1)
    // Conserves exact total umol per species. Each chamber is strictly independent -> data-parallel.
    const std::int64_t gas_scale = static_cast<std::int64_t>(w.Omega.rules.gameplay.gas_emission_scale_u16);
    auto stratify_ch = [&, gas_scale](std::size_t ci) {
        auto& ch = w.Hcal.chambers[ci];
        // Desorb CH4 firedamp in coal-measure chambers into Zone 2, scaled by gameplay.gas_emission_scale_u16 (AP1-C3)
        if (ch.exposes_coal && gas_scale > 0) {
            const std::int64_t emit =
                (static_cast<std::int64_t>(dt_ticks) * 8LL * gas_scale) / (32768LL * kTicksPerMillisecond);
            if (emit > 0) {
                ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] += emit;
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
                // Heavy gas (CO2, H2S, Radon): sinks Zone 2 -> Zone 1 -> Zone 0
                const std::int64_t d21 = (ch.gas_umol[2][us] * rate_bp) / 10000LL;
                const std::int64_t d10 = (ch.gas_umol[1][us] * rate_bp) / 10000LL;
                ch.gas_umol[2][us] -= d21;
                ch.gas_umol[1][us] += d21 - d10;
                ch.gas_umol[0][us] += d10;
            } else {
                // Light gas (CH4, CO): rises Zone 0 -> Zone 1 -> Zone 2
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

    // Flush any coal-seam CH4 emitted into R4-promoted chambers directly into their active SpatialGasGrid.
    for (std::size_t ci = 0; ci < nc; ++ci) {
        if (chamber_grids[ci] != nullptr) {
            flush_chamber_gas_to_grid(w.Hcal.chambers[ci], *chamber_grids[ci]);
        }
    }

    // 2. Barometric tide (surface-linked chambers only) & antisymmetric thermal chimney-effect wind (§9.1, AP4-B6)
    const std::int64_t baro_sin =
        math::sin_q16(floor_mod(floor_div(w.Hcal.barometric_phase_ticks, 12'000LL), math::kTwoPiQ16));
    const std::int64_t baro_Pa = math::mul_q16(baro_sin, 180LL);

    for (auto& edge : w.Hcal.conduits) {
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
            (edge.model == world::HydraulicEdgeModelId::SluiceGate)
                ? ((edge.air_conductance * static_cast<std::int64_t>(edge.aperture_u16)) / 65535LL)
                : edge.air_conductance;
        const std::int64_t q_air = (dp_total >= 0 ? 1LL : -1LL) * eff_air_c *
                                   static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(abs_dp)));
        edge.last_air_flux_mL = q_air;

        // Multi-chamber wind gas & spore/smoke advection across conduits (§9.1):
        // Conserves exact integer umol across connected chambers and active R4 SpatialGasGrids.
        world::SpatialGasGrid* ga = chamber_grids[edge.node_a];
        world::SpatialGasGrid* gb = chamber_grids[edge.node_b];
        if (q_air != 0) {
            auto& donor = (q_air > 0) ? a : b;
            auto& recv = (q_air > 0) ? b : a;
            world::SpatialGasGrid* g_donor = (q_air > 0) ? ga : gb;
            world::SpatialGasGrid* g_recv = (q_air > 0) ? gb : ga;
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
                    }
                }
            }
            // Advect olfaction scent plume strictly downwind along conduit air flux (§11.4, AP4-C6)
            if (donor.scent_intensity_q16 > 64) {
                const std::int64_t scent_frac_bp =
                    std::clamp<std::int64_t>((abs_q * dt_ticks) / (4'000LL * kTicksPerMillisecond), 250LL, 5'000LL);
                const std::int32_t sent = static_cast<std::int32_t>(
                    (static_cast<std::int64_t>(donor.scent_intensity_q16) * scent_frac_bp) / 10'000LL);
                if (sent > 0) {
                    const std::int32_t new_recv = std::min<std::int32_t>(65536, recv.scent_intensity_q16 + sent);
                    if (new_recv > recv.scent_intensity_q16) {
                        recv.scent_intensity_q16 = new_recv;
                        recv.scent_source_chunk = donor.scent_source_chunk;
                    }
                }
            }
        }

        // Reynolds / Richardson turbulent vertical mixing (§9.1, AP4-B8):
        // Re = v_air * D_h / nu_air (D_h = 2,000 mm, nu_air = 15 mm^2/s); mixing triggers when Re > 2,300
        // and scales inversely with buoyancy Richardson stability number Ri = g*H*(delta_rho/rho) / v^2.
        const std::int64_t abs_q_air = (q_air >= 0) ? q_air : -q_air;
        const std::int64_t v_air_mm_s = std::min<std::int64_t>(20'000LL, abs_q_air * 2LL);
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
}

SafetyLampReading evaluate_safety_lamp(const world::HydroChamberNode& chamber, std::uint8_t gas_zone) noexcept {
    SafetyLampReading r{};
    const std::uint8_t z = std::min<std::uint8_t>(gas_zone, 2u);
    const std::int64_t tot = zone_total_umol(chamber, z);
    if (tot <= 0) {
        r.o2_permille = 0;
        r.flame_dim_red = true;
        r.flame_extinguished = true;
        return r;
    }

    const std::int64_t o2 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)];
    const std::int64_t ch4 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)];
    const std::int64_t co2 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)];

    r.o2_permille = static_cast<std::int32_t>((o2 * 1000LL) / tot);
    r.ch4_permille = static_cast<std::int32_t>((ch4 * 1000LL) / tot);
    r.co2_permille = static_cast<std::int32_t>((co2 * 1000LL) / tot);

    // §9.1 exact thresholds:
    // X_O2 < 0.165 -> dim/redden; X_O2 < 0.125 -> extinguished
    r.flame_dim_red = (r.o2_permille < 165);
    r.flame_extinguished = (r.o2_permille < 125);

    // X_CH4 in [0.010, 0.049] -> pale-blue methane aureole cap
    if (!r.flame_extinguished && r.ch4_permille >= 10 && r.ch4_permille <= 49) {
        r.methane_halo_q16 = static_cast<std::int32_t>(((r.ch4_permille - 9) * 65536LL) / 40LL);
    } else if (!r.flame_extinguished && r.ch4_permille >= 50 && r.ch4_permille <= 150) {
        r.methane_halo_q16 = 65536;
    }

    // Explosive firedamp envelope: CH4 in [5.0%, 15.0%] and O2 >= 12.0%
    r.explosive_envelope = (r.ch4_permille >= 50 && r.ch4_permille <= 150 && r.o2_permille >= 120);
    return r;
}

FireStepReport step_fire_and_deflagration(world::World& w, std::int32_t dt_ticks) {
    ScopedDeterministicFp fp_guard;
    FireStepReport rep{};
    if (dt_ticks <= 0) return rep;

    for (auto& fire : w.Rho.fires) {
        if (!fire.active || fire.chamber_index >= w.Hcal.chambers.size()) continue;
        auto& ch = w.Hcal.chambers[fire.chamber_index];
        world::SpatialGasGrid* fg = find_active_gas_grid_for_chamber(w, fire.chamber_index);
        if (fg != nullptr) {
            flush_chamber_gas_to_grid(ch, *fg);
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
        auto add_zone_species = [&](world::GasSpecies sp, std::int64_t delta) noexcept {
            const std::size_t si = static_cast<std::size_t>(sp);
            if (fg != nullptr) {
                (void)add_umol_to_grid_layer(*fg, z, si, delta);
            } else {
                ch.gas_umol[z][si] = std::max<std::int64_t>(0LL, ch.gas_umol[z][si] + delta);
            }
        };

        const std::int64_t o2_avail = get_zone_species(world::GasSpecies::O2);
        const std::int64_t ch4_avail = get_zone_species(world::GasSpecies::CH4);
        const std::int64_t o2_permille = (o2_avail * 1000LL) / tot;
        const std::int64_t ch4_permille = (ch4_avail * 1000LL) / tot;

        // Self-extinguishes below 12.0% O2 or out of fuel (§9.1)
        if (o2_permille < 120 || fire.fuel_g <= 0 || fire.temperature_mK < 520'000) {
            fire.active = false;
            if (o2_permille < 120) ++rep.fires_extinguished_low_o2;
            continue;
        }

        // Unshielded flame inside 5.0%-15.0% CH4 firedamp envelope triggers stoichiometric deflagration.
        // Shielded Davy/Geordie safety lamp NEVER ignites CH4 while intact (§9.1).
        if (!fire.shielded_safety_lamp && w.Omega.rules.gameplay.enable_firedamp_deflagration && ch4_permille >= 50 &&
            ch4_permille <= 150 && o2_permille >= 120) {
            // CH4 + 2 O2 -> CO2 + 2 H2O
            const std::int64_t react_ch4 = std::min<std::int64_t>(ch4_avail, o2_avail / 2LL);
            add_zone_species(world::GasSpecies::CH4, -react_ch4);
            add_zone_species(world::GasSpecies::O2, -(react_ch4 * 2LL));
            add_zone_species(world::GasSpecies::CO2, react_ch4);
            add_zone_species(world::GasSpecies::SmokeSpores, react_ch4 / 4LL);
            ch.pressure_Pa = std::min<std::int32_t>(650'000, ch.pressure_Pa + 240'000);
            ch.temperature_mK = std::min<std::int32_t>(1'800'000, ch.temperature_mK + 850'000);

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
            }

            // Propagate attenuated blast overpressure & afterdamp smoke across open conduits (§9.1)
            for (const auto& edge : w.Hcal.conduits) {
                const bool from_a = (edge.node_a == fire.chamber_index && edge.node_b < w.Hcal.chambers.size());
                const bool from_b = (edge.node_b == fire.chamber_index && edge.node_a < w.Hcal.chambers.size());
                if (!from_a && !from_b) continue;
                if (edge.model == world::HydraulicEdgeModelId::SluiceGate && edge.aperture_u16 == 0u) continue;
                const std::uint32_t adj_idx = from_a ? edge.node_b : edge.node_a;
                auto& adj = w.Hcal.chambers[adj_idx];
                const std::int32_t pulse_Pa = (edge.model == world::HydraulicEdgeModelId::SluiceGate)
                                                  ? static_cast<std::int32_t>((65'000LL * edge.aperture_u16) / 65535LL)
                                                  : 65'000;
                adj.pressure_Pa = std::min<std::int32_t>(550'000, adj.pressure_Pa + pulse_Pa);
                const std::int64_t smoke_push = get_zone_species(world::GasSpecies::SmokeSpores) / 8LL;
                if (smoke_push > 0) {
                    add_zone_species(world::GasSpecies::SmokeSpores, -smoke_push);
                    if (world::SpatialGasGrid* adj_g = find_active_gas_grid_for_chamber(w, adj_idx)) {
                        (void)add_umol_to_grid_layer(
                            *adj_g, 1, static_cast<std::size_t>(world::GasSpecies::SmokeSpores), smoke_push);
                    } else {
                        adj.gas_umol[1][static_cast<std::size_t>(world::GasSpecies::SmokeSpores)] += smoke_push;
                    }
                }
            }
            const Vec3Mm blast_pos{ch.chunk.x * kChunkExtentMm + 16'384LL, ch.floor_y_mm + 2'000LL,
                                   ch.chunk.z * kChunkExtentMm + 16'384LL};
            w.Theta.append_event(w.Omega.now, world::WorldEventType::FiredampBlast, fire.id, ch.id, ch.chunk, blast_pos,
                                 "Stoichiometric CH4 firedamp deflagration");
            ++rep.firedamp_deflagrations;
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
        add_zone_species(world::GasSpecies::O2, -o2_burn_umol);
        add_zone_species(world::GasSpecies::CO2, (o2_burn_umol * 90) / 100);
        add_zone_species(world::GasSpecies::CO, (o2_burn_umol * 8) / 100);
        add_zone_species(world::GasSpecies::SmokeSpores, (o2_burn_umol * 2) / 100);
        const std::int32_t heat_add = is_uncontrolled_blaze ? static_cast<std::int32_t>(burn_g * 80) : 2;
        ch.temperature_mK = std::min<std::int32_t>(950'000, ch.temperature_mK + heat_add);
        // Uncontrolled mine fires / flares (>= 900 K) gradually burn overhead oak timber shoring (§9.2.1, AP4-A4, 2.7)
        if (is_uncontrolled_blaze) {
            const std::int32_t burn_shoring_mm =
                static_cast<std::int32_t>(std::max<std::int64_t>(1LL, dt_ticks / 3'000LL));
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == ch.chunk && !sp.collapsed && sp.shoring_support_mm > 0) {
                    sp.shoring_support_mm = std::max<std::int32_t>(0, sp.shoring_support_mm - burn_shoring_mm);
                }
            }
        }
        ++rep.fires_burned;
    }
    return rep;
}

} // namespace islwe::simulation
