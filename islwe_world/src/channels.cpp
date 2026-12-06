#include "islwe/world/channels.hpp"

#include <algorithm>

namespace islwe::world {

bool SpatialAnchorChannel::intersects_any(const AabbMm& box) const noexcept {
    for (const auto& a : anchors) {
        if (a.bounds.intersects(box)) return true;
    }
    return false;
}

bool SpatialAnchorChannel::try_reserve(const SpatialAnchor& anchor) {
    if (intersects_any(anchor.bounds)) return false;
    anchors.push_back(anchor);
    return true;
}

std::uint64_t HistoryChannel::append_event(WorldTime t, WorldEventType type, StableId actor, StableId target,
                                           ChunkCoord3D chunk, Vec3Mm pos, std::string summary) {
    const std::uint64_t seq = next_seq++;
    events.push_back(WorldEvent{seq, t, type, actor, target, chunk, pos, std::move(summary)});
    return seq;
}

ProposalResolution resolve_proposals_deterministic(std::vector<StateProposal> proposals) {
    // Strictly sort by (priority DESC, proposer_id ASC, sequence ASC) (§5.2)
    std::sort(proposals.begin(), proposals.end(), [](const StateProposal& a, const StateProposal& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        if (a.proposer_id != b.proposer_id) return a.proposer_id < b.proposer_id;
        return a.sequence < b.sequence;
    });

    ProposalResolution res{};
    std::vector<AabbMm> reserved;
    for (auto& p : proposals) {
        bool conflict = false;
        if (p.exclusive_spatial) {
            for (const auto& box : reserved) {
                if (box.intersects(p.conflict_aabb)) {
                    conflict = true;
                    break;
                }
            }
        }
        if (conflict) {
            res.rejected.push_back(std::move(p));
        } else {
            if (p.exclusive_spatial) reserved.push_back(p.conflict_aabb);
            res.accepted.push_back(std::move(p));
        }
    }
    return res;
}

World World::create(const Seed128& seed, const config::RuleStack& rules) {
    World w{};
    w.Omega.master_seed = seed;
    w.Omega.world_key = derive_world_key(seed);
    w.Omega.rules = rules;
    w.Omega.rules.master_seed = seed;
    config::recompute_hashes(w.Omega.rules);
    w.Omega.world_id = derive_stable_id(w.Omega.world_key, "ISLWE/WORLD-ID/v1", seed, 0u);
    w.Omega.now = WorldTime{0};
    return w;
}

void World::drop_derivable_caches() {
    Gcal.chunk_cache.clear();
    Phi.chunks.clear();
    Gamma.nodes.clear();
    Gamma.edges.clear();
    N.cached_portal_edges = 0;
    M.chunks.clear();
    Psi.chunks.clear();
    S.chunks.clear();
}

Blake3Hash World::compute_authoritative_hash() const {
    std::vector<std::uint8_t> buf;
    buf.reserve(4096);

    // Omega (uses identity_hash + gameplay_hash, NEVER presentation_hash)
    append_stable_id_le(buf, Omega.world_id);
    buf.insert(buf.end(), Omega.master_seed.begin(), Omega.master_seed.end());
    buf.insert(buf.end(), Omega.rules.identity_hash.begin(), Omega.rules.identity_hash.end());
    buf.insert(buf.end(), Omega.rules.gameplay_hash.begin(), Omega.rules.gameplay_hash.end());
    append_i64_le(buf, Omega.now.ticks);

    // Hcal
    append_u64_le(buf, Hcal.chambers.size());
    for (const auto& ch : Hcal.chambers) {
        append_stable_id_le(buf, ch.id);
        append_i64_le(buf, ch.water_mL);
        append_i64_le(buf, ch.capacity_mL);
        append_i32_le(buf, ch.pH_q8);
        append_i32_le(buf, ch.temperature_mK);
        append_i32_le(buf, ch.pressure_Pa);
        append_i32_le(buf, ch.silt_turbidity_q16);
        for (int z = 0; z < 3; ++z) {
            for (int s = 0; s < 8; ++s) {
                append_i64_le(buf, ch.gas_umol[z][s]);
            }
        }
    }
    append_i64_le(buf, Hcal.conserved_vapor_sink_mL);
    append_i64_le(buf, Hcal.conserved_co2_sink_g);
    if (!Hcal.gas_grids.empty()) {
        append_u64_le(buf, Hcal.gas_grids.size());
        for (const auto& [cc, gg] : Hcal.gas_grids) {
            append_i64_le(buf, cc.x);
            append_i64_le(buf, cc.y);
            append_i64_le(buf, cc.z);
            append_i32_le(buf, gg.draft_vx_mm_s);
            append_i32_le(buf, gg.draft_vz_mm_s);
            for (const auto& cell : gg.gas_umol) {
                for (std::int64_t m : cell)
                    append_i64_le(buf, m);
            }
        }
    }

    // Dcal
    append_u64_le(buf, Dcal.sdf_edits.size());
    for (const auto& [cc, edits] : Dcal.sdf_edits) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u64_le(buf, edits.size());
        for (const auto& e : edits) {
            buf.push_back(static_cast<std::uint8_t>(e.kind));
            append_i64_le(buf, e.local_center_mm.x);
            append_i64_le(buf, e.local_center_mm.y);
            append_i64_le(buf, e.local_center_mm.z);
            append_i32_le(buf, e.radius_mm);
            append_u16_le(buf, e.mat_id);
            append_i64_le(buf, e.tick);
        }
    }
    append_u64_le(buf, Dcal.chalk_blazes.size());
    append_u64_le(buf, Dcal.guidelines.size());

