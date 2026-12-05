#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>

namespace islwe::simulation {

namespace {

// Molar masses (g/mol * 100) for buoyancy sorting against standard air (28.97 g/mol = 2897)
inline constexpr std::array<std::int32_t, 8> kMolarMassCenti = {
    2801, // N2
    3200, // O2
    4401, // CO2 (heavy -> Zone 0)
    1604, // CH4 (light -> Zone 2)
    2801, // CO (slightly buoyant warm -> Zone 2)
    3408, // H2S (heavy -> Zone 0)
    22200,// RadonTrace (very heavy -> Zone 0)
    2950  // SmokeSpores
};

inline std::int64_t chamber_water_level_mm(const world::HydroChamberNode& c) noexcept {
    if (c.capacity_mL <= 0) return c.floor_y_mm;
    const std::int64_t h = std::max<std::int64_t>(1000LL, c.ceil_y_mm - c.floor_y_mm);
    const WideInt128 num = wide_mul_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, c.water_mL)),
                                        static_cast<std::uint64_t>(h));
    const std::int64_t fill_mm = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(c.capacity_mL))).lo);
    return c.floor_y_mm + std::min(h, fill_mm);
}

inline std::int64_t chamber_piezo_head_mm(const world::HydroChamberNode& c) noexcept {
    // H_i = z_i + h_water + (P_gas - P_atm) / (rho * g), rho*g ~= 9.81 Pa/mm
    const std::int64_t p_head_mm = (static_cast<std::int64_t>(c.pressure_Pa) - 101'325LL) * 100LL / 981LL;
    return chamber_water_level_mm(c) + p_head_mm;
}

inline void update_sealed_air_bell_pressure(world::HydroChamberNode& c) noexcept {
    if (!c.sealed || c.vented) {
        c.pressure_Pa = 101'325;
        return;
    }
    const std::int64_t v_min = std::max<std::int64_t>(1'000LL, c.capacity_mL / 20LL);
    const std::int64_t v_gas = std::max(v_min, c.capacity_mL - c.water_mL);
    // Boyle's law: P = P_atm * (0.5 * V_cap) / v_gas * (T / 286K)
    const std::int64_t v_ref = std::max<std::int64_t>(v_min, c.capacity_mL / 2LL);
    const WideInt128 num = wide_mul_u64(101'325ull, static_cast<std::uint64_t>(v_ref));
    const std::int64_t p_raw = static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(static_cast<std::uint64_t>(v_gas))).lo);
    c.pressure_Pa = static_cast<std::int32_t>(std::clamp<std::int64_t>(p_raw, 40'000LL, 500'000LL));
}

inline std::int64_t zone_total_umol(const world::HydroChamberNode& c, std::uint8_t zone) noexcept {
    std::int64_t sum = 0;
    for (int s = 0; s < 8; ++s) sum += std::max<std::int64_t>(0LL, c.gas_umol[zone][s]);
    return sum;
}

} // namespace

std::int64_t total_hydro_water_mL(const world::World& w) noexcept {
    std::int64_t total = 0;
    for (const auto& ch : w.Hcal.chambers) total += ch.water_mL;
    for (const auto& [cc, grid] : w.Hcal.surge_grids) {
        for (std::int64_t cell_mL : grid.water_mL) total += cell_mL;
    }
    return total;
}

void step_hydrology(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0 || w.Hcal.chambers.empty()) return;

    // 1. Update Boyle's-law sealed air-bell pressures first
    for (auto& ch : w.Hcal.chambers) {
        update_sealed_air_bell_pressure(ch);
    }

    // 2. Evaluate hydraulic conductance edges with exact integer mL conservation
    for (auto& edge : w.Hcal.conduits) {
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

        std::int64_t transfer_mL = (q_rate * static_cast<std::int64_t>(dt_ms)) / 1000LL;
        // Clamp to exact physical bounds (prevent overshoot past head equilibrium or capacity)
        const std::int64_t max_room = std::max<std::int64_t>(0LL, recv.capacity_mL - recv.water_mL);
        transfer_mL = std::clamp<std::int64_t>(transfer_mL, 0LL, std::min({donor.water_mL, max_room, donor.water_mL / 2 + 1}));

        donor.water_mL -= transfer_mL;
        recv.water_mL += transfer_mL;
        edge.last_water_flux_mL = a_to_b ? transfer_mL : -transfer_mL;

        update_sealed_air_bell_pressure(donor);
        update_sealed_air_bell_pressure(recv);
    }
}

