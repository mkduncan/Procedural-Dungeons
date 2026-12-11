#include "islwe/generation/constraint_coordinator.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <unordered_map>

namespace islwe::generation::constructed {

namespace {

inline std::uint32_t all_transforms_mask() noexcept {
    return static_cast<std::uint32_t>(MotifTransformBit::Aged) | static_cast<std::uint32_t>(MotifTransformBit::Collapsed) |
           static_cast<std::uint32_t>(MotifTransformBit::Burned) |
           static_cast<std::uint32_t>(MotifTransformBit::Flooded) | static_cast<std::uint32_t>(MotifTransformBit::Frozen) |
           static_cast<std::uint32_t>(MotifTransformBit::Looted) |
           static_cast<std::uint32_t>(MotifTransformBit::Reoccupied) |
           static_cast<std::uint32_t>(MotifTransformBit::Fortified) |
           static_cast<std::uint32_t>(MotifTransformBit::Overgrown) |
           static_cast<std::uint32_t>(MotifTransformBit::AcidCorroded) |
           static_cast<std::uint32_t>(MotifTransformBit::ExcavatedThrough) |
           static_cast<std::uint32_t>(MotifTransformBit::PartiallyBuried) |
           static_cast<std::uint32_t>(MotifTransformBit::ConvertedToNewUse) |
           static_cast<std::uint32_t>(MotifTransformBit::Contaminated);
}

[[nodiscard]] Blake3Hash hash_solver_state(const std::vector<ConstraintVar>& vars) {
    std::vector<std::uint8_t> buf(vars.size() * 16u);
    for (std::size_t i = 0; i < vars.size(); ++i) {
        encode_u64_le(buf.data() + i * 16u + 0u, vars[i].var_id);
        encode_i64_le(buf.data() + i * 16u + 8u, vars[i].value);
    }
    return blake3_hash(buf);
}

[[nodiscard]] bool hard_satisfied(const HardConstraint& hc,
                                  const std::unordered_map<std::uint64_t, std::size_t>& idx_map,
                                  const std::vector<ConstraintVar>& vars) noexcept {
    const auto ia = idx_map.find(hc.var_a);
    const auto ib = idx_map.find(hc.var_b);
    if (ia == idx_map.end() || ib == idx_map.end()) return false;
    const std::int64_t va = vars[ia->second].value;
    const std::int64_t vb = vars[ib->second].value;
    const std::int64_t delta = (hc.var_a == hc.var_b) ? va : (vb - va);
    if (hc.is_equality) {
        return delta == hc.min_delta;
    }
    return delta >= hc.min_delta && delta <= hc.max_delta;
}

} // namespace

bool check_motif_preconditions(const MotifPreconditions& pre, geology::DepthRegime regime, std::uint8_t rock_id,
                               std::int32_t slope_q16, std::uint8_t water_state, std::int32_t rock_gsi,
                               std::uint8_t tech_tier) noexcept {
    const std::uint8_t reg_bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(regime));
    if ((pre.depth_regime_mask & reg_bit) == 0u) return false;
    if (rock_id >= 1u && rock_id <= 12u) {
        const std::uint32_t rock_bit = static_cast<std::uint32_t>(1u) << static_cast<unsigned>(rock_id - 1u);
        if ((pre.rock_unit_mask & rock_bit) == 0u) return false;
    }
    if (slope_q16 > pre.max_slope_q16) return false;
    if ((pre.water_state_mask & water_state) == 0u) return false;
    if (rock_gsi < pre.min_gsi) return false;
    if (tech_tier < pre.min_tech_tier) return false;
    return true;
}

bool apply_motif_transform(MotifInstance& inst, const MotifDefinition& def, MotifTransformBit bit,
                           std::uint64_t epoch) noexcept {
    const std::uint32_t mask = static_cast<std::uint32_t>(bit);
    if (mask == 0u) return true;
    if ((def.allowed_transform_mask & mask) == 0u) return false;
    inst.applied_transform_mask |= mask;
    if (epoch > inst.provenance_epoch) inst.provenance_epoch = epoch;
    return true;
}

