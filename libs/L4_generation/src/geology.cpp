#include "islwe/generation/geology.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/math/predicates.hpp"

#include <algorithm>
#include <array>

namespace islwe::generation::geology {

namespace {

inline constexpr std::int64_t kContactAureoleMm = 85'000LL;          // 85 m local stock aureole (§5.3)
inline constexpr std::int64_t kBatholithAureoleMm = 25'000'000LL;    // 25 km macro batholith aureole (§5.3, AP3-A3)
inline constexpr std::int64_t kPlutonBlockMm = 16LL * kCellExtentMm; // 1,048,576 mm = 1,048.576 m cube
inline constexpr std::int64_t kFaultGridMm = 2'097'152LL;            // 2,097.152 m fault tiles (512 per macro)
inline constexpr std::int64_t kFaultTilesPerMacro = kMacroExtentMm / kFaultGridMm; // 512 exact
inline constexpr std::int64_t kFaultRefYmm = -3'800'000LL; // Mid-crustal reference depth (-3.8 km, AP3-B1)
inline constexpr std::int64_t kMagBlockMm = 131'072LL;     // 131.072 m magnetic dipole body grid
inline constexpr std::int64_t kMagBlocksPerMacro = kMacroExtentMm / kMagBlockMm; // 8192 exact

// WorldKey-keyed 10-round Philox4x32-10 hash for 3D lattice inner loops (60x faster than per-cell BLAKE3,
// strictly keyed by all 256 bits of WorldKey and bit-identical across compilers/architectures)
[[nodiscard]] inline std::array<std::uint32_t, 4> fast_geo_hash3(const WorldKey& wk, std::uint32_t domain_salt,
                                                                 std::int64_t x, std::int64_t y, std::int64_t z,
                                                                 std::uint32_t ordinal = 0u) noexcept {
    const std::uint32_t k0 = decode_u32_le(wk.data() + 0) ^ decode_u32_le(wk.data() + 8) ^ domain_salt;
    const std::uint32_t k1 = decode_u32_le(wk.data() + 4) ^ decode_u32_le(wk.data() + 12) ^ (domain_salt * 0x9E3779B9u);
    const std::uint64_t ux = static_cast<std::uint64_t>(x);
    const std::uint64_t uy = static_cast<std::uint64_t>(y);
    const std::uint64_t uz = static_cast<std::uint64_t>(z);
    const std::uint32_t c0 = static_cast<std::uint32_t>(ux ^ (ux >> 32)) ^ decode_u32_le(wk.data() + 16);
    const std::uint32_t c1 = static_cast<std::uint32_t>(uy ^ (uy >> 32)) ^ decode_u32_le(wk.data() + 20);
    const std::uint32_t c2 = static_cast<std::uint32_t>(uz ^ (uz >> 32)) ^ decode_u32_le(wk.data() + 24);
    const std::uint32_t c3 =
        ordinal ^ decode_u32_le(wk.data() + 28) ^
        static_cast<std::uint32_t>((ux >> 32) * 0x85EBCA6Bu + (uy >> 32) * 0x27D4EB2Fu + (uz >> 32) * 0xC2B2AE35u);
    return philox4x32_10(PhiloxCounter{c0, c1, c2, c3}, PhiloxKey{k0, k1});
}

inline const std::array<RockUnit, 12> kRockCatalog = {{
    // ID, logical_id, density, mohs_q16, sigma_ci, gsi, porosity, solubility, flags...
    {1, "rock.granite", 2700, 425984, 140, 78, 655, 150, true, true, false, false, false, false, false, false, false,
     false},
    {2, "rock.limestone", 2600, 196608, 55, 68, 5243, 42000, false, false, true, true, true, false, false, false, false,
     false},
    {3, "rock.shale", 2400, 196608, 28, 42, 8500, 800, false, false, false, false, false, false, false, false, false,
     false},
    {4, "rock.sandstone", 2320, 262144, 48, 64, 16500, 1400, false, false, false, false, false, true, false, false,
     false, false},
    {5, "rock.organic_mudstone", 2150, 131072, 20, 38, 12000, 400, false, false, false, true, false, false, false,
     false, false, false},
    {6, "rock.hydrothermal_skarn", 2950, 360448, 110, 72, 7500, 2200, false, false, false, false, false, false, true,
     false, false, false},
    {7, "rock.basalt", 2900, 393216, 130, 74, 3200, 300, false, false, false, false, false, false, false, true, false,
     false},
    {8, "rock.dolostone", 2840, 245760, 75, 70, 6200, 26000, false, false, true, true, false, false, false, false,
     false, false},
    {9, "rock.evaporite_gypsum", 2300, 131072, 18, 50, 4000, 62000, false, false, true, false, false, false, false,
     false, false, false},
    {10, "rock.anthracite_coal", 1550, 147456, 16, 36, 9500, 200, false, false, false, false, false, false, false,
     false, true, false},
    {11, "rock.marble_schist", 2750, 262144, 95, 75, 1400, 18000, false, false, true, false, false, false, false, false,
     false, false},
    {12, "rock.peridotite_serpentinite", 3100, 327680, 115, 62, 2800, 500, false, false, false, false, false, false,
     true, false, false, true},
}};

inline std::array<std::uint8_t, 24> encode_3xi64(std::int64_t a, std::int64_t b, std::int64_t c) noexcept {
    std::array<std::uint8_t, 24> buf{};
    encode_i64_le(buf.data() + 0, a);
    encode_i64_le(buf.data() + 8, b);
    encode_i64_le(buf.data() + 16, c);
    return buf;
}

[[nodiscard]] inline Vec3Mm province_site_rel_from_words(const std::array<std::uint32_t, 4>& w) noexcept {
    const std::int64_t half_e = kMacroExtentMm / 2;
    const std::int64_t qtr_e = kMacroExtentMm / 4;
    return Vec3Mm{
        qtr_e +
            static_cast<std::int64_t>((static_cast<std::uint64_t>(w[0]) * static_cast<std::uint64_t>(half_e)) >> 32),
        qtr_e +
            static_cast<std::int64_t>((static_cast<std::uint64_t>(w[1]) * static_cast<std::uint64_t>(half_e)) >> 32),
        qtr_e +
            static_cast<std::int64_t>((static_cast<std::uint64_t>(w[2]) * static_cast<std::uint64_t>(half_e)) >> 32)};
}

[[nodiscard]] inline PhiloxKey strata_octave_key(const WorldKey& wk, int octave) noexcept {
    struct StrataKeyCache {
        bool valid{false};
        WorldKey wk{};
        std::array<PhiloxKey, 8u> keys{};
    };
    thread_local StrataKeyCache cache{};
    if (!cache.valid || cache.wk != wk) {
        cache.wk = wk;
        for (int i = 0; i < 8; ++i) {
            cache.keys[static_cast<std::size_t>(i)] =
                derive_philox_stream(wk, "ISLWE/GEO/STRATA", {}, static_cast<std::uint64_t>(i)).key;
        }
        cache.valid = true;
    }
    return cache.keys[static_cast<std::size_t>(octave)];
}

[[nodiscard]] inline std::int64_t strata_frac_q16(std::int64_t coord_mm, std::int64_t wave_mm,
                                                  std::int64_t& cell_out) noexcept {
    cell_out = floor_div(coord_mm, wave_mm);
    const std::int64_t rem = floor_mod(coord_mm, wave_mm);
    const auto urem = static_cast<std::uint64_t>(rem);
    const auto uwave = static_cast<std::uint64_t>(wave_mm);
    if (urem < (1ull << 48)) {
        return static_cast<std::int64_t>((urem << 16) / uwave);
    }
    const WideInt128 num = wide_shl(wide_from_u64(urem), 16);
    return static_cast<std::int64_t>(wide_div_u(num, wide_from_u64(uwave)).lo);
}

[[nodiscard]] inline WideInt128 wide_floor_div_i64(WideInt128 num, std::int64_t pos_den) noexcept {
    const WideDivResult dm = wide_divmod_s(num, wide_from_i64(pos_den));
    if (wide_is_neg(dm.remainder)) {
        return wide_sub(dm.quotient, wide_from_i64(1LL));
    }
    return dm.quotient;
}

[[nodiscard]] std::int64_t strata_grad_noise3_q16(const PhiloxKey& pk, MacroCoord macro, Vec3Mm pos_mm,
                                                  std::int64_t wavelength_mm) noexcept {
    if (wavelength_mm <= 0) return 0;
    std::int64_t lx = 0, ly = 0, lz = 0;
    const std::int64_t ux = strata_frac_q16(pos_mm.x, wavelength_mm, lx);
    const std::int64_t uy = strata_frac_q16(pos_mm.y, wavelength_mm, ly);
    const std::int64_t uz = strata_frac_q16(pos_mm.z, wavelength_mm, lz);
    const std::uint64_t cells_per_macro = static_cast<std::uint64_t>(kMacroExtentMm / wavelength_mm);
    const std::uint64_t base_ix =
        static_cast<std::uint64_t>(macro.x) * cells_per_macro + static_cast<std::uint64_t>(lx);
    const std::uint64_t base_iy =
        static_cast<std::uint64_t>(macro.y) * cells_per_macro + static_cast<std::uint64_t>(ly);
    const std::uint64_t base_iz =
        static_cast<std::uint64_t>(macro.z) * cells_per_macro + static_cast<std::uint64_t>(lz);

    std::array<std::array<std::int64_t, 3>, 8> g{};
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const auto uidx = static_cast<std::size_t>((dz << 2) | (dy << 1) | dx);
                const auto ux_c = base_ix + static_cast<std::uint64_t>(dx);
                const auto uy_c = base_iy + static_cast<std::uint64_t>(dy);
                const auto uz_c = base_iz + static_cast<std::uint64_t>(dz);
                const PhiloxCounter ctr{static_cast<std::uint32_t>(ux_c), static_cast<std::uint32_t>(uy_c),
                                        static_cast<std::uint32_t>(uz_c),
                                        static_cast<std::uint32_t>((ux_c >> 32) ^ ((uy_c >> 32) * 0x85EBCA6Bu) ^
                                                                   ((uz_c >> 32) * 0xC2B2AE35u))};
                const auto h = philox4x32_10(ctr, pk);
                g[uidx] = math::detail::kGrad12[h[0] % 12u];
            }
        }
    }
    return math::detail::eval_grad_noise3_corners(g, ux, uy, uz).value_q16;
}

