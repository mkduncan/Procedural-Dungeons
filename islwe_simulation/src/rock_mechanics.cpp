#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/math/fixed_point.hpp"

#include <algorithm>

namespace islwe::simulation::structure {

std::int64_t compute_hoek_brown_sf_q16(const world::StructuralSpan& span) noexcept {
    // §8.3 exact formulas:
    // sigma_rm = floor((sigma_ci_Pa / 10) * exp_q16(floor((GSI - 100) * 65536 / 28)) / 65536)
    const std::int64_t gsi = std::clamp<std::int64_t>(span.gsi, 15LL, 90LL);
    const std::int64_t exp_arg = floor_div((gsi - 100LL) * 65536LL, 28LL);
    const std::int64_t exp_val = math::exp_q16(exp_arg);

    const std::int64_t sigma_ci_pa = std::max<std::int64_t>(1LL, static_cast<std::int64_t>(span.sigma_ci_mpa) * 1'000'000LL);
    const WideInt128 rm_num = wide_mul_u64(static_cast<std::uint64_t>(sigma_ci_pa / 10LL),
                                           static_cast<std::uint64_t>(std::max<std::int64_t>(0LL, exp_val)));
    const std::int64_t sigma_rm_pa = static_cast<std::int64_t>(wide_shr_u(rm_num, 16).lo);

    // Effective unsupported span L_eff = max(0.5m, L_raw - shoring) in mm
    const std::int64_t l_eff_mm = std::max<std::int64_t>(500LL, static_cast<std::int64_t>(span.span_mm) - span.shoring_support_mm);
    const std::int64_t t_arch_mm = std::max<std::int64_t>(250LL, static_cast<std::int64_t>(span.arch_thickness_mm));

    // rho * g in (Pa / m) = density_kg_m3 * 981 / 100
    const std::int64_t rho_g = (static_cast<std::int64_t>(span.density_kg_m3) * 981LL) / 100LL;
    // q_arch = rho * g * t_arch_m; q_loose = 0.35 * rho * g * L_eff_m
    const std::int64_t q_arch_pa  = (rho_g * t_arch_mm) / 1000LL;
    const std::int64_t q_loose_pa = (rho_g * 35LL * l_eff_mm) / 100'000LL;
    const std::int64_t q_tot_pa = q_arch_pa + q_loose_pa;

    // sigma_demand = (q_tot * L_eff^2) / (2 * t_arch^2)
    const WideInt128 l2 = wide_mul_u64(static_cast<std::uint64_t>(l_eff_mm), static_cast<std::uint64_t>(l_eff_mm));
    const WideInt128 num = wide_mul(wide_from_u64(static_cast<std::uint64_t>(std::max<std::int64_t>(1LL, q_tot_pa))), l2);
    const WideInt128 den = wide_mul_u64(2ull, static_cast<std::uint64_t>(t_arch_mm) * static_cast<std::uint64_t>(t_arch_mm));
    const std::int64_t sigma_demand_pa = std::max<std::int64_t>(1LL, static_cast<std::int64_t>(wide_div_u(num, den).lo));

    // SF_q16 = floor(sigma_rm * 65536 / max(1, sigma_demand))
    const WideInt128 sf_num = wide_shl(wide_from_u64(static_cast<std::uint64_t>(sigma_rm_pa)), 16);
    const WideInt128 sf_q = wide_div_u(sf_num, wide_from_u64(static_cast<std::uint64_t>(sigma_demand_pa)));
    if (sf_q.hi != 0 || sf_q.lo > 0x7FFFFFFFull) return 0x7FFFFFFFLL;
    return static_cast<std::int64_t>(sf_q.lo);
}

bool check_deep_rockburst_risk(const world::StructuralSpan& span) noexcept {
    // Deep-crustal hoop-stress rockbursts (Z_depth > 2,500 m in brittle Granite=1, Basalt=7, Peridotite=12) (§8.3)
    if (span.depth_m <= 2'500) return false;
    if (span.rock_unit_id != 1 && span.rock_unit_id != 7 && span.rock_unit_id != 12) return false;
    if (span.shoring_support_mm >= 1500) return false; // Yielding iron rock-bolts mitigate spalling

    // sigma_theta = 2.4 * rho * g * Z_depth > 0.45 * sigma_ci
    const std::int64_t sigma_theta_pa = (24LL * span.density_kg_m3 * 981LL * span.depth_m) / 1000LL;
    const std::int64_t limit_pa = (45LL * span.sigma_ci_mpa * 1'000'000LL) / 100LL;
    return sigma_theta_pa > limit_pa;
}

RockMechanicsStepReport step_rock_mechanics(world::World& w) {
    RockMechanicsStepReport rep{};
    for (auto& sp : w.Rho.spans) {
        if (sp.collapsed) continue;
        sp.safety_factor_q16 = compute_hoek_brown_sf_q16(sp);

        // Precursor fair telegraphing when 1.00 <= SF < 1.25 (65536 .. 81920) (§8.3)
        if (sp.safety_factor_q16 >= 65536LL && sp.safety_factor_q16 < 81920LL) {
            sp.precursor_pop_emitted = true;
            ++rep.precursor_pops;
        }

        // Roof collapse when SF < 1.00
        if (sp.safety_factor_q16 < 65536LL) {
            sp.collapsed = true;
            ++rep.roof_collapses;

            w.Theta.append_event(w.Omega.now, world::WorldEventType::RoofCollapse,
                                 sp.id, StableId{}, sp.chunk, sp.center_mm,
                                 "Hoek-Brown roof collapse (SF < 1.00)");

            // Volume-conserved CollapseTalus SdfEditDelta appended to Dcal
            geometry::SdfEditDelta talus{};
            talus.kind = geometry::SdfEditKind::DepositTalus;
            talus.local_center_mm = Vec3Mm{
                floor_mod(sp.center_mm.x, kChunkExtentMm),
                std::max<std::int64_t>(1000LL, floor_mod(sp.center_mm.y, kChunkExtentMm) - 2400LL),
                floor_mod(sp.center_mm.z, kChunkExtentMm)
            };
            talus.radius_mm = std::clamp<std::int32_t>(sp.span_mm / 3, 900, 3200);
            talus.mat_id = 0;
            talus.tick = w.Omega.now.ticks;
            w.Dcal.sdf_edits[sp.chunk].push_back(talus);
        }

        if (!sp.rockburst_triggered && check_deep_rockburst_risk(sp)) {
            sp.rockburst_triggered = true;
            ++rep.rockbursts;
        }
    }
    return rep;
}

} // namespace islwe::simulation::structure
