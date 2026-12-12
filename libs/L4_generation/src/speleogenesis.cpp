#include "islwe/generation/speleogenesis.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/math/predicates.hpp"

#include <algorithm>

namespace islwe::generation::speleogenesis {

namespace {

inline std::array<std::uint8_t, 28> encode_portal_scope(std::int64_t ix, std::int64_t iy, std::int64_t iz,
                                                        int axis) noexcept {
    std::array<std::uint8_t, 28> buf{};
    encode_i64_le(buf.data() + 0, ix);
    encode_i64_le(buf.data() + 8, iy);
    encode_i64_le(buf.data() + 16, iz);
    encode_i32_le(buf.data() + 24, axis);
    return buf;
}

inline std::int64_t global_y_mm(const WorldPosition& pos) noexcept {
    std::int64_t m_mm = 0;
    if (!checked_mul(pos.macro.y, kMacroExtentMm, &m_mm)) return 0;
    return m_mm + static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y;
}

inline Vec3Mm global_horiz_in_macro_aware(const WorldPosition& pos) noexcept {
    // Preserve exact bit-compatibility for macro (0, 0, 0) while keeping seamless continuity across adjacent macros.
    constexpr std::int64_t kMaxSafeMacros = 4'000'000LL;
    const std::int64_t mx = (pos.macro.x >= -kMaxSafeMacros && pos.macro.x <= kMaxSafeMacros)
                                ? pos.macro.x
                                : floor_mod(pos.macro.x, 4096LL);
    const std::int64_t mz = (pos.macro.z >= -kMaxSafeMacros && pos.macro.z <= kMaxSafeMacros)
                                ? pos.macro.z
                                : floor_mod(pos.macro.z, 4096LL);
    return Vec3Mm{mx * kMacroExtentMm + static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x, 0LL,
                  mz * kMacroExtentMm + static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z};
}

} // namespace

std::int64_t sample_water_table_y_mm(const geology::GeologyContext& ctx, const WorldPosition& pos) noexcept {
    const Vec3Mm loc = global_horiz_in_macro_aware(pos);
    // Smooth regional piezometric head surface W(x, z) centered near -185 m (boundary of Regime 0/1)
    const std::int64_t n1 = math::fbm_gradient_noise3(ctx.world_key, 0xA901u, loc, 524'288LL, 3);
    const std::int64_t n2 = math::grad_noise3_q16(ctx.world_key, 0xA902u, loc, 131'072LL).value_q16;
    return -185'000LL + math::mul_q16(n1, 120'000LL) + math::mul_q16(n2, 24'000LL);
}

CaveSample sample_cave(const geology::GeologyContext& ctx, const WorldPosition& pos,
                       const geology::GeologySample& geo) noexcept {
    CaveSample out{};
    out.stress = geo.province.stress;
    const std::int64_t y_mm = global_y_mm(pos);
    out.water_table_y_mm = sample_water_table_y_mm(ctx, pos);
    out.dy_water_mm = y_mm - out.water_table_y_mm;
    const auto& rock = geology::rock_unit_by_id(geo.rock_id);

    // Causal 9-process precedence dispatch (§6.1.1):
    // 1) IceCave -> 2) EvaporiteGeode -> 3) LavaTube -> 4) HypogeneSulfuric ->
    // 5) Soluble Karst (Vadose / Keyhole / Phreatic) -> 6) TalusCollapse ->
    // 7) TectonicFissure -> 8) Intact host (causal_cave_present=false)
    const std::int64_t karst_scale_q16 = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(ctx.karst_solubility_scale_u16) * 2LL, 45'875LL, 85'196LL); // 0.70..1.30x
    if (geo.province.lithology == geology::LithologyClass::CryoGlacialShelf &&
        geo.temperature_mK < geology::glacial_ice_constants().freezing_point_mK &&
        geo.regime == geology::DepthRegime::EpikarstVadose) {
        out.process = CaveProcess::IceCave;
        out.profile = geometry::PassageProfile::PhreaticTube;
        out.component_id = "ALG-CAVE-ICECAVE-v3";
        out.suggested_radius_mm = 3600;
    } else if (rock.id == 9 && geo.intrusion.thermal_plume_mK > 2000) {
        out.process = CaveProcess::EvaporiteGeode;
        out.profile = geometry::PassageProfile::PhreaticTube;
        out.component_id = "ALG-CAVE-SELENITE-v3";
        out.suggested_radius_mm = 7800;
        out.is_megachamber = true;
    } else if (rock.lava_tube_host) {
        out.process = CaveProcess::LavaTube;
        out.profile = geometry::PassageProfile::LavaTube;
        out.component_id = "ALG-CAVE-LAVA-TUBE-v3";
        out.suggested_radius_mm = 4200;
    } else if (out.dy_water_mm < -12'000LL && geo.h2s_upwelling) {
        out.process = CaveProcess::HypogeneSulfuric;
        out.profile = geometry::PassageProfile::MegaChamber;
        out.component_id = "ALG-CAVE-HYPOGENE-v3";
        out.suggested_radius_mm = 16'000; // Up to 64 m span cupola megachambers (§6.1)
        out.is_megachamber = true;
    } else if (rock.soluble_for_karst) {
        if (out.dy_water_mm > 4'000LL) {
            out.process = CaveProcess::VadoseKarst;
            out.profile = geometry::PassageProfile::Canyon;
            out.component_id = "ALG-CAVE-VADOSE-v3";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3400LL, karst_scale_q16));
        } else if (out.dy_water_mm >= -4'000LL) {
            out.process = CaveProcess::EpiphreaticKeyhole;
            out.profile = geometry::PassageProfile::Keyhole;
            out.component_id = "ALG-CAVE-KEYHOLE-v3";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3800LL, karst_scale_q16));
        } else {
            out.process = CaveProcess::PhreaticConduit;
            out.profile = geometry::PassageProfile::PhreaticTube;
            out.component_id = "ALG-CAVE-PHREATIC-v3";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3600LL, karst_scale_q16));
        }
    } else if (rock.base_gsi < 45 || geo.effective_gsi < 45) {
        out.process = CaveProcess::TalusCollapse;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-TALUS-v3";
        out.suggested_radius_mm = 4800;
    } else if (geo.fault.in_damage_zone || geo.fault.fracture_accepted) {
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v3";
        out.suggested_radius_mm = 2600;
    } else {
        // Intact non-soluble un-faulted host rock: no spontaneous speleogenesis (portal-only tight jointing)
        out.causal_cave_present = false;
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v3";
        out.suggested_radius_mm = 1900;
    }

    return out;
}

SharedPortal3D compute_shared_portal_3d(const WorldKey& world_key, std::int64_t ix, std::int64_t iy, std::int64_t iz,
                                        int axis) noexcept {
    SharedPortal3D p{};
    p.axis = axis;
    p.forced_spanning = is_forced_spanning_portal_3d(ix, iy, iz, axis);

    const auto scope = encode_portal_scope(ix, iy, iz, axis);
    const auto st = derive_philox_stream(world_key, "ISLWE/PORTAL/3D", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    if (p.forced_spanning) {
        p.open = true;
    } else if (axis == 1) {
        // Non-forced vertical shaft probability p_vert = 0.16 (§6.2)
        p.open = bernoulli_raw(10486u, w); // round(0.16 * 65535) = 10486
    } else {
        // Non-forced horizontal face probability p_horiz = 0.40 (§6.2)
        p.open = bernoulli_raw(26214u, w); // round(0.40 * 65535) = 26214
    }

    // Center portal coordinates safely within interior of 32.768 m face
    if (axis == 1) {
        p.offset_u_mm = 11'000 + static_cast<std::int32_t>(w[1] % 10'768u);
        p.offset_v_mm = 11'000 + static_cast<std::int32_t>(w[2] % 10'768u);
        p.radius_mm = 2600 + static_cast<std::int32_t>(w[3] % 1200u);
    } else {
        p.offset_u_mm = 11'000 + static_cast<std::int32_t>(w[1] % 10'768u);
        // Horizontal portal elevation centered around local mid-lower floor [11.5m . 16.5m]
        p.offset_v_mm = 11'500 + static_cast<std::int32_t>(w[2] % 5'000u);
        p.radius_mm = 3100 + static_cast<std::int32_t>(w[3] % 1300u);
    }
    return p;
}

CaveSkeleton generate_cave_skeleton(const WorldKey& world_key, ChunkCoord3D chunk, const CaveSample& cave_sample) {
    CaveSkeleton sk{};
    sk.chunk = chunk;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    auto st = derive_philox_stream(world_key, "ISLWE/CAVE/SKELETON", scope, 0u);

    const std::uint32_t base_nodes = 12u + uniform_int(21u, st.counter, st.key); // 12..32 base + shaft/junctions <= 36
    sk.nodes.reserve(36u);

    // Node 0 is always the central chamber hub
    sk.nodes.push_back(CaveNode{0u, Vec3Mm{16'384, 14'000, 16'384}, cave_sample.suggested_radius_mm, true, false});

    std::vector<std::pair<std::uint32_t, std::uint32_t>> shaft_pairs;
    for (std::uint32_t i = 1; i < base_nodes; ++i) {
        const auto w = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        CaveNode cn{};
        cn.index = static_cast<std::uint32_t>(sk.nodes.size());
        cn.pos_mm = Vec3Mm{4'000LL + static_cast<std::int64_t>(w[0] % 24'768u),
                           5'000LL + static_cast<std::int64_t>(w[1] % 22'000u),
                           4'000LL + static_cast<std::int64_t>(w[2] % 24'768u)};
        cn.radius_mm = 1'300 + static_cast<std::int32_t>(w[3] % 2'800u);
        cn.is_junction = ((w[3] & 7u) == 0u);
        // Real vertical shaft pair (upper rim + lower sump >= 8 m directly below, AP3-C4)
        if (((w[3] & 15u) == 3u || (i == 3u && cave_sample.process == CaveProcess::VadoseKarst)) &&
            sk.nodes.size() + 2u <= 34u) {
            cn.pos_mm.y = 22'500LL + static_cast<std::int64_t>(w[1] % 4'500u);
            cn.is_vertical_shaft = true;
            const std::uint32_t top_idx = cn.index;
            sk.nodes.push_back(cn);

            CaveNode bot{};
            bot.index = static_cast<std::uint32_t>(sk.nodes.size());
            bot.pos_mm = Vec3Mm{cn.pos_mm.x, std::max<std::int64_t>(5'000LL, cn.pos_mm.y - 10'500LL), cn.pos_mm.z};
            bot.radius_mm = cn.radius_mm;
            bot.is_vertical_shaft = true;
            const std::uint32_t bot_idx = bot.index;
            sk.nodes.push_back(bot);
            shaft_pairs.emplace_back(top_idx, bot_idx);
        } else {
            sk.nodes.push_back(cn);
        }
    }

    auto segments_cross_xz = [](Vec3Mm a0, Vec3Mm a1, Vec3Mm b0, Vec3Mm b1, Vec3Mm& cross_a, Vec3Mm& cross_b) -> bool {
        const int o1 = math::orient2d_mm(a0.x, a0.z, a1.x, a1.z, b0.x, b0.z);
        const int o2 = math::orient2d_mm(a0.x, a0.z, a1.x, a1.z, b1.x, b1.z);
        const int o3 = math::orient2d_mm(b0.x, b0.z, b1.x, b1.z, a0.x, a0.z);
        const int o4 = math::orient2d_mm(b0.x, b0.z, b1.x, b1.z, a1.x, a1.z);
        if (o1 * o2 >= 0 || o3 * o4 >= 0) return false;
        const std::int64_t dax = a1.x - a0.x, daz = a1.z - a0.z;
        const std::int64_t dbx = b1.x - b0.x, dbz = b1.z - b0.z;
        const std::int64_t denom = dax * dbz - daz * dbx;
        if (denom == 0) return false;
        const std::int64_t t_num = (b0.x - a0.x) * dbz - (b0.z - a0.z) * dbx;
        const std::int64_t u_num = (b0.x - a0.x) * daz - (b0.z - a0.z) * dax;
        const std::int64_t t_q16 = std::clamp<std::int64_t>((t_num * 65536LL) / denom, 0LL, 65536LL);
        const std::int64_t u_q16 = std::clamp<std::int64_t>((u_num * 65536LL) / denom, 0LL, 65536LL);
        cross_a = Vec3Mm{a0.x + math::mul_q16(dax, t_q16), a0.y + math::mul_q16(a1.y - a0.y, t_q16),
                         a0.z + math::mul_q16(daz, t_q16)};
        cross_b = Vec3Mm{b0.x + math::mul_q16(dbx, u_q16), b0.y + math::mul_q16(b1.y - b0.y, u_q16),
                         b0.z + math::mul_q16(dbz, u_q16)};
        return true;
    };

    auto push_single_edge = [&](std::uint32_t a, std::uint32_t b, bool is_shaft_edge, bool is_overpass) {
        const auto& na = sk.nodes[a];
        const auto& nb = sk.nodes[b];
        CaveEdge e{};
        e.from = a;
        e.to = b;
        e.radius_mm = std::min(na.radius_mm, nb.radius_mm);
        e.profile = is_shaft_edge ? geometry::PassageProfile::PitchShaft : cave_sample.profile;
        e.grade_separated_overpass = is_overpass;

        const std::int64_t dx = nb.pos_mm.x - na.pos_mm.x;
        const std::int64_t dy = nb.pos_mm.y - na.pos_mm.y;
        const std::int64_t dz = nb.pos_mm.z - na.pos_mm.z;
        const std::int64_t horiz =
            static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
        const std::int64_t ady = (dy < 0) ? -dy : dy;

        if (is_shaft_edge || horiz < 600LL) {
            // Vertical shaft 4-point B-spline with slight dissolution flute offset
            const Vec3Mm c1{na.pos_mm.x + 280LL, na.pos_mm.y + dy / 3, na.pos_mm.z - 220LL};
            const Vec3Mm c2{nb.pos_mm.x - 240LL, na.pos_mm.y + (2 * dy) / 3, nb.pos_mm.z + 260LL};
            e.control_points = {na.pos_mm, c1, c2, nb.pos_mm};
        } else {
            // 4-point non-collinear uniform clamped cubic B-spline with deterministic lateral meander (§6.2, AP3-C4)
            const auto mw = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            const std::int64_t perp_x = (-dz * 65536LL) / std::max<std::int64_t>(1LL, horiz);
            const std::int64_t perp_z = (dx * 65536LL) / std::max<std::int64_t>(1LL, horiz);
            const std::int64_t bend1 =
                static_cast<std::int64_t>(mw[0] % 3'601u) - 1'800LL; // +/-1.8 m deterministic lateral meander
            const std::int64_t bend2 = static_cast<std::int64_t>(mw[1] % 3'601u) - 1'800LL;
            const std::int64_t bend_y = static_cast<std::int64_t>(mw[2] % 1'201u) - 600LL;
            // Tectonic joint elongation bias along province sigma_1 azimuth scaled by stress anisotropy (§5.1)
            const std::int64_t s1 = std::max<std::int64_t>(1LL, cave_sample.stress.sigma_1_q16);
            const std::int64_t s3 = std::clamp<std::int64_t>(cave_sample.stress.sigma_3_q16, 0LL, s1);
            const std::int64_t aniso_q16 = std::clamp<std::int64_t>(((s1 - s3) * 65'536LL) / s1, 0LL, 65'536LL);
            const std::int64_t sx_q16 = math::cos_q16(cave_sample.stress.azimuth_q16);
            const std::int64_t sz_q16 = math::sin_q16(cave_sample.stress.azimuth_q16);
            const std::int64_t stress_bias_mm = math::mul_q16(900LL, aniso_q16);
            const std::int64_t sb_x = math::mul_q16(sx_q16, stress_bias_mm);
            const std::int64_t sb_z = math::mul_q16(sz_q16, stress_bias_mm);
            const Vec3Mm c1{
                std::clamp<std::int64_t>(na.pos_mm.x + dx / 3 + math::mul_q16(perp_x, bend1) + sb_x, 2'400LL, 30'368LL),
                std::clamp<std::int64_t>(na.pos_mm.y + dy / 3 + bend_y, 3'500LL, 29'000LL),
                std::clamp<std::int64_t>(na.pos_mm.z + dz / 3 + math::mul_q16(perp_z, bend1) + sb_z, 2'400LL,
                                         30'368LL)};
            const Vec3Mm c2{std::clamp<std::int64_t>(na.pos_mm.x + (2 * dx) / 3 + math::mul_q16(perp_x, bend2) - sb_x,
                                                     2'400LL, 30'368LL),
                            std::clamp<std::int64_t>(na.pos_mm.y + (2 * dy) / 3 - bend_y / 2, 3'500LL, 29'000LL),
                            std::clamp<std::int64_t>(na.pos_mm.z + (2 * dz) / 3 + math::mul_q16(perp_z, bend2) - sb_z,
                                                     2'400LL, 30'368LL)};
            e.control_points = {na.pos_mm, c1, c2, nb.pos_mm};
        }

        // Capability graphs: G_walk, G_traverse, G_fluid, Minecart, Hoist (§6.2)
        const std::int32_t width_mm = e.radius_mm * 2;
        const std::int32_t height_mm = e.radius_mm * 2;
        if (width_mm >= 100) {
            e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
            ++sk.g_fluid_edges;
        }
        const bool gentle_slope = (!is_shaft_edge && horiz > 0 && ady * 1000 <= horiz * 781);
        if (width_mm >= 900 && height_mm >= 1800 && gentle_slope && cave_sample.dy_water_mm > -600) {
            e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Walk);
            if (e.radius_mm >= 2'600 && ady * 1000 <= horiz * 250) {
                e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
            }
            ++sk.g_walk_edges;
            ++sk.g_traverse_edges;
        } else if (width_mm >= 680) {
            if (cave_sample.dy_water_mm <= -600) {
                e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Swim) |
                                     static_cast<std::uint16_t>(world::TraversalCapability::Dive);
            } else if (!gentle_slope || is_shaft_edge) {
                e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Climb);
                if (is_shaft_edge && width_mm >= 1'800) {
                    e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Hoist);
                }
            } else {
                e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Crawl);
            }
            ++sk.g_traverse_edges;
        }
        if (!is_shaft_edge && horiz >= 1'600LL && horiz <= static_cast<std::int64_t>(kMaxJumpableChasmMm) &&
            (ady >= 600LL || (sk.edges.size() % 5u) == 2u)) {
            e.is_jumpable_chasm = true;
            e.chasm_gap_mm = static_cast<std::int32_t>(horiz);
            ++sk.jumpable_chasm_edges;
        }
        sk.edges.push_back(std::move(e));
    };

    auto make_edge = [&](std::uint32_t a, std::uint32_t b, bool is_shaft_edge = false) {
        if (a == b || a >= sk.nodes.size() || b >= sk.nodes.size()) return;
        const Vec3Mm pa = sk.nodes[a].pos_mm;
        const Vec3Mm pb = sk.nodes[b].pos_mm;
        const std::int32_t r_new = std::min(sk.nodes[a].radius_mm, sk.nodes[b].radius_mm);

        // True 2D plan-crossing overpass vs junction merge check (§6.2, AP3-C4)
        bool is_overpass = false;
        if (!is_shaft_edge) {
            for (const auto& prev : sk.edges) {
                if (prev.from == a || prev.to == a || prev.from == b || prev.to == b) continue;
                Vec3Mm ca{}, cb{};
                if (segments_cross_xz(pa, pb, sk.nodes[prev.from].pos_mm, sk.nodes[prev.to].pos_mm, ca, cb)) {
                    const std::int64_t vsep = (ca.y > cb.y) ? (ca.y - cb.y) : (cb.y - ca.y);
                    const std::int64_t req_sep =
                        static_cast<std::int64_t>(r_new) + static_cast<std::int64_t>(prev.radius_mm) + 2400LL;
                    if (vsep >= req_sep) {
                        is_overpass = true;
                        break;
                    } else if (sk.nodes.size() < 36u) {
                        // Insufficient septum -> merge at explicit karst junction node!
                        CaveNode jn{};
                        jn.index = static_cast<std::uint32_t>(sk.nodes.size());
                        jn.pos_mm = Vec3Mm{(ca.x + cb.x) / 2, (ca.y + cb.y) / 2, (ca.z + cb.z) / 2};
                        jn.radius_mm = std::max(r_new, prev.radius_mm);
                        jn.is_junction = true;
                        const std::uint32_t j_idx = jn.index;
                        sk.nodes.push_back(jn);
                        push_single_edge(a, j_idx, false, false);
                        push_single_edge(j_idx, b, false, false);
                        return;
                    }
                }
            }
        }
        push_single_edge(a, b, is_shaft_edge, is_overpass);
    };

    const std::uint32_t initial_node_count = static_cast<std::uint32_t>(sk.nodes.size());
    // Connect vertical shaft pairs first with explicit PitchShaft edges
    std::vector<bool> connected(initial_node_count, false);
    connected[0] = true;
    for (const auto& [top_i, bot_i] : shaft_pairs) {
        make_edge(0u, top_i, false);
        make_edge(top_i, bot_i, true);
        connected[top_i] = true;
        connected[bot_i] = true;
    }

    // Build spanning tree + anastomotic cycles
    for (std::uint32_t i = 1; i < initial_node_count; ++i) {
        if (connected[i]) continue;
        const std::uint32_t parent = (i < 4) ? 0u : uniform_int(i, st.counter, st.key);
        make_edge(parent, i, false);
        connected[i] = true;
    }
    const std::uint32_t extra_loops = std::min<std::uint32_t>(6u, initial_node_count / 3u);
    for (std::uint32_t k = 0; k < extra_loops; ++k) {
        const std::uint32_t a = uniform_int(initial_node_count, st.counter, st.key);
        const std::uint32_t b =
            (a + 1u + uniform_int(initial_node_count - 1u, st.counter, st.key)) % initial_node_count;
        make_edge(a, b, false);
    }

    return sk;
}

