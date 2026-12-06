#include "islwe/generation/speleogenesis.hpp"
#include "islwe/math/noise.hpp"

#include <algorithm>

namespace islwe::generation::speleogenesis {

namespace {

inline std::array<std::uint8_t, 28> encode_portal_scope(std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) noexcept {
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
    return Vec3Mm{
        static_cast<std::int64_t>(pos.cell.x) * kCellExtentMm + pos.local_mm.x,
        static_cast<std::int64_t>(pos.cell.y) * kCellExtentMm + pos.local_mm.y,
        static_cast<std::int64_t>(pos.cell.z) * kCellExtentMm + pos.local_mm.z
    };
}

} // namespace

std::int64_t sample_water_table_y_mm(const geology::GeologyContext& ctx,
                                     const WorldPosition& pos) noexcept
{
    const Vec3Mm loc = local_in_macro(pos);
    // Smooth regional piezometric head surface W(x, z) centered near -185 m (boundary of Regime 0/1)
    const std::int64_t n1 = math::fbm_gradient_noise3(ctx.world_key, 0xA901u, Vec3Mm{loc.x, 0, loc.z}, 524'288LL, 3);
    const std::int64_t n2 = math::grad_noise3_q16(ctx.world_key, 0xA902u, Vec3Mm{loc.x, 0, loc.z}, 131'072LL).value_q16;
    return -185'000LL + math::mul_q16(n1, 120'000LL) + math::mul_q16(n2, 24'000LL);
}

CaveSample sample_cave(const geology::GeologyContext& ctx,
                       const WorldPosition& pos,
                       const geology::GeologySample& geo) noexcept
{
    CaveSample out{};
    const std::int64_t y_mm = global_y_mm(pos);
    out.water_table_y_mm = sample_water_table_y_mm(ctx, pos);
    out.dy_water_mm = y_mm - out.water_table_y_mm;
    const auto& rock = geology::rock_unit_by_id(geo.rock_id);

    // Causal precedence dispatch (§7.1)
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
    } else if (geo.effective_gsi < 45 && !rock.soluble_for_karst) {
        out.process = CaveProcess::TalusCollapse;
        out.profile = geometry::PassageProfile::AshlarVault;
        out.component_id = "ALG-CAVE-TALUS-v2";
        out.suggested_radius_mm = 4800;
    } else if (geo.fault.in_damage_zone || geo.fault.fracture_accepted) {
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v2";
        out.suggested_radius_mm = 2600;
    } else if (out.dy_water_mm < -12'000LL && geo.h2s_upwelling) {
        out.process = CaveProcess::HypogeneSulfuric;
        out.profile = geometry::PassageProfile::PhreaticTube;
        out.component_id = "ALG-CAVE-HYPOGENE-v2";
        out.suggested_radius_mm = 11'500;
        out.is_megachamber = true;
    } else if (rock.soluble_for_karst) {
        if (out.dy_water_mm > 4'000LL) {
            out.process = CaveProcess::VadoseKarst;
            out.profile = geometry::PassageProfile::Canyon;
            out.component_id = "ALG-CAVE-VADOSE-v2";
            out.suggested_radius_mm = 3400;
        } else if (out.dy_water_mm >= -4'000LL) {
            out.process = CaveProcess::EpiphreaticKeyhole;
            out.profile = geometry::PassageProfile::Keyhole;
            out.component_id = "ALG-CAVE-KEYHOLE-v2";
            out.suggested_radius_mm = 3800;
        } else {
            out.process = CaveProcess::PhreaticConduit;
            out.profile = geometry::PassageProfile::PhreaticTube;
            out.component_id = "ALG-CAVE-PHREATIC-v2";
            out.suggested_radius_mm = 3600;
        }
    } else {
        // Hard non-soluble rock defaults to tectonic fissure / joint network
        out.process = CaveProcess::TectonicFissure;
        out.profile = geometry::PassageProfile::AngularFracture;
        out.component_id = "ALG-CAVE-FISSURE-v2";
        out.suggested_radius_mm = 2800;
    }

    return out;
}

SharedPortal3D compute_shared_portal_3d(const WorldKey& world_key,
                                        std::int64_t ix,
                                        std::int64_t iy,
                                        std::int64_t iz,
                                        int axis) noexcept
{
    SharedPortal3D p{};
    p.axis = axis;
    p.forced_spanning = is_forced_spanning_portal_3d(ix, iy, iz, axis);

    const auto scope = encode_portal_scope(ix, iy, iz, axis);
    const auto st = derive_philox_stream(world_key, "ISLWE/PORTAL/3D", scope, 0u);
    const auto w = philox4x32_10(st.counter, st.key);

    if (p.forced_spanning) {
        p.open = true;
    } else if (axis == 1) {
        // Non-forced vertical shaft probability p_vert = 0.16 (§7.3)
        p.open = bernoulli_raw(10486u, w); // round(0.16 * 65535) = 10486
    } else {
        // Non-forced horizontal face probability p_horiz = 0.40 (§7.3)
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

CaveSkeleton generate_cave_skeleton(const WorldKey& world_key,
                                    ChunkCoord3D chunk,
                                    const CaveSample& cave_sample)
{
    CaveSkeleton sk{};
    sk.chunk = chunk;

    std::array<std::uint8_t, 24> scope{};
    encode_i64_le(scope.data() + 0, chunk.x);
    encode_i64_le(scope.data() + 8, chunk.y);
    encode_i64_le(scope.data() + 16, chunk.z);
    auto st = derive_philox_stream(world_key, "ISLWE/CAVE/SKELETON", scope, 0u);

    const std::uint32_t node_count = 12u + uniform_int(25u, st.counter, st.key); // 12.36 CaveNodes (§7.2)
    sk.nodes.reserve(node_count);

    // Node 0 is always the central chamber hub
    sk.nodes.push_back(CaveNode{0u, Vec3Mm{16'384, 14'000, 16'384}, cave_sample.suggested_radius_mm, true, false});

    for (std::uint32_t i = 1; i < node_count; ++i) {
        const auto w = philox4x32_10(st.counter, st.key);
        increment_philox_counter(st.counter);
        CaveNode cn{};
        cn.index = i;
        cn.pos_mm = Vec3Mm{
            3'000LL + static_cast<std::int64_t>(w[0] % 26'768u),
            4'000LL + static_cast<std::int64_t>(w[1] % 24'768u),
            3'000LL + static_cast<std::int64_t>(w[2] % 26'768u)
        };
        cn.radius_mm = 1'200 + static_cast<std::int32_t>(w[3] % 3'400u);
        cn.is_junction = ((w[3] & 7u) == 0u);
        cn.is_vertical_shaft = ((w[3] & 15u) == 3u);
        sk.nodes.push_back(cn);
    }

    auto make_edge = [&](std::uint32_t a, std::uint32_t b) {
        const auto& na = sk.nodes[a];
        const auto& nb = sk.nodes[b];
        CaveEdge e{};
        e.from = a;
        e.to = b;
        e.radius_mm = std::min(na.radius_mm, nb.radius_mm);
        e.profile = cave_sample.profile;

        const Vec3Mm mid{
            (na.pos_mm.x + nb.pos_mm.x) / 2,
            (na.pos_mm.y + nb.pos_mm.y) / 2,
            (na.pos_mm.z + nb.pos_mm.z) / 2
        };
        e.control_points = {na.pos_mm, mid, nb.pos_mm};

        const std::int64_t dx = nb.pos_mm.x - na.pos_mm.x;
        const std::int64_t dy = nb.pos_mm.y - na.pos_mm.y;
        const std::int64_t dz = nb.pos_mm.z - na.pos_mm.z;
        const std::int64_t horiz = static_cast<std::int64_t>(isqrt128(
            wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dz, dz))));
        const std::int64_t ady = (dy < 0) ? -dy : dy;

        // Capability graphs: G_walk, G_traverse, G_fluid (§7.2)
        const std::int32_t width_mm = e.radius_mm * 2;
        const std::int32_t height_mm = e.radius_mm * 2;
        if (width_mm >= 100) {
            e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Fluid);
            ++sk.g_fluid_edges;
        }
        // Walkable: width >= 0.9m, height >= 1.8m, slope <= 38 deg (tan(38) ~= 0.781)
        const bool gentle_slope = (horiz > 0 && ady * 1000 <= horiz * 781);
        if (width_mm >= 900 && height_mm >= 1800 && gentle_slope && cave_sample.dy_water_mm > -600) {
            e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Walk);
            ++sk.g_walk_edges;
            ++sk.g_traverse_edges;
        } else if (width_mm >= 680) {
            if (cave_sample.dy_water_mm <= -600) {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Swim)
                                  |  static_cast<std::uint8_t>(world::TraversalCapability::Dive);
            } else if (!gentle_slope) {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Climb);
            } else {
                e.capability_mask |= static_cast<std::uint8_t>(world::TraversalCapability::Crawl);
            }
            ++sk.g_traverse_edges;
        }

        // Check grade-separated overpass septum (>= 2.4 m vertical clearance over prior edges)
        for (const auto& prev : sk.edges) {
            const Vec3Mm pm = prev.control_points[1];
            const std::int64_t vsep = (mid.y > pm.y) ? (mid.y - pm.y) : (pm.y - mid.y);
            if (vsep >= static_cast<std::int64_t>(e.radius_mm) + static_cast<std::int64_t>(prev.radius_mm) + 2400) {
                e.grade_separated_overpass = true;
                break;
            }
        }
        sk.edges.push_back(std::move(e));
    };

    // Build spanning tree + anastomotic cycles
    for (std::uint32_t i = 1; i < node_count; ++i) {
        const std::uint32_t parent = (i < 4) ? 0u : uniform_int(i, st.counter, st.key);
        make_edge(parent, i);
    }
    const std::uint32_t extra_loops = std::min<std::uint32_t>(6u, node_count / 3u);
    for (std::uint32_t k = 0; k < extra_loops; ++k) {
        const std::uint32_t a = uniform_int(node_count, st.counter, st.key);
        const std::uint32_t b = (a + 1u + uniform_int(node_count - 1u, st.counter, st.key)) % node_count;
        make_edge(a, b);
    }

    return sk;
}