bool inject_flash_flood_surge(world::World& w,
                              std::uint32_t donor_chamber_idx,
                              ChunkCoord3D chunk,
                              int cell_x,
                              int cell_z,
                              std::int64_t volume_mL,
                              std::uint32_t target_sump_idx)
{
    if (donor_chamber_idx >= w.Hcal.chambers.size() || target_sump_idx >= w.Hcal.chambers.size()) return false;
    auto& donor = w.Hcal.chambers[donor_chamber_idx];
    const std::int64_t take = std::clamp<std::int64_t>(volume_mL, 0LL, donor.water_mL);
    if (take <= 0) return false;

    auto& grid = w.Hcal.surge_grids[chunk];
    grid.chunk = chunk;
    grid.target_sump_node = target_sump_idx;
    grid.active = true;
    const int cx = std::clamp(cell_x, 0, 31);
    const int cz = std::clamp(cell_z, 0, 31);
    donor.water_mL -= take;
    grid.water_mL[static_cast<std::size_t>(cz * 32 + cx)] += take;
    return true;
}

void step_flash_flood_grids(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0) return;

    for (auto& [cc, grid] : w.Hcal.surge_grids) {
        if (!grid.active) continue;
        std::array<std::int64_t, 32 * 32> next_water = grid.water_mL;
        std::int64_t total_rem = 0;

        for (int z = 0; z < 32; ++z) {
            for (int x = 0; x < 32; ++x) {
                const std::size_t idx = static_cast<std::size_t>(z * 32 + x);
                const std::int64_t cur_mL = grid.water_mL[idx];
                if (cur_mL <= 0) continue;

                // 1 cell = 1.024 m x 1.024 m ~= 1.048576 m^2 -> 1 mm depth ~= 1049 mL
                const std::int64_t h_self = static_cast<std::int64_t>(grid.floor_mm[idx]) + (cur_mL / 1049LL);

                std::int64_t out_n = 0, out_s = 0, out_e = 0, out_w = 0;
                auto calc_out = [&](int nx, int nz) -> std::int64_t {
                    if (nx < 0 || nx >= 32 || nz < 0 || nz >= 32) return 0;
                    const std::size_t ni = static_cast<std::size_t>(nz * 32 + nx);
                    const std::int64_t h_nb = static_cast<std::int64_t>(grid.floor_mm[ni]) + (grid.water_mL[ni] / 1049LL);
                    if (h_self <= h_nb) return 0;
                    return ((h_self - h_nb) * 200LL * dt_ms) / 1000LL;
                };
                out_n = calc_out(x, z - 1);
                out_s = calc_out(x, z + 1);
                out_e = calc_out(x + 1, z);
                out_w = calc_out(x - 1, z);

                const std::int64_t sum_out = out_n + out_s + out_e + out_w;
                if (sum_out > 0) {
                    const std::int64_t cap_out = std::min<std::int64_t>(cur_mL, sum_out);
                    auto scale = [&](std::int64_t o) -> std::int64_t {
                        return (o * cap_out) / sum_out;
                    };
                    const std::int64_t fn = scale(out_n);
                    const std::int64_t fs = scale(out_s);
                    const std::int64_t fe = scale(out_e);
                    const std::int64_t fw = scale(out_w);
                    const std::int64_t actual = fn + fs + fe + fw;
                    next_water[idx] -= actual;
                    if (z > 0)  next_water[static_cast<std::size_t>((z - 1) * 32 + x)] += fn;
                    if (z < 31) next_water[static_cast<std::size_t>((z + 1) * 32 + x)] += fs;
                    if (x < 31) next_water[static_cast<std::size_t>(z * 32 + (x + 1))] += fe;
                    if (x > 0)  next_water[static_cast<std::size_t>(z * 32 + (x - 1))] += fw;
                    grid.flux_n_mL[idx] = static_cast<std::int32_t>(fn);
                    grid.flux_s_mL[idx] = static_cast<std::int32_t>(fs);
                    grid.flux_e_mL[idx] = static_cast<std::int32_t>(fe);
                    grid.flux_w_mL[idx] = static_cast<std::int32_t>(fw);
                }
            }
        }

        // Drain conservatively from lowest sump corner (31, 31) into receiving HydroGraph sump node
        if (grid.target_sump_node < w.Hcal.chambers.size()) {
            auto& sump = w.Hcal.chambers[grid.target_sump_node];
            const std::size_t drain_idx = 31u * 32u + 31u;
            const std::int64_t room = std::max<std::int64_t>(0LL, sump.capacity_mL - sump.water_mL);
            const std::int64_t drain = std::min({next_water[drain_idx], room, std::max<std::int64_t>(1000LL, next_water[drain_idx] / 4)});
            next_water[drain_idx] -= drain;
            sump.water_mL += drain;
        }

        // Extinguish floor-level fires in chunks with active surge water
        for (std::int64_t v : next_water) total_rem += v;
        if (total_rem > 0) {
            for (auto& fire : w.Rho.fires) {
                if (fire.active && fire.gas_zone == 0 && fire.chamber_index == grid.target_sump_node) {
                    fire.active = false;
                }
            }
        }

        grid.water_mL = next_water;
        if (total_rem == 0) grid.active = false;
    }
}

