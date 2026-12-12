#include "islwe/generation/geology.hpp"
#include "islwe/math/noise.hpp"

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
    return derive_philox_stream(wk, "ISLWE/GEO/STRATA", {}, static_cast<std::uint64_t>(octave)).key;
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

[[nodiscard]] std::int64_t strata_grad_noise3_q16(const PhiloxKey& pk, Vec3Mm pos_mm,
                                                  std::int64_t wavelength_mm) noexcept {
    if (wavelength_mm <= 0) return 0;
    std::int64_t ix = 0, iy = 0, iz = 0;
    const std::int64_t ux = strata_frac_q16(pos_mm.x, wavelength_mm, ix);
    const std::int64_t uy = strata_frac_q16(pos_mm.y, wavelength_mm, iy);
    const std::int64_t uz = strata_frac_q16(pos_mm.z, wavelength_mm, iz);

    std::array<std::array<std::int64_t, 3>, 8> g{};
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const auto uidx = static_cast<std::size_t>((dz << 2) | (dy << 1) | dx);
                const auto ux_c = static_cast<std::uint64_t>(ix + dx);
                const auto uy_c = static_cast<std::uint64_t>(iy + dy);
                const auto uz_c = static_cast<std::uint64_t>(iz + dz);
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

[[nodiscard]] std::int64_t strata_fbm_q16(const WorldKey& wk, Vec3Mm pos_mm, std::int64_t base_wavelength_mm,
                                          int octaves, std::int64_t persistence_q16) noexcept {
    const int k = std::clamp(octaves, 1, 8);
    std::int64_t sum = 0;
    std::int64_t norm = 0;
    std::int64_t amp = math::kOneQ16;
    std::int64_t wave = std::max<std::int64_t>(base_wavelength_mm, 1LL);

    for (int i = 0; i < k; ++i) {
        const PhiloxKey pk = strata_octave_key(wk, i);
        const std::int64_t v = strata_grad_noise3_q16(pk, pos_mm, wave);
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
        return "Deep Phreatic & Hypogene Sulfuric";
    case DepthRegime::MesothermalSkarn:
        return "Mesothermal Metamorphic & Skarn";
    case DepthRegime::CratonicRadiolytic:
        return "Cratonic High-Stress & Radiolytic";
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

ProvinceSample sample_province(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    const Vec3Mm loc = local_pos_in_macro_mm(pos);

    struct CellEval {
        MacroCoord macro{};
        Vec3Mm site_rel_mm{}; // Relative to pos.macro origin
        WideInt128 d2{};
        ProvinceId id{};
        bool id_ready{false};
        std::array<std::uint32_t, 4> w{};
        std::uint8_t stencil_idx{0};
    };
    std::array<CellEval, 27u> cells{};

    auto ensure_id = [&](CellEval& ce) noexcept -> ProvinceId {
        if (!ce.id_ready) {
            ce.id = derive_stable_id(ctx.world_key, "ISLWE/GEO/PROVINCE-ID",
                                     encode_3xi64(ce.macro.x, ce.macro.y, ce.macro.z), 0u);
            ce.id_ready = true;
        }
        return ce.id;
    };

    // Query 3x3x3 = 27 neighboring MacroCoord cells via exact WideInt128 squared distance (§5.1, ALG-01)
    // RNG Domain: "ISLWE/GEO/VORONOI"; canonical tie-break: (dist_sq_mm ASC, site_id ASC)
    std::size_t best_idx = 0u;
    std::uint8_t idx_counter = 0u;
    for (std::int64_t dz = -1; dz <= 1; ++dz) {
        for (std::int64_t dy = -1; dy <= 1; ++dy) {
            for (std::int64_t dx = -1; dx <= 1; ++dx) {
                const std::size_t ci = idx_counter;
                CellEval& ce = cells[ci];
                ce.stencil_idx = idx_counter++;
                ce.macro = MacroCoord{pos.macro.x + dx, pos.macro.y + dy, pos.macro.z + dz};
                const auto vst = derive_philox_stream(ctx.world_key, "ISLWE/GEO/VORONOI",
                                                      encode_3xi64(ce.macro.x, ce.macro.y, ce.macro.z), 0u);
                ce.w = philox4x32_10(vst.counter, vst.key);

                const Vec3Mm local_site = province_site_rel_from_words(ce.w);
                ce.site_rel_mm = Vec3Mm{dx * kMacroExtentMm + local_site.x, dy * kMacroExtentMm + local_site.y,
                                        dz * kMacroExtentMm + local_site.z};

                const std::int64_t rx = ce.site_rel_mm.x - loc.x;
                const std::int64_t ry = ce.site_rel_mm.y - loc.y;
                const std::int64_t rz = ce.site_rel_mm.z - loc.z;
                ce.d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)), wide_mul_i64(rz, rz));

                if (ci > 0u) {
                    const int cmp = wide_cmp_u(ce.d2, cells[best_idx].d2);
                    if (cmp < 0) {
                        best_idx = ci;
                    } else if (cmp == 0) {
                        const ProvinceId cur_best_id = ensure_id(cells[best_idx]);
                        const ProvinceId cand_id = ensure_id(ce);
                        if (cand_id < cur_best_id) {
                            best_idx = ci;
                        }
                    }
                }
            }
        }
    }

    CellEval& win = cells[best_idx];
    const ProvinceId win_id = ensure_id(win);

    ProvinceSample out{};
    out.id = win_id;
    out.lithology = static_cast<LithologyClass>(win.w[3] % 5u);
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
    out.province_age_yr = 80'000'000ull + static_cast<std::uint64_t>(win.w[0] % 900u) * 1'000'000ull;
    out.datum_y_mm =
        static_cast<std::int64_t>(win.w[1] % 36'001u) - 18'000LL; // y_prov in [-18 m, +18 m] (§5.3, AP3-B2)

    // Populate top Voronoi neighbor edges sorted deterministically by (boundary_dist_mm ASC, neighbor_id ASC)
    struct RawEdge {
        std::size_t cell_idx{0};
        std::int64_t bdist_mm{0};
    };
    std::array<RawEdge, 26u> raw_edges{};
    std::size_t ne = 0u;
    for (std::size_t k = 0u; k < cells.size(); ++k) {
        if (k == best_idx) continue;
        const std::int64_t vx = cells[k].site_rel_mm.x - win.site_rel_mm.x;
        const std::int64_t vy = cells[k].site_rel_mm.y - win.site_rel_mm.y;
        const std::int64_t vz = cells[k].site_rel_mm.z - win.site_rel_mm.z;
        const WideInt128 v2 = wide_add(wide_add(wide_mul_i64(vx, vx), wide_mul_i64(vy, vy)), wide_mul_i64(vz, vz));
        const std::uint64_t vlen = std::max<std::uint64_t>(1ull, static_cast<std::uint64_t>(isqrt128(v2)));
        const WideInt128 diff =
            (wide_cmp_u(cells[k].d2, win.d2) > 0) ? wide_sub(cells[k].d2, win.d2) : WideInt128{0ull, 0ull};
        const WideInt128 q = wide_div_u(diff, wide_from_u64(2ull * vlen));
        const std::int64_t bdist_mm = (q.hi != 0ull || q.lo > static_cast<std::uint64_t>(kMacroExtentMm * 4LL))
                                          ? (kMacroExtentMm * 4LL)
                                          : static_cast<std::int64_t>(q.lo);
        raw_edges[ne++] = RawEdge{k, bdist_mm};
    }
    std::sort(raw_edges.begin(), raw_edges.begin() + static_cast<std::ptrdiff_t>(ne),
              [&](const RawEdge& a, const RawEdge& b) {
                  if (a.bdist_mm != b.bdist_mm) return a.bdist_mm < b.bdist_mm;
                  return ensure_id(cells[a.cell_idx]) < ensure_id(cells[b.cell_idx]);
              });
    const std::size_t keep = std::min<std::size_t>(ProvinceSample::kMaxProvinceNeighbors, ne);
    out.neighbor_edge_count = static_cast<std::uint8_t>(keep);
    for (std::size_t i = 0u; i < keep; ++i) {
        CellEval& nc = cells[raw_edges[i].cell_idx];
        out.neighbor_edges[i] = ProvinceNeighborEdge{ensure_id(nc), nc.macro, raw_edges[i].bdist_mm, nc.stencil_idx};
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

IntrusionSample sample_intrusion(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    IntrusionSample out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t y_glob = global_y_mm(pos);
    bool id_is_batholith = false;
    MacroCoord id_coord{};
    bool has_id_source = false;

    auto ensure_out_id = [&]() noexcept -> StableId {
        if (out.intrusion_id.is_null() && has_id_source) {
            out.intrusion_id =
                derive_stable_id(ctx.world_key, id_is_batholith ? "ISLWE/GEO/BATHOLITH-ID" : "ISLWE/GEO/PLUTON-ID",
                                 encode_3xi64(id_coord.x, id_coord.y, id_coord.z), 0u);
        }
        return out.intrusion_id;
    };

    // 1. Macro Batholith Cores with 25 km contact aureole (§5.3, AP3-A3)
    for (std::int64_t dmz = -1; dmz <= 1; ++dmz) {
        for (std::int64_t dmx = -1; dmx <= 1; ++dmx) {
            const MacroCoord bm{pos.macro.x + dmx, 0LL, pos.macro.z + dmz};
            Vec3Mm b_in_m{};
            std::int64_t b_rad = 0;
            if (!sample_macro_batholith(ctx, bm, &b_in_m, &b_rad)) continue;
            // Reconstruct exact core global Y in [-6 km, -1.2 km]
            const std::int64_t core_global_y = (b_in_m.y > kMacroExtentMm / 2) ? (b_in_m.y - kMacroExtentMm) : b_in_m.y;
            const std::int64_t rx = loc.x - (dmx * kMacroExtentMm + b_in_m.x);
            const std::int64_t ry = y_glob - core_global_y;
            const std::int64_t rz = loc.z - (dmz * kMacroExtentMm + b_in_m.z);
            const WideInt128 d2 = wide_add(wide_add(wide_mul_i64(rx, rx), wide_mul_i64(ry, ry)), wide_mul_i64(rz, rz));
            const std::int64_t dist_to_core_mm = static_cast<std::int64_t>(isqrt128(d2)) - b_rad;
            bool take = (dist_to_core_mm < out.dist_to_contact_mm);
            StableId cand_id{};
            if (!take && dist_to_core_mm == out.dist_to_contact_mm) {
                cand_id = derive_stable_id(ctx.world_key, "ISLWE/GEO/BATHOLITH-ID", encode_3xi64(bm.x, 0LL, bm.z), 0u);
                take = !has_id_source || (cand_id < ensure_out_id());
            }
            if (take) {
                out.dist_to_contact_mm = dist_to_core_mm;
                id_is_batholith = true;
                id_coord = MacroCoord{bm.x, 0LL, bm.z};
                has_id_source = true;
                out.intrusion_id = cand_id;
                if (dist_to_core_mm <= 0) {
                    out.present = true;
                    out.is_intrusion = true;
                    out.in_contact_aureole = false;
                    out.in_batholith_aureole = false;
                    out.intrusive_rock_id = 1u; // Granitic batholith core
                    out.thermal_plume_mK = 22'000;
                } else if (dist_to_core_mm <= kBatholithAureoleMm) {
                    out.present = true;
                    out.is_intrusion = false;
                    out.in_contact_aureole = true;
                    out.in_batholith_aureole = true;
                    out.intrusive_rock_id = 1u;
                    out.thermal_plume_mK = static_cast<std::int32_t>(
                        (10'000LL * (kBatholithAureoleMm - dist_to_core_mm)) / kBatholithAureoleMm);
                }
            }
        }
    }

    // 2. Local 16^3-cell (1,048.576 m) Pluton Stocks & Radial Feeder Dikes (85 m contact aureole, §5.3)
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
                const std::int64_t dmx = floor_div(nbx, 1024LL);
                const std::int64_t dmy = floor_div(nby, 1024LL);
                const std::int64_t dmz = floor_div(nbz, 1024LL);
                const std::int64_t lbx = floor_mod(nbx, 1024LL);
                const std::int64_t lby = floor_mod(nby, 1024LL);
                const std::int64_t lbz = floor_mod(nbz, 1024LL);
                const std::int64_t gx_p = (pos.macro.x + dmx) * 1024LL + lbx;
                const std::int64_t gy_p = (pos.macro.y + dmy) * 1024LL + lby;
                const std::int64_t gz_p = (pos.macro.z + dmz) * 1024LL + lbz;
                const auto w0 = fast_geo_hash3(ctx.world_key, 0x504C5554u, gx_p, gy_p, gz_p, 0u);

                // ~55% of 1 km blocks contain a stock/dike complex
                if ((w0[0] % 100u) >= 55u) continue;
                const auto w1 = fast_geo_hash3(ctx.world_key, 0x504C5554u, gx_p, gy_p, gz_p, 1u);

                const std::int64_t cx = nbx * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[1] % 600'000u);
                const std::int64_t cy = nby * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[2] % 600'000u);
                const std::int64_t cz = nbz * kPlutonBlockMm + 220'000LL + static_cast<std::int64_t>(w0[3] % 600'000u);

                // Radii 120.420 m (§5.3)
                const std::int64_t rx = 120'000LL + static_cast<std::int64_t>(w1[0] % 300'001u);
                const std::int64_t ry = 120'000LL + static_cast<std::int64_t>(w1[1] % 300'001u);
                const std::int64_t rz = 120'000LL + static_cast<std::int64_t>(w1[2] % 300'001u);
                const std::uint8_t rock_id = ((w1[3] & 1u) == 0u) ? 1u : 7u; // Granite (1) or Basalt (7)

                const std::int64_t px = loc.x - cx;
                const std::int64_t py = loc.y - cy;
                const std::int64_t pz = loc.z - cz;

                // Normalized ellipsoidal distance in Q16.16 (bit-identical 64-bit fast path when |p| < 2^46)
                auto div_q16_fast = [](std::int64_t p, std::int64_t r) noexcept -> std::int64_t {
                    if (iabs64(p) < (1LL << 46)) {
                        return (p * 65536LL) / r;
                    }
                    return static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(p), 16), wide_from_i64(r)).lo);
                };
                const std::int64_t qx = div_q16_fast(px, rx);
                const std::int64_t qy = div_q16_fast(py, ry);
                const std::int64_t qz = div_q16_fast(pz, rz);
                const WideInt128 q_sum =
                    wide_add(wide_add(wide_mul_i64(qx, qx), wide_mul_i64(qy, qy)), wide_mul_i64(qz, qz));
                const std::int64_t norm_q16 = static_cast<std::int64_t>(
                    (q_sum.hi == 0) ? static_cast<std::uint64_t>(isqrt64(q_sum.lo)) : isqrt128(q_sum));
                const std::int64_t r_min = std::min({rx, ry, rz});
                const std::int64_t dist_mm = math::mul_q16(norm_q16 - math::kOneQ16, r_min);

                // Radial feeder dikes (1.3 dikes, thickness 1.8.6.0 m)
                bool hit_dike = false;
                std::int64_t dike_dist = dist_mm;
                const int num_dikes = 1 + static_cast<int>((w1[3] >> 8) % 3u);
                for (int dk = 0; dk < num_dikes; ++dk) {
                    const std::int64_t ang =
                        static_cast<std::int64_t>((w1[3] >> (12 + dk * 5)) & 31u) * (math::kPiQ16 / 32);
                    const std::int64_t nx_q16 = math::cos_q16(ang);
                    const std::int64_t nz_q16 = math::sin_q16(ang);
                    const std::int64_t plane_d = iabs64(math::mul_q16(px, nx_q16) + math::mul_q16(pz, nz_q16));
                    const std::int64_t half_th =
                        900LL + static_cast<std::int64_t>((w0[0] + static_cast<std::uint32_t>(dk) * 733u) %
                                                          2101u); // 0.9.3.0m half-thick
                    if (dist_mm < 220'000LL && plane_d <= half_th) {
                        hit_dike = true;
                        dike_dist = std::min(dike_dist, plane_d - half_th);
                    }
                }

                const std::int64_t eff_d = std::min(dist_mm, dike_dist);
                if (out.in_batholith_aureole && eff_d > kContactAureoleMm) continue;
                bool take = (eff_d < out.dist_to_contact_mm);
                StableId cand_id{};
                if (!take && eff_d == out.dist_to_contact_mm) {
                    cand_id =
                        derive_stable_id(ctx.world_key, "ISLWE/GEO/PLUTON-ID", encode_3xi64(gx_p, gy_p, gz_p), 0u);
                    take = !has_id_source || (cand_id < ensure_out_id());
                }
                if (take) {
                    out.present = true;
                    out.dist_to_contact_mm = eff_d;
                    id_is_batholith = false;
                    id_coord = MacroCoord{gx_p, gy_p, gz_p};
                    has_id_source = true;
                    out.intrusion_id = cand_id;
                    out.intrusive_rock_id = rock_id;
                    if (eff_d <= 0) {
                        out.is_intrusion = true;
                        out.is_dike = hit_dike && (dist_mm > 0);
                        out.in_contact_aureole = false;
                        out.in_batholith_aureole = false;
                        out.thermal_plume_mK = 18'000;
                    } else if (eff_d <= kContactAureoleMm) {
                        out.is_intrusion = false;
                        out.in_contact_aureole = true;
                        out.in_batholith_aureole = false;
                        out.thermal_plume_mK = std::max(
                            out.thermal_plume_mK,
                            static_cast<std::int32_t>((18'000LL * (kContactAureoleMm - eff_d)) / kContactAureoleMm));
                    }
                }
            }
        }
    }
    if (out.present) {
        (void)ensure_out_id();
    }
    return out;
}

