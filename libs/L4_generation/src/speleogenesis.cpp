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

inline Vec3Mm local_in_macro(const WorldPosition& pos) noexcept {
    return Vec3Mm{static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x,
                  static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y,
                  static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z};
}

} // namespace

std::int64_t sample_water_table_y_mm(const geology::GeologyContext& ctx, const WorldPosition& pos) noexcept {
    const Vec3Mm loc = local_in_macro(pos);
    // Smooth regional piezometric head surface W(x, z) centered near -185 m (boundary of Regime 0/1)
    const std::int64_t n1 = math::fbm_gradient_noise3(ctx.world_key, 0xA901u, Vec3Mm{loc.x, 0, loc.z}, 524'288LL, 3);
    const std::int64_t n2 = math::grad_noise3_q16(ctx.world_key, 0xA902u, Vec3Mm{loc.x, 0, loc.z}, 131'072LL).value_q16;
    return -185'000LL + math::mul_q16(n1, 120'000LL) + math::mul_q16(n2, 24'000LL);
}

CaveSample sample_cave(const geology::GeologyContext& ctx, const WorldPosition& pos,
                       const geology::GeologySample& geo) noexcept {
    CaveSample out{};
    const std::int64_t y_mm = global_y_mm(pos);
    out.water_table_y_mm = sample_water_table_y_mm(ctx, pos);
    out.dy_water_mm = y_mm - out.water_table_y_mm;
    const auto& rock = geology::rock_unit_by_id(geo.rock_id);

    // Causal precedence dispatch (§6.1, AP3-B7, AP3-D4):
    // 1) EvaporiteGeode -> 2) LavaTube -> 3) HypogeneSulfuric -> 4) TalusCollapse ->
    // 5) TectonicFissure -> 6) Soluble Karst (Vadose / Keyhole / Phreatic) -> 7) Intact host
    // (causal_cave_present=false)
    const std::int64_t karst_scale_q16 = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(ctx.karst_solubility_scale_u16) * 2LL, 45'875LL, 85'196LL); // 0.70..1.30x
    if (rock.id == 9 && geo.intrusion.thermal_plume_mK > 2000) {
        out.process = CaveProcess::EvaporiteGeode;
        out.profile = geometry::PassageProfile::PhreaticTube;
        out.component_id = "ALG-CAVE-SELENITE-v2";
        out.suggested_radius_mm = 7800;
        out.is_megachamber = true;
    } else if (rock.lava_tube_host) {
        out.process = CaveProcess::LavaTube;
        out.profile = geometry::PassageProfile::LavaTube;
        out.component_id = "ALG-CAVE-LAVA-TUBE-v2";
        out.suggested_radius_mm = 4200;
    } else if (out.dy_water_mm < -12'000LL && geo.h2s_upwelling) {
        out.process = CaveProcess::HypogeneSulfuric;
        out.profile = geometry::PassageProfile::MegaChamber;
        out.component_id = "ALG-CAVE-HYPOGENE-v2";
        out.suggested_radius_mm = 16'000; // Up to 64 m span cupola megachambers (§6.1)
        out.is_megachamber = true;
    } else if (rock.soluble_for_karst) {
        // §6.1 strict precedence: EvaporiteGeode > LavaTube > HypogeneSulfuric > soluble karst > TalusCollapse >
        // TectonicFissure
        if (out.dy_water_mm > 4'000LL) {
            out.process = CaveProcess::VadoseKarst;
            out.profile = geometry::PassageProfile::Canyon;
            out.component_id = "ALG-CAVE-VADOSE-v2";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3400LL, karst_scale_q16));
        } else if (out.dy_water_mm >= -4'000LL) {
            out.process = CaveProcess::EpiphreaticKeyhole;
            out.profile = geometry::PassageProfile::Keyhole;
            out.component_id = "ALG-CAVE-KEYHOLE-v2";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3800LL, karst_scale_q16));
        } else {
            out.process = CaveProcess::PhreaticConduit;
            out.profile = geometry::PassageProfile::PhreaticTube;
            out.component_id = "ALG-CAVE-PHREATIC-v2";
            out.suggested_radius_mm = static_cast<std::int32_t>(math::mul_q16(3600LL, karst_scale_q16));
        }
    } else if (rock.base_gsi < 45 || geo.effective_gsi < 45) {
        out.process = CaveProcess::TalusCollapse;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-TALUS-v2";
        out.suggested_radius_mm = 4800;
    } else if (geo.fault.in_damage_zone || geo.fault.fracture_accepted) {
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v2";
        out.suggested_radius_mm = 2600;
    } else {
        // Intact non-soluble un-faulted host rock: no spontaneous speleogenesis (portal-only tight jointing)
        out.causal_cave_present = false;
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v2";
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
            const Vec3Mm c1{
                std::clamp<std::int64_t>(na.pos_mm.x + dx / 3 + math::mul_q16(perp_x, bend1), 2'400LL, 30'368LL),
                std::clamp<std::int64_t>(na.pos_mm.y + dy / 3 + bend_y, 3'500LL, 29'000LL),
                std::clamp<std::int64_t>(na.pos_mm.z + dz / 3 + math::mul_q16(perp_z, bend1), 2'400LL, 30'368LL)};
            const Vec3Mm c2{
                std::clamp<std::int64_t>(na.pos_mm.x + (2 * dx) / 3 + math::mul_q16(perp_x, bend2), 2'400LL, 30'368LL),
                std::clamp<std::int64_t>(na.pos_mm.y + (2 * dy) / 3 - bend_y / 2, 3'500LL, 29'000LL),
                std::clamp<std::int64_t>(na.pos_mm.z + (2 * dz) / 3 + math::mul_q16(perp_z, bend2), 2'400LL, 30'368LL)};
            e.control_points = {na.pos_mm, c1, c2, nb.pos_mm};
        }

        // Capability graphs: G_walk, G_traverse, G_fluid (§6.2)
        const std::int32_t width_mm = e.radius_mm * 2;
        const std::int32_t height_mm = e.radius_mm * 2;
        if (width_mm >= 100) {
            e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Fluid);
            ++sk.g_fluid_edges;
        }
        const bool gentle_slope = (!is_shaft_edge && horiz > 0 && ady * 1000 <= horiz * 781);
        if (width_mm >= 900 && height_mm >= 1800 && gentle_slope && cave_sample.dy_water_mm > -600) {
            e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Walk);
            ++sk.g_walk_edges;
            ++sk.g_traverse_edges;
        } else if (width_mm >= 680) {
            if (cave_sample.dy_water_mm <= -600) {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Swim) |
                                     static_cast<std::uint8_t>(world::TraversalCapability::Dive);
            } else if (!gentle_slope || is_shaft_edge) {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Climb);
            } else {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Crawl);
            }
            ++sk.g_traverse_edges;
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