void step_acid_mine_drainage(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0) return;
    for (auto& ch : w.Hcal.chambers) {
        if (!ch.exposes_sulfide && !ch.exposes_coal) continue;
        if (ch.water_mL <= 0) continue;
        const std::int64_t o2 = ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)];
        if (o2 <= 0) continue;

        // Pyrite oxidation lowers pH_q8 toward 563..1024 (2.20..4.00) and releases exothermic heat (§8.1)
        const std::int32_t target_pH_q8 = ch.exposes_sulfide ? 640 : 960; // 2.50 vs 3.75
        if (ch.pH_q8 > target_pH_q8) {
            const std::int32_t drop = std::max<std::int32_t>(1, (dt_ms * 4) / 1000);
            ch.pH_q8 = std::max(target_pH_q8, ch.pH_q8 - drop);
        }
        ch.temperature_mK = std::min<std::int32_t>(330'000, ch.temperature_mK + std::max<std::int32_t>(1, dt_ms / 100));

        // Precipitate yellowboy ochre crust onto surface channel M
        auto& surf = w.M.chunks[ch.chunk];
        surf.chunk = ch.chunk;
        surf.yellowboy_ochre_u16 = static_cast<std::uint16_t>(
            std::min<std::uint32_t>(65535u, static_cast<std::uint32_t>(surf.yellowboy_ochre_u16) + 256u));

        // Accelerate Rho iron corrosion 6x when acidic (pH < 4.5 -> pH_q8 < 1152)
        if (ch.pH_q8 < 1152) {
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == ch.chunk) {
                    sp.iron_corrosion_u16 = std::min<std::int32_t>(65535, sp.iron_corrosion_u16 + 6 * std::max<std::int32_t>(1, dt_ms / 50));
                }
            }
        }
    }
}

