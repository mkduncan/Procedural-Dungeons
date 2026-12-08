#include "islwe/world/channels.hpp"

#include <algorithm>

namespace islwe::world {

namespace {

inline constexpr std::array<CultureProfile, 3> kReferenceCultures = {{
    {CultureId::Delver,
     "Delver",
     "Mining Guild",
     {"Khar-Dum", "Varn-Hold", "Durn-Delve"},
     0u,
     0u,
     92u,
     110u,
     8u,
     5u},
    {CultureId::Deepfolk,
     "Deepfolk",
     "Cistern Conclave",
     {"Sael-Vora", "Thul-Nai", "Orel-Vein"},
     1u,
     1u,
     78u,
     123u,
     2u,
     10u},
    {CultureId::Wardens,
     "Wardens",
     "Vault Watch",
     {"Ironwatch", "Deepgate", "Stoneward"},
     2u,
     2u,
     84u,
     98u,
     9u,
     16u},
}};

} // namespace

const std::array<CultureProfile, 3>& reference_cultures() noexcept {
    return kReferenceCultures;
}

const CultureProfile& culture_profile(CultureId id) noexcept {
    const auto idx = static_cast<std::size_t>(id);
    return (idx < kReferenceCultures.size()) ? kReferenceCultures[idx] : kReferenceCultures[0];
}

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
    // Strictly stable-sort by (priority DESC, proposer_id ASC, sequence ASC, scope_id ASC, payload_tag ASC) (§5.2, AP2-B10)
    std::stable_sort(proposals.begin(), proposals.end(), [](const StateProposal& a, const StateProposal& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        if (a.proposer_id != b.proposer_id) return a.proposer_id < b.proposer_id;
        if (a.sequence != b.sequence) return a.sequence < b.sequence;
        if (a.scope_id != b.scope_id) return a.scope_id < b.scope_id;
        return a.payload_tag < b.payload_tag;
    });