[[nodiscard]] std::int64_t strata_fbm_q16(const WorldKey& wk, MacroCoord macro, Vec3Mm pos_mm,
                                          std::int64_t base_wavelength_mm, int octaves,
                                          std::int64_t persistence_q16) noexcept {
    const int k = std::clamp(octaves, 1, 8);
    std::int64_t sum = 0;
    std::int64_t norm = 0;
    std::int64_t amp = math::kOneQ16;
    std::int64_t wave = std::max<std::int64_t>(base_wavelength_mm, 1LL);

    for (int i = 0; i < k; ++i) {
        const PhiloxKey pk = strata_octave_key(wk, i);
        const std::int64_t v = strata_grad_noise3_q16(pk, macro, pos_mm, wave);
        sum += math::mul_q16(v, amp);
        norm += amp;
        amp = math::mul_q16(amp, persistence_q16);
        wave = std::max<std::int64_t>(1LL, wave >> 1);
    }
    return (norm > 0) ? math::div_q16(sum, norm) : 0LL;
}

inline Vec3Mm local_pos_in_macro_mm(const WorldPosition& pos) noexcept {
    return Vec3Mm{static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x,
                  static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y,
                  static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z};
}

inline std::int64_t global_y_mm(const WorldPosition& pos) noexcept {
    std::int64_t m_mm = 0;
    if (!checked_mul(pos.macro.y, kMacroExtentMm, &m_mm)) {
        return (pos.macro.y < 0) ? -100'000'000LL : 100'000'000LL;
    }
    return m_mm + static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y;
}

inline std::int64_t iabs64(std::int64_t v) noexcept {
    return (v < 0) ? -v : v;
}

struct CachedProvinceCell {
    MacroCoord macro{};
    Vec3Mm site_rel_to_center_mm{};
    ProvinceId id{};
    std::array<std::uint32_t, 4> w{};
    std::uint8_t stencil_idx{0};
};

struct CachedVoronoiFace {
    std::uint8_t stencil_idx{0};
    std::uint64_t vlen_mm{1};
    std::int64_t mid_dist_mm{0};
};

struct ProvinceMacroCacheEntry {
    bool valid{false};
    WorldKey world_key{};
    MacroCoord center_macro{};
    std::array<CachedProvinceCell, 27u> stencil{};
    bool topo_ready{false};
    std::array<CachedVoronoiFace, 26u> faces{};
    std::uint8_t face_count{0};
};

[[nodiscard]] inline std::size_t province_cache_slot(const WorldKey& wk, MacroCoord m) noexcept {
    const std::uint64_t wk_mix = static_cast<std::uint64_t>(decode_u32_le(wk.data())) ^
                                 (static_cast<std::uint64_t>(decode_u32_le(wk.data() + 16)) << 32);
    const std::uint64_t h = wk_mix ^ (static_cast<std::uint64_t>(m.x) * 0x9E3779B97F4A7C15ull) ^
                            (static_cast<std::uint64_t>(m.y) * 0xBF58476D1CE4E5B9ull) ^
                            (static_cast<std::uint64_t>(m.z) * 0x94D049BB133111EBull);
    return static_cast<std::size_t>((h ^ (h >> 29)) & 15ull);
}

inline ProvinceMacroCacheEntry& get_or_build_macro_stencil(const WorldKey& wk, MacroCoord center_macro) noexcept {
    thread_local std::array<ProvinceMacroCacheEntry, 16u> cache{};
    ProvinceMacroCacheEntry& entry = cache[province_cache_slot(wk, center_macro)];
    if (entry.valid && entry.world_key == wk && entry.center_macro == center_macro) {
        return entry;
    }

    entry.world_key = wk;
    entry.center_macro = center_macro;
    entry.topo_ready = false;
    entry.face_count = 0u;

    std::uint8_t idx_counter = 0u;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::size_t ci = idx_counter;
                CachedProvinceCell& ce = entry.stencil[ci];
                ce.stencil_idx = idx_counter++;
                ce.macro = MacroCoord{center_macro.x + dx, center_macro.y + dy, center_macro.z + dz};
                const auto scope = encode_3xi64(ce.macro.x, ce.macro.y, ce.macro.z);
                const auto vst = derive_philox_stream(wk, "ISLWE/GEO/VORONOI", scope, 0u);
                ce.w = philox4x32_10(vst.counter, vst.key);
                ce.id = derive_stable_id(wk, "ISLWE/GEO/PROVINCE-ID", scope, 0u);
                const Vec3Mm local_site = province_site_rel_from_words(ce.w);
                ce.site_rel_to_center_mm =
                    Vec3Mm{dx * kMacroExtentMm + local_site.x, dy * kMacroExtentMm + local_site.y,
                           dz * kMacroExtentMm + local_site.z};
            }
        }
    }
    entry.valid = true;
    return entry;
}

[[nodiscard]] PlutonBlockDescriptor sample_pluton_block_impl(const GeologyContext& ctx, std::int64_t gx_p,
                                                             std::int64_t gy_p, std::int64_t gz_p,
                                                             bool compute_id) noexcept {
    PlutonBlockDescriptor desc{};
    const auto w0 = fast_geo_hash3(ctx.world_key, 0x504C5554u, gx_p, gy_p, gz_p, 0u);
    if ((w0[0] % 100u) >= 55u) return desc;
    const auto w1 = fast_geo_hash3(ctx.world_key, 0x504C5554u, gx_p, gy_p, gz_p, 1u);

    desc.present = true;
    if (compute_id) {
        desc.intrusion_id = derive_stable_id(ctx.world_key, "ISLWE/GEO/PLUTON-ID", encode_3xi64(gx_p, gy_p, gz_p), 0u);
    }
    desc.center_in_block_mm = Vec3Mm{220'000LL + static_cast<std::int64_t>(w0[1] % 600'000u),
                                     220'000LL + static_cast<std::int64_t>(w0[2] % 600'000u),
                                     220'000LL + static_cast<std::int64_t>(w0[3] % 600'000u)};
    // Radii 120..420 m (§5.3)
    desc.radii_mm = Vec3Mm{120'000LL + static_cast<std::int64_t>(w1[0] % 300'001u),
                           120'000LL + static_cast<std::int64_t>(w1[1] % 300'001u),
                           120'000LL + static_cast<std::int64_t>(w1[2] % 300'001u)};
    desc.rock_id = ((w1[3] & 1u) == 0u) ? 1u : 7u; // Granite (1) or Basalt (7)
    desc.dike_count = static_cast<std::uint8_t>(1u + ((w1[3] >> 8) % 3u));
    for (std::uint8_t dk = 0u; dk < desc.dike_count; ++dk) {
        const std::int64_t ang = static_cast<std::int64_t>((w1[3] >> (12u + dk * 5u)) & 31u) * (math::kPiQ16 / 32LL);
        desc.dikes[dk] =
            PlutonDikeDesc{math::cos_q16(ang), math::sin_q16(ang),
                           900LL + static_cast<std::int64_t>((w0[0] + static_cast<std::uint32_t>(dk) * 733u) % 2101u)};
    }
    return desc;
}

} // namespace

const std::array<RockUnit, 12>& rock_unit_catalog() noexcept {
    return kRockCatalog;
}

const RockUnit& rock_unit_by_id(std::uint8_t id) noexcept {
    if (id >= 1 && id <= 12) return kRockCatalog[id - 1];
    return kRockCatalog[1]; // Default limestone
}