void step_three_zone_gases_and_wind(world::World& w, std::int32_t dt_ms) {
    if (dt_ms <= 0 || w.Hcal.chambers.empty()) return;
    w.Hcal.barometric_phase_ticks += dt_ms;

    // 1. Quiescent vertical buoyancy stratification across Zone 0 (Floor), Zone 1 (Mid), Zone 2 (Ceiling Dome) (§8.2)
    // Conserves exact total umol per species!
    for (auto& ch : w.Hcal.chambers) {
        // Desorb CH4 firedamp in coal-measure chambers into Zone 2
        if (ch.exposes_coal) {
            ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] += std::max<std::int64_t>(1LL, dt_ms * 8LL);
        }

        for (int s = 0; s < 8; ++s) {
            const std::int32_t dm = kMolarMassCenti[static_cast<std::size_t>(s)] - 2897;
            const std::int32_t abs_dm = (dm < 0) ? -dm : dm;
            if (abs_dm < 50) continue;

            // Rate scaled in per-10000 units (up to 4% per second for very heavy/light gases)
            const std::int64_t rate_bp = std::min<std::int64_t>(400LL, (static_cast<std::int64_t>(abs_dm) * dt_ms) / 4000LL);
            if (rate_bp <= 0) continue;

            if (dm > 0) {
                // Heavy gas (CO2, H2S, Radon): sinks Zone 2 -> Zone 1 -> Zone 0
                const std::int64_t d21 = (ch.gas_umol[2][s] * rate_bp) / 10000LL;
                const std::int64_t d10 = (ch.gas_umol[1][s] * rate_bp) / 10000LL;
                ch.gas_umol[2][s] -= d21;
                ch.gas_umol[1][s] += d21 - d10;
                ch.gas_umol[0][s] += d10;
            } else {
                // Light gas (CH4, CO): rises Zone 0 -> Zone 1 -> Zone 2
                const std::int64_t d01 = (ch.gas_umol[0][s] * rate_bp) / 10000LL;
                const std::int64_t d12 = (ch.gas_umol[1][s] * rate_bp) / 10000LL;
                ch.gas_umol[0][s] -= d01;
                ch.gas_umol[1][s] += d01 - d12;
                ch.gas_umol[2][s] += d12;
            }
        }
    }

    // 2. Barometric tide & thermal chimney-effect wind across conduits (§8.2)
    const std::int64_t baro_sin = math::sin_q16((w.Hcal.barometric_phase_ticks / 100LL) % math::kTwoPiQ16);
    const std::int64_t baro_Pa = math::mul_q16(baro_sin, 180LL);

    for (auto& edge : w.Hcal.conduits) {
        if (edge.node_a >= w.Hcal.chambers.size() || edge.node_b >= w.Hcal.chambers.size()) continue;
        auto& a = w.Hcal.chambers[edge.node_a];
        auto& b = w.Hcal.chambers[edge.node_b];

        // Chimney buoyancy head dP = (rho_i - rho_j) * g * dz, approximated via temperature & elevation difference
        const std::int64_t dz_m = (b.floor_y_mm - a.floor_y_mm) / 1000LL;
        const std::int64_t dT_K = (a.temperature_mK - b.temperature_mK) / 1000LL;
        const std::int64_t dp_chimney = (dT_K * dz_m) / 25LL;
        const std::int64_t dp_total = (static_cast<std::int64_t>(a.pressure_Pa) - b.pressure_Pa) + dp_chimney + baro_Pa;

        const std::int64_t abs_dp = (dp_total < 0) ? -dp_total : dp_total;
        const std::int64_t q_air = (dp_total >= 0 ? 1LL : -1LL) * edge.air_conductance *
                                   static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(abs_dp)));
        edge.last_air_flux_mL = q_air;

        // Turbulent airflow mixes zones when strong draft exists
        if (abs_dp > 25) {
            const std::int64_t mix_bp = std::min<std::int64_t>(500LL, (abs_dp * dt_ms) / 2000LL);
            auto mix_chamber = [mix_bp](world::HydroChamberNode& ch) {
                for (int s = 0; s < 8; ++s) {
                    const std::int64_t avg = (ch.gas_umol[0][s] + ch.gas_umol[1][s] + ch.gas_umol[2][s]) / 3LL;
                    const std::int64_t d0 = ((avg - ch.gas_umol[0][s]) * mix_bp) / 10000LL;
                    const std::int64_t d2 = ((avg - ch.gas_umol[2][s]) * mix_bp) / 10000LL;
                    ch.gas_umol[0][s] += d0;
                    ch.gas_umol[2][s] += d2;
                    ch.gas_umol[1][s] -= (d0 + d2); // Exact umol conservation!
                }
            };
            mix_chamber(a);
            mix_chamber(b);
        }
    }
}

