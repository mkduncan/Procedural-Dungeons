#include "islwe/generation/hydrology.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>

namespace islwe::generation::hydrology {

HydrologySample sample_hydrology(const geology::GeologyContext& ctx, const WorldPosition& pos,
                                 const geology::GeologySample& geo, const speleogenesis::CaveSample& cave) noexcept {
    HydrologySample out{};
    out.water_surface_y_mm = cave.water_table_y_mm;
    out.is_phreatic_siphon = (cave.dy_water_mm < -4'000LL);
    out.has_standing_water = (cave.dy_water_mm <= 6'000LL);

    const Vec3Mm loc{static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x,
                     static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y,
                     static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z};
    const std::int64_t r_noise =
        math::grad_noise3_q16(ctx.world_key, 0x21FEu, Vec3Mm{loc.x, 0, loc.z}, 131'072LL).value_q16;
    const std::int64_t abs_r = (r_noise < 0) ? -r_noise : r_noise;
    out.has_river_channel = (abs_r < 12'000LL) || (cave.process == speleogenesis::CaveProcess::EpiphreaticKeyhole);
    if (out.has_river_channel) {
        out.river_width_mm =
            3'200 + static_cast<std::int32_t>((12'000LL - std::min<std::int64_t>(abs_r, 12'000LL)) / 4);
        out.river_depth_mm = 850 + (out.is_phreatic_siphon ? 2400 : 650);
    }

    out.amd_prone = geo.ore.amd_reactive || (geo.rock_id == 5) || (geo.rock_id == 10);
    out.pH_q8 = out.amd_prone ? 960 : 1894; // 3.75 acidic AMD vs 7.40 neutral
    return out;
}

world::HydroChamberNode make_hydro_chamber(const WorldKey& world_key, ChunkCoord3D chunk, std::int64_t floor_y_mm,
                                           std::int64_t ceil_y_mm, std::int64_t radius_mm,
                                           std::int64_t fill_fraction_q16, bool sealed_air_bell,
                                           const geology::GeologySample& geo) noexcept {
    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);

    world::HydroChamberNode n{};
    n.id = derive_stable_id(world_key, "ISLWE/HYDRO/CHAMBER", scope, 0u);
    n.chunk = chunk;
    n.floor_y_mm = floor_y_mm;
    n.ceil_y_mm = std::max<std::int64_t>(floor_y_mm + 2000LL, ceil_y_mm);
    n.capacity_mL = sphere_capacity_mL(radius_mm);

    const std::int64_t clamped_f = std::clamp<std::int64_t>(fill_fraction_q16, 0LL, math::kOneQ16);
    const WideInt128 wm =
        wide_mul_u64(static_cast<std::uint64_t>(n.capacity_mL), static_cast<std::uint64_t>(clamped_f));
    n.water_mL = static_cast<std::int64_t>(wide_shr_u(wm, 16).lo);

    n.sealed = sealed_air_bell;
    n.vented = !sealed_air_bell;
    n.exposes_sulfide = geo.ore.amd_reactive || (geo.rock_id == 5);
    n.exposes_coal = geo.ore.emits_ch4 || (geo.rock_id == 10);
    n.pH_q8 = n.exposes_sulfide ? 1280 : 1894;
    n.temperature_mK = geo.temperature_mK;
    n.wall_temperature_mK = n.temperature_mK;
    n.pressure_Pa = 101'325;

    const auto ice_k = geology::glacial_ice_constants();
    if (geo.province.lithology == geology::LithologyClass::CryoGlacialShelf &&
        geo.regime == geology::DepthRegime::EpikarstVadose && n.temperature_mK < ice_k.freezing_point_mK &&
        n.water_mL > 0LL) {
        const std::int64_t ice_mL = n.water_mL / 2LL;
        n.water_mL -= ice_mL;
        n.ice_mass_mg = ice_mL * 1'000LL;
        n.freeze_thaw_was_frozen = (n.ice_mass_mg > 0LL);
    }

    // Initialize standard subterranean air column across 3 vertical zones (~41.5 mol/m^3 -> 41,500 umol/L)
    const std::int64_t air_L = std::max<std::int64_t>(1000LL, (n.capacity_mL - n.water_mL) / 1000LL);
    const std::int64_t total_umol = air_L * 41'500LL;
    const std::array<std::int64_t, 3> zone_frac = {25, 53, 22}; // Floor 25%, Mid 53%, Dome 22%
    for (std::size_t z = 0; z < 3u; ++z) {
        const std::int64_t zm = (total_umol * zone_frac[z]) / 100LL;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::N2)] = (zm * 780) / 1000;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)] = (zm * 209) / 1000;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO2)] = (zm * 8) / 1000;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)] = n.exposes_coal ? ((zm * 18) / 1000) : 0;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CO)] = 0;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::H2S)] = geo.h2s_upwelling ? ((zm * 5) / 1000) : 0;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::H2O_vapor)] = (zm * 1) / 1000;
        n.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::Radon_Spores)] =
            (geo.regime >= geology::DepthRegime::CratonicRadiolytic) ? ((zm * 1) / 1000) : 0;
    }
    return n;
}

} // namespace islwe::generation::hydrology
