#pragma once

#include "islwe/config/config.hpp"
#include "islwe/core/apart.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/core/utf8_json.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/world/flux_ledger.hpp"
#include "islwe/world/population.hpp"
#include "islwe/world/step_lists.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace islwe::world {

// Channel state durability class (§4.1, §16.1.3)
enum class StateClass : std::uint8_t {
    Authoritative = 0,
    Irreversible = 1,
    Derivable = 2,
    Reconstructible = 3,
    Presentation = 4,
};

struct ChannelDescriptor {
    std::uint8_t index{};
    std::string_view symbol;
    std::string_view member_name;
    StateClass state_class{StateClass::Authoritative};
    DeterminismClass determinism{DeterminismClass::AuthoritativeBitStable};
};

// Verbatim 23-channel single-owner table (§4.1)
inline constexpr std::array<ChannelDescriptor, 23> kChannelRegistry = {{
    {1u, "Omega", "context", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {2u, "Gcal", "geology", StateClass::Reconstructible, DeterminismClass::AuthoritativeSemantic},
    {3u, "Gamma", "topology", StateClass::Reconstructible, DeterminismClass::AuthoritativeSemantic},
    {4u, "A", "anchors", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {5u, "H", "locks", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {6u, "Hcal", "hydro_atmo", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {7u, "V", "volumes", StateClass::Reconstructible, DeterminismClass::DerivedCache},
    {8u, "Dcal", "deltas", StateClass::Irreversible, DeterminismClass::AuthoritativeBitStable},
    {9u, "Phi", "fields", StateClass::Derivable, DeterminismClass::DerivedCache},
    {10u, "Rho", "mechanics", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {11u, "Theta", "history", StateClass::Irreversible, DeterminismClass::AuthoritativeBitStable},
    {12u, "Kappa", "knowledge", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {13u, "Lambda", "ecology", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {14u, "Xi", "economy", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {15u, "Sigma", "society", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {16u, "Rcal", "realization", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {17u, "E", "entities", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
    {18u, "L", "fidelity", StateClass::Derivable, DeterminismClass::DerivedCache},
    {19u, "N", "navigation", StateClass::Derivable, DeterminismClass::DerivedCache},
    {20u, "S", "style", StateClass::Derivable, DeterminismClass::DerivedCache},
    {21u, "M", "materials", StateClass::Derivable, DeterminismClass::DerivedCache},
    {22u, "Psi", "acoustics", StateClass::Derivable, DeterminismClass::DerivedCache},
    {23u, "T", "temporal", StateClass::Authoritative, DeterminismClass::AuthoritativeBitStable},
}};

// Immutable tick snapshot header (§4.2)
struct WorldSnapshotHeader {
    std::uint64_t world_rev{0};
    std::uint64_t geom_rev{0};
    std::uint64_t phys_epoch{0};
    std::uint64_t env_epoch{0};
    WorldTime tick{};

    friend constexpr bool operator==(const WorldSnapshotHeader&, const WorldSnapshotHeader&) noexcept = default;
};

// 1. Omega — Global World Context (Authoritative)
struct OmegaChannel {
    WorldId world_id{};
    BranchId branch_id{};
    Seed128 master_seed{};
    WorldKey world_key{};
    config::RuleStack rules{};
    WorldTime now{};
    GeologicAgeYears genesis_age{200};
    WorldSnapshotHeader snapshot{};
};

// 2. Gcal — Geology & Crust Cache (Reconstructible)
struct GeologySummaryEntry {
    ChunkCoord3D chunk{};
    std::uint8_t primary_rock_id{2};
    std::uint8_t depth_regime{0};
    bool has_intrusion{false};
    bool has_fault{false};
    bool has_ore{false};
    std::int32_t mag_deflection_mdeg{0};
    std::uint8_t dominant_crustal_regime{0};
    std::uint8_t province_neighbor_count{0};
    std::int64_t nearest_province_boundary_mm{0};
    std::int32_t stratum_thickness_mm{24'000};
    std::uint16_t stratum_layer_rank{0};
};
struct GeologyChannel {
    std::map<ChunkCoord3D, GeologySummaryEntry> chunk_cache;
};

// 3. Phi — Implicit Fields (Derivable)
struct ChunkSdfLayers {
    ChunkCoord3D chunk{};
    std::uint32_t geology_root{geometry::SdfGraph::kInvalidNode};
    std::uint32_t natural_void_root{geometry::SdfGraph::kInvalidNode};
    std::uint32_t constructed_void_root{geometry::SdfGraph::kInvalidNode};
    std::int64_t water_surface_y_mm{-12000};
};
struct ImplicitFieldsChannel {
    std::map<ChunkCoord3D, ChunkSdfLayers> chunks;
};

// 4. Gamma — Topology Graphs (Reconstructible)
enum class TraversalCapability : std::uint16_t {
    Walk = 1u << 0,
    Crawl = 1u << 1,
    Climb = 1u << 2,
    Swim = 1u << 3,
    Dive = 1u << 4,
    Fluid = 1u << 5,
    Fly = 1u << 6,
    Minecart = 1u << 7,
    Hoist = 1u << 8,
};

struct TopologyNode {
    StableId id{};
    ChunkCoord3D chunk{};
    Vec3Mm pos_mm{};
    std::int32_t radius_mm{2400};
    std::uint8_t kind{0}; // 0=chamber, 1=portal, 2=shaft, 3=junction
    bool joined{false};   // The chunk has joined the world, so its passages are known
};

struct TopologyEdge {
    std::uint32_t from{0};
    std::uint32_t to{0};
    std::int32_t length_mm{0};
    std::int32_t min_width_mm{2000};
    std::int32_t min_height_mm{2400};
    std::uint16_t capabilities{0}; // bitmask of TraversalCapability
    bool blocked{false};
    bool has_door{false};
    bool door_open{true};
    bool realized{false}; // An open passage between two chunks (Gamma_G), not only an intended route (Gamma_S)
};

struct TopologyChannel {
    std::vector<TopologyNode> nodes;
    std::vector<TopologyEdge> edges;
};

// 5. Hcal — Hydrology, Surge & 3-Zone Gas Stratification (Authoritative)
enum class GasSpecies : std::uint8_t {
    N2 = 0,
    O2 = 1,
    CO2 = 2,
    CH4 = 3,
    CO = 4,
    H2S = 5,
    H2O_vapor = 6,
    Radon_Spores = 7,
    Count = 8,
};

enum class HydraulicEdgeModelId : std::uint8_t {
    FreeSurfaceWeir = 0,
    SubmergedOrifice = 1,
    PressurizedPipe = 2,
    SluiceGate = 3,
    DarcySeepage = 4,
};

struct HydroChamberNode {
    StableId id{};
    ChunkCoord3D chunk{};
    std::int64_t floor_y_mm{0};
    std::int64_t ceil_y_mm{6000};
    std::int64_t capacity_mL{1'000'000};
    std::int64_t water_mL{0};
    std::int32_t pH_q8{1894};                 // 7.40 * 256 = 1894
    std::int32_t temperature_mK{286000};      // 286 K
    std::int32_t wall_temperature_mK{286000}; // Rock/ice wall shell temperature in mK (§9.2)
    std::int64_t gas_heat_rem_mJ{0};          // Exact sub-mK gas thermal residual in [0, C_gas - 1] (§9.2.1)
    std::int64_t wall_heat_rem_mJ{0};         // Exact sub-mK wall thermal residual in [0, C_wall - 1] (§9.2.1)
    std::int32_t pressure_Pa{101325};
    bool sealed{false};
    bool vented{true};
    bool exposes_sulfide{false};
    bool exposes_coal{false};
    std::int32_t silt_turbidity_q16{0};  // 0.65536+ (underwater silt-out)
    std::int32_t scent_intensity_q16{0}; // Advected olfaction plume intensity along Hcal wind (AP4-C6)
    ChunkCoord3D scent_source_chunk{};
    std::int64_t dissolved_mass_mg{0};  // Conserved dissolved/suspended AMD contaminant mass in mg (§8.2)
    std::int64_t ice_mass_mg{0};        // Conserved solid glacial/cave ice mass in mg (1 mL <-> 1,000 mg, §8.2)
    std::int32_t freeze_thaw_cycles{0}; // Completed freeze-thaw expansion cycles degrading Rho joint GSI (§8.2)
    bool freeze_thaw_was_frozen{false}; // Phase hysteresis latch for freeze-thaw cycle counting (§8.2)
    // 3 buoyancy zones: [0]=Floor Sump, [1]=Breathable Mid-Column, [2]=Ceiling Dome Crown
    std::array<std::array<std::int64_t, 8>, 3> gas_umol{};
};

struct HydroConduitEdge {
    std::uint32_t node_a{0};
    std::uint32_t node_b{0};
    HydraulicEdgeModelId model{HydraulicEdgeModelId::FreeSurfaceWeir};
    std::int64_t crest_y_mm{0};
    std::int64_t conductance{120};
    std::uint16_t aperture_u16{65535}; // Sluice gate opening [0.65535]
    std::int64_t air_conductance{80};
    std::int64_t last_water_flux_mL{0};
    std::int64_t last_air_flux_mL{0};
};

// Local 32x32 well-balanced Audusse/HLL shallow-water finite-volume surge grid (§8.1)
struct FlashFloodGrid {
    ChunkCoord3D chunk{};
    std::uint32_t target_sump_node{0};
    std::array<std::int32_t, 32 * 32> floor_mm{};
    std::array<std::int64_t, 32 * 32> water_mL{}; // exact mL per 1.024m x 1.024m cell
    std::array<std::int32_t, 32 * 32> flux_n_mL{};
    std::array<std::int32_t, 32 * 32> flux_s_mL{};
    std::array<std::int32_t, 32 * 32> flux_e_mL{};
    std::array<std::int32_t, 32 * 32> flux_w_mL{};
    std::array<std::int64_t, 32 * 32> hu_mm2_s{}; // conservative X discharge (h * u) in mm^2/s
    std::array<std::int64_t, 32 * 32> hv_mm2_s{}; // conservative Z discharge (h * v) in mm^2/s
    bool active{false};
};

// Local 16x3x16 spatial 3D gas advection-diffusion grid for R4 resident chunks (§9.1)
// Horizontal cell = 2.048 m x 2.048 m; vertical layers y in {0=FloorSump, 1=MidColumn, 2=DomeCrown}.
struct SpatialGasGrid {
    static constexpr int kDimX = 16;
    static constexpr int kDimY = 3;
    static constexpr int kDimZ = 16;
    static constexpr std::size_t kCellCount = static_cast<std::size_t>(kDimX * kDimY * kDimZ);

    ChunkCoord3D chunk{};
    std::uint32_t parent_chamber_idx{0};
    std::int32_t draft_vx_mm_s{0};
    std::int32_t draft_vz_mm_s{0};
    std::array<std::array<std::int64_t, 8>, kCellCount> gas_umol{};
    std::array<std::int64_t, kCellCount> thermal_mJ{}; // Exact per-cell conserved gas thermal energy (mJ, §9.1/§9.2)
    bool active{false};

    [[nodiscard]] static constexpr std::size_t cell_index(int x, int y, int z) noexcept {
        return static_cast<std::size_t>((y * kDimZ + z) * kDimX + x);
    }
};

struct HydroGasChannel {
    std::vector<HydroChamberNode> chambers;
    std::vector<HydroConduitEdge> conduits;
    std::map<ChunkCoord3D, FlashFloodGrid> surge_grids;
    std::map<ChunkCoord3D, SpatialGasGrid> gas_grids;
    std::int64_t barometric_phase_ticks{0};
    std::int64_t conserved_vapor_sink_mL{0}; // Exact mL water sink from crafting/fire
    std::int64_t conserved_co2_sink_g{0};    // Exact g CO2 sink from smelting/fire
};

// 6. V — Sparse Volumes (Reconstructible)
struct SparseVolumeChannel {
    std::map<ChunkCoord3D, std::shared_ptr<geometry::SparseChunkVolume>> chunks;
};

// 7. Dcal — Persistent Deltas (Irreversible)
struct ChalkBlaze {
    StableId id{};
    ChunkCoord3D chunk{};
    Vec3Mm local_mm{};
    std::string symbol; // "ARROW_N", "GAS", "SUMP", "UNSTABLE", clan rune
    std::int64_t tick{0};
};

struct GuidelineAnchor {
    StableId id{};
    Vec3Mm start_mm{};
    Vec3Mm end_mm{};
    std::int32_t length_mm{0};
};

struct CarvedStele {
    StableId id{};
    ChunkCoord3D chunk{};
    Vec3Mm local_mm{};
    std::uint64_t event_seq{0};
    std::string inscription;
};

struct ShoringPostRecord {
    StableId id{};
    ChunkCoord3D chunk{};
    Vec3Mm base_mm{};
    std::int64_t ceil_y_mm{0};
};

struct PersistentDeltaChannel {
    std::map<ChunkCoord3D, std::vector<geometry::SdfEditDelta>> sdf_edits;
    std::map<StableId, std::uint16_t> sluice_apertures;
    std::map<StableId, bool> door_states;
    std::vector<ChalkBlaze> chalk_blazes;
    std::vector<GuidelineAnchor> guidelines;
    std::vector<CarvedStele> stelae;
    std::vector<ShoringPostRecord> shoring_posts;
    std::vector<std::pair<ChunkCoord3D, geometry::SdfEditDelta>> undo_stack;
    std::vector<std::pair<ChunkCoord3D, geometry::SdfEditDelta>> redo_stack;
    std::uint64_t edits_of_falls{0}; // How many came from falls of rock. It is not saved: a step compares it.

    void add_edit_of_fall(ChunkCoord3D chunk, const geometry::SdfEditDelta& edit) {
        sdf_edits[chunk].push_back(edit);
        ++edits_of_falls;
    }
};

// 8. A — Spatial Anchors (Authoritative)
struct SpatialAnchor {
    StableId id{};
    std::string kind; // "dungeon", "mine", "settlement", "aqueduct"
    AabbMm bounds{};
    std::uint32_t priority{100};
};
struct SpatialAnchorChannel {
    std::vector<SpatialAnchor> anchors;
    bool try_reserve(const SpatialAnchor& anchor);
    [[nodiscard]] bool intersects_any(const AabbMm& box) const noexcept;
};

// 9. E — Realized Entities (Authoritative)
enum class EntityKind : std::uint8_t {
    Player = 0,
    Npc = 1,
    Fauna = 2,
    Minecart = 3,
    HoistCage = 4,
    Caravan = 5,
    Item = 6,
    GuidelineReel = 7,
};

struct EntityRecord {
    ObjectId id{};
    EntityKind kind{EntityKind::Npc};
    std::string tag;
    QuantizedWorldPoint pos{};
    Vec3Mm vel_mm_s{};
    std::int32_t yaw_mdeg{0};
    std::int32_t pitch_mdeg{0};
    std::uint8_t posture{0}; // 0=Stand,1=Crouch,2=Crawl,3=Climb,4=Swim,5=SubmergedDive
    std::int32_t health_hp{100};
    std::int32_t stamina_ticks{1'200'000};      // 10.0 s at 120 kHz
    std::int32_t pulmonary_o2_ticks{5'400'000}; // 45.0 s at 120 kHz (§12.1)
    bool lantern_lit{true};
    bool safety_lamp_intact{true};
    StableId faction_id{};
    std::array<std::int64_t, 18> inventory_units{};
    std::int64_t credits{0};
};

struct EntityHandle {
    std::uint32_t index{0};
    std::uint32_t generation{0}; // 0 == null/invalid handle
    [[nodiscard]] constexpr bool is_null() const noexcept { return generation == 0u; }
    friend constexpr bool operator==(EntityHandle, EntityHandle) noexcept = default;
    friend constexpr auto operator<=>(EntityHandle, EntityHandle) noexcept = default;
};

// O(1) bidirectional ObjectId <-> EntityHandle bijection with generational slot recycling (§4.1)
class ActiveEntityIndex {
public:
    Result<EntityHandle> insert(ObjectId id);
    bool remove(ObjectId id);
    bool remove(EntityHandle h);
    [[nodiscard]] EntityHandle find_handle(ObjectId id) const noexcept;
    [[nodiscard]] ObjectId find_object(EntityHandle h) const noexcept;
    [[nodiscard]] bool is_valid(EntityHandle h) const noexcept;
    [[nodiscard]] bool contains(ObjectId id) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return id_to_handle_.size(); }
    void clear() noexcept;
    void rebuild_from(std::span<const EntityRecord> records);

private:
    struct Slot {
        ObjectId object_id{};
        std::uint32_t generation{1};
        bool occupied{false};
    };
    struct ObjectIdHash {
        [[nodiscard]] std::size_t operator()(const ObjectId& id) const noexcept {
            return static_cast<std::size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ULL));
        }
    };
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_slots_;
    std::unordered_map<ObjectId, EntityHandle, ObjectIdHash> id_to_handle_;
};

struct EntitySoaTables {
    std::vector<ObjectId> ids;
    std::vector<EntityKind> kinds;
    std::vector<QuantizedWorldPoint> positions;
    std::vector<Vec3Mm> velocities;
    std::vector<std::int32_t> health_hp;
    std::vector<std::uint8_t> postures;
    std::vector<std::uint8_t> lantern_lit;
    std::vector<StableId> faction_ids;

    [[nodiscard]] std::size_t size() const noexcept { return ids.size(); }
    void clear() noexcept;
    void push_back_from(const EntityRecord& rec);
    void update_from(std::size_t idx, const EntityRecord& rec) noexcept;
    void erase_at(std::size_t idx);
};

struct EntityChannel {
    std::vector<EntityRecord> entities;
    EntitySoaTables soa;
    ActiveEntityIndex active_index;
    std::vector<std::uint32_t> handle_to_dense;
    Population population;

    Result<EntityHandle> spawn(EntityRecord rec);
    bool despawn(ObjectId id);
    [[nodiscard]] EntityRecord* find_mut(ObjectId id) noexcept;
    [[nodiscard]] const EntityRecord* find(ObjectId id) const noexcept;
    void sync_soa_at(std::size_t dense_idx) noexcept;
    void sync_from_entities();
};

// 10. Theta — Immutable Objective World History & Artifact Provenance (Irreversible)
enum class WorldEventType : std::uint8_t {
    ExpeditionFounded = 0,
    OreVeinDiscovered = 1,
    MineExcavated = 2,
    SettlementFounded = 3,
    ArtifactForged = 4,
    CustodyTransferred = 5,
    TreatyOrTrade = 6,
    SiegeOrSkirmish = 7,
    AquiferFlood = 8,
    RoofCollapse = 9,
    MicroTremor = 10,
    FiredampBlast = 11,
};

struct WorldEvent {
    std::uint64_t sequence{0};
    WorldTime timestamp{};
    WorldEventType type{WorldEventType::ExpeditionFounded};
    StableId actor_id{};
    StableId target_id{};
    ChunkCoord3D location_chunk{};
    Vec3Mm location_mm{};
    std::string summary;

    [[nodiscard]] constexpr EventId event_id(const OmegaChannel& omega) const noexcept {
        return EventId{omega.world_id, omega.branch_id, sequence};
    }
};

struct ProvenanceRecord {
    ObjectId artifact_id{};
    std::string name;
    WorldTime forged_at{};
    ObjectId current_custodian{};
    ChunkCoord3D current_chunk{};
    Vec3Mm current_pos_mm{};
    std::vector<std::uint64_t> event_chain;
};

inline constexpr std::size_t kEventStubBaseWireBytes = 124u;

// Compacted immutable summary anchor (§11.1, §16.1.3 #2: 124 + 8*parent + 16*live bytes)
struct EventStub {
    WorldId world_id{};
    BranchId branch_id{};
    std::uint64_t original_event_seq{0};
    std::uint16_t event_type{0};
    std::uint16_t reserved{0}; // MUST be 0
    std::int64_t semantic_tick_v3{0};
    StableId scope_id{};
    StableId summary_anchor_id{};
    Blake3Hash compacted_range_blake3{};
    std::vector<std::uint64_t> parent_event_seqs;
    std::vector<ObjectId> live_object_ids;
};

[[nodiscard]] std::vector<std::uint8_t> serialize_event_stub(const EventStub& stub);
[[nodiscard]] Result<EventStub> deserialize_event_stub(std::span<const std::uint8_t> bytes,
                                                       std::size_t* consumed_out = nullptr);
[[nodiscard]] std::vector<std::uint8_t> serialize_event_stub_batch(std::span<const EventStub> stubs);
[[nodiscard]] Result<std::vector<EventStub>> deserialize_event_stub_batch(std::span<const std::uint8_t> bytes);

enum class FrontierContractKind : std::uint16_t {
    Empire = 0,
    TradeRoute = 1,
    River = 2,
    War = 3,
    Rumor = 4,
};

struct FrontierContract {
    StableId contract_id{};
    ChunkCoord3D source_region{};
    ChunkCoord3D target_region{};
    WorldTime committed_at{};
    FrontierContractKind kind{FrontierContractKind::TradeRoute};
    StableId subject_id{};
    Blake3Hash constraint_hash{};
    bool fulfilled{false};
};

struct HistoryChannel {
    std::vector<WorldEvent> events;
    std::vector<ProvenanceRecord> artifacts;
    std::vector<EventStub> event_stubs;
    std::vector<FrontierContract> frontier_contracts;
    std::uint64_t next_seq{1};

    std::uint64_t append_event(WorldTime t, WorldEventType type, StableId actor, StableId target, ChunkCoord3D chunk,
                               Vec3Mm pos, std::string summary);
};

// 11. Kappa — Subjective Epistemic Lore & Parchment Maps (Authoritative, strictly separate from Theta)
struct BeliefRecord {
    StableId subject_id{};
    ChunkCoord3D believed_chunk{};
    std::string claim;
    std::int32_t confidence_q16{65536};
    WorldTime last_updated{};
    bool stale_or_distorted{false};
};

struct RumorPacket {
    StableId origin_agent{};
    StableId origin_faction{};
    StableId target_faction{};
    std::string claim;
    ChunkCoord3D chunk{};
    ChunkCoord3D target_chunk{};
    std::int32_t hops{0};
    std::int64_t transit_ticks_remaining{0};
    std::int32_t confidence_q16{65536};
    WorldTime emitted_at{};
};

struct ParchmentMapItem {
    ObjectId map_id{};
    ObjectId author_id{};
    WorldTime authored_at{};
    std::vector<ChunkCoord3D> known_chunks;
    std::vector<std::string> annotations;
    bool contains_outdated_drift{false};
};

struct AgentKnowledge {
    ObjectId agent_id{};
    std::vector<BeliefRecord> beliefs;
    std::vector<ParchmentMapItem> maps;
    std::vector<ChunkCoord3D> visited_chunks;
};

struct EpistemicChannel {
    std::map<ObjectId, AgentKnowledge> agent_knowledge;
    std::map<StableId, AgentKnowledge> faction_knowledge;
    std::vector<RumorPacket> in_flight_rumors;
};

// 12. Lambda — Sunlight-Free Stratified Troglomorphic Biosphere (Authoritative)
struct RegionEcology {
    ChunkCoord3D region_chunk{};
    // Primary productivity fluxes (mg-equivalent/day); ZERO solar input.
    std::int64_t e_sulfide_iron{0};
    std::int64_t e_serpentinization_h2{0};
    std::int64_t e_radiolysis{0};
    std::int64_t e_detritus{0};
    // 12 canonical species biomass stocks in exact milligrams (>= 0)
    std::array<std::int64_t, 12> biomass_mg{};
    // Exact integer biomass conservation ledger (sum(biomass_mg) + detritus_respiration_sink_mg -
    // cumulative_geochem_input_mg == const, AP1-B14)
    std::int64_t cumulative_geochem_input_mg{0};
    std::int64_t detritus_respiration_sink_mg{0};
    std::int64_t mycelial_vibration_tick{-1};
    Vec3Mm mycelial_vibration_src{};
};

struct EcologyChannel {
    std::map<ChunkCoord3D, RegionEcology> regions;
};

// 13. Xi — Strictly Gram-Conserved Economy (Authoritative)
struct HoldStockpile {
    StableId hold_id{};
    ChunkCoord3D chunk{};
    std::string name;
    std::array<std::int64_t, 18> goods_units{};
    std::int64_t credits{1000};
};

struct ActiveCaravan {
    ObjectId caravan_id{};
    StableId from_hold{};
    StableId to_hold{};
    std::uint8_t good_id{0};
    std::int64_t units{0};
    std::int64_t remaining_ticks{0};
    ChunkCoord3D current_chunk{};
    std::vector<ChunkCoord3D> route;
    std::size_t route_index{0};
    bool returning{false};
};

struct ActiveRecipeJob {
    StableId job_id{};
    std::size_t hold_index{0};
    std::uint8_t recipe_id{0};
    std::int64_t remaining_ticks{0};
    std::int64_t committed_input_mass_g{0};
};

struct EconomyChannel {
    std::vector<HoldStockpile> holds;
    std::vector<ActiveCaravan> caravans;
    std::vector<ActiveRecipeJob> active_jobs;
    std::int64_t total_crafted_recipes{0};
};

// 14. Sigma — Social, Cultural Grammars, Rescue Expeditions & Sensory AI (Authoritative)
enum class CultureId : std::uint8_t {
    Delver = 0,
    Deepfolk = 1,
    Wardens = 2,
};

// Canonical Reference Subterranean Culture Profiles (§11.4, AP4-A9)
struct CultureProfile {
    CultureId id{CultureId::Delver};
    std::string_view name;
    std::string_view guild_suffix;
    std::array<std::string_view, 3> hold_names{};
    std::uint8_t masonry_motif{0};
    std::uint8_t musical_mode{0}; // 0=Dorian, 1=Phrygian, 2=Aeolian
    std::uint16_t base_tempo_bpm{88};
    std::uint16_t root_freq_hz{110};
    std::uint8_t primary_trade_good{8};
    std::uint8_t secondary_trade_good{5};
};

[[nodiscard]] const std::array<CultureProfile, 3>& reference_cultures() noexcept;
[[nodiscard]] const CultureProfile& culture_profile(CultureId id) noexcept;

struct FactionRecord {
    StableId id{};
    std::string name;
    CultureId culture{CultureId::Delver};
    StableId home_hold{};
    std::int32_t relation_to_player{0};
};

struct ExpeditionCharter {
    StableId charter_id{};
    StableId hold_id{};
    std::vector<ObjectId> members;
    std::vector<ChunkCoord3D> filed_route;
    WorldTime departed_at{};
    WorldTime expected_return{};
    std::int64_t grace_ticks{120'000};
    bool trapped{false};
    bool returned{false};
    bool rescue_dispatched{false};
    StableId rescue_charter_id{};
};

struct SocialChannel {
    std::vector<FactionRecord> factions;
    std::vector<ExpeditionCharter> expeditions;
};

// 15. Rho — Hoek-Brown Rock Mechanics, Rockbursts, Fire & Corrosion (Authoritative)
struct StructuralSpan {
    StableId id{};
    ChunkCoord3D chunk{};
    Vec3Mm center_mm{};
    std::uint8_t rock_unit_id{2};
    std::int32_t gsi{68};
    std::int32_t sigma_ci_mpa{55};
    std::int32_t density_kg_m3{2600};
    std::int32_t span_mm{6000};
    std::int32_t arch_thickness_mm{1800};
    std::int32_t shoring_support_mm{0};
    std::int32_t column_support_mm{0}; // Permanent natural calcite/ice column roof support S_k (§6.3)
    std::int32_t depth_m{200};
    std::int64_t safety_factor_q16{131072};
    bool collapsed{false};
    bool precursor_pop_emitted{false};
    bool rockburst_triggered{false};
    bool pore_water_saturated{false};
    std::int32_t iron_corrosion_u16{0};
    std::int32_t principal_stress_s1_q16{65536};  // Province sigma_1 (Q16.16) (§5.1)
    std::int32_t principal_stress_s2_q16{52429};  // Province sigma_2 (Q16.16) (§5.1)
    std::int32_t principal_stress_s3_q16{39322};  // Province sigma_3 (Q16.16) (§5.1)
    std::int32_t principal_stress_azimuth_q16{0}; // Province horizontal stress azimuth [0, 2*pi)
    std::int32_t span_azimuth_q16{0};             // Excavation long-axis azimuth [0, 2*pi) (Q16.16)
};

// How safe a roof is, and what this was computed from: most roofs are the same from step to step. It is no state of
// the world.
struct RoofCheck {
    using From = std::array<std::int32_t, 14>;
    From from{}; // All 0: not computed yet, since no roof has a thickness of 0
    std::int64_t safety_factor_q16{0};
    bool may_burst{false};

    [[nodiscard]] static From from_of(const StructuralSpan& sp) noexcept {
        return {sp.rock_unit_id,
                sp.gsi,
                sp.sigma_ci_mpa,
                sp.density_kg_m3,
                sp.span_mm,
                sp.arch_thickness_mm,
                sp.shoring_support_mm,
                sp.column_support_mm,
                sp.depth_m,
                sp.principal_stress_s1_q16,
                sp.principal_stress_s2_q16,
                sp.principal_stress_s3_q16,
                sp.principal_stress_azimuth_q16,
                sp.span_azimuth_q16};
    }
};

struct ActiveFire {
    StableId id{};
    std::uint32_t chamber_index{0};
    std::uint8_t gas_zone{1};
    std::int64_t fuel_g{0};
    std::int32_t temperature_mK{900000};
    bool shielded_safety_lamp{false};
    bool active{false};
    // Where a flame met air that explodes. Only in the step in which it does; not saved.
    std::optional<Vec3Mm> met_firedamp_mm{};
};

struct FaultStrainState {
    StableId fault_id{};
    ChunkCoord3D chunk{};
    std::int64_t accumulated_strain_q16{0};
    std::int64_t threshold_q16{65536};
    std::int64_t last_tremor_tick{-1};
};

struct PendingCollapseDebris {
    StableId collapse_id{};
    ChunkCoord3D chunk{};
    AabbMm detached_slab_mm{};
    Vec3Mm floor_target_mm{};
    Vec3Mm breakout_local_mm{};
    std::int32_t breakout_radius_mm{0};
    std::int32_t density_kg_m3{2600};
    std::uint32_t requested_shards{12u};
    std::int64_t spawn_tick{0};
    bool is_rockburst{false};
};

// A roof that gave way, or a wall that burst, and whose rock nobody has moved yet.
struct RoofFall {
    std::size_t span_index{0};
    bool is_rockburst{false};
};

struct StructureChannel {
    std::vector<StructuralSpan> spans;
    std::vector<ActiveFire> fires;
    std::vector<FaultStrainState> fault_strains;
    std::uint64_t last_tick_accepted_proposals{0};
    std::uint64_t last_tick_rejected_proposals{0};
    std::vector<PendingCollapseDebris> pending_collapses;
    // Where the rooms are really built, they know their roof and their floor better than a span does. Then a fall is
    // only written down here, and the rooms bring the rock down. Neither is saved.
    bool rooms_take_falls{false};
    std::vector<RoofFall> falls;
    std::vector<RoofCheck> checks; // Of each span
};

// 16. N — 3D Navigation Cache (Derivable)
struct NavigationChannel {
    std::uint64_t version{0};
    std::size_t cached_portal_edges{0};
};

// 17. M — Surface State (Derivable)
struct SurfacePatchState {
    ChunkCoord3D chunk{};
    std::uint16_t wetness_u16{16384};
    std::uint16_t yellowboy_ochre_u16{0};
    std::uint16_t soot_u16{0};
    std::uint16_t oxidation_u16{0};
    std::uint16_t flowstone_sheen_u16{8192};
};
struct SurfaceStateChannel {
    std::map<ChunkCoord3D, SurfacePatchState> chunks;
};

// 18. Psi — Cavern Acoustics (Derivable)
struct ChamberAcoustics {
    ChunkCoord3D chunk{};
    float volume_m3{1200.0f};
    float surface_area_m2{850.0f};
    float mean_absorption{0.08f};
    float rt60_s{1.85f};
    float last_echo_delay_s{0.0f};
    float last_drumminess_ratio{1.0f};
    float last_drip_rate_hz{0.0f};
    bool last_tremor_active{false};
    bool precursor_pop_this_tick{false};
    bool rockburst_this_tick{false};
    bool steam_hiss_this_tick{false};
    float wind_speed_mps{0.0f};
    float wind_whistle_hz{0.0f};
    float wind_whistle_gain{0.0f};
    bool blast_shockwave_this_tick{false};
    std::int32_t blast_overpressure_Pa{0};
};
struct AcousticsChannel {
    std::map<ChunkCoord3D, ChamberAcoustics> chunks;
    // Where the last step left a wind or a blast, which the next one takes away. None: it looks everywhere.
    std::optional<std::vector<ChunkCoord3D>> windy, blasted;
};

// 19. S — Cultural Style (Derivable)
struct CulturalStyleEntry {
    ChunkCoord3D chunk{};
    CultureId culture{CultureId::Delver};
    std::uint8_t masonry_motif{0};
    std::uint8_t musical_mode{0};
};
struct CulturalStyleChannel {
    std::map<ChunkCoord3D, CulturalStyleEntry> chunks;
};

// 20. Rcal — Realization Index & Conserved Stock Summaries (Authoritative)
struct RegionRealizationRecord {
    ChunkCoord3D region_chunk{};
    RealizationTier tier{RealizationTier::R0};
    std::int64_t stock_water_mL{0};
    std::int64_t stock_biomass_mg{0};
    std::int64_t stock_goods_g{0};
    std::int64_t stock_credits{0};
    std::uint32_t artifact_count{0};
};

struct RealizationChannel {
    std::map<ChunkCoord3D, RegionRealizationRecord> regions;
    std::vector<ChunkCoord3D> finest; // Those of R4

    // The only way to give a region its tier
    RegionRealizationRecord& set_tier(ChunkCoord3D region, RealizationTier tier) {
        RegionRealizationRecord& rec = regions[region];
        rec.region_chunk = region;
        rec.tier = tier;
        std::erase(finest, region);
        if (tier == RealizationTier::R4) finest.push_back(region);
        return rec;
    }
};

// Deterministic Concurrent Proposal & Tick Barrier Protocol (§4.2, §4.2.1)
struct StateProposal {
    StableId proposer_id{};
    StableId scope_id{};
    std::uint32_t priority{0};
    std::uint64_t sequence{0};
    bool exclusive{false};
    AabbMm conflict_aabb{};
    std::string payload;
};

struct ProposalResolution {
    std::vector<StateProposal> accepted;
    std::vector<StateProposal> rejected;
};

[[nodiscard]] ProposalResolution resolve_proposals_deterministic(std::vector<StateProposal> proposals);

// 21. H — Constraint & Designer/Quest Locks (Authoritative)
enum class LockStrength : std::uint8_t {
    Advisory = 0,
    Soft = 1,
    Hard = 2,
};

struct ConstraintLock {
    StableId lock_id{};
    StableId scope_id{};
    LockStrength strength{LockStrength::Hard};
    std::string fact_key;
    std::string canonical_value_json;
    WorldTime created_at{};
};

struct LockChannel {
    std::vector<ConstraintLock> locks;
    bool add_lock(ConstraintLock lock); // rejects duplicate lock_id or invalid UTF-8
    [[nodiscard]] const ConstraintLock* find_lock(StableId lock_id) const noexcept;
};

// 22. L — Independent Geometry & Simulation Fidelity Budgets (Derivable)
struct ChunkFidelityBudget {
    ChunkCoord3D chunk{};
    std::uint8_t geometry_lod{0};
    RealizationTier sim_tier{RealizationTier::R0};
    std::uint32_t priority_score{0};
};

struct FidelityChannel {
    std::map<ChunkCoord3D, ChunkFidelityBudget> chunks;
    std::uint32_t active_geometry_budget{0};
    std::uint32_t active_sim_budget{0};
};

// 23. T — Multi-Rate Deterministic Scheduled Event Queue (Authoritative)
struct ScheduledEvent {
    WorldTime due_tick{};
    std::uint16_t phase{0};
    std::uint16_t priority{0};
    StableId owner_id{};
    std::uint32_t action_id{0};
    std::uint64_t ordinal{0};
    std::uint64_t seq{0};
    std::vector<std::uint8_t> payload;
    friend bool operator<(const ScheduledEvent& a, const ScheduledEvent& b) noexcept {
        return std::tie(a.due_tick.ticks, a.phase, a.priority, a.owner_id, a.action_id, a.ordinal, a.seq) <
               std::tie(b.due_tick.ticks, b.phase, b.priority, b.owner_id, b.action_id, b.ordinal, b.seq);
    }
    friend bool operator==(const ScheduledEvent&, const ScheduledEvent&) noexcept = default;
};

struct TemporalChannel {
    std::set<ScheduledEvent> queue;
    std::uint64_t next_seq{1};
    std::uint64_t schedule(WorldTime due_tick, std::uint16_t phase, std::uint16_t priority, StableId owner_id,
                           std::uint32_t action_id, std::uint64_t ordinal, std::vector<std::uint8_t> payload = {});
    std::vector<ScheduledEvent> pop_due(WorldTime now);
    [[nodiscard]] bool empty() const noexcept { return queue.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return queue.size(); }
};

// Master World Container owning all 23 strongly typed channels (§4.1)
struct World {
    OmegaChannel Omega{};
    GeologyChannel Gcal{};
    ImplicitFieldsChannel Phi{};
    TopologyChannel Gamma{};
    LockChannel H{};
    HydroGasChannel Hcal{};
    SparseVolumeChannel V{};
    PersistentDeltaChannel Dcal{};
    FidelityChannel L{};
    SpatialAnchorChannel A{};
    EntityChannel E{};
    HistoryChannel Theta{};
    EpistemicChannel Kappa{};
    EcologyChannel Lambda{};
    EconomyChannel Xi{};
    SocialChannel Sigma{};
    StructureChannel Rho{};
    NavigationChannel N{};
    SurfaceStateChannel M{};
    AcousticsChannel Psi{};
    CulturalStyleChannel S{};
    RealizationChannel Rcal{};
    TemporalChannel T{};
    StableIdRegistry id_registry{};
    tx::ConservationGate flux_gate{};
    // How many of its revisions book the levels of creatures (§11.4 item 3). They are no events in the world.
    std::uint64_t level_bookings{0};
    // The last batch that it booked, and the same written out as UPGX, for a loaded world and for a copy that is saved
    std::shared_ptr<const tx::FluxBook> last_book{};
    std::vector<std::uint8_t> last_upgx_batch{};
    // An empty book for receipts of now
    [[nodiscard]] std::shared_ptr<tx::FluxBook> new_book() const;
    // Commits a book that is not empty, and keeps it as the last batch
    Result<void> commit_book(const std::shared_ptr<const tx::FluxBook>& book);
    [[nodiscard]] std::vector<std::uint8_t> upgx_of_last_batch() const;
    // The batch for a save: with the receipts since the last step, which the loaded world must not take a second time
    [[nodiscard]] std::vector<std::uint8_t> upgx_batch_for_save() const;
    std::uint64_t next_flux_tx_ordinal{1};
    // What the step of the world goes through
    Apart<StepLists> lists{};

    World();
    World(const World& other);
    World(World&& other) noexcept;
    World& operator=(const World& other);
    World& operator=(World&& other) noexcept;
    ~World();

    static World create(const Seed128& seed, const config::RuleStack& rules);

    // What made the rock, the places and the things of this world (§7.4)
    [[nodiscard]] config::WorldGenerator generator() const noexcept {
        return config::generator_of(Omega.rules.identity);
    }

    [[nodiscard]] WorldSnapshotHeader snapshot_header() const noexcept;

    // Clears only Derivable & Reconstructible caches (Gcal, Phi, Gamma, V, L, N, M, Psi, S)
    void drop_derivable_caches();

    // Canonical authoritative state hash (invariant under dropping derivable/presentation caches & quality tiers)
    enum class HashScope : std::uint8_t {
        Everything,
        // For a replay: it repeats the commands of the player, and no creature lives in its world
        WithoutPopulation,
    };
    [[nodiscard]] Blake3Hash compute_authoritative_hash(HashScope scope = HashScope::Everything) const;
    [[nodiscard]] JsonValue summarize_canonical() const;
};

} // namespace islwe::world