FaultRecord sample_fault(const GeologyContext& ctx, const WorldPosition& pos) noexcept {
    FaultRecord out{};
    const Vec3Mm loc = local_pos_in_macro_mm(pos);
    const std::int64_t y_glob = global_y_mm(pos);

    const std::int64_t fx = floor_div(loc.x, kFaultGridMm);
    const std::int64_t fz = floor_div(loc.z, kFaultGridMm);

    // Search 7x7 macro-continuous dipping fault tiles anchored at kFaultRefYmm (-3.8 km).
    // Covers horizontal dip shift up to +/-6.3 km, so every dipping plane [48..78 deg] is
    // continuous across ALL 6 depth regimes [+3.2 km .. -10.8 km] and all tile/macro boundaries (AP3-B1).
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

                // 3D dipping plane normal: (snx * sin_dip, cos_dip, snz * sin_dip)
                const std::int64_t pnx = math::mul_q16(snx, sin_dip);
                const std::int64_t pny = cos_dip;
                const std::int64_t pnz = math::mul_q16(snz, sin_dip);

                const std::int64_t signed_d = math::mul_q16(loc.x - ox, pnx) +
                                              math::mul_q16(y_glob - kFaultRefYmm, pny) +
                                              math::mul_q16(loc.z - oz, pnz);
                const std::int64_t abs_d = iabs64(signed_d);
                bool take_fault = (abs_d < out.dist_to_fault_mm);
                StableId cand_fid{};
                if (!take_fault && out.present && abs_d == out.dist_to_fault_mm) {
                    const StableId best_fid = derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID",
                                                               encode_3xi64(best_gx, 0LL, best_gz), best_slot);
                    cand_fid =
                        derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID", encode_3xi64(gx_f, 0LL, gz_f), slot);
                    take_fault = (cand_fid < best_fid);
                }
                if (take_fault) {
                    out.present = true;
                    best_gx = gx_f;
                    best_gz = gz_f;
                    best_slot = slot;
                    out.fault_id = cand_fid;
                    out.strike_nx_q16 = snx;
                    out.strike_nz_q16 = snz;
                    out.dip_q16 = dip_q16;
                    out.slip_mm = 8'000LL + static_cast<std::int64_t>((w[3] >> 12) % 24'001u); // 8..32 m
                    out.damage_half_width_mm = std::max<std::int64_t>(1'500LL, (out.slip_mm * 8LL) / 100LL);
                    out.dist_to_fault_mm = abs_d;
                    out.hanging_wall = (signed_d > 0);
                    out.in_damage_zone = (abs_d <= out.damage_half_width_mm);
                    out.aperture_mm = out.in_damage_zone ? static_cast<std::int32_t>(80 + ((w[0] >> 16) % 260u)) : 0;
                    out.fracture_accepted = out.in_damage_zone && (out.aperture_mm > 120);
                }
            }
        }
    }
    if (out.present && out.fault_id.is_null()) {
        const auto scope = encode_3xi64(best_gx, 0LL, best_gz);
        out.fault_id = derive_stable_id(ctx.world_key, "ISLWE/GEO/FAULT-ID", scope, best_slot);
    }
    return out;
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
                                      const IntrusionSample& intr, const FaultRecord& fault) noexcept {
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

    // Unfault hanging wall by slip_mm along BOTH horizontal dip direction and vertical throw (§5.3, AP3-B2)
    Vec3Mm u_loc = local_pos_in_macro_mm(pos);
    std::int64_t y_unfaulted = y_global;
    if (fault.present && fault.hanging_wall) {
        const std::int64_t sin_dip = math::sin_q16(fault.dip_q16);
        const std::int64_t cos_dip = math::cos_q16(fault.dip_q16);
        const std::int64_t h_slip = math::mul_q16(fault.slip_mm, cos_dip);
        u_loc.x += math::mul_q16(h_slip, fault.strike_nx_q16);
        u_loc.z += math::mul_q16(h_slip, fault.strike_nz_q16);
        y_unfaulted -= math::mul_q16(fault.slip_mm, sin_dip);
    }

    // 3D folded stratigraphic elevation y_base(x,z) = y_prov + tilt + fold + fbm (amplitude 35..110 m, §5.3, ALG-02)
    // RNG Domain: "ISLWE/GEO/STRATA"; horizons compacted/ordered by GeologicAgeYears with strict bed thickness >= 512
    // mm.
    const std::int64_t tilt_mm = (u_loc.x / 18) + (u_loc.z / 24);
    const std::int64_t fold_phase = floor_div((u_loc.x * 3 + u_loc.z * 2) * 32LL, 1000LL);
    const std::int64_t fold_mm = math::mul_q16(math::sin_q16(fold_phase), 68'000LL);
    const std::int64_t fbm_q16 = strata_fbm_q16(ctx.world_key, Vec3Mm{u_loc.x, 0, u_loc.z}, 262'144LL, 3, 32'768LL);
    const std::int64_t fbm_mm = math::mul_q16(fbm_q16, 42'000LL);
    const std::int64_t strat_y = y_unfaulted - (prov.datum_y_mm + tilt_mm + fold_mm + fbm_mm);

    const std::int64_t age_ma =
        std::clamp<std::int64_t>(static_cast<std::int64_t>(prov.province_age_yr / 1'000'000ull), 50LL, 1'000LL);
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

std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx, const WorldPosition& pos, const RockUnit& rock,
                                          const IntrusionSample& intr) noexcept {
    // True 3D dipole sum over nearby magnetite skarn / peridotite bodies falling strictly as r^-3 (§5.3, AP3-B3)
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
                const std::int64_t gx_m = (pos.macro.x + dmx) * kMagBlocksPerMacro + floor_mod(nbx, kMagBlocksPerMacro);
                const std::int64_t gy_m = (pos.macro.y + dmy) * kMagBlocksPerMacro + floor_mod(nby, kMagBlocksPerMacro);
                const std::int64_t gz_m = (pos.macro.z + dmz) * kMagBlocksPerMacro + floor_mod(nbz, kMagBlocksPerMacro);
                const auto w = fast_geo_hash3(ctx.world_key, 0x4D414744u, gx_m, gy_m, gz_m, 0u);

                // ~22% of 131 m cells contain a localized magnetite skarn/peridotite lens
                const bool host_here =
                    (dx == 0 && dy == 0 && dz == 0) && (rock.magnetic_suscept || intr.in_contact_aureole);
                if (!host_here && (w[0] % 100u) >= 22u) continue;

                const Vec3Mm body_mm{nbx * kMagBlockMm + 16'000LL + static_cast<std::int64_t>(w[1] % 98'000u),
                                     nby * kMagBlockMm + 16'000LL + static_cast<std::int64_t>(w[2] % 98'000u),
                                     nbz * kMagBlockMm + 16'000LL + static_cast<std::int64_t>(w[3] % 98'000u)};
                const std::int64_t base_moment =
                    (rock.magnetic_suscept && host_here) ? 380'000'000LL : 160'000'000LL; // mdeg * m^3
                const std::int64_t moment = ((w[0] & 256u) != 0u) ? base_moment : -base_moment;
                sum_mdeg += eval_magnetic_dipole_mdeg(loc, body_mm, moment);
            }
        }
    }
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(sum_mdeg, -65'000LL, 65'000LL));
}