std::vector<SpeleothemInstance> generate_speleothems(const WorldKey& world_key, ChunkCoord3D chunk,
                                                     Vec3Mm chunk_origin_mm, const CaveSample& cave_sample,
                                                     const std::function<std::int64_t(Vec3Mm global_mm)>& sdf_mm_fn) {
    std::vector<SpeleothemInstance> out;
    if (!sdf_mm_fn) return out;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    auto st = derive_philox_stream(world_key, "ISLWE/SPELEOTHEM", scope, 0u);

    constexpr int kCandidates = 28;
    for (int i = 0; i < kCandidates; ++i) {
        const auto w = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);

        const std::int64_t gx = chunk_origin_mm.x + 4'000LL + static_cast<std::int64_t>(w[0] % 24'768u);
        const std::int64_t gz = chunk_origin_mm.z + 4'000LL + static_cast<std::int64_t>(w[1] % 24'768u);
        const std::int64_t gy0 = chunk_origin_mm.y + 12'000LL + static_cast<std::int64_t>(w[2] % 8'000u);

        // Must begin in open void (D > +200 mm, solid-negative §6.3)
        const std::int64_t d0 = sdf_mm_fn(Vec3Mm{gx, gy0, gz});
        if (d0 <= 200) continue;

        // Sphere-traced upward march to ceiling (D <= 0)
        std::int64_t y_ceil = gy0;
        std::int64_t d_cur = d0;
        bool found_ceil = false;
        for (int step = 0; step < 32 && (y_ceil - gy0) < 20'000LL; ++step) {
            y_ceil += std::clamp<std::int64_t>(d_cur, 250LL, 1'600LL);
            d_cur = sdf_mm_fn(Vec3Mm{gx, y_ceil, gz});
            if (d_cur <= 0) {
                found_ceil = true;
                break;
            }
        }
        // Sphere-traced downward march to floor (D <= 0)
        std::int64_t y_floor = gy0;
        d_cur = d0;
        bool found_floor = false;
        for (int step = 0; step < 32 && (gy0 - y_floor) < 20'000LL; ++step) {
            y_floor -= std::clamp<std::int64_t>(d_cur, 250LL, 1'600LL);
            d_cur = sdf_mm_fn(Vec3Mm{gx, y_floor, gz});
            if (d_cur <= 0) {
                found_floor = true;
                break;
            }
        }

        // Giant Hydrothermal Selenite Megacrystal in EvaporiteGeode (§6.3 #8, verified solid floor D < 0)
        if (cave_sample.process == CaveProcess::EvaporiteGeode && found_floor && found_ceil &&
            sdf_mm_fn(Vec3Mm{gx, y_floor - 650, gz}) < 0 && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0) {
            SpeleothemInstance sp{};
            sp.kind = SpeleothemClass::SeleniteMegacrystal;
            sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
            const std::int64_t len =
                std::min<std::int64_t>(11'000LL, std::max<std::int64_t>(3'500LL, y_ceil - y_floor));
            sp.tip_mm = Vec3Mm{gx + static_cast<std::int64_t>((w[3] % 2000u)) - 1000LL, y_floor + len, gz};
            sp.base_radius_mm = 320 + static_cast<std::int32_t>(w[3] % 280u);
            sp.root_burial_mm = -650;
            sp.mat_id = 4; // Translucent Crystal/Selenite (sss = 0.65)
            out.push_back(sp);
            continue;
        }

        const std::uint32_t sel = w[3] % 100u;

        // 1, 4, 7. Ceiling classes: verify solid overburden (D < 0) at BOTH +0.90 m AND full root burial (§6.3)
        if (found_ceil && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0) {
            if (sel < 30u && sdf_mm_fn(Vec3Mm{gx, y_ceil + 1450, gz}) < 0) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalactite;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 1450, gz}; // Buried +1.45 m into verified solid ceiling rock
                sp.tip_mm = Vec3Mm{gx, y_ceil - (900 + static_cast<std::int64_t>(w[3] % 1600u)), gz};
                sp.base_radius_mm = 180 + static_cast<std::int32_t>(w[0] % 220u);
                sp.root_burial_mm = 1450;
                sp.mat_id = 7;
                sp.emits_drips = ((w[3] & 1u) == 0u);
                out.push_back(sp);
            } else if (sel < 44u && sdf_mm_fn(Vec3Mm{gx, y_ceil + 800, gz}) < 0) {
                // 4. Inclined Ceiling Drapery ("Bacon-Rind", mat_id=10, sss=0.45)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CeilingDrapery;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 800, gz};
                sp.tip_mm = Vec3Mm{gx + 400, y_ceil - 1400, gz + 300};
                sp.base_radius_mm = 90;
                sp.root_burial_mm = 800;
                sp.mat_id = 10;
                out.push_back(sp);
            } else if (sel < 54u && sdf_mm_fn(Vec3Mm{gx, y_ceil + 300, gz}) < 0) {
                // 7. Capillary Helictite
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Helictite;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 300, gz};
                sp.tip_mm = Vec3Mm{gx + 260, y_ceil - 320, gz - 180};
                sp.base_radius_mm = 45;
                sp.root_burial_mm = 300;
                sp.mat_id = 7;
                out.push_back(sp);
            }
        }

        // 2, 3, 5, 6. Floor classes: verify solid floor overburden (D < 0) at exact root burial depth (§6.3)
        if (found_floor && sdf_mm_fn(Vec3Mm{gx, y_floor - 650, gz}) < 0) {
            if (sel >= 54u && sel < 72u) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalagmite;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_floor + (800 + static_cast<std::int64_t>(w[2] % 1900u)), gz};
                sp.base_radius_mm = 260 + static_cast<std::int32_t>(w[1] % 240u);
                sp.root_burial_mm = -650;
                sp.mat_id = 7;
                out.push_back(sp);
            } else if (sel >= 72u && sel < 82u && found_ceil && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0 &&
                       sdf_mm_fn(Vec3Mm{gx, y_ceil + 1450, gz}) < 0 && (y_ceil - y_floor) <= 10'000LL) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CalciteColumn;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.base_radius_mm = 380 + static_cast<std::int32_t>(w[0] % 260u);
                sp.root_burial_mm = -650;
                sp.mat_id = 7;
                sp.structural_support_mm = sp.base_radius_mm * 3; // Contributes structural roof support to Rho.
                out.push_back(sp);
            } else if (sel >= 82u && sel < 92u && sdf_mm_fn(Vec3Mm{gx, y_floor - 400, gz}) < 0) {
                // 5. Wet Flowstone Cascade (mat_id=7, roughness=0.16)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::FlowstoneCascade;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 400, gz};
                sp.tip_mm = Vec3Mm{gx + 900, y_floor + 2400, gz};
                sp.base_radius_mm = 650;
                sp.root_burial_mm = -400;
                sp.mat_id = 7;
                out.push_back(sp);
            } else if (sel >= 92u && sdf_mm_fn(Vec3Mm{gx, y_floor - 300, gz}) < 0) {
                // 6. Terraced Rimstone Dam (Gour)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::RimstoneDam;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 300, gz};
                sp.tip_mm = Vec3Mm{gx + 1600, y_floor + 260, gz + 600};
                sp.base_radius_mm = 900;
                sp.root_burial_mm = -300;
                sp.mat_id = 7;
                out.push_back(sp);
            }
        }
    }

    return out;
}

} // namespace islwe::generation::speleogenesis
