#pragma once

#include "islwe/core/job_system.hpp"
#include "islwe/geometry/manifold_adapter.hpp"
#include "islwe/physics/jolt_adapter.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace islwe::simulation::structure {

// Exact deterministic Hoek-Brown / Voussoir Arch Safety Factor in Q16.16 (§9.3)
// Returns SF_q16 (65536 == 1.00). Uses math::exp_q16 (zero <cmath>).
[[nodiscard]] std::int64_t compute_hoek_brown_sf_q16(const world::StructuralSpan& span) noexcept;

// Evaluates deep-crustal tangential wall stress (sigma_theta = 2.4 * rho * g * Z_depth > 0.45 * sigma_ci) (§9.3)
[[nodiscard]] bool check_deep_rockburst_risk(const world::StructuralSpan& span) noexcept;

// Exact integer hemisphere talus volume V = floor((2/3) * pi * R^3) in mm^3 (zero <cmath>).
[[nodiscard]] std::int64_t dome_volume_mm3(std::int32_t radius_mm) noexcept;

// Exact nearest integer dome radius R in [1, 8000] mm conserving volume_mm3 (zero <cmath>).
[[nodiscard]] std::int32_t volume_conserved_dome_radius_mm(std::int64_t volume_mm3) noexcept;

struct ActiveFractureEvent {
    StableId span_id{};
    ChunkCoord3D chunk{};
    AabbMm detached_slab_mm{};
    Vec3Mm floor_target_mm{};
    std::int32_t density_kg_m3{2600};
    std::uint32_t requested_shards{12u};
    bool is_rockburst{false};
    Vec3Mm initial_vel_mm_s{};
};

struct LiveFractureDebris {
    StableId source_id{};
    ChunkCoord3D chunk{};
    Vec3Mm origin_mm{};
    std::int64_t floor_y_mm{0};
    geometry::VoronoiFractureResult fracture{};
    physics::JoltDebrisWorld jolt_world{};
    std::int64_t source_volume_mm3{0};
    std::int64_t baked_volume_mm3{0};
    Vec3Mm baked_contact_mm{};
    bool baked{false};
    std::vector<physics::PhysicsSemanticCommit> all_commits{};

    [[nodiscard]] static std::unique_ptr<LiveFractureDebris> spawn(const WorldKey& world_key,
                                                                   const ActiveFractureEvent& ev, WorldTime spawn_tick);
    std::vector<physics::PhysicsSemanticCommit> step(WorldTime now_tick, std::uint8_t sim_phase, std::int32_t dt_ticks);
    [[nodiscard]] geometry::SdfEditDelta build_conserved_talus_edit(WorldTime tick,
                                                                    std::uint16_t mat_id = 0u) const noexcept;
    [[nodiscard]] std::vector<physics::JoltShardState> snapshot_shards() const;
};

struct VoronoiFractureSimResult {
    geometry::VoronoiFractureResult fracture{};
    std::vector<physics::PhysicsSemanticCommit> semantic_commits{};
    std::int64_t baked_volume_mm3{0};
    Vec3Mm talus_center_mm{};
    std::int32_t talus_radius_mm{0};
    std::uint32_t sim_steps{0};
    bool settled_and_baked{false};
    Blake3Hash final_jolt_state_hash{};
};

// Runs deterministic Manifold Voronoi fracture (<= 24 shards) -> Jolt fall -> settle -> DebrisTalusBake (§9.3.2).
[[nodiscard]] VoronoiFractureSimResult run_voronoi_collapse_to_talus(const WorldKey& world_key,
                                                                     const ActiveFractureEvent& ev,
                                                                     WorldTime start_tick, std::uint8_t sim_phase = 2u);

// Applies canonical §9.3.2-sorted PhysicsSemanticCommit records to E, Dcal, Gamma_G, Hcal, N, M, Psi, and epochs.
// When called inside step_world_tick's single-epoch Stage-8 barrier, pass bump_epochs = false so epochs advance +1.
void commit_physics_semantic_commits(world::World& w, std::span<const physics::PhysicsSemanticCommit> commits,
                                     ChunkCoord3D fallback_chunk = {}, bool bump_epochs = true);

struct RockMechanicsStepReport {
    std::uint32_t precursor_pops{0};
    std::uint32_t roof_collapses{0};
    std::uint32_t rockbursts{0};
    std::uint32_t micro_tremors{0};
    std::uint32_t marginal_spans_retested{0};
    std::uint32_t rejected_proposals{0};
    std::uint32_t pore_water_degraded_spans{0};
    std::uint32_t voronoi_shards_generated{0};
    std::uint32_t semantic_commits_applied{0};
};

// Applies excavation span widening / arch thinning to Rho structural spans in a chunk (§9.3.1, AP4-A4)
void degrade_span_from_excavation(world::World& w, ChunkCoord3D chunk, std::int32_t radius_mm);

// Applies Stage-8 accepted roof-collapse StateProposals to Rho, Theta, Dcal, and Psi (§4.2, §9.3)
void apply_accepted_roof_collapse_proposals(world::World& w, std::span<const world::StateProposal> accepted,
                                            RockMechanicsStepReport* rep_out = nullptr, bool bump_epochs = true);

// Steps all Rho spans in parallel (deterministic proposal commit via resolve_proposals_deterministic or deferred
// to the cross-subsystem Stage-8 barrier when deferred_proposals != nullptr):
// pore-water saturation GSI degradation, precursor pops (1.00 <= SF < 1.25), volume-conserved roof collapses
// (SF < 1.00), and deep-crustal rockbursts (depth > 2500 m in brittle rock).
// Tectonic fault strain is dt_ticks-scaled (nominal 20 Hz step = 6,000 ticks at 120 kHz, §9.3.2).
RockMechanicsStepReport step_rock_mechanics(world::World& w, JobSystem* jobs = nullptr, std::int32_t dt_ticks = 6'000,
                                            std::vector<world::StateProposal>* deferred_proposals = nullptr);

} // namespace islwe::simulation::structure
