#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/world/channels.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace islwe::generation::speleogenesis {

enum class CaveProcess : std::uint8_t {
    VadoseKarst = 0,
    EpiphreaticKeyhole = 1,
    PhreaticConduit = 2,
    HypogeneSulfuric = 3,
    EvaporiteGeode = 4,
    TectonicFissure = 5,
    LavaTube = 6,
    TalusCollapse = 7,
    IceCave = 8,
};

struct CaveSample {
    CaveProcess process{CaveProcess::VadoseKarst};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    const char* component_id{"ALG-CAVE-VADOSE-v3"};
    std::int64_t water_table_y_mm{-18'000};
    std::int64_t dy_water_mm{18'000};
    std::int32_t suggested_radius_mm{3200};
    bool is_megachamber{false};
    bool causal_cave_present{true}; // False in intact non-soluble un-faulted rock (AP3-B7)
    geology::PrincipalStressTensorQ16 stress{};
};

// Continuous Q16.16 piezometric water-table elevation W(x, z) in mm (§6.1)
[[nodiscard]] std::int64_t sample_water_table_y_mm(const geology::GeologyContext& ctx,
                                                   const WorldPosition& pos) noexcept;

// Computes joint/fracture alignment penalty from province PrincipalStressTensorQ16 (§5.1, §6.1.1)
[[nodiscard]] std::int64_t compute_stress_joint_penalty_q16(const geology::PrincipalStressTensorQ16& stress,
                                                            std::int64_t dx_mm, std::int64_t dz_mm) noexcept;

// Causal 9-process speleogenesis dispatcher ALG-CAVE-DISPATCH-v3 (§6.1)
[[nodiscard]] CaveSample sample_cave(const geology::GeologyContext& ctx, const WorldPosition& pos,
                                     const geology::GeologySample& geo) noexcept;

// Mathematically Proven Single-Component Z^3 Spanning Portal Lattice (§6.2)
// Exact verbatim function guaranteeing 100% reachability in Z^3 and on every horizontal plane cy in Z.
[[nodiscard]] constexpr bool is_forced_spanning_portal_3d(std::int64_t ix, std::int64_t iy, std::int64_t iz,
                                                          int axis) noexcept {
    const std::int64_t y_par = floor_mod(iy, 2LL);
    if (axis == 0) { // X-face between lx = ix - 1 and ix on plane iy
        if (iy == 0 && iz == 0 && (ix == 0 || ix == 1)) return true;
        const std::int64_t lx = ix - 1;
        const std::int64_t u = (lx - iz) + y_par;
        if (floor_mod(u, 2LL) == 0) return true;
        const std::int64_t m = floor_div(u, 2LL);
        return floor_mod(lx + iz + 2LL * m + iy, 4LL) == 1;
    }
    if (axis == 2) { // Z-face between tz = iz - 1 and iz on plane iy
        if (iy == 0 && ix == 0 && (iz == 0 || iz == 1)) return true;
        const std::int64_t tz = iz - 1;
        const std::int64_t u = (ix - tz) + y_par;
        if (floor_mod(u, 2LL) != 0) return true;
        const std::int64_t m = floor_div(u, 2LL);
        return floor_mod(ix + tz + 2LL * m + 3LL * iy, 8LL) == 2;
    }
    if (axis == 1) { // Y-face (vertical vadose shaft / stair / winze) between by = iy - 1 and iy
        if (ix == 0 && iz == 0 && (iy == 0 || iy == 1)) return true;
        const std::int64_t by = iy - 1;
        return (floor_mod(ix + 2LL * by, 4LL) == 0) && (floor_mod(iz + 3LL * by, 4LL) == 0);
    }
    return false;
}

struct SharedPortal3D {
    bool open{false};
    bool forced_spanning{false};
    int axis{0};                      // 0=X, 1=Y, 2=Z
    std::int32_t offset_u_mm{16'384}; // Position along face tangent U in [4096.28672]
    std::int32_t offset_v_mm{16'384}; // Position along face tangent V in [4096.28672]
    std::int32_t radius_mm{3200};
};

// Purely boundary-keyed shared portal evaluation (zero inter-chunk communication) (§6.2)
[[nodiscard]] SharedPortal3D compute_shared_portal_3d(const WorldKey& world_key, std::int64_t ix, std::int64_t iy,
                                                      std::int64_t iz, int axis) noexcept;

// 3D CaveSkeleton Weaving & Capability Graphs (§6.2)
struct CaveNode {
    std::uint32_t index{0};
    Vec3Mm pos_mm{};
    std::int32_t radius_mm{3000};
    bool is_junction{false};
    bool is_vertical_shaft{false};
};

inline constexpr std::int32_t kMaxJumpableChasmMm = 3'200;

struct CaveEdge {
    std::uint32_t from{0};
    std::uint32_t to{0};
    std::vector<Vec3Mm> control_points;
    std::int32_t radius_mm{2400};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    std::uint16_t capability_mask{0}; // TraversalCapability bits: G_walk, G_traverse, G_fluid, Minecart, Hoist
    bool grade_separated_overpass{false};
    bool is_jumpable_chasm{false};
    std::int32_t chasm_gap_mm{0};
};

struct CaveSkeleton {
    ChunkCoord3D chunk{};
    std::vector<CaveNode> nodes;
    std::vector<CaveEdge> edges;
    std::size_t g_walk_edges{0};
    std::size_t g_traverse_edges{0};
    std::size_t g_fluid_edges{0};
    std::size_t jumpable_chasm_edges{0};
};

struct BoundaryContract;

[[nodiscard]] CaveSkeleton generate_cave_skeleton(const WorldKey& world_key, ChunkCoord3D chunk,
                                                  const CaveSample& cave_sample);

// Verbatim VerticalMorphologyProfile (§6.2.2)
struct VerticalMorphologyProfile {
    std::uint32_t profile_id{2u};
    std::int32_t v_z_min_q16{16'384};
    std::int32_t v_z_max_q16{39'322};
    std::int32_t r_overlap_min_q16{6'554};
    std::int32_t r_vcycle_min_q16{6'554};
    std::uint16_t stacked_route_prob_u16{18'350};
    std::uint16_t non_intersecting_cross_u16{14'418};
    std::uint16_t reascending_prob_u16{13'107};
    std::int32_t shaft_freq_per_km_q16{104'858};
    std::uint16_t chimney_pit_ramp_weights_u16[3]{21'845, 21'845, 21'846};
    std::int32_t chamber_aspect_min_q16{22'938};
    std::int32_t chamber_aspect_max_q16{98'304};
    std::int32_t min_septum_mm{2'400};
    std::int32_t layer_correlation_q16{0};
    bool local_planar_allowed{false};
};

inline constexpr std::uint16_t kMaxProfileRetries = 4u;

struct VerticalMorphologyMetrics {
    std::int32_t verticality_ratio_q16{0};
    std::int32_t stacked_overlap_ratio_q16{0};
    std::int32_t vertical_cycle_ratio_q16{0};
    std::int32_t shaft_freq_per_km_q16{0};
    std::int32_t chamber_aspect_q16{0};
    std::int32_t max_vertical_span_mm{0};
    std::uint16_t distinct_vertical_bands{0};
    std::size_t chimney_count{0};
    std::size_t pit_count{0};
    std::size_t ramp_count{0};
    bool passes_profile{false};
};

[[nodiscard]] const VerticalMorphologyProfile& canonical_vertical_profile(std::uint32_t profile_id) noexcept;
[[nodiscard]] VerticalMorphologyProfile
clamp_profile_to_archetype_floors(const VerticalMorphologyProfile& candidate) noexcept;
[[nodiscard]] VerticalMorphologyMetrics evaluate_vertical_morphology(const CaveSkeleton& sk,
                                                                     const VerticalMorphologyProfile& profile);
[[nodiscard]] Result<CaveSkeleton>
generate_cave_skeleton_with_profile(const WorldKey& world_key, ChunkCoord3D chunk, const CaveSample& cave_sample,
                                    const VerticalMorphologyProfile& profile,
                                    std::uint16_t max_retries = kMaxProfileRetries,
                                    const BoundaryContract* boundary_contract = nullptr);

// Common-Parent N-Way Encounter Resolver (ALG-ENCOUNTER-NWAY-v3, §6.2)
enum class EncounterDisposition : std::uint8_t {
    Intersect = 0,
    GradeSeparate = 1,
    Reroute = 2,
    ReserveForHistoricalBreach = 3,
};

enum class PassageFeatureKind : std::uint8_t {
    Cave = 0,
    River = 1,
    Mine = 2,
    Dungeon = 3,
    Road = 4,
};

struct PassageFeature3D {
    std::uint64_t feature_id{0};
    std::uint32_t local_ordinal{0};
    Vec3Mm p0_mm{};
    Vec3Mm p1_mm{};
    std::int32_t radius_mm{2'400};
    bool hard_lock{false};
    bool hydro_committed{false};
    std::uint8_t res_priority{0};
    std::uint64_t history_age{0};
    bool allows_intersection{false};
    bool historical_breach_candidate{false};
    std::int32_t rock_gsi{70};
    StableId stable_feature_id{};
    PassageFeatureKind kind{PassageFeatureKind::Cave};
    std::uint32_t node_a{0xFFFFFFFFu};
    std::uint32_t node_b{0xFFFFFFFFu};
    std::array<Vec3Mm, 4> spline_cps{};
    bool has_spline{false};
};

struct EncounterResolution {
    std::uint64_t winner_feature_id{0};
    std::uint64_t loser_feature_id{0};
    EncounterDisposition disposition{EncounterDisposition::GradeSeparate};
    std::int64_t initial_clearance_mm{0};
    std::int64_t required_septum_mm{2'400};
    std::int64_t resolved_clearance_mm{0};
    Vec3Mm applied_offset_mm{};
    StableId winner_stable_id{};
    StableId loser_stable_id{};
    PassageFeatureKind winner_kind{PassageFeatureKind::Cave};
    PassageFeatureKind loser_kind{PassageFeatureKind::Cave};
    Vec3Mm encounter_pos_mm{};
};

struct NWayEncounterResult {
    std::vector<PassageFeature3D> resolved_features;
    std::vector<EncounterResolution> resolutions;
    bool converged{true};
    std::uint32_t passes_used{0};
};

[[nodiscard]] std::int64_t compute_required_septum_mm(std::int32_t voxel_mm, std::int32_t min_gsi,
                                                      std::int32_t hydraulic_head_m) noexcept;

[[nodiscard]] NWayEncounterResult
resolve_nway_encounters(const WorldKey& world_key, std::vector<PassageFeature3D> features, const AabbMm& envelope_mm,
                        const VerticalMorphologyProfile& profile, std::int32_t voxel_mm = 128,
                        std::int32_t hydraulic_head_m = 0, std::uint32_t max_passes = 8u,
                        std::uint32_t retry_ordinal = 0u);

[[nodiscard]] NWayEncounterResult resolve_nway_encounters(std::vector<PassageFeature3D> features,
                                                          std::int32_t voxel_mm = 128,
                                                          std::int32_t hydraulic_head_m = 0,
                                                          std::uint32_t max_passes = 8u);

// Canonical Region->Chunk Bridson 3D Poisson & Conduit Dispatch (§6.1, §16.6 ALG-CAVE-DISPATCH-v3)
inline constexpr std::int64_t kDistrictExtentMm = 524'288LL;        // 2^19 mm (16 chunks per axis)
inline constexpr std::int64_t kRegionExtentMm = 4'194'304LL;        // 2^22 mm (128 chunks per axis = 4.194304 km)
inline constexpr std::int64_t kChunksPerRegionAxis = 128LL;         // kRegionExtentMm / kChunkExtentMm
inline constexpr std::int64_t kRegionalPoissonRMinMm = 1'048'576LL; // 2^20 mm (kRegionExtentMm / 4)
inline constexpr std::int64_t kRegionalPoissonCellMm = (kRegionalPoissonRMinMm * 37'837LL) / 65'536LL; // r / sqrt(3)
inline constexpr std::int64_t kRegionalPoissonHaloMm = 2LL * kRegionalPoissonRMinMm;
inline constexpr std::uint32_t kRegionalBridsonK = 30u;

struct CaveDispatchCandidate {
    std::uint8_t process_priority{0};
    std::int64_t f_cost_q16{0};
    std::int64_t g_cost_q16{0};
    std::uint32_t dst_node_id{0};
};

void sort_cave_dispatch_candidates(std::vector<CaveDispatchCandidate>& candidates);

struct ConduitCostInputs {
    std::int64_t length_mm{1};
    std::int64_t dy_mm{0}; // Positive = uphill (dst.y - src.y)
    std::int64_t solubility_u16{32'768};
    std::int64_t permeability_u16{32'768};
    std::int64_t joint_misalign_q16{8'192};
    bool aquiclude_barrier{false};
};

[[nodiscard]] std::int64_t compute_regional_conduit_cost_q16(const ConduitCostInputs& in) noexcept;
[[nodiscard]] std::int32_t size_conduit_radius_mm(std::int64_t flow_q_mL_s) noexcept;

struct RegionCoord {
    std::int64_t x{}, y{}, z{};
    friend constexpr bool operator==(RegionCoord, RegionCoord) noexcept = default;
    friend constexpr auto operator<=>(RegionCoord, RegionCoord) noexcept = default;
};

struct BridsonSampleResult {
    std::vector<Vec3Mm> core_pts;
    std::vector<Vec3Mm> halo_pts;
    std::uint8_t halo_face_coverage_mask{0u}; // bits 0..5: -X, +X, -Y, +Y, -Z, +Z halo slabs
    bool exhausted_active_list{false};
};

[[nodiscard]] BridsonSampleResult sample_regional_bridson_3d(const WorldKey& world_key, RegionCoord region,
                                                             const VerticalMorphologyProfile& profile,
                                                             std::uint16_t retry_idx = 0u,
                                                             std::uint32_t k_attempts = kRegionalBridsonK);

struct MegaCavernDescriptor {
    StableId id{};
    WorldPosition center{};
    std::int64_t span_x_mm{600'000};
    std::int64_t span_z_mm{600'000};
    std::int64_t vault_height_mm{120'000};
    std::int64_t ceiling_overburden_mm{60'000};
    bool has_internal_watershed{true};
    std::int64_t lake_level_mm{0};
    std::int32_t waterfall_drop_mm{0};
    std::int32_t arch_safety_factor_q16{98'304}; // >= 1.50
    std::int32_t arch_support_envelope_mm{4'500};
    Vec3Mm waterfall_origin_mm{};
    std::int32_t watershed_discharge_mL_s{25'000};
    std::int64_t mist_layer_top_y_mm{0};
    std::uint16_t mist_density_u16{18'000};
};

struct RegionalCaveNode {
    std::uint32_t id{0};
    WorldPosition pos{};
    Vec3Mm region_local_mm{};
    CaveProcess process{CaveProcess::VadoseKarst};
    std::int32_t radius_mm{3'200};
    std::int64_t head_mm{0};
    std::int64_t flow_q_mL_s{0};
    bool is_infiltration_source{false};
    bool is_spring_or_sump{false};
    std::uint8_t vertical_band{0};
    std::uint8_t rock_id{2};
    bool is_halo_anchor{false};
    bool is_landmark{false};
};

struct RegionalCaveEdge {
    std::uint32_t a{0};
    std::uint32_t b{0};
    CaveProcess process{CaveProcess::VadoseKarst};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    std::int32_t radius_mm{2'800};
    std::int64_t edge_cost_q16{0};
    std::int64_t flow_q_mL_s{0};
    std::uint16_t required_capabilities{0};
    bool is_drainage_trunk{false};
    bool semantic_connected{true};
    bool geometric_open{true};
    std::uint64_t feature_id{0};
    Vec3Mm resolved_p0_mm{};
    Vec3Mm resolved_p1_mm{};
    std::array<Vec3Mm, 4> resolved_cps{};
    bool has_resolved_spline{false};
    PassageFeatureKind kind{PassageFeatureKind::Cave};
    StableId stable_feature_id{};
};

struct NegativeSpaceMetrics {
    std::int32_t void_volume_fraction_q16{0};
    std::int32_t traversable_network_density_q16{0};
    std::int32_t landmark_content_density_q16{0};
};

struct FlowBoundaryContract {
    std::int64_t water_flow_mL_s{0};
    std::int64_t air_flow_mL_s{0};
    std::int32_t draft_velocity_mm_s{0};
};

struct BoundaryPortal {
    WorldPosition center{};
    Vec3Mm tangent_q16{65536, 0, 0};
    Vec3Mm up_q16{0, 65536, 0};
    geometry::PassageProfile profile{geometry::PassageProfile::Canyon};
    std::int32_t radius_mm{2'800};
    std::uint16_t required_capabilities{0};
    std::int64_t flow_q_mL_s{0};
    FlowBoundaryContract flow_contract{};
    std::uint8_t rock_id{2};
    std::uint64_t source_feature_id{0};
    bool is_encounter_junction{false};
};

struct BoundaryContract {
    RegionCoord parent_region{};
    ChunkCoord3D child_chunk{};
    std::vector<BoundaryPortal> portals;
    std::vector<EncounterResolution> encounters;
};

struct RegionCaveNetwork {
    RegionCoord region{};
    std::uint32_t profile_id{2u};
    std::vector<RegionalCaveNode> nodes;
    std::vector<RegionalCaveEdge> edges;
    std::vector<MegaCavernDescriptor> mega_caverns;
    std::vector<EncounterResolution> encounter_resolutions;
    bool encounters_converged{true};
    NegativeSpaceMetrics pacing{};
    VerticalMorphologyMetrics morphology{};
    std::array<BoundaryPortal, 6> region_face_portals{}; // -X, +X, -Y, +Y, -Z, +Z Region-scale spanning portals
    std::int64_t bridson_r_min_mm{kRegionalPoissonRMinMm};
    std::int64_t bridson_cell_mm{kRegionalPoissonCellMm};
    std::int64_t bridson_halo_mm{kRegionalPoissonHaloMm};
    std::uint32_t bridson_k_attempts{kRegionalBridsonK};
    bool bridson_exhausted_active_list{false};
    std::uint8_t halo_face_coverage_mask{0u};
    std::size_t halo_anchor_count{0};
    std::size_t delaunay_tet_count{0};
    std::uint16_t retries_used{0};
};

struct DistrictCaveNetwork {
    DistrictCoord3D district{};
    RegionCoord parent_region{};
    std::uint32_t profile_id{2u};
    std::vector<BoundaryPortal> incoming_portals;
    std::vector<RegionalCaveNode> nodes;
    std::vector<RegionalCaveEdge> edges;
    std::vector<EncounterResolution> encounter_resolutions;
    bool encounters_converged{true};
};

struct ConnectivityGraphView {
    std::size_t node_count{0};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> edges;
};

// Region-scale (4.194 km lattice) shared portal evaluation on Region boundary faces (§6.2)
[[nodiscard]] SharedPortal3D compute_region_face_portal_3d(const WorldKey& world_key, RegionCoord region,
                                                           int axis) noexcept;

[[nodiscard]] Result<RegionCaveNetwork> generate_regional_cave_network(
    const geology::GeologyContext& geo_ctx, RegionCoord region, std::uint32_t vertical_profile_id = 2u,
    const VerticalMorphologyProfile* profile_override = nullptr, std::uint16_t max_retries = kMaxProfileRetries,
    const std::vector<PassageFeature3D>* extra_features = nullptr);
[[nodiscard]] DistrictCaveNetwork synthesize_district_network(const WorldKey& world_key, const RegionCaveNetwork& net,
                                                              DistrictCoord3D district);
[[nodiscard]] BoundaryContract slice_boundary_contract(const RegionCaveNetwork& net, ChunkCoord3D child_chunk);
[[nodiscard]] BoundaryContract slice_boundary_contract(const DistrictCaveNetwork& dist_net, ChunkCoord3D child_chunk);
[[nodiscard]] ConnectivityGraphView extract_semantic_graph_gamma_s(const RegionCaveNetwork& net);
[[nodiscard]] ConnectivityGraphView extract_geometric_graph_gamma_g(const RegionCaveNetwork& net);
[[nodiscard]] ConnectivityGraphView extract_nav_graph_gamma_n(const RegionCaveNetwork& net,
                                                              std::uint16_t agent_capability_mask);

// Eight-Class Grounded Speleothem Mineralogy (§6.3)
enum class SpeleothemClass : std::uint8_t {
    Stalactite = 0,
    Stalagmite = 1,
    CalciteColumn = 2,
    CeilingDrapery = 3,
    FlowstoneCascade = 4,
    RimstoneDam = 5,
    Helictite = 6,
    SeleniteMegacrystal = 7,
};

struct SpeleothemInstance {
    SpeleothemClass kind{SpeleothemClass::Stalactite};
    Vec3Mm anchor_mm{};
    Vec3Mm tip_mm{};
    Vec3Mm far_socket_mm{};
    std::int32_t base_radius_mm{260};
    std::int32_t root_burial_mm{
        0}; // +1450 ceiling / -650 floor / +450 drapery / -350 rimstone / +250 helictite / 1100 selenite
    std::int32_t far_burial_mm{0};
    bool dual_socket_grounded{false};
    bool is_glacial_ice{false};
    std::uint16_t mat_id{7};
    bool emits_drips{false};
    std::int32_t structural_support_mm{0};   // Joined columns contribute roof support S_k to Rho.
    Vec3Mm surface_normal_q16{0, -65536, 0}; // Outward host-rock surface unit normal into void (Q16.16)
    std::int32_t accumulated_mass_g{0};      // Hydrological integral dm/dt = A k max(S_sat - 1, 0) (§6.3)
    std::int32_t surface_slope_deg{0};       // Host ceiling/floor slope inclination from horizontal [0..90]
    bool impounds_rimstone_pool{false};      // True when RimstoneDam impounds a gentle stream micro-pool
};

struct SpeleothemGrowthContext {
    std::int32_t saturation_ratio_q16{98'304}; // S_sat in Q16.16 (<= 65,536 = dry / undersaturated)
    std::int32_t kinetic_rate_q16{13'107};     // Mineral precipitation / accretion kinetic constant k (Q16.16)
    std::int32_t hydrological_age_kyr{12};     // Integration duration over regional hydrological history (kyr)
    std::int32_t temperature_mK{284'150};      // Ambient cavern air temperature (mK); < 273,150 enables freeze-drip
    std::int32_t draft_speed_mm_s{250};        // Air draft speed in mm/s; <= 450 enables low-draft helictites/hoarfrost
    bool has_gentle_stream{true};              // Active shallow stream bed supporting RimstoneDam micro-weirs
    std::int32_t walk_clearance_mm{1'600};     // Lateral clearance around primary Walk corridor centerlines
    std::vector<std::pair<Vec3Mm, Vec3Mm>> walk_corridor_segments_mm{}; // Primary Walk centerlines in global mm
};

// Deterministic fixed-point integral of dm/dt = A * k * max(S_sat - 1, 0) (or IceCave freeze-drip accretion) (§6.3)
[[nodiscard]] std::int32_t integrate_speleothem_mass_g(std::int32_t cross_section_area_cm2,
                                                       std::int32_t kinetic_rate_q16, std::int32_t saturation_ratio_q16,
                                                       std::int32_t hydrological_age_kyr, bool ice_freeze_drip,
                                                       std::int32_t temperature_mK) noexcept;

using SpeleothemSdfRawFn = std::int64_t (*)(void* ctx, Vec3Mm global_mm);

// Generates grounded speleothems by ray-marching + bisection to D = 0 and verifying solid overburden (§6.3)
[[nodiscard]] std::vector<SpeleothemInstance>
generate_speleothems(const WorldKey& world_key, ChunkCoord3D chunk, Vec3Mm chunk_origin_mm,
                     const CaveSample& cave_sample, const std::function<std::int64_t(Vec3Mm global_mm)>& sdf_mm_fn,
                     const SpeleothemGrowthContext* growth_ctx = nullptr);

[[nodiscard]] std::vector<SpeleothemInstance> generate_speleothems(const WorldKey& world_key, ChunkCoord3D chunk,
                                                                   Vec3Mm chunk_origin_mm,
                                                                   const CaveSample& cave_sample,
                                                                   SpeleothemSdfRawFn sdf_mm_fn, void* sdf_ctx,
                                                                   const SpeleothemGrowthContext* growth_ctx = nullptr);

} // namespace islwe::generation::speleogenesis