std::vector<SpeleothemInstance> generate_speleothems(
    const WorldKey& world_key,
    ChunkCoord3D chunk,
    Vec3Mm chunk_origin_mm,
    const CaveSample& cave_sample,
    const std::function<std::int64_t(Vec3Mm global_mm)>& sdf_mm_fn)
{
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

        // Must begin in open void (f < 0)
        if (sdf_mm_fn(Vec3Mm{gx, gy0, gz}) >= -200) continue;

        // Ray-march upward to find ceiling (f >= 0)
        std::int64_t y_ceil = gy0;
        bool found_ceil = false;
        for (int step = 0; step < 80; ++step) {
            y_ceil += 250;
            if (sdf_mm_fn(Vec3Mm{gx, y_ceil, gz}) >= 0) {
                found_ceil = true;
                break;
            }
        }
        // Ray-march downward to find floor (f >= 0)
        std::int64_t y_floor = gy0;
        bool found_floor = false;
        for (int step = 0; step < 80; ++step) {
            y_floor -= 250;
            if (sdf_mm_fn(Vec3Mm{gx, y_floor, gz}) >= 0) {
                found_floor = true;
                break;
            }
        }

        // Giant Hydrothermal Selenite Megacrystal in EvaporiteGeode (§7.4 #8)
        if (cave_sample.process == CaveProcess::EvaporiteGeode && found_floor && found_ceil) {
            SpeleothemInstance sp{};
            sp.kind = SpeleothemClass::SeleniteMegacrystal;
            sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
            const std::int64_t len = std::min<std::int64_t>(11'000LL, std::max<std::int64_t>(3'500LL, y_ceil - y_floor));
            sp.tip_mm = Vec3Mm{gx + static_cast<std::int64_t>((w[3] % 2000u)) - 1000LL, y_floor + len, gz};
            sp.base_radius_mm = 320 + static_cast<std::int32_t>(w[3] % 280u);
            sp.root_burial_mm = -650;
            sp.mat_id = 4; // Translucent Crystal/Selenite
            out.push_back(sp);
            continue;
        }

        const std::uint32_t sel = w[3] % 100u;

        // 1. Conical Stalactite (verify solid overburden +0.90m, bury root +1.45m) (§7.4 #1)
        if (found_ceil && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) > 0) {
            if (sel < 30u) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalactite;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 1450, gz}; // Buried +1.45 m into ceiling rock
                sp.tip_mm = Vec3Mm{gx, y_ceil - (900 + static_cast<std::int64_t>(w[3] % 1600u)), gz};
                sp.base_radius_mm = 180 + static_cast<std::int32_t>(w[0] % 220u);
                sp.root_burial_mm = 1450;
                sp.mat_id = 7;
                sp.emits_drips = ((w[3] & 1u) == 0u);
                out.push_back(sp);
            } else if (sel < 44u) {
                // 4. Inclined Ceiling Drapery ("Bacon-Rind")
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CeilingDrapery;
                sp.anchor_mm = Vec3Mm{gx, y_ceil + 800, gz};
                sp.tip_mm = Vec3Mm{gx + 400, y_ceil - 1400, gz + 300};
                sp.base_radius_mm = 90;
                sp.root_burial_mm = 800;
                sp.mat_id = 7;
                out.push_back(sp);
            } else if (sel < 54u) {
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

        // 2 & 3. Flared Stalagmite & Joined Calcite Column (bury base -0.65m into solid floor) (§7.4 #2, #3)
        if (found_floor && sdf_mm_fn(Vec3Mm{gx, y_floor - 650, gz}) > 0) {
            if (sel >= 54u && sel < 72u) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::Stalagmite;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_floor + (800 + static_cast<std::int64_t>(w[2] % 1900u)), gz};
                sp.base_radius_mm = 260 + static_cast<std::int32_t>(w[1] % 240u);
                sp.root_burial_mm = -650;
                sp.mat_id = 7;
                out.push_back(sp);
            } else if (sel >= 72u && sel < 82u && found_ceil && sdf_mm_fn(Vec3Mm{gx, y_ceil + 900, gz}) > 0 &&
                       (y_ceil - y_floor) <= 10'000LL) {
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::CalciteColumn;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 650, gz};
                sp.tip_mm = Vec3Mm{gx, y_ceil + 1450, gz};
                sp.base_radius_mm = 380 + static_cast<std::int32_t>(w[0] % 260u);
                sp.root_burial_mm = -650;
                sp.mat_id = 7;
                sp.structural_support_mm = sp.base_radius_mm * 3; // Contributes structural roof support to Rho.
                out.push_back(sp);
            } else if (sel >= 82u && sel < 92u) {
                // 5. Wet Flowstone Cascade
                SpeleothemInstance sp{};
                sp.kind = SpeleothemClass::FlowstoneCascade;
                sp.anchor_mm = Vec3Mm{gx, y_floor - 400, gz};
                sp.tip_mm = Vec3Mm{gx + 900, y_floor + 2400, gz};
                sp.base_radius_mm = 650;
                sp.root_burial_mm = -400;
                sp.mat_id = 7;
                out.push_back(sp);
            } else if (sel >= 92u) {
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