GeologySample sample_geology_with_macro(const GeologyContext& ctx, const WorldPosition& pos, const ProvinceSample& prov,
                                        const IntrusionSample& intr, const FaultRecord& fault,
                                        bool in_river_channel) noexcept {
    GeologySample g{};
    g.province = prov;
    const std::int64_t y_mm = global_y_mm(pos);
    g.regime = depth_regime_from_y_mm(y_mm);
    g.intrusion = intr;
    g.fault = fault;
    const StratumSample strat = sample_stratum_detailed(ctx, pos, g.province, g.intrusion, g.fault);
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

    const std::int64_t depth_m = std::max<std::int64_t>(0LL, -y_mm / 1000LL);
    g.temperature_mK =
        static_cast<std::int32_t>(static_cast<std::int64_t>(g.province.surface_datum_temp_mK) +
                                  depth_m * g.province.geothermal_grad_mK_per_m + g.intrusion.thermal_plume_mK);

    g.permeability_u16 = static_cast<std::int32_t>(std::min<std::int64_t>(
        65535LL, static_cast<std::int64_t>(ru.porosity_u16) * (g.fault.in_damage_zone ? 10LL : 1LL)));

    g.magnetic_deflection_mdeg = sample_magnetic_anomaly_mdeg(ctx, pos, ru, g.intrusion);
    g.piezo_active = ru.piezo_quartz && (g.fault.in_damage_zone || g.regime >= DepthRegime::CratonicRadiolytic);
    g.h2s_upwelling = (g.regime == DepthRegime::DeepPhreaticHypogene || g.regime == DepthRegime::AbyssalUltramafic ||
                       g.intrusion.thermal_plume_mK > 6000);
    g.ore = dispatch_ore(ctx, pos, g.regime, ru, g.intrusion, g.fault, in_river_channel);
    return g;
}

GeologySample sample_geology(const GeologyContext& ctx, const WorldPosition& pos, bool in_river_channel) noexcept {
    return sample_geology_with_macro(ctx, pos, sample_province(ctx, pos), sample_intrusion(ctx, pos),
                                     sample_fault(ctx, pos), in_river_channel);
}

} // namespace islwe::generation::geology
