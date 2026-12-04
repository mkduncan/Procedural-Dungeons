#include "islwe/generation/geology.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>
#include <array>

namespace islwe::generation::geology {

namespace {

inline constexpr std::int64_t kContactAureoleMm = 85'000LL; // 85 m local stock aureole (§6.3)
inline constexpr std::int64_t kPlutonBlockMm = 16LL * kCellExtentMm; // 1,048,576 mm = 1,048.576 m cube

inline const std::array<RockUnit, 12> kRockCatalog = {{
    // ID, logical_id, density, mohs_q16, sigma_ci, gsi, porosity, solubility, flags...
    {1,  "rock.granite",                 2700, 425984, 140, 78,   655,   150, true,  true,  false, false, false, false, false, false, false, false},
    {2,  "rock.limestone",               2600, 196608,  55, 68,  5243, 42000, false, false, true,  true,  true,  false, false, false, false, false},
    {3,  "rock.shale",                   2400, 196608,  28, 42,  8500,   800, false, false, false, false, false, false, false, false, false, false},
    {4,  "rock.sandstone",               2320, 262144,  48, 64, 16500,  1400, false, false, false, false, false, true,  false, false, false, false},
    {5,  "rock.organic_mudstone",        2150, 131072,  20, 38, 12000,   400, false, false, false, true,  false, false, false, false, false, false},
    {6,  "rock.hydrothermal_skarn",      2950, 360448, 110, 72,  7500,  2200, false, false, false, false, false, false, true,  false, false, false},
    {7,  "rock.basalt",                  2900, 393216, 130, 74,  3200,   300, true,  false, false, false, false, false, false, true,  false, false},
    {8,  "rock.dolostone",               2840, 245760,  75, 70,  6200, 26000, false, false, true,  true,  false, false, false, false, false, false},
    {9,  "rock.evaporite_gypsum",        2300, 131072,  18, 50,  4000, 62000, false, false, true,  false, false, false, false, false, false, false},
    {10, "rock.anthracite_coal",         1550, 147456,  16, 36,  9500,   200, false, false, false, false, false, false, false, false, true,  false},
    {11, "rock.marble_schist",           2750, 262144,  95, 75,  1400, 18000, false, false, true,  false, false, false, false, false, false, false},
    {12, "rock.peridotite_serpentinite", 3100, 327680, 115, 62,  2800,   500, false, false, false, false, false, false, true,  false, false, true },
}};

inline std::array<std::uint8_t, 24> encode_3xi64(std::int64_t a, std::int64_t b, std::int64_t c) noexcept {
    std::array<std::uint8_t, 24> buf{};
    encode_i64_le(buf.data() + 0, a);
    encode_i64_le(buf.data() + 8, b);
    encode_i64_le(buf.data() + 16, c);
    return buf;
}

inline Vec3Mm local_pos_in_macro_mm(const WorldPosition& pos) noexcept {
    return Vec3Mm{
        static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x,
        static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y,
        static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z
    };
}

inline std::int64_t global_y_mm(const WorldPosition& pos) noexcept {
    std::int64_t m_mm = 0;
    if (!checked_mul(pos.macro.y, kMacroExtentMm, &m_mm)) {
        return (pos.macro.y < 0) ? -100'000'000LL : 100'000'000LL;
    }
    return m_mm + static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y;
}

inline std::int64_t iabs64(std::int64_t v) noexcept { return (v < 0) ? -v : v; }

} // namespace

const std::array<RockUnit, 12>& rock_unit_catalog() noexcept {
    return kRockCatalog;
}

const RockUnit& rock_unit_by_id(std::uint8_t id) noexcept {
    if (id >= 1 && id <= 12) return kRockCatalog[id - 1];
    return kRockCatalog[1]; // Default limestone
}

DepthRegime depth_regime_from_y_mm(std::int64_t y_mm) noexcept {
    if (y_mm >= -180'000LL)    return DepthRegime::EpikarstVadose;
    if (y_mm >= -650'000LL)    return DepthRegime::EpiphreaticKarstCoal;
    if (y_mm >= -1'800'000LL)  return DepthRegime::DeepPhreaticHypogene;
    if (y_mm >= -4'000'000LL)  return DepthRegime::MesothermalSkarn;
    if (y_mm >= -7'500'000LL)  return DepthRegime::CratonicRadiolytic;
    return DepthRegime::AbyssalUltramafic;
}

const char* depth_regime_name(DepthRegime r) noexcept {
    switch (r) {
    case DepthRegime::EpikarstVadose:       return "Epikarst & Vadose Threshold";
    case DepthRegime::EpiphreaticKarstCoal: return "Epiphreatic Karst & Coal Measures";
    case DepthRegime::DeepPhreaticHypogene: return "Deep Phreatic & Hypogene Sulfuric";
    case DepthRegime::MesothermalSkarn:     return "Mesothermal Metamorphic & Skarn";
    case DepthRegime::CratonicRadiolytic:   return "Cratonic High-Stress & Radiolytic";
    case DepthRegime::AbyssalUltramafic:    return "Abyssal Ultramafic & Magmatic Root";
    }
    return "Unknown";
}

ProvinceSample sample_province(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    const Vec3Mm loc = local_pos_in_macro_mm(pos);

    WideInt128 best_d2{~0ull, ~0ull};
    MacroCoord best_m = pos.macro;
    std::array<std::uint32_t, 4> best_w{};

    // Query 3x3x3 = 27 neighboring MacroCoord cells via exact WideInt128 squared distance (§6.1)
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const MacroCoord m{pos.macro.x + dx, pos.macro.y + dy, pos.macro.z + dz};
                const auto scope = encode_3xi64(m.x, m.y, m.z);
                const auto st = derive_philox_stream(ctx.world_key, "ISLWE/GEO/PROVINCE", scope, 0u);
                const auto w = philox4x32_10(st.counter, st.key);

                // Site jitter in [0.25 * E_macro, 0.75 * E_macro]
                const std::int64_t half_e = kMacroExtentMm / 2;
                const std::int64_t qtr_e = kMacroExtentMm / 4;
                const std::int64_t sx = dx * kMacroExtentMm + qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(w[0]) * static_cast<std::uint64_t>(half_e)) >> 32);
                const std::int64_t sy = dy * kMacroExtentMm + qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(w[1]) * static_cast<std::uint64_t>(half_e)) >> 32);
                const std::int64_t sz = dz * kMacroExtentMm + qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(w[2]) * static_cast<std::uint64_t>(half_e)) >> 32);

                const std::int64_t rx = sx - loc.x;
                const std::int64_t ry = sy - loc.y;
                const std::int64_t rz = sz - loc.z;
                // Scale down by 1024 mm (~1m) before squaring? Wait: |rx| <= 2*10^9 mm -> rx^2 <= 4*10^18, fits easily in WideInt128 with ZERO scaling!
                const WideInt128 d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)),
                                               wide_mul_i64(rz, rz));
                if (wide_cmp_u(d2, best_d2) < 0) {
                    best_d2 = d2;
                    best_m = m;
                    best_w = w;
                }
            }
        }
    }

    const auto scope = encode_3xi64(best_m.x, best_m.y, best_m.z);
    ProvinceSample out{};
    out.id = derive_stable_id(ctx.world_key, "ISLWE/GEO/PROVINCE-ID", scope, 0u);
    out.lithology = static_cast<LithologyClass>(best_w[3] % 4u);
    out.fabric_axis = static_cast<std::uint8_t>((best_w[3] >> 8) % 3u);
    out.geothermal_grad_mK_per_m = std::clamp<std::int32_t>(
        22 + static_cast<std::int32_t>((best_w[3] >> 16) % 44u) + ctx.geothermal_bias_mK_per_m,
        22, 65);
    out.province_age_yr = 80'000'000ull + static_cast<std::uint64_t>(best_w[0] % 900u) * 1'000'000ull;
    return out;
}