namespace {

[[nodiscard]] ISLWE_FORCEINLINE std::int64_t iabs64_sp(std::int64_t v) noexcept {
    return (v < 0) ? -v : v;
}

[[nodiscard]] ISLWE_FORCEINLINE std::uint32_t fast_isqrt64_sp(std::uint64_t x) noexcept {
    if (x == 0ull) return 0u;
    if (x < (1ull << 52)) {
        auto r = static_cast<std::uint64_t>(math::fast_sqrt_d(static_cast<double>(x)));
        if (r * r > x) {
            --r;
        } else if ((r + 1ull) * (r + 1ull) <= x) {
            ++r;
        }
        return static_cast<std::uint32_t>(r);
    }
    return static_cast<std::uint32_t>(isqrt128(wide_from_u64(x)));
}

std::int32_t integer_cos_q16_to_deg(std::int64_t abs_cos_q16) noexcept {
    // Monotonic piecewise lookup table for arccos(cos_theta) in degrees [0..90] using Q16.16 cosines
    static constexpr std::array<std::int32_t, 19> kCosDeg5Q16 = {{
        65'536, 65'286, 64'540, 63'303, 61'583, 59'396, 56'756, 53'684, 50'203, 46'341,
        42'126, 37'590, 32'768, 27'697, 22'415, 16'962, 11'380, 5'712,  0,
    }};
    const std::int64_t clamped = std::clamp<std::int64_t>(abs_cos_q16, 0LL, 65'536LL);
    for (std::size_t i = 0; i + 1u < kCosDeg5Q16.size(); ++i) {
        const std::int64_t hi = kCosDeg5Q16[i];
        const std::int64_t lo = kCosDeg5Q16[i + 1u];
        if (clamped >= lo) {
            const std::int64_t span = std::max<std::int64_t>(1LL, hi - lo);
            const std::int64_t frac_deg = ((hi - clamped) * 5LL + span / 2LL) / span;
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(static_cast<std::int64_t>(i) * 5LL + frac_deg, 0LL, 90LL));
        }
    }
    return 90;
}

template <class SdfFn> Vec3Mm bisect_sdf_surface(const SdfFn& sdf_mm_fn, Vec3Mm p_void, Vec3Mm p_solid) {
    Vec3Mm lo = p_void;
    Vec3Mm hi = p_solid;
    for (int step = 0; step < 10; ++step) {
        if (std::max({std::llabs(hi.x - lo.x), std::llabs(hi.y - lo.y), std::llabs(hi.z - lo.z)}) <= 2LL) break;
        const Vec3Mm mid{floor_div(lo.x + hi.x, 2LL), floor_div(lo.y + hi.y, 2LL), floor_div(lo.z + hi.z, 2LL)};
        if (sdf_mm_fn(mid) <= 0) {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return hi;
}

template <class SdfFn> Vec3Mm estimate_sdf_normal_q16(const SdfFn& sdf_mm_fn, Vec3Mm p) {
    constexpr std::int64_t kEpsMm = 160LL;
    const std::int64_t gx = sdf_mm_fn(Vec3Mm{p.x + kEpsMm, p.y, p.z}) - sdf_mm_fn(Vec3Mm{p.x - kEpsMm, p.y, p.z});
    const std::int64_t gy = sdf_mm_fn(Vec3Mm{p.x, p.y + kEpsMm, p.z}) - sdf_mm_fn(Vec3Mm{p.x, p.y - kEpsMm, p.z});
    const std::int64_t gz = sdf_mm_fn(Vec3Mm{p.x, p.y, p.z + kEpsMm}) - sdf_mm_fn(Vec3Mm{p.x, p.y, p.z - kEpsMm});
    const std::uint64_t ux = static_cast<std::uint64_t>(iabs64_sp(gx));
    const std::uint64_t uy = static_cast<std::uint64_t>(iabs64_sp(gy));
    const std::uint64_t uz = static_cast<std::uint64_t>(iabs64_sp(gz));
    const std::int64_t n_len =
        ((ux | uy | uz) <= 20'000'000ull)
            ? static_cast<std::int64_t>(fast_isqrt64_sp(ux * ux + uy * uy + uz * uz))
            : static_cast<std::int64_t>(
                  isqrt128(wide_add(wide_add(wide_mul_i64(gx, gx), wide_mul_i64(gy, gy)), wide_mul_i64(gz, gz))));
    if (n_len <= 0) return Vec3Mm{0, math::kOneQ16, 0};
    return Vec3Mm{(gx * math::kOneQ16) / n_len, (gy * math::kOneQ16) / n_len, (gz * math::kOneQ16) / n_len};
}

bool is_clear_of_walk_corridors(const SpeleothemGrowthContext& ctx, Vec3Mm p_mm, std::int64_t extra_rad_mm) noexcept {
    if (ctx.walk_corridor_segments_mm.empty()) return true;
    const std::int64_t min_d =
        static_cast<std::int64_t>(ctx.walk_clearance_mm) + std::max<std::int64_t>(0LL, extra_rad_mm);
    if (min_d <= 20'000'000LL) {
        const std::uint64_t min_d2_64 = static_cast<std::uint64_t>(min_d) * static_cast<std::uint64_t>(min_d);
        bool all_small = true;
        for (const auto& [a, b] : ctx.walk_corridor_segments_mm) {
            const std::int64_t min_y = std::min(a.y, b.y) - 2'800LL;
            const std::int64_t max_y = std::max(a.y, b.y) + 2'800LL;
            if (p_mm.y < min_y || p_mm.y > max_y) continue;
            const std::int64_t abx = b.x - a.x;
            const std::int64_t abz = b.z - a.z;
            const std::int64_t apx = p_mm.x - a.x;
            const std::int64_t apz = p_mm.z - a.z;
            if ((static_cast<std::uint64_t>(iabs64_sp(abx)) | static_cast<std::uint64_t>(iabs64_sp(abz)) |
                 static_cast<std::uint64_t>(iabs64_sp(apx)) | static_cast<std::uint64_t>(iabs64_sp(apz))) >
                20'000'000ull) {
                all_small = false;
                break;
            }
            const std::uint64_t ab2 = static_cast<std::uint64_t>(abx * abx + abz * abz);
            std::int64_t closest_x = a.x;
            std::int64_t closest_z = a.z;
            if (ab2 > 0ull) {
                const std::int64_t dot_num = apx * abx + apz * abz;
                std::int64_t t_q16 = 0;
                if (dot_num >= 0) {
                    const std::uint64_t udot = static_cast<std::uint64_t>(dot_num);
                    if (udot > ab2) {
                        t_q16 = math::kOneQ16;
                    } else if (udot < (1ull << 47)) {
                        t_q16 = static_cast<std::int64_t>((udot << 16) / ab2);
                    } else {
                        t_q16 = static_cast<std::int64_t>(
                            wide_div_u(wide_shl(wide_from_u64(udot), 16), wide_from_u64(ab2)).lo);
                    }
                }
                closest_x = a.x + math::mul_q16_bounded(abx, t_q16);
                closest_z = a.z + math::mul_q16_bounded(abz, t_q16);
            }
            const std::int64_t dx = p_mm.x - closest_x;
            const std::int64_t dz = p_mm.z - closest_z;
            const std::uint64_t ux = static_cast<std::uint64_t>(iabs64_sp(dx));
            const std::uint64_t uz = static_cast<std::uint64_t>(iabs64_sp(dz));
            if ((ux | uz) <= 2'000'000'000ull) {
                if (ux * ux + uz * uz <= min_d2_64) return false;
            } else {
                const WideInt128 dist2 = wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz));
                if (wide_cmp_u(dist2, wide_from_u64(min_d2_64)) <= 0) return false;
            }
        }
        if (all_small) return true;
    }
    const WideInt128 min_d2 = wide_mul_i64(min_d, min_d);
    for (const auto& [a, b] : ctx.walk_corridor_segments_mm) {
        const std::int64_t min_y = std::min(a.y, b.y) - 2'800LL;
        const std::int64_t max_y = std::max(a.y, b.y) + 2'800LL;
        if (p_mm.y < min_y || p_mm.y > max_y) continue;
        const std::int64_t abx = b.x - a.x;
        const std::int64_t abz = b.z - a.z;
        const std::int64_t apx = p_mm.x - a.x;
        const std::int64_t apz = p_mm.z - a.z;
        const WideInt128 ab2 = wide_add(wide_mul_i64(abx, abx), wide_mul_i64(abz, abz));
        std::int64_t closest_x = a.x;
        std::int64_t closest_z = a.z;
        if (ab2.hi != 0 || ab2.lo > 0u) {
            const WideInt128 dot_num = wide_add(wide_mul_i64(apx, abx), wide_mul_i64(apz, abz));
            std::int64_t t_q16 = 0;
            if (static_cast<std::int64_t>(dot_num.hi) >= 0) {
                if (wide_cmp_u(dot_num, ab2) > 0) {
                    t_q16 = math::kOneQ16;
                } else {
                    t_q16 = static_cast<std::int64_t>(wide_div_u(wide_shl(dot_num, 16), ab2).lo);
                }
            }
            closest_x = a.x + math::mul_q16(abx, t_q16);
            closest_z = a.z + math::mul_q16(abz, t_q16);
        }
        const std::int64_t dx = p_mm.x - closest_x;
        const std::int64_t dz = p_mm.z - closest_z;
        const WideInt128 dist2 = wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz));
        if (wide_cmp_u(dist2, min_d2) <= 0) return false;
    }
    return true;
}

} // namespace

