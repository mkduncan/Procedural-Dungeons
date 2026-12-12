#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/constraint_coordinator.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace islwe::generation::constructed {

// 9.1 Multi-Story Ancient Subterranean Dungeon (§10.2, ALG-DUNGEON-GRAMMAR-v3)
enum class DungeonRoomRole : std::uint8_t {
    EntryVestibule = 0,
    PillaredNave = 1,
    SpiralStepwellShaft = 2,
    ChasmBridge = 3,
    Guardroom = 4,
    CatacombCrypt = 5,
    HydraulicSluiceChamber = 6,
    SanctumAltar = 7,
    SecretHollowVault = 8, // Concealed behind 0.85 m ashlar wall (hammer-tap drumminess)
};

enum class GateMechanismKind : std::uint8_t {
    KeyRingEmblem = 0,      // Non-consumable persistent emblem
    CounterweightLever = 1, // Mechanical counterweight lever
    HydraulicSluiceWheel = 2,
};

struct DungeonRoom {
    std::uint32_t id{0};
    DungeonRoomRole role{DungeonRoomRole::PillaredNave};
    AabbMm bounds{};
    std::int32_t story_level{0};
    bool has_fair_trap{false};
    std::string trap_telegraph;               // "protruding_35mm_plate" | "visible_dart_embrasure" | "audible_tripwire"
    std::int32_t secret_wall_thickness_mm{0}; // 850 mm for SecretHollowVault
    std::uint32_t bsp_node_id{0};
    world::CultureId trap_builder_culture{world::CultureId::Wardens};
    std::uint32_t trap_age_years{0u};
    std::uint16_t trap_maintenance_decay_q16{0u};
    std::int32_t trap_plate_protrusion_mm{35};
    bool trap_crouch_safe{true};
    bool trap_wedgeable_with_piton{true};
};

struct DungeonEdge {
    std::uint32_t from{0};
    std::uint32_t to{0};
    bool gated{false};
    std::uint8_t gate_bit{0}; // 0..3
    bool one_way_shortcut{false};
    bool requires_drained_water{false};
    std::uint32_t edge_id{0};
    bool concealed_secret_wall{false};
    std::int32_t secret_wall_thickness_mm{0};
};

struct LockKeyPlacement {
    std::uint8_t gate_bit{0};
    GateMechanismKind mechanism{GateMechanismKind::CounterweightLever};
    std::uint32_t placed_in_room{0};
    std::uint32_t unlocks_edge_index{0};
};

struct LockKeyPlan {
    std::vector<LockKeyPlacement> placements;
    std::uint32_t sluice_wheel_room{0};
    bool has_water_puzzle{false};
};

struct DungeonPlan {
    StableId dungeon_id{};
    AabbMm bounds{};
    std::uint32_t entry_room{0};
    std::uint32_t sanctum_room{0};
    std::uint32_t secret_vault_room{0};
    std::vector<DungeonRoom> rooms;
    std::vector<DungeonEdge> edges;
    LockKeyPlan lock_plan{};
    bool verified_no_softlock{false};
    world::CultureId builder_culture{world::CultureId::Wardens};
    std::uint8_t max_gate_count{4u};
    std::uint32_t secret_vault_neighbor_room{0};
};

[[nodiscard]] DungeonPlan generate_dungeon(const WorldKey& world_key, ChunkCoord3D chunk, AabbMm volume_bounds,
                                           world::CultureId builder_culture = world::CultureId::Wardens,
                                           std::uint8_t gate_count = 2u);

// Computes immediate dominator idom[v] from entry on a directed/undirected room graph (Cooper-Harvey-Kennedy, §10.2.1)
[[nodiscard]] std::vector<std::int32_t> compute_dominator_tree(std::size_t node_count, std::uint32_t entry,
                                                               const std::vector<DungeonEdge>& edges);

// Exhaustive state-space BFS over (room, gate_bitmask, water_level_state):
// proves BOTH sanctum and entry/exit remain 100% reachable from EVERY reachable state (§10.2).
[[nodiscard]] bool verify_no_softlock_states(const DungeonPlan& plan);