const std::vector<MotifDefinition>& builtin_motif_catalog() {
    static const std::vector<MotifDefinition> kCatalog = [] {
        const std::uint32_t xforms = all_transforms_mask();
        std::vector<MotifDefinition> v;
        auto add_motif = [&](std::uint32_t id, const char* tag, std::uint32_t unique_max, std::int64_t w,
                             std::int64_t h, std::int64_t d, MotifPreconditions pre) {
            MotifDefinition m{};
            m.id = id;
            m.version = 3u;
            m.tags = {tag};
            m.max_global_count = unique_max;
            m.selection_weight_u32 = 100u;
            m.reservation_bounds = AabbMm{Vec3Mm{-w / 2, 0LL, -d / 2}, Vec3Mm{w / 2, h, d / 2}};
            m.preconditions = pre;
            m.sockets = {
                SemanticSocket{1u, Vec3Mm{w / 2, 0LL, 0LL}, {0, 0}, 1'600, 2'600, 0x07u, true},
                SemanticSocket{2u, Vec3Mm{-w / 2, 0LL, 0LL}, {0, 0}, 1'600, 2'600, 0x07u, false},
            };
            m.semantic_graph_id = id * 10u;
            m.geometry_recipe_id = id * 100u;
            m.allowed_transform_mask = xforms;
            m.ecology_compat_mask = 0xFFu;
            v.push_back(std::move(m));
        };

        add_motif(101u, "mine_collar_headframe", 0u, 5'400, 6'400, 5'400, {0x3Fu, 0xFFFu, 32'768, 0x03u, 32, 1u});
        add_motif(102u, "settlement_commons_hall", 0u, 7'200, 5'200, 6'400, {0x1Fu, 0xFFFu, 20'000, 0x03u, 42, 1u});
        add_motif(103u, "sunken_sanctuary_nave", 1u, 8'000, 6'800, 8'000, {0x1Fu, 0xFFFu, 16'384, 0x07u, 50, 2u});
        add_motif(104u, "warden_bastion_gate", 0u, 5'600, 5'600, 5'600, {0x3Fu, 0xFFFu, 24'576, 0x03u, 55, 2u});
        add_motif(105u, "catacomb_ossuary_galleries", 0u, 6'000, 4'200, 6'000, {0x1Fu, 0xFFFu, 20'000, 0x03u, 40, 1u});
        add_motif(106u, "aqueduct_capstan_lock", 0u, 5'800, 4'800, 5'200, {0x1Fu, 0xFFFu, 16'384, 0x0Eu, 48, 2u});
        return v;
    }();
    return kCatalog;
}