IntrusionSample sample_intrusion(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    IntrusionSample out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);

    const std::int64_t bx = floor_div(loc.x, kPlutonBlockMm);
    const std::int64_t by = floor_div(loc.y, kPlutonBlockMm);
    const std::int64_t bz = floor_div(loc.z, kPlutonBlockMm);

    // Check current and immediate neighbor pluton blocks (since radii up to 420m + 85m aureole = 505m)
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::int64_t nbx = bx + dx;
                const std::int64_t nby = by + dy;
                const std::int64_t nbz = bz + dz;
                const auto scope = encode_3xi64(pos.macro.x * 1024 + nbx,
                                                pos.macro.y * 1024 + nby,
                                                pos.macro.z * 1024 + nbz);
                auto st = derive_philox_stream(ctx.world_key, "ISLWE/GEO/PLUTON", scope, 0u);
                const auto w0 = philox4x32_10(st.counter, st.key);
                increment_philox_counter(st.counter);
                const auto w1 = philox4x32_10(st.counter, st.key);

                // ~55% of 1 km blocks contain a stock/dike complex
                if ((w0[0] % 100u) >= 55u) continue;

                const std::int64_t cx = nbx * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[1] % 600'000u);
                const std::int64_t cy = nby * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[2] % 600'000u);
                const std::int64_t cz = nbz * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[3] % 600'000u);

                // Radii 120..420 m (§6.3)
                const std::int64_t rx = 120'000LL + static_cast<std::int64_t>(w1[0] % 300'001u);
                const std::int64_t ry = 120'000LL + static_cast<std::int64_t>(w1[1] % 300'001u);
                const std::int64_t rz = 120'000LL + static_cast<std::int64_t>(w1[2] % 300'001u);
                const std::uint8_t rock_id = ((w1[3] & 1u) == 0u) ? 1u : 7u; // Granite (1) or Basalt (7)

                const std::int64_t px = loc.x - cx;
                const std::int64_t py = loc.y - cy;
                const std::int64_t pz = loc.z - cz;

                // Normalized ellipsoidal distance in Q16.16
                const std::int64_t qx = static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(px), 16), wide_from_i64(rx)).lo);
                const std::int64_t qy = static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(py), 16), wide_from_i64(ry)).lo);
                const std::int64_t qz = static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(pz), 16), wide_from_i64(rz)).lo);
                const std::int64_t norm_q16 = static_cast<std::int64_t>(isqrt128(
                    wide_add(wide_add(wide_mul_i64(qx, qx), wide_mul_i64(qy, qy)), wide_mul_i64(qz, qz))));
                const std::int64_t r_min = std::min({rx, ry, rz});
                const std::int64_t dist_mm = math::mul_q16(norm_q16 - math::kOneQ16, r_min);

                // Radial feeder dikes (1..3 dikes, thickness 1.8..6.0 m)
                bool hit_dike = false;
                std::int64_t dike_dist = dist_mm;
                const int num_dikes = 1 + static_cast<int>((w1[3] >> 8) % 3u);
                for (int dk = 0; dk < num_dikes; ++dk) {
                    const std::int64_t ang = static_cast<std::int64_t>((w1[3] >> (12 + dk * 5)) & 31u) * (math::kPiQ16 / 32);
                    const std::int64_t nx_q16 = math::cos_q16(ang);
                    const std::int64_t nz_q16 = math::sin_q16(ang);
                    const std::int64_t plane_d = iabs64(math::mul_q16(px, nx_q16) + math::mul_q16(pz, nz_q16));
                    const std::int64_t half_th = 900LL + static_cast<std::int64_t>((w0[0] + static_cast<std::uint32_t>(dk) * 733u) % 2101u); // 0.9..3.0m half-thick
                    if (dist_mm < 220'000LL && plane_d <= half_th) {
                        hit_dike = true;
                        dike_dist = std::min(dike_dist, plane_d - half_th);
                    }
                }

                const std::int64_t eff_d = std::min(dist_mm, dike_dist);
                if (eff_d < out.dist_to_contact_mm) {
                    out.present = true;
                    out.dist_to_contact_mm = eff_d;
                    out.intrusive_rock_id = rock_id;
                    if (eff_d <= 0) {
                        out.is_intrusion = true;
                        out.is_dike = hit_dike && (dist_mm > 0);
                        out.in_contact_aureole = false;
                        out.thermal_plume_mK = 18'000;
                    } else if (eff_d <= kContactAureoleMm) {
                        out.is_intrusion = false;
                        out.in_contact_aureole = true;
                        out.thermal_plume_mK = static_cast<std::int32_t>(
                            (18'000LL * (kContactAureoleMm - eff_d)) / kContactAureoleMm);
                    }
                }
            }
        }
    }
    return out;
}

