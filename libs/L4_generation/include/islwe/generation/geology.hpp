#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/math/fixed_point.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace islwe::generation::geology {

enum class LithologyClass : std::uint8_t {
    CratonicShield = 0,
    CarbonateKarstBasin = 1,
    EvaporiteCoalRift = 2,
    VolcanicArc = 3,
    CryoGlacialShelf = 4,
};

struct PrincipalStressTensorQ16 {
    std::int32_t sigma_1_q16{65536}; // Major principal stress ratio (Q16.16, >= sigma_2)
    std::int32_t sigma_2_q16{49152}; // Intermediate principal stress ratio (Q16.16, >= sigma_3)
    std::int32_t sigma_3_q16{32768}; // Minor principal stress ratio (Q16.16)
    std::int32_t azimuth_q16{0};     // Principal horizontal stress azimuth [0, 2*pi) in Q16.16
};

struct GlacialIceConstants {
    std::int32_t density_kg_m3{917};
    std::int32_t ior_milli{1'310};                        // IOR 1.310 (§5.2)
    std::int64_t latent_heat_fusion_mJ_kg{334'000'000LL}; // 334 kJ/kg
    std::int32_t friction_mu_q16{5'243};                  // ~0.08 in Q16.16
    std::int32_t freezing_point_mK{273'150};              // 0.0 C
};

[[nodiscard]] constexpr GlacialIceConstants glacial_ice_constants() noexcept {
    return GlacialIceConstants{};
}

enum class DepthRegime : std::uint8_t {
    EpikarstVadose = 0,       // Y in [+200 m, -180 m]
    EpiphreaticKarstCoal = 1, // Y in (-180 m, -650 m]
    DeepPhreaticHypogene = 2, // Y in (-650 m, -1800 m]
    MesothermalSkarn = 3,     // Y in (-1800 m, -4000 m]
    CratonicRadiolytic = 4,   // Y in (-4000 m, -7500 m]
    AbyssalUltramafic = 5,    // Y < -7500 m
};

struct RockUnit {
    std::uint8_t id{};
    std::string_view logical_id;
    std::int32_t density_kg_m3{};
    std::int64_t mohs_q16{};
    std::int32_t sigma_ci_mpa{};
    std::int32_t base_gsi{};
    std::uint16_t porosity_u16{};
    std::uint16_t solubility_u16{};
    bool is_intrusion{false};
    bool piezo_quartz{false};
    bool soluble_for_karst{false};
    bool stratiform_host{false};
    bool fossil_bearing{false};
    bool sediment_host{false};
    bool magnetic_suscept{false};
    bool lava_tube_host{false};
    bool combustible_seam{false};
    bool h2_serpentinizing{false};
};

// All 12 canonical RockUnits (IDs 1.12) (§5.2)
[[nodiscard]] const std::array<RockUnit, 12>& rock_unit_catalog() noexcept;
[[nodiscard]] const RockUnit& rock_unit_by_id(std::uint8_t id) noexcept;
[[nodiscard]] DepthRegime depth_regime_from_y_mm(std::int64_t y_mm) noexcept;
[[nodiscard]] const char* depth_regime_name(DepthRegime r) noexcept;

struct GeologyContext {
    WorldKey world_key{};
    std::int32_t geothermal_bias_mK_per_m{0};
    std::uint16_t karst_solubility_scale_u16{32768};
    std::uint16_t ore_richness_u16{32768};
};

struct ProvinceNeighborEdge {
    ProvinceId neighbor_id{};
    MacroCoord neighbor_macro{};
    std::int64_t boundary_dist_mm{0};
    std::int64_t face_midpoint_dist_mm{0};
    std::uint8_t stencil_idx{0};
};

struct VoronoiCandidate {
    ProvinceId site_id{};
    MacroCoord macro{};
    Vec3Mm site_rel_mm{};
    WideInt128 dist_sq_mm{};
};

struct StratumLayerCandidate {
    std::uint16_t layer_rank{0};
    std::uint8_t unit_id{2};
    std::int32_t thickness_mm{24'000};
};

struct StratumSample {
    std::uint8_t rock_id{2};
    std::uint16_t layer_rank{0};
    std::int32_t thickness_mm{24'000};
};

struct ProvinceSample {
    static constexpr std::size_t kMaxProvinceNeighbors = 26u;

    ProvinceId id{};
    LithologyClass lithology{LithologyClass::CarbonateKarstBasin};
    DepthRegime dominant_crustal_regime{DepthRegime::EpiphreaticKarstCoal};
    std::uint8_t fabric_axis{0};
    std::int32_t geothermal_grad_mK_per_m{30};
    std::int32_t surface_datum_temp_mK{284'000}; // [263,150..286,150] mK (§5.1)
    PrincipalStressTensorQ16 stress{};
    GeologicAgeYears age{320'000'000LL};
    std::int64_t datum_y_mm{0}; // Per-province stratigraphic datum y_prov (§5.3, AP3-B2)
    std::array<ProvinceNeighborEdge, kMaxProvinceNeighbors> neighbor_edges{};
    std::uint8_t neighbor_edge_count{0};
};

struct IntrusionSample {
    StableId intrusion_id{};
    bool present{false};
    bool is_intrusion{false};
    bool in_contact_aureole{false};
    bool in_batholith_aureole{false}; // True inside 25 km macro batholith contact aureole (§5.3, AP3-A3)
    bool is_dike{false};
    std::uint8_t intrusive_rock_id{1}; // 1=Granite or 7=Basalt
    std::int64_t dist_to_contact_mm{1'000'000'000};
    std::int32_t thermal_plume_mK{0};
};

struct PlutonDikeDesc {
    std::int64_t nx_q16{65536};
    std::int64_t nz_q16{0};
    std::int64_t half_thickness_mm{1500};
};

struct PlutonBlockDescriptor {
    bool present{false};
    StableId intrusion_id{};
    std::uint8_t rock_id{1}; // 1=Granite, 7=Basalt
    Vec3Mm center_in_block_mm{};
    Vec3Mm radii_mm{};
    std::uint8_t dike_count{0};
    std::array<PlutonDikeDesc, 3u> dikes{};
};

struct IntrusionSampleSet {
    static constexpr std::size_t kMaxIntrusions = 8u;
    std::array<IntrusionSample, kMaxIntrusions> items{};
    std::size_t count{0u};

    [[nodiscard]] std::span<const IntrusionSample> span() const noexcept {
        return std::span<const IntrusionSample>(items.data(), count);
    }
    [[nodiscard]] IntrusionSample primary() const noexcept { return (count > 0u) ? items[0] : IntrusionSample{}; }
};

struct FaultRecord {
    bool present{false};
    StableId fault_id{};
    std::int64_t strike_nx_q16{65536};
    std::int64_t strike_nz_q16{0};
    std::int64_t dip_q16{75000};             // ~48.78 deg in radians Q16.16
    std::int64_t slip_mm{12000};             // [8000.32000]
    std::int64_t damage_half_width_mm{1500}; // max(1500, floor(0.08 * slip_mm))
    std::int64_t dist_to_fault_mm{1'000'000};
    std::int32_t aperture_mm{0};
    bool hanging_wall{false};
    bool in_damage_zone{false};
    bool fracture_accepted{false};
};

struct FaultRecordSet {
    static constexpr std::size_t kMaxFaults = 8u;
    std::array<FaultRecord, kMaxFaults> items{};
    std::size_t count{0u};

    [[nodiscard]] std::span<const FaultRecord> span() const noexcept {
        return std::span<const FaultRecord>(items.data(), count);
    }
    [[nodiscard]] FaultRecord primary() const noexcept { return (count > 0u) ? items[0] : FaultRecord{}; }
};

enum class OreModel : std::uint8_t {
    None = 0,
    HydrothermalVein = 1,
    ContactSkarn = 2,
    BeddedSulfide = 3,
    KarstPrecipitate = 4,
    PlacerHeavy = 5,
    CoalSeamMeasure = 6,
};

struct OreSample {
    bool present{false};
    OreModel model{OreModel::None};
    std::string_view logical_id{"mineral.none"};
    std::string_view assemblage{"none"}; // §5.3.1 per-model mineral assemblage (AP3-A9)
    std::int32_t grade_ppm{0};
    bool amd_reactive{false};
    bool emits_ch4{false};
    StableId source_id{};
    std::uint8_t model_precedence{0};
};

struct GeologySample {
    ProvinceSample province{};
    DepthRegime regime{DepthRegime::EpikarstVadose};
    IntrusionSample intrusion{};
    FaultRecord fault{};
    std::uint8_t rock_id{2};
    std::int32_t stratum_thickness_mm{24'000};
    std::uint16_t stratum_layer_rank{0};
    std::int32_t effective_gsi{68};
    std::int32_t temperature_mK{286000};
    std::int32_t permeability_u16{4096};
    std::int32_t magnetic_deflection_mdeg{0}; // [-65000.+65000] mdeg
    bool piezo_active{false};
    bool h2s_upwelling{false};
    OreSample ore{};
    std::uint8_t active_intrusion_count{0};
    std::uint8_t active_fault_count{0};
};

[[nodiscard]] std::size_t select_nearest_voronoi_site(std::span<const VoronoiCandidate> candidates) noexcept;
[[nodiscard]] Vec3Mm sample_province_site_local_mm(const GeologyContext& ctx, MacroCoord macro,
                                                   ProvinceId* site_id_out = nullptr) noexcept;
[[nodiscard]] ProvinceSample sample_province(const GeologyContext& ctx, const WorldPosition& pos);
[[nodiscard]] bool sample_macro_batholith(const GeologyContext& ctx, MacroCoord macro, Vec3Mm* center_in_macro_mm,
                                          std::int64_t* radius_mm) noexcept;
[[nodiscard]] PlutonBlockDescriptor sample_pluton_block(const GeologyContext& ctx, std::int64_t gx_p, std::int64_t gy_p,
                                                        std::int64_t gz_p) noexcept;
[[nodiscard]] IntrusionSampleSet sample_intrusions_multi(const GeologyContext& ctx, const WorldPosition& pos) noexcept;
[[nodiscard]] IntrusionSample sample_intrusion(const GeologyContext& ctx, const WorldPosition& pos) noexcept;
[[nodiscard]] FaultRecordSet sample_faults_multi(const GeologyContext& ctx, const WorldPosition& pos) noexcept;
[[nodiscard]] FaultRecord sample_fault(const GeologyContext& ctx, const WorldPosition& pos) noexcept;
[[nodiscard]] std::int64_t sample_strata_fbm_q16(const WorldKey& wk, MacroCoord macro, Vec3Mm local_mm) noexcept;
[[nodiscard]] StratumLayerCandidate select_stratum_layer(std::span<const StratumLayerCandidate> candidates) noexcept;
[[nodiscard]] StratumSample sample_stratum_detailed(const GeologyContext& ctx, const WorldPosition& pos,
                                                    const ProvinceSample& prov, const IntrusionSample& intr,
                                                    std::span<const FaultRecord> dip_faults) noexcept;
[[nodiscard]] StratumSample sample_stratum_detailed(const GeologyContext& ctx, const WorldPosition& pos,
                                                    const ProvinceSample& prov, const IntrusionSample& intr,
                                                    const FaultRecord& fault) noexcept;
[[nodiscard]] std::uint8_t sample_stratum(const GeologyContext& ctx, const WorldPosition& pos,
                                          const ProvinceSample& prov, const IntrusionSample& intr,
                                          const FaultRecord& fault) noexcept;
[[nodiscard]] OreSample dispatch_ore_multi(const GeologyContext& ctx, const WorldPosition& pos, DepthRegime regime,
                                           const RockUnit& rock, std::span<const IntrusionSample> plutons,
                                           std::span<const FaultRecord> faults, bool in_river_channel = false) noexcept;
[[nodiscard]] OreSample dispatch_ore(const GeologyContext& ctx, const WorldPosition& pos, DepthRegime regime,
                                     const RockUnit& rock, const IntrusionSample& intr, const FaultRecord& fault,
                                     bool in_river_channel = false) noexcept;
[[nodiscard]] std::int64_t eval_magnetic_dipole_mdeg(Vec3Mm query_mm, Vec3Mm body_mm,
                                                     std::int64_t moment_mdeg_m3) noexcept;
[[nodiscard]] std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx, const WorldPosition& pos,
                                                        const ProvinceSample& prov, const RockUnit& rock,
                                                        const IntrusionSample& intr) noexcept;
[[nodiscard]] std::int32_t sample_magnetic_anomaly_mdeg(const GeologyContext& ctx, const WorldPosition& pos,
                                                        const RockUnit& rock, const IntrusionSample& intr);
[[nodiscard]] GeologySample sample_geology_with_macro(const GeologyContext& ctx, const WorldPosition& pos,
                                                      const ProvinceSample& prov,
                                                      std::span<const IntrusionSample> plutons,
                                                      std::span<const FaultRecord> faults,
                                                      bool in_river_channel = false) noexcept;
[[nodiscard]] GeologySample sample_geology_with_macro(const GeologyContext& ctx, const WorldPosition& pos,
                                                      const ProvinceSample& prov, const IntrusionSample& intr,
                                                      const FaultRecord& fault, bool in_river_channel = false) noexcept;
[[nodiscard]] GeologySample sample_geology(const GeologyContext& ctx, const WorldPosition& pos,
                                           bool in_river_channel = false);

} // namespace islwe::generation::geology