DepthRegime depth_regime_from_y_mm(std::int64_t y_mm) noexcept {
    if (y_mm >= -180'000LL) return DepthRegime::EpikarstVadose;
    if (y_mm >= -650'000LL) return DepthRegime::EpiphreaticKarstCoal;
    if (y_mm >= -1'800'000LL) return DepthRegime::DeepPhreaticHypogene;
    if (y_mm >= -4'000'000LL) return DepthRegime::MesothermalSkarn;
    if (y_mm >= -7'500'000LL) return DepthRegime::CratonicRadiolytic;
    return DepthRegime::AbyssalUltramafic;
}

const char* depth_regime_name(DepthRegime r) noexcept {
    switch (r) {
    case DepthRegime::EpikarstVadose:
        return "Epikarst, Cryo-Permafrost & Vadose Threshold";
    case DepthRegime::EpiphreaticKarstCoal:
        return "Epiphreatic Karst & Coal Measures";
    case DepthRegime::DeepPhreaticHypogene:
        return "Deep Phreatic & Hypogene Sulfuric Belt";
    case DepthRegime::MesothermalSkarn:
        return "Mesothermal Metamorphic & Skarn Aureole";
    case DepthRegime::CratonicRadiolytic:
        return "Cratonic High-Stress & Radiolytic Basement";
    case DepthRegime::AbyssalUltramafic:
        return "Abyssal Ultramafic & Magmatic Root";
    }
    return "Unknown";
}

std::size_t select_nearest_voronoi_site(std::span<const VoronoiCandidate> candidates) noexcept {
    if (candidates.empty()) return 0u;
    std::size_t best_idx = 0u;
    for (std::size_t i = 1u; i < candidates.size(); ++i) {
        const int cmp = wide_cmp_u(candidates[i].dist_sq_mm, candidates[best_idx].dist_sq_mm);
        if (cmp < 0 || (cmp == 0 && candidates[i].site_id < candidates[best_idx].site_id)) {
            best_idx = i;
        }
    }
    return best_idx;
}

Vec3Mm sample_province_site_local_mm(const GeologyContext& ctx, MacroCoord macro, ProvinceId* site_id_out) noexcept {
    const auto vst =
        derive_philox_stream(ctx.world_key, "ISLWE/GEO/VORONOI", encode_3xi64(macro.x, macro.y, macro.z), 0u);
    const auto w = philox4x32_10(vst.counter, vst.key);
    if (site_id_out) {
        *site_id_out =
            derive_stable_id(ctx.world_key, "ISLWE/GEO/PROVINCE-ID", encode_3xi64(macro.x, macro.y, macro.z), 0u);
    }
    return province_site_rel_from_words(w);
}

ProvinceSample sample_province(const GeologyContext& ctx, const WorldPosition& pos) {
    const Vec3Mm loc = local_pos_in_macro_mm(pos);

    const ProvinceMacroCacheEntry& pos_entry = get_or_build_macro_stencil(ctx.world_key, pos.macro);
    std::array<VoronoiCandidate, 27u> candidates{};

    // Query 3x3x3 = 27 neighboring MacroCoord cells via select_nearest_voronoi_site (§5.1, ALG-01)
    // RNG Domain: "ISLWE/GEO/VORONOI"; canonical tie-break: (dist_sq_mm ASC, site_id ASC)
    for (std::size_t ci = 0u; ci < 27u; ++ci) {
        const CachedProvinceCell& ce = pos_entry.stencil[ci];
        const std::int64_t rx = ce.site_rel_to_center_mm.x - loc.x;
        const std::int64_t ry = ce.site_rel_to_center_mm.y - loc.y;
        const std::int64_t rz = ce.site_rel_to_center_mm.z - loc.z;
        const WideInt128 d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)), wide_mul_i64(rz, rz));
        candidates[ci] = VoronoiCandidate{ce.id, ce.macro, ce.site_rel_to_center_mm, d2};
    }

    const std::size_t best_idx = select_nearest_voronoi_site(candidates);
    // Copy winner scalars before another get_or_build_macro_stencil lookup can evict pos_entry's slot
    const CachedProvinceCell win = pos_entry.stencil[best_idx];
    const WideInt128 win_d2 = candidates[best_idx].dist_sq_mm;

    ProvinceSample out{};
    out.id = win.id;
    out.lithology = static_cast<LithologyClass>(win.w[3] % 5u);
    switch (out.lithology) {
    case LithologyClass::CryoGlacialShelf:
        out.dominant_crustal_regime = DepthRegime::EpikarstVadose;
        break;
    case LithologyClass::CarbonateKarstBasin:
    case LithologyClass::EvaporiteCoalRift:
        out.dominant_crustal_regime =
            ((win.w[1] & 1u) == 0u) ? DepthRegime::EpiphreaticKarstCoal : DepthRegime::DeepPhreaticHypogene;
        break;
    case LithologyClass::VolcanicArc:
        out.dominant_crustal_regime =
            ((win.w[1] & 1u) == 0u) ? DepthRegime::MesothermalSkarn : DepthRegime::AbyssalUltramafic;
        break;
    case LithologyClass::CratonicShield:
        out.dominant_crustal_regime =
            ((win.w[1] & 1u) == 0u) ? DepthRegime::CratonicRadiolytic : DepthRegime::MesothermalSkarn;
        break;
    }
    out.fabric_axis = static_cast<std::uint8_t>((win.w[3] >> 8) % 3u);
    out.geothermal_grad_mK_per_m = std::clamp<std::int32_t>(
        18 + static_cast<std::int32_t>((win.w[3] >> 16) % 48u) + ctx.geothermal_bias_mK_per_m, 18, 65);
    if (out.lithology == LithologyClass::CryoGlacialShelf) {
        out.surface_datum_temp_mK = 263'150 + static_cast<std::int32_t>(win.w[2] % 8'501u);
    } else {
        out.surface_datum_temp_mK = 274'150 + static_cast<std::int32_t>(win.w[2] % 12'001u);
    }
    const std::int32_t s3 = 26'214 + static_cast<std::int32_t>((win.w[0] >> 4) % 16'385u);
    const std::int32_t s2 = s3 + 4'096 + static_cast<std::int32_t>((win.w[1] >> 4) % 16'385u);
    const std::int32_t s1 = s2 + 8'192 + static_cast<std::int32_t>((win.w[2] >> 4) % 24'577u);
    out.stress.sigma_1_q16 = s1;
    out.stress.sigma_2_q16 = s2;
    out.stress.sigma_3_q16 = s3;
    out.stress.azimuth_q16 = static_cast<std::int32_t>((static_cast<std::uint64_t>(win.w[3] >> 12) * 411'775ull) >> 20);
    out.age = GeologicAgeYears{80'000'000LL + static_cast<std::int64_t>(win.w[0] % 900u) * 1'000'000LL};
    out.datum_y_mm =
        static_cast<std::int64_t>(win.w[1] % 36'001u) - 18'000LL; // y_prov in [-18 m, +18 m] (§5.3, AP3-B2)

    // Exact topological Voronoi face neighbors via cached Delaunay 1-ring around win.macro (vertex 13) (§5.1, ALG-01)
    ProvinceMacroCacheEntry& win_entry = get_or_build_macro_stencil(ctx.world_key, win.macro);
    const Vec3Mm win_site = win_entry.stencil[13u].site_rel_to_center_mm;
    if (!win_entry.topo_ready) {
        std::array<math::DelaunayVertex3D, 27u> dverts{};
        for (std::size_t wi = 0u; wi < 27u; ++wi) {
            const CachedProvinceCell& sv = win_entry.stencil[wi];
            dverts[wi] = math::DelaunayVertex3D{Vec3Mm{sv.site_rel_to_center_mm.x - win_site.x,
                                                       sv.site_rel_to_center_mm.y - win_site.y,
                                                       sv.site_rel_to_center_mm.z - win_site.z},
                                                sv.id};
        }
        const auto tets = math::delaunay_tetrahedralize_3d(dverts);
        std::array<bool, 27u> is_voronoi_neighbor{};
        constexpr std::uint32_t kCenterVertex = 13u;
        for (const auto& t : tets) {
            if (t.v[0] == kCenterVertex || t.v[1] == kCenterVertex || t.v[2] == kCenterVertex ||
                t.v[3] == kCenterVertex) {
                for (const std::uint32_t vi : t.v) {
                    if (vi != kCenterVertex && vi < 27u) {
                        is_voronoi_neighbor[vi] = true;
                    }
                }
            }
        }
        std::uint8_t fc = 0u;
        for (std::size_t k = 0u; k < 27u; ++k) {
            if (!is_voronoi_neighbor[k]) continue;
            const Vec3Mm v = dverts[k].pos;
            const WideInt128 v2 =
                wide_add(wide_add(wide_mul_i64(v.x, v.x), wide_mul_i64(v.y, v.y)), wide_mul_i64(v.z, v.z));
            const std::uint64_t vlen = std::max<std::uint64_t>(1ull, static_cast<std::uint64_t>(isqrt128(v2)));
            win_entry.faces[fc++] =
                CachedVoronoiFace{static_cast<std::uint8_t>(k), vlen, static_cast<std::int64_t>(vlen / 2ull)};
        }
        win_entry.face_count = fc;
        win_entry.topo_ready = true;
    }

    const Vec3Mm loc_rel_win{loc.x - (win.macro.x - pos.macro.x) * kMacroExtentMm,
                             loc.y - (win.macro.y - pos.macro.y) * kMacroExtentMm,
                             loc.z - (win.macro.z - pos.macro.z) * kMacroExtentMm};

    struct RawEdge {
        std::uint8_t sv_idx{0};
        std::int64_t bdist_mm{0};
        std::int64_t mid_dist_mm{0};
    };
    std::array<RawEdge, 26u> raw_edges{};
    const std::size_t ne = win_entry.face_count;
    for (std::size_t fi = 0u; fi < ne; ++fi) {
        const CachedVoronoiFace& cf = win_entry.faces[fi];
        const CachedProvinceCell& nb = win_entry.stencil[cf.stencil_idx];
        const std::int64_t rx = nb.site_rel_to_center_mm.x - loc_rel_win.x;
        const std::int64_t ry = nb.site_rel_to_center_mm.y - loc_rel_win.y;
        const std::int64_t rz = nb.site_rel_to_center_mm.z - loc_rel_win.z;
        const WideInt128 nb_d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)), wide_mul_i64(rz, rz));
        const WideInt128 diff = (wide_cmp_u(nb_d2, win_d2) > 0) ? wide_sub(nb_d2, win_d2) : WideInt128{0ull, 0ull};
        const WideInt128 q = wide_div_u(diff, wide_from_u64(2ull * cf.vlen_mm));
        const std::int64_t bdist_mm = (q.hi != 0ull || q.lo > static_cast<std::uint64_t>(kMacroExtentMm * 4LL))
                                          ? (kMacroExtentMm * 4LL)
                                          : static_cast<std::int64_t>(q.lo);
        raw_edges[fi] = RawEdge{cf.stencil_idx, bdist_mm, cf.mid_dist_mm};
    }
    std::sort(raw_edges.begin(), raw_edges.begin() + static_cast<std::ptrdiff_t>(ne),
              [&](const RawEdge& a, const RawEdge& b) {
                  if (a.bdist_mm != b.bdist_mm) return a.bdist_mm < b.bdist_mm;
                  return win_entry.stencil[a.sv_idx].id < win_entry.stencil[b.sv_idx].id;
              });
    const std::size_t keep = std::min<std::size_t>(ProvinceSample::kMaxProvinceNeighbors, ne);
    out.neighbor_edge_count = static_cast<std::uint8_t>(keep);
    for (std::size_t i = 0u; i < keep; ++i) {
        const CachedProvinceCell& sv = win_entry.stencil[raw_edges[i].sv_idx];
        out.neighbor_edges[i] =
            ProvinceNeighborEdge{sv.id, sv.macro, raw_edges[i].bdist_mm, raw_edges[i].mid_dist_mm, sv.stencil_idx};
    }
    return out;
}

