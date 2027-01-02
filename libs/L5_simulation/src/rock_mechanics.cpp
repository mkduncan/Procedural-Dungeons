#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

namespace islwe::simulation::structure {
namespace {

constexpr std::uint64_t kTwoThirdsPiNum = 2'094'395'102ull;
constexpr std::uint64_t kTwoThirdsPiDen = 1'000'000'000ull;

[[nodiscard]] std::int64_t slab_volume_mm3(const AabbMm& slab) noexcept {
    const std::int64_t dx = slab.max.x - slab.min.x;
    const std::int64_t dy = slab.max.y - slab.min.y;
    const std::int64_t dz = slab.max.z - slab.min.z;
    if (dx <= 0LL || dy <= 0LL || dz <= 0LL) return 0LL;
    const WideInt128 xy = wide_mul_u64(static_cast<std::uint64_t>(dx), static_cast<std::uint64_t>(dy));
    const WideInt128 xyz = wide_mul(xy, wide_from_u64(static_cast<std::uint64_t>(dz)));
    if (xyz.hi != 0ull || xyz.lo > 0x7FFFFFFFFFFFFFFFull) return 0x7FFFFFFFFFFFFFFFLL;
    return static_cast<std::int64_t>(xyz.lo);
}

[[nodiscard]] WorldPosition make_world_pos_from_mm(Vec3Mm mm) noexcept {
    const auto res = offset_world_position(WorldPosition{}, mm);
    return res ? *res : WorldPosition{};
}

[[nodiscard]] std::array<std::uint8_t, 41> build_fracture_scope(StableId span_id, ChunkCoord3D chunk,
                                                                bool is_rockburst) noexcept {
    std::array<std::uint8_t, 41> scope{};
    encode_stable_id_le(scope.data(), span_id);
    encode_u64_le(scope.data() + 16, static_cast<std::uint64_t>(chunk.x));
    encode_u64_le(scope.data() + 24, static_cast<std::uint64_t>(chunk.y));
    encode_u64_le(scope.data() + 32, static_cast<std::uint64_t>(chunk.z));
    scope[40] = is_rockburst ? 1u : 0u;
    return scope;
}

void invalidate_collapse_epoch(world::World& w, ChunkCoord3D cc, bool bump_epochs) {
    if (bump_epochs) {
        ++w.Omega.snapshot.geom_rev;
        ++w.Omega.snapshot.phys_epoch;
        ++w.Omega.snapshot.env_epoch;
        ++w.N.version;
    }

    constexpr std::uint16_t kCapWalk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
    constexpr std::uint16_t kCapMinecart = static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
    const std::size_t n_gn = w.Gamma.nodes.size();
    for (auto& ge : w.Gamma.edges) {
        const bool touches = (ge.from < n_gn && w.Gamma.nodes[ge.from].chunk == cc) ||
                             (ge.to < n_gn && w.Gamma.nodes[ge.to].chunk == cc);
        if (!touches) continue;
        ge.blocked = true;
        ge.capabilities = static_cast<std::uint16_t>(ge.capabilities & ~(kCapWalk | kCapMinecart));
    }

    const std::size_t n_ch = w.Hcal.chambers.size();
    for (auto& cd : w.Hcal.conduits) {
        if (cd.model == world::HydraulicEdgeModelId::DarcySeepage) continue;
        const bool touches = (cd.node_a < n_ch && w.Hcal.chambers[cd.node_a].chunk == cc) ||
                             (cd.node_b < n_ch && w.Hcal.chambers[cd.node_b].chunk == cc);
        if (!touches) continue;
        cd.aperture_u16 = std::min<std::uint16_t>(cd.aperture_u16, 6'554u);
    }

    auto& surf = w.M.chunks[cc];
    surf.chunk = cc;
    surf.soot_u16 = static_cast<std::uint16_t>(std::min<std::uint32_t>(65'535u, surf.soot_u16 + 4'096u));
    surf.flowstone_sheen_u16 = static_cast<std::uint16_t>(surf.flowstone_sheen_u16 / 2u);

    auto& psi = w.Psi.chunks[cc];
    psi.chunk = cc;
    psi.mean_absorption = std::min(0.85f, psi.mean_absorption + 0.04f);
    psi.last_echo_delay_s = 0.06f;
    psi.last_drumminess_ratio = 0.42f;
}

// Below this a tremor loosens a roof further.
constexpr std::int64_t kMarginalSfQ16 = 70'779LL; // 1.08 * 65536

} // namespace

std::int64_t dome_volume_mm3(std::int32_t radius_mm) noexcept {
    if (radius_mm <= 0) return 0LL;
    const std::uint64_t r = static_cast<std::uint64_t>(radius_mm);
    const WideInt128 r2 = wide_mul_u64(r, r);
    const WideInt128 r3 = wide_mul(r2, wide_from_u64(r));
    const WideInt128 num = wide_mul(r3, wide_from_u64(kTwoThirdsPiNum));
    const WideInt128 vol = wide_div_u(num, wide_from_u64(kTwoThirdsPiDen));
    if (vol.hi != 0ull || vol.lo > 0x7FFFFFFFFFFFFFFFull) return 0x7FFFFFFFFFFFFFFFLL;
    return static_cast<std::int64_t>(vol.lo);
}

std::int32_t volume_conserved_dome_radius_mm(std::int64_t volume_mm3) noexcept {
    if (volume_mm3 <= 0LL) return 0;
    std::int32_t lo = 1;
    std::int32_t hi = 8'000;
    while (lo < hi) {
        const std::int32_t mid = lo + (hi - lo) / 2;
        if (dome_volume_mm3(mid) < volume_mm3) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo > 1) {
        const std::int64_t v_lo = dome_volume_mm3(lo);
        const std::int64_t v_prev = dome_volume_mm3(lo - 1);
        const std::int64_t err_lo = (v_lo >= volume_mm3) ? (v_lo - volume_mm3) : (volume_mm3 - v_lo);
        const std::int64_t err_prev = (v_prev >= volume_mm3) ? (v_prev - volume_mm3) : (volume_mm3 - v_prev);
        if (err_prev <= err_lo) return lo - 1;
    }
    return lo;
}

std::unique_ptr<LiveFractureDebris> LiveFractureDebris::spawn(const WorldKey& world_key, const ActiveFractureEvent& ev,
                                                              WorldTime spawn_tick) {
    ScopedDeterministicFp fp_guard;
    auto out = std::make_unique<LiveFractureDebris>();
    out->source_id = ev.span_id;
    out->chunk = ev.chunk;
    out->origin_mm = Vec3Mm{ev.chunk.x * kChunkExtentMm, ev.chunk.y * kChunkExtentMm, ev.chunk.z * kChunkExtentMm};
    out->floor_y_mm = ev.floor_target_mm.y;

    const std::int64_t dx = ev.detached_slab_mm.max.x - ev.detached_slab_mm.min.x;
    const std::int64_t dy = ev.detached_slab_mm.max.y - ev.detached_slab_mm.min.y;
    const std::int64_t dz = ev.detached_slab_mm.max.z - ev.detached_slab_mm.min.z;
    if (dx <= 0LL || dy <= 0LL || dz <= 0LL) {
        return out;
    }

    const Vec3Mm orig = out->origin_mm;
    const AabbMm slab_loc{Vec3Mm{ev.detached_slab_mm.min.x - orig.x, ev.detached_slab_mm.min.y - orig.y,
                                 ev.detached_slab_mm.min.z - orig.z},
                          Vec3Mm{ev.detached_slab_mm.max.x - orig.x, ev.detached_slab_mm.max.y - orig.y,
                                 ev.detached_slab_mm.max.z - orig.z}};
    const std::int64_t floor_loc_y = out->floor_y_mm - orig.y;

    const std::uint32_t count = std::clamp<std::uint32_t>(ev.requested_shards, 2u, 24u);
    const auto scope = build_fracture_scope(ev.span_id, ev.chunk, ev.is_rockburst);
    std::vector<Vec3Mm> sites_loc;
    sites_loc.reserve(count);

    const std::int64_t inner_dx = (dx >= 4LL) ? (dx - 2LL) : dx;
    const std::int64_t inner_dy = (dy >= 4LL) ? (dy - 2LL) : dy;
    const std::int64_t inner_dz = (dz >= 4LL) ? (dz - 2LL) : dz;
    const std::int64_t base_x = (dx >= 4LL) ? (slab_loc.min.x + 1LL) : slab_loc.min.x;
    const std::int64_t base_y = (dy >= 4LL) ? (slab_loc.min.y + 1LL) : slab_loc.min.y;
    const std::int64_t base_z = (dz >= 4LL) ? (slab_loc.min.z + 1LL) : slab_loc.min.z;

    for (std::uint32_t i = 0; i < count; ++i) {
        const auto st = derive_philox_stream(world_key, "ISLWE/ROCK/VORONOI", scope, i);
        const auto w = philox4x32_10(st.counter, st.key);
        const std::int64_t sx =
            base_x + static_cast<std::int64_t>(static_cast<std::uint64_t>(w[0]) %
                                               static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, inner_dx)));
        const std::int64_t sy =
            base_y + static_cast<std::int64_t>(static_cast<std::uint64_t>(w[1]) %
                                               static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, inner_dy)));
        const std::int64_t sz =
            base_z + static_cast<std::int64_t>(static_cast<std::uint64_t>(w[2]) %
                                               static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, inner_dz)));
        sites_loc.push_back(Vec3Mm{sx, sy, sz});
    }

    // Run Manifold Voronoi fracture and JoltPhysics strictly in chunk-local mm for full precision at arbitrary depth.
    out->fracture = geometry::manifold_voronoi_fracture_box(slab_loc, sites_loc, 24u);
    out->source_volume_mm3 = out->fracture.source_volume_mm3;

    const std::int64_t cx_loc = (slab_loc.min.x + slab_loc.max.x) / 2LL;
    const std::int64_t cz_loc = (slab_loc.min.z + slab_loc.max.z) / 2LL;
    const StableId floor_id = derive_stable_id(world_key, "ISLWE/ROCK/FLOOR", scope, 0u);
    out->jolt_world.add_static_box_mm(floor_id,
                                      AabbMm{Vec3Mm{cx_loc - 16'000LL, floor_loc_y - 1'000LL, cz_loc - 16'000LL},
                                             Vec3Mm{cx_loc + 16'000LL, floor_loc_y, cz_loc + 16'000LL}});

    const std::int32_t density = std::max<std::int32_t>(100, ev.density_kg_m3);
    for (auto& shard : out->fracture.shards) {
        if (!shard.mesh.watertight || shard.mesh.volume_mm3 <= 0LL) continue;
        physics::JoltShardDesc desc{};
        desc.object_id = derive_stable_id(world_key, "ISLWE/ROCK/SHARD", scope, shard.shard_index);
        desc.mesh = shard.mesh;
        desc.density_kg_m3 = density;
        desc.initial_vel_mm_s = ev.initial_vel_mm_s;
        if (ev.is_rockburst) {
            const std::int64_t rdx = shard.mesh.centroid_mm.x - cx_loc;
            const std::int64_t rdz = shard.mesh.centroid_mm.z - cz_loc;
            desc.initial_vel_mm_s.x += (rdx >= 0LL ? 1'200LL : -1'200LL);
            desc.initial_vel_mm_s.z += (rdz >= 0LL ? 1'200LL : -1'200LL);
        }
        (void)out->jolt_world.add_dynamic_shard(desc);
        // Rebase returned fracture mesh metadata back to authoritative world mm.
        shard.site_mm = Vec3Mm{shard.site_mm.x + orig.x, shard.site_mm.y + orig.y, shard.site_mm.z + orig.z};
        shard.mesh.centroid_mm = Vec3Mm{shard.mesh.centroid_mm.x + orig.x, shard.mesh.centroid_mm.y + orig.y,
                                        shard.mesh.centroid_mm.z + orig.z};
        shard.mesh.bounds_mm.min = Vec3Mm{shard.mesh.bounds_mm.min.x + orig.x, shard.mesh.bounds_mm.min.y + orig.y,
                                          shard.mesh.bounds_mm.min.z + orig.z};
        shard.mesh.bounds_mm.max = Vec3Mm{shard.mesh.bounds_mm.max.x + orig.x, shard.mesh.bounds_mm.max.y + orig.y,
                                          shard.mesh.bounds_mm.max.z + orig.z};
        for (auto& v : shard.mesh.vertices) {
            v.x_mm += static_cast<double>(orig.x);
            v.y_mm += static_cast<double>(orig.y);
            v.z_mm += static_cast<double>(orig.z);
        }
    }

    const std::int64_t cx = cx_loc + orig.x;
    const std::int64_t cz = cz_loc + orig.z;
    physics::PhysicsSemanticCommit fail_commit{};
    fail_commit.tick = spawn_tick;
    fail_commit.phase = 2u;
    fail_commit.kind = physics::SemanticEventKind::StructuralFailure;
    fail_commit.a = ev.span_id;
    fail_commit.b = floor_id;
    fail_commit.contact = make_world_pos_from_mm(Vec3Mm{cx, ev.detached_slab_mm.min.y, cz});
    fail_commit.impulse_mNs = 0LL;
    fail_commit.magnitude_q16 =
        static_cast<std::int32_t>(std::min<std::int64_t>(0x7FFFFFFFLL, out->fracture.shard_volume_sum_mm3 / 1'000LL));
    fail_commit.local_ordinal = 0u;
    out->all_commits.push_back(fail_commit);
    out->baked_contact_mm = Vec3Mm{cx, out->floor_y_mm, cz};
    return out;
}

std::vector<physics::PhysicsSemanticCommit> LiveFractureDebris::step(WorldTime now_tick, std::uint8_t sim_phase,
                                                                     std::int32_t dt_ticks) {
    ScopedDeterministicFp fp_guard;
    std::vector<physics::PhysicsSemanticCommit> step_commits;
    if (baked || dt_ticks <= 0) return step_commits;
    jolt_world.step(now_tick, sim_phase, dt_ticks, step_commits);
    for (auto& c : step_commits) {
        Vec3Mm loc_mm{};
        if (world_position_to_mm(c.contact, &loc_mm)) {
            const Vec3Mm world_mm{loc_mm.x + origin_mm.x, loc_mm.y + origin_mm.y, loc_mm.z + origin_mm.z};
            c.contact = make_world_pos_from_mm(world_mm);
            if (c.kind == physics::SemanticEventKind::DebrisTalusBake) {
                baked = true;
                baked_volume_mm3 = static_cast<std::int64_t>(c.magnitude_q16) * 1'000LL;
                baked_contact_mm = Vec3Mm{world_mm.x, floor_y_mm, world_mm.z};
            }
        } else if (c.kind == physics::SemanticEventKind::DebrisTalusBake) {
            baked = true;
            baked_volume_mm3 = static_cast<std::int64_t>(c.magnitude_q16) * 1'000LL;
        }
        all_commits.push_back(c);
    }
    return step_commits;
}

geometry::SdfEditDelta LiveFractureDebris::build_conserved_talus_edit(WorldTime tick,
                                                                      std::uint16_t mat_id) const noexcept {
    const std::int64_t vol_mm3 = (baked_volume_mm3 > 0LL) ? baked_volume_mm3 : fracture.shard_volume_sum_mm3;
    const std::int32_t r_mm = volume_conserved_dome_radius_mm(vol_mm3);
    const std::int64_t cx0 = chunk.x * kChunkExtentMm;
    const std::int64_t cy0 = chunk.y * kChunkExtentMm;
    const std::int64_t cz0 = chunk.z * kChunkExtentMm;
    const std::int64_t lx = std::clamp<std::int64_t>(baked_contact_mm.x - cx0, 0LL, kChunkExtentMm - 1LL);
    const std::int64_t ly = std::clamp<std::int64_t>(floor_y_mm - cy0, 0LL, kChunkExtentMm - 1LL);
    const std::int64_t lz = std::clamp<std::int64_t>(baked_contact_mm.z - cz0, 0LL, kChunkExtentMm - 1LL);
    return geometry::SdfEditDelta{
        geometry::SdfEditKind::DepositTalus, Vec3Mm{lx, ly, lz}, Vec3Mm{}, r_mm, mat_id, 0u, tick.ticks};
}

std::vector<physics::JoltShardState> LiveFractureDebris::snapshot_shards() const {
    auto out = jolt_world.snapshot_shards();
    for (auto& st : out) {
        st.pos_mm.x += origin_mm.x;
        st.pos_mm.y += origin_mm.y;
        st.pos_mm.z += origin_mm.z;
    }
    return out;
}

VoronoiFractureSimResult run_voronoi_collapse_to_talus(const WorldKey& world_key, const ActiveFractureEvent& ev,
                                                       WorldTime start_tick, std::uint8_t sim_phase) {
    ScopedDeterministicFp fp_guard;
    VoronoiFractureSimResult res{};
    auto debris = LiveFractureDebris::spawn(world_key, ev, start_tick);
    if (!debris || debris->fracture.shards.empty()) {
        return res;
    }

    constexpr std::int32_t kStepTicks = 6'000;
    constexpr std::uint32_t kMaxSteps = 240u;
    WorldTime cur_tick = start_tick;
    for (std::uint32_t s = 0; s < kMaxSteps && !debris->baked; ++s) {
        cur_tick.ticks += kStepTicks;
        (void)debris->step(cur_tick, sim_phase, kStepTicks);
        ++res.sim_steps;
    }

    res.fracture = std::move(debris->fracture);
    res.semantic_commits = std::move(debris->all_commits);
    physics::sort_physics_semantic_commits(res.semantic_commits);
    res.settled_and_baked = debris->baked;
    res.baked_volume_mm3 = debris->baked ? debris->baked_volume_mm3 : res.fracture.shard_volume_sum_mm3;
    res.talus_center_mm = debris->baked_contact_mm;
    res.talus_radius_mm = volume_conserved_dome_radius_mm(res.baked_volume_mm3);
    res.final_jolt_state_hash = debris->jolt_world.compute_state_hash();
    return res;
}

void commit_physics_semantic_commits(world::World& w, std::span<const physics::PhysicsSemanticCommit> commits,
                                     ChunkCoord3D fallback_chunk, bool bump_epochs) {
    if (commits.empty()) return;
    std::vector<physics::PhysicsSemanticCommit> sorted(commits.begin(), commits.end());
    physics::sort_physics_semantic_commits(sorted);

    auto resolve_chunk = [&](const WorldPosition& wp) noexcept -> ChunkCoord3D {
        Vec3Mm pos_mm{};
        if (!world_position_to_mm(wp, &pos_mm)) return fallback_chunk;
        return ChunkCoord3D{floor_div(pos_mm.x, kChunkExtentMm), floor_div(pos_mm.y, kChunkExtentMm),
                            floor_div(pos_mm.z, kChunkExtentMm)};
    };

    for (const auto& c : sorted) {
        switch (c.kind) {
        case physics::SemanticEventKind::ImpactDamage: {
            const std::int32_t dmg = std::max<std::int32_t>(1, c.magnitude_q16 >> 16);
            auto apply_to = [&](ObjectId target_id) {
                if (target_id.is_null()) return;
                for (std::size_t ei = 0; ei < w.E.entities.size(); ++ei) {
                    auto& ent = w.E.entities[ei];
                    if (ent.id != target_id || ent.health_hp <= 0) continue;
                    ent.health_hp = std::max<std::int32_t>(0, ent.health_hp - dmg);
                    w.E.sync_soa_at(ei);
                    if (ent.health_hp == 0) {
                        const ChunkCoord3D ec = resolve_chunk(c.contact);
                        Vec3Mm pos_mm{};
                        (void)world_position_to_mm(c.contact, &pos_mm);
                        w.Theta.append_event(c.tick, world::WorldEventType::SiegeOrSkirmish, ent.id, c.a, ec, pos_mm,
                                             "Entity defeated by PhysicsSemanticCommit ImpactDamage");
                    }
                    break;
                }
            };
            apply_to(c.a);
            if (c.b != c.a) apply_to(c.b);
            break;
        }
        case physics::SemanticEventKind::RouteClosure: {
            const ChunkCoord3D cc = resolve_chunk(c.contact);
            constexpr std::uint16_t kCapWalk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
            constexpr std::uint16_t kCapMinecart = static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
            const std::size_t n_gn = w.Gamma.nodes.size();
            for (auto& ge : w.Gamma.edges) {
                if ((ge.from < n_gn && w.Gamma.nodes[ge.from].chunk == cc) ||
                    (ge.to < n_gn && w.Gamma.nodes[ge.to].chunk == cc)) {
                    ge.blocked = true;
                    ge.capabilities = static_cast<std::uint16_t>(ge.capabilities & ~(kCapWalk | kCapMinecart));
                }
            }
            break;
        }
        case physics::SemanticEventKind::DebrisTalusBake: {
            const ChunkCoord3D cc = resolve_chunk(c.contact);
            const std::int64_t vol_mm3 = static_cast<std::int64_t>(c.magnitude_q16) * 1'000LL;
            const std::int32_t r_talus_mm = volume_conserved_dome_radius_mm(vol_mm3);
            Vec3Mm pos_mm{};
            Vec3Mm local_mm{kChunkExtentMm / 2LL, 1'000LL, kChunkExtentMm / 2LL};
            if (world_position_to_mm(c.contact, &pos_mm)) {
                local_mm = Vec3Mm{floor_mod(pos_mm.x, kChunkExtentMm), floor_mod(pos_mm.y, kChunkExtentMm),
                                  floor_mod(pos_mm.z, kChunkExtentMm)};
            }
            w.Dcal.add_edit_of_fall(cc, geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus, local_mm, Vec3Mm{},
                                                               r_talus_mm, 0u, 0u, c.tick.ticks});
            invalidate_collapse_epoch(w, cc, bump_epochs);
            break;
        }
        case physics::SemanticEventKind::EntityDeath:
        case physics::SemanticEventKind::ItemTransfer:
        case physics::SemanticEventKind::TriggerActivated:
        case physics::SemanticEventKind::StructuralFailure:
        case physics::SemanticEventKind::FluidZoneCrossing:
            break;
        }
    }
}

std::int64_t compute_hoek_brown_sf_q16(const world::StructuralSpan& span) noexcept {
    // §9.3 exact formulas:
    // sigma_rm = floor((sigma_ci_Pa / 10) * exp_q16(floor((GSI - 100) * 65536 / 28)) / 65536)
    const std::int64_t gsi = std::clamp<std::int64_t>(span.gsi, 15LL, 90LL);
    const std::int64_t exp_arg = floor_div((gsi - 100LL) * 65536LL, 28LL);
    const std::int64_t exp_val = math::exp_q16(exp_arg);

    const std::int64_t sigma_ci_pa =
        std::max<std::int64_t>(1LL, static_cast<std::int64_t>(span.sigma_ci_mpa) * 1'000'000LL);
    const WideInt128 rm_num = wide_mul_u64(static_cast<std::uint64_t>(sigma_ci_pa / 10LL),
                                           static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, exp_val)));
    const std::int64_t sigma_rm_pa = static_cast<std::int64_t>(wide_shr_u(rm_num, 16).lo);

    // Effective unsupported span L_eff = max(0.5m, L_raw - shoring - column_support) in mm (§6.3, §9.3)
    const std::int64_t total_support_mm =
        static_cast<std::int64_t>(std::max<std::int32_t>(0, span.shoring_support_mm)) +
        static_cast<std::int64_t>(std::max<std::int32_t>(0, span.column_support_mm));
    const std::int64_t l_eff_mm =
        std::max<std::int64_t>(500LL, static_cast<std::int64_t>(span.span_mm) - total_support_mm);
    const std::int64_t t_arch_mm = std::max<std::int64_t>(250LL, static_cast<std::int64_t>(span.arch_thickness_mm));

    // rho * g in (Pa / m) = density_kg_m3 * 981 / 100
    const std::int64_t rho_g = (static_cast<std::int64_t>(span.density_kg_m3) * 981LL) / 100LL;
    // q_arch = rho * g * t_arch_m; q_loose = 0.35 * rho * g * L_eff_m
    const std::int64_t q_arch_pa = (rho_g * t_arch_mm) / 1000LL;
    const std::int64_t q_loose_pa = (rho_g * 35LL * l_eff_mm) / 100'000LL;
    const std::int64_t q_tot_pa = q_arch_pa + q_loose_pa;

    // sigma_demand = (q_tot * L_eff^2) / (2 * t_arch^2) * stress_anisotropy_mult (§5.1, §9.3)
    const WideInt128 l2 = wide_mul_u64(static_cast<std::uint64_t>(l_eff_mm), static_cast<std::uint64_t>(l_eff_mm));
    const WideInt128 num =
        wide_mul(wide_from_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, q_tot_pa))), l2);
    const WideInt128 den =
        wide_mul_u64(2ull, static_cast<std::uint64_t>(t_arch_mm) * static_cast<std::uint64_t>(t_arch_mm));
    const std::int64_t sigma_demand_pa =
        std::max<std::int64_t>(1LL, static_cast<std::int64_t>(wide_div_u(num, den).lo));

    const std::int64_t s1 = std::max<std::int64_t>(1LL, span.principal_stress_s1_q16);
    const std::int64_t s3 = std::clamp<std::int64_t>(span.principal_stress_s3_q16, 0LL, s1);
    const std::int64_t s2 = std::clamp<std::int64_t>(span.principal_stress_s2_q16, s3, s1);
    const std::int64_t cos_d = math::cos_q16(span.principal_stress_azimuth_q16 - span.span_azimuth_q16);
    const std::int64_t sin2_q16 = math::kOneQ16 - math::mul_q16(cos_d, cos_d);
    const std::int64_t aniso_q16 = std::clamp<std::int64_t>(((s1 - s3) * 65536LL) / s1, 0LL, 65536LL);
    const std::int64_t lode_q16 =
        (s1 > s3) ? std::clamp<std::int64_t>(((s2 - s3) * 65536LL) / (s1 - s3), 0LL, 65536LL) : 32768LL;
    const std::int64_t lode_adj = (32768LL - lode_q16) / 8LL;
    const std::int64_t az_adj = math::mul_q16(sin2_q16, aniso_q16) / 8LL;
    const std::int64_t stress_mult_q16 =
        std::clamp<std::int64_t>(65536LL + (aniso_q16 - 26214LL) / 2LL + lode_adj + az_adj, 52429LL, 88474LL);
    const std::int64_t sigma_demand_adj_pa =
        std::max<std::int64_t>(1LL, math::mul_q16(sigma_demand_pa, stress_mult_q16));

    // SF_q16 = floor(sigma_rm * 65536 / max(1, sigma_demand_adj))
    const WideInt128 sf_num = wide_shl(wide_from_u64(static_cast<std::uint64_t>(sigma_rm_pa)), 16);
    const WideInt128 sf_q = wide_div_u(sf_num, wide_from_u64(static_cast<std::uint64_t>(sigma_demand_adj_pa)));
    if (sf_q.hi != 0 || sf_q.lo > 0x7FFFFFFFull) return 0x7FFFFFFFLL;
    return static_cast<std::int64_t>(sf_q.lo);
}