FaultRecord sample_fault(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    FaultRecord out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    constexpr std::int64_t kFaultGridMm = 524'288LL; // 524.288 m fault tiles

    const std::int64_t fx = floor_div(loc.x, kFaultGridMm);
    const std::int64_t fz = floor_div(loc.z, kFaultGridMm);

    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dx = -1; dx <= 1; ++dx) {
            const auto scope = encode_3xi64(pos.macro.x * 2048 + fx + dx,
                                            pos.macro.y,
                                            pos.macro.z * 2048 + fz + dz);
            const auto st = derive_philox_stream(ctx.world_key, "ISLWE/GEO/FAULT", scope, 0u);
            const auto w = philox4x32_10(st.counter, st.key);
            if ((w[0] % 100u) >= 48u) continue;

            const std::int64_t ox = (fx + dx) * kFaultGridMm + static_cast<std::int64_t>(w[1] % static_cast<std::uint32_t>(kFaultGridMm));
            const std::int64_t oz = (fz + dz) * kFaultGridMm + static_cast<std::int64_t>(w[2] % static_cast<std::uint32_t>(kFaultGridMm));

            const std::int64_t strike_ang = static_cast<std::int64_t>(w[3] % 360u) * math::kPiQ16 / 180;
            const std::int64_t snx = math::cos_q16(strike_ang);
            const std::int64_t snz = math::sin_q16(strike_ang);

            // Dip angle in [48..78] degrees (§6.3)
            const std::int64_t dip_deg = 48 + static_cast<std::int64_t>((w[0] >> 8) % 31u);
            const std::int64_t dip_q16 = dip_deg * math::kPiQ16 / 180;
            const std::int64_t sin_dip = math::sin_q16(dip_q16);
            const std::int64_t cos_dip = math::cos_q16(dip_q16);

            // 3D dipping plane normal: (snx * sin_dip, cos_dip, snz * sin_dip)
            const std::int64_t pnx = math::mul_q16(snx, sin_dip);
            const std::int64_t pny = cos_dip;
            const std::int64_t pnz = math::mul_q16(snz, sin_dip);

            const std::int64_t signed_d = math::mul_q16(loc.x - ox, pnx)
                                        + math::mul_q16(loc.y, pny)
                                        + math::mul_q16(loc.z - oz, pnz);
            const std::int64_t abs_d = iabs64(signed_d);
            if (abs_d < out.dist_to_fault_mm) {
                out.present = true;
                out.strike_nx_q16 = snx;
                out.strike_nz_q16 = snz;
                out.dip_q16 = dip_q16;
                out.slip_mm = 8'000LL + static_cast<std::int64_t>((w[3] >> 12) % 24'001u); // 8..32 m
                out.damage_half_width_mm = std::max<std::int64_t>(1'500LL, (out.slip_mm * 8LL) / 100LL);
                out.dist_to_fault_mm = abs_d;
                out.hanging_wall = (signed_d > 0);
                out.in_damage_zone = (abs_d <= out.damage_half_width_mm);
                out.aperture_mm = out.in_damage_zone
                    ? static_cast<std::int32_t>(80 + ((w[0] >> 16) % 260u))
                    : 0;
                out.fracture_accepted = out.in_damage_zone && (out.aperture_mm > 120);
            }
        }
    }
    return out;
}