bool sample_macro_batholith(const GeologyContext& ctx, MacroCoord macro, Vec3Mm* center_in_macro_mm,
                            std::int64_t* radius_mm) noexcept {
    const auto w = fast_geo_hash3(ctx.world_key, 0x42415448u, macro.x, macro.y, macro.z, 0u);
    if ((w[0] % 100u) >= 40u) return false; // 40% of macro provinces host a batholith core
    const std::int64_t qtr_e = kMacroExtentMm / 4;
    const std::int64_t half_e = kMacroExtentMm / 2;
    if (center_in_macro_mm) {
        center_in_macro_mm->x =
            qtr_e +
            static_cast<std::int64_t>((static_cast<std::uint64_t>(w[1]) * static_cast<std::uint64_t>(half_e)) >> 32);
        // Anchor deep batholith core inside crustal column [-6 km, -1.2 km] in global Y
        const std::int64_t core_global_y = -6'000'000LL + static_cast<std::int64_t>(w[2] % 4'800'001u);
        center_in_macro_mm->y = floor_mod(core_global_y, kMacroExtentMm);
        center_in_macro_mm->z =
            qtr_e +
            static_cast<std::int64_t>((static_cast<std::uint64_t>(w[3]) * static_cast<std::uint64_t>(half_e)) >> 32);
    }
    if (radius_mm) {
        *radius_mm = 10'000'000LL + static_cast<std::int64_t>((w[0] >> 8) % 8'000'001u); // 10..18 km core radius
    }
    return true;
}

PlutonBlockDescriptor sample_pluton_block(const GeologyContext& ctx, std::int64_t gx_p, std::int64_t gy_p,
                                          std::int64_t gz_p) noexcept {
    return sample_pluton_block_impl(ctx, gx_p, gy_p, gz_p, true);
}

IntrusionSampleSet sample_intrusions_multi(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    IntrusionSampleSet out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t y_glob = global_y_mm(pos);

    std::array<IntrusionSample, 40u> active{};
    std::size_t active_n = 0u;
    IntrusionSample fallback{};
    bool has_fallback = false;
    enum class FallbackSrc : std::uint8_t { None, Batholith, Pluton };
    FallbackSrc fb_src = FallbackSrc::None;
    std::int64_t fb_x = 0, fb_y = 0, fb_z = 0;

    auto ensure_fallback_id = [&]() noexcept {
        if (!has_fallback || !fallback.intrusion_id.is_null()) return;
        if (fb_src == FallbackSrc::Batholith) {
            fallback.intrusion_id =
                derive_stable_id(ctx.world_key, "ISLWE/GEO/BATHOLITH-ID", encode_3xi64(fb_x, 0LL, fb_z), 0u);
        } else if (fb_src == FallbackSrc::Pluton) {
            fallback.intrusion_id =
                derive_stable_id(ctx.world_key, "ISLWE/GEO/PLUTON-ID", encode_3xi64(fb_x, fb_y, fb_z), 0u);
        }
    };

    // 1. Macro Batholith Cores with 25 km contact aureole (§5.3, AP3-A3)
    for (std::int64_t dmz = -1; dmz <= 1; ++dmz) {
        for (std::int64_t dmx = -1; dmx <= 1; ++dmx) {
            const MacroCoord bm{pos.macro.x + dmx, 0LL, pos.macro.z + dmz};
            Vec3Mm b_in_m{};
            std::int64_t b_rad = 0;
            if (!sample_macro_batholith(ctx, bm, &b_in_m, &b_rad)) continue;
            const std::int64_t core_global_y = (b_in_m.y > kMacroExtentMm / 2) ? (b_in_m.y - kMacroExtentMm) : b_in_m.y;
            const std::int64_t rx = loc.x - (dmx * kMacroExtentMm + b_in_m.x);
            const std::int64_t ry = y_glob - core_global_y;
            const std::int64_t rz = loc.z - (dmz * kMacroExtentMm + b_in_m.z);
            const WideInt128 d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)), wide_mul_i64(rz, rz));
            const std::int64_t dist_to_core_mm = static_cast<std::int64_t>(isqrt128(d2)) - b_rad;
            const bool inside_core = (dist_to_core_mm <= 0);
            const bool inside_aur = (!inside_core && dist_to_core_mm <= kBatholithAureoleMm);
            if (!inside_core && !inside_aur && has_fallback && dist_to_core_mm > fallback.dist_to_contact_mm) {
                continue;
            }
            IntrusionSample cand{};
            cand.present = inside_core || inside_aur;
            cand.dist_to_contact_mm = dist_to_core_mm;
            cand.intrusive_rock_id = 1u;
            if (inside_core) {
                cand.is_intrusion = true;
                cand.thermal_plume_mK = 22'000;
            } else if (inside_aur) {
                cand.in_contact_aureole = true;
                cand.in_batholith_aureole = true;
                cand.thermal_plume_mK = static_cast<std::int32_t>((10'000LL * (kBatholithAureoleMm - dist_to_core_mm)) /
                                                                  kBatholithAureoleMm);
            }
            if (inside_core || inside_aur) {
                cand.intrusion_id =
                    derive_stable_id(ctx.world_key, "ISLWE/GEO/BATHOLITH-ID", encode_3xi64(bm.x, 0LL, bm.z), 0u);
                if (active_n < active.size()) active[active_n++] = cand;
            } else {
                bool take_fb = !has_fallback || (dist_to_core_mm < fallback.dist_to_contact_mm);
                if (!take_fb && dist_to_core_mm == fallback.dist_to_contact_mm) {
                    ensure_fallback_id();
                    cand.intrusion_id =
                        derive_stable_id(ctx.world_key, "ISLWE/GEO/BATHOLITH-ID", encode_3xi64(bm.x, 0LL, bm.z), 0u);
                    take_fb = (cand.intrusion_id < fallback.intrusion_id);
                }
                if (take_fb) {
                    fallback = cand;
                    has_fallback = true;
                    fb_src = FallbackSrc::Batholith;
                    fb_x = bm.x;
                    fb_y = 0LL;
                    fb_z = bm.z;
                }
            }
        }
    }

    // 2. Local 16^3-cell (1,048.576 m) Pluton Stocks & Radial Feeder Dikes (85 m contact aureole, §5.3)
    const std::int64_t bx = floor_div(loc.x, kPlutonBlockMm);
    const std::int64_t by = floor_div(loc.y, kPlutonBlockMm);
    const std::int64_t bz = floor_div(loc.z, kPlutonBlockMm);

    auto div_q16_fast = [](std::int64_t p, std::int64_t r) noexcept -> std::int64_t {
        if (iabs64(p) < (1LL << 46)) {
            return (p * 65536LL) / r;
        }
        return static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(p), 16), wide_from_i64(r)).lo);
    };

    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::int64_t nbx = bx + dx;
                const std::int64_t nby = by + dy;
                const std::int64_t nbz = bz + dz;
                const std::int64_t dmx = floor_div(nbx, 1024LL);
                const std::int64_t dmy = floor_div(nby, 1024LL);
                const std::int64_t dmz = floor_div(nbz, 1024LL);
                const std::int64_t lbx = floor_mod(nbx, 1024LL);
                const std::int64_t lby = floor_mod(nby, 1024LL);
                const std::int64_t lbz = floor_mod(nbz, 1024LL);
                const std::int64_t gx_p = (pos.macro.x + dmx) * 1024LL + lbx;
                const std::int64_t gy_p = (pos.macro.y + dmy) * 1024LL + lby;
                const std::int64_t gz_p = (pos.macro.z + dmz) * 1024LL + lbz;

                const PlutonBlockDescriptor desc = sample_pluton_block_impl(ctx, gx_p, gy_p, gz_p, false);
                if (!desc.present) continue;

                const std::int64_t cx = nbx * kPlutonBlockMm + desc.center_in_block_mm.x;
                const std::int64_t cy = nby * kPlutonBlockMm + desc.center_in_block_mm.y;
                const std::int64_t cz = nbz * kPlutonBlockMm + desc.center_in_block_mm.z;
                const std::int64_t px = loc.x - cx;
                const std::int64_t py = loc.y - cy;
                const std::int64_t pz = loc.z - cz;

                const std::int64_t qx = div_q16_fast(px, desc.radii_mm.x);
                const std::int64_t qy = div_q16_fast(py, desc.radii_mm.y);
                const std::int64_t qz = div_q16_fast(pz, desc.radii_mm.z);
                const WideInt128 q_sum =
                    wide_add(wide_add(wide_mul_i64(qx, qx), wide_mul_i64(qy, qy)), wide_mul_i64(qz, qz));
                const std::int64_t norm_q16 = static_cast<std::int64_t>(
                    (q_sum.hi == 0) ? static_cast<std::uint64_t>(isqrt64(q_sum.lo)) : isqrt128(q_sum));
                const std::int64_t r_min = std::min({desc.radii_mm.x, desc.radii_mm.y, desc.radii_mm.z});
                const std::int64_t dist_mm = math::mul_q16(norm_q16 - math::kOneQ16, r_min);

                bool hit_dike = false;
                std::int64_t dike_dist = dist_mm;
                for (std::uint8_t dk = 0u; dk < desc.dike_count; ++dk) {
                    const auto& d = desc.dikes[dk];
                    const std::int64_t plane_d = iabs64(math::mul_q16(px, d.nx_q16) + math::mul_q16(pz, d.nz_q16));
                    if (dist_mm < 220'000LL && plane_d <= d.half_thickness_mm) {
                        hit_dike = true;
                        dike_dist = std::min(dike_dist, plane_d - d.half_thickness_mm);
                    }
                }

                const std::int64_t eff_d = std::min(dist_mm, dike_dist);
                const bool inside_intr = (eff_d <= 0);
                const bool inside_aur = (!inside_intr && eff_d <= kContactAureoleMm);
                if (!inside_intr && !inside_aur && has_fallback && eff_d > fallback.dist_to_contact_mm) {
                    continue;
                }

                IntrusionSample cand{};
                cand.present = true;
                cand.dist_to_contact_mm = eff_d;
                cand.intrusive_rock_id = desc.rock_id;
                if (inside_intr) {
                    cand.is_intrusion = true;
                    cand.is_dike = hit_dike && (dist_mm > 0);
                    cand.thermal_plume_mK = 18'000;
                } else if (inside_aur) {
                    cand.in_contact_aureole = true;
                    cand.thermal_plume_mK =
                        static_cast<std::int32_t>((18'000LL * (kContactAureoleMm - eff_d)) / kContactAureoleMm);
                }
                if (inside_intr || inside_aur) {
                    cand.intrusion_id =
                        derive_stable_id(ctx.world_key, "ISLWE/GEO/PLUTON-ID", encode_3xi64(gx_p, gy_p, gz_p), 0u);
                    if (active_n < active.size()) active[active_n++] = cand;
                } else {
                    bool take_fb = !has_fallback || (eff_d < fallback.dist_to_contact_mm);
                    if (!take_fb && eff_d == fallback.dist_to_contact_mm) {
                        ensure_fallback_id();
                        cand.intrusion_id =
                            derive_stable_id(ctx.world_key, "ISLWE/GEO/PLUTON-ID", encode_3xi64(gx_p, gy_p, gz_p), 0u);
                        take_fb = (cand.intrusion_id < fallback.intrusion_id);
                    }
                    if (take_fb) {
                        fallback = cand;
                        has_fallback = true;
                        fb_src = FallbackSrc::Pluton;
                        fb_x = gx_p;
                        fb_y = gy_p;
                        fb_z = gz_p;
                    }
                }
            }
        }
    }

    if (active_n > 0u) {
        std::sort(active.begin(), active.begin() + static_cast<std::ptrdiff_t>(active_n),
                  [](const IntrusionSample& a, const IntrusionSample& b) noexcept {
                      if (a.dist_to_contact_mm != b.dist_to_contact_mm) {
                          return a.dist_to_contact_mm < b.dist_to_contact_mm;
                      }
                      return a.intrusion_id < b.intrusion_id;
                  });
        out.count = std::min<std::size_t>(IntrusionSampleSet::kMaxIntrusions, active_n);
        for (std::size_t i = 0u; i < out.count; ++i) {
            out.items[i] = active[i];
        }
    } else if (has_fallback) {
        ensure_fallback_id();
        out.items[0] = fallback;
        out.count = 1u;
    }
    return out;
}