std::int32_t integrate_speleothem_mass_g(std::int32_t cross_section_area_cm2, std::int32_t kinetic_rate_q16,
                                         std::int32_t saturation_ratio_q16, std::int32_t hydrological_age_kyr,
                                         bool ice_freeze_drip, std::int32_t temperature_mK) noexcept {
    if (cross_section_area_cm2 <= 0 || kinetic_rate_q16 <= 0 || hydrological_age_kyr <= 0) return 0;
    std::int64_t excess_q16 = 0;
    if (ice_freeze_drip) {
        if (temperature_mK >= 273'150) return 0;
        excess_q16 = std::clamp<std::int64_t>(
            ((273'150LL - static_cast<std::int64_t>(temperature_mK)) * 65'536LL) / 10'000LL, 1LL, 196'608LL);
    } else {
        excess_q16 = std::max<std::int64_t>(0LL, static_cast<std::int64_t>(saturation_ratio_q16) - 65'536LL);
        if (excess_q16 <= 0) return 0;
    }
    const std::uint64_t ak =
        static_cast<std::uint64_t>(cross_section_area_cm2) * static_cast<std::uint64_t>(kinetic_rate_q16);
    const std::uint64_t dt_ex =
        static_cast<std::uint64_t>(excess_q16) * static_cast<std::uint64_t>(hydrological_age_kyr);
    const WideInt128 prod = wide_mul_u64(ak, dt_ex);
    const WideInt128 mass = wide_shr_u(prod, 32);
    if (mass.hi != 0 || mass.lo >= 100'000'000ull) return 100'000'000;
    return static_cast<std::int32_t>(std::max<std::uint64_t>(1ull, mass.lo));
}

template <class SdfFn>
std::vector<SpeleothemInstance> generate_speleothems_impl(const WorldKey& world_key, ChunkCoord3D chunk,
                                                          Vec3Mm chunk_origin_mm, const CaveSample& cave_sample,
                                                          const SdfFn& sdf_mm_fn,
                                                          const SpeleothemGrowthContext* growth_ctx) {
    std::vector<SpeleothemInstance> out;

    const bool ice_mode = (cave_sample.process == CaveProcess::IceCave);
    SpeleothemGrowthContext ctx{};
    if (growth_ctx != nullptr) {
        ctx = *growth_ctx;
    } else if (ice_mode) {
        ctx.temperature_mK = 268'150;
    }

    const std::int32_t regime_mass_g = integrate_speleothem_mass_g(
        250, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16, ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
    if (regime_mass_g <= 0) return out;

    const std::int32_t growth_scale_q16 = std::clamp<std::int32_t>(
        42'000 + static_cast<std::int32_t>((static_cast<std::int64_t>(regime_mass_g) * 52LL) / 10LL), 42'000, 98'304);

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    auto st = derive_philox_stream(world_key, "ISLWE/SPELEOTHEM", scope, 0u);

    constexpr int kCandidates = 36;
    for (int i = 0; i < kCandidates; ++i) {
        const auto w = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);

        const std::int64_t gx = chunk_origin_mm.x + 4'000LL + static_cast<std::int64_t>(w[0] % 24'768u);
        const std::int64_t gz = chunk_origin_mm.z + 4'000LL + static_cast<std::int64_t>(w[1] % 24'768u);
        const std::int64_t gy0 = chunk_origin_mm.y + 12'000LL + static_cast<std::int64_t>(w[2] % 8'000u);

        // Must begin in open void (D > +200 mm, solid-negative §6.3)
        const std::int64_t d0 = sdf_mm_fn(Vec3Mm{gx, gy0, gz});
        if (d0 <= 200) continue;

        // Lazily sphere-traced upward/downward searches to ceiling/floor (D <= 0) + bisection to <= 2 mm of D = 0
        std::int64_t y_ceil = gy0;
        bool ceil_searched = false;
        bool found_ceil = false;
        auto ensure_ceil = [&]() -> bool {
            if (ceil_searched) return found_ceil;
            ceil_searched = true;
            std::int64_t y_prev = gy0;
            std::int64_t d_cur = d0;
            for (int step = 0; step < 32 && (y_ceil - gy0) < 20'000LL; ++step) {
                y_prev = y_ceil;
                y_ceil += std::clamp<std::int64_t>(d_cur, 250LL, 1'600LL);
                d_cur = sdf_mm_fn(Vec3Mm{gx, y_ceil, gz});
                if (d_cur <= 0) {
                    const Vec3Mm hit = bisect_sdf_surface(sdf_mm_fn, Vec3Mm{gx, y_prev, gz}, Vec3Mm{gx, y_ceil, gz});
                    y_ceil = hit.y;
                    found_ceil = true;
                    break;
                }
            }
            return found_ceil;
        };

        std::int64_t y_floor = gy0;
        bool floor_searched = false;
        bool found_floor = false;
        auto ensure_floor = [&]() -> bool {
            if (floor_searched) return found_floor;
            floor_searched = true;
            std::int64_t y_prev = gy0;
            std::int64_t d_cur = d0;
            for (int step = 0; step < 32 && (gy0 - y_floor) < 20'000LL; ++step) {
                y_prev = y_floor;
                y_floor -= std::clamp<std::int64_t>(d_cur, 250LL, 1'600LL);
                d_cur = sdf_mm_fn(Vec3Mm{gx, y_floor, gz});
                if (d_cur <= 0) {
                    const Vec3Mm hit = bisect_sdf_surface(sdf_mm_fn, Vec3Mm{gx, y_prev, gz}, Vec3Mm{gx, y_floor, gz});
                    y_floor = hit.y;
                    found_floor = true;
                    break;
                }
            }
            return found_floor;
        };

        // Giant Hydrothermal Selenite Megacrystal in EvaporiteGeode (§6.3 #8, BOTH terminal sockets buried 1,100 mm
        // outward)
        if (cave_sample.process == CaveProcess::EvaporiteGeode && ensure_floor() && ensure_ceil()) {
            static constexpr std::array<Vec3Mm, 4> kCrystalDirsQ16 = {{
                {46'341LL, 46'341LL, 0LL},
                {-46'341LL, 46'341LL, 0LL},
                {0LL, 46'341LL, 46'341LL},
                {0LL, 46'341LL, -46'341LL},
            }};
            bool placed_selenite = false;
            const std::size_t dir_start = static_cast<std::size_t>(w[3] % 4u);
            for (std::size_t di = 0; di < 4u && !placed_selenite; ++di) {
                const Vec3Mm dir = kCrystalDirsQ16[(dir_start + di) % 4u];
                const Vec3Mm seed_void{gx, y_floor + 500LL, gz};

                auto march_hit = [&](std::int64_t sign, Vec3Mm& out_hit) -> bool {
                    Vec3Mm cur = seed_void;
                    Vec3Mm prev = cur;
                    for (int stp = 0; stp < 28; ++stp) {
                        const std::int64_t dv = sdf_mm_fn(cur);
                        if (dv <= 0) {
                            out_hit = (stp > 0) ? bisect_sdf_surface(sdf_mm_fn, prev, cur) : cur;
                            return true;
                        }
                        prev = cur;
                        const std::int64_t step_mm = std::clamp<std::int64_t>(dv, 250LL, 1'400LL) * sign;
                        cur = Vec3Mm{cur.x + math::mul_q16(dir.x, step_mm), cur.y + math::mul_q16(dir.y, step_mm),
                                     cur.z + math::mul_q16(dir.z, step_mm)};
                    }
                    return false;
                };

                Vec3Mm p_start{}, p_end{};
                if (!march_hit(-1LL, p_start) || !march_hit(+1LL, p_end)) continue;
                const std::int64_t bdx = p_end.x - p_start.x;
                const std::int64_t bdy = p_end.y - p_start.y;
                const std::int64_t bdz = p_end.z - p_start.z;
                const std::uint64_t ubx = static_cast<std::uint64_t>(iabs64_sp(bdx));
                const std::uint64_t uby = static_cast<std::uint64_t>(iabs64_sp(bdy));
                const std::uint64_t ubz = static_cast<std::uint64_t>(iabs64_sp(bdz));
                const std::int64_t span_mm =
                    ((ubx | uby | ubz) <= 20'000'000ull)
                        ? static_cast<std::int64_t>(fast_isqrt64_sp(ubx * ubx + uby * uby + ubz * ubz))
                        : static_cast<std::int64_t>(isqrt128(wide_add(
                              wide_add(wide_mul_i64(bdx, bdx), wide_mul_i64(bdy, bdy)), wide_mul_i64(bdz, bdz))));
                if (span_mm < 2'200LL || span_mm > 11'000LL) continue;

                const Vec3Mm p_anchor{p_start.x - math::mul_q16(dir.x, 1'100LL),
                                      p_start.y - math::mul_q16(dir.y, 1'100LL),
                                      p_start.z - math::mul_q16(dir.z, 1'100LL)};
                const Vec3Mm p_far{p_end.x + math::mul_q16(dir.x, 1'100LL), p_end.y + math::mul_q16(dir.y, 1'100LL),
                                   p_end.z + math::mul_q16(dir.z, 1'100LL)};
                if (sdf_mm_fn(p_anchor) < 0 && sdf_mm_fn(p_far) < 0) {
                    SpeleothemInstance sp{};
                    sp.kind = SpeleothemClass::SeleniteMegacrystal;
                    sp.anchor_mm = p_anchor;
                    sp.tip_mm = p_far;
                    sp.far_socket_mm = p_far;
                    sp.base_radius_mm = static_cast<std::int32_t>(
                        math::mul_q16(320LL + static_cast<std::int64_t>(w[3] % 280u), growth_scale_q16));
                    sp.base_radius_mm = std::clamp(sp.base_radius_mm, 240, 620);
                    sp.root_burial_mm = -1'100;
                    sp.far_burial_mm = 1'100;
                    sp.dual_socket_grounded = true;
                    sp.mat_id = 4; // Translucent Crystal/Selenite (sss = 0.65)
                    sp.surface_normal_q16 = dir;
                    sp.accumulated_mass_g = integrate_speleothem_mass_g(
                        (sp.base_radius_mm * sp.base_radius_mm * 314) / 10'000, ctx.kinetic_rate_q16,
                        ctx.saturation_ratio_q16, ctx.hydrological_age_kyr, false, ctx.temperature_mK);
                    out.push_back(sp);
                    placed_selenite = true;
                }
            }
            if (placed_selenite) continue;
        }

        const std::uint16_t mineral_mat = ice_mode ? 12u : 7u;
        const std::uint32_t sel = w[3] % 100u;

        // 1, 4, 7. Ceiling & Wall classes
        if (sel < 56u) {
            // 4. Inclined Ceiling Drapery ("Bacon-Rind" Curtain, 15-65 deg ceilings, buried +0.45 m, mat_id=10, §6.3
            // #4)
            if (!ice_mode && sel >= 30u && sel < 44u && ensure_ceil() && sdf_mm_fn(Vec3Mm{gx, y_ceil + 450, gz}) < 0) {
                const Vec3Mm ceil_n = estimate_sdf_normal_q16(sdf_mm_fn, Vec3Mm{gx, y_ceil, gz});
                const std::int32_t ceil_slope = (ceil_n.y < 0) ? integer_cos_q16_to_deg(-ceil_n.y) : 90;
                if (ceil_n.y < 0 && -ceil_n.y >= 27'697LL && -ceil_n.y <= 63'303LL) {
                    SpeleothemInstance sp{};
                    sp.kind = SpeleothemClass::CeilingDrapery;
                    sp.anchor_mm = Vec3Mm{gx, y_ceil + 450, gz};
                    sp.tip_mm = Vec3Mm{gx + math::mul_q16(ceil_n.x, 550LL), y_ceil - 1'400LL,
                                       gz + math::mul_q16(ceil_n.z, 550LL)};
                    sp.base_radius_mm = 90;
                    sp.root_burial_mm = 450;
                    sp.mat_id = 10;
                    sp.surface_normal_q16 = ceil_n;
                    sp.surface_slope_deg = ceil_slope;
                    sp.accumulated_mass_g =
                        integrate_speleothem_mass_g(180, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                                                    ctx.hydrological_age_kyr, false, ctx.temperature_mK);
                    out.push_back(sp);
                    continue;
                }
            }

            // 7. Capillary Helictite & IceCave Hoarfrost Needles (low-draft <= 450 mm/s, wall/ceiling fracture normal,
            // buried +0.25 m along -normal, §6.3 #7 & §6.1 IceCave)
            const bool helictite_slot = (sel >= 44u && sel < 56u) || (ice_mode && sel >= 20u && sel < 30u);
            if (helictite_slot && ctx.draft_speed_mm_s <= 450) {
                bool placed_helictite = false;
                static constexpr std::array<Vec3Mm, 4> kWallDirs = {{{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}}};
                if ((w[2] & 1u) == 0u) {
                    const Vec3Mm wdir = kWallDirs[w[1] % 4u];
                    Vec3Mm cur{gx, gy0, gz};
                    Vec3Mm prev = cur;
                    for (int ws = 0; ws < 20; ++ws) {
                        const std::int64_t dw = sdf_mm_fn(cur);
                        if (dw <= 0 && ws > 0) {
                            const Vec3Mm surf = bisect_sdf_surface(sdf_mm_fn, prev, cur);
                            const Vec3Mm wn = estimate_sdf_normal_q16(sdf_mm_fn, surf);
                            const Vec3Mm anc{surf.x - math::mul_q16(wn.x, 250LL), surf.y - math::mul_q16(wn.y, 250LL),
                                             surf.z - math::mul_q16(wn.z, 250LL)};
                            if (sdf_mm_fn(anc) < 0) {
                                SpeleothemInstance sp{};
                                sp.kind = SpeleothemClass::Helictite;
                                sp.anchor_mm = anc;
                                sp.tip_mm = Vec3Mm{surf.x + math::mul_q16(wn.x, 380LL),
                                                   surf.y + math::mul_q16(wn.y, 380LL) - 120LL,
                                                   surf.z + math::mul_q16(wn.z, 380LL)};
                                sp.base_radius_mm = 45;
                                sp.root_burial_mm = 250;
                                sp.is_glacial_ice = ice_mode;
                                sp.mat_id = mineral_mat;
                                sp.surface_normal_q16 = wn;
                                sp.accumulated_mass_g =
                                    integrate_speleothem_mass_g(65, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                                                                ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
                                out.push_back(sp);
                                placed_helictite = true;
                            }
                            break;
                        }
                        prev = cur;
                        const std::int64_t step_mm = std::clamp<std::int64_t>(dw, 250LL, 1'200LL);
                        cur = Vec3Mm{cur.x + wdir.x * step_mm, cur.y, cur.z + wdir.z * step_mm};
                    }
                }
                if (!placed_helictite && ensure_ceil()) {
                    const Vec3Mm surf{gx, y_ceil, gz};
                    const Vec3Mm cn = estimate_sdf_normal_q16(sdf_mm_fn, surf);
                    const Vec3Mm anc{surf.x - math::mul_q16(cn.x, 250LL), surf.y - math::mul_q16(cn.y, 250LL),
                                     surf.z - math::mul_q16(cn.z, 250LL)};
                    if (sdf_mm_fn(anc) < 0 && sdf_mm_fn(Vec3Mm{gx, y_ceil + 250, gz}) < 0) {
                        SpeleothemInstance sp{};
                        sp.kind = SpeleothemClass::Helictite;
                        sp.anchor_mm = anc;
                        sp.tip_mm =
                            Vec3Mm{surf.x + math::mul_q16(cn.x, 360LL) + 180LL, surf.y + math::mul_q16(cn.y, 360LL),
                                   surf.z + math::mul_q16(cn.z, 360LL) - 140LL};
                        sp.base_radius_mm = 45;
                        sp.root_burial_mm = 250;
                        sp.is_glacial_ice = ice_mode;
                        sp.mat_id = mineral_mat;
                        sp.surface_normal_q16 = cn;
                        sp.accumulated_mass_g =
                            integrate_speleothem_mass_g(65, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                                                        ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
                        out.push_back(sp);
                        placed_helictite = true;
                    }
                }
                if (placed_helictite) continue;
            }

            // 1. Conical Stalactite / Soda Straw / Glacial Icicle (§6.3 #1): +0.90 m overburden & +1.45 m root burial
            if (ensure_ceil() && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0 &&
                sdf_mm_fn(Vec3Mm{gx, y_ceil + 1450, gz}) < 0) {
                const Vec3Mm ceil_n = estimate_sdf_normal_q16(sdf_mm_fn, Vec3Mm{gx, y_ceil, gz});
                const std::int32_t rad_mm =
                    std::clamp(static_cast<std::int32_t>(
                                   math::mul_q16(180LL + static_cast<std::int64_t>(w[0] % 220u), growth_scale_q16)),
                               140, 460);
                const std::int64_t len_mm = std::clamp<std::int64_t>(
                    math::mul_q16(900LL + static_cast<std::int64_t>(w[3] % 1600u), growth_scale_q16), 750LL, 2'800LL);
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalactite;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.tip_mm = Vec3Mm{gx, y_ceil - len_mm, gz};
                sp.base_radius_mm = rad_mm;
                sp.root_burial_mm = 1450;
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
                sp.emits_drips = ((w[3] & 1u) == 0u);
                sp.surface_normal_q16 = ceil_n;
                sp.surface_slope_deg = (ceil_n.y < 0) ? integer_cos_q16_to_deg(-ceil_n.y) : 90;
                sp.accumulated_mass_g = integrate_speleothem_mass_g(
                    (rad_mm * rad_mm * 314) / 10'000, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                    ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
                out.push_back(sp);
            }
            continue;
        }

        // 2, 3, 5, 6. Floor classes: verify solid floor overburden (D < 0) at exact root burial depth (§6.3)
        if (ensure_floor() && sdf_mm_fn(Vec3Mm{gx, y_floor - 650, gz}) < 0) {
            const Vec3Mm floor_n = estimate_sdf_normal_q16(sdf_mm_fn, Vec3Mm{gx, y_floor, gz});
            const std::int32_t floor_slope = (floor_n.y > 0) ? integer_cos_q16_to_deg(floor_n.y) : 90;
            if (sel < 74u) {
                // 2. Flared Stalagmite aligned under ceiling drip vector & clear of primary Walk corridors (§6.3 #2)
                if (!ensure_ceil() || sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) >= 0) continue;
                const std::int32_t rad_mm =
                    std::clamp(static_cast<std::int32_t>(
                                   math::mul_q16(260LL + static_cast<std::int64_t>(w[1] % 240u), growth_scale_q16)),
                               200, 560);
                if (!is_clear_of_walk_corridors(ctx, Vec3Mm{gx, y_floor, gz}, rad_mm)) continue;
                const std::int64_t h_mm = std::clamp<std::int64_t>(
                    math::mul_q16(800LL + static_cast<std::int64_t>(w[2] % 1900u), growth_scale_q16), 700LL, 2'900LL);
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalagmite;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_floor + h_mm, gz};
                sp.base_radius_mm = rad_mm;
                sp.root_burial_mm = -650;
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
                sp.surface_normal_q16 = floor_n;
                sp.surface_slope_deg = floor_slope;
                sp.accumulated_mass_g = integrate_speleothem_mass_g(
                    (rad_mm * rad_mm * 314) / 10'000, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                    ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
                out.push_back(sp);
            } else if (sel < 84u && ensure_ceil() && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0 &&
                       sdf_mm_fn(Vec3Mm{gx, y_ceil + 1450, gz}) < 0 && (y_ceil - y_floor) <= 10'000LL) {
                // 3. Joined Fluted Calcite / Ice Column (§6.3 #3)
                const std::int32_t rad_mm =
                    std::clamp(static_cast<std::int32_t>(
                                   math::mul_q16(380LL + static_cast<std::int64_t>(w[0] % 260u), growth_scale_q16)),
                               300, 720);
                if (!is_clear_of_walk_corridors(ctx, Vec3Mm{gx, y_floor, gz}, rad_mm)) continue;
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CalciteColumn;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.base_radius_mm = rad_mm;
                sp.root_burial_mm = -650;
                sp.far_socket_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.far_burial_mm = 1450;
                sp.dual_socket_grounded = true;
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
                sp.structural_support_mm = sp.base_radius_mm * 3; // Contributes structural roof support S_k to Rho.
                sp.surface_normal_q16 = floor_n;
                sp.surface_slope_deg = floor_slope;
                sp.accumulated_mass_g = integrate_speleothem_mass_g(
                    (rad_mm * rad_mm * 314) / 10'000, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                    ctx.hydrological_age_kyr, ice_mode, ctx.temperature_mK);
                out.push_back(sp);
            } else if (!ice_mode && sel < 92u && sdf_mm_fn(Vec3Mm{gx, y_floor - 400, gz}) < 0) {
                // 5. Wet Flowstone Cascade (mat_id=7, roughness=0.16, §6.3 #5)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::FlowstoneCascade;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 400, gz};
                sp.tip_mm = Vec3Mm{gx + 900, y_floor + 2400, gz};
                sp.base_radius_mm = 650;
                sp.root_burial_mm = -400;
                sp.mat_id = 7;
                sp.surface_normal_q16 = floor_n;
                sp.surface_slope_deg = floor_slope;
                sp.accumulated_mass_g =
                    integrate_speleothem_mass_g(1'200, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                                                ctx.hydrological_age_kyr, false, ctx.temperature_mK);
                out.push_back(sp);
            } else if (!ice_mode && ctx.has_gentle_stream && floor_n.y >= 56'756LL &&
                       sdf_mm_fn(Vec3Mm{gx, y_floor - 350, gz}) < 0) {
                // 6. Terraced Rimstone Dam (Gour, buried -0.35 m per §6.3 #6, impounding calm micro-pool)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::RimstoneDam;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 350, gz};
                sp.tip_mm = Vec3Mm{gx + 1600, y_floor + 260, gz + 600};
                sp.base_radius_mm = 900;
                sp.root_burial_mm = -350;
                sp.mat_id = 7;
                sp.surface_normal_q16 = floor_n;
                sp.surface_slope_deg = floor_slope;
                sp.impounds_rimstone_pool = true;
                sp.accumulated_mass_g =
                    integrate_speleothem_mass_g(900, ctx.kinetic_rate_q16, ctx.saturation_ratio_q16,
                                                ctx.hydrological_age_kyr, false, ctx.temperature_mK);
                out.push_back(sp);
            }
        }
    }

    return out;
}

std::vector<SpeleothemInstance> generate_speleothems(const WorldKey& world_key, ChunkCoord3D chunk,
                                                     Vec3Mm chunk_origin_mm, const CaveSample& cave_sample,
                                                     const std::function<std::int64_t(Vec3Mm global_mm)>& sdf_mm_fn,
                                                     const SpeleothemGrowthContext* growth_ctx) {
    if (!sdf_mm_fn) return {};
    return generate_speleothems_impl(world_key, chunk, chunk_origin_mm, cave_sample, sdf_mm_fn, growth_ctx);
}

std::vector<SpeleothemInstance> generate_speleothems(const WorldKey& world_key, ChunkCoord3D chunk,
                                                     Vec3Mm chunk_origin_mm, const CaveSample& cave_sample,
                                                     SpeleothemSdfRawFn sdf_mm_fn, void* sdf_ctx,
                                                     const SpeleothemGrowthContext* growth_ctx) {
    if (sdf_mm_fn == nullptr) return {};
    auto raw_wrap = [sdf_mm_fn, sdf_ctx](Vec3Mm p) -> std::int64_t { return sdf_mm_fn(sdf_ctx, p); };
    return generate_speleothems_impl(world_key, chunk, chunk_origin_mm, cave_sample, raw_wrap, growth_ctx);
}

// =============================================================================
// Part 6 (v3.2.0): VerticalMorphologyProfile, ALG-ENCOUNTER-NWAY-v3, Regional Dispatch
// =============================================================================

const VerticalMorphologyProfile& canonical_vertical_profile(std::uint32_t profile_id) noexcept {
    static constexpr std::array<VerticalMorphologyProfile, 5> kProfiles = {{
        // 1: sedimentary_planar
        {1u,
         3'277,
         16'384,
         0,
         0,
         6'554u,
         3'277u,
         3'277u,
         39'322,
         {16'384u, 16'384u, 32'768u},
         13'107,
         49'152,
         2'400,
         49'152,
         true},
        // 2: mixed_karst
        {2u,
         16'384,
         39'322,
         6'554,
         6'554,
         18'350u,
         14'418u,
         13'107u,
         104'858,
         {26'214u, 19'661u, 19'661u},
         22'938,
         98'304,
         2'400,
         0,
         false},
        // 3: fracture_abyss
        {3u,
         36'045,
         58'982,
         9'830,
         9'830,
         22'938u,
         16'384u,
         9'830u,
         209'715,
         {32'768u, 22'938u, 9'830u},
         32'768,
         131'072,
         2'800,
         -16'384,
         false},
        // 4: vertical_mine_ruin
        {4u,
         29'491,
         51'118,
         16'384,
         13'107,
         29'491u,
         20'972u,
         18'350u,
         157'286,
         {19'661u, 26'214u, 19'661u},
         26'214,
         98'304,
         2'400,
         16'384,
         true},
        // 5: mega_cavern_network
        {5u,
         26'214,
         49'152,
         13'107,
         9'830,
         19'661u,
         15'729u,
         14'418u,
         117'965,
         {22'938u, 22'938u, 19'660u},
         39'322,
         114'688,
         3'200,
         -8'192,
         false},
    }};
    if (profile_id >= 1u && profile_id <= 5u) return kProfiles[profile_id - 1u];
    return kProfiles[1u];
}

VerticalMorphologyProfile clamp_profile_to_archetype_floors(const VerticalMorphologyProfile& candidate) noexcept {
    const auto& arch = canonical_vertical_profile(candidate.profile_id);
    VerticalMorphologyProfile out = candidate;
    out.profile_id = arch.profile_id;
    out.v_z_min_q16 = std::max(candidate.v_z_min_q16, arch.v_z_min_q16);
    // Hard ceiling v_z_max_q16 may be narrowed but never raised above the archetype upper bound (§6.2.2)
    out.v_z_max_q16 = (candidate.v_z_max_q16 >= out.v_z_min_q16) ? std::min(candidate.v_z_max_q16, arch.v_z_max_q16)
                                                                 : arch.v_z_max_q16;
    out.r_overlap_min_q16 = std::max(candidate.r_overlap_min_q16, arch.r_overlap_min_q16);
    out.r_vcycle_min_q16 = std::max(candidate.r_vcycle_min_q16, arch.r_vcycle_min_q16);
    out.stacked_route_prob_u16 = std::max(candidate.stacked_route_prob_u16, arch.stacked_route_prob_u16);
    out.non_intersecting_cross_u16 = std::max(candidate.non_intersecting_cross_u16, arch.non_intersecting_cross_u16);
    out.reascending_prob_u16 = std::max(candidate.reascending_prob_u16, arch.reascending_prob_u16);
    out.shaft_freq_per_km_q16 = std::max(candidate.shaft_freq_per_km_q16, arch.shaft_freq_per_km_q16);
    const std::uint32_t wsum = static_cast<std::uint32_t>(candidate.chimney_pit_ramp_weights_u16[0]) +
                               static_cast<std::uint32_t>(candidate.chimney_pit_ramp_weights_u16[1]) +
                               static_cast<std::uint32_t>(candidate.chimney_pit_ramp_weights_u16[2]);
    if (wsum == 0u) {
        out.chimney_pit_ramp_weights_u16[0] = arch.chimney_pit_ramp_weights_u16[0];
        out.chimney_pit_ramp_weights_u16[1] = arch.chimney_pit_ramp_weights_u16[1];
        out.chimney_pit_ramp_weights_u16[2] = arch.chimney_pit_ramp_weights_u16[2];
    }
    out.chamber_aspect_min_q16 = std::max(candidate.chamber_aspect_min_q16, arch.chamber_aspect_min_q16);
    out.chamber_aspect_max_q16 = (candidate.chamber_aspect_max_q16 >= out.chamber_aspect_min_q16)
                                     ? std::min(candidate.chamber_aspect_max_q16, arch.chamber_aspect_max_q16)
                                     : arch.chamber_aspect_max_q16;
    out.min_septum_mm = std::max<std::int32_t>({2'400, arch.min_septum_mm, candidate.min_septum_mm});
    out.local_planar_allowed = arch.local_planar_allowed && candidate.local_planar_allowed;
    return out;
}

namespace {

[[nodiscard]] bool segs_cross_xz_exact(Vec3Mm a0, Vec3Mm a1, Vec3Mm b0, Vec3Mm b1, std::int64_t& ay_at_cross,
                                       std::int64_t& by_at_cross) noexcept {
    if (std::max(a0.x, a1.x) <= std::min(b0.x, b1.x) || std::max(b0.x, b1.x) <= std::min(a0.x, a1.x) ||
        std::max(a0.z, a1.z) <= std::min(b0.z, b1.z) || std::max(b0.z, b1.z) <= std::min(a0.z, a1.z)) {
        return false;
    }
    const int o1 = math::orient2d_mm(a0.x, a0.z, a1.x, a1.z, b0.x, b0.z);
    const int o2 = math::orient2d_mm(a0.x, a0.z, a1.x, a1.z, b1.x, b1.z);
    const int o3 = math::orient2d_mm(b0.x, b0.z, b1.x, b1.z, a0.x, a0.z);
    const int o4 = math::orient2d_mm(b0.x, b0.z, b1.x, b1.z, a1.x, a1.z);
    if (o1 * o2 >= 0 || o3 * o4 >= 0) return false;
    const std::int64_t dax = a1.x - a0.x, daz = a1.z - a0.z;
    const std::int64_t dbx = b1.x - b0.x, dbz = b1.z - b0.z;
    const WideInt128 denom = wide_sub(wide_mul_i64(dax, dbz), wide_mul_i64(daz, dbx));
    if (denom.lo == 0ull && denom.hi == 0ull) return false;
    const WideInt128 t_num = wide_sub(wide_mul_i64(b0.x - a0.x, dbz), wide_mul_i64(b0.z - a0.z, dbx));
    const WideInt128 u_num = wide_sub(wide_mul_i64(b0.x - a0.x, daz), wide_mul_i64(b0.z - a0.z, dax));
    const std::int64_t t_q16 =
        std::clamp<std::int64_t>(static_cast<std::int64_t>(wide_div_s(wide_shl(t_num, 16), denom).lo), 0LL, 65'536LL);
    const std::int64_t u_q16 =
        std::clamp<std::int64_t>(static_cast<std::int64_t>(wide_div_s(wide_shl(u_num, 16), denom).lo), 0LL, 65'536LL);
    ay_at_cross = a0.y + math::mul_q16(a1.y - a0.y, t_q16);
    by_at_cross = b0.y + math::mul_q16(b1.y - b0.y, u_q16);
    return true;
}

template <typename NodePosFn, typename EdgeFn>
[[nodiscard]] VerticalMorphologyMetrics eval_morph_generic(std::size_t node_count, NodePosFn&& node_pos,
                                                           std::size_t edge_count, EdgeFn&& edge_at,
                                                           const VerticalMorphologyProfile& profile) {
    VerticalMorphologyMetrics m{};
    if (node_count == 0u || edge_count == 0u) return m;

    std::vector<Vec3Mm> pos(node_count);
    for (std::size_t i = 0; i < node_count; ++i) {
        pos[i] = node_pos(i);
    }

    std::int64_t min_x = pos[0].x, max_x = min_x;
    std::int64_t min_y = pos[0].y, max_y = min_y;
    std::int64_t min_z = pos[0].z, max_z = min_z;
    for (std::size_t i = 1; i < node_count; ++i) {
        const Vec3Mm np = pos[i];
        min_x = std::min(min_x, np.x);
        max_x = std::max(max_x, np.x);
        min_y = std::min(min_y, np.y);
        max_y = std::max(max_y, np.y);
        min_z = std::min(min_z, np.z);
        max_z = std::max(max_z, np.z);
    }
    m.max_vertical_span_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(max_y - min_y, 0LL, 2'000'000'000LL));
    const std::int64_t h_span_mm = std::max<std::int64_t>({1LL, max_x - min_x, max_z - min_z});
    m.chamber_aspect_q16 =
        static_cast<std::int32_t>(std::min<std::int64_t>(1'000'000LL, ((max_y - min_y) << 16) / h_span_mm));

    std::uint32_t band_mask = 0u;
    const std::int64_t span = std::max<std::int64_t>(1LL, max_y - min_y);
    for (std::size_t i = 0; i < node_count; ++i) {
        const std::int64_t b = ((pos[i].y - min_y) * 8LL) / (span + 1LL);
        band_mask |= (1u << static_cast<unsigned>(std::clamp<std::int64_t>(b, 0LL, 7LL)));
    }
    std::uint16_t bands = 0u;
    for (unsigned bit = 0; bit < 8u; ++bit) {
        if ((band_mask & (1u << bit)) != 0u) ++bands;
    }
    m.distinct_vertical_bands = bands;

    std::int64_t sum_dy = 0;
    std::int64_t sum_len = 0;
    std::size_t shaft_count = 0u;
    struct SimpleEdge {
        std::uint32_t u{};
        std::uint32_t v{};
        std::int32_t radius_mm{};
        bool is_shaft{};
        std::int64_t min_y{};
        std::int64_t max_y{};
    };
    std::vector<SimpleEdge> edges;
    edges.reserve(edge_count);
    for (std::size_t ei = 0; ei < edge_count; ++ei) {
        const auto ed = edge_at(ei);
        const Vec3Mm pa = pos[ed.u];
        const Vec3Mm pb = pos[ed.v];
        edges.push_back(SimpleEdge{ed.u, ed.v, ed.radius_mm, ed.is_shaft, std::min(pa.y, pb.y), std::max(pa.y, pb.y)});
        const std::int64_t dx = pb.x - pa.x;
        const std::int64_t dy = pb.y - pa.y;
        const std::int64_t dz = pb.z - pa.z;
        const std::int64_t ady = (dy < 0) ? -dy : dy;
        const std::int64_t len = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        sum_dy += ady;
        sum_len += len;
        if (ed.is_shaft) {
            ++shaft_count;
            if (dy > 0)
                ++m.chimney_count;
            else if (dy < 0)
                ++m.pit_count;
        } else if (ady * 5LL >= len) {
            ++m.ramp_count;
        }
    }
    m.verticality_ratio_q16 = static_cast<std::int32_t>((sum_dy << 16) / std::max<std::int64_t>(1LL, sum_len));
    m.shaft_freq_per_km_q16 = static_cast<std::int32_t>(
        std::min<std::int64_t>(10'000'000LL, ((static_cast<std::int64_t>(shaft_count) * 1'000'000LL) << 16) /
                                                 std::max<std::int64_t>(1LL, sum_len)));

    // Overpass overlap ratio R_overlap (symmetric i < j check)
    std::size_t non_shaft_count = 0u;
    std::size_t overlap_count = 0u;
    std::vector<std::uint8_t> has_overpass(edges.size(), 0u);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].is_shaft) continue;
        ++non_shaft_count;
        const Vec3Mm a0 = pos[edges[i].u];
        const Vec3Mm a1 = pos[edges[i].v];
        for (std::size_t j = i + 1u; j < edges.size(); ++j) {
            if (edges[j].is_shaft || (has_overpass[i] != 0u && has_overpass[j] != 0u)) continue;
            if (edges[i].u == edges[j].u || edges[i].u == edges[j].v || edges[i].v == edges[j].u ||
                edges[i].v == edges[j].v)
                continue;
            const std::int64_t req = static_cast<std::int64_t>(edges[i].radius_mm) +
                                     static_cast<std::int64_t>(edges[j].radius_mm) +
                                     static_cast<std::int64_t>(profile.min_septum_mm);
            if (std::max(edges[i].max_y - edges[j].min_y, edges[j].max_y - edges[i].min_y) < req) continue;
            std::int64_t ay = 0, by = 0;
            if (segs_cross_xz_exact(a0, a1, pos[edges[j].u], pos[edges[j].v], ay, by)) {
                const std::int64_t vsep = (ay > by) ? (ay - by) : (by - ay);
                if (vsep >= req) {
                    has_overpass[i] = 1u;
                    has_overpass[j] = 1u;
                }
            }
        }
        if (has_overpass[i] != 0u) ++overlap_count;
    }
    if (non_shaft_count > 0u) {
        m.stacked_overlap_ratio_q16 = static_cast<std::int32_t>((static_cast<std::int64_t>(overlap_count) << 16) /
                                                                static_cast<std::int64_t>(non_shaft_count));
    }

    // Fundamental cycle-basis ratio R_vcycle (loop vertical span >= 8,000 mm)
    std::vector<std::uint32_t> deg(node_count, 0u);
    for (const auto& ed : edges) {
        if (ed.u < node_count && ed.v < node_count) {
            ++deg[ed.u];
            ++deg[ed.v];
        }
    }
    std::vector<std::uint32_t> off(node_count + 1u, 0u);
    for (std::size_t i = 0; i < node_count; ++i) {
        off[i + 1u] = off[i] + deg[i];
    }
    std::vector<std::pair<std::uint32_t, std::size_t>> flat_adj(off[node_count]);
    std::vector<std::uint32_t> cur = off;
    for (std::size_t ei = 0; ei < edges.size(); ++ei) {
        const auto& ed = edges[ei];
        if (ed.u < node_count && ed.v < node_count) {
            flat_adj[cur[ed.u]++] = {ed.v, ei};
            flat_adj[cur[ed.v]++] = {ed.u, ei};
        }
    }
    std::vector<std::uint8_t> visited(node_count, 0u);
    std::vector<std::int32_t> parent(node_count, -1);
    std::vector<std::int32_t> depth(node_count, 0);
    std::vector<std::uint8_t> tree_edge(edges.size(), 0u);
    std::vector<std::uint32_t> q;
    q.reserve(node_count);
    for (std::uint32_t root = 0; root < static_cast<std::uint32_t>(node_count); ++root) {
        if (visited[root] != 0u) continue;
        visited[root] = 1u;
        q.clear();
        q.push_back(root);
        for (std::size_t qi = 0; qi < q.size(); ++qi) {
            const std::uint32_t u = q[qi];
            for (std::uint32_t ai = off[u]; ai < off[u + 1u]; ++ai) {
                const auto [v, ei] = flat_adj[ai];
                if (visited[v] == 0u) {
                    visited[v] = 1u;
                    parent[v] = static_cast<std::int32_t>(u);
                    depth[v] = depth[u] + 1;
                    tree_edge[ei] = 1u;
                    q.push_back(v);
                }
            }
        }
    }
    std::size_t total_cycles = 0u;
    std::size_t vert_cycles = 0u;
    for (std::size_t ei = 0; ei < edges.size(); ++ei) {
        if (tree_edge[ei] != 0u || edges[ei].u == edges[ei].v) continue;
        ++total_cycles;
        std::uint32_t a = edges[ei].u;
        std::uint32_t b = edges[ei].v;
        std::int64_t cy_min = std::min(pos[a].y, pos[b].y);
        std::int64_t cy_max = std::max(pos[a].y, pos[b].y);
        while (depth[a] > depth[b] && parent[a] >= 0) {
            a = static_cast<std::uint32_t>(parent[a]);
            cy_min = std::min(cy_min, pos[a].y);
            cy_max = std::max(cy_max, pos[a].y);
        }
        while (depth[b] > depth[a] && parent[b] >= 0) {
            b = static_cast<std::uint32_t>(parent[b]);
            cy_min = std::min(cy_min, pos[b].y);
            cy_max = std::max(cy_max, pos[b].y);
        }
        while (a != b && parent[a] >= 0 && parent[b] >= 0) {
            a = static_cast<std::uint32_t>(parent[a]);
            b = static_cast<std::uint32_t>(parent[b]);
            cy_min = std::min({cy_min, pos[a].y, pos[b].y});
            cy_max = std::max({cy_max, pos[a].y, pos[b].y});
        }
        if ((cy_max - cy_min) >= 8'000LL) ++vert_cycles;
    }
    if (total_cycles > 0u) {
        m.vertical_cycle_ratio_q16 = static_cast<std::int32_t>((static_cast<std::int64_t>(vert_cycles) << 16) /
                                                               static_cast<std::int64_t>(total_cycles));
    }

    m.passes_profile = (m.verticality_ratio_q16 >= profile.v_z_min_q16) &&
                       (m.verticality_ratio_q16 <= profile.v_z_max_q16) &&
                       (m.stacked_overlap_ratio_q16 >= profile.r_overlap_min_q16) &&
                       (m.vertical_cycle_ratio_q16 >= profile.r_vcycle_min_q16) &&
                       (profile.local_planar_allowed || m.distinct_vertical_bands >= 2u);
    return m;
}

[[nodiscard]] std::int64_t segment_distance_mm(Vec3Mm p0, Vec3Mm p1, Vec3Mm q0, Vec3Mm q1) noexcept {
    // Overflow-free IEEE-754 deterministic parameter solve followed by exact integer mm distance.
    const Vec3Mm d1{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
    const Vec3Mm d2{q1.x - q0.x, q1.y - q0.y, q1.z - q0.z};
    const Vec3Mm r{p0.x - q0.x, p0.y - q0.y, p0.z - q0.z};

    const double d1x = static_cast<double>(d1.x), d1y = static_cast<double>(d1.y), d1z = static_cast<double>(d1.z);
    const double d2x = static_cast<double>(d2.x), d2y = static_cast<double>(d2.y), d2z = static_cast<double>(d2.z);
    const double rx = static_cast<double>(r.x), ry = static_cast<double>(r.y), rz = static_cast<double>(r.z);

    const double a = d1x * d1x + d1y * d1y + d1z * d1z;
    const double e = d2x * d2x + d2y * d2y + d2z * d2z;
    const double f = d2x * rx + d2y * ry + d2z * rz;

    double s = 0.0;
    double t = 0.0;
    if (a <= 1e-6 && e <= 1e-6) {
        s = 0.0;
        t = 0.0;
    } else if (a <= 1e-6) {
        s = 0.0;
        t = std::clamp(f / e, 0.0, 1.0);
    } else {
        const double c = d1x * rx + d1y * ry + d1z * rz;
        if (e <= 1e-6) {
            t = 0.0;
            s = std::clamp(-c / a, 0.0, 1.0);
        } else {
            const double b = d1x * d2x + d1y * d2y + d1z * d2z;
            const double denom = a * e - b * b;
            if (denom > 1e-9) {
                s = std::clamp((b * f - c * e) / denom, 0.0, 1.0);
            }
            t = (b * s + f) / e;
            if (t < 0.0) {
                t = 0.0;
                s = std::clamp(-c / a, 0.0, 1.0);
            } else if (t > 1.0) {
                t = 1.0;
                s = std::clamp((b - c) / a, 0.0, 1.0);
            }
        }
    }

    auto round_unit_q16 = [](double v) noexcept -> std::int64_t {
        const double scaled = std::clamp(v, 0.0, 1.0) * 65536.0;
        const auto whole = static_cast<std::int64_t>(scaled);
        const std::int64_t rounded = whole + ((scaled - static_cast<double>(whole) >= 0.5) ? 1LL : 0LL);
        return std::clamp<std::int64_t>(rounded, 0LL, 65536LL);
    };
    const std::int64_t s_q16 = round_unit_q16(s);
    const std::int64_t t_q16 = round_unit_q16(t);
    const Vec3Mm c1{p0.x + math::mul_q16(d1.x, s_q16), p0.y + math::mul_q16(d1.y, s_q16),
                    p0.z + math::mul_q16(d1.z, s_q16)};
    const Vec3Mm c2{q0.x + math::mul_q16(d2.x, t_q16), q0.y + math::mul_q16(d2.y, t_q16),
                    q0.z + math::mul_q16(d2.z, t_q16)};
    const std::int64_t dx = c1.x - c2.x, dy = c1.y - c2.y, dz = c1.z - c2.z;
    return static_cast<std::int64_t>(
        isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
}

} // namespace

VerticalMorphologyMetrics evaluate_vertical_morphology(const CaveSkeleton& sk,
                                                       const VerticalMorphologyProfile& profile) {
    struct EdgeView {
        std::uint32_t u{};
        std::uint32_t v{};
        std::int32_t radius_mm{};
        bool is_shaft{};
    };
    return eval_morph_generic(
        sk.nodes.size(), [&](std::size_t idx) { return sk.nodes[idx].pos_mm; }, sk.edges.size(),
        [&](std::size_t idx) {
            const auto& e = sk.edges[idx];
            return EdgeView{e.from, e.to, e.radius_mm, e.profile == geometry::PassageProfile::PitchShaft};
        },
        profile);
}

Result<CaveSkeleton> generate_cave_skeleton_with_profile(const WorldKey& world_key, ChunkCoord3D chunk,
                                                         const CaveSample& cave_sample,
                                                         const VerticalMorphologyProfile& raw_profile,
                                                         std::uint16_t max_retries,
                                                         const BoundaryContract* boundary_contract) {
    const auto profile = clamp_profile_to_archetype_floors(raw_profile);
    const std::uint16_t tries = std::max<std::uint16_t>(1u, max_retries);

    for (std::uint16_t attempt = 0; attempt < tries; ++attempt) {
        CaveSkeleton sk{};
        sk.chunk = chunk;
        sk.nodes.reserve(36u);
        sk.edges.reserve(48u);

        std::array<std::uint8_t, 28> scope{};
        encode_i64_le(scope.data() + 0, chunk.x);
        encode_i64_le(scope.data() + 8, chunk.y);
        encode_i64_le(scope.data() + 16, chunk.z);
        encode_u32_le(scope.data() + 24, static_cast<std::uint32_t>(attempt));
        auto st = derive_philox_stream(world_key, "ISLWE/CAVE/SKELETON", scope, 0u);

        // §6.2.1: 12 + uniform_int(21) base nodes + coupled vertical shaft pair + up to 4 portals (<= 36 nodes total)
        const std::int32_t target_vz = (profile.v_z_min_q16 + profile.v_z_max_q16) / 2;
        const bool planar = (profile.v_z_max_q16 <= 20'000);
        const std::int64_t step_scale = static_cast<std::int64_t>(attempt);

        std::int64_t horiz_r = 7'800LL;
        std::int64_t y_lo = 6'000LL;
        std::int64_t y_hi = 25'200LL;
        std::int64_t tilt_y = 4'200LL;
        std::int64_t shaft_top_y = 25'200LL;
        std::int64_t shaft_bot_y = 6'000LL;
        if (planar) {
            horiz_r = 10'600LL + step_scale * 400LL;
            y_lo = 13'000LL;
            y_hi = 15'200LL;
            tilt_y = 600LL;
            shaft_top_y = 22'600LL;
            shaft_bot_y = 12'100LL;
        } else if (target_vz <= 32'000) {
            horiz_r = std::max<std::int64_t>(4'400LL, 7'800LL - step_scale * 450LL);
            y_lo = 6'000LL;
            y_hi = 25'200LL;
            tilt_y = 4'200LL + step_scale * 300LL;
            shaft_top_y = 25'200LL;
            shaft_bot_y = 6'000LL;
        } else if (target_vz <= 42'000) {
            horiz_r = std::max<std::int64_t>(4'000LL, 5'800LL - step_scale * 400LL);
            y_lo = 5'600LL;
            y_hi = 26'200LL;
            tilt_y = 6'200LL + step_scale * 300LL;
            shaft_top_y = 26'200LL;
            shaft_bot_y = 5'600LL;
        } else {
            horiz_r = std::max<std::int64_t>(3'600LL, 4'300LL - step_scale * 250LL);
            y_lo = 5'400LL;
            y_hi = 26'500LL;
            tilt_y = 6'600LL + step_scale * 300LL;
            shaft_top_y = 26'500LL;
            shaft_bot_y = 5'400LL;
        }

        const std::uint32_t base_count = 12u + uniform_int(21u, st.counter, st.key); // [12..32]
        const std::int64_t j = static_cast<std::int64_t>(philox4x32_10(st.counter, st.key)[0] % 480u);

        // Anchor 0 hub + 1..8 multi-tier opposite-quadrant crossing anchors + 9 jumpable-chasm crevice node
        const std::array<Vec3Mm, 10> anchors = {{
            {16'384LL, 14'000LL, 16'384LL},
            {16'384LL - horiz_r, y_lo, 16'384LL - horiz_r + j},
            {16'384LL + horiz_r, y_lo + tilt_y, 16'384LL + horiz_r - j},
            {16'384LL + horiz_r, y_hi - tilt_y, 16'384LL - horiz_r + j},
            {16'384LL - horiz_r, y_hi, 16'384LL + horiz_r - j},
            {16'384LL - horiz_r, y_lo, 16'384LL + j / 2},
            {16'384LL + horiz_r, y_lo + tilt_y, 16'384LL - j / 2},
            {16'384LL - j / 2, y_hi - tilt_y, 16'384LL - horiz_r},
            {16'384LL + j / 2, y_hi, 16'384LL + horiz_r},
            {16'384LL + 2'400LL, 14'200LL, 16'384LL},
        }};

        for (std::uint32_t i = 0u; i < base_count; ++i) {
            CaveNode n{};
            n.index = i;
            const auto nw = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            if (i < anchors.size()) {
                n.pos_mm = anchors[i];
            } else {
                const bool high_band = ((i & 1u) != 0u);
                const std::int64_t band_y = high_band ? (y_hi - (tilt_y / 2) - 400LL) : (y_lo + (tilt_y / 2));
                const std::int64_t qx = ((i & 2u) == 0u) ? (16'384LL + horiz_r) : (16'384LL - horiz_r);
                const std::int64_t qz = ((i & 4u) == 0u) ? (16'384LL + horiz_r) : (16'384LL - horiz_r);
                n.pos_mm = Vec3Mm{
                    std::clamp<std::int64_t>(qx + static_cast<std::int64_t>(nw[0] % 1'601u) - 800LL, 4'000LL, 28'767LL),
                    std::clamp<std::int64_t>(band_y + static_cast<std::int64_t>(nw[1] % 801u) - 400LL, 5'000LL,
                                             26'999LL),
                    std::clamp<std::int64_t>(qz + static_cast<std::int64_t>(nw[2] % 1'601u) - 800LL, 4'000LL,
                                             28'767LL)};
            }
            n.radius_mm = (i == 0u) ? ((cave_sample.suggested_radius_mm > 0) ? cave_sample.suggested_radius_mm : 2'800)
                                    : (1'300 + static_cast<std::int32_t>(nw[3] % 800u));
            n.is_junction = (i == 0u);
            sk.nodes.push_back(n);
        }

        // Coupled vertical shaft top/bottom pair inside [5,000..26,999] with >= 10,500 mm separation
        const std::uint32_t shaft_top = static_cast<std::uint32_t>(sk.nodes.size());
        sk.nodes.push_back(CaveNode{shaft_top, Vec3Mm{16'384LL, shaft_top_y, 16'384LL}, 2'000, true, true});
        const std::uint32_t shaft_bot = static_cast<std::uint32_t>(sk.nodes.size());
        sk.nodes.push_back(CaveNode{shaft_bot, Vec3Mm{16'384LL, shaft_bot_y, 16'384LL + 1'800LL}, 2'000, true, true});

        // Incorporate up to 4 parent BoundaryContract portal sockets while capping total nodes <= 36 (§6.2.1)
        std::vector<std::uint32_t> portal_nodes;
        if (boundary_contract != nullptr) {
            const std::size_t max_p = std::min<std::size_t>(4u, boundary_contract->portals.size());
            for (std::size_t pi = 0u; pi < max_p && sk.nodes.size() < 36u; ++pi) {
                const auto& bp = boundary_contract->portals[pi];
                const ChunkCoord3D p_chunk = world_position_to_chunk(bp.center);
                const std::int64_t lx = std::clamp<std::int64_t>(
                    (p_chunk.x - chunk.x) * kChunkExtentMm + floor_mod(static_cast<std::int64_t>(bp.center.local_mm.x),
                                                                       static_cast<std::int64_t>(kChunkExtentMm)),
                    2'400LL, 30'368LL);
                const std::int64_t ly = std::clamp<std::int64_t>(
                    (p_chunk.y - chunk.y) * kChunkExtentMm + floor_mod(static_cast<std::int64_t>(bp.center.local_mm.y),
                                                                       static_cast<std::int64_t>(kChunkExtentMm)),
                    5'000LL, 26'999LL);
                const std::int64_t lz = std::clamp<std::int64_t>(
                    (p_chunk.z - chunk.z) * kChunkExtentMm + floor_mod(static_cast<std::int64_t>(bp.center.local_mm.z),
                                                                       static_cast<std::int64_t>(kChunkExtentMm)),
                    2'400LL, 30'368LL);
                const std::uint32_t p_idx = static_cast<std::uint32_t>(sk.nodes.size());
                sk.nodes.push_back(
                    CaveNode{p_idx, Vec3Mm{lx, ly, lz}, std::clamp(bp.radius_mm, 1'300, 3'600), true, false});
                portal_nodes.push_back(p_idx);
            }
        }

        auto add_e = [&](std::uint32_t u, std::uint32_t v, geometry::PassageProfile prof, bool is_shaft) {
            if (u == v || u >= sk.nodes.size() || v >= sk.nodes.size()) return;
            CaveEdge e{};
            e.from = u;
            e.to = v;
            e.radius_mm = std::min(sk.nodes[u].radius_mm, sk.nodes[v].radius_mm);
            e.profile = prof;
            const Vec3Mm a = sk.nodes[u].pos_mm;
            const Vec3Mm b = sk.nodes[v].pos_mm;
            const std::int64_t dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
            const std::int64_t horiz =
                static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
            const std::int64_t ady = (dy < 0) ? -dy : dy;

            if (!is_shaft) {
                const std::int64_t a_min_y = std::min(a.y, b.y);
                const std::int64_t a_max_y = std::max(a.y, b.y);
                for (const auto& prev : sk.edges) {
                    if (prev.from == u || prev.to == u || prev.from == v || prev.to == v) continue;
                    const std::int64_t req =
                        static_cast<std::int64_t>(e.radius_mm) + prev.radius_mm + profile.min_septum_mm;
                    const Vec3Mm pa = sk.nodes[prev.from].pos_mm;
                    const Vec3Mm pb = sk.nodes[prev.to].pos_mm;
                    if (std::max(a_max_y - std::min(pa.y, pb.y), std::max(pa.y, pb.y) - a_min_y) < req) continue;
                    std::int64_t ay = 0, by = 0;
                    if (segs_cross_xz_exact(a, b, pa, pb, ay, by)) {
                        const std::int64_t vsep = (ay > by) ? (ay - by) : (by - ay);
                        if (vsep >= req) {
                            e.grade_separated_overpass = true;
                            break;
                        }
                    }
                }
            }

            if (is_shaft || horiz < 600LL) {
                e.control_points = {a, Vec3Mm{a.x + 260LL, a.y + dy / 3, a.z - 200LL},
                                    Vec3Mm{b.x - 220LL, a.y + (2 * dy) / 3, b.z + 240LL}, b};
            } else {
                const auto mw = philox4x32_10(st.counter, st.key);
                increment_philox_counter(st.counter);
                const std::int64_t perp_x = (-dz * 65536LL) / std::max<std::int64_t>(1LL, horiz);
                const std::int64_t perp_z = (dx * 65536LL) / std::max<std::int64_t>(1LL, horiz);
                const std::int64_t bend1 = static_cast<std::int64_t>(mw[0] % 3'601u) - 1'800LL;
                const std::int64_t bend2 = static_cast<std::int64_t>(mw[1] % 3'601u) - 1'800LL;
                const std::int64_t bend_y = static_cast<std::int64_t>(mw[2] % 1'201u) - 600LL;
                const Vec3Mm c1{
                    std::clamp<std::int64_t>(a.x + dx / 3 + math::mul_q16(perp_x, bend1), 2'400LL, 30'368LL),
                    std::clamp<std::int64_t>(a.y + dy / 3 + bend_y, 3'500LL, 29'000LL),
                    std::clamp<std::int64_t>(a.z + dz / 3 + math::mul_q16(perp_z, bend1), 2'400LL, 30'368LL)};
                const Vec3Mm c2{
                    std::clamp<std::int64_t>(a.x + (2 * dx) / 3 + math::mul_q16(perp_x, bend2), 2'400LL, 30'368LL),
                    std::clamp<std::int64_t>(a.y + (2 * dy) / 3 - bend_y / 2, 3'500LL, 29'000LL),
                    std::clamp<std::int64_t>(a.z + (2 * dz) / 3 + math::mul_q16(perp_z, bend2), 2'400LL, 30'368LL)};
                e.control_points = {a, c1, c2, b};
            }

            const std::int32_t w_mm = e.radius_mm * 2;
            e.capability_mask = static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
            ++sk.g_fluid_edges;
            const bool gentle = (!is_shaft && horiz > 0 && ady * 1000LL <= horiz * 781LL);
            if (gentle && w_mm >= 900 && cave_sample.dy_water_mm > -600) {
                e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Walk);
                ++sk.g_walk_edges;
                ++sk.g_traverse_edges;
            } else {
                e.capability_mask |= static_cast<std::uint16_t>(
                    (is_shaft || !gentle) ? world::TraversalCapability::Climb : world::TraversalCapability::Crawl);
                if (is_shaft) e.capability_mask |= static_cast<std::uint16_t>(world::TraversalCapability::Hoist);
                ++sk.g_traverse_edges;
            }
            if (!is_shaft && horiz >= 1'500LL && horiz <= static_cast<std::int64_t>(kMaxJumpableChasmMm)) {
                e.is_jumpable_chasm = true;
                e.chasm_gap_mm = static_cast<std::int32_t>(horiz);
                ++sk.jumpable_chasm_edges;
            }
            sk.edges.push_back(std::move(e));
        };

        // Shaft pair + crossing overpass pairs + crevice chasm + cross-tier chords & BoundaryContract portals
        add_e(shaft_top, shaft_bot, geometry::PassageProfile::PitchShaft, true);
        add_e(1u, 2u, cave_sample.profile, false);
        add_e(3u, 4u, cave_sample.profile, false);
        add_e(5u, 6u, cave_sample.profile, false);
        add_e(7u, 8u, cave_sample.profile, false);
        add_e(0u, 9u, cave_sample.profile, false);
        add_e(shaft_bot, 1u, cave_sample.profile, false);
        add_e(shaft_top, 3u, cave_sample.profile, false);
        if (planar) {
            add_e(0u, 1u, cave_sample.profile, false);
            add_e(2u, 6u, cave_sample.profile, false);
            add_e(3u, 7u, cave_sample.profile, false);
            add_e(4u, 8u, cave_sample.profile, false);
        } else {
            add_e(shaft_bot, 5u, cave_sample.profile, false);
            add_e(shaft_top, 7u, cave_sample.profile, false);
            add_e(0u, 3u, cave_sample.profile, false);
            add_e(1u, 4u, cave_sample.profile, false);
            add_e(2u, 3u, cave_sample.profile, false);
            add_e(4u, 5u, cave_sample.profile, false);
        }
        for (std::uint32_t i = 10u; i < base_count; ++i) {
            const bool high_band = ((i & 1u) != 0u);
            std::uint32_t partner = high_band ? 3u : 1u;
            if (sk.nodes[i].pos_mm.x >= 16'384LL && sk.nodes[i].pos_mm.z >= 16'384LL) {
                partner = high_band ? 3u : 1u;
            } else if (sk.nodes[i].pos_mm.x < 16'384LL && sk.nodes[i].pos_mm.z < 16'384LL) {
                partner = high_band ? 4u : 2u;
            } else {
                partner = high_band ? 8u : 6u;
            }
            if (partner == i) partner = 0u;
            add_e(partner, i, cave_sample.profile, false);
        }
        for (const std::uint32_t pn : portal_nodes) {
            add_e(0u, pn, cave_sample.profile, false);
        }

        const auto metrics = evaluate_vertical_morphology(sk, profile);
        if (metrics.passes_profile) {
            return sk;
        }
    }
    return std::unexpected(Error{FailureKind::UnsatisfiableConstraint, "GENERATION_PROFILE_UNSATISFIED",
                                 "CaveSkeleton failed VerticalMorphologyProfile bounds after max_profile_retries"});
}

std::int64_t compute_required_septum_mm(std::int32_t voxel_mm, std::int32_t min_gsi,
                                        std::int32_t hydraulic_head_m) noexcept {
    const std::int64_t d_base = 2'400LL;
    const std::int64_t d_sampling = static_cast<std::int64_t>(std::max<std::int32_t>(128, voxel_mm)) * 16LL;
    const std::int64_t d_structural = (min_gsi < 50) ? 3'200LL : 2'400LL;
    const std::int64_t d_hydraulic =
        (hydraulic_head_m > 0) ? (2'400LL + static_cast<std::int64_t>(hydraulic_head_m) * 120LL) : 0LL;
    return std::max({d_base, d_sampling, d_structural, d_hydraulic});
}

NWayEncounterResult resolve_nway_encounters(const WorldKey& world_key, std::vector<PassageFeature3D> features,
                                            const AabbMm& envelope_mm, const VerticalMorphologyProfile& profile,
                                            std::int32_t voxel_mm, std::int32_t hydraulic_head_m,
                                            std::uint32_t max_passes) {
    NWayEncounterResult out{};
    // Canonical precedence order (§6.2):
    // (hard_lock DESC, hydro_committed DESC, res_priority DESC, history_age ASC, feature_id ASC, local_ordinal ASC)
    std::sort(features.begin(), features.end(), [](const PassageFeature3D& a, const PassageFeature3D& b) {
        if (a.hard_lock != b.hard_lock) return a.hard_lock > b.hard_lock;
        if (a.hydro_committed != b.hydro_committed) return a.hydro_committed > b.hydro_committed;
        if (a.res_priority != b.res_priority) return a.res_priority > b.res_priority;
        if (a.history_age != b.history_age) return a.history_age < b.history_age;
        if (a.feature_id != b.feature_id) return a.feature_id < b.feature_id;
        return a.local_ordinal < b.local_ordinal;
    });

    const bool has_env = (envelope_mm.max.x > envelope_mm.min.x) && (envelope_mm.max.y > envelope_mm.min.y) &&
                         (envelope_mm.max.z > envelope_mm.min.z);
    auto clamp_to_env = [&](PassageFeature3D& f) {
        if (!has_env) return;
        const std::int64_t pad = std::max<std::int64_t>(0LL, static_cast<std::int64_t>(f.radius_mm));
        const Vec3Mm lo{envelope_mm.min.x + pad, envelope_mm.min.y + pad, envelope_mm.min.z + pad};
        const Vec3Mm hi{std::max(lo.x, envelope_mm.max.x - pad), std::max(lo.y, envelope_mm.max.y - pad),
                        std::max(lo.z, envelope_mm.max.z - pad)};
        f.p0_mm.x = std::clamp(f.p0_mm.x, lo.x, hi.x);
        f.p0_mm.y = std::clamp(f.p0_mm.y, lo.y, hi.y);
        f.p0_mm.z = std::clamp(f.p0_mm.z, lo.z, hi.z);
        f.p1_mm.x = std::clamp(f.p1_mm.x, lo.x, hi.x);
        f.p1_mm.y = std::clamp(f.p1_mm.y, lo.y, hi.y);
        f.p1_mm.z = std::clamp(f.p1_mm.z, lo.z, hi.z);
    };

    std::array<std::uint8_t, 8> rscope{};
    encode_u32_le(rscope.data() + 0, profile.profile_id);
    encode_u32_le(rscope.data() + 4, static_cast<std::uint32_t>(features.size()));
    auto reroute_st = derive_philox_stream(world_key, "ISLWE/CAVE/SKELETON", rscope, 0u);
    const std::uint32_t passes = std::max<std::uint32_t>(1u, max_passes);
    bool has_unresolved_hard_conflict = false;

    for (std::uint32_t pass = 0; pass < passes; ++pass) {
        bool any_collision = false;
        ++out.passes_used;
        for (std::size_t i = 0; i < features.size(); ++i) {
            for (std::size_t j = i + 1u; j < features.size(); ++j) {
                auto& win = features[i];
                auto& lose = features[j];
                const std::int32_t min_gsi = std::min(win.rock_gsi, lose.rock_gsi);
                const std::int64_t req_sep =
                    std::max<std::int64_t>(static_cast<std::int64_t>(profile.min_septum_mm),
                                           compute_required_septum_mm(voxel_mm, min_gsi, hydraulic_head_m));
                const std::int64_t dist = segment_distance_mm(win.p0_mm, win.p1_mm, lose.p0_mm, lose.p1_mm);
                const std::int64_t init_clr =
                    dist - static_cast<std::int64_t>(win.radius_mm) - static_cast<std::int64_t>(lose.radius_mm);
                if (init_clr >= req_sep) continue;

                if (win.allows_intersection && lose.allows_intersection) {
                    if (pass == 0u) {
                        out.resolutions.push_back(EncounterResolution{win.feature_id, lose.feature_id,
                                                                      EncounterDisposition::Intersect, init_clr,
                                                                      req_sep, init_clr, Vec3Mm{}});
                    }
                    continue;
                }

                if (lose.historical_breach_candidate || win.historical_breach_candidate) {
                    if (pass == 0u) {
                        out.resolutions.push_back(EncounterResolution{win.feature_id, lose.feature_id,
                                                                      EncounterDisposition::ReserveForHistoricalBreach,
                                                                      init_clr, req_sep, init_clr, Vec3Mm{}});
                    }
                    continue;
                }

                if (lose.hard_lock) {
                    has_unresolved_hard_conflict = true;
                    if (pass == 0u) {
                        out.resolutions.push_back(EncounterResolution{win.feature_id, lose.feature_id,
                                                                      EncounterDisposition::GradeSeparate, init_clr,
                                                                      req_sep, init_clr, Vec3Mm{}});
                    }
                    continue;
                }

                any_collision = true;
                const std::int64_t needed_shift = (req_sep - init_clr) + 64LL;
                const std::int64_t wy = (win.p0_mm.y + win.p1_mm.y) / 2;
                const std::int64_t ly = (lose.p0_mm.y + lose.p1_mm.y) / 2;
                const std::int64_t dy_sign = (ly < wy) ? -1LL : +1LL;
                const bool vert_fits =
                    !has_env || ((lose.p0_mm.y + dy_sign * needed_shift >= envelope_mm.min.y + lose.radius_mm) &&
                                 (lose.p0_mm.y + dy_sign * needed_shift <= envelope_mm.max.y - lose.radius_mm) &&
                                 (lose.p1_mm.y + dy_sign * needed_shift >= envelope_mm.min.y + lose.radius_mm) &&
                                 (lose.p1_mm.y + dy_sign * needed_shift <= envelope_mm.max.y - lose.radius_mm));

                EncounterDisposition disp = EncounterDisposition::GradeSeparate;
                Vec3Mm delta{0LL, dy_sign * needed_shift, 0LL};
                const Vec3Mm orig_p0 = lose.p0_mm;
                const Vec3Mm orig_p1 = lose.p1_mm;
                if (!vert_fits || needed_shift > 18'000LL) {
                    disp = EncounterDisposition::Reroute;
                    const std::int64_t dx = lose.p1_mm.x - lose.p0_mm.x;
                    const std::int64_t dz = lose.p1_mm.z - lose.p0_mm.z;
                    const std::int64_t h = std::max<std::int64_t>(
                        1LL, static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz)))));
                    std::int64_t nx_q16 = (-dz * 65'536LL) / h;
                    std::int64_t nz_q16 = (dx * 65'536LL) / h;
                    if (nx_q16 == 0 && nz_q16 == 0) {
                        const auto rw = philox4x32_10(reroute_st.counter, reroute_st.key);
                        increment_philox_counter(reroute_st.counter);
                        nx_q16 = ((rw[0] & 1u) == 0u) ? 65'536LL : 0LL;
                        nz_q16 = (nx_q16 == 0LL) ? 65'536LL : 0LL;
                    }
                    const std::int64_t wdx = win.p1_mm.x - win.p0_mm.x;
                    const std::int64_t wdz = win.p1_mm.z - win.p0_mm.z;
                    const std::int64_t wh = std::max<std::int64_t>(
                        1LL,
                        static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(wdx, wdx), wide_mul_i64(wdz, wdz)))));
                    const std::int64_t wnx_q16 = (-wdz * 65'536LL) / wh;
                    const std::int64_t wnz_q16 = (wdx * 65'536LL) / wh;
                    const std::int64_t side = ((lose.local_ordinal & 1u) == 0u) ? +1LL : -1LL;
                    auto make_cand = [&](std::int64_t ux_q16, std::int64_t uz_q16,
                                         std::int64_t dir) noexcept -> Vec3Mm {
                        const std::int64_t proj_half =
                            std::abs(math::mul_q16(dx, ux_q16) + math::mul_q16(dz, uz_q16)) / 2LL;
                        const std::int64_t mag = needed_shift + proj_half;
                        return Vec3Mm{dir * math::mul_q16(ux_q16, mag), 0LL, dir * math::mul_q16(uz_q16, mag)};
                    };
                    const std::array<Vec3Mm, 4> cands = {{
                        make_cand(nx_q16, nz_q16, side),
                        make_cand(nx_q16, nz_q16, -side),
                        make_cand(wnx_q16, wnz_q16, side),
                        make_cand(wnx_q16, wnz_q16, -side),
                    }};
                    std::int64_t best_clr = std::numeric_limits<std::int64_t>::min();
                    Vec3Mm best_delta = cands[0];
                    for (const auto& cd : cands) {
                        PassageFeature3D probe = lose;
                        probe.p0_mm = Vec3Mm{orig_p0.x + cd.x, orig_p0.y, orig_p0.z + cd.z};
                        probe.p1_mm = Vec3Mm{orig_p1.x + cd.x, orig_p1.y, orig_p1.z + cd.z};
                        clamp_to_env(probe);
                        const std::int64_t cdist = segment_distance_mm(win.p0_mm, win.p1_mm, probe.p0_mm, probe.p1_mm);
                        const std::int64_t cclr = cdist - static_cast<std::int64_t>(win.radius_mm) -
                                                  static_cast<std::int64_t>(probe.radius_mm);
                        if (cclr > best_clr) {
                            best_clr = cclr;
                            best_delta = cd;
                        }
                        if (cclr >= req_sep) break;
                    }
                    delta = best_delta;
                }
                lose.p0_mm.x = orig_p0.x + delta.x;
                lose.p0_mm.y = orig_p0.y + delta.y;
                lose.p0_mm.z = orig_p0.z + delta.z;
                lose.p1_mm.x = orig_p1.x + delta.x;
                lose.p1_mm.y = orig_p1.y + delta.y;
                lose.p1_mm.z = orig_p1.z + delta.z;
                clamp_to_env(lose);

                const std::int64_t new_dist = segment_distance_mm(win.p0_mm, win.p1_mm, lose.p0_mm, lose.p1_mm);
                const std::int64_t res_clr =
                    new_dist - static_cast<std::int64_t>(win.radius_mm) - static_cast<std::int64_t>(lose.radius_mm);
                out.resolutions.push_back(
                    EncounterResolution{win.feature_id, lose.feature_id, disp, init_clr, req_sep, res_clr, delta});
            }
        }
        if (!any_collision) {
            out.converged = !has_unresolved_hard_conflict;
            out.resolved_features = std::move(features);
            return out;
        }
    }
    out.converged = false;
    out.resolved_features = std::move(features);
    return out;
}

NWayEncounterResult resolve_nway_encounters(std::vector<PassageFeature3D> features, std::int32_t voxel_mm,
                                            std::int32_t hydraulic_head_m, std::uint32_t max_passes) {
    return resolve_nway_encounters(WorldKey{}, std::move(features), AabbMm{}, canonical_vertical_profile(2u), voxel_mm,
                                   hydraulic_head_m, max_passes);
}

namespace {

[[nodiscard]] std::uint8_t process_routing_priority(CaveProcess p) noexcept {
    switch (p) {
    case CaveProcess::IceCave:
        return 0u;
    case CaveProcess::EvaporiteGeode:
        return 1u;
    case CaveProcess::LavaTube:
        return 2u;
    case CaveProcess::HypogeneSulfuric:
        return 3u;
    case CaveProcess::VadoseKarst:
        return 4u;
    case CaveProcess::EpiphreaticKeyhole:
        return 5u;
    case CaveProcess::PhreaticConduit:
        return 6u;
    case CaveProcess::TalusCollapse:
        return 7u;
    case CaveProcess::TectonicFissure:
        return 8u;
    }
    return 9u;
}

[[nodiscard]] WorldPosition region_local_to_world_pos(RegionCoord region, Vec3Mm local_mm) noexcept {
    constexpr std::int64_t kRegionsPerMacro = kRegionsPerMacroAxis;
    constexpr std::int64_t kCellsPerRegion = kRegionExtentMm / kCellExtentMm;
    const WorldPosition base_wp{
        MacroCoord{floor_div(region.x, kRegionsPerMacro), floor_div(region.y, kRegionsPerMacro),
                   floor_div(region.z, kRegionsPerMacro)},
        CellCoord{static_cast<std::int32_t>(floor_mod(region.x, kRegionsPerMacro) * kCellsPerRegion),
                  static_cast<std::int32_t>(floor_mod(region.y, kRegionsPerMacro) * kCellsPerRegion),
                  static_cast<std::int32_t>(floor_mod(region.z, kRegionsPerMacro) * kCellsPerRegion)},
        LocalMillimeters{0, 0, 0}};
    const auto res = offset_world_position(base_wp, local_mm);
    return res ? *res : base_wp;
}

[[nodiscard]] bool clip_segment_to_aabb_q16(Vec3Mm p0, Vec3Mm p1, const AabbMm& box, std::int64_t pad_mm,
                                            Vec3Mm& out_enter, Vec3Mm& out_clip_a, Vec3Mm& out_clip_b) noexcept {
    std::int64_t tmin_q16 = 0LL;
    std::int64_t tmax_q16 = 65'536LL;
    const std::int64_t a[3] = {p0.x, p0.y, p0.z};
    const std::int64_t d[3] = {p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
    const std::int64_t bmin[3] = {box.min.x - pad_mm, box.min.y - pad_mm, box.min.z - pad_mm};
    const std::int64_t bmax[3] = {box.max.x + pad_mm, box.max.y + pad_mm, box.max.z + pad_mm};
    for (int axis = 0; axis < 3; ++axis) {
        if (d[axis] == 0LL) {
            if (a[axis] < bmin[axis] || a[axis] > bmax[axis]) return false;
        } else {
            const WideInt128 denom = wide_from_i64(d[axis]);
            std::int64_t t1 =
                static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(bmin[axis] - a[axis]), 16), denom).lo);
            std::int64_t t2 =
                static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(bmax[axis] - a[axis]), 16), denom).lo);
            if (t1 > t2) std::swap(t1, t2);
            tmin_q16 = std::max(tmin_q16, t1);
            tmax_q16 = std::min(tmax_q16, t2);
            if (tmin_q16 > tmax_q16) return false;
        }
    }
    const std::int64_t ta = std::clamp<std::int64_t>(tmin_q16, 0LL, 65'536LL);
    const std::int64_t tb = std::clamp<std::int64_t>(tmax_q16, 0LL, 65'536LL);
    const std::int64_t tc = (ta + tb) / 2LL;
    out_clip_a = Vec3Mm{p0.x + math::mul_q16(d[0], ta), p0.y + math::mul_q16(d[1], ta), p0.z + math::mul_q16(d[2], ta)};
    out_clip_b = Vec3Mm{p0.x + math::mul_q16(d[0], tb), p0.y + math::mul_q16(d[1], tb), p0.z + math::mul_q16(d[2], tb)};
    out_enter = Vec3Mm{p0.x + math::mul_q16(d[0], tc), p0.y + math::mul_q16(d[1], tc), p0.z + math::mul_q16(d[2], tc)};
    return true;
}

[[nodiscard]] BoundaryPortal build_portal_from_segment(RegionCoord reg, Vec3Mm p0, Vec3Mm p1, Vec3Mm hit_loc,
                                                       geometry::PassageProfile prof, std::int32_t radius_mm,
                                                       std::uint16_t caps, std::int64_t flow_q_mL_s,
                                                       std::uint8_t rock_id, std::uint64_t feature_id) noexcept {
    BoundaryPortal bp{};
    bp.center = region_local_to_world_pos(reg, hit_loc);
    const std::int64_t dx = p1.x - p0.x, dy = p1.y - p0.y, dz = p1.z - p0.z;
    const std::int64_t len = std::max<std::int64_t>(
        1LL, static_cast<std::int64_t>(
                 isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
    bp.tangent_q16 = Vec3Mm{(dx * 65'536LL) / len, (dy * 65'536LL) / len, (dz * 65'536LL) / len};
    const std::int64_t h_len =
        static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
    if (h_len > 0) {
        const std::int64_t ux =
            -static_cast<std::int64_t>(wide_div_s(wide_shl(wide_mul_i64(dx, dy), 16), wide_mul_i64(len, h_len)).lo);
        const std::int64_t uz =
            -static_cast<std::int64_t>(wide_div_s(wide_shl(wide_mul_i64(dz, dy), 16), wide_mul_i64(len, h_len)).lo);
        bp.up_q16 = Vec3Mm{ux, (h_len * 65'536LL) / len, uz};
    } else {
        bp.up_q16 = Vec3Mm{65'536LL, 0LL, 0LL};
    }
    bp.profile = prof;
    bp.radius_mm = radius_mm;
    bp.required_capabilities = caps;
    bp.flow_q_mL_s = flow_q_mL_s;
    bp.rock_id = rock_id;
    bp.source_feature_id = feature_id;
    return bp;
}

void slice_edges_into_contract(RegionCoord reg, const std::vector<RegionalCaveNode>& nodes,
                               const std::vector<RegionalCaveEdge>& edges, const AabbMm& chunk_local,
                               BoundaryContract& bc) {
    for (const auto& e : edges) {
        const Vec3Mm a = (e.resolved_p0_mm == Vec3Mm{} && e.resolved_p1_mm == Vec3Mm{} && e.a < nodes.size())
                             ? nodes[e.a].region_local_mm
                             : e.resolved_p0_mm;
        const Vec3Mm b = (e.resolved_p0_mm == Vec3Mm{} && e.resolved_p1_mm == Vec3Mm{} && e.b < nodes.size())
                             ? nodes[e.b].region_local_mm
                             : e.resolved_p1_mm;
        Vec3Mm hit_local{}, ca{}, cb{};
        if (!clip_segment_to_aabb_q16(a, b, chunk_local, static_cast<std::int64_t>(e.radius_mm), hit_local, ca, cb)) {
            continue;
        }
        const std::uint8_t rock = (e.a < nodes.size()) ? nodes[e.a].rock_id : std::uint8_t{2};
        bc.portals.push_back(build_portal_from_segment(reg, a, b, hit_local, e.profile, e.radius_mm,
                                                       e.required_capabilities, e.flow_q_mL_s, rock, e.feature_id));
    }
}

void populate_region_face_portals(const WorldKey& wk, RegionCoord region, std::uint8_t default_rock,
                                  std::array<BoundaryPortal, 6>& out) noexcept {
    // Faces: 0=-X, 1=+X, 2=-Y, 3=+Y, 4=-Z, 5=+Z on 4.194 km Region lattice (§6.2)
    for (int f = 0; f < 6; ++f) {
        out[static_cast<std::size_t>(f)] = BoundaryPortal{};
        const int axis = f / 2;
        const int dir = (f & 1); // 0=neg face (region), 1=pos face (region + 1 on axis)
        const std::int64_t qx = region.x + ((axis == 0 && dir == 1) ? 1LL : 0LL);
        const std::int64_t qy = region.y + ((axis == 1 && dir == 1) ? 1LL : 0LL);
        const std::int64_t qz = region.z + ((axis == 2 && dir == 1) ? 1LL : 0LL);
        const SharedPortal3D sp = compute_region_face_portal_3d(wk, RegionCoord{qx, qy, qz}, axis);
        if (!sp.open) continue;
        Vec3Mm loc{};
        if (axis == 0)
            loc = Vec3Mm{(dir == 0) ? 0LL : kRegionExtentMm, sp.offset_u_mm, sp.offset_v_mm};
        else if (axis == 1)
            loc = Vec3Mm{sp.offset_u_mm, (dir == 0) ? 0LL : kRegionExtentMm, sp.offset_v_mm};
        else
            loc = Vec3Mm{sp.offset_u_mm, sp.offset_v_mm, (dir == 0) ? 0LL : kRegionExtentMm};
        BoundaryPortal bp{};
        bp.center = region_local_to_world_pos(region, loc);
        bp.tangent_q16 =
            Vec3Mm{(axis == 0) ? 65'536LL : 0LL, (axis == 1) ? 65'536LL : 0LL, (axis == 2) ? 65'536LL : 0LL};
        bp.up_q16 = (axis == 1) ? Vec3Mm{65'536LL, 0LL, 0LL} : Vec3Mm{0LL, 65'536LL, 0LL};
        bp.profile = (axis == 1) ? geometry::PassageProfile::PitchShaft : geometry::PassageProfile::Canyon;
        bp.radius_mm = sp.radius_mm;
        bp.required_capabilities = static_cast<std::uint16_t>((axis == 1) ? world::TraversalCapability::Climb
                                                                          : world::TraversalCapability::Walk) |
                                   static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
        if (axis == 1) bp.required_capabilities |= static_cast<std::uint16_t>(world::TraversalCapability::Hoist);
        bp.rock_id = default_rock;
        bp.source_feature_id = (0x52464143ull << 32) | static_cast<std::uint64_t>(f + 1);
        out[static_cast<std::size_t>(f)] = bp;
    }
}

} // namespace

SharedPortal3D compute_region_face_portal_3d(const WorldKey& world_key, RegionCoord region, int axis) noexcept {
    SharedPortal3D rp = compute_shared_portal_3d(world_key, region.x, region.y, region.z, axis);
    const std::int64_t scale = kChunksPerRegionAxis;
    rp.offset_u_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(rp.offset_u_mm) * scale, 128'000LL, kRegionExtentMm - 128'000LL));
    rp.offset_v_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(rp.offset_v_mm) * scale, 128'000LL, kRegionExtentMm - 128'000LL));
    rp.radius_mm = std::clamp<std::int32_t>(rp.radius_mm * 2, 3'600, 14'000);
    return rp;
}

std::int64_t compute_regional_conduit_cost_q16(const ConduitCostInputs& in) noexcept {
    // Canonical §6.1.1 weights in Q16.16: w_lith=22938, w_perm=16384, w_up=19661, w_joint=9830, w_barrier=65536
    constexpr std::int64_t kWLith = 22'938LL;
    constexpr std::int64_t kWPerm = 16'384LL;
    constexpr std::int64_t kWUp = 19'661LL;
    constexpr std::int64_t kWJoint = 9'830LL;
    constexpr std::int64_t kWBarrier = 65'536LL;

    const std::int64_t len_mm = std::max<std::int64_t>(1LL, in.length_mm);
    const std::int64_t sol = std::clamp<std::int64_t>(in.solubility_u16, 0LL, 65'536LL);
    const std::int64_t perm = std::clamp<std::int64_t>(in.permeability_u16, 0LL, 65'536LL);
    const std::int64_t joint = std::clamp<std::int64_t>(in.joint_misalign_q16, 0LL, 65'536LL);
    const std::int64_t up_q16 =
        (in.dy_mm > 0) ? std::min<std::int64_t>(
                             65'536LL, static_cast<std::int64_t>(
                                           wide_div_s(wide_shl(wide_from_i64(in.dy_mm), 16), wide_from_i64(len_mm)).lo))
                       : 0LL;
    const std::int64_t barrier_q16 = in.aquiclude_barrier ? 65'536LL : 0LL;
    const std::int64_t unit_q16 = math::mul_q16(kWLith, 65'536LL - sol) + math::mul_q16(kWPerm, 65'536LL - perm) +
                                  math::mul_q16(kWUp, up_q16) + math::mul_q16(kWJoint, joint) +
                                  math::mul_q16(kWBarrier, barrier_q16);
    return std::max<std::int64_t>(1LL, math::mul_q16(len_mm, std::max<std::int64_t>(1LL, unit_q16)));
}

std::int32_t size_conduit_radius_mm(std::int64_t flow_q_mL_s) noexcept {
    const std::int64_t clamped_flow = std::max<std::int64_t>(0LL, flow_q_mL_s);
    return std::clamp<std::int32_t>(
        2'000 + static_cast<std::int32_t>(isqrt64(static_cast<std::uint64_t>(clamped_flow)) / 4u), 2'000, 14'000);
}

std::int64_t compute_stress_joint_penalty_q16(const geology::PrincipalStressTensorQ16& stress, std::int64_t dx_mm,
                                              std::int64_t dz_mm) noexcept {
    const std::int64_t horiz =
        static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx_mm, dx_mm), wide_mul_i64(dz_mm, dz_mm))));
    if (horiz <= 0) return 8'192LL;

    const std::int64_t ux_q16 =
        static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(dx_mm), 16), wide_from_i64(horiz)).lo);
    const std::int64_t uz_q16 =
        static_cast<std::int64_t>(wide_div_s(wide_shl(wide_from_i64(dz_mm), 16), wide_from_i64(horiz)).lo);
    const std::int64_t sx_q16 = math::cos_q16(stress.azimuth_q16);
    const std::int64_t sz_q16 = math::sin_q16(stress.azimuth_q16);
    const std::int64_t raw_dot = math::mul_q16(ux_q16, sx_q16) + math::mul_q16(uz_q16, sz_q16);
    const std::int64_t cos_align_q16 = std::clamp<std::int64_t>((raw_dot < 0) ? -raw_dot : raw_dot, 0LL, 65'536LL);
    const std::int64_t misalign_q16 = 65'536LL - cos_align_q16;

    const std::int64_t s1 = std::max<std::int64_t>(1LL, stress.sigma_1_q16);
    const std::int64_t s3 = std::clamp<std::int64_t>(stress.sigma_3_q16, 0LL, s1);
    const std::int64_t aniso_q16 = std::clamp<std::int64_t>(((s1 - s3) * 65'536LL) / s1, 0LL, 65'536LL);
    return 8'192LL + math::mul_q16(misalign_q16, 16'384LL + math::mul_q16(32'768LL, aniso_q16));
}

namespace {

RegionCaveNetwork build_regional_cave_network_attempt(const geology::GeologyContext& geo_ctx, RegionCoord region,
                                                      const VerticalMorphologyProfile& profile,
                                                      std::uint16_t retry_idx) {
    const std::int32_t target_vz = (profile.v_z_min_q16 + profile.v_z_max_q16) / 2;
    const bool planar_strata = (profile.v_z_max_q16 <= 20'000);
    RegionCaveNetwork net{};
    net.region = region;
    net.profile_id = profile.profile_id;
    net.bridson_r_min_mm = kRegionalPoissonRMinMm;
    net.bridson_cell_mm = kRegionalPoissonCellMm;
    net.bridson_halo_mm = kRegionalPoissonHaloMm;
    net.retries_used = retry_idx;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, region.x);
    encode_i64_le(scope.data() + 8, region.y);
    encode_i64_le(scope.data() + 16, region.z);
    std::array<std::uint8_t, 28> scope28{};
    std::copy(scope.begin(), scope.end(), scope28.begin());
    encode_u32_le(scope28.data() + 24, static_cast<std::uint32_t>(retry_idx));

    auto st = (retry_idx == 0u) ? derive_philox_stream(geo_ctx.world_key, "ISLWE/CAVE/DISPATCH", scope, 0u)
                                : derive_philox_stream(geo_ctx.world_key, "ISLWE/CAVE/SKELETON", scope28, 0u);
    auto st_pace = derive_philox_stream(geo_ctx.world_key, "ISLWE/CAVE/PACING", scope, 0u);

    // 1. Bridson 3D Poisson-disc sampling (k=30, 5x5x5 spatial hash stencil, cell_mm = r*37837/65536, 2*r halo)
    // (§6.1)
    constexpr std::int64_t kRMinMm = kRegionalPoissonRMinMm;
    constexpr std::int64_t kCellMm = kRegionalPoissonCellMm;
    constexpr std::int64_t kHaloMm = kRegionalPoissonHaloMm;
    constexpr std::int64_t kMarginMm = 120'000LL;
    constexpr std::int64_t kGridMinMm = -kHaloMm;
    constexpr std::int64_t kGridMaxMm = kRegionExtentMm + kHaloMm;
    constexpr std::int64_t kGridN = ((kGridMaxMm - kGridMinMm) / kCellMm) + 1LL;
    const WideInt128 rmin_sq = wide_mul_i64(kRMinMm, kRMinMm);

    struct SpatialHashGrid3D {
        std::int64_t dim{0};
        std::vector<std::vector<std::uint32_t>> buckets;

        explicit SpatialHashGrid3D(std::int64_t d) : dim(d), buckets(static_cast<std::size_t>(d * d * d)) {}

        [[nodiscard]] std::size_t index_of(std::int64_t ix, std::int64_t iy, std::int64_t iz) const noexcept {
            return static_cast<std::size_t>((iz * dim + iy) * dim + ix);
        }
    } grid(kGridN);

    auto cell_coord = [&](std::int64_t v) noexcept -> std::int64_t {
        return std::clamp<std::int64_t>((v - kGridMinMm) / kCellMm, 0LL, kGridN - 1LL);
    };

    std::vector<Vec3Mm> all_pts;
    std::vector<bool> is_halo;
    std::vector<std::uint32_t> active;
    all_pts.reserve(64u);
    is_halo.reserve(64u);
    active.reserve(48u);

    auto fits_poisson = [&](Vec3Mm cand, bool allow_halo) -> bool {
        if (allow_halo) {
            if (cand.x < kGridMinMm || cand.x >= kGridMaxMm || cand.y < kGridMinMm || cand.y >= kGridMaxMm ||
                cand.z < kGridMinMm || cand.z >= kGridMaxMm) {
                return false;
            }
            if (cand.x >= 0 && cand.x < kRegionExtentMm && cand.y >= 0 && cand.y < kRegionExtentMm && cand.z >= 0 &&
                cand.z < kRegionExtentMm) {
                return false;
            }
        } else {
            if (cand.x < kMarginMm || cand.x >= kRegionExtentMm - kMarginMm || cand.y < kMarginMm ||
                cand.y >= kRegionExtentMm - kMarginMm || cand.z < kMarginMm || cand.z >= kRegionExtentMm - kMarginMm) {
                return false;
            }
        }
        const std::int64_t cx = cell_coord(cand.x);
        const std::int64_t cy = cell_coord(cand.y);
        const std::int64_t cz = cell_coord(cand.z);
        for (std::int64_t dz = -2; dz <= 2; ++dz) {
            const std::int64_t nz = cz + dz;
            if (nz < 0 || nz >= kGridN) continue;
            for (std::int64_t dy = -2; dy <= 2; ++dy) {
                const std::int64_t ny = cy + dy;
                if (ny < 0 || ny >= kGridN) continue;
                for (std::int64_t dx = -2; dx <= 2; ++dx) {
                    const std::int64_t nx = cx + dx;
                    if (nx < 0 || nx >= kGridN) continue;
                    for (const std::uint32_t idx : grid.buckets[grid.index_of(nx, ny, nz)]) {
                        const Vec3Mm ex = all_pts[idx];
                        const std::int64_t ddx = cand.x - ex.x;
                        const std::int64_t ddy = cand.y - ex.y;
                        const std::int64_t ddz = cand.z - ex.z;
                        const WideInt128 d2 =
                            wide_add(wide_add(wide_mul_i64(ddx, ddx), wide_mul_i64(ddy, ddy)), wide_mul_i64(ddz, ddz));
                        if (wide_cmp_u(d2, rmin_sq) < 0) return false;
                    }
                }
            }
        }
        return true;
    };

    auto push_point = [&](Vec3Mm pt, bool halo) {
        const std::uint32_t idx = static_cast<std::uint32_t>(all_pts.size());
        all_pts.push_back(pt);
        is_halo.push_back(halo);
        if (!halo) active.push_back(idx);
        grid.buckets[grid.index_of(cell_coord(pt.x), cell_coord(pt.y), cell_coord(pt.z))].push_back(idx);
    };

    // Initial interior regional seed inside [1.4 .. 2.79 km] (or planar horizon [1.88 .. 2.22 km])
    const auto w0 = philox4x32_10(st.counter, st.key);
    increment_philox_counter(st.counter);
    const std::int64_t seed_y = planar_strata ? (1'880'000LL + static_cast<std::int64_t>(w0[1] % 340'000u))
                                              : (1'400'000LL + static_cast<std::int64_t>(w0[1] % 1'390'000u));
    push_point(Vec3Mm{1'600'000LL + static_cast<std::int64_t>(w0[0] % 990'000u), seed_y,
                      1'600'000LL + static_cast<std::int64_t>(w0[2] % 990'000u)},
               false);

    // Bridson active-list expansion with calibrated spherical annulus (k = 30)
    constexpr std::size_t kTargetCorePts = 40u;
    while (!active.empty() && all_pts.size() < kTargetCorePts) {
        const std::uint32_t act_pos = uniform_int(static_cast<std::uint32_t>(active.size()), st.counter, st.key);
        const Vec3Mm origin = all_pts[active[act_pos]];
        bool placed = false;
        for (std::uint32_t attempt = 0u; attempt < kRegionalBridsonK; ++attempt) {
            const auto wa = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            const std::int64_t rad = kRMinMm + static_cast<std::int64_t>(wa[0] % static_cast<std::uint32_t>(kRMinMm));
            std::int64_t sx = static_cast<std::int64_t>(wa[1] % 2001u) - 1000LL;
            std::int64_t sy = static_cast<std::int64_t>(wa[2] % 2001u) - 1000LL;
            std::int64_t sz = static_cast<std::int64_t>(wa[3] % 2001u) - 1000LL;
            if (planar_strata) {
                sy = (sy * 160LL) / 1000LL;
            } else if (profile.v_z_min_q16 >= 32'768) {
                sx = (sx * 600LL) / 1000LL;
                sz = (sz * 600LL) / 1000LL;
                sy = (sy * 1'600LL) / 1000LL;
            } else if (profile.v_z_min_q16 >= 26'214) {
                sx = (sx * 780LL) / 1000LL;
                sz = (sz * 780LL) / 1000LL;
                sy = (sy * 1'300LL) / 1000LL;
            }
            const std::int64_t mag_sq = sx * sx + sy * sy + sz * sz;
            if (mag_sq == 0) continue;
            const std::int64_t mag = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(mag_sq)));
            Vec3Mm cand{origin.x + (sx * rad) / mag, origin.y + (sy * rad) / mag, origin.z + (sz * rad) / mag};
            if (planar_strata) {
                cand.y = std::clamp<std::int64_t>(cand.y, 1'780'000LL, 2'320'000LL);
            }
            if (fits_poisson(cand, false)) {
                push_point(cand, false);
                placed = true;
                break;
            }
        }
        if (!placed) {
            active.erase(active.begin() + static_cast<std::ptrdiff_t>(act_pos));
        }
    }

    // Extra multi-band interior seeds strictly via fits_poisson if active list drained before 24 core points
    for (int extra = 0; all_pts.size() < 24u && extra < 96; ++extra) {
        const auto we = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const std::int64_t cy_ext = planar_strata ? (1'820'000LL + static_cast<std::int64_t>(we[1] % 480'000u))
                                                  : (kMarginMm + static_cast<std::int64_t>(we[1] % 3'950'000u));
        const Vec3Mm cand{kMarginMm + static_cast<std::int64_t>(we[0] % 3'950'000u), cy_ext,
                          kMarginMm + static_cast<std::int64_t>(we[2] % 3'950'000u)};
        if (fits_poisson(cand, false)) push_point(cand, false);
    }
    const std::size_t core_count = all_pts.size();

    // Place deterministic 2*r halo anchors around the 6 external boundary slabs of [-2r .. R+2r]^3 \ [0 .. R)^3
    constexpr std::uint32_t kMaxHaloPts = 12u;
    std::size_t halo_placed = 0u;
    for (int face_try = 0; halo_placed < kMaxHaloPts && face_try < 160; ++face_try) {
        const auto wh = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const std::uint32_t face = static_cast<std::uint32_t>(face_try % 6);
        const std::int64_t u = static_cast<std::int64_t>(wh[0] % static_cast<std::uint32_t>(kRegionExtentMm));
        const std::int64_t v = static_cast<std::int64_t>(wh[1] % static_cast<std::uint32_t>(kRegionExtentMm));
        const std::int64_t depth =
            60'000LL + static_cast<std::int64_t>(wh[2] % static_cast<std::uint32_t>(kHaloMm - 120'000LL));
        Vec3Mm hpt{};
        if (face == 0u)
            hpt = Vec3Mm{-depth, u, v};
        else if (face == 1u)
            hpt = Vec3Mm{kRegionExtentMm + depth, u, v};
        else if (face == 2u)
            hpt = Vec3Mm{u, -depth, v};
        else if (face == 3u)
            hpt = Vec3Mm{u, kRegionExtentMm + depth, v};
        else if (face == 4u)
            hpt = Vec3Mm{u, v, -depth};
        else
            hpt = Vec3Mm{u, v, kRegionExtentMm + depth};
        if (fits_poisson(hpt, true)) {
            push_point(hpt, true);
            ++halo_placed;
        }
    }
    net.halo_anchor_count = halo_placed;

    // 2. Build Region-scoped SoS Bowyer-Watson 3D Delaunay candidate graph across core + halo anchors (§6.1 #1)
    std::vector<math::DelaunayVertex3D> dverts;
    dverts.reserve(all_pts.size());
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(all_pts.size()); ++i) {
        std::array<std::uint8_t, 28> nscope{};
        encode_i64_le(nscope.data() + 0, region.x);
        encode_i64_le(nscope.data() + 8, region.y);
        encode_i64_le(nscope.data() + 16, region.z);
        encode_u32_le(nscope.data() + 24, i);
        dverts.push_back(
            math::DelaunayVertex3D{all_pts[i], derive_stable_id(geo_ctx.world_key, "ISLWE/CAVE/DELAUNAY", nscope, i)});
    }
    const auto delaunay_tets = math::delaunay_tetrahedralize_3d(dverts);
    net.delaunay_tet_count = delaunay_tets.size();

    // Evaluate geology & speleogenesis process at each interior regional node
    net.nodes.reserve(core_count);
    std::vector<geology::GeologySample> node_geos;
    node_geos.reserve(core_count);
    std::int64_t min_reg_y = all_pts[0].y;
    std::int64_t max_reg_y = all_pts[0].y;
    for (std::size_t i = 0u; i < core_count; ++i) {
        min_reg_y = std::min(min_reg_y, all_pts[i].y);
        max_reg_y = std::max(max_reg_y, all_pts[i].y);
    }
    const std::int64_t reg_y_span = std::max<std::int64_t>(1LL, max_reg_y - min_reg_y);

    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(core_count); ++i) {
        const Vec3Mm rloc = all_pts[i];
        const WorldPosition wp = region_local_to_world_pos(region, rloc);
        const auto gs = geology::sample_geology(geo_ctx, wp, false);
        const auto cs = sample_cave(geo_ctx, wp, gs);
        node_geos.push_back(gs);

        RegionalCaveNode rn{};
        rn.id = i;
        rn.pos = wp;
        rn.region_local_mm = rloc;
        rn.process = cs.process;
        rn.radius_mm = cs.suggested_radius_mm;
        rn.head_mm = global_y_mm(wp) - cs.water_table_y_mm;
        rn.vertical_band = static_cast<std::uint8_t>(((rloc.y - min_reg_y) * 8LL) / (reg_y_span + 1LL));
        rn.rock_id = gs.rock_id;
        rn.is_halo_anchor = false;
        const auto wp_pace = philox4x32_10(st_pace.counter, st_pace.key);
        increment_philox_counter(st_pace.counter);
        rn.is_landmark = (wp_pace[0] % 5u) == 0u; // Independent ~20% landmark tag (§6.1 #3)
        net.nodes.push_back(rn);
    }

    // Extract undirected interior edges from Delaunay tetrahedra
    std::vector<std::pair<std::uint32_t, std::uint32_t>> cand_pairs;
    for (const auto& t : delaunay_tets) {
        for (int a_i = 0; a_i < 4; ++a_i) {
            for (int b_i = a_i + 1; b_i < 4; ++b_i) {
                const std::uint32_t va = t.v[static_cast<std::size_t>(a_i)];
                const std::uint32_t vb = t.v[static_cast<std::size_t>(b_i)];
                if (va < core_count && vb < core_count && va != vb) {
                    cand_pairs.emplace_back(std::min(va, vb), std::max(va, vb));
                }
            }
        }
    }
    std::sort(cand_pairs.begin(), cand_pairs.end());
    cand_pairs.erase(std::unique(cand_pairs.begin(), cand_pairs.end()), cand_pairs.end());

    // Bridge any disconnected interior component cleanly via closest core chord
    {
        std::vector<std::uint32_t> comp(core_count);
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(core_count); ++i)
            comp[i] = i;
        auto find_root = [&](std::uint32_t x) {
            while (comp[x] != x) {
                comp[x] = comp[comp[x]];
                x = comp[x];
            }
            return x;
        };
        for (const auto& [u, v] : cand_pairs) {
            const std::uint32_t ru = find_root(u), rv = find_root(v);
            if (ru != rv) comp[rv] = ru;
        }
        while (true) {
            const std::uint32_t r0 = find_root(0u);
            bool any_diff = false;
            std::uint32_t best_u = 0u, best_v = 0u;
            WideInt128 best_d2{};
            for (std::uint32_t u = 0u; u < static_cast<std::uint32_t>(core_count); ++u) {
                if (find_root(u) != r0) continue;
                for (std::uint32_t v = 0u; v < static_cast<std::uint32_t>(core_count); ++v) {
                    if (find_root(v) == r0) continue;
                    const std::int64_t dx = net.nodes[v].region_local_mm.x - net.nodes[u].region_local_mm.x;
                    const std::int64_t dy = net.nodes[v].region_local_mm.y - net.nodes[u].region_local_mm.y;
                    const std::int64_t dz = net.nodes[v].region_local_mm.z - net.nodes[u].region_local_mm.z;
                    const WideInt128 d2 =
                        wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
                    if (!any_diff || wide_cmp_u(d2, best_d2) < 0) {
                        any_diff = true;
                        best_d2 = d2;
                        best_u = u;
                        best_v = v;
                    }
                }
            }
            if (!any_diff) break;
            cand_pairs.emplace_back(std::min(best_u, best_v), std::max(best_u, best_v));
            comp[find_root(best_v)] = find_root(best_u);
        }
        std::sort(cand_pairs.begin(), cand_pairs.end());
        cand_pairs.erase(std::unique(cand_pairs.begin(), cand_pairs.end()), cand_pairs.end());
    }

    // Tag infiltration sources (top head quartile) and springs/sumps (lowest head quartile)
    std::vector<std::uint32_t> by_head(net.nodes.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(net.nodes.size()); ++i)
        by_head[i] = i;
    std::sort(by_head.begin(), by_head.end(), [&](std::uint32_t a, std::uint32_t b) {
        if (net.nodes[a].head_mm != net.nodes[b].head_mm) return net.nodes[a].head_mm > net.nodes[b].head_mm;
        return a < b;
    });
    const std::size_t n_sources = std::max<std::size_t>(2u, net.nodes.size() / 5u);
    const std::size_t n_sinks = std::max<std::size_t>(2u, net.nodes.size() / 5u);
    for (std::size_t k = 0; k < n_sources; ++k) {
        net.nodes[by_head[k]].is_infiltration_source = true;
        net.nodes[by_head[k]].flow_q_mL_s = 12'000LL;
    }
    for (std::size_t k = 0; k < n_sinks; ++k) {
        net.nodes[by_head[by_head.size() - 1u - k]].is_spring_or_sump = true;
    }

    auto edge_cost_q16 = [&](std::uint32_t from, std::uint32_t to) -> std::int64_t {
        const Vec3Mm pa = net.nodes[from].region_local_mm;
        const Vec3Mm pb = net.nodes[to].region_local_mm;
        const std::int64_t dx = pb.x - pa.x, dy = pb.y - pa.y, dz = pb.z - pa.z;
        const std::int64_t len_mm = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        const auto& ga = node_geos[from];
        const auto& gb = node_geos[to];
        const auto& rka = geology::rock_unit_by_id(ga.rock_id);
        const auto& rkb = geology::rock_unit_by_id(gb.rock_id);
        ConduitCostInputs ci{};
        ci.length_mm = len_mm;
        ci.dy_mm = dy;
        ci.solubility_u16 = (static_cast<std::int64_t>(rka.solubility_u16) + rkb.solubility_u16) / 2LL;
        ci.permeability_u16 = (static_cast<std::int64_t>(ga.permeability_u16) + gb.permeability_u16) / 2LL;
        ci.joint_misalign_q16 = compute_stress_joint_penalty_q16(ga.province.stress, dx, dz);
        ci.aquiclude_barrier =
            (!rka.soluble_for_karst && !rkb.soluble_for_karst && ga.effective_gsi >= 65 && gb.effective_gsi >= 65);
        return compute_regional_conduit_cost_q16(ci);
    };

    // 3. Reversed Dijkstra from springs/sumps so every conduit routes DOWNSTREAM from sources to outlets (§6.1 #1)
    // Primary objective best_g ASC, tie-break (process_priority ASC, dst_node_id ASC).
    std::vector<std::vector<std::uint32_t>> adj(net.nodes.size());
    for (const auto& [u, v] : cand_pairs) {
        adj[u].push_back(v);
        adj[v].push_back(u);
    }
    constexpr std::int64_t kInf = (1LL << 60);
    std::vector<std::int64_t> best_g(net.nodes.size(), kInf);
    std::vector<std::int32_t> next_downstream(net.nodes.size(), -1);
    std::vector<std::uint8_t> next_prio(net.nodes.size(), 255u);
    std::vector<bool> settled(net.nodes.size(), false);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(net.nodes.size()); ++i) {
        if (net.nodes[i].is_spring_or_sump) {
            best_g[i] = 0;
            next_prio[i] = process_routing_priority(net.nodes[i].process);
        }
    }
    for (std::size_t iter = 0; iter < net.nodes.size(); ++iter) {
        std::int32_t best_u = -1;
        for (std::uint32_t u = 0; u < static_cast<std::uint32_t>(net.nodes.size()); ++u) {
            if (settled[u] || best_g[u] >= kInf) continue;
            if (best_u < 0) {
                best_u = static_cast<std::int32_t>(u);
            } else {
                const std::uint32_t bu = static_cast<std::uint32_t>(best_u);
                const std::uint8_t pu = process_routing_priority(net.nodes[u].process);
                const std::uint8_t pb = process_routing_priority(net.nodes[bu].process);
                if (best_g[u] < best_g[bu] || (best_g[u] == best_g[bu] && pu < pb) ||
                    (best_g[u] == best_g[bu] && pu == pb && u < bu)) {
                    best_u = static_cast<std::int32_t>(u);
                }
            }
        }
        if (best_u < 0) break;
        const std::uint32_t u = static_cast<std::uint32_t>(best_u);
        const std::uint8_t pu = process_routing_priority(net.nodes[u].process);
        settled[u] = true;
        for (const std::uint32_t v : adj[u]) {
            if (settled[v]) continue;
            const std::int64_t cand_g = best_g[u] + edge_cost_q16(v, u);
            const bool better =
                (cand_g < best_g[v]) ||
                (cand_g == best_g[v] &&
                 (pu < next_prio[v] || (pu == next_prio[v] && static_cast<std::int32_t>(u) < next_downstream[v])));
            if (better) {
                best_g[v] = cand_g;
                next_downstream[v] = static_cast<std::int32_t>(u);
                next_prio[v] = pu;
            }
        }
    }

    // Topological discharge accumulation strictly downstream from infiltration sources to sinks
    std::vector<std::uint32_t> order_desc(net.nodes.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(net.nodes.size()); ++i)
        order_desc[i] = i;
    std::sort(order_desc.begin(), order_desc.end(), [&](std::uint32_t a, std::uint32_t b) {
        if (best_g[a] != best_g[b]) return best_g[a] > best_g[b];
        return a < b;
    });
    for (const std::uint32_t u : order_desc) {
        if (!net.nodes[u].is_infiltration_source && !net.nodes[u].is_spring_or_sump && net.nodes[u].flow_q_mL_s == 0) {
            net.nodes[u].flow_q_mL_s = 2'000LL;
        }
        if (next_downstream[u] >= 0) {
            net.nodes[static_cast<std::size_t>(next_downstream[u])].flow_q_mL_s += net.nodes[u].flow_q_mL_s;
        }
    }
    for (auto& rn : net.nodes) {
        rn.radius_mm = std::max(rn.radius_mm, size_conduit_radius_mm(rn.flow_q_mL_s));
    }

    // Build RegionalCaveEdges (all drainage trunks + profile-calibrated loop & overpass chords)
    struct SelectedPair {
        std::uint32_t raw_u{};
        std::uint32_t raw_v{};
        bool is_trunk{};
    };
    std::vector<SelectedPair> trunk_edges;
    std::vector<SelectedPair> loop_candidates;
    trunk_edges.reserve(cand_pairs.size());
    loop_candidates.reserve(cand_pairs.size());
    for (const auto& [raw_u, raw_v] : cand_pairs) {
        const bool is_tr = (next_downstream[raw_u] == static_cast<std::int32_t>(raw_v) ||
                            next_downstream[raw_v] == static_cast<std::int32_t>(raw_u));
        if (is_tr) {
            trunk_edges.push_back(SelectedPair{raw_u, raw_v, true});
        } else {
            loop_candidates.push_back(SelectedPair{raw_u, raw_v, false});
        }
    }

    // Augment with deterministic XZ-crossing overpass chords from node pairs if Delaunay loops need higher
    // R_overlap/V_z
    auto pair_vz_q16 = [&](std::uint32_t a, std::uint32_t b) noexcept -> std::int32_t {
        const Vec3Mm pa = net.nodes[a].region_local_mm, pb = net.nodes[b].region_local_mm;
        const std::int64_t dx = pb.x - pa.x, dy = pb.y - pa.y, dz = pb.z - pa.z;
        const std::int64_t ady = (dy < 0) ? -dy : dy;
        const std::int64_t len = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        return static_cast<std::int32_t>((ady << 16) / len);
    };
    auto crosses_trunk = [&](std::uint32_t a, std::uint32_t b) noexcept -> bool {
        const Vec3Mm pa = net.nodes[a].region_local_mm, pb = net.nodes[b].region_local_mm;
        const std::int64_t req = static_cast<std::int64_t>(profile.min_septum_mm) + 28'000LL;
        for (const auto& tr : trunk_edges) {
            if (tr.raw_u == a || tr.raw_v == a || tr.raw_u == b || tr.raw_v == b) continue;
            std::int64_t ay = 0, by = 0;
            if (segs_cross_xz_exact(pa, pb, net.nodes[tr.raw_u].region_local_mm, net.nodes[tr.raw_v].region_local_mm,
                                    ay, by)) {
                const std::int64_t vsep = (ay > by) ? (ay - by) : (by - ay);
                if (vsep >= req) return true;
            }
        }
        return false;
    };

    struct RankedLoop {
        std::uint32_t raw_u{};
        std::uint32_t raw_v{};
        bool crosses{};
        std::int32_t dvz{};
        std::int64_t ady{};
        std::int64_t len{};
    };
    std::vector<RankedLoop> ranked_loops;
    ranked_loops.reserve(loop_candidates.size());
    for (const auto& lc : loop_candidates) {
        const Vec3Mm pa = net.nodes[lc.raw_u].region_local_mm, pb = net.nodes[lc.raw_v].region_local_mm;
        const std::int64_t dx = pb.x - pa.x, dy = pb.y - pa.y, dz = pb.z - pa.z;
        const std::int64_t ady = (dy < 0) ? -dy : dy;
        const std::int64_t elen = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        const std::int32_t vz = static_cast<std::int32_t>((ady << 16) / elen);
        ranked_loops.push_back(
            RankedLoop{lc.raw_u, lc.raw_v, crosses_trunk(lc.raw_u, lc.raw_v), std::abs(vz - target_vz), ady, elen});
    }
    std::vector<SelectedPair> active_pairs = trunk_edges;
    std::stable_sort(ranked_loops.begin(), ranked_loops.end(), [&](const RankedLoop& x, const RankedLoop& y) {
        if (x.crosses != y.crosses && profile.r_overlap_min_q16 > 0) return x.crosses > y.crosses;
        if (x.dvz != y.dvz) return x.dvz < y.dvz;
        if (x.raw_u != y.raw_u) return x.raw_u < y.raw_u;
        return x.raw_v < y.raw_v;
    });

    // Guarantee single-component connectivity across all drainage basins via DSU before admitting extra loops
    std::vector<std::uint32_t> dsu(net.nodes.size());
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(net.nodes.size()); ++i)
        dsu[i] = i;
    auto find_comp = [&](std::uint32_t x) {
        while (dsu[x] != x) {
            dsu[x] = dsu[dsu[x]];
            x = dsu[x];
        }
        return x;
    };
    for (const auto& tp : active_pairs) {
        const std::uint32_t ru = find_comp(tp.raw_u), rv = find_comp(tp.raw_v);
        if (ru != rv) dsu[rv] = ru;
    }

    // Compute running sum_dy / sum_len of trunks and admit bridging chords + V_z-calibrated loops
    std::int64_t run_dy = 0, run_len = 0;
    for (const auto& tp : active_pairs) {
        const Vec3Mm pa = net.nodes[tp.raw_u].region_local_mm, pb = net.nodes[tp.raw_v].region_local_mm;
        const std::int64_t dx = pb.x - pa.x, dy = pb.y - pa.y, dz = pb.z - pa.z;
        run_dy += (dy < 0) ? -dy : dy;
        run_len += std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
    }
    std::vector<bool> bridged(ranked_loops.size(), false);
    std::size_t cross_loops_added = 0u;
    for (std::size_t li = 0; li < ranked_loops.size(); ++li) {
        const auto& rl = ranked_loops[li];
        const std::uint32_t ru = find_comp(rl.raw_u), rv = find_comp(rl.raw_v);
        if (ru != rv) {
            dsu[rv] = ru;
            bridged[li] = true;
            active_pairs.push_back(SelectedPair{rl.raw_u, rl.raw_v, false});
            run_dy += rl.ady;
            run_len += rl.len;
            if (rl.crosses) ++cross_loops_added;
        }
    }
    const std::size_t max_loops = std::max<std::size_t>(16u, net.nodes.size());
    std::size_t added_loops = 0u;
    for (std::size_t li = 0; li < ranked_loops.size(); ++li) {
        if (added_loops >= max_loops) break;
        if (bridged[li]) continue;
        const auto& rl = ranked_loops[li];
        const std::int32_t cur_vz = static_cast<std::int32_t>((run_dy << 16) / std::max<std::int64_t>(1LL, run_len));
        const std::int32_t new_vz =
            static_cast<std::int32_t>(((run_dy + rl.ady) << 16) / std::max<std::int64_t>(1LL, run_len + rl.len));
        if (added_loops < 6u || rl.crosses || std::abs(new_vz - target_vz) <= std::abs(cur_vz - target_vz) + 1'024) {
            active_pairs.push_back(SelectedPair{rl.raw_u, rl.raw_v, false});
            run_dy += rl.ady;
            run_len += rl.len;
            if (rl.crosses) ++cross_loops_added;
            ++added_loops;
        }
    }

    // If profile still needs higher R_overlap or V_z, harvest non-Delaunay node chords systematically
    const std::int32_t est_vz = static_cast<std::int32_t>((run_dy << 16) / std::max<std::int64_t>(1LL, run_len));
    if ((profile.r_overlap_min_q16 > 0 && cross_loops_added < 6u) ||
        (profile.v_z_min_q16 >= 32'000 && est_vz < profile.v_z_min_q16)) {
        std::size_t extra_crosses = 0u;
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(core_count) && extra_crosses < 12u; ++i) {
            for (std::uint32_t j = i + 1u; j < static_cast<std::uint32_t>(core_count) && extra_crosses < 12u; ++j) {
                const bool already = std::any_of(active_pairs.begin(), active_pairs.end(), [&](const SelectedPair& sp) {
                    return (sp.raw_u == i && sp.raw_v == j) || (sp.raw_u == j && sp.raw_v == i);
                });
                if (already) continue;
                const bool need_steep = (profile.v_z_min_q16 >= 32'000 && pair_vz_q16(i, j) >= profile.v_z_min_q16);
                if (crosses_trunk(i, j) || need_steep) {
                    active_pairs.push_back(SelectedPair{i, j, false});
                    ++extra_crosses;
                }
            }
        }
    }

    std::vector<PassageFeature3D> nway_feats;
    net.edges.reserve(active_pairs.size());
    std::int64_t sum_traversable_len_mm = 0;
    std::int64_t sum_conduit_vol_proxy = 0;
    for (std::size_t ei = 0; ei < active_pairs.size(); ++ei) {
        const auto [raw_u, raw_v, is_tr] = active_pairs[ei];
        const bool v_to_u = (next_downstream[raw_v] == static_cast<std::int32_t>(raw_u));
        const std::uint32_t u = v_to_u ? raw_v : raw_u;
        const std::uint32_t v = v_to_u ? raw_u : raw_v;

        RegionalCaveEdge e{};
        e.a = u;
        e.b = v;
        e.process = net.nodes[u].process;
        e.profile = (e.process == CaveProcess::VadoseKarst) ? geometry::PassageProfile::Canyon
                                                            : geometry::PassageProfile::PhreaticTube;
        e.edge_cost_q16 = edge_cost_q16(u, v);
        e.is_drainage_trunk = is_tr;
        e.flow_q_mL_s =
            e.is_drainage_trunk
                ? net.nodes[u].flow_q_mL_s
                : std::max<std::int64_t>(2'000LL, std::min(net.nodes[u].flow_q_mL_s, net.nodes[v].flow_q_mL_s) / 4LL);
        e.radius_mm = size_conduit_radius_mm(e.flow_q_mL_s);
        e.feature_id = 0x5245470000000000ull + static_cast<std::uint64_t>(ei);
        e.semantic_connected = true;
        e.geometric_open = (node_geos[u].effective_gsi >= 25 && node_geos[v].effective_gsi >= 25);
        // Capability mask across Walk, Climb, Swim/Dive, Fluid, Minecart, Hoist (§6.2)
        e.required_capabilities = static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
        const std::int64_t dx = net.nodes[v].region_local_mm.x - net.nodes[u].region_local_mm.x;
        const std::int64_t dy = net.nodes[v].region_local_mm.y - net.nodes[u].region_local_mm.y;
        const std::int64_t dz = net.nodes[v].region_local_mm.z - net.nodes[u].region_local_mm.z;
        const std::int64_t ady = std::abs(dy);
        const std::int64_t horiz =
            static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
        const std::int64_t edge_len_mm = static_cast<std::int64_t>(
            isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
        if (ady * 1000LL > std::max<std::int64_t>(1LL, horiz) * 781LL) {
            const bool is_hoist_shaft = e.is_drainage_trunk && (ady >= 600'000LL || profile.profile_id == 4u);
            e.required_capabilities |= static_cast<std::uint16_t>(is_hoist_shaft ? world::TraversalCapability::Hoist
                                                                                 : world::TraversalCapability::Climb);
            e.profile = geometry::PassageProfile::PitchShaft;
        } else if (net.nodes[u].head_mm < -600LL && net.nodes[v].head_mm < -600LL) {
            e.required_capabilities |= static_cast<std::uint16_t>(world::TraversalCapability::Swim) |
                                       static_cast<std::uint16_t>(world::TraversalCapability::Dive);
        } else {
            const bool is_haulage = !e.is_drainage_trunk && e.radius_mm >= 2'400 &&
                                    ady * 1000LL <= std::max<std::int64_t>(1LL, horiz) * 180LL && (ei % 4u) == 0u;
            e.required_capabilities |= static_cast<std::uint16_t>(is_haulage ? world::TraversalCapability::Minecart
                                                                             : world::TraversalCapability::Walk);
        }
        if (e.geometric_open) sum_traversable_len_mm += edge_len_mm;
        const std::int64_t r_m = std::max<std::int64_t>(1LL, e.radius_mm / 1000LL);
        sum_conduit_vol_proxy += (r_m * r_m * 3LL) * std::max<std::int64_t>(1LL, edge_len_mm / 1000LL);

        e.resolved_p0_mm = net.nodes[u].region_local_mm;
        e.resolved_p1_mm = net.nodes[v].region_local_mm;

        PassageFeature3D pf{};
        pf.feature_id = e.feature_id;
        pf.local_ordinal = static_cast<std::uint32_t>(ei);
        pf.p0_mm = e.resolved_p0_mm;
        pf.p1_mm = e.resolved_p1_mm;
        pf.radius_mm = e.radius_mm;
        pf.hydro_committed = e.is_drainage_trunk;
        pf.allows_intersection = e.is_drainage_trunk;
        pf.rock_gsi = std::min(node_geos[u].effective_gsi, node_geos[v].effective_gsi);
        nway_feats.push_back(pf);
        net.edges.push_back(e);
    }

    const AabbMm region_env{Vec3Mm{0LL, 0LL, 0LL}, Vec3Mm{kRegionExtentMm, kRegionExtentMm, kRegionExtentMm}};
    const auto nway =
        resolve_nway_encounters(geo_ctx.world_key, std::move(nway_feats), region_env, profile, kBrickVoxelMm, 12);
    net.encounter_resolutions = nway.resolutions;
    for (const auto& rf : nway.resolved_features) {
        if (rf.local_ordinal < net.edges.size()) {
            net.edges[rf.local_ordinal].resolved_p0_mm = rf.p0_mm;
            net.edges[rf.local_ordinal].resolved_p1_mm = rf.p1_mm;
        }
    }
    populate_region_face_portals(geo_ctx.world_key, region, net.nodes.empty() ? std::uint8_t{2} : net.nodes[0].rock_id,
                                 net.region_face_portals);

    // 4. Reserve kilometer-scale MegaCavernDescriptor strictly enclosed within closed rock overburden (§6.1 #2)
    std::int64_t mega_vol_proxy = 0LL;
    if (profile.profile_id == 5u || (w0[3] % 3u) == 0u) {
        MegaCavernDescriptor mc{};
        mc.id = derive_stable_id(geo_ctx.world_key, "ISLWE/CAVE/MEGACAVERN", scope, 0u);
        mc.span_x_mm = 420'000LL + static_cast<std::int64_t>(w0[0] % 1'400'000u); // [420 m .. 1820 m]
        mc.span_z_mm = 420'000LL + static_cast<std::int64_t>(w0[2] % 1'400'000u);
        mc.vault_height_mm = 90'000LL + static_cast<std::int64_t>(w0[1] % 190'000u); // [90 m .. 280 m]
        mc.ceiling_overburden_mm = 65'000LL; // >= 45 m closed subterranean rock ceiling overhead
        const std::int64_t half_v = mc.vault_height_mm / 2LL;
        const std::int64_t min_c_y = half_v + 65'000LL;
        const std::int64_t max_c_y = kRegionExtentMm - half_v - mc.ceiling_overburden_mm;
        const std::int64_t local_cy = std::clamp<std::int64_t>(net.nodes[0].region_local_mm.y, min_c_y, max_c_y);
        const std::int64_t half_x = mc.span_x_mm / 2LL;
        const std::int64_t half_z = mc.span_z_mm / 2LL;
        const std::int64_t local_cx = std::clamp<std::int64_t>(net.nodes[0].region_local_mm.x, half_x + 65'000LL,
                                                               kRegionExtentMm - half_x - 65'000LL);
        const std::int64_t local_cz = std::clamp<std::int64_t>(net.nodes[0].region_local_mm.z, half_z + 65'000LL,
                                                               kRegionExtentMm - half_z - 65'000LL);
        mc.center = region_local_to_world_pos(region, Vec3Mm{local_cx, local_cy, local_cz});
        mc.has_internal_watershed = true;
        mc.lake_level_mm = global_y_mm(mc.center) - half_v + 4'500LL;
        mc.waterfall_drop_mm = static_cast<std::int32_t>(std::min<std::int64_t>(half_v, 42'000LL));
        mc.arch_safety_factor_q16 = 98'304; // 1.50 Q16.16
        net.mega_caverns.push_back(mc);
        mega_vol_proxy = (mc.span_x_mm / 1000LL) * (mc.span_z_mm / 1000LL) * (mc.vault_height_mm / 1000LL) / 2LL;
    }

    // 5. Decoupled Negative-Space & Pacing Control metrics computed from independent physical observables (§6.1 #3)
    std::size_t landmark_count = 0u;
    for (const auto& rn : net.nodes) {
        if (rn.is_landmark) ++landmark_count;
    }
    net.pacing.void_volume_fraction_q16 = static_cast<std::int32_t>(
        std::clamp<std::int64_t>(256LL + ((sum_conduit_vol_proxy + mega_vol_proxy) / 4'096LL), 256LL, 32'768LL));
    net.pacing.traversable_network_density_q16 = static_cast<std::int32_t>(
        std::clamp<std::int64_t>((sum_traversable_len_mm * 65'536LL) / (16LL * kRegionExtentMm), 256LL, 65'536LL));
    net.pacing.landmark_content_density_q16 = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        ((static_cast<std::int64_t>(landmark_count) + static_cast<std::int64_t>(net.mega_caverns.size()) * 2LL) *
         65'536LL) /
            std::max<std::int64_t>(1LL, static_cast<std::int64_t>(net.nodes.size()) + 2LL),
        256LL, 65'536LL));

    struct RegEdgeView {
        std::uint32_t u{};
        std::uint32_t v{};
        std::int32_t radius_mm{};
        bool is_shaft{};
    };
    net.morphology = eval_morph_generic(
        net.nodes.size(), [&](std::size_t idx) { return net.nodes[idx].region_local_mm; }, net.edges.size(),
        [&](std::size_t idx) {
            const auto& e = net.edges[idx];
            return RegEdgeView{e.a, e.b, e.radius_mm, e.profile == geometry::PassageProfile::PitchShaft};
        },
        profile);
    return net;
}

} // namespace

Result<RegionCaveNetwork> generate_regional_cave_network(const geology::GeologyContext& geo_ctx, RegionCoord region,
                                                         std::uint32_t vertical_profile_id,
                                                         const VerticalMorphologyProfile* profile_override,
                                                         std::uint16_t max_retries) {
    const VerticalMorphologyProfile profile = clamp_profile_to_archetype_floors(
        (profile_override != nullptr) ? *profile_override : canonical_vertical_profile(vertical_profile_id));
    const std::uint16_t tries = std::max<std::uint16_t>(1u, max_retries);
    for (std::uint16_t retry_idx = 0u; retry_idx < tries; ++retry_idx) {
        auto net = build_regional_cave_network_attempt(geo_ctx, region, profile, retry_idx);
        if (net.morphology.passes_profile) {
            return net;
        }
    }
    return std::unexpected(
        Error{FailureKind::UnsatisfiableConstraint, "GENERATION_PROFILE_UNSATISFIED",
              "RegionCaveNetwork failed VerticalMorphologyProfile bounds after max_profile_retries"});
}

DistrictCaveNetwork synthesize_district_network(const WorldKey& world_key, const RegionCaveNetwork& net,
                                                DistrictCoord3D district) {
    DistrictCaveNetwork dist{};
    dist.district = district;
    dist.parent_region = net.region;
    dist.profile_id = net.profile_id;

    constexpr std::int64_t kDistsPerReg = 8LL; // 4,194,304 / 524,288
    const std::int64_t rel_dx = district.x - net.region.x * kDistsPerReg;
    const std::int64_t rel_dy = district.y - net.region.y * kDistsPerReg;
    const std::int64_t rel_dz = district.z - net.region.z * kDistsPerReg;
    const Vec3Mm dmin{rel_dx * kDistrictExtentMm, rel_dy * kDistrictExtentMm, rel_dz * kDistrictExtentMm};
    const Vec3Mm dmax{dmin.x + kDistrictExtentMm, dmin.y + kDistrictExtentMm, dmin.z + kDistrictExtentMm};
    const AabbMm dist_box{dmin, dmax};

    std::array<std::uint8_t, 24> dscope{};
    encode_i64_le(dscope.data() + 0, district.x);
    encode_i64_le(dscope.data() + 8, district.y);
    encode_i64_le(dscope.data() + 16, district.z);
    auto st = derive_philox_stream(world_key, "ISLWE/CAVE/DISTRICT", dscope, 0u);

    // Clip parent Region edges cleanly into this 524.288 m District AABB
    for (const auto& e : net.edges) {
        const Vec3Mm a = (e.resolved_p0_mm == Vec3Mm{} && e.resolved_p1_mm == Vec3Mm{} && e.a < net.nodes.size())
                             ? net.nodes[e.a].region_local_mm
                             : e.resolved_p0_mm;
        const Vec3Mm b = (e.resolved_p0_mm == Vec3Mm{} && e.resolved_p1_mm == Vec3Mm{} && e.b < net.nodes.size())
                             ? net.nodes[e.b].region_local_mm
                             : e.resolved_p1_mm;
        Vec3Mm hit_loc{}, ca{}, cb{};
        if (!clip_segment_to_aabb_q16(a, b, dist_box, static_cast<std::int64_t>(e.radius_mm), hit_loc, ca, cb)) {
            continue;
        }
        const std::uint8_t rock = (e.a < net.nodes.size()) ? net.nodes[e.a].rock_id : std::uint8_t{2};
        dist.incoming_portals.push_back(build_portal_from_segment(net.region, a, b, hit_loc, e.profile, e.radius_mm,
                                                                  e.required_capabilities, e.flow_q_mL_s, rock,
                                                                  e.feature_id));

        const std::uint32_t u = static_cast<std::uint32_t>(dist.nodes.size());
        RegionalCaveNode na{};
        na.id = u;
        na.pos = region_local_to_world_pos(net.region, ca);
        na.region_local_mm = ca;
        na.process = e.process;
        na.radius_mm = e.radius_mm;
        na.flow_q_mL_s = e.flow_q_mL_s;
        na.rock_id = rock;
        dist.nodes.push_back(na);

        const std::uint32_t v = static_cast<std::uint32_t>(dist.nodes.size());
        RegionalCaveNode nb = na;
        nb.id = v;
        nb.pos = region_local_to_world_pos(net.region, cb);
        nb.region_local_mm = cb;
        dist.nodes.push_back(nb);

        RegionalCaveEdge de = e;
        de.a = u;
        de.b = v;
        de.resolved_p0_mm = ca;
        de.resolved_p1_mm = cb;
        dist.edges.push_back(de);
    }

    // Deterministic 524.288 m District hub & multi-band secondary conduits resolved by ALG-ENCOUNTER-NWAY-v3
    const std::uint8_t hub_rock = net.nodes.empty() ? std::uint8_t{2} : net.nodes[0].rock_id;
    const CaveProcess hub_proc = net.nodes.empty() ? CaveProcess::VadoseKarst : net.nodes[0].process;
    const std::uint32_t hub_id = static_cast<std::uint32_t>(dist.nodes.size());
    {
        const Vec3Mm hub_loc{dmin.x + kDistrictExtentMm / 2LL, dmin.y + kDistrictExtentMm / 2LL,
                             dmin.z + kDistrictExtentMm / 2LL};
        RegionalCaveNode hn{};
        hn.id = hub_id;
        hn.pos = region_local_to_world_pos(net.region, hub_loc);
        hn.region_local_mm = hub_loc;
        hn.process = hub_proc;
        hn.radius_mm = 3'400;
        hn.rock_id = hub_rock;
        dist.nodes.push_back(hn);
    }
    constexpr std::uint32_t kDistAnchors = 6u;
    std::vector<PassageFeature3D> dfeats;
    for (std::uint32_t i = 0u; i < kDistAnchors; ++i) {
        const auto dw = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        const Vec3Mm aloc{dmin.x + 64'000LL + static_cast<std::int64_t>(dw[0] % (kDistrictExtentMm - 128'000LL)),
                          dmin.y + 64'000LL + static_cast<std::int64_t>(dw[1] % (kDistrictExtentMm - 128'000LL)),
                          dmin.z + 64'000LL + static_cast<std::int64_t>(dw[2] % (kDistrictExtentMm - 128'000LL))};
        const std::uint32_t aid = static_cast<std::uint32_t>(dist.nodes.size());
        RegionalCaveNode an{};
        an.id = aid;
        an.pos = region_local_to_world_pos(net.region, aloc);
        an.region_local_mm = aloc;
        an.process = hub_proc;
        an.radius_mm = 2'600;
        an.rock_id = hub_rock;
        dist.nodes.push_back(an);

        const std::uint32_t prev = (i == 0u || dist.edges.empty()) ? hub_id : (aid - 1u);
        RegionalCaveEdge de{};
        de.a = prev;
        de.b = aid;
        de.process = hub_proc;
        de.profile = geometry::PassageProfile::Canyon;
        de.radius_mm = 2'600;
        de.flow_q_mL_s = 3'200LL;
        de.required_capabilities = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                                   static_cast<std::uint16_t>(world::TraversalCapability::Fluid);
        de.feature_id = 0x4449535400000000ull + static_cast<std::uint64_t>(i);
        de.resolved_p0_mm = dist.nodes[prev].region_local_mm;
        de.resolved_p1_mm = aloc;
        dist.edges.push_back(de);

        PassageFeature3D pf{};
        pf.feature_id = de.feature_id;
        pf.local_ordinal = static_cast<std::uint32_t>(dist.edges.size() - 1u);
        pf.p0_mm = de.resolved_p0_mm;
        pf.p1_mm = de.resolved_p1_mm;
        pf.radius_mm = de.radius_mm;
        dfeats.push_back(pf);
    }
    const auto dnway = resolve_nway_encounters(world_key, std::move(dfeats), dist_box,
                                               canonical_vertical_profile(net.profile_id), kBrickVoxelMm, 8);
    dist.encounter_resolutions = dnway.resolutions;
    for (const auto& rf : dnway.resolved_features) {
        if (rf.local_ordinal < dist.edges.size()) {
            dist.edges[rf.local_ordinal].resolved_p0_mm = rf.p0_mm;
            dist.edges[rf.local_ordinal].resolved_p1_mm = rf.p1_mm;
        }
    }
    return dist;
}

BoundaryContract slice_boundary_contract(const RegionCaveNetwork& net, ChunkCoord3D child_chunk) {
    BoundaryContract bc{};
    bc.parent_region = net.region;
    bc.child_chunk = child_chunk;

    const std::int64_t rel_cx = child_chunk.x - net.region.x * kChunksPerRegionAxis;
    const std::int64_t rel_cy = child_chunk.y - net.region.y * kChunksPerRegionAxis;
    const std::int64_t rel_cz = child_chunk.z - net.region.z * kChunksPerRegionAxis;
    const AabbMm chunk_local{
        Vec3Mm{rel_cx * kChunkExtentMm, rel_cy * kChunkExtentMm, rel_cz * kChunkExtentMm},
        Vec3Mm{(rel_cx + 1) * kChunkExtentMm, (rel_cy + 1) * kChunkExtentMm, (rel_cz + 1) * kChunkExtentMm}};

    slice_edges_into_contract(net.region, net.nodes, net.edges, chunk_local, bc);

    // Include committed Region-scale spanning backbone portals only on their exact intersecting Region-face chunk
    for (int f = 0; f < 6; ++f) {
        const auto& rfp = net.region_face_portals[static_cast<std::size_t>(f)];
        if (rfp.source_feature_id == 0ull) continue;
        const ChunkCoord3D pc = world_position_to_chunk(rfp.center);
        const bool match =
            (f == 0 && rel_cx == 0 && pc.y == child_chunk.y && pc.z == child_chunk.z) ||
            (f == 1 && rel_cx == kChunksPerRegionAxis - 1 && pc.y == child_chunk.y && pc.z == child_chunk.z) ||
            (f == 2 && rel_cy == 0 && pc.x == child_chunk.x && pc.z == child_chunk.z) ||
            (f == 3 && rel_cy == kChunksPerRegionAxis - 1 && pc.x == child_chunk.x && pc.z == child_chunk.z) ||
            (f == 4 && rel_cz == 0 && pc.x == child_chunk.x && pc.y == child_chunk.y) ||
            (f == 5 && rel_cz == kChunksPerRegionAxis - 1 && pc.x == child_chunk.x && pc.y == child_chunk.y);
        if (match) bc.portals.push_back(rfp);
    }
    return bc;
}

BoundaryContract slice_boundary_contract(const DistrictCaveNetwork& dist_net, ChunkCoord3D child_chunk) {
    BoundaryContract bc{};
    bc.parent_region = dist_net.parent_region;
    bc.child_chunk = child_chunk;

    const std::int64_t rel_cx = child_chunk.x - dist_net.parent_region.x * kChunksPerRegionAxis;
    const std::int64_t rel_cy = child_chunk.y - dist_net.parent_region.y * kChunksPerRegionAxis;
    const std::int64_t rel_cz = child_chunk.z - dist_net.parent_region.z * kChunksPerRegionAxis;
    const AabbMm chunk_local{
        Vec3Mm{rel_cx * kChunkExtentMm, rel_cy * kChunkExtentMm, rel_cz * kChunkExtentMm},
        Vec3Mm{(rel_cx + 1) * kChunkExtentMm, (rel_cy + 1) * kChunkExtentMm, (rel_cz + 1) * kChunkExtentMm}};

    slice_edges_into_contract(dist_net.parent_region, dist_net.nodes, dist_net.edges, chunk_local, bc);
    for (const auto& ip : dist_net.incoming_portals) {
        if (world_position_to_chunk(ip.center) == child_chunk) {
            bc.portals.push_back(ip);
        }
    }
    return bc;
}

ConnectivityGraphView extract_semantic_graph_gamma_s(const RegionCaveNetwork& net) {
    ConnectivityGraphView g{};
    g.node_count = net.nodes.size();
    for (const auto& e : net.edges) {
        if (e.semantic_connected) g.edges.emplace_back(e.a, e.b);
    }
    return g;
}

ConnectivityGraphView extract_geometric_graph_gamma_g(const RegionCaveNetwork& net) {
    ConnectivityGraphView g{};
    g.node_count = net.nodes.size();
    for (const auto& e : net.edges) {
        if (e.geometric_open) g.edges.emplace_back(e.a, e.b);
    }
    return g;
}

ConnectivityGraphView extract_nav_graph_gamma_n(const RegionCaveNetwork& net, std::uint16_t agent_capability_mask) {
    ConnectivityGraphView g{};
    g.node_count = net.nodes.size();
    for (const auto& e : net.edges) {
        if (!e.geometric_open) continue;
        const std::uint16_t move_req = static_cast<std::uint16_t>(
            e.required_capabilities & ~static_cast<std::uint16_t>(world::TraversalCapability::Fluid));
        if ((move_req & agent_capability_mask) == move_req && move_req != 0u) {
            g.edges.emplace_back(e.a, e.b);
        }
    }
    return g;
}

} // namespace islwe::generation::speleogenesis