std::uint8_t sample_stratum(const GeologyContext& ctx,
                            const WorldPosition& pos,
                            const ProvinceSample& prov,
                            const IntrusionSample& intr,
                            const FaultRecord& fault) noexcept
{
    if (intr.is_intrusion) {
        return intr.intrusive_rock_id;
    }

    const std::int64_t y_global = global_y_mm(pos);
    const DepthRegime reg = depth_regime_from_y_mm(y_global);
    if (reg == DepthRegime::AbyssalUltramafic) {
        return 12; // Peridotite / Serpentinite
    }

    // Unfault hanging wall by slip_mm along dipping plane before evaluating 3D folded stratigraphy (§6.3)
    Vec3Mm loc = local_pos_in_macro_mm(pos);
    std::int64_t y_unfaulted = y_global;
    if (fault.present && fault.hanging_wall) {
        y_unfaulted -= math::mul_q16(fault.slip_mm, math::sin_q16(fault.dip_q16));
    }

    // 3D folded stratigraphic elevation y_base(x,z) with amplitude 35..110 m (§6.3)
    const std::int64_t tilt_mm = (loc.x / 18) + (loc.z / 24);
    const std::int64_t fold_phase = floor_div(loc.x * 3 + loc.z * 2, 1600LL);
    const std::int64_t fold_mm = math::mul_q16(math::sin_q16(fold_phase), 68'000LL);
    const std::int64_t fbm_q16 = math::fbm_gradient_noise3(ctx.world_key, 0x51A7u,
                                                           Vec3Mm{loc.x, 0, loc.z}, 262'144LL, 3);
    const std::int64_t fbm_mm = math::mul_q16(fbm_q16, 42'000LL);
    const std::int64_t strat_y = y_unfaulted - (tilt_mm + fold_mm + fbm_mm);

    // Stratigraphic cyclic column (~24m beds) modulated by province LithologyClass & DepthRegime
    std::uint8_t rock_id = 2; // Limestone default
    const std::int64_t bed_idx = floor_mod(floor_div(strat_y, 24'000LL), 12LL);

    if (reg == DepthRegime::CratonicRadiolytic) {
        rock_id = (bed_idx % 3 == 0) ? 11 : 1; // Granite + Marble/Schist basement
    } else if (reg == DepthRegime::MesothermalSkarn) {
        static constexpr std::array<std::uint8_t, 6> kMeso = {11, 6, 8, 1, 11, 2};
        rock_id = kMeso[static_cast<std::size_t>(bed_idx % 6)];
    } else {
        switch (prov.lithology) {
        case LithologyClass::CarbonateKarstBasin: {
            static constexpr std::array<std::uint8_t, 12> kKarst = {2, 2, 8, 3, 2, 4, 2, 8, 5, 2, 9, 3};
            rock_id = kKarst[static_cast<std::size_t>(bed_idx)];
            break;
        }
        case LithologyClass::EvaporiteCoalRift: {
            static constexpr std::array<std::uint8_t, 12> kCoal = {4, 3, 10, 3, 4, 9, 2, 5, 10, 4, 9, 8};
            rock_id = kCoal[static_cast<std::size_t>(bed_idx)];
            // Coal seams concentrate in Regime 1
            if (rock_id == 10 && reg != DepthRegime::EpiphreaticKarstCoal) rock_id = 5;
            break;
        }
        case LithologyClass::VolcanicArc: {
            static constexpr std::array<std::uint8_t, 12> kVolc = {7, 7, 4, 1, 7, 2, 3, 7, 6, 4, 7, 1};
            rock_id = kVolc[static_cast<std::size_t>(bed_idx)];
            break;
        }
        case LithologyClass::CratonicShield: {
            static constexpr std::array<std::uint8_t, 12> kShield = {1, 11, 4, 8, 1, 3, 11, 2, 5, 1, 6, 8};
            rock_id = kShield[static_cast<std::size_t>(bed_idx)];
            break;
        }
        }
    }

    // Contact metamorphism in pluton aureoles transforms carbonates -> HydrothermalSkarn(6) or MarbleSchist(11) (§6.3)
    if (intr.in_contact_aureole && (rock_id == 2 || rock_id == 8)) {
        rock_id = (intr.dist_to_contact_mm < kContactAureoleMm / 2) ? 6 : 11;
    }
    return rock_id;
}

OreSample dispatch_ore(const GeologyContext& ctx,
                       const WorldPosition& pos,
                       DepthRegime regime,
                       const RockUnit& rock,
                       const IntrusionSample& intr,
                       const FaultRecord& fault,
                       bool in_river_channel) noexcept
{
    OreSample out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const auto scope = encode_3xi64(floor_div(loc.x, 16'384LL), floor_div(loc.y, 16'384LL), floor_div(loc.z, 16'384LL));
    const auto st = derive_philox_stream(ctx.world_key, "ISLWE/GEO/ORE", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    // 1. Coal Seam Measure (Regime 1 Anthracite Coal)
    if (rock.combustible_seam && regime == DepthRegime::EpiphreaticKarstCoal) {
        out.present = true;
        out.model = OreModel::CoalSeamMeasure;
        out.logical_id = "mineral.coal_seam_measure";
        out.grade_ppm = 100'000 + static_cast<std::int32_t>(w[0] % 550'001u);
        out.amd_reactive = true;
        out.emits_ch4 = true;
        return out;
    }

    // 2. Contact Skarn (in_contact_aureole && !is_intrusion && carbonate/skarn)
    if (intr.in_contact_aureole && !rock.is_intrusion &&
        (rock.id == 2 || rock.id == 8 || rock.id == 6))
    {
        if ((w[0] % 100u) < 70u) {
            out.present = true;
            out.model = OreModel::ContactSkarn;
            out.logical_id = "mineral.contact_skarn";
            out.grade_ppm = 2'500 + static_cast<std::int32_t>(w[1] % 21'501u);
            return out;
        }
    }

    // 3. Hydrothermal Vein (fault damage halo + open aperture > 120 + fracture)
    if (fault.present && fault.dist_to_fault_mm <= fault.damage_half_width_mm &&
        fault.aperture_mm > 120 && fault.fracture_accepted)
    {
        if ((w[0] % 100u) < 68u) {
            out.present = true;
            out.model = OreModel::HydrothermalVein;
            out.logical_id = "mineral.hydrothermal_vein";
            out.grade_ppm = 1'200 + static_cast<std::int32_t>(w[1] % 16'801u);
            return out;
        }
    }

    // 4. Bedded Sulfide (stratiform host: Limestone, OrganicMudstone, Dolostone)
    if (rock.stratiform_host && (w[2] % 100u) < 28u) {
        out.present = true;
        out.model = OreModel::BeddedSulfide;
        out.logical_id = "mineral.bedded_sulfide";
        out.grade_ppm = 3'000 + static_cast<std::int32_t>(w[1] % 13'001u);
        out.amd_reactive = true;
        return out;
    }

    // 5. Karst Precipitate (soluble_for_karst + fluid mixing)
    if (rock.soluble_for_karst && (w[3] % 100u) < 24u) {
        out.present = true;
        out.model = OreModel::KarstPrecipitate;
        out.logical_id = "mineral.karst_precipitate";
        out.grade_ppm = 1'500 + static_cast<std::int32_t>(w[1] % 10'501u);
        return out;
    }

    // 6. Placer Heavy (Sandstone or underground riverbed point-bar traps)
    if ((rock.id == 4 || in_river_channel) && ((w[2] >> 8) % 100u) < 30u) {
        out.present = true;
        out.model = OreModel::PlacerHeavy;
        out.logical_id = "mineral.placer_heavy";
        out.grade_ppm = 800 + static_cast<std::int32_t>(w[1] % 5'701u);
        return out;
    }

    return out;
}

std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx,
                                          const WorldPosition& pos,
                                          const RockUnit& rock,
                                          const IntrusionSample& intr) noexcept
{
    if (!rock.magnetic_suscept && !intr.in_contact_aureole) return 0;
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t n_q16 = math::grad_noise3_q16(ctx.world_key, 0xBA61u, loc, 65'536LL).value_q16;
    std::int64_t strength = rock.magnetic_suscept ? 58'000LL : 26'000LL;
    if (intr.in_contact_aureole && intr.dist_to_contact_mm > 0) {
        // Dipole r^-3 attenuation approximated cleanly with integer scaling
        const std::int64_t r_m = std::max<std::int64_t>(4LL, intr.dist_to_contact_mm / 1000LL);
        const std::int64_t atten = std::min<std::int64_t>(65536LL, (65536LL * 64LL) / (r_m * r_m));
        strength = std::max<std::int64_t>(12'000LL, math::mul_q16(strength, atten));
    }
    const std::int64_t raw = math::mul_q16(n_q16, strength) + (rock.magnetic_suscept ? (n_q16 >= 0 ? 14'000LL : -14'000LL) : 0LL);
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(raw, -65'000LL, 65'000LL));
}

GeologySample sample_geology(const GeologyContext& ctx,
                             const WorldPosition& pos,
                             bool in_river_channel) noexcept
{
    GeologySample g{};
    g.province = sample_province(ctx, pos);
    const std::int64_t y_mm = global_y_mm(pos);
    g.regime = depth_regime_from_y_mm(y_mm);
    g.intrusion = sample_intrusion(ctx, pos);
    g.fault = sample_fault(ctx, pos);
    g.rock_id = sample_stratum(ctx, pos, g.province, g.intrusion, g.fault);

    const RockUnit& ru = rock_unit_by_id(g.rock_id);
    g.effective_gsi = std::clamp<std::int32_t>(ru.base_gsi - (g.fault.in_damage_zone ? 25 : 0), 15, 90);

    const std::int64_t depth_m = std::max<std::int64_t>(0LL, -y_mm / 1000LL);
    g.temperature_mK = static_cast<std::int32_t>(
        284'000LL + depth_m * g.province.geothermal_grad_mK_per_m + g.intrusion.thermal_plume_mK);

    g.permeability_u16 = static_cast<std::int32_t>(
        std::min<std::int64_t>(65535LL, static_cast<std::int64_t>(ru.porosity_u16) * (g.fault.in_damage_zone ? 10LL : 1LL)));

    g.magnetic_deflection_mdeg = sample_magnetic_anomaly_mdeg(ctx, pos, ru, g.intrusion);
    g.piezo_active = ru.piezo_quartz && (g.fault.in_damage_zone || g.regime >= DepthRegime::CratonicRadiolytic);
    g.h2s_upwelling = (g.regime == DepthRegime::DeepPhreaticHypogene || g.regime == DepthRegime::AbyssalUltramafic ||
                       g.intrusion.thermal_plume_mK > 6000);
    g.ore = dispatch_ore(ctx, pos, g.regime, ru, g.intrusion, g.fault, in_river_channel);
    return g;
}

} // namespace islwe::generation::geology