SafetyLampReading evaluate_safety_lamp(const world::HydroChamberNode& chamber,
                                       std::uint8_t gas_zone) noexcept
{
    SafetyLampReading r{};
    const std::uint8_t z = std::min<std::uint8_t>(gas_zone, 2u);
    const std::int64_t tot = zone_total_umol(chamber, z);
    if (tot <= 0) {
        r.o2_permille = 0;
        r.flame_dim_red = true;
        r.flame_extinguished = true;
        return r;
    }

    const std::int64_t o2  = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)];
    const std::int64_t ch4 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)];
    const std::int64_t co2 = chamber.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)];

    r.o2_permille  = static_cast<std::int32_t>((o2  * 1000LL) / tot);
    r.ch4_permille = static_cast<std::int32_t>((ch4 * 1000LL) / tot);
    r.co2_permille = static_cast<std::int32_t>((co2 * 1000LL) / tot);

    // §8.2 exact thresholds:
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

FireStepReport step_fire_and_deflagration(world::World& w, std::int32_t dt_ms) {
    FireStepReport rep{};
    if (dt_ms <= 0) return rep;

    for (auto& fire : w.Rho.fires) {
        if (!fire.active || fire.chamber_index >= w.Hcal.chambers.size()) continue;
        auto& ch = w.Hcal.chambers[fire.chamber_index];
        const std::uint8_t z = std::min<std::uint8_t>(fire.gas_zone, 2u);
        const std::int64_t tot = zone_total_umol(ch, z);
        if (tot <= 0) {
            fire.active = false;
            ++rep.fires_extinguished_low_o2;
            continue;
        }

        const std::int64_t o2_permille  = (ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)]  * 1000LL) / tot;
        const std::int64_t ch4_permille = (ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)] * 1000LL) / tot;

        // Self-extinguishes below 12.0% O2 or out of fuel (§8.2)
        if (o2_permille < 120 || fire.fuel_g <= 0 || fire.temperature_mK < 520'000) {
            fire.active = false;
            if (o2_permille < 120) ++rep.fires_extinguished_low_o2;
            continue;
        }

        // Unshielded flame inside 5.0%-15.0% CH4 firedamp envelope triggers stoichiometric deflagration!
        // Shielded Davy/Geordie safety lamp NEVER ignites CH4 while intact (§8.2).
        if (!fire.shielded_safety_lamp &&
            w.Omega.rules.gameplay.enable_firedamp_deflagration &&
            ch4_permille >= 50 && ch4_permille <= 150 && o2_permille >= 120)
        {
            // CH4 + 2 O2 -> CO2 + 2 H2O
            const std::int64_t avail_ch4 = ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)];
            const std::int64_t avail_o2  = ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)];
            const std::int64_t react_ch4 = std::min<std::int64_t>(avail_ch4, avail_o2 / 2LL);
            ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)] -= react_ch4;
            ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)]  -= react_ch4 * 2LL;
            ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)] += react_ch4;
            ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::SmokeSpores)] += react_ch4 / 4LL;
            ch.pressure_Pa = std::min<std::int32_t>(650'000, ch.pressure_Pa + 240'000);
            ch.temperature_mK = std::min<std::int32_t>(1'800'000, ch.temperature_mK + 850'000);

            // Damage timber shoring in Rho spans inside that chunk
            for (auto& sp : w.Rho.spans) {
                if (sp.chunk == ch.chunk) {
                    sp.shoring_support_mm /= 2;
                    sp.gsi = std::max<std::int32_t>(15, sp.gsi - 10);
                }
            }
            // Deposit soot onto M
            w.M.chunks[ch.chunk].soot_u16 = 65535u;
            ++rep.firedamp_deflagrations;
            continue;
        }

        // Standard stoichiometric combustion
        const std::int64_t burn_g = std::min<std::int64_t>(fire.fuel_g, std::max<std::int64_t>(1LL, dt_ms / 50));
        fire.fuel_g -= burn_g;
        const std::int64_t o2_burn_umol = std::min<std::int64_t>(ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)], burn_g * 30'000LL);
        ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)] -= o2_burn_umol;
        ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)] += (o2_burn_umol * 90) / 100;
        ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO)]  += (o2_burn_umol * 8)  / 100;
        ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::SmokeSpores)] += (o2_burn_umol * 2) / 100;
        ch.temperature_mK = std::min<std::int32_t>(950'000, ch.temperature_mK + static_cast<std::int32_t>(burn_g * 80));
        ++rep.fires_burned;
    }
    return rep;
}

} // namespace islwe::simulation