// 9.2 Historical Mine Optimization Planner (ALG-MINE-HISTORICAL-OPT-v2)
struct MineExtractionBlock {
    Vec3Mm center_mm{};
    std::int64_t mineral_value{0};
    std::int64_t excavate_cost{0};
    std::int64_t hoist_cost{0};
    std::int64_t shoring_cost{0};
    std::int64_t drainage_cost{0};
    std::int64_t net_profit_j{0};
    bool mined{false};
};

struct MinePlan {
    StableId mine_id{};
    ChunkCoord3D chunk{};
    Vec3Mm collar_mm{};
    std::vector<MineExtractionBlock> blocks;
    std::vector<Vec3Mm> hoist_shaft_stations;
    std::vector<std::pair<Vec3Mm, Vec3Mm>> haulage_drifts;
    std::vector<std::pair<Vec3Mm, Vec3Mm>> exploratory_crosscuts; // Bounded negative-J probes (§10.3, AP3-A6)
    std::vector<std::pair<Vec3Mm, Vec3Mm>> drainage_soughs;
    std::vector<Vec3Mm> brattice_positions_mm;
    bool has_counterweight_hoist{false};
    bool has_minecart_rails{false};
    bool has_gravity_sough{false};
    bool has_ventilation_brattices{false};
    bool has_oak_shoring{false};
    bool abandoned{false};
    bool has_abandoned_remains{false}; // Tools, ore piles & archaeology when abandoned (§10.3, AP3-A6)
    std::string abandonment_reason;
};

[[nodiscard]] MinePlan plan_mine(const geology::GeologyContext& geo_ctx, ChunkCoord3D chunk,
                                 const WorldPosition& center_pos);

// 9.3 Hydraulic Infrastructure & Subterranean Settlements
struct HydraulicWorksPlan {
    bool has_arched_bridge{false};
    std::int32_t bridge_approach_clearance_mm{3400}; // >= 3.2 m
    bool bridge_perpendicular_to_river{true};
    Vec3Mm river_dir_q16{65536, 0, 0};
    Vec3Mm bridge_dir_q16{0, 0, 65536};
    bool has_sluice_gate{false};
    bool has_inverted_u_siphon{false};
    bool has_undershot_waterwheel{false};
    std::string driven_machine{"ore_stamp_mill"};
};

enum class SettlementPlotKind : std::uint8_t {
    CommonsHall = 0,
    HydraulicForge = 1,
    MushroomTerrace = 2,
    Cistern = 3,
    WatchBastion = 4,
    LiftHeadframe = 5,
    DeepObservatory = 6,
};

struct SettlementPlot {
    StableId plot_id{};
    SettlementPlotKind kind{SettlementPlotKind::CommonsHall};
    AabbMm bounds{};
};

struct SettlementPlan {
    StableId hold_id{};
    std::string name;
    world::CultureId culture{world::CultureId::Delver};
    HydraulicWorksPlan hydraulics{};
    std::vector<SettlementPlot> plots;
};

[[nodiscard]] HydraulicWorksPlan plan_hydraulic_works(const WorldKey& world_key, ChunkCoord3D chunk, bool has_river,
                                                      std::int32_t river_width_mm,
                                                      Vec3Mm river_dir_q16 = Vec3Mm{65536, 0, 0},
                                                      Vec3Mm bridge_dir_q16 = Vec3Mm{0, 0, 65536});

[[nodiscard]] SettlementPlan plan_settlement(const WorldKey& world_key, ChunkCoord3D chunk, Vec3Mm origin_mm,
                                             world::CultureId culture, world::SpatialAnchorChannel& anchors,
                                             bool has_river = true, std::int32_t river_width_mm = 4'000,
                                             Vec3Mm river_dir_q16 = Vec3Mm{65536, 0, 0});

// 10.3 Historical Mine Optimization v3 (ALG-MINE-HISTORICAL-OPT-v3)
struct MineBlockEstimate {
    MineExtractionBlock block{};
    std::int32_t estimated_grade_ppm{0};
    std::int32_t refined_grade_ppm{0};
    std::int32_t true_grade_ppm{0};
    bool prospected{false};
    std::int32_t haulage_grade_q16{0}; // <= 5243 (8% max minecart rail grade)
    std::int64_t j_profit_q16{0};
    std::vector<Vec3Mm> haulage_path_mm;
};