IntrusionSample sample_intrusion(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    return sample_intrusions_multi(ctx, pos).primary();
}

FaultRecordSet sample_faults_multi(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    FaultRecordSet out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t y_glob = global_y_mm(pos);

    const std::int64_t fx = floor_div(loc.x, kFaultGridMm);
    const std::int64_t fz = floor_div(loc.z, kFaultGridMm);

    // Search 7x7 macro-continuous dipping fault tiles anchored at kFaultRefYmm (-3.8 km, AP3-B1).
    std::array<FaultRecord, 16u> dmg_list{};
    std::size_t dmg_n = 0u;
    FaultRecord closest{};
    std::int64_t best_gx = 0, best_gz = 0;
    std::uint32_t best_slot = 0u;

    for (std::int64_t dz = -3; dz <= 3; ++dz) {
        for (std::int64_t dx = -3; dx <= 3; ++dx) {
            const std::int64_t nfx = fx + dx;
            const std::int64_t nfz = fz + dz;
            const std::int64_t dmx = floor_div(nfx, kFaultTilesPerMacro);
            const std::int64_t dmz = floor_div(nfz, kFaultTilesPerMacro);
            const std::int64_t tfx = floor_mod(nfx, kFaultTilesPerMacro);
            const std::int64_t tfz = floor_mod(nfz, kFaultTilesPerMacro);
            const std::int64_t gx_f = (pos.macro.x + dmx) * kFaultTilesPerMacro + tfx;
            const std::int64_t gz_f = (pos.macro.z + dmz) * kFaultTilesPerMacro + tfz;

            for (std::uint32_t slot = 0u; slot < 2u; ++slot) {
                const auto w = fast_geo_hash3(ctx.world_key, 0x4641554Cu, gx_f, 0LL, gz_f, slot);
                if ((w[0] % 100u) >= 62u) continue;

                const std::int64_t ox =
                    nfx * kFaultGridMm + static_cast<std::int64_t>(w[1] % static_cast<std::uint32_t>(kFaultGridMm));
                const std::int64_t oz =
                    nfz * kFaultGridMm + static_cast<std::int64_t>(w[2] % static_cast<std::uint32_t>(kFaultGridMm));

                const std::int64_t strike_ang = static_cast<std::int64_t>(w[3] % 360u) * math::kPiQ16 / 180;
                const std::int64_t snx = math::cos_q16(strike_ang);
                const std::int64_t snz = math::sin_q16(strike_ang);

                // Dip angle in [48..78] degrees (§5.3)
                const std::int64_t dip_deg = 48 + static_cast<std::int64_t>((w[0] >> 8) % 31u);
                const std::int64_t dip_q16 = dip_deg * math::kPiQ16 / 180;
                const std::int64_t sin_dip = math::sin_q16(dip_q16);
                const std::int64_t cos_dip = math::cos_q16(dip_q16);

                const std::int64_t pnx = math::mul_q16(snx, sin_dip);
                const std::int64_t pny = cos_dip;
                const std::int64_t pnz = math::mul_q16(snz, sin_dip);

                const std::int64_t signed_d = math::mul_q16(loc.x - ox, pnx) +
                                              math::mul_q16(y_glob - kFaultRefYmm, pny) +
                                              math::mul_q16(loc.z - oz, pnz);
                const std::int64_t abs_d = iabs64(signed_d);
                const std::int64_t slip_mm = 8'000LL + static_cast<std::int64_t>((w[3] >> 12) % 24'001u); // 8..32 m
                const std::int64_t dmg_hw = std::max<std::int64_t>(1'500LL, (slip_mm * 8LL) / 100LL);
                const bool in_dmg = (abs_d <= dmg_hw);

                FaultRecord cand{};
                if (in_dmg || !closest.present || abs_d <= closest.dist_to_fault_mm) {
                    cand.present = true;
                    if (in_dmg || (closest.present && abs_d == closest.dist_to_fault_mm)) {
                        cand.fault_id =
                            derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID", encode_3xi64(gx_f, 0LL, gz_f), slot);
                    }
                    cand.strike_nx_q16 = snx;
                    cand.strike_nz_q16 = snz;
                    cand.dip_q16 = dip_q16;
                    cand.slip_mm = slip_mm;
                    cand.damage_half_width_mm = dmg_hw;
                    cand.dist_to_fault_mm = abs_d;
                    cand.hanging_wall = (signed_d > 0);
                    cand.in_damage_zone = in_dmg;
                    cand.aperture_mm = in_dmg ? static_cast<std::int32_t>(80 + ((w[0] >> 16) % 260u)) : 0;
                    cand.fracture_accepted = in_dmg && (cand.aperture_mm > 120);
                }

                if (in_dmg && dmg_n < dmg_list.size()) {
                    dmg_list[dmg_n++] = cand;
                }
                if (cand.present) {
                    bool take_closest = !closest.present || (abs_d < closest.dist_to_fault_mm);
                    if (!take_closest && abs_d == closest.dist_to_fault_mm) {
                        if (closest.fault_id.is_null()) {
                            closest.fault_id = derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID",
                                                                encode_3xi64(best_gx, 0LL, best_gz), best_slot);
                        }
                        take_closest = (cand.fault_id < closest.fault_id);
                    }
                    if (take_closest) {
                        closest = cand;
                        best_gx = gx_f;
                        best_gz = gz_f;
                        best_slot = slot;
                    }
                }
            }
        }
    }

    if (closest.present && closest.fault_id.is_null()) {
        closest.fault_id =
            derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID", encode_3xi64(best_gx, 0LL, best_gz), best_slot);
    }

    if (dmg_n > 0u) {
        std::array<FaultRecord, 17u> combined{};
        std::size_t comb_n = 0u;
        for (std::size_t i = 0u; i < dmg_n; ++i) {
            combined[comb_n++] = dmg_list[i];
        }
        if (closest.present && !closest.in_damage_zone) {
            combined[comb_n++] = closest;
        }
        std::sort(combined.begin(), combined.begin() + static_cast<std::ptrdiff_t>(comb_n),
                  [](const FaultRecord& a, const FaultRecord& b) noexcept {
                      if (a.dist_to_fault_mm != b.dist_to_fault_mm) {
                          return a.dist_to_fault_mm < b.dist_to_fault_mm;
                      }
                      return a.fault_id < b.fault_id;
                  });
        out.count = std::min<std::size_t>(FaultRecordSet::kMaxFaults, comb_n);
        for (std::size_t i = 0u; i < out.count; ++i) {
            out.items[i] = combined[i];
        }
    } else if (closest.present) {
        out.items[0] = closest;
        out.count = 1u;
    }
    return out;
}