Result<GrammarExpansionResult> expand_attributed_grammar(const GrammarSiteContext& site, CulturalProgramKind program,
                                                         world::SpatialAnchorChannel& anchors) {
    const auto& catalog = builtin_motif_catalog();
    const std::size_t root_idx = static_cast<std::size_t>(program) % catalog.size();
    const MotifDefinition& root_def = catalog[root_idx];

    if (!check_motif_preconditions(root_def.preconditions, site.depth_regime, site.rock_id, site.slope_q16,
                                   site.water_state, site.rock_gsi, site.tech_tier)) {
        return std::unexpected(Error{FailureKind::InputValidation, "CONSTRUCT-PRECONDITIONS",
                                     "Site failed MotifPreconditions for attributed cultural program"});
    }
    if (!site.has_ventilation &&
        (program == CulturalProgramKind::MiningColony || program == CulturalProgramKind::SubterraneanHold)) {
        return std::unexpected(
            Error{FailureKind::InputValidation, "CONSTRUCT-VENTILATION", "Program requires active ventilation"});
    }

    std::array<std::uint8_t, 28> scope{};
    encode_i64_le(scope.data() + 0, site.chunk.x);
    encode_i64_le(scope.data() + 8, site.chunk.y);
    encode_i64_le(scope.data() + 16, site.chunk.z);
    encode_u32_le(scope.data() + 24, static_cast<std::uint32_t>(program));
    auto st = derive_philox_stream(site.world_key, "ISLWE/CONSTRUCT/GRAMMAR", scope, 0u);

    GrammarExpansionResult res{};
    res.program = program;
    res.all_preconditions_met = true;

    struct RoleSpec {
        const char* role;
        Vec3Mm rel_offset;
        std::uint8_t caps;
        bool locked;
    };
    const std::array<RoleSpec, 4> specs = {{
        {"program_root", {0LL, 0LL, 0LL}, 0x01u, true},
        {"arterial_wing", {7'800LL, 0LL, 0LL}, 0x01u, false},
        {"utility_annex", {0LL, 0LL, 7'600LL}, 0x03u, false},
        {"portal_antechamber", {-7'800LL, 0LL, 0LL}, 0x01u, true},
    }};

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(specs.size()); ++i) {
        const auto w = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);

        const MotifDefinition& def = catalog[(root_idx + i) % catalog.size()];
        const Vec3Mm node_pos{site.origin_mm.x + specs[i].rel_offset.x, site.origin_mm.y + specs[i].rel_offset.y,
                              site.origin_mm.z + specs[i].rel_offset.z};
        const AabbMm box{Vec3Mm{node_pos.x + def.reservation_bounds.min.x, node_pos.y + def.reservation_bounds.min.y,
                                node_pos.z + def.reservation_bounds.min.z},
                         Vec3Mm{node_pos.x + def.reservation_bounds.max.x, node_pos.y + def.reservation_bounds.max.y,
                                node_pos.z + def.reservation_bounds.max.z}};

        const StableId inst_id = derive_stable_id(site.world_key, "ISLWE/CONSTRUCT/NODE", scope, i);
        const std::uint64_t res_id =
            (static_cast<std::uint64_t>(site.world_id.hi ^ inst_id.hi) << 32) ^ static_cast<std::uint64_t>(w[0]);
        world::SpatialAnchor anc{inst_id, specs[i].role, box, 120u};
        if (!anchors.try_reserve(anc)) {
            return std::unexpected(
                Error{FailureKind::UnsatisfiableConstraint, "CONSTRUCT-ANCHOR-CONFLICT",
                      "Attributed grammar node conflicted with existing SpatialAnchorChannel reservation"});
        }

        MotifInstance mi{};
        mi.instance_id = inst_id;
        mi.motif_id = def.id;
        mi.world_id = site.world_id;
        mi.reservation_id = res_id;
        mi.origin_mm = node_pos;
        mi.world_bounds = box;
        mi.provenance_epoch = site.epoch;
        mi.culture = site.culture;

        res.nodes.push_back(GrammarNode{i, specs[i].role, std::move(mi), specs[i].locked});
        res.reserved_ids.push_back(res_id);
        if (i > 0u) {
            res.edges.push_back(GrammarEdge{0u, i, i, specs[i].caps});
        }
    }
    return res;
}

SolveReport solve_constraints(std::vector<ConstraintVar> vars, std::vector<HardConstraint> hard_constraints,
                              std::vector<SoftObjective> soft_objectives, const world::LockChannel& locks,
                              std::uint64_t expected_snapshot_gen, std::uint64_t current_snapshot_gen,
                              SolveBudget budget, std::uint32_t algorithm_id) {
    SolveReport rep{};
    if (expected_snapshot_gen != current_snapshot_gen) {
        rep.outcome = SolveOutcome::StaleSnapshot;
        rep.solved_vars = std::move(vars);
        return rep;
    }

    budget.max_evaluations = std::clamp<std::uint32_t>(budget.max_evaluations, 1u, 4096u);
    budget.max_sweeps = std::clamp<std::uint32_t>(budget.max_sweeps, 1u, 64u);
    budget.max_candidates = std::clamp<std::uint32_t>(budget.max_candidates, 1u, 256u);

    std::sort(vars.begin(), vars.end(),
              [](const ConstraintVar& a, const ConstraintVar& b) { return a.var_id < b.var_id; });
    std::unordered_map<std::uint64_t, std::size_t> idx_map;
    idx_map.reserve(vars.size());
    for (std::size_t i = 0; i < vars.size(); ++i) {
        vars[i].value = std::clamp(vars[i].value, vars[i].min_val, vars[i].max_val);
        vars[i].step = std::max<std::int64_t>(1LL, vars[i].step);
        idx_map[vars[i].var_id] = i;
    }

    // Apply Hard locks from LockChannel (§4.1 #21, §10.1)
    for (const auto& lk : locks.locks) {
        if (lk.strength != world::LockStrength::Hard) continue;
        for (auto& v : vars) {
            if (v.target_id == lk.scope_id || v.target_id == lk.lock_id) {
                v.hard_locked = true;
            }
        }
    }

    std::sort(hard_constraints.begin(), hard_constraints.end(),
              [](const HardConstraint& a, const HardConstraint& b) {
                  if (a.priority_class != b.priority_class) return a.priority_class > b.priority_class;
                  return a.constraint_id < b.constraint_id;
              });
    std::sort(soft_objectives.begin(), soft_objectives.end(), [](const SoftObjective& a, const SoftObjective& b) {
        if (a.priority_class != b.priority_class) return a.priority_class > b.priority_class;
        return a.objective_id < b.objective_id;
    });

    for (const auto& v : vars) {
        if (v.min_val > v.max_val) {
            rep.outcome = SolveOutcome::Unsatisfiable;
            rep.solved_vars = std::move(vars);
            return rep;
        }
    }

    std::vector<Blake3Hash> seen_digests;
    Blake3Hash prev_digest = hash_solver_state(vars);
    seen_digests.push_back(prev_digest);

    for (std::uint32_t sweep = 0; sweep < budget.max_sweeps; ++sweep) {
        ++rep.sweeps_used;
        bool hard_changed = false;
        bool soft_changed = false;

        // 1. Project HARD constraints onto unlocked variables; NEVER relax hard predicates!
        for (const auto& hc : hard_constraints) {
            if (rep.evaluations_used >= budget.max_evaluations) {
                rep.outcome = SolveOutcome::BudgetExceeded;
                rep.final_state_digest = hash_solver_state(vars);
                rep.solved_vars = std::move(vars);
                return rep;
            }
            ++rep.evaluations_used;

            const auto ia_it = idx_map.find(hc.var_a);
            const auto ib_it = idx_map.find(hc.var_b);
            if (ia_it == idx_map.end() || ib_it == idx_map.end()) {
                rep.outcome = SolveOutcome::Unsatisfiable;
                rep.violated_hard_constraints.push_back(hc.constraint_id);
                rep.solved_vars = std::move(vars);
                return rep;
            }
            auto& va = vars[ia_it->second];
            auto& vb = vars[ib_it->second];
            if (hard_satisfied(hc, idx_map, vars)) continue;

            if (hc.var_a == hc.var_b) {
                if (va.hard_locked) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                const std::int64_t lo = hc.is_equality ? hc.min_delta : hc.min_delta;
                const std::int64_t hi = hc.is_equality ? hc.min_delta : hc.max_delta;
                const std::int64_t target = std::clamp(va.value, lo, hi);
                if (target < va.min_val || target > va.max_val) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                if (va.value != target) {
                    va.value = target;
                    hard_changed = true;
                }
            } else {
                const std::int64_t lo = hc.min_delta;
                const std::int64_t hi = hc.is_equality ? hc.min_delta : hc.max_delta;
                if (lo > hi) {
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
                if (!vb.hard_locked) {
                    const std::int64_t desired_b = std::clamp(vb.value, va.value + lo, va.value + hi);
                    const std::int64_t clamped_b = std::clamp(desired_b, vb.min_val, vb.max_val);
                    if (clamped_b - va.value >= lo && clamped_b - va.value <= hi) {
                        if (vb.value != clamped_b) {
                            vb.value = clamped_b;
                            hard_changed = true;
                        }
                        continue;
                    }
                }
                if (!va.hard_locked) {
                    const std::int64_t desired_a = std::clamp(va.value, vb.value - hi, vb.value - lo);
                    const std::int64_t clamped_a = std::clamp(desired_a, va.min_val, va.max_val);
                    if (vb.value - clamped_a >= lo && vb.value - clamped_a <= hi) {
                        if (va.value != clamped_a) {
                            va.value = clamped_a;
                            hard_changed = true;
                        }
                        continue;
                    }
                }
                if (!hard_satisfied(hc, idx_map, vars)) {
                    // Try moving both unlocked variables minimally toward mutual feasibility
                    if (!va.hard_locked && !vb.hard_locked) {
                        const std::int64_t mid_b = std::clamp(va.value + lo, vb.min_val, vb.max_val);
                        const std::int64_t mid_a = std::clamp(mid_b - lo, va.min_val, va.max_val);
                        if (mid_b - mid_a >= lo && mid_b - mid_a <= hi) {
                            va.value = mid_a;
                            vb.value = mid_b;
                            hard_changed = true;
                            continue;
                        }
                    }
                    rep.outcome = SolveOutcome::Unsatisfiable;
                    rep.violated_hard_constraints.push_back(hc.constraint_id);
                    rep.solved_vars = std::move(vars);
                    return rep;
                }
            }
        }

        // Check all hard constraints before optimizing soft objectives
        bool all_hard_ok = true;
        rep.violated_hard_constraints.clear();
        for (const auto& hc : hard_constraints) {
            if (!hard_satisfied(hc, idx_map, vars)) {
                all_hard_ok = false;
                rep.violated_hard_constraints.push_back(hc.constraint_id);
            }
        }

        // 2. Lexicographic soft objective refinement preserving ALL satisfied hard constraints
        if (all_hard_ok) {
            std::uint32_t cand_count = 0u;
            for (const auto& so : soft_objectives) {
                if (cand_count >= budget.max_candidates || rep.evaluations_used >= budget.max_evaluations) break;
                const auto it = idx_map.find(so.var_id);
                if (it == idx_map.end()) continue;
                auto& v = vars[it->second];
                if (v.hard_locked || v.value == so.target_value) continue;

                const std::int64_t dir = (so.target_value > v.value) ? +1LL : -1LL;
                const std::int64_t diff = std::abs(so.target_value - v.value);
                const std::int64_t delta = dir * std::min(diff, v.step);
                const std::int64_t old_v = v.value;
                const std::int64_t cand_v = std::clamp(old_v + delta, v.min_val, v.max_val);
                if (cand_v == old_v) continue;

                ++cand_count;
                ++rep.evaluations_used;
                v.value = cand_v;
                bool ok = true;
                for (const auto& hc : hard_constraints) {
                    if ((hc.var_a == v.var_id || hc.var_b == v.var_id) && !hard_satisfied(hc, idx_map, vars)) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    soft_changed = true;
                } else {
                    v.value = old_v;
                }
            }
        }

        const Blake3Hash cur_digest = hash_solver_state(vars);
        if (all_hard_ok && !hard_changed && !soft_changed) {
            rep.outcome = SolveOutcome::Converged;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            for (std::size_t i = 0; i < rep.solved_vars.size(); ++i) {
                const auto& sv = rep.solved_vars[i];
                world::StateProposal prop{};
                prop.proposer_id = StableId{algorithm_id, sv.var_id};
                prop.scope_id = sv.target_id.is_null() ? StableId{sv.channel_id, sv.var_id} : sv.target_id;
                prop.priority = 100u;
                prop.sequence = i + 1u;
                prop.payload_tag = "constraint_solver_var";
                prop.payload_bytes.resize(16u);
                encode_u64_le(prop.payload_bytes.data() + 0u, sv.var_id);
                encode_i64_le(prop.payload_bytes.data() + 8u, sv.value);
                rep.proposals.push_back(std::move(prop));
            }
            return rep;
        }

        // Cycle check via per-sweep BLAKE3 state digest (§10.1 #2)
        if (cur_digest == prev_digest && !all_hard_ok) {
            rep.outcome = SolveOutcome::Unsatisfiable;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            return rep;
        }
        for (std::size_t i = 0; i + 1u < seen_digests.size(); ++i) {
            if (seen_digests[i] == cur_digest) {
                rep.outcome = SolveOutcome::CycleDetected;
                rep.final_state_digest = cur_digest;
                rep.solved_vars = std::move(vars);
                return rep;
            }
        }
        seen_digests.push_back(cur_digest);
        prev_digest = cur_digest;

        if (rep.evaluations_used >= budget.max_evaluations) {
            rep.outcome = SolveOutcome::BudgetExceeded;
            rep.final_state_digest = cur_digest;
            rep.solved_vars = std::move(vars);
            return rep;
        }
    }

    rep.outcome = SolveOutcome::BudgetExceeded;
    rep.final_state_digest = hash_solver_state(vars);
    rep.solved_vars = std::move(vars);
    return rep;
}

} // namespace islwe::generation::constructed
