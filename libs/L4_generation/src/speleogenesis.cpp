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

        // Giant Hydrothermal Selenite Megacrystal in EvaporiteGeode (§6.3 #8, BOTH terminal sockets buried 1,100 mm
        // outward)
        if (cave_sample.process == CaveProcess::EvaporiteGeode && found_floor && found_ceil) {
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
                    for (int stp = 0; stp < 28; ++stp) {
                        const std::int64_t dv = sdf_mm_fn(cur);
                        if (dv <= 0) {
                            out_hit = cur;
                            return true;
                        }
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
                const std::int64_t span_mm = static_cast<std::int64_t>(isqrt128(
                    wide_add(wide_add(wide_mul_i64(bdx, bdx), wide_mul_i64(bdy, bdy)), wide_mul_i64(bdz, bdz))));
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
                    sp.base_radius_mm = 320 + static_cast<std::int32_t>(w[3] % 280u);
                    sp.root_burial_mm = -1'100;
                    sp.far_burial_mm = 1'100;
                    sp.dual_socket_grounded = true;
                    sp.mat_id = 4; // Translucent Crystal/Selenite (sss = 0.65)
                    out.push_back(sp);
                    placed_selenite = true;
                }
            }
            if (placed_selenite) continue;
        }

        const bool ice_mode = (cave_sample.process == CaveProcess::IceCave);
        const std::uint16_t mineral_mat = ice_mode ? 12u : 7u;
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
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
                sp.emits_drips = ((w[3] & 1u) == 0u);
                out.push_back(sp);
            } else if (sel < 44u && sdf_mm_fn(Vec3Mm{gx, y_ceil + 450, gz}) < 0) {
                // 4. Inclined Ceiling Drapery ("Bacon-Rind", buried +0.45 m per §6.3 #4, mat_id=10, sss=0.45)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CeilingDrapery;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 450, gz};
                sp.tip_mm = Vec3Mm{gx + 400, y_ceil - 1400, gz + 300};
                sp.base_radius_mm = 90;
                sp.root_burial_mm = 450;
                sp.mat_id = 10;
                out.push_back(sp);
            } else if (sel < 54u && sdf_mm_fn(Vec3Mm{gx, y_ceil + 250, gz}) < 0) {
                // 7. Capillary Helictite / Hoarfrost Needle (buried +0.25 m per §6.3 #7)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Helictite;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 250, gz};
                sp.tip_mm = Vec3Mm{gx + 260, y_ceil - 320, gz - 180};
                sp.base_radius_mm = 45;
                sp.root_burial_mm = 250;
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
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
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
                out.push_back(sp);
            } else if (sel >= 72u && sel < 82u && found_ceil && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) < 0 &&
                       sdf_mm_fn(Vec3Mm{gx, y_ceil + 1450, gz}) < 0 && (y_ceil - y_floor) <= 10'000LL) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CalciteColumn;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.base_radius_mm = 380 + static_cast<std::int32_t>(w[0] % 260u);
                sp.root_burial_mm = -650;
                sp.far_socket_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.far_burial_mm = 1450;
                sp.dual_socket_grounded = true;
                sp.is_glacial_ice = ice_mode;
                sp.mat_id = mineral_mat;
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
            } else if (sel >= 92u && sdf_mm_fn(Vec3Mm{gx, y_floor - 350, gz}) < 0) {
                // 6. Terraced Rimstone Dam (Gour, buried -0.35 m per §6.3 #6)
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::RimstoneDam;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 350, gz};
                sp.tip_mm = Vec3Mm{gx + 1600, y_floor + 260, gz + 600};
                sp.base_radius_mm = 900;
                sp.root_burial_mm = -350;
                sp.mat_id = 7;
                out.push_back(sp);
            }
        }
    }

    return out;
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
    out.v_z_max_q16 = (candidate.v_z_max_q16 >= out.v_z_min_q16) ? std::max(candidate.v_z_max_q16, arch.v_z_max_q16)
                                                                 : arch.v_z_max_q16;
    out.r_overlap_min_q16 = std::max(candidate.r_overlap_min_q16, arch.r_overlap_min_q16);
    out.r_vcycle_min_q16 = std::max(candidate.r_vcycle_min_q16, arch.r_vcycle_min_q16);
    out.stacked_route_prob_u16 = std::max(candidate.stacked_route_prob_u16, arch.stacked_route_prob_u16);
    out.non_intersecting_cross_u16 = std::max(candidate.non_intersecting_cross_u16, arch.non_intersecting_cross_u16);
    out.reascending_prob_u16 = std::max(candidate.reascending_prob_u16, arch.reascending_prob_u16);
    out.shaft_freq_per_km_q16 = std::max(candidate.shaft_freq_per_km_q16, arch.shaft_freq_per_km_q16);
    out.min_septum_mm = std::max<std::int32_t>({2'400, arch.min_septum_mm, candidate.min_septum_mm});
    out.local_planar_allowed = arch.local_planar_allowed && candidate.local_planar_allowed;
    return out;
}

namespace {

[[nodiscard]] bool segs_cross_xz_exact(Vec3Mm a0, Vec3Mm a1, Vec3Mm b0, Vec3Mm b1, std::int64_t& ay_at_cross,
                                       std::int64_t& by_at_cross) noexcept {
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

    std::int64_t min_y = node_pos(0).y;
    std::int64_t max_y = min_y;
    for (std::size_t i = 1; i < node_count; ++i) {
        const std::int64_t y = node_pos(i).y;
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
    m.max_vertical_span_mm = static_cast<std::int32_t>(std::clamp<std::int64_t>(max_y - min_y, 0LL, 2'000'000'000LL));

    std::uint32_t band_mask = 0u;
    const std::int64_t span = std::max<std::int64_t>(1LL, max_y - min_y);
    for (std::size_t i = 0; i < node_count; ++i) {
        const std::int64_t b = ((node_pos(i).y - min_y) * 8LL) / (span + 1LL);
        band_mask |= (1u << static_cast<unsigned>(std::clamp<std::int64_t>(b, 0LL, 7LL)));
    }
    std::uint16_t bands = 0u;
    for (unsigned bit = 0; bit < 8u; ++bit) {
        if ((band_mask & (1u << bit)) != 0u) ++bands;
    }
    m.distinct_vertical_bands = bands;

    std::int64_t sum_dy = 0;
    std::int64_t sum_len = 0;
    struct SimpleEdge {
        std::uint32_t u{};
        std::uint32_t v{};
        std::int32_t radius_mm{};
        bool is_shaft{};
    };
    std::vector<SimpleEdge> edges;
    edges.reserve(edge_count);
    for (std::size_t ei = 0; ei < edge_count; ++ei) {
        const auto ed = edge_at(ei);
        edges.push_back(SimpleEdge{ed.u, ed.v, ed.radius_mm, ed.is_shaft});
        const Vec3Mm pa = node_pos(ed.u);
        const Vec3Mm pb = node_pos(ed.v);
        const std::int64_t dx = pb.x - pa.x;
        const std::int64_t dy = pb.y - pa.y;
        const std::int64_t dz = pb.z - pa.z;
        const std::int64_t ady = (dy < 0) ? -dy : dy;
        const std::int64_t len = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        sum_dy += ady;
        sum_len += len;
    }
    m.verticality_ratio_q16 = static_cast<std::int32_t>((sum_dy << 16) / std::max<std::int64_t>(1LL, sum_len));

    // Overpass overlap ratio R_overlap
    std::size_t non_shaft_count = 0u;
    std::size_t overlap_count = 0u;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].is_shaft) continue;
        ++non_shaft_count;
        const Vec3Mm a0 = node_pos(edges[i].u);
        const Vec3Mm a1 = node_pos(edges[i].v);
        bool has_overpass = false;
        for (std::size_t j = 0; j < edges.size(); ++j) {
            if (i == j || edges[j].is_shaft) continue;
            if (edges[i].u == edges[j].u || edges[i].u == edges[j].v || edges[i].v == edges[j].u ||
                edges[i].v == edges[j].v)
                continue;
            const Vec3Mm b0 = node_pos(edges[j].u);
            const Vec3Mm b1 = node_pos(edges[j].v);
            std::int64_t ay = 0, by = 0;
            if (segs_cross_xz_exact(a0, a1, b0, b1, ay, by)) {
                const std::int64_t vsep = (ay > by) ? (ay - by) : (by - ay);
                const std::int64_t req = static_cast<std::int64_t>(edges[i].radius_mm) +
                                         static_cast<std::int64_t>(edges[j].radius_mm) +
                                         static_cast<std::int64_t>(profile.min_septum_mm);
                if (vsep >= req) {
                    has_overpass = true;
                    break;
                }
            }
        }
        if (has_overpass) ++overlap_count;
    }
    if (non_shaft_count > 0u) {
        m.stacked_overlap_ratio_q16 = static_cast<std::int32_t>((static_cast<std::int64_t>(overlap_count) << 16) /
                                                                static_cast<std::int64_t>(non_shaft_count));
    }

    // Fundamental cycle-basis ratio R_vcycle (loop vertical span >= 8,000 mm)
    std::vector<std::vector<std::pair<std::uint32_t, std::size_t>>> adj(node_count);
    for (std::size_t ei = 0; ei < edges.size(); ++ei) {
        if (edges[ei].u < node_count && edges[ei].v < node_count) {
            adj[edges[ei].u].emplace_back(edges[ei].v, ei);
            adj[edges[ei].v].emplace_back(edges[ei].u, ei);
        }
    }
    std::vector<bool> visited(node_count, false);
    std::vector<std::int32_t> parent(node_count, -1);
    std::vector<std::int32_t> depth(node_count, 0);
    std::vector<bool> tree_edge(edges.size(), false);
    std::vector<std::uint32_t> q;
    q.reserve(node_count);
    for (std::uint32_t root = 0; root < static_cast<std::uint32_t>(node_count); ++root) {
        if (visited[root]) continue;
        visited[root] = true;
        q.clear();
        q.push_back(root);
        for (std::size_t qi = 0; qi < q.size(); ++qi) {
            const std::uint32_t u = q[qi];
            for (const auto& [v, ei] : adj[u]) {
                if (!visited[v]) {
                    visited[v] = true;
                    parent[v] = static_cast<std::int32_t>(u);
                    depth[v] = depth[u] + 1;
                    tree_edge[ei] = true;
                    q.push_back(v);
                }
            }
        }
    }
    std::size_t total_cycles = 0u;
    std::size_t vert_cycles = 0u;
    for (std::size_t ei = 0; ei < edges.size(); ++ei) {
        if (tree_edge[ei] || edges[ei].u == edges[ei].v) continue;
        ++total_cycles;
        std::uint32_t a = edges[ei].u;
        std::uint32_t b = edges[ei].v;
        std::int64_t cy_min = std::min(node_pos(a).y, node_pos(b).y);
        std::int64_t cy_max = std::max(node_pos(a).y, node_pos(b).y);
        while (depth[a] > depth[b] && parent[a] >= 0) {
            a = static_cast<std::uint32_t>(parent[a]);
            cy_min = std::min(cy_min, node_pos(a).y);
            cy_max = std::max(cy_max, node_pos(a).y);
        }
        while (depth[b] > depth[a] && parent[b] >= 0) {
            b = static_cast<std::uint32_t>(parent[b]);
            cy_min = std::min(cy_min, node_pos(b).y);
            cy_max = std::max(cy_max, node_pos(b).y);
        }
        while (a != b && parent[a] >= 0 && parent[b] >= 0) {
            a = static_cast<std::uint32_t>(parent[a]);
            b = static_cast<std::uint32_t>(parent[b]);
            cy_min = std::min({cy_min, node_pos(a).y, node_pos(b).y});
            cy_max = std::max({cy_max, node_pos(a).y, node_pos(b).y});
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
                       (m.vertical_cycle_ratio_q16 >= profile.r_vcycle_min_q16);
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
                                                         std::uint16_t max_retries) {
    const auto profile = clamp_profile_to_archetype_floors(raw_profile);
    const std::uint16_t tries = std::max<std::uint16_t>(1u, max_retries);

    for (std::uint16_t attempt = 0; attempt <= tries; ++attempt) {
        CaveSkeleton sk{};
        sk.chunk = chunk;

        std::array<std::uint8_t, 28> scope{};
        encode_i64_le(scope.data() + 0, chunk.x);
        encode_i64_le(scope.data() + 8, chunk.y);
        encode_i64_le(scope.data() + 16, chunk.z);
        encode_u32_le(scope.data() + 24, static_cast<std::uint32_t>(attempt));
        auto st = derive_philox_stream(world_key, "ISLWE/CAVE/SKELETON", scope, 0u);

        // Multi-tier skeleton calibrated to profile V_z, R_overlap (>= 0.33), and R_vcycle (>= 0.50).
        const std::int64_t septum_req =
            std::max<std::int64_t>(9'000LL, 2'400LL * 2LL + profile.min_septum_mm + 1'200LL);
        const std::int64_t y_mid = 15'000LL;
        const std::int32_t target_vz = (profile.v_z_min_q16 + profile.v_z_max_q16) / 2;
        const std::int64_t j = static_cast<std::int64_t>(philox4x32_10(st.counter, st.key)[0] % 400u);

        const std::int64_t step_scale = static_cast<std::int64_t>(attempt);
        std::int64_t horiz_r = 9'500LL;
        std::int64_t y_half = 5'200LL;
        if (target_vz <= 14'000) {
            horiz_r = 12'000LL;
            y_half = 1'600LL; // Shallow horizontal gradient (V_z ~ 0.14)
        } else if (target_vz <= 28'000) {
            horiz_r = 10'000LL;
            y_half = septum_req / 2LL + 400LL + step_scale * 600LL; // V_z ~ 0.42
        } else if (target_vz <= 42'000) {
            horiz_r = std::max<std::int64_t>(4'400LL, 5'800LL - step_scale * 350LL);
            y_half =
                std::max<std::int64_t>(7'600LL, septum_req / 2LL + 2'800LL) + step_scale * 900LL; // V_z ~ 0.56..0.64
        } else {
            horiz_r = std::max<std::int64_t>(3'600LL, 4'200LL - step_scale * 200LL);
            y_half = std::max<std::int64_t>(9'500LL, septum_req / 2LL + 4'500LL) + step_scale * 1'000LL; // V_z ~ 0.72
        }

        const std::int64_t y_lo = y_mid - y_half;
        const std::int64_t y_hi = y_mid + y_half;

        // Two disjoint crossing overpass pairs (1-2 vs 3-4) and (5-6 vs 7-8) -> R_overlap >= 4/12 = 0.33 >= 0.25!
        const std::array<Vec3Mm, 10> pts = {{
            {16'384LL, y_mid, 16'384LL},                                // 0 central shaft top
            {16'384LL - horiz_r, y_lo, 16'384LL - horiz_r + j},         // 1 diag-A0 (low)
            {16'384LL + horiz_r, y_lo + 400LL, 16'384LL + horiz_r - j}, // 2 diag-A1 (low)
            {16'384LL + horiz_r, y_hi, 16'384LL - horiz_r + j},         // 3 diag-B0 (high -> crosses 1-2!)
            {16'384LL - horiz_r, y_hi + 400LL, 16'384LL + horiz_r - j}, // 4 diag-B1 (high)
            {16'384LL - horiz_r, y_lo - 600LL, 16'384LL},               // 5 axis-C0 (low)
            {16'384LL + horiz_r, y_lo - 400LL, 16'384LL},               // 6 axis-C1 (low)
            {16'384LL, y_hi + 600LL, 16'384LL - horiz_r},               // 7 axis-D0 (high -> crosses 5-6!)
            {16'384LL, y_hi + 800LL, 16'384LL + horiz_r},               // 8 axis-D1 (high)
            {16'384LL, y_lo - 200LL, 16'384LL + 2'000LL},               // 9 central shaft sump
        }};
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(pts.size()); ++i) {
            CaveNode n{};
            n.index = i;
            n.pos_mm = pts[i];
            n.radius_mm = (i == 0u) ? std::min(3'200, cave_sample.suggested_radius_mm) : 2'000;
            n.is_junction = (i == 0u || i == 9u);
            n.is_vertical_shaft = (i == 0u || i == 9u);
            sk.nodes.push_back(n);
        }

        auto add_e = [&](std::uint32_t u, std::uint32_t v, geometry::PassageProfile prof, bool overpass) {
            CaveEdge e{};
            e.from = u;
            e.to = v;
            e.radius_mm = std::min(sk.nodes[u].radius_mm, sk.nodes[v].radius_mm);
            e.profile = prof;
            e.grade_separated_overpass = overpass;
            const Vec3Mm a = sk.nodes[u].pos_mm;
            const Vec3Mm b = sk.nodes[v].pos_mm;
            e.control_points = {a, Vec3Mm{(2 * a.x + b.x) / 3, (2 * a.y + b.y) / 3, (2 * a.z + b.z) / 3},
                                Vec3Mm{(a.x + 2 * b.x) / 3, (a.y + 2 * b.y) / 3, (a.z + 2 * b.z) / 3}, b};
            e.capability_mask = static_cast<std::uint8_t>(world::TraversalCapability::Fluid) |
                                static_cast<std::uint8_t>(world::TraversalCapability::Walk);
            if (prof == geometry::PassageProfile::PitchShaft) {
                e.capability_mask = static_cast<std::uint8_t>(world::TraversalCapability::Climb) |
                                    static_cast<std::uint8_t>(world::TraversalCapability::Fluid);
            }
            sk.edges.push_back(std::move(e));
        };

        // Low/high disjoint overpass pairs + vertical shafts + loops spanning |dy| >= 8,000 mm
        add_e(0u, 9u, geometry::PassageProfile::PitchShaft, false);
        add_e(1u, 7u, geometry::PassageProfile::PitchShaft, false);
        add_e(1u, 2u, cave_sample.profile, true);
        add_e(3u, 4u, cave_sample.profile, true);
        add_e(5u, 6u, cave_sample.profile, true);
        add_e(7u, 8u, cave_sample.profile, true);
        add_e(9u, 1u, cave_sample.profile, false);
        add_e(9u, 5u, cave_sample.profile, false);
        add_e(0u, 3u, cave_sample.profile, false);
        add_e(0u, 7u, cave_sample.profile, false);
        add_e(2u, 3u, cave_sample.profile, false);
        add_e(6u, 8u, cave_sample.profile, false);
        add_e(4u, 5u, cave_sample.profile, false);

        const auto metrics = evaluate_vertical_morphology(sk, profile);
        if (metrics.passes_profile) {
            return sk;
        }
    }
    return std::unexpected(Error{FailureKind::UnsatisfiableConstraint, "CAVE-MORPHOLOGY-FLOOR",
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

NWayEncounterResult resolve_nway_encounters(std::vector<PassageFeature3D> features, std::int32_t voxel_mm,
                                            std::int32_t hydraulic_head_m, std::uint32_t max_passes) {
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

    const std::uint32_t passes = std::max<std::uint32_t>(1u, max_passes);
    for (std::uint32_t pass = 0; pass < passes; ++pass) {
        bool any_collision = false;
        ++out.passes_used;
        for (std::size_t i = 0; i < features.size(); ++i) {
            for (std::size_t j = i + 1u; j < features.size(); ++j) {
                auto& win = features[i];
                auto& lose = features[j];
                const std::int32_t min_gsi = std::min(win.rock_gsi, lose.rock_gsi);
                const std::int64_t req_sep = compute_required_septum_mm(voxel_mm, min_gsi, hydraulic_head_m);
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

                if (lose.hard_lock) {
                    // Both hard-locked and overlapping without intersection permission -> mark unresolved conflict
                    if (pass == 0u) {
                        out.resolutions.push_back(EncounterResolution{win.feature_id, lose.feature_id,
                                                                      EncounterDisposition::ReserveForHistoricalBreach,
                                                                      init_clr, req_sep, init_clr, Vec3Mm{}});
                    }
                    continue;
                }

                any_collision = true;
                const std::int64_t needed_shift = (req_sep - init_clr) + 64LL;
                const std::int64_t wy = (win.p0_mm.y + win.p1_mm.y) / 2;
                const std::int64_t ly = (lose.p0_mm.y + lose.p1_mm.y) / 2;
                const std::int64_t dy_sign = (ly < wy) ? -1LL : +1LL;

                EncounterDisposition disp = EncounterDisposition::GradeSeparate;
                Vec3Mm delta{0LL, dy_sign * needed_shift, 0LL};
                if (lose.historical_breach_candidate) {
                    disp = EncounterDisposition::ReserveForHistoricalBreach;
                } else if (needed_shift > 18'000LL) {
                    // Excess vertical displacement -> reroute laterally perpendicular in XZ
                    disp = EncounterDisposition::Reroute;
                    delta = Vec3Mm{needed_shift, 0LL, needed_shift / 2};
                }
                lose.p0_mm.x += delta.x;
                lose.p0_mm.y += delta.y;
                lose.p0_mm.z += delta.z;
                lose.p1_mm.x += delta.x;
                lose.p1_mm.y += delta.y;
                lose.p1_mm.z += delta.z;

                const std::int64_t new_dist = segment_distance_mm(win.p0_mm, win.p1_mm, lose.p0_mm, lose.p1_mm);
                const std::int64_t res_clr =
                    new_dist - static_cast<std::int64_t>(win.radius_mm) - static_cast<std::int64_t>(lose.radius_mm);
                out.resolutions.push_back(
                    EncounterResolution{win.feature_id, lose.feature_id, disp, init_clr, req_sep, res_clr, delta});
            }
        }
        if (!any_collision) {
            out.converged = true;
            out.resolved_features = std::move(features);
            return out;
        }
    }
    out.converged = false;
    out.resolved_features = std::move(features);
    return out;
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

} // namespace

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

Result<RegionCaveNetwork> generate_regional_cave_network(const geology::GeologyContext& geo_ctx, RegionCoord region,
                                                         std::uint32_t vertical_profile_id) {
    const auto& profile = canonical_vertical_profile(vertical_profile_id);
    RegionCaveNetwork net{};
    net.region = region;
    net.profile_id = profile.profile_id;
    net.bridson_r_min_mm = kRegionalPoissonRMinMm;
    net.bridson_cell_mm = kRegionalPoissonCellMm;
    net.bridson_halo_mm = kRegionalPoissonHaloMm;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, region.x);
    encode_i64_le(scope.data() + 8, region.y);
    encode_i64_le(scope.data() + 16, region.z);
    auto st = derive_philox_stream(geo_ctx.world_key, "ISLWE/CAVE/DISPATCH", scope, 0u);
    auto st_pace = derive_philox_stream(geo_ctx.world_key, "ISLWE/CAVE/PACING", scope, 0u);

    // 1. Bridson 3D Poisson-disc sampling (k=30, 5x5x5 spatial hash stencil, cell_mm = r*37837/65536, 2*r halo) (§6.1)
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

    // Initial interior regional seed inside [1.4 m .. 2.79 m] km cube (full 3D vertical span)
    const auto w0 = philox4x32_10(st.counter, st.key);
    increment_philox_counter(st.counter);
    push_point(Vec3Mm{1'600'000LL + static_cast<std::int64_t>(w0[0] % 990'000u),
                      1'400'000LL + static_cast<std::int64_t>(w0[1] % 1'390'000u),
                      1'600'000LL + static_cast<std::int64_t>(w0[2] % 990'000u)},
               false);

    // Bridson active-list expansion with true isotropic [r, 2r) spherical annulus (k = 30)
    constexpr std::size_t kTargetCorePts = 40u;
    while (!active.empty() && all_pts.size() < kTargetCorePts) {
        const std::uint32_t act_pos = uniform_int(static_cast<std::uint32_t>(active.size()), st.counter, st.key);
        const Vec3Mm origin = all_pts[active[act_pos]];
        bool placed = false;
        for (std::uint32_t attempt = 0u; attempt < kRegionalBridsonK; ++attempt) {
            const auto wa = philox4x32_10(st.counter, st.key);
            increment_philox_counter(st.counter);
            const std::int64_t rad = kRMinMm + static_cast<std::int64_t>(wa[0] % static_cast<std::uint32_t>(kRMinMm));
            const std::int64_t sx = static_cast<std::int64_t>(wa[1] % 2001u) - 1000LL;
            const std::int64_t sy = static_cast<std::int64_t>(wa[2] % 2001u) - 1000LL;
            const std::int64_t sz = static_cast<std::int64_t>(wa[3] % 2001u) - 1000LL;
            const std::int64_t mag_sq = sx * sx + sy * sy + sz * sz;
            if (mag_sq == 0) continue;
            const std::int64_t mag = static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(mag_sq)));
            const Vec3Mm cand{origin.x + (sx * rad) / mag, origin.y + (sy * rad) / mag, origin.z + (sz * rad) / mag};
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
        const Vec3Mm cand{kMarginMm + static_cast<std::int64_t>(we[0] % 3'950'000u),
                          kMarginMm + static_cast<std::int64_t>(we[1] % 3'950'000u),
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

    // Build RegionalCaveEdges (directed downstream for trunks) & size radii monotonically from Q_e
    std::vector<PassageFeature3D> nway_feats;
    net.edges.reserve(cand_pairs.size());
    std::int64_t sum_traversable_len_mm = 0;
    std::int64_t sum_conduit_vol_proxy = 0;
    for (std::size_t ei = 0; ei < cand_pairs.size(); ++ei) {
        const auto [raw_u, raw_v] = cand_pairs[ei];
        const bool u_to_v = (next_downstream[raw_u] == static_cast<std::int32_t>(raw_v));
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
        e.is_drainage_trunk = (u_to_v || v_to_u);
        e.flow_q_mL_s =
            e.is_drainage_trunk
                ? net.nodes[u].flow_q_mL_s
                : std::max<std::int64_t>(2'000LL, std::min(net.nodes[u].flow_q_mL_s, net.nodes[v].flow_q_mL_s) / 4LL);
        e.radius_mm = size_conduit_radius_mm(e.flow_q_mL_s);
        e.feature_id = 0x5245470000000000ull + static_cast<std::uint64_t>(ei);
        e.semantic_connected = true;
        e.geometric_open = (node_geos[u].effective_gsi >= 25 && node_geos[v].effective_gsi >= 25);
        // Capability mask across G_walk, G_climb, G_swim/dive, Fluid
        e.required_capabilities = static_cast<std::uint8_t>(world::TraversalCapability::Fluid);
        const std::int64_t dx = net.nodes[v].region_local_mm.x - net.nodes[u].region_local_mm.x;
        const std::int64_t dy = net.nodes[v].region_local_mm.y - net.nodes[u].region_local_mm.y;
        const std::int64_t dz = net.nodes[v].region_local_mm.z - net.nodes[u].region_local_mm.z;
        const std::int64_t ady = std::abs(dy);
        const std::int64_t horiz =
            static_cast<std::int64_t>(isqrt128(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
        const std::int64_t edge_len_mm = static_cast<std::int64_t>(
            isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
        if (ady * 1000LL > std::max<std::int64_t>(1LL, horiz) * 781LL) {
            e.required_capabilities |= static_cast<std::uint8_t>(world::TraversalCapability::Climb);
            e.profile = geometry::PassageProfile::PitchShaft;
        } else if (net.nodes[u].head_mm < -600LL && net.nodes[v].head_mm < -600LL) {
            e.required_capabilities |= static_cast<std::uint8_t>(world::TraversalCapability::Swim) |
                                       static_cast<std::uint8_t>(world::TraversalCapability::Dive);
        } else {
            e.required_capabilities |= static_cast<std::uint8_t>(world::TraversalCapability::Walk);
        }
        if (e.geometric_open) sum_traversable_len_mm += edge_len_mm;
        const std::int64_t r_m = std::max<std::int64_t>(1LL, e.radius_mm / 1000LL);
        sum_conduit_vol_proxy += (r_m * r_m * 3LL) * std::max<std::int64_t>(1LL, edge_len_mm / 1000LL);

        PassageFeature3D pf{};
        pf.feature_id = e.feature_id;
        pf.local_ordinal = static_cast<std::uint32_t>(ei);
        pf.p0_mm = net.nodes[u].region_local_mm;
        pf.p1_mm = net.nodes[v].region_local_mm;
        pf.radius_mm = e.radius_mm;
        pf.hydro_committed = e.is_drainage_trunk;
        pf.allows_intersection = e.is_drainage_trunk;
        pf.rock_gsi = std::min(node_geos[u].effective_gsi, node_geos[v].effective_gsi);
        nway_feats.push_back(pf);
        net.edges.push_back(e);
    }

    const auto nway = resolve_nway_encounters(std::move(nway_feats), kBrickVoxelMm, 12);
    net.encounter_resolutions = nway.resolutions;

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

    for (const auto& e : net.edges) {
        const Vec3Mm a = net.nodes[e.a].region_local_mm;
        const Vec3Mm b = net.nodes[e.b].region_local_mm;
        const AabbMm eb{Vec3Mm{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)},
                        Vec3Mm{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}};
        if (!eb.intersects(chunk_local)) continue;
        BoundaryPortal bp{};
        bp.center = *offset_world_position(WorldPosition{},
                                           Vec3Mm{net.region.x * kRegionExtentMm + (a.x + b.x) / 2, (a.y + b.y) / 2,
                                                  net.region.z * kRegionExtentMm + (a.z + b.z) / 2});
        const std::int64_t dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
        const std::int64_t len = std::max<std::int64_t>(
            1LL, static_cast<std::int64_t>(
                     isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
        bp.tangent_q16 = Vec3Mm{(dx * 65536LL) / len, (dy * 65536LL) / len, (dz * 65536LL) / len};
        bp.profile = e.profile;
        bp.radius_mm = e.radius_mm;
        bp.required_capabilities = e.required_capabilities;
        bp.flow_q_mL_s = e.flow_q_mL_s;
        bp.source_feature_id = e.feature_id;
        bc.portals.push_back(bp);
    }

    // Include forced Z^3 spanning backbone portals crossing this child chunk boundaries
    for (int axis = 0; axis < 3; ++axis) {
        if (is_forced_spanning_portal_3d(child_chunk.x, child_chunk.y, child_chunk.z, axis)) {
            BoundaryPortal bp{};
            bp.center = *chunk_to_world_origin(MacroCoord{}, child_chunk);
            bp.tangent_q16 = Vec3Mm{(axis == 0) ? 65536 : 0, (axis == 1) ? 65536 : 0, (axis == 2) ? 65536 : 0};
            bp.profile = (axis == 1) ? geometry::PassageProfile::PitchShaft : geometry::PassageProfile::Canyon;
            bp.radius_mm = 3'200;
            bp.required_capabilities = static_cast<std::uint8_t>((axis == 1) ? world::TraversalCapability::Climb
                                                                             : world::TraversalCapability::Walk) |
                                       static_cast<std::uint8_t>(world::TraversalCapability::Fluid);
            bp.source_feature_id = 0x5350414E00000000ull | static_cast<std::uint64_t>(axis);
            bc.portals.push_back(bp);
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

ConnectivityGraphView extract_nav_graph_gamma_n(const RegionCaveNetwork& net, std::uint8_t agent_capability_mask) {
    ConnectivityGraphView g{};
    g.node_count = net.nodes.size();
    for (const auto& e : net.edges) {
        if (!e.geometric_open) continue;
        // An edge is traversable when every non-Fluid traversal capability required by e is supported by
        // agent_capability_mask
        const std::uint8_t move_req = static_cast<std::uint8_t>(
            e.required_capabilities & ~static_cast<std::uint8_t>(world::TraversalCapability::Fluid));
        if ((move_req & agent_capability_mask) == move_req && move_req != 0u) {
            g.edges.emplace_back(e.a, e.b);
        }
    }
    return g;
}

} // namespace islwe::generation::speleogenesis