world::StructuralSpan span_of_room(const generation::geology::GeologySample& geo, std::int32_t span_mm,
                                   std::int32_t shoring_mm, std::int32_t depth_m) noexcept {
    const auto& ru = generation::geology::rock_unit_by_id(geo.rock_id);
    world::StructuralSpan sp{};
    sp.rock_unit_id = geo.rock_id;
    sp.gsi = geo.effective_gsi;
    sp.sigma_ci_mpa = ru.sigma_ci_mpa;
    sp.density_kg_m3 = ru.density_kg_m3;
    sp.span_mm = span_mm;
    sp.arch_thickness_mm = std::clamp<std::int32_t>(
        std::min<std::int32_t>(2'400 + (geo.stratum_thickness_mm - 24'000) / 20, geo.stratum_thickness_mm), 600, 3'200);
    sp.shoring_support_mm = shoring_mm;
    sp.depth_m = depth_m;
    sp.principal_stress_s1_q16 = geo.province.stress.sigma_1_q16;
    sp.principal_stress_s2_q16 = geo.province.stress.sigma_2_q16;
    sp.principal_stress_s3_q16 = geo.province.stress.sigma_3_q16;
    sp.principal_stress_azimuth_q16 = geo.province.stress.azimuth_q16;
    sp.span_azimuth_q16 =
        static_cast<std::int32_t>((static_cast<std::int64_t>(geo.province.fabric_axis) * math::kPiQ16) / 3LL);
    sp.safety_factor_q16 = compute_hoek_brown_sf_q16(sp);
    return sp;
}