    ProposalResolution res{};
    std::vector<AabbMm> reserved_exclusive;
    std::vector<AabbMm> claimed_any;
    for (auto& p : proposals) {
        bool conflict = false;
        const bool has_box = !p.conflict_aabb.empty();
        if (has_box) {
            // Reject ANY proposal (exclusive OR non-exclusive) overlapping an already-accepted exclusive AABB
            for (const auto& box : reserved_exclusive) {
                if (box.intersects(p.conflict_aabb)) {
                    conflict = true;
                    break;
                }
            }
            // Reject an exclusive proposal overlapping a higher-priority accepted non-empty spatial claim
            if (!conflict && p.exclusive_spatial) {
                for (const auto& box : claimed_any) {
                    if (box.intersects(p.conflict_aabb)) {
                        conflict = true;
                        break;
                    }
                }
            }
        }
        if (conflict) {
            res.rejected.push_back(std::move(p));
        } else {
            if (has_box) {
                claimed_any.push_back(p.conflict_aabb);
                if (p.exclusive_spatial) reserved_exclusive.push_back(p.conflict_aabb);
            }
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
        append_i64_le(buf, ch.chunk.x);
        append_i64_le(buf, ch.chunk.y);
        append_i64_le(buf, ch.chunk.z);
        append_i64_le(buf, ch.floor_y_mm);
        append_i64_le(buf, ch.ceil_y_mm);
        append_i64_le(buf, ch.water_mL);
        append_i64_le(buf, ch.capacity_mL);
        append_i32_le(buf, ch.pH_q8);
        append_i32_le(buf, ch.temperature_mK);
        append_i32_le(buf, ch.pressure_Pa);
        append_i32_le(buf, ch.silt_turbidity_q16);
        append_i32_le(buf, ch.scent_intensity_q16);
        append_i64_le(buf, ch.scent_source_chunk.x);
        append_i64_le(buf, ch.scent_source_chunk.y);
        append_i64_le(buf, ch.scent_source_chunk.z);
        buf.push_back(static_cast<std::uint8_t>((ch.sealed ? 1u : 0u) | (ch.vented ? 2u : 0u) |
                                                (ch.exposes_sulfide ? 4u : 0u) | (ch.exposes_coal ? 8u : 0u)));
        for (int z = 0; z < 3; ++z) {
            for (int s = 0; s < 8; ++s) {
                append_i64_le(buf, ch.gas_umol[z][s]);
            }
        }
    }
    append_u64_le(buf, Hcal.conduits.size());
    for (const auto& cd : Hcal.conduits) {
        append_u32_le(buf, cd.node_a);
        append_u32_le(buf, cd.node_b);
        buf.push_back(static_cast<std::uint8_t>(cd.model));
        append_i64_le(buf, cd.crest_y_mm);
        append_i64_le(buf, cd.conductance);
        append_u16_le(buf, cd.aperture_u16);
        append_i64_le(buf, cd.air_conductance);
        append_i64_le(buf, cd.last_water_flux_mL);
        append_i64_le(buf, cd.last_air_flux_mL);
    }
    append_i64_le(buf, Hcal.barometric_phase_ticks);
    append_i64_le(buf, Hcal.conserved_vapor_sink_mL);
    append_i64_le(buf, Hcal.conserved_co2_sink_g);
    append_u64_le(buf, Hcal.surge_grids.size());
    for (const auto& [cc, sg] : Hcal.surge_grids) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u32_le(buf, sg.target_sump_node);
        buf.push_back(sg.active ? 1u : 0u);
        for (std::size_t i = 0; i < sg.floor_mm.size(); ++i) {
            append_i32_le(buf, sg.floor_mm[i]);
            append_i64_le(buf, sg.water_mL[i]);
            append_i32_le(buf, sg.flux_n_mL[i]);
            append_i32_le(buf, sg.flux_s_mL[i]);
            append_i32_le(buf, sg.flux_e_mL[i]);
            append_i32_le(buf, sg.flux_w_mL[i]);
        }
    }
    append_u64_le(buf, Hcal.gas_grids.size());
    for (const auto& [cc, gg] : Hcal.gas_grids) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_u32_le(buf, gg.parent_chamber_idx);
        append_i32_le(buf, gg.draft_vx_mm_s);
        append_i32_le(buf, gg.draft_vz_mm_s);
        buf.push_back(gg.active ? 1u : 0u);
        for (const auto& cell : gg.gas_umol) {
            for (std::int64_t m : cell)
                append_i64_le(buf, m);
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
            append_i64_le(buf, e.half_extents_mm.x);
            append_i64_le(buf, e.half_extents_mm.y);
            append_i64_le(buf, e.half_extents_mm.z);
            append_i32_le(buf, e.radius_mm);
            append_u16_le(buf, e.mat_id);
            append_u32_le(buf, e.flags);
            append_i64_le(buf, e.tick);
        }
    }
    append_u64_le(buf, Dcal.sluice_apertures.size());
    for (const auto& [sid, ap] : Dcal.sluice_apertures) {
        append_stable_id_le(buf, sid);
        append_u16_le(buf, ap);
    }
    append_u64_le(buf, Dcal.door_states.size());
    for (const auto& [sid, open] : Dcal.door_states) {
        append_stable_id_le(buf, sid);
        buf.push_back(open ? 1u : 0u);
    }
    append_u64_le(buf, Dcal.chalk_blazes.size());
    for (const auto& cb : Dcal.chalk_blazes) {
        append_stable_id_le(buf, cb.id);
        append_i64_le(buf, cb.chunk.x);
        append_i64_le(buf, cb.chunk.y);
        append_i64_le(buf, cb.chunk.z);
        append_i64_le(buf, cb.local_mm.x);
        append_i64_le(buf, cb.local_mm.y);
        append_i64_le(buf, cb.local_mm.z);
        append_u32_le(buf, static_cast<std::uint32_t>(cb.symbol.size()));
        buf.insert(buf.end(), cb.symbol.begin(), cb.symbol.end());
        append_i64_le(buf, cb.tick);
    }
    append_u64_le(buf, Dcal.guidelines.size());
    for (const auto& gl : Dcal.guidelines) {
        append_stable_id_le(buf, gl.id);
        append_i64_le(buf, gl.start_mm.x);
        append_i64_le(buf, gl.start_mm.y);
        append_i64_le(buf, gl.start_mm.z);
        append_i64_le(buf, gl.end_mm.x);
        append_i64_le(buf, gl.end_mm.y);
        append_i64_le(buf, gl.end_mm.z);
        append_i32_le(buf, gl.length_mm);
    }
    append_u64_le(buf, Dcal.stelae.size());
    for (const auto& st : Dcal.stelae) {
        append_stable_id_le(buf, st.id);
        append_i64_le(buf, st.chunk.x);
        append_i64_le(buf, st.chunk.y);
        append_i64_le(buf, st.chunk.z);
        append_i64_le(buf, st.local_mm.x);
        append_i64_le(buf, st.local_mm.y);
        append_i64_le(buf, st.local_mm.z);
        append_u64_le(buf, st.event_seq);
        append_u32_le(buf, static_cast<std::uint32_t>(st.inscription.size()));
        buf.insert(buf.end(), st.inscription.begin(), st.inscription.end());
    }
    if (!Dcal.shoring_posts.empty()) {
        append_u32_le(buf, 0x54081E01u);
        append_u64_le(buf, Dcal.shoring_posts.size());
        for (const auto& sp : Dcal.shoring_posts) {
            append_stable_id_le(buf, sp.id);
            append_i64_le(buf, sp.chunk.x);
            append_i64_le(buf, sp.chunk.y);
            append_i64_le(buf, sp.chunk.z);
            append_i64_le(buf, sp.base_mm.x);
            append_i64_le(buf, sp.base_mm.y);
            append_i64_le(buf, sp.base_mm.z);
            append_i64_le(buf, sp.ceil_y_mm);
        }
    }

    // A (Anchors)
    append_u64_le(buf, A.anchors.size());
    for (const auto& a : A.anchors) {
        append_stable_id_le(buf, a.id);
        append_u32_le(buf, static_cast<std::uint32_t>(a.kind.size()));
        buf.insert(buf.end(), a.kind.begin(), a.kind.end());
        append_i64_le(buf, a.bounds.min.x);
        append_i64_le(buf, a.bounds.min.y);
        append_i64_le(buf, a.bounds.min.z);
        append_i64_le(buf, a.bounds.max.x);
        append_i64_le(buf, a.bounds.max.y);
        append_i64_le(buf, a.bounds.max.z);
        append_u32_le(buf, a.priority);
    }

    // E (Entities)
    append_u64_le(buf, E.entities.size());
    for (const auto& e : E.entities) {
        append_stable_id_le(buf, e.id);
        buf.push_back(static_cast<std::uint8_t>(e.kind));
        append_u32_le(buf, static_cast<std::uint32_t>(e.tag.size()));
        buf.insert(buf.end(), e.tag.begin(), e.tag.end());
        append_i64_le(buf, e.pos.x_mm);
        append_i64_le(buf, e.pos.y_mm);
        append_i64_le(buf, e.pos.z_mm);
        append_i64_le(buf, e.vel_mm_s.x);
        append_i64_le(buf, e.vel_mm_s.y);
        append_i64_le(buf, e.vel_mm_s.z);
        append_i32_le(buf, e.yaw_mdeg);
        append_i32_le(buf, e.pitch_mdeg);
        buf.push_back(e.posture);
        append_i32_le(buf, e.health_hp);
        append_i32_le(buf, e.stamina_ms);
        append_i32_le(buf, e.pulmonary_o2_ms);
        buf.push_back(static_cast<std::uint8_t>((e.lantern_lit ? 1u : 0u) | (e.safety_lamp_intact ? 2u : 0u)));
        append_stable_id_le(buf, e.faction_id);
        for (std::int64_t u : e.inventory_units)
            append_i64_le(buf, u);
        append_i64_le(buf, e.credits);
    }

    // Theta (History + Artifact Custody)
    append_u64_le(buf, Theta.next_seq);
    append_u64_le(buf, Theta.events.size());
    for (const auto& ev : Theta.events) {
        append_u64_le(buf, ev.sequence);
        append_i64_le(buf, ev.timestamp.ticks);
        buf.push_back(static_cast<std::uint8_t>(ev.type));
        append_stable_id_le(buf, ev.actor_id);
        append_stable_id_le(buf, ev.target_id);
        append_i64_le(buf, ev.location_chunk.x);
        append_i64_le(buf, ev.location_chunk.y);
        append_i64_le(buf, ev.location_chunk.z);
        append_i64_le(buf, ev.location_mm.x);
        append_i64_le(buf, ev.location_mm.y);
        append_i64_le(buf, ev.location_mm.z);
        append_u32_le(buf, static_cast<std::uint32_t>(ev.summary.size()));
        buf.insert(buf.end(), ev.summary.begin(), ev.summary.end());
    }
    append_u64_le(buf, Theta.artifacts.size());
    for (const auto& art : Theta.artifacts) {
        append_stable_id_le(buf, art.artifact_id);
        append_u32_le(buf, static_cast<std::uint32_t>(art.name.size()));
        buf.insert(buf.end(), art.name.begin(), art.name.end());
        append_i64_le(buf, art.forged_at.ticks);
        append_stable_id_le(buf, art.current_custodian);
        append_i64_le(buf, art.current_chunk.x);
        append_i64_le(buf, art.current_chunk.y);
        append_i64_le(buf, art.current_chunk.z);
        append_i64_le(buf, art.current_pos_mm.x);
        append_i64_le(buf, art.current_pos_mm.y);
        append_i64_le(buf, art.current_pos_mm.z);
        append_u64_le(buf, art.event_chain.size());
        for (std::uint64_t seq : art.event_chain)
            append_u64_le(buf, seq);
    }

    // Kappa
    append_u64_le(buf, Kappa.agent_knowledge.size());
    for (const auto& [aid, ak] : Kappa.agent_knowledge) {
        append_stable_id_le(buf, aid);
        append_u64_le(buf, ak.beliefs.size());
        for (const auto& bl : ak.beliefs) {
            append_stable_id_le(buf, bl.subject_id);
            append_i64_le(buf, bl.believed_chunk.x);
            append_i64_le(buf, bl.believed_chunk.y);
            append_i64_le(buf, bl.believed_chunk.z);
            append_u32_le(buf, static_cast<std::uint32_t>(bl.claim.size()));
            buf.insert(buf.end(), bl.claim.begin(), bl.claim.end());
            append_i32_le(buf, bl.confidence_q16);
            append_i64_le(buf, bl.last_updated.ticks);
            buf.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(buf, ak.maps.size());
        for (const auto& mp : ak.maps) {
            append_stable_id_le(buf, mp.map_id);
            append_stable_id_le(buf, mp.author_id);
            append_i64_le(buf, mp.authored_at.ticks);
            append_u64_le(buf, mp.known_chunks.size());
            for (const auto& kc : mp.known_chunks) {
                append_i64_le(buf, kc.x);
                append_i64_le(buf, kc.y);
                append_i64_le(buf, kc.z);
            }
            append_u64_le(buf, mp.annotations.size());
            for (const auto& ann : mp.annotations) {
                append_u32_le(buf, static_cast<std::uint32_t>(ann.size()));
                buf.insert(buf.end(), ann.begin(), ann.end());
            }
            buf.push_back(mp.contains_outdated_drift ? 1u : 0u);
        }
        append_u64_le(buf, ak.visited_chunks.size());
        for (const auto& vc : ak.visited_chunks) {
            append_i64_le(buf, vc.x);
            append_i64_le(buf, vc.y);
            append_i64_le(buf, vc.z);
        }
    }
    append_u64_le(buf, Kappa.faction_knowledge.size());
    for (const auto& [fid, fk] : Kappa.faction_knowledge) {
        append_stable_id_le(buf, fid);
        append_u64_le(buf, fk.beliefs.size());
        for (const auto& bl : fk.beliefs) {
            append_stable_id_le(buf, bl.subject_id);
            append_i64_le(buf, bl.believed_chunk.x);
            append_i64_le(buf, bl.believed_chunk.y);
            append_i64_le(buf, bl.believed_chunk.z);
            append_u32_le(buf, static_cast<std::uint32_t>(bl.claim.size()));
            buf.insert(buf.end(), bl.claim.begin(), bl.claim.end());
            append_i32_le(buf, bl.confidence_q16);
            append_i64_le(buf, bl.last_updated.ticks);
            buf.push_back(bl.stale_or_distorted ? 1u : 0u);
        }
        append_u64_le(buf, fk.visited_chunks.size());
        for (const auto& vc : fk.visited_chunks) {
            append_i64_le(buf, vc.x);
            append_i64_le(buf, vc.y);
            append_i64_le(buf, vc.z);
        }
    }
    append_u64_le(buf, Kappa.in_flight_rumors.size());
    for (const auto& rm : Kappa.in_flight_rumors) {
        append_stable_id_le(buf, rm.origin_agent);
        append_stable_id_le(buf, rm.origin_faction);
        append_stable_id_le(buf, rm.target_faction);
        append_u32_le(buf, static_cast<std::uint32_t>(rm.claim.size()));
        buf.insert(buf.end(), rm.claim.begin(), rm.claim.end());
        append_i64_le(buf, rm.chunk.x);
        append_i64_le(buf, rm.chunk.y);
        append_i64_le(buf, rm.chunk.z);
        append_i64_le(buf, rm.target_chunk.x);
        append_i64_le(buf, rm.target_chunk.y);
        append_i64_le(buf, rm.target_chunk.z);
        append_i32_le(buf, rm.hops);
        append_i64_le(buf, rm.transit_ticks_remaining);
        append_i32_le(buf, rm.confidence_q16);
        append_i64_le(buf, rm.emitted_at.ticks);
    }

    // Lambda
    append_u64_le(buf, Lambda.regions.size());
    for (const auto& [cc, reg] : Lambda.regions) {
        append_i64_le(buf, cc.x);
        append_i64_le(buf, cc.y);
        append_i64_le(buf, cc.z);
        append_i64_le(buf, reg.e_sulfide_iron);
        append_i64_le(buf, reg.e_serpentinization_h2);
        append_i64_le(buf, reg.e_radiolysis);
        append_i64_le(buf, reg.e_detritus);
        for (std::int64_t b : reg.biomass_mg)
            append_i64_le(buf, b);
        append_i64_le(buf, reg.cumulative_geochem_input_mg);
        append_i64_le(buf, reg.detritus_respiration_sink_mg);
        append_i64_le(buf, reg.mycelial_vibration_tick);
        append_i64_le(buf, reg.mycelial_vibration_src.x);
        append_i64_le(buf, reg.mycelial_vibration_src.y);
        append_i64_le(buf, reg.mycelial_vibration_src.z);
    }

    // Xi
    append_u64_le(buf, Xi.holds.size());
    for (const auto& h : Xi.holds) {
        append_stable_id_le(buf, h.hold_id);
        append_i64_le(buf, h.chunk.x);
        append_i64_le(buf, h.chunk.y);
        append_i64_le(buf, h.chunk.z);
        append_u32_le(buf, static_cast<std::uint32_t>(h.name.size()));
        buf.insert(buf.end(), h.name.begin(), h.name.end());
        append_i64_le(buf, h.credits);
        for (std::int64_t u : h.goods_units)
            append_i64_le(buf, u);
    }
    append_u64_le(buf, Xi.caravans.size());
    for (const auto& cv : Xi.caravans) {
        append_stable_id_le(buf, cv.caravan_id);
        append_stable_id_le(buf, cv.from_hold);
        append_stable_id_le(buf, cv.to_hold);
        buf.push_back(cv.good_id);
        append_i64_le(buf, cv.units);
        append_i64_le(buf, cv.remaining_ticks);
        append_i64_le(buf, cv.current_chunk.x);
        append_i64_le(buf, cv.current_chunk.y);
        append_i64_le(buf, cv.current_chunk.z);
        append_u64_le(buf, cv.route.size());
        for (const auto& rc : cv.route) {
            append_i64_le(buf, rc.x);
            append_i64_le(buf, rc.y);
            append_i64_le(buf, rc.z);
        }
        append_u64_le(buf, cv.route_index);
        buf.push_back(cv.returning ? 1u : 0u);
    }
    append_u64_le(buf, Xi.active_jobs.size());
    for (const auto& jb : Xi.active_jobs) {
        append_stable_id_le(buf, jb.job_id);
        append_u64_le(buf, jb.hold_index);
        buf.push_back(jb.recipe_id);
        append_i64_le(buf, jb.remaining_ticks);
        append_i64_le(buf, jb.committed_input_mass_g);
    }
    append_i64_le(buf, Xi.total_crafted_recipes);

    // Sigma
    append_u64_le(buf, Sigma.factions.size());
    for (const auto& f : Sigma.factions) {
        append_stable_id_le(buf, f.id);
        append_u32_le(buf, static_cast<std::uint32_t>(f.name.size()));
        buf.insert(buf.end(), f.name.begin(), f.name.end());
        buf.push_back(static_cast<std::uint8_t>(f.culture));
        append_stable_id_le(buf, f.home_hold);
        append_i32_le(buf, f.relation_to_player);
    }
    append_u64_le(buf, Sigma.expeditions.size());
    for (const auto& ex : Sigma.expeditions) {
        append_stable_id_le(buf, ex.charter_id);
        append_stable_id_le(buf, ex.hold_id);
        append_u64_le(buf, ex.members.size());
        for (const auto& mem : ex.members)
            append_stable_id_le(buf, mem);
        append_u64_le(buf, ex.filed_route.size());
        for (const auto& rc : ex.filed_route) {
            append_i64_le(buf, rc.x);
            append_i64_le(buf, rc.y);
            append_i64_le(buf, rc.z);
        }
        append_i64_le(buf, ex.departed_at.ticks);
        append_i64_le(buf, ex.expected_return.ticks);
        append_i64_le(buf, ex.grace_ticks);
        buf.push_back(static_cast<std::uint8_t>((ex.trapped ? 1u : 0u) | (ex.returned ? 2u : 0u) |
                                                (ex.rescue_dispatched ? 4u : 0u)));
        append_stable_id_le(buf, ex.rescue_charter_id);
    }

    // Rho
    append_u64_le(buf, Rho.spans.size());
    for (const auto& sp : Rho.spans) {
        append_stable_id_le(buf, sp.id);
        append_i64_le(buf, sp.chunk.x);
        append_i64_le(buf, sp.chunk.y);
        append_i64_le(buf, sp.chunk.z);
        append_i64_le(buf, sp.center_mm.x);
        append_i64_le(buf, sp.center_mm.y);
        append_i64_le(buf, sp.center_mm.z);
        buf.push_back(sp.rock_unit_id);
        append_i32_le(buf, sp.gsi);
        append_i32_le(buf, sp.sigma_ci_mpa);
        append_i32_le(buf, sp.density_kg_m3);
        append_i32_le(buf, sp.span_mm);
        append_i32_le(buf, sp.arch_thickness_mm);
        append_i32_le(buf, sp.shoring_support_mm);
        append_i32_le(buf, sp.depth_m);
        append_i64_le(buf, sp.safety_factor_q16);
        buf.push_back(static_cast<std::uint8_t>((sp.collapsed ? 1u : 0u) | (sp.precursor_pop_emitted ? 2u : 0u) |
                                                (sp.rockburst_triggered ? 4u : 0u)));
        append_i32_le(buf, sp.iron_corrosion_u16);
    }
    append_u64_le(buf, Rho.fires.size());
    for (const auto& fi : Rho.fires) {
        append_stable_id_le(buf, fi.id);
        append_u32_le(buf, fi.chamber_index);
        buf.push_back(fi.gas_zone);
        append_i64_le(buf, fi.fuel_g);
        append_i32_le(buf, fi.temperature_mK);
        buf.push_back(static_cast<std::uint8_t>((fi.shielded_safety_lamp ? 1u : 0u) | (fi.active ? 2u : 0u)));
    }
    append_u64_le(buf, Rho.fault_strains.size());
    for (const auto& fs : Rho.fault_strains) {
        append_stable_id_le(buf, fs.fault_id);
        append_i64_le(buf, fs.chunk.x);
        append_i64_le(buf, fs.chunk.y);
        append_i64_le(buf, fs.chunk.z);
        append_i64_le(buf, fs.accumulated_strain_q16);
        append_i64_le(buf, fs.threshold_q16);
        append_i64_le(buf, fs.last_tremor_tick);
    }
    append_u64_le(buf, Rho.last_tick_accepted_proposals);
    append_u64_le(buf, Rho.last_tick_rejected_proposals);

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
        append_u32_le(buf, rr.artifact_count);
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