struct MinePlanV3 {
    MinePlan base{};
    std::vector<MineBlockEstimate> estimated_blocks;
    std::vector<std::size_t> canonical_extraction_order; // Sorted by (j_profit_q16 DESC, level_y DESC, coord ASC)
    std::uint32_t epochs_operated{0};
    std::uint8_t tech_tier{1u};
    std::uint16_t hydro_risk_u16{32'768u};
    std::uint32_t prospected_count{0u};
    std::uint32_t astar_corridor_count{0u};
};

[[nodiscard]] std::vector<Vec3Mm> route_mine_haulage_astar(Vec3Mm start_mm, Vec3Mm goal_mm,
                                                           const std::vector<AabbMm>& hazard_boxes_mm = {});

[[nodiscard]] MinePlanV3 plan_historical_mine_v3(const geology::GeologyContext& geo_ctx, ChunkCoord3D chunk,
                                                 const WorldPosition& center_pos, std::uint8_t tech_tier = 1u,
                                                 std::uint16_t hydro_risk_u16 = 32'768u);

// 10.3 Multi-District Subterranean Cities (ALG-SETTLEMENT-GROWTH-v3)
enum class CityDistrictKind : std::uint8_t {
    ResidentialTerraces = 0,
    CommonsHall = 1,
    HydraulicForge = 2,
    MushroomFarms = 3,
    CisternWaterworks = 4,
    MarketQuay = 5,
    WatchBastion = 6,
    LiftHeadframe = 7,
};

struct SettlementGrowthEvent {
    std::uint32_t epoch_index{0};
    CityDistrictKind kind{CityDistrictKind::CommonsHall};
    StableId plot_id{};
    std::uint32_t motif_id{0};
    std::int32_t utility_q16{0};
    std::uint32_t candidate_id{0};
    Vec3Mm site_mm{};
    std::string action; // "founded" | "expanded" | "reoccupied"
};

struct SettlementGrowthContext {
    AabbMm district_envelope_mm{};     // 3D terraced cavern envelope (empty => default terraced chunk envelope)
    std::vector<Vec3Mm> walk_nodes_mm; // Reachable walk-graph anchors for terrace connectivity scoring
    std::vector<Vec3Mm> river_arcs_mm; // Subterranean river/channel samples for hydraulic utility scoring
    bool enable_terracing{true};       // Assign multi-elevation terrace heights across the 3D envelope
};

struct CityDistrictPlot {
    StableId plot_id{};
    CityDistrictKind kind{CityDistrictKind::CommonsHall};
    AabbMm bounds{};
    std::int32_t utility_q16{0};
    std::uint32_t built_at_epoch{0};
    std::uint32_t candidate_id{0};
    MotifInstance motif{};
};

struct CityPlanV3 {
    StableId hold_id{};
    std::string name;
    world::CultureId culture{world::CultureId::Delver};
    HydraulicWorksPlan hydraulics{};
    std::vector<CityDistrictPlot> districts;
    AabbMm district_envelope_mm{};
    Vec3Mm founding_site_mm{};
    std::vector<SettlementGrowthEvent> growth_events;
    std::uint32_t reoccupation_count{0};
    std::size_t bridson_candidates_generated{0};
    std::uint32_t epochs_completed{0};
};

[[nodiscard]] CityPlanV3 grow_settlement_epochs(const WorldKey& world_key, WorldId world_id, ChunkCoord3D chunk,
                                                Vec3Mm origin_mm, world::CultureId culture,
                                                world::SpatialAnchorChannel& anchors, std::uint32_t epochs = 10u,
                                                bool has_river = true, std::int32_t river_width_mm = 4'200,
                                                Vec3Mm river_dir_q16 = Vec3Mm{65536, 0, 0},
                                                const SettlementGrowthContext* growth_ctx = nullptr);

[[nodiscard]] bool reoccupy_settlement_epoch(CityPlanV3& city, const WorldKey& world_key,
                                             world::CultureId new_occupier_culture, std::uint64_t reoccupy_epoch);

} // namespace islwe::generation::constructed