    // A (Anchors)
    append_u64_le(buf, A.anchors.size());
    for (const auto& a : A.anchors) {
        append_stable_id_le(buf, a.id);
        append_i64_le(buf, a.bounds.min.x);
        append_i64_le(buf, a.bounds.min.y);
        append_i64_le(buf, a.bounds.min.z);
        append_i64_le(buf, a.bounds.max.x);
        append_i64_le(buf, a.bounds.max.y);
        append_i64_le(buf, a.bounds.max.z);
    }

    // E (Entities)
    append_u64_le(buf, E.entities.size());
    for (const auto& e : E.entities) {
        append_stable_id_le(buf, e.id);
        buf.push_back(static_cast<std::uint8_t>(e.kind));
        append_i64_le(buf, e.pos.x_mm);
        append_i64_le(buf, e.pos.y_mm);
        append_i64_le(buf, e.pos.z_mm);
        buf.push_back(e.posture);
        append_i32_le(buf, e.health_hp);
        append_i32_le(buf, e.pulmonary_o2_ms);
        append_i64_le(buf, e.credits);
    }

    // Theta (History + Artifact Custody)
    append_u64_le(buf, Theta.events.size());
    for (const auto& ev : Theta.events) {
        append_u64_le(buf, ev.sequence);
        append_i64_le(buf, ev.timestamp.ticks);
        buf.push_back(static_cast<std::uint8_t>(ev.type));
        append_stable_id_le(buf, ev.actor_id);
        append_stable_id_le(buf, ev.target_id);
    }
    append_u64_le(buf, Theta.artifacts.size());
    for (const auto& art : Theta.artifacts) {
        append_stable_id_le(buf, art.artifact_id);
        append_stable_id_le(buf, art.current_custodian);
        append_i64_le(buf, art.current_pos_mm.x);
        append_i64_le(buf, art.current_pos_mm.y);
        append_i64_le(buf, art.current_pos_mm.z);
    }

    // Kappa
    append_u64_le(buf, Kappa.agent_knowledge.size());
    for (const auto& [aid, ak] : Kappa.agent_knowledge) {
        append_stable_id_le(buf, aid);
        append_u64_le(buf, ak.beliefs.size());
        append_u64_le(buf, ak.maps.size());
    }

    // Lambda
    append_u64_le(buf, Lambda.regions.size());
    for (const auto& [cc, reg] : Lambda.regions) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        for (std::int64_t b : reg.biomass_mg)
            append_i64_le(buf, b);
    }

    // Xi
    append_u64_le(buf, Xi.holds.size());
    for (const auto& h : Xi.holds) {
        append_stable_id_le(buf, h.hold_id);
        append_i64_le(buf, h.credits);
        for (std::int64_t u : h.goods_units)
            append_i64_le(buf, u);
    }
    append_u64_le(buf, Xi.caravans.size());
    append_i64_le(buf, Xi.total_crafted_recipes);

    // Sigma
    append_u64_le(buf, Sigma.factions.size());
    append_u64_le(buf, Sigma.expeditions.size());
    for (const auto& ex : Sigma.expeditions) {
        append_stable_id_le(buf, ex.charter_id);
        buf.push_back(ex.trapped ? 1u : 0u);
        buf.push_back(ex.rescue_dispatched ? 1u : 0u);
    }

    // Rho
    append_u64_le(buf, Rho.spans.size());
    for (const auto& sp : Rho.spans) {
        append_stable_id_le(buf, sp.id);
        append_i64_le(buf, sp.safety_factor_q16);
        buf.push_back(sp.collapsed ? 1u : 0u);
    }

    // Rcal
    append_u64_le(buf, Rcal.regions.size());
    for (const auto& [cc, rr] : Rcal.regions) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        buf.push_back(static_cast<std::uint8_t>(rr.tier));
        append_i64_le(buf, rr.stock_water_mL);
        append_i64_le(buf, rr.stock_biomass_mg);
        append_i64_le(buf, rr.stock_goods_g);
        append_i64_le(buf, rr.stock_credits);
    }

    return blake3_hash(buf);
}

JsonValue World::summarize_canonical() const {
    JsonValue j = JsonValue::object();
    j["world_id_hi"] = static_cast<std::int64_t>(Omega.world_id.hi);
    j["world_id_lo"] = static_cast<std::int64_t>(Omega.world_id.lo);
    j["tick"] = Omega.now.ticks;
    j["identity_hash"] = hex_encode(Omega.rules.identity_hash);
    j["gameplay_hash"] = hex_encode(Omega.rules.gameplay_hash);
    j["authoritative_hash"] = hex_encode(compute_authoritative_hash());
    j["hydro_chambers"] = static_cast<std::int64_t>(Hcal.chambers.size());
    j["entities"] = static_cast<std::int64_t>(E.entities.size());
    j["history_events"] = static_cast<std::int64_t>(Theta.events.size());
    j["artifacts"] = static_cast<std::int64_t>(Theta.artifacts.size());
    j["holds"] = static_cast<std::int64_t>(Xi.holds.size());
    j["factions"] = static_cast<std::int64_t>(Sigma.factions.size());
    j["spans"] = static_cast<std::int64_t>(Rho.spans.size());
    j["ecology_regions"] = static_cast<std::int64_t>(Lambda.regions.size());
    return j;
}

} // namespace islwe::world
