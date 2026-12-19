#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>

namespace islwe::simulation::structure {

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
    }
}

void apply_accepted_roof_collapse_proposals(world::World& w, std::span<const world::StateProposal> accepted,
                                            RockMechanicsStepReport* rep_out) {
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

        // Volume-conserved paired breakout CarveSphere (ceiling arch) + DepositTalus (floor rubble) in Dcal
        // (§9.3.1, AP4-B5)
        const std::int32_t r_mm = std::clamp<std::int32_t>(sp.span_mm / 3, 900, 3200);
        const std::int64_t lx_mm = floor_mod(sp.center_mm.x, kChunkExtentMm);
        const std::int64_t ly_mm = floor_mod(sp.center_mm.y, kChunkExtentMm);
        const std::int64_t lz_mm = floor_mod(sp.center_mm.z, kChunkExtentMm);

        geometry::SdfEditDelta breakout{};
        breakout.kind = geometry::SdfEditKind::CarveSphere;
        breakout.local_center_mm =
            Vec3Mm{lx_mm, std::min<std::int64_t>(kChunkExtentMm - 1000LL, ly_mm + 1600LL), lz_mm};
        breakout.radius_mm = r_mm;
        breakout.mat_id = 0;
        breakout.tick = w.Omega.now.ticks;
        w.Dcal.sdf_edits[sp.chunk].push_back(breakout);

        geometry::SdfEditDelta talus{};
        talus.kind = geometry::SdfEditKind::DepositTalus;
        talus.local_center_mm = Vec3Mm{lx_mm, std::max<std::int64_t>(1000LL, ly_mm - 2400LL), lz_mm};
        talus.radius_mm = r_mm;
        talus.mat_id = 0;
        talus.tick = w.Omega.now.ticks;
        w.Dcal.sdf_edits[sp.chunk].push_back(talus);

        // Emit acoustic shockwave event into Psi (AP4-A3)
        auto& psi = w.Psi.chunks[sp.chunk];
        psi.chunk = sp.chunk;
        psi.last_echo_delay_s = 0.06f;
        psi.last_drumminess_ratio = 0.42f;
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
            constexpr std::int64_t kMarginalSfQ16 = 70'779LL; // 1.08 * 65536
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

    struct SpanEval {
        std::int64_t sf_q16{65536};
        bool precursor{false};
        bool collapse{false};
        bool rockburst{false};
    };

    auto eval_one = [&](std::size_t idx) -> SpanEval {
        const auto& sp = w.Rho.spans[idx];
        if (sp.collapsed) return {};
        SpanEval ev{};
        ev.sf_q16 = compute_hoek_brown_sf_q16(sp);
        ev.precursor = (!sp.precursor_pop_emitted && ev.sf_q16 >= 65536LL && ev.sf_q16 < 81920LL);
        ev.collapse = (ev.sf_q16 < 65536LL);
        ev.rockburst = (!sp.rockburst_triggered && check_deep_rockburst_risk(sp));
        return ev;
    };

    // Collect collapse mutations as typed exclusive spatial StateProposals strictly in ascending span index order
    // (§3.1, §4.2)
    std::vector<world::StateProposal> proposals;
    auto commit_one = [&](std::size_t i, const SpanEval& ev) {
        auto& sp = w.Rho.spans[i];
        if (sp.collapsed) return;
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
            // Deep-crustal brittle wall rockburst spall edits + Theta event + Psi impulse (§9.3.1, AP4-C5)
            const std::int64_t lx_mm = floor_mod(sp.center_mm.x, kChunkExtentMm);
            const std::int64_t ly_mm = floor_mod(sp.center_mm.y, kChunkExtentMm);
            const std::int64_t lz_mm = floor_mod(sp.center_mm.z, kChunkExtentMm);
            w.Dcal.sdf_edits[sp.chunk].push_back(geometry::SdfEditDelta{geometry::SdfEditKind::CarveSphere,
                                                                        Vec3Mm{lx_mm, ly_mm, lz_mm}, Vec3Mm{}, 650, 0,
                                                                        0, w.Omega.now.ticks});
            w.Dcal.sdf_edits[sp.chunk].push_back(
                geometry::SdfEditDelta{geometry::SdfEditKind::DepositTalus,
                                       Vec3Mm{lx_mm, std::max<std::int64_t>(1000LL, ly_mm - 1800LL), lz_mm}, Vec3Mm{},
                                       650, 0, 0, w.Omega.now.ticks});
            w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse, sp.id, StableId{}, sp.chunk,
                                 sp.center_mm, "Deep-crustal hoop-stress rockburst spall");
            auto& psi = w.Psi.chunks[sp.chunk];
            psi.chunk = sp.chunk;
            psi.rockburst_this_tick = true;
            psi.last_echo_delay_s = 0.04f;
            psi.last_drumminess_ratio = 0.28f;
        }
    };

    if (jobs && jobs->worker_count() > 1u && n >= 64u) {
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