FaultRecord sample_fault(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    return sample_faults_multi(ctx, pos).primary();
}

std::int64_t sample_strata_fbm_q16(const WorldKey& wk, MacroCoord macro, Vec3Mm local_mm) noexcept {
    return strata_fbm_q16(wk, macro, Vec3Mm{local_mm.x, 0LL, local_mm.z}, 262'144LL, 3, 32'768LL);
}

StratumLayerCandidate select_stratum_layer(std::span<const StratumLayerCandidate> candidates) noexcept {
    if (candidates.empty()) return StratumLayerCandidate{};
    std::size_t best_idx = 0u;
    for (std::size_t i = 1u; i < candidates.size(); ++i) {
        if (candidates[i].layer_rank < candidates[best_idx].layer_rank ||
            (candidates[i].layer_rank == candidates[best_idx].layer_rank &&
             candidates[i].unit_id < candidates[best_idx].unit_id)) {
            best_idx = i;
        }
    }
    StratumLayerCandidate out = candidates[best_idx];
    out.thickness_mm = std::max<std::int32_t>(512, out.thickness_mm);
    return out;
}

StratumSample sample_stratum_detailed(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                                      const IntrusionSample& intr, std::span<const FaultRecord> dip_faults) noexcept {
    std::array<StratumLayerCandidate, 4u> candidates{};
    std::size_t cand_count = 0u;

    if (intr.is_intrusion) {
        const std::int64_t depth_in_intr = std::max<std::int64_t>(512LL, -intr.dist_to_contact_mm);
        candidates[cand_count++] = StratumLayerCandidate{
            0u, intr.intrusive_rock_id,
            static_cast<std::int32_t>(std::clamp<std::int64_t>(depth_in_intr, 512LL, 1'000'000LL))};
        const auto win = select_stratum_layer(std::span<const StratumLayerCandidate>(candidates.data(), cand_count));
        return StratumSample{win.unit_id, win.layer_rank, win.thickness_mm};
    }

    const std::int64_t y_global = global_y_mm(pos);
    const DepthRegime reg = depth_regime_from_y_mm(y_global);
    if (reg == DepthRegime::AbyssalUltramafic) {
        candidates[cand_count++] = StratumLayerCandidate{1u, 12u, 24'000};
        const auto win = select_stratum_layer(std::span<const StratumLayerCandidate>(candidates.data(), cand_count));
        return StratumSample{win.unit_id, win.layer_rank, win.thickness_mm};
    }

    // Unfault hanging wall across all active dip_faults[] in order-invariant vector sum (§5.3, AP3-B2, ALG-02)
    Vec3Mm u_loc = local_pos_in_macro_mm(pos);
    std::int64_t y_unfaulted = y_global;
    for (const auto& fault : dip_faults) {
        if (fault.present && fault.hanging_wall) {
            const std::int64_t sin_dip = math::sin_q16(fault.dip_q16);
            const std::int64_t cos_dip = math::cos_q16(fault.dip_q16);
            const std::int64_t h_slip = math::mul_q16(fault.slip_mm, cos_dip);
            u_loc.x += math::mul_q16(h_slip, fault.strike_nx_q16);
            u_loc.z += math::mul_q16(h_slip, fault.strike_nz_q16);
            y_unfaulted -= math::mul_q16(fault.slip_mm, sin_dip);
        }
    }

    MacroCoord eff_macro = pos.macro;
    if (u_loc.x < 0 || u_loc.x >= kMacroExtentMm) {
        eff_macro.x += floor_div(u_loc.x, kMacroExtentMm);
        u_loc.x = floor_mod(u_loc.x, kMacroExtentMm);
    }
    if (u_loc.z < 0 || u_loc.z >= kMacroExtentMm) {
        eff_macro.z += floor_div(u_loc.z, kMacroExtentMm);
        u_loc.z = floor_mod(u_loc.z, kMacroExtentMm);
    }

    // Macro-continuous 3D folded stratigraphic elevation y_base(x,z) (§5.3, ALG-02, RNG Domain: "ISLWE/GEO/STRATA")
    const WideInt128 gx_mm = wide_add(wide_mul_i64(eff_macro.x, kMacroExtentMm), wide_from_i64(u_loc.x));
    const WideInt128 gz_mm = wide_add(wide_mul_i64(eff_macro.z, kMacroExtentMm), wide_from_i64(u_loc.z));
    const WideInt128 tilt_128 = wide_add(wide_floor_div_i64(gx_mm, 18LL), wide_floor_div_i64(gz_mm, 24LL));
    const std::int64_t tilt_mm = static_cast<std::int64_t>(tilt_128.lo);

    const WideInt128 comb_128 = wide_add(wide_mul(gx_mm, wide_from_i64(3LL)), wide_mul(gz_mm, wide_from_i64(2LL)));
    const WideInt128 fold_phase_128 = wide_floor_div_i64(wide_shl(comb_128, 5u), 1000LL);
    WideInt128 phase_mod =
        wide_divmod_s(wide_add(fold_phase_128, wide_from_i64(math::kPiQ16)), wide_from_i64(math::kTwoPiQ16)).remainder;
    if (wide_is_neg(phase_mod)) {
        phase_mod = wide_add(phase_mod, wide_from_i64(math::kTwoPiQ16));
    }
    const std::int64_t fold_phase = static_cast<std::int64_t>(phase_mod.lo) - math::kPiQ16;
    const std::int64_t fold_mm = math::mul_q16(math::sin_q16(fold_phase), 68'000LL);

    const std::int64_t fbm_q16 = sample_strata_fbm_q16(ctx.world_key, eff_macro, Vec3Mm{u_loc.x, 0, u_loc.z});
    const std::int64_t fbm_mm = math::mul_q16(fbm_q16, 42'000LL);
    const std::int64_t strat_y = y_unfaulted - (prov.datum_y_mm + tilt_mm + fold_mm + fbm_mm);

    const std::int64_t age_ma = std::clamp<std::int64_t>(prov.age.years_before_present / 1'000'000LL, 50LL, 1'000LL);
    // Exact 24,000 mm nominal bed thickness at 320 Ma; older cratons compact beds while preserving >= 512 mm floor.
    const std::int64_t bed_thickness_mm = std::clamp<std::int64_t>(24'000LL + (320LL - age_ma) * 12LL, 512LL, 36'000LL);
    const std::int64_t age_horizon_shift = floor_div(age_ma - 320LL, 120LL);

    std::uint8_t rock_id = 2; // Limestone default
    const std::int64_t bed_idx = floor_mod(floor_div(strat_y, bed_thickness_mm) + age_horizon_shift, 12LL);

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
            // Every anthracite coal seam (10) is strictly interbedded between shale (3) and sandstone (4) (§5.3.1,
            // AP3-B8)
            static constexpr std::array<std::uint8_t, 12> kCoal = {4, 3, 10, 4, 3, 9, 2, 3, 10, 4, 9, 8};
            rock_id = kCoal[static_cast<std::size_t>(bed_idx)];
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
        case LithologyClass::CryoGlacialShelf: {
            static constexpr std::array<std::uint8_t, 12> kCryo = {1, 2, 11, 8, 1, 3, 2, 11, 4, 1, 8, 2};
            rock_id = kCryo[static_cast<std::size_t>(bed_idx)];
            break;
        }
        }
    }

    // Old Proterozoic (> 650 Ma) non-coal mudstones/limestones show higher grade metamorphism outside coal measures.
    if (age_ma >= 650LL && prov.lithology != LithologyClass::EvaporiteCoalRift) {
        if (rock_id == 5u) rock_id = 3u;
        if (rock_id == 2u && (bed_idx & 1LL) != 0LL) rock_id = 11u;
    }

    const auto thick_i32 = static_cast<std::int32_t>(bed_thickness_mm);
    candidates[cand_count++] = StratumLayerCandidate{3u, rock_id, thick_i32};

    // Contact metamorphism in pluton/batholith aureoles transforms carbonates -> HydrothermalSkarn(6) or
    // MarbleSchist(11), tie-broken deterministically by (layer_rank ASC, unit_id ASC)
    if (intr.in_contact_aureole && (rock_id == 2u || rock_id == 8u)) {
        const std::int64_t half_aur = intr.in_batholith_aureole ? (kBatholithAureoleMm / 2) : (kContactAureoleMm / 2);
        if (intr.dist_to_contact_mm < half_aur) {
            candidates[cand_count++] = StratumLayerCandidate{2u, 6u, thick_i32};
        } else if (intr.dist_to_contact_mm == half_aur) {
            candidates[cand_count++] = StratumLayerCandidate{2u, 11u, thick_i32};
            candidates[cand_count++] = StratumLayerCandidate{2u, 6u, thick_i32};
        } else {
            candidates[cand_count++] = StratumLayerCandidate{2u, 11u, thick_i32};
        }
    }

    const auto win = select_stratum_layer(std::span<const StratumLayerCandidate>(candidates.data(), cand_count));
    return StratumSample{win.unit_id, win.layer_rank, win.thickness_mm};
}

StratumSample sample_stratum_detailed(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                                      const IntrusionSample& intr, const FaultRecord& fault) noexcept {
    const std::span<const FaultRecord> one(&fault, fault.present ? 1u : 0u);
    return sample_stratum_detailed(ctx, pos, prov, intr, one);
}

std::uint8_t sample_stratum(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                            const IntrusionSample& intr, const FaultRecord& fault) noexcept {
    return sample_stratum_detailed(ctx, pos, prov, intr, fault).rock_id;
}

OreSample dispatch_ore_multi(const GeologyContext& ctx, const WorldPosition& pos, DepthRegime regime,
                             const RockUnit& rock, std::span<const IntrusionSample> plutons,
                             std::span<const FaultRecord> faults, bool in_river_channel) noexcept {
    OreSample out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    // Include MacroCoord in ore hash scope so ore deposits never repeat every 1,073.74 km (AP3-B9)
    constexpr std::int64_t kOreBlocksPerMacro = kMacroExtentMm / 16'384LL; // 65,536 exact
    const auto scope = encode_3xi64(pos.macro.x * kOreBlocksPerMacro + floor_div(loc.x, 16'384LL),
                                    pos.macro.y * kOreBlocksPerMacro + floor_div(loc.y, 16'384LL),
                                    pos.macro.z * kOreBlocksPerMacro + floor_div(loc.z, 16'384LL));
    const auto st = derive_philox_stream(ctx.world_key, "ISLWE/GEO/ORE", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    auto scaled_prob = [&](std::uint32_t base_pct) noexcept -> std::uint32_t {
        // ctx.ore_richness_u16 == 32768 -> 1.0x nominal probability (AP1-C3)
        const std::uint64_t scaled = (static_cast<std::uint64_t>(base_pct) * ctx.ore_richness_u16) / 32768ull;
        return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(scaled, 1ull, 95ull));
    };

    // 1. Coal Seam Measure (Regime 1 Anthracite Coal interbedded between shale & sandstone)
    if (rock.combustible_seam && regime == DepthRegime::EpiphreaticKarstCoal) {
        out.present = true;
        out.model = OreModel::CoalSeamMeasure;
        out.model_precedence = 1u;
        out.logical_id = "mineral.coal_seam_measure";
        out.assemblage = "Anthracite + Adsorbed CH4";
        out.grade_ppm = 100'000 + static_cast<std::int32_t>(w[0] % 550'001u);
        out.amd_reactive = true;
        out.emits_ch4 = true;
        return out;
    }

    // 2. Contact Skarn (in_contact_aureole && !is_intrusion && carbonate/skarn, tie-break pluton_id ASC)
    if (!rock.is_intrusion && (rock.id == 2 || rock.id == 8 || rock.id == 6)) {
        const IntrusionSample* best_pluton = nullptr;
        for (const auto& p : plutons) {
            if (!p.in_contact_aureole) continue;
            if (!best_pluton || p.intrusion_id < best_pluton->intrusion_id) {
                best_pluton = &p;
            }
        }
        if (best_pluton && (w[0] % 100u) < scaled_prob(70u)) {
            out.present = true;
            out.model = OreModel::ContactSkarn;
            out.model_precedence = 2u;
            out.source_id = best_pluton->intrusion_id;
            out.logical_id = "mineral.contact_skarn";
            out.assemblage = "Cu-W-Magnetite";
            out.grade_ppm = 2'500 + static_cast<std::int32_t>(w[1] % 21'501u);
            return out;
        }
    }

    // 3. Hydrothermal Vein (fault damage halo + open aperture > 120 + fracture, tie-break fault_id ASC)
    {
        const FaultRecord* best_fault = nullptr;
        for (const auto& f : faults) {
            if (!(f.present && f.dist_to_fault_mm <= f.damage_half_width_mm && f.aperture_mm > 120 &&
                  f.fracture_accepted)) {
                continue;
            }
            if (!best_fault || f.fault_id < best_fault->fault_id) {
                best_fault = &f;
            }
        }
        if (best_fault && (w[0] % 100u) < scaled_prob(68u)) {
            out.present = true;
            out.model = OreModel::HydrothermalVein;
            out.model_precedence = 3u;
            out.source_id = best_fault->fault_id;
            out.logical_id = "mineral.hydrothermal_vein";
            out.assemblage = "Au-Ag-Quartz-Chalcopyrite";
            out.grade_ppm = 1'200 + static_cast<std::int32_t>(w[1] % 16'801u);
            return out;
        }
    }

    // 4. Bedded Sulfide (stratiform host: Limestone, OrganicMudstone, Dolostone on syngenetic basin horizon)
    const std::int64_t horizon_idx = floor_mod(floor_div(global_y_mm(pos), 24'000LL), 4LL);
    if (rock.stratiform_host && (horizon_idx == 0 || horizon_idx == 2) && (w[2] % 100u) < scaled_prob(36u)) {
        out.present = true;
        out.model = OreModel::BeddedSulfide;
        out.model_precedence = 4u;
        out.logical_id = "mineral.bedded_sulfide";
        out.assemblage = "Pyrite-Sphalerite-Galena";
        out.grade_ppm = 3'000 + static_cast<std::int32_t>(w[1] % 13'001u);
        out.amd_reactive = true;
        return out;
    }

    // 5. Karst Precipitate (soluble_for_karst + fluid mixing interface)
    bool has_plume = false;
    for (const auto& p : plutons) {
        if (p.thermal_plume_mK > 0) {
            has_plume = true;
            break;
        }
    }
    const bool fluid_mixing = has_plume || (regime >= DepthRegime::EpiphreaticKarstCoal) || in_river_channel;
    if (rock.soluble_for_karst && fluid_mixing && (w[3] % 100u) < scaled_prob(28u)) {
        out.present = true;
        out.model = OreModel::KarstPrecipitate;
        out.model_precedence = 5u;
        out.logical_id = "mineral.karst_precipitate";
        out.assemblage = "Fluorite-Barite-Amethyst";
        out.grade_ppm = 1'500 + static_cast<std::int32_t>(w[1] % 10'501u);
        return out;
    }

    // 6. Placer Heavy (Sandstone or underground riverbed point-bar traps)
    if ((rock.id == 4 || in_river_channel) && ((w[2] >> 8) % 100u) < scaled_prob(32u)) {
        out.present = true;
        out.model = OreModel::PlacerHeavy;
        out.model_precedence = 6u;
        out.logical_id = "mineral.placer_heavy";
        out.assemblage = "Cassiterite-NativeGold";
        out.grade_ppm = 800 + static_cast<std::int32_t>(w[1] % 5'701u);
        return out;
    }

    return out;
}

OreSample dispatch_ore(const GeologyContext& ctx, const WorldPosition& pos, DepthRegime regime, const RockUnit& rock,
                       const IntrusionSample& intr, const FaultRecord& fault, bool in_river_channel) noexcept {
    return dispatch_ore_multi(ctx, pos, regime, rock, std::span<const IntrusionSample>(&intr, 1u),
                              std::span<const FaultRecord>(&fault, 1u), in_river_channel);
}

std::int64_t eval_magnetic_dipole_mdeg(Vec3Mm query_mm, Vec3Mm body_mm, std::int64_t moment_mdeg_m3) noexcept {
    // Exact inverse-cube dipole attenuation B_anom(p) proportional to r^-3 in decimeter integer arithmetic (§5.3,
    // AP3-B3)
    const std::int64_t dx = query_mm.x - body_mm.x;
    const std::int64_t dy = query_mm.y - body_mm.y;
    const std::int64_t dz = query_mm.z - body_mm.z;
    const WideInt128 d2 = wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
    const std::int64_t dist_mm =
        static_cast<std::int64_t>((d2.hi == 0) ? static_cast<std::uint64_t>(isqrt64(d2.lo)) : isqrt128(d2));
    // Clamp minimum distance to 4.0 m (40 dm) to avoid singularity inside dipole core
    const std::uint64_t r_dm = static_cast<std::uint64_t>(std::max<std::int64_t>(40LL, dist_mm / 100LL));
    const WideInt128 r2_dm = wide_mul_u64(r_dm, r_dm);
    const WideInt128 r3_dm = wide_mul(r2_dm, wide_from_u64(r_dm));
    const bool neg = (moment_mdeg_m3 < 0);
    const std::uint64_t abs_m = static_cast<std::uint64_t>(neg ? -moment_mdeg_m3 : moment_mdeg_m3);
    // moment_mdeg_m3 * 1000 dm^3/m^3 / r_dm^3
    const WideInt128 num = wide_mul_u64(abs_m, 1000ull);
    const WideInt128 q = (num.hi == 0 && r3_dm.hi == 0) ? WideInt128{num.lo / r3_dm.lo, 0ull} : wide_div_u(num, r3_dm);
    const std::int64_t mag = (q.hi != 0 || q.lo > 200'000ull) ? 200'000LL : static_cast<std::int64_t>(q.lo);
    return neg ? -mag : mag;
}

std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx, const WorldPosition& pos,
                                          const ProvinceSample& prov, const RockUnit& rock,
                                          const IntrusionSample& intr) noexcept {
    // True 3D dipole sum strictly gated to magnetite skarn / peridotite hosts & aureoles falling as r^-3 (§5.3,
    // AP3-B3)
    const std::int64_t y_glob = global_y_mm(pos);
    const std::int64_t min_y = y_glob - kMagBlockMm;
    const std::int64_t max_y = y_glob + kMagBlockMm;
    const bool strata_can_be_magnetic = (min_y < -7'500'000LL) || (min_y < -1'800'000LL && max_y >= -4'000'000LL) ||
                                        (prov.lithology == LithologyClass::VolcanicArc) ||
                                        (prov.lithology == LithologyClass::CratonicShield);
    const bool near_any_aureole =
        intr.in_contact_aureole || (intr.present && intr.dist_to_contact_mm <= kContactAureoleMm + 350'000LL);
    if (!rock.magnetic_suscept && !near_any_aureole && !strata_can_be_magnetic) {
        return 0;
    }

    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t bx = floor_div(loc.x, kMagBlockMm);
    const std::int64_t by = floor_div(loc.y, kMagBlockMm);
    const std::int64_t bz = floor_div(loc.z, kMagBlockMm);

    std::int64_t sum_mdeg = 0;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::int64_t nbx = bx + dx;
                const std::int64_t nby = by + dy;
                const std::int64_t nbz = bz + dz;
                const std::int64_t dmx = floor_div(nbx, kMagBlocksPerMacro);
                const std::int64_t dmy = floor_div(nby, kMagBlocksPerMacro);
                const std::int64_t dmz = floor_div(nbz, kMagBlocksPerMacro);
                const std::int64_t lbx = floor_mod(nbx, kMagBlocksPerMacro);
                const std::int64_t lby = floor_mod(nby, kMagBlocksPerMacro);
                const std::int64_t lbz = floor_mod(nbz, kMagBlocksPerMacro);
                const std::int64_t gx_m = (pos.macro.x + dmx) * kMagBlocksPerMacro + lbx;
                const std::int64_t gy_m = (pos.macro.y + dmy) * kMagBlocksPerMacro + lby;
                const std::int64_t gz_m = (pos.macro.z + dmz) * kMagBlocksPerMacro + lbz;
                const auto w = fast_geo_hash3(ctx.world_key, 0x4D414744u, gx_m, gy_m, gz_m, 0u);

                const bool host_here = (dx == 0 && dy == 0 && dz == 0) && rock.magnetic_suscept;
                if (!host_here && (w[0] % 100u) >= 22u) continue;

                const std::int64_t off_x = 16'000LL + static_cast<std::int64_t>(w[1] % 98'000u);
                const std::int64_t off_y = 16'000LL + static_cast<std::int64_t>(w[2] % 98'000u);
                const std::int64_t off_z = 16'000LL + static_cast<std::int64_t>(w[3] % 98'000u);
                const Vec3Mm body_mm{nbx * kMagBlockMm + off_x, nby * kMagBlockMm + off_y, nbz * kMagBlockMm + off_z};

                bool cell_is_mag = host_here;
                if (!cell_is_mag) {
                    const std::int64_t body_loc_x = lbx * kMagBlockMm + off_x;
                    const std::int64_t body_loc_y = lby * kMagBlockMm + off_y;
                    const std::int64_t body_loc_z = lbz * kMagBlockMm + off_z;
                    WorldPosition body_wp{};
                    body_wp.macro = MacroCoord{pos.macro.x + dmx, pos.macro.y + dmy, pos.macro.z + dmz};
                    body_wp.cell = CellCoord{static_cast<std::int32_t>(body_loc_x / kCellExtentMm),
                                             static_cast<std::int32_t>(body_loc_y / kCellExtentMm),
                                             static_cast<std::int32_t>(body_loc_z / kCellExtentMm)};
                    body_wp.local_mm = LocalMillimeters{static_cast<std::int32_t>(body_loc_x % kCellExtentMm),
                                                        static_cast<std::int32_t>(body_loc_y % kCellExtentMm),
                                                        static_cast<std::int32_t>(body_loc_z % kCellExtentMm)};
                    if (global_y_mm(body_wp) < -7'500'000LL) {
                        cell_is_mag = true; // AbyssalUltramafic Peridotite (12)
                    } else {
                        const IntrusionSample body_intr =
                            near_any_aureole ? sample_intrusion(ctx, body_wp) : IntrusionSample{};
                        if (body_intr.in_contact_aureole || strata_can_be_magnetic) {
                            const auto body_strat =
                                sample_stratum_detailed(ctx, body_wp, prov, body_intr, std::span<const FaultRecord>{});
                            cell_is_mag = rock_unit_by_id(body_strat.rock_id).magnetic_suscept;
                        }
                    }
                }
                if (!cell_is_mag) continue;

                constexpr std::int64_t kBaseMoment = 380'000'000LL;
                const std::int64_t moment = ((w[0] & 256u) != 0u) ? kBaseMoment : -kBaseMoment;
                sum_mdeg += eval_magnetic_dipole_mdeg(loc, body_mm, moment);
            }
        }
    }
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(sum_mdeg, -65'000LL, 65'000LL));
}