std::int32_t support_needed_mm(const world::StructuralSpan& span) noexcept {
    constexpr std::int64_t kStandsWellSfQ16 = 81'920LL; // 1.25, from where no precursor is heard
    if (compute_hoek_brown_sf_q16(span) >= kMarginalSfQ16) return 0;
    world::StructuralSpan held = span;
    held.column_support_mm = 0;
    const std::int32_t most = std::max(0, span.span_mm - 500 - std::max(0, span.shoring_support_mm));
    while (held.column_support_mm < most && compute_hoek_brown_sf_q16(held) < kStandsWellSfQ16)
        held.column_support_mm = std::min(most, held.column_support_mm + 100);
    return held.column_support_mm;
}

bool check_deep_rockburst_risk(const world::StructuralSpan& span) noexcept {
    // Deep-crustal hoop-stress rockbursts (Z_depth > 2,500 m in brittle Granite=1, Basalt=7, Peridotite=12) (§5.1,
    // §9.3)
    if (span.depth_m <= 2'500) return false;
    if (span.rock_unit_id != 1 && span.rock_unit_id != 7 && span.rock_unit_id != 12) return false;
    if (span.shoring_support_mm >= 1500) return false; // Yielding iron rock-bolts mitigate spalling

    // Kirsch tangential wall hoop-stress sigma_theta modulated by tectonic PrincipalStressTensorQ16 (§5.1, §9.3)
    const std::int64_t s1 = std::max<std::int64_t>(1LL, span.principal_stress_s1_q16);
    const std::int64_t s3 = std::clamp<std::int64_t>(span.principal_stress_s3_q16, 0LL, s1);
    const std::int64_t s2 = std::clamp<std::int64_t>(span.principal_stress_s2_q16, s3, s1);
    const std::int64_t cos_d = math::cos_q16(span.principal_stress_azimuth_q16 - span.span_azimuth_q16);
    const std::int64_t sin2_q16 = math::kOneQ16 - math::mul_q16(cos_d, cos_d);
    const std::int64_t mid_s = (s1 + s3) / 2LL;
    const std::int64_t s2_adj = (s2 - mid_s) / 4LL;
    const std::int64_t az_hoop_adj = math::mul_q16(s1 - s3, sin2_q16) / 4LL;
    const std::int64_t kirsch_q16 = std::clamp<std::int64_t>(3LL * s1 - s3 + s2_adj + az_hoop_adj, 98'304LL, 294'912LL);
    const std::int64_t base_theta_pa = (24LL * span.density_kg_m3 * 981LL * span.depth_m) / 1000LL;
    // Exact base_theta_pa when default (s1=65536, s3=39322 => kirsch_q16 == 157286)
    const std::int64_t sigma_theta_pa =
        (kirsch_q16 == 157'286LL) ? base_theta_pa : ((base_theta_pa * kirsch_q16) / 157'286LL);
    const std::int64_t limit_pa = (45LL * span.sigma_ci_mpa * 1'000'000LL) / 100LL;
    return sigma_theta_pa > limit_pa;
}

void degrade_span_from_excavation(world::World& w, ChunkCoord3D chunk, std::int32_t radius_mm) {
    const std::int32_t r = std::clamp<std::int32_t>(radius_mm, 200, 4000);
    for (auto& sp : w.Rho.spans) {
        if (sp.chunk != chunk || sp.collapsed) continue;
        sp.span_mm = std::min<std::int32_t>(32'000, sp.span_mm + r);
        sp.arch_thickness_mm = std::max<std::int32_t>(350, sp.arch_thickness_mm - (r / 5));
        sp.safety_factor_q16 = compute_hoek_brown_sf_q16(sp);
        if (w.generator() >= config::WorldGenerator::V370) sp.rockburst_triggered = false;
    }
}

void apply_accepted_roof_collapse_proposals(world::World& w, std::span<const world::StateProposal> accepted,
                                            RockMechanicsStepReport* rep_out, bool bump_epochs) {
    for (const auto& acc : accepted) {
        if (acc.payload != "Dcal.RoofCollapse") continue;
        const std::size_t idx = static_cast<std::size_t>(acc.sequence);
        if (idx >= w.Rho.spans.size()) continue;
        auto& sp = w.Rho.spans[idx];
        if (sp.collapsed) continue;
        sp.collapsed = true;
        if (rep_out) ++rep_out->roof_collapses;

        w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, sp.chunk,
                             sp.center_mm, "Hoek-Brown roof collapse (SF < 1.00)");
        if (w.Rho.rooms_take_falls) {
            w.Rho.falls.push_back(world::RoofFall{idx, false});
            continue;
        }

        // Watertight Manifold Voronoi fracture -> Jolt fall -> volume-conserved Dcal talus bake (§9.3.2)
        const std::int64_t lx_mm = floor_mod(sp.center_mm.x, kChunkExtentMm);
        const std::int64_t ly_mm = floor_mod(sp.center_mm.y, kChunkExtentMm);
        const std::int64_t lz_mm = floor_mod(sp.center_mm.z, kChunkExtentMm);
        const std::int64_t half_w = std::clamp<std::int64_t>(sp.span_mm / 4, 600LL, 1'600LL);
        const std::int64_t slab_h = std::clamp<std::int64_t>(sp.arch_thickness_mm / 2, 400LL, 1'200LL);
        const std::int64_t cx =
            sp.chunk.x * kChunkExtentMm + std::clamp<std::int64_t>(lx_mm, half_w, kChunkExtentMm - half_w);
        const std::int64_t cz =
            sp.chunk.z * kChunkExtentMm + std::clamp<std::int64_t>(lz_mm, half_w, kChunkExtentMm - half_w);
        const std::int64_t floor_local_y = std::max<std::int64_t>(1'000LL, ly_mm - 2'400LL);
        const std::int64_t floor_y = sp.chunk.y * kChunkExtentMm + floor_local_y;
        const std::int64_t slab_bot_local_y =
            std::clamp<std::int64_t>(std::max<std::int64_t>(ly_mm + 1'000LL, floor_local_y + 1'200LL), 1'000LL,
                                     kChunkExtentMm - slab_h - 1'000LL);
        const std::int64_t slab_bot_y = sp.chunk.y * kChunkExtentMm + slab_bot_local_y;

        ActiveFractureEvent ev{};
        ev.span_id = sp.id.is_null() ? StableId{0ull, static_cast<std::uint64_t>(idx)} : sp.id;
        ev.chunk = sp.chunk;
        ev.detached_slab_mm =
            AabbMm{Vec3Mm{cx - half_w, slab_bot_y, cz - half_w}, Vec3Mm{cx + half_w, slab_bot_y + slab_h, cz + half_w}};
        ev.floor_target_mm = Vec3Mm{cx, floor_y, cz};
        ev.density_kg_m3 = std::max<std::int32_t>(100, sp.density_kg_m3);
        ev.requested_shards = 12u;
        ev.is_rockburst = false;

        const std::int32_t r_carve_mm = volume_conserved_dome_radius_mm(slab_volume_mm3(ev.detached_slab_mm));
        geometry::SdfEditDelta breakout{};
        breakout.kind = geometry::SdfEditKind::CarveSphere;
        breakout.local_center_mm =
            Vec3Mm{cx - sp.chunk.x * kChunkExtentMm, slab_bot_local_y + slab_h / 2LL, cz - sp.chunk.z * kChunkExtentMm};
        breakout.radius_mm = r_carve_mm;
        breakout.mat_id = 0u;
        breakout.tick = w.Omega.now.ticks;
        w.Dcal.add_edit_of_fall(sp.chunk, breakout);

        const auto sim = run_voronoi_collapse_to_talus(w.Omega.world_key, ev, w.Omega.now, 2u);
        if (rep_out) {
            rep_out->voronoi_shards_generated += static_cast<std::uint32_t>(sim.fracture.shards.size());
            rep_out->semantic_commits_applied += static_cast<std::uint32_t>(sim.semantic_commits.size());
        }
        commit_physics_semantic_commits(w, sim.semantic_commits, sp.chunk, bump_epochs);
    }
}

RockMechanicsStepReport step_rock_mechanics(world::World& w, JobSystem* jobs, std::int32_t dt_ticks,
                                            std::vector<world::StateProposal>* deferred_proposals) {
    ScopedDeterministicFp fp_guard;
    RockMechanicsStepReport rep{};
    const std::int64_t eff_dt_ticks = std::max<std::int64_t>(1LL, static_cast<std::int64_t>(dt_ticks));

    // 1. Tectonic Fault Strain Accumulation & MicroTremor Events (§5.3, AP3-A1)
    // Scale strain rate by gameplay.seismic_rate_u16 (32768 == 1.0x nominal) and dt_ticks (6,000 ticks = 20 Hz step).
    const std::int64_t seismic_scale_q16 =
        std::max<std::int64_t>(0LL, static_cast<std::int64_t>(w.Omega.rules.gameplay.seismic_rate_u16) * 2LL);
    for (auto& fs : w.Rho.fault_strains) {
        if (fs.threshold_q16 <= 0) fs.threshold_q16 = 65536LL;
        // Deterministic per-fault strain increment per nominal 6,000-tick step derived from world_key + fault_id
        std::array<std::uint8_t, 16> fscope{};
        encode_stable_id_le(fscope.data(), fs.fault_id);
        const auto fst = derive_philox_stream(w.Omega.world_key, "ISLWE/GEO/STRAIN", fscope, 0u);
        const auto fw = philox4x32_10(fst.counter, fst.key);
        const std::int64_t base_rate_q16 =
            48LL + static_cast<std::int64_t>(fw[0] % 97u); // ~48..144 / 65536 per 6000 ticks
        const std::int64_t per_step_q16 = math::mul_q16(base_rate_q16, seismic_scale_q16);
        const std::int64_t inc_q16 = (per_step_q16 * eff_dt_ticks) / kEnvStepTicks20Hz;
        fs.accumulated_strain_q16 += inc_q16;
        int tremor_iters = 0;
        while (fs.accumulated_strain_q16 >= fs.threshold_q16 && tremor_iters < 64) {
            ++tremor_iters;
            fs.accumulated_strain_q16 -= fs.threshold_q16;
            fs.last_tremor_tick = w.Omega.now.ticks;
            ++rep.micro_tremors;

            const Vec3Mm tremor_pos{fs.chunk.x * kChunkExtentMm + 16'384LL, fs.chunk.y * kChunkExtentMm + 16'384LL,
                                    fs.chunk.z * kChunkExtentMm + 16'384LL};
            w.Theta.append_event(w.Omega.now, world::WorldEventType::MicroTremor, fs.fault_id, StableId{}, fs.chunk,
                                 tremor_pos, "Tectonic shear slip micro-tremor (Psi rumble + SF<1.08 span retest)");

            auto& psi = w.Psi.chunks[fs.chunk];
            psi.chunk = fs.chunk;
            psi.last_tremor_active = true;
            psi.last_echo_delay_s = 0.08f;
            psi.last_drumminess_ratio = 0.35f;

            // Re-evaluate all spans in or adjacent to the fault chunk with marginal SF < 1.08 (70779 Q16.16)
            for (auto& sp : w.Rho.spans) {
                if (sp.collapsed) continue;
                const std::int64_t cdx = std::llabs(sp.chunk.x - fs.chunk.x);
                const std::int64_t cdy = std::llabs(sp.chunk.y - fs.chunk.y);
                const std::int64_t cdz = std::llabs(sp.chunk.z - fs.chunk.z);
                if (std::max({cdx, cdy, cdz}) > 1LL) continue;
                const std::int64_t cur_sf = compute_hoek_brown_sf_q16(sp);
                if (cur_sf < kMarginalSfQ16) {
                    ++rep.marginal_spans_retested;
                    // Seismic shaking loosens marginal keyblocks (-180 mm arch thickness, -3 GSI)
                    sp.arch_thickness_mm = std::max<std::int32_t>(300, sp.arch_thickness_mm - 180);
                    sp.gsi = std::max<std::int32_t>(15, sp.gsi - 3);
                    sp.safety_factor_q16 = compute_hoek_brown_sf_q16(sp);
                }
            }
        }
    }

    const std::size_t n = w.Rho.spans.size();
    if (n == 0) return rep;

    w.lists->look(w);
    auto chunk_water_sat_state = [&](std::size_t span) noexcept -> std::int8_t {
        // Returns 1 if >= 85% saturated, -1 if < 75% (or absent), 0 in hysteresis band [75%, 85%).
        bool found = false;
        bool high = false;
        bool low = true;
        for (const std::uint32_t ci : w.lists->chambers_at(w.lists->of_span(span))) {
            const auto& ch = w.Hcal.chambers[ci];
            if (ch.capacity_mL <= 0LL) continue;
            found = true;
            if (ch.water_mL * 100LL >= ch.capacity_mL * 85LL) {
                high = true;
                low = false;
                break;
            }
            if (ch.water_mL * 100LL >= ch.capacity_mL * 75LL) {
                low = false;
            }
        }
        if (!found || low) return -1;
        if (high) return 1;
        return 0;
    };

    struct SpanEval {
        std::int64_t sf_q16{65536};
        bool precursor{false};
        bool collapse{false};
        bool rockburst{false};
        bool sat_enter{false};
        bool sat_exit{false};
    };

    auto eval_one = [&](std::size_t idx) -> SpanEval {
        const auto& sp = w.Rho.spans[idx];
        if (sp.collapsed) return {};
        SpanEval ev{};
        const std::int8_t sat = chunk_water_sat_state(idx);
        ev.sat_enter = sat == 1 && !sp.pore_water_saturated;
        ev.sat_exit = sat == -1 && sp.pore_water_saturated;
        std::optional<world::StructuralSpan> turned; // By the water
        if (ev.sat_enter || ev.sat_exit) {
            turned = sp;
            turned->pore_water_saturated = ev.sat_enter;
            if (ev.sat_enter) turned->gsi = std::max<std::int32_t>(15, sp.gsi - 6);
        }
        const world::StructuralSpan& eff = turned ? *turned : sp;
        world::RoofCheck& check = w.Rho.checks[idx];
        if (const world::RoofCheck::From from = world::RoofCheck::from_of(eff); check.from != from) {
            check.from = from;
            check.safety_factor_q16 = compute_hoek_brown_sf_q16(eff);
            check.may_burst = check_deep_rockburst_risk(eff);
        }
        ev.sf_q16 = check.safety_factor_q16;
        ev.precursor = (!eff.precursor_pop_emitted && ev.sf_q16 >= 65536LL && ev.sf_q16 < 81920LL);
        ev.collapse = (ev.sf_q16 < 65536LL);
        ev.rockburst = (!eff.rockburst_triggered && check.may_burst);
        return ev;
    };

    // Collect collapse mutations as typed exclusive spatial StateProposals strictly in ascending span index order
    // (§3.1, §4.2)
    std::vector<world::StateProposal> proposals;
    auto commit_one = [&](std::size_t i, const SpanEval& ev) {
        auto& sp = w.Rho.spans[i];
        if (sp.collapsed) return;
        if (ev.sat_enter) {
            sp.pore_water_saturated = true;
            sp.gsi = std::max<std::int32_t>(15, sp.gsi - 6);
            ++rep.pore_water_degraded_spans;
        } else if (ev.sat_exit) {
            sp.pore_water_saturated = false;
        }
        sp.safety_factor_q16 = ev.sf_q16;
        if (ev.sf_q16 >= 81920LL) {
            // Re-arm one-shot precursor pop once shored back above SF 1.25 (2.8)
            sp.precursor_pop_emitted = false;
        }
        if (ev.precursor) {
            sp.precursor_pop_emitted = true;
            ++rep.precursor_pops;
            // Emit one-shot precursor pop acoustic cue into Psi for audio/dust particles (§9.3.1, AP4-C5)
            auto& psi = w.Psi.chunks[sp.chunk];
            psi.chunk = sp.chunk;
            psi.precursor_pop_this_tick = true;
        }
        if (ev.collapse) {
            const std::int64_t r_mm = std::clamp<std::int64_t>(sp.span_mm / 3, 900LL, 3200LL);
            world::StateProposal prop{};
            prop.proposer_id = sp.id.is_null() ? StableId{0ull, static_cast<std::uint64_t>(i)} : sp.id;
            prop.scope_id =
                StableId{static_cast<std::uint64_t>(sp.chunk.x),
                         static_cast<std::uint64_t>(sp.chunk.z) ^ (static_cast<std::uint64_t>(sp.chunk.y) << 32)};
            prop.priority = 1000u;
            prop.sequence = static_cast<std::uint64_t>(i);
            prop.conflict_aabb = AabbMm{Vec3Mm{sp.center_mm.x - r_mm, sp.center_mm.y - r_mm, sp.center_mm.z - r_mm},
                                        Vec3Mm{sp.center_mm.x + r_mm, sp.center_mm.y + r_mm, sp.center_mm.z + r_mm}};
            prop.exclusive = true;
            prop.payload = "Dcal.RoofCollapse";
            proposals.push_back(std::move(prop));
        }
        if (ev.rockburst) {
            sp.rockburst_triggered = true;
            ++rep.rockbursts;
            if (w.Rho.rooms_take_falls) {
                w.Rho.falls.push_back(world::RoofFall{i, true});
                w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, sp.chunk,
                                     sp.center_mm, "Deep-crustal hoop-stress rockburst spall");
                auto& burst = w.Psi.chunks[sp.chunk];
                burst.chunk = sp.chunk;
                burst.rockburst_this_tick = true;
                burst.last_echo_delay_s = 0.04f;
                burst.last_drumminess_ratio = 0.28f;
                return;
            }
            // Deep-crustal brittle wall rockburst spall via Manifold Voronoi -> Jolt -> conserved Dcal talus (§9.3.2)
            const std::int64_t lx_mm = floor_mod(sp.center_mm.x, kChunkExtentMm);
            const std::int64_t ly_mm = floor_mod(sp.center_mm.y, kChunkExtentMm);
            const std::int64_t lz_mm = floor_mod(sp.center_mm.z, kChunkExtentMm);
            const std::int64_t cx =
                sp.chunk.x * kChunkExtentMm + std::clamp<std::int64_t>(lx_mm, 600LL, kChunkExtentMm - 600LL);
            const std::int64_t cz =
                sp.chunk.z * kChunkExtentMm + std::clamp<std::int64_t>(lz_mm, 600LL, kChunkExtentMm - 600LL);
            const std::int64_t floor_local_y = std::max<std::int64_t>(1'000LL, ly_mm - 1'800LL);
            const std::int64_t floor_y = sp.chunk.y * kChunkExtentMm + floor_local_y;
            const std::int64_t slab_bot_local_y = std::clamp<std::int64_t>(
                std::max<std::int64_t>(ly_mm, floor_local_y + 200LL), 1'200LL, kChunkExtentMm - 1'650LL);
            const std::int64_t slab_bot_y = sp.chunk.y * kChunkExtentMm + slab_bot_local_y;

            ActiveFractureEvent rb_ev{};
            rb_ev.span_id = sp.id.is_null() ? StableId{0ull, static_cast<std::uint64_t>(i)} : sp.id;
            rb_ev.chunk = sp.chunk;
            rb_ev.detached_slab_mm =
                AabbMm{Vec3Mm{cx - 450LL, slab_bot_y, cz - 450LL}, Vec3Mm{cx + 450LL, slab_bot_y + 650LL, cz + 450LL}};
            rb_ev.floor_target_mm = Vec3Mm{cx, floor_y, cz};
            rb_ev.density_kg_m3 = std::max<std::int32_t>(100, sp.density_kg_m3);
            rb_ev.requested_shards = 8u;
            rb_ev.is_rockburst = true;
            rb_ev.initial_vel_mm_s = Vec3Mm{6'500LL, -1'500LL, 0LL};

            const std::int32_t r_carve_mm = volume_conserved_dome_radius_mm(slab_volume_mm3(rb_ev.detached_slab_mm));
            w.Dcal.add_edit_of_fall(
                sp.chunk, geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                 Vec3Mm{cx - sp.chunk.x * kChunkExtentMm, slab_bot_local_y + 325LL,
                                                        cz - sp.chunk.z * kChunkExtentMm},
                                                 Vec3Mm{}, r_carve_mm, 0u, 0u, w.Omega.now.ticks});

            const auto sim = run_voronoi_collapse_to_talus(w.Omega.world_key, rb_ev, w.Omega.now, 2u);
            rep.voronoi_shards_generated += static_cast<std::uint32_t>(sim.fracture.shards.size());
            rep.semantic_commits_applied += static_cast<std::uint32_t>(sim.semantic_commits.size());
            commit_physics_semantic_commits(w, sim.semantic_commits, sp.chunk, deferred_proposals == nullptr);

            w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, sp.chunk,
                                 sp.center_mm, "Deep-crustal hoop-stress rockburst spall");
            auto& psi = w.Psi.chunks[sp.chunk];
            psi.chunk = sp.chunk;
            psi.rockburst_this_tick = true;
            psi.last_echo_delay_s = 0.04f;
            psi.last_drumminess_ratio = 0.28f;
        }
    };

    // Most roofs are the same as in the step before, for which one thread is enough. Those of a world that was just
    // loaded, or made, were never computed.
    std::size_t anew = 0;
    if (w.Rho.checks.size() != n) {
        w.Rho.checks.resize(n);
        for (std::size_t i = 0; i < n; ++i)
            anew += !w.Rho.spans[i].collapsed && w.Rho.checks[i].from == world::RoofCheck::From{};
    }
    if (jobs && jobs->worker_count() > 1u && anew >= 64u) {
        jobs->parallel_for_deterministic(n, eval_one, commit_one);
    } else {
        for (std::size_t i = 0; i < n; ++i)
            commit_one(i, eval_one(i));
    }

    if (deferred_proposals != nullptr) {
        deferred_proposals->insert(deferred_proposals->end(), std::make_move_iterator(proposals.begin()),
                                   std::make_move_iterator(proposals.end()));
        return rep;
    }

    w.Rho.last_tick_accepted_proposals = 0u;
    w.Rho.last_tick_rejected_proposals = 0u;
    if (!proposals.empty()) {
        const auto resolved = world::resolve_proposals_deterministic(std::move(proposals));
        w.Rho.last_tick_accepted_proposals = static_cast<std::uint64_t>(resolved.accepted.size());
        w.Rho.last_tick_rejected_proposals = static_cast<std::uint64_t>(resolved.rejected.size());
        rep.rejected_proposals = static_cast<std::uint32_t>(resolved.rejected.size());
        apply_accepted_roof_collapse_proposals(w, resolved.accepted, &rep);
    }
    return rep;
}

} // namespace islwe::simulation::structure
