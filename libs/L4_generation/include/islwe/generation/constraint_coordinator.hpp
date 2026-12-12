#pragma once

#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace islwe::world {
struct World;
}

namespace islwe::generation::constructed {

// §10.1.1 Authored Motif Schema (verbatim fields & historical transformations)
enum class MotifTransformBit : std::uint32_t {
    Pristine = 0u,
    Aged = 1u << 0,
    Collapsed = 1u << 1,
    Burned = 1u << 2,
    Flooded = 1u << 3,
    Frozen = 1u << 4,
    Looted = 1u << 5,
    Reoccupied = 1u << 6,
    Fortified = 1u << 7,
    Overgrown = 1u << 8,
    AcidCorroded = 1u << 9,
    ExcavatedThrough = 1u << 10,
    PartiallyBuried = 1u << 11,
    ConvertedToNewUse = 1u << 12,
    Contaminated = 1u << 13,
};

struct SemanticSocket {
    std::uint32_t socket_id{0};
    Vec3Mm local_pos_mm{};             // Socket origin relative to motif local frame
    std::int16_t outward_dir_oct[2]{}; // Pinned octahedral quantized outward normal
    std::int32_t width_mm{1'200};      // Clear opening width (Walk >= 900 mm, Crawl >= 680 mm)
    std::int32_t height_mm{2'200};     // Clear opening height (Walk >= 1,800 mm)
    std::uint16_t capability_mask{1u}; // TraversalCapabilityMask bits permitted across socket
    bool mandatory{false};             // True if socket must connect to parent route graph
};

struct MotifSocketState {
    SemanticSocket socket{};
    bool blocked{false};
    std::uint16_t effective_capability_mask{0u};
};

enum class HistoricalMotifEvent : std::uint8_t {
    Fire = 0,
    RoofCollapse = 1,
    Flood = 2,
    Freeze = 3,
    Abandonment = 4,
    SettlementGrowth = 5,
};

struct MotifPreconditions {
    std::uint8_t depth_regime_mask{0x3Fu}; // Allowed crustal depth regimes (bits 0..5)
    std::uint32_t rock_unit_mask{0xFFFu};  // Allowed host RockUnit bitmask (units 1..12)
    std::int32_t max_slope_q16{65'536};    // Maximum local substrate slope tan(theta) in Q16.16
    std::uint8_t water_state_mask{0x03u};  // {Dry=1, Damp=2, Flooded=4, Siphon=8, CryoIce=16}
    std::int32_t min_gsi{35};              // Minimum host rock GSI [15..90]
    std::uint8_t min_tech_tier{0u};        // Minimum cultural/engineering epoch tier
};

struct MotifDefinition {
    std::uint32_t id{0};                   // Stable MotifId
    std::uint32_t version{1};              // Monotonic schema version
    std::vector<std::string> tags;         // Canonical sorted UTF-8 semantic tags
    std::uint32_t max_global_count{0};     // 0 = repeatable; 1 = world-unique via ReservationId
    std::uint32_t selection_weight_u32{1}; // Integer roulette weight for weighted choice
    AabbMm reservation_bounds{};           // Local axis-aligned footprint in mm
    MotifPreconditions preconditions{};
    std::vector<SemanticSocket> sockets;
    std::uint32_t semantic_graph_id{0};       // Sub-grammar production root id
    std::uint32_t geometry_recipe_id{0};      // Parametric CSG/mesh synthesis recipe
    std::uint32_t allowed_transform_mask{0u}; // Bitmask of MotifTransformBit values
    std::uint32_t loot_policy_id{0};
    std::uint32_t min_history_era{0};
    std::uint32_t ecology_compat_mask{0xFFu};
};

struct MotifInstance {
    StableId instance_id{};
    std::uint32_t motif_id{0}; // Original authored MotifDefinition::id (never overwritten by transforms)
    WorldId world_id{};
    std::uint64_t reservation_id{0};
    Vec3Mm origin_mm{};
    AabbMm world_bounds{};
    std::uint32_t applied_transform_mask{0u};
    std::uint64_t provenance_epoch{0};
    world::CultureId culture{world::CultureId::Delver};
    StableId owner_faction_id{};
    std::uint32_t semantic_graph_id{0};
    std::uint32_t effective_recipe_id{0};
    std::vector<MotifSocketState> sockets;
    std::uint16_t soot_deposit_u16{0};
    std::uint16_t talus_deposit_u16{0};
    std::uint16_t corrosion_deposit_u16{0};
    std::uint16_t wetness_deposit_u16{0};
    std::uint16_t overgrowth_u16{0};
};

[[nodiscard]] bool check_motif_preconditions(const MotifPreconditions& pre, geology::DepthRegime regime,
                                             std::uint8_t rock_id, std::int32_t slope_q16, std::uint8_t water_state,
                                             std::int32_t rock_gsi, std::uint8_t tech_tier) noexcept;

[[nodiscard]] bool apply_motif_transform(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit,
                                         std::uint64_t epoch) noexcept;

[[nodiscard]] bool apply_motif_transform(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit,
                                         std::uint64_t epoch, world::World* world, ChunkCoord3D chunk = {});

[[nodiscard]] bool apply_historical_motif_event(MotifInstance& inst, const MotifDefinition& def,
                                                HistoricalMotifEvent event, std::uint64_t epoch,
                                                world::World* world = nullptr, ChunkCoord3D chunk = {});

[[nodiscard]] std::uint64_t derive_unique_motif_reservation_id(WorldId world_id, std::uint32_t motif_id) noexcept;
[[nodiscard]] bool is_unique_motif_reserved(const world::SpatialAnchorChannel& anchors, WorldId world_id,
                                            std::uint32_t motif_id);

// Attributed Architectural Graph Grammar (ALG-CONSTRUCT-GRAPH-GRAMMAR-v3, §10.1)
enum class CulturalProgramKind : std::uint8_t {
    MiningColony = 0,
    SubterraneanHold = 1,
    SunkenSanctuary = 2,
    WardenFortress = 3,
    BurialCatacomb = 4,
    AqueductLock = 5,
};

struct GrammarSiteContext {
    WorldKey world_key{};
    WorldId world_id{};
    ChunkCoord3D chunk{};
    Vec3Mm origin_mm{};
    world::CultureId culture{world::CultureId::Delver};
    geology::DepthRegime depth_regime{geology::DepthRegime::EpiphreaticKarstCoal};
    std::uint8_t rock_id{2u};
    std::int32_t rock_gsi{68};
    std::int32_t slope_q16{16'384};
    std::uint8_t water_state{1u}; // {Dry=1, Damp=2, Flooded=4, Siphon=8, CryoIce=16}
    bool has_ventilation{true};
    std::uint8_t tech_tier{2u};
    std::uint64_t epoch{1u};
    bool allow_deliberate_maze{false};
    std::uint8_t channel_id{1u};
};

struct GrammarProduction {
    std::uint32_t production_id{0};
    std::uint8_t priority_class{1u};
    std::uint32_t candidate_ordinal{0u};
    CulturalProgramKind program{CulturalProgramKind::MiningColony};
    std::uint32_t root_motif_id{0};
    bool requires_ventilation{false};
    bool deliberate_maze{false};
};

struct GrammarNode {
    std::uint32_t node_id{0};
    std::string role;
    MotifInstance motif{};
    bool hard_locked{false};
};

struct GrammarEdge {
    std::uint32_t from{0};
    std::uint32_t to{0};
    std::uint32_t socket_id{0};
    std::uint8_t required_capabilities{0};
};

// Deterministic Bidirectional ConstraintCoordinator (§10.1)
struct SolveBudget {
    std::uint32_t max_evaluations{4096u};
    std::uint32_t max_sweeps{64u};
    std::uint32_t max_candidates{256u};
};

enum class SolveOutcome : std::uint8_t {
    Converged = 0,
    Unsatisfiable = 1,
    CycleDetected = 2,
    BudgetExceeded = 3,
    StaleSnapshot = 4,
};

struct ConstraintVar {
    std::uint64_t var_id{0};
    std::int64_t value{0};
    std::int64_t min_val{0};
    std::int64_t max_val{100'000};
    std::int64_t step{1};
    bool hard_locked{false};
    std::uint8_t channel_id{1u};
    StableId target_id{};
};

// Hard predicate H_i(x): v_b - v_a in [min_delta, max_delta] (when var_a == var_b, bounds v_a directly).
// Hard predicates are NEVER relaxed into soft penalties (§10.1).
struct HardConstraint {
    std::uint64_t constraint_id{0};
    std::uint8_t priority_class{1};
    std::uint64_t var_a{0};
    std::uint64_t var_b{0};
    std::int64_t min_delta{0};
    std::int64_t max_delta{0};
    bool is_equality{false};
    std::uint8_t channel_id{0u};
    StableId target_id{};
    std::uint32_t algorithm_id{0u};
    std::uint64_t edge_id{0u};
};

struct SoftObjective {
    std::uint64_t objective_id{0};
    std::uint8_t priority_class{1};
    std::uint64_t var_id{0};
    std::int64_t target_value{0};
    std::uint8_t channel_id{0u};
    StableId target_id{};
    std::uint32_t algorithm_id{0u};
    std::uint64_t edge_id{0u};
};

struct SolveReport {
    SolveOutcome outcome{SolveOutcome::Converged};
    std::uint32_t sweeps_used{0};
    std::uint32_t evaluations_used{0};
    std::uint32_t candidates_used{0};
    Blake3Hash final_state_digest{};
    std::vector<ConstraintVar> solved_vars;
    std::vector<world::StateProposal> proposals;
    std::vector<std::uint64_t> violated_hard_constraints;
    std::vector<world::StateProposal> rejected_proposals;
    bool barrier_committed{false};
};

struct GrammarExpansionResult {
    CulturalProgramKind program{CulturalProgramKind::MiningColony};
    std::vector<GrammarNode> nodes;
    std::vector<GrammarEdge> edges;
    std::vector<std::uint64_t> reserved_ids;
    bool deliberate_maze_tag{false};
    bool all_preconditions_met{false};
    SolveReport constraint_report{};
};

[[nodiscard]] const std::vector<MotifDefinition>& builtin_motif_catalog();
[[nodiscard]] Result<GrammarExpansionResult>
expand_attributed_grammar(const GrammarSiteContext& site, CulturalProgramKind program,
                          const std::vector<MotifDefinition>& catalog, const world::LockChannel& locks,
                          world::SpatialAnchorChannel& anchors, std::uint64_t expected_snapshot_gen,
                          std::uint64_t current_snapshot_gen, SolveBudget budget = {});
[[nodiscard]] Result<GrammarExpansionResult> expand_attributed_grammar(const GrammarSiteContext& site,
                                                                       CulturalProgramKind program,
                                                                       world::SpatialAnchorChannel& anchors);

[[nodiscard]] SolveReport solve_constraints(std::vector<ConstraintVar> vars, std::vector<HardConstraint> hard,
                                            std::vector<SoftObjective> soft, const world::LockChannel& locks,
                                            std::uint64_t expected_snapshot_gen, std::uint64_t current_snapshot_gen,
                                            SolveBudget budget = {}, std::uint32_t algorithm_id = 1001u);

[[nodiscard]] bool commit_constraint_proposals(SolveReport& report, world::World& world,
                                               bool exclusive_spatial = false);

} // namespace islwe::generation::constructed