std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx, const WorldPosition& pos, const RockUnit& rock,
                                          const IntrusionSample& intr) {
    return sample_magnetic_anomaly_mdeg(ctx, pos, sample_province(ctx, pos), rock, intr);
}

GeologySample sample_geology_with_macro(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                                        std::span<const IntrusionSample> plutons, std::span<const FaultRecord> faults,
                                        bool in_river_channel) noexcept {
    GeologySample g{};
    g.province = prov;
    const std::int64_t y_mm = global_y_mm(pos);
    g.regime = depth_regime_from_y_mm(y_mm);
    g.intrusion = plutons.empty() ? IntrusionSample{} : plutons[0];
    g.fault = faults.empty() ? FaultRecord{} : faults[0];

    std::int32_t max_plume_mK = g.intrusion.thermal_plume_mK;
    std::uint8_t act_intr = 0u;
    for (const auto& p : plutons) {
        if (p.is_intrusion || p.in_contact_aureole) {
            ++act_intr;
        }
        max_plume_mK = std::max(max_plume_mK, p.thermal_plume_mK);
    }
    std::uint8_t act_flt = 0u;
    for (const auto& f : faults) {
        if (f.present && f.in_damage_zone) {
            ++act_flt;
        }
    }
    g.active_intrusion_count = act_intr;
    g.active_fault_count = act_flt;
    g.intrusion.thermal_plume_mK = max_plume_mK;

    const StratumSample strat = sample_stratum_detailed(ctx, pos, g.province, g.intrusion, faults);
    g.rock_id = strat.rock_id;
    g.stratum_thickness_mm = strat.thickness_mm;
    g.stratum_layer_rank = strat.layer_rank;

    const RockUnit& ru = rock_unit_by_id(g.rock_id);
    // Cellular Worley joint/breccia fracture density modulation for columnar basalt, fault breccia & crusts (AP1-D3)
    std::int32_t worley_gsi_delta = 0;
    if (g.rock_id == 7u || g.fault.in_damage_zone) {
        const Vec3Mm loc_w = local_pos_in_macro_mm(pos);
        const auto wor = math::worley3_q16(ctx.world_key, 0x574F524Cu, loc_w, 4'096LL);
        const std::int64_t edge_q16 = std::max<std::int64_t>(0LL, wor.f2_minus_f1_q16);
        if (edge_q16 < 8'192LL) {
            worley_gsi_delta = -4; // Along cellular basalt column joint or breccia clast boundary
        }
    }
    g.effective_gsi =
        std::clamp<std::int32_t>(ru.base_gsi - (g.fault.in_damage_zone ? 25 : 0) + worley_gsi_delta, 15, 90);

    const std::int64_t neg_y =
        (y_mm == std::numeric_limits<std::int64_t>::min()) ? std::numeric_limits<std::int64_t>::max() : -y_mm;
    const std::int64_t depth_m = std::max<std::int64_t>(0LL, neg_y / 1000LL);
    std::int64_t grad_mK = 0LL;
    std::int64_t temp_mK = std::numeric_limits<std::int32_t>::max();
    if (checked_mul_i64(depth_m, static_cast<std::int64_t>(g.province.geothermal_grad_mK_per_m), &grad_mK) &&
        checked_add_i64(static_cast<std::int64_t>(g.province.surface_datum_temp_mK), grad_mK, &temp_mK) &&
        checked_add_i64(temp_mK, static_cast<std::int64_t>(max_plume_mK), &temp_mK)) {
        g.temperature_mK = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            temp_mK, 0LL, static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max())));
    } else {
        g.temperature_mK = std::numeric_limits<std::int32_t>::max();
    }

    g.permeability_u16 = static_cast<std::int32_t>(std::min<std::int64_t>(
        65535LL, static_cast<std::int64_t>(ru.porosity_u16) * (g.fault.in_damage_zone ? 10LL : 1LL)));

    g.magnetic_deflection_mdeg = sample_magnetic_anomaly_mdeg(ctx, pos, g.province, ru, g.intrusion);
    g.piezo_active = ru.piezo_quartz && (g.fault.in_damage_zone || g.regime >= DepthRegime::CratonicRadiolytic);
    g.h2s_upwelling = (g.regime == DepthRegime::DeepPhreaticHypogene || g.regime == DepthRegime::AbyssalUltramafic ||
                       max_plume_mK > 6000);
    g.ore = dispatch_ore_multi(ctx, pos, g.regime, ru, plutons, faults, in_river_channel);
    return g;
}

GeologySample sample_geology_with_macro(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                                        const IntrusionSample& intr, const FaultRecord& fault,
                                        bool in_river_channel) noexcept {
    const std::span<const IntrusionSample> plutons(&intr, intr.present ? 1u : 0u);
    const std::span<const FaultRecord> faults(&fault, fault.present ? 1u : 0u);
    return sample_geology_with_macro(ctx, pos, prov, plutons, faults, in_river_channel);
}

GeologySample sample_geology(const GeologyContext& ctx, const WorldPosition& pos, bool in_river_channel) {
    const auto prov = sample_province(ctx, pos);
    const auto plutons = sample_intrusions_multi(ctx, pos);
    const auto faults = sample_faults_multi(ctx, pos);
    return sample_geology_with_macro(ctx, pos, prov, plutons.span(), faults.span(), in_river_channel);
}

} // namespace islwe::generation::geology
