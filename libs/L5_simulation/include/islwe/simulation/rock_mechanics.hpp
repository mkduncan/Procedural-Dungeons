#pragma once

#include "islwe/core/job_system.hpp"
#include "islwe/world/channels.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace islwe::simulation::structure {

// Exact deterministic Hoek-Brown / Voussoir Arch Safety Factor in Q16.16 (§9.3)
// Returns SF_q16 (65536 == 1.00). Uses math::exp_q16 (zero <cmath>).
[[nodiscard]] std::int64_t compute_hoek_brown_sf_q16(const world::StructuralSpan& span) noexcept;

// Evaluates deep-crustal tangential wall stress (sigma_theta = 2.4 * rho * g * Z_depth > 0.45 * sigma_ci) (§9.3)
[[nodiscard]] bool check_deep_rockburst_risk(const world::StructuralSpan& span) noexcept;

struct RockMechanicsStepReport {
    std::uint32_t precursor_pops{0};
    std::uint32_t roof_collapses{0};
    std::uint32_t rockbursts{0};
    std::uint32_t micro_tremors{0};
    std::uint32_t marginal_spans_retested{0};
    std::uint32_t rejected_proposals{0};
};

// Applies excavation span widening / arch thinning to Rho structural spans in a chunk (§9.3.1, AP4-A4)
void degrade_span_from_excavation(world::World& w, ChunkCoord3D chunk, std::int32_t radius_mm);

// Applies Stage-8 accepted roof-collapse StateProposals to Rho, Theta, Dcal, and Psi (§4.2, §9.3)
void apply_accepted_roof_collapse_proposals(world::World& w, std::span<const world::StateProposal> accepted,
                                            RockMechanicsStepReport* rep_out = nullptr);

// Steps all Rho spans in parallel (deterministic proposal commit via resolve_proposals_deterministic or deferred
// to the cross-subsystem Stage-8 barrier when deferred_proposals != nullptr):
// precursor pops (1.00 <= SF < 1.25), volume-conserved roof collapses (SF < 1.00),
// and deep-crustal rockbursts (depth > 2500 m in brittle rock).
// Tectonic fault strain is dt_ticks-scaled (nominal 20 Hz step = 6,000 ticks at 120 kHz, §9.3.2).
RockMechanicsStepReport step_rock_mechanics(world::World& w, JobSystem* jobs = nullptr, std::int32_t dt_ticks = 6'000,
                                            std::vector<world::StateProposal>* deferred_proposals = nullptr);

} // namespace islwe::simulation::structure
