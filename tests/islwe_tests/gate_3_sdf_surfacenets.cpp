#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_geom_helpers.hpp"
#include "infinite_world_internal.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/cluster_dag.hpp"
#include "islwe/geometry/manifold_adapter.hpp"
#include "islwe/geometry/mesh_verifier.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/sparse_volume.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/math/predicates.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/world/stream_director.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace islwe::tests {

// =============================================================================
// GATE 3: True 3D Volumetric SDF, 6-Face Surface Nets & Proven Z^3 Portal Lattice
// =============================================================================
void gate_3_sdf_surfacenets_portal_lattice() {
    std::cout << "[Gate 3] True 3D Volumetric SDF, 6-Face Surface Nets & Z^3 Portal Lattice...\n";

    // 3.1 SdfGraph AABB pruning & SweepSegFrame precomputation
    geometry::SdfGraph g;
    const auto s1 = g.add_sphere(Vec3Mm{0, 0, 0}, 3000);
    const auto s2 = g.add_sphere(Vec3Mm{50'000, 0, 0}, 3000);
    const auto s3 = g.add_sphere(Vec3Mm{100'000, 50'000, 0}, 3000);
    const std::array<Vec3Mm, 3> pts = {Vec3Mm{0, 0, 0}, Vec3Mm{4000, 1000, 0}, Vec3Mm{8000, 1000, 3000}};
    const std::array<std::int32_t, 3> rads = {2000, 2200, 2000};
    const auto sw = g.add_sweep(pts, rads, geometry::PassageProfile::Keyhole, true, -1000);
    CHECK(g.sweep_frame_count() == 8u); // 2 cubic B-spline segments * 4 precomputed Bishop sub-frames (§7.1)
    auto u = g.add_union(g.add_union(s1, s2), g.add_union(s3, sw));
    std::uint64_t pruned = 0;
    const std::int64_t d_near_s1 = g.evaluate_mm(u, Vec3Mm{100, 0, 0}, nullptr, &pruned);
    CHECK(d_near_s1 > 0);
    CHECK(pruned > 0); // Far spheres pruned via AABB lower bound.

    // 3.2 SparseChunkVolume zero-alloc unmodified bricks + CarveSphere edit delta
    geometry::SparseChunkVolume vol;
    CHECK(vol.materialized_brick_count() == 0u);
    geometry::SdfEditDelta ed{};
    ed.kind = geometry::SdfEditKind::CarveSphere;
    ed.local_center_mm = Vec3Mm{5000, 5000, 5000};
    ed.radius_mm = 600;
    vol.apply_edit(ed, [](Vec3Mm) { return -4000LL; });
    CHECK(vol.materialized_brick_count() >= 1u && vol.materialized_brick_count() <= 8u);
    CHECK(vol.sample_mm(Vec3Mm{5000, 5000, 5000}, -4000LL) > 0);
    CHECK(vol.sample_mm(Vec3Mm{28000, 28000, 28000}, -4000LL) == -4000LL);

    // 3.3 True 3D Volumetric SDF at negative depths cy = -1, -3, -10 & vertical shaft (0,0,0)<->(0,-1,0)
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    runtime::InfiniteWorldStreamer streamer(seed, 0u);

    constexpr ChunkCoord3D c_dng0{0, -1, 1};
    constexpr ChunkCoord3D c_mine0{-2, -1, 1};
    constexpr ChunkCoord3D c_flood0{-1, -2, 0};
    constexpr ChunkCoord3D c_settle0{1, 0, -1};
    CHECK(streamer.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z)->archetype == runtime::ChunkArchetype::AncientDungeon);
    {
        const auto pm0 = streamer.ensure_plan(c_mine0.x, c_mine0.y, c_mine0.z);
        CHECK(pm0->archetype == runtime::ChunkArchetype::DelverMine &&
              (!pm0->has_mine_plan || pm0->mine_plan_v3.base.has_minecart_rails));
    }
    {
        const auto pf0 = streamer.ensure_plan(c_flood0.x, c_flood0.y, c_flood0.z);
        CHECK(pf0->archetype == runtime::ChunkArchetype::FloodedGrotto && pf0->has_water);
    }
    {
        const auto ps0 = streamer.ensure_plan(c_settle0.x, c_settle0.y, c_settle0.z);
        CHECK(ps0->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
              ps0->settlement_district_role == 0u && ps0->has_water && ps0->has_settlement && ps0->portal_w &&
              ps0->portal_e);
    }

    for (std::int64_t cy : {std::int64_t{-1}, std::int64_t{-3}, std::int64_t{-10}}) {
        const auto plan = streamer.ensure_plan(0, cy, 0);
        // Walkable interior above floor_ly must be open void (d > +2.0 m); below floor must be solid (d < 0)
        const std::int64_t hub_x_mm = static_cast<std::int64_t>(std::llround(plan->hub_lx * 1000.0));
        const std::int64_t hub_z_mm = static_cast<std::int64_t>(std::llround(plan->hub_lz * 1000.0));
        float solid_lx = plan->hub_lx;
        float solid_lz = plan->hub_lz;
        if (plan->portal_down) {
            const float dx_s = solid_lx - plan->down_shaft_lx;
            const float dz_s = solid_lz - plan->down_shaft_lz;
            if (dx_s * dx_s + dz_s * dz_s < (plan->down_shaft_r + 2.5f) * (plan->down_shaft_r + 2.5f)) {
                double best_d2 = -1.0;
                for (float ox : {-4.5f, 4.5f}) {
                    for (float oz : {-4.5f, 4.5f}) {
                        const float cx_c = plan->hub_lx + ox;
                        const float cz_c = plan->hub_lz + oz;
                        const double ddx = static_cast<double>(cx_c - plan->down_shaft_lx);
                        const double ddz = static_cast<double>(cz_c - plan->down_shaft_lz);
                        const double d2 = ddx * ddx + ddz * ddz;
                        if (d2 > best_d2) {
                            best_d2 = d2;
                            solid_lx = cx_c;
                            solid_lz = cz_c;
                        }
                    }
                }
            }
        }
        const std::int64_t solid_x_mm = static_cast<std::int64_t>(std::llround(solid_lx * 1000.0));
        const std::int64_t solid_z_mm = static_cast<std::int64_t>(std::llround(solid_lz * 1000.0));
        const std::int64_t open_y_mm =
            cy * kChunkExtentMm + static_cast<std::int64_t>(std::llround((plan->floor_ly + 2.5f) * 1000.0));
        const std::int64_t solid_y_mm =
            cy * kChunkExtentMm + static_cast<std::int64_t>(std::llround((plan->floor_ly - 2.0f) * 1000.0));
        const float d_open = streamer.eval_world_sdf_global_mm(Vec3Mm{hub_x_mm, open_y_mm, hub_z_mm});
        const float d_solid = streamer.eval_world_sdf_global_mm(Vec3Mm{solid_x_mm, solid_y_mm, solid_z_mm});
        CHECK_MSG(d_open > 1.5f, "cy=" + std::to_string(cy) + " d_open=" + std::to_string(d_open));
        CHECK_MSG(d_solid < -0.5f, "cy=" + std::to_string(cy) + " d_solid=" + std::to_string(d_solid));
    }

    // Verify vertical shaft punches cleanly through y = 0 between (0,0,0) and (0,-1,0)
    const auto p000 = streamer.ensure_plan(0, 0, 0);
    CHECK(p000->portal_down);
    const auto pd = generation::speleogenesis::compute_shared_portal_3d(streamer.world_key(), 0, 0, 0, 1);
    CHECK(pd.open);
    // Walk down along shaft axis from y = +12m down through y = 0m to y = -18m: must stay strictly open void.
    for (int ym = -16; ym <= 12; ym += 2) {
        const float d_shaft = streamer.eval_world_sdf_global_mm(
            Vec3Mm{pd.offset_u_mm, static_cast<std::int64_t>(ym) * 1000LL, pd.offset_v_mm});
        CHECK_MSG(d_shaft > 0.5f, "shaft blocked at y=" + std::to_string(ym) + " d=" + std::to_string(d_shaft));
    }

    // 3.4 Extract 3D neighbor chunks (0,0,0), (1,0,0), (0,-1,0), (0,0,1) & assert ZERO boundary cracks (< 1e-6 m).
    auto extract_raw_sn = [&](ChunkCoord3D c) {
        const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
        int idx = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dx = -1; dx <= 1; ++dx)
                    nb[static_cast<std::size_t>(idx++)] = streamer.ensure_plan(c.x + dx, c.y + dy, c.z + dz);

        runtime::detail::ChunkEvalAccelerator accel;
        accel.build(streamer.world_key(), streamer.macro_shift(), nb,
                    AabbMm{Vec3Mm{origin_mm.x - 4096, origin_mm.y - 4096, origin_mm.z - 4096},
                           Vec3Mm{origin_mm.x + kChunkExtentMm + 4096, origin_mm.y + kChunkExtentMm + 4096,
                                  origin_mm.z + kChunkExtentMm + 4096}});
        return geometry::extract_chunk_surface(c, origin_mm, 0u,
                                               [&](Vec3Mm g_mm) -> float { return accel.eval_mm(g_mm); });
    };

    const auto m000 = extract_raw_sn(ChunkCoord3D{0, 0, 0});
    const auto m100 = extract_raw_sn(ChunkCoord3D{1, 0, 0});
    const auto m0m10 = extract_raw_sn(ChunkCoord3D{0, -1, 0});
    const auto m001 = extract_raw_sn(ChunkCoord3D{0, 0, 1});

    CHECK(!m000.vertices.empty() && !m000.indices.empty());
    CHECK(!m100.vertices.empty() && !m0m10.vertices.empty() && !m001.vertices.empty());

    // Verify unit-length smooth normals and bounded AO across all extracted vertices (single aggregate CHECK, AP8-E14)
    {
        std::size_t bad_normals = 0;
        std::size_t bad_ao = 0;
        for (const auto& v : m000.vertices) {
            const float nl = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
            if (!std::isfinite(nl) || std::fabs(nl - 1.0f) >= 1e-3f) ++bad_normals;
            if (!std::isfinite(v.ao) || v.ao < 0.179f || v.ao > 1.001f) ++bad_ao;
        }
        CHECK_MSG(bad_normals == 0u, "Non-unit normals on m000: " + std::to_string(bad_normals));
        CHECK_MSG(bad_ao == 0u, "Out-of-range AO values on m000: " + std::to_string(bad_ao));
    }

    // Check boundary vertex seam match (< 1e-6 m) across +X, -Y, +Z.
    // Shared halo cell on +X seam: in A=(0,0,0), x in [31.744, 32.768] (cell x=32);
    // in B=(1,0,0), x in [-1.024, 0.0] (cell x=0), whose global x = 32.768 + b.x.
    auto check_seam = [&](const geometry::SurfaceNetMesh& a, const geometry::SurfaceNetMesh& b, int axis,
                          double b_shift_m, const char* label) {
        constexpr double kChunkM = 32.768;
        struct SeamPt {
            double p[3];
        };
        std::vector<SeamPt> b_seam;
        b_seam.reserve(b.vertices.size() / 4u + 64u);
        for (const auto& vb : b.vertices) {
            SeamPt sp{{static_cast<double>(std::llround(static_cast<double>(vb.x) * 1000.0)) * 0.001,
                       static_cast<double>(std::llround(static_cast<double>(vb.y) * 1000.0)) * 0.001,
                       static_cast<double>(std::llround(static_cast<double>(vb.z) * 1000.0)) * 0.001}};
            sp.p[axis] += b_shift_m;
            const double c = sp.p[axis];
            const bool near_seam =
                (b_shift_m > 0.0) ? (c >= kChunkM - 2.1 && c <= kChunkM + 1.1) : (c >= -2.1 && c <= 1.1);
            if (near_seam) b_seam.push_back(sp);
        }
        int matched = 0;
        double worst_err = 0.0;
        for (const auto& va : a.vertices) {
            const double ga[3] = {static_cast<double>(std::llround(static_cast<double>(va.x) * 1000.0)) * 0.001,
                                  static_cast<double>(std::llround(static_cast<double>(va.y) * 1000.0)) * 0.001,
                                  static_cast<double>(std::llround(static_cast<double>(va.z) * 1000.0)) * 0.001};
            const double coord = ga[axis];
            // Select vertices inside the 1-cell halo slab adjacent to B
            const bool on_seam = (b_shift_m > 0.0) ? (coord >= kChunkM - 1.0241 && coord <= kChunkM + 0.0001)
                                                   : (coord >= -1.0241 && coord <= 0.0001);
            // Keep strictly interior on the other two axes [0, 32.768]
            bool inside_other = true;
            for (int k = 0; k < 3; ++k) {
                if (k != axis && (ga[k] < 0.0 || ga[k] > kChunkM)) inside_other = false;
            }
            if (!on_seam || !inside_other) continue;

            double best_d2 = 1e18;
            for (const auto& sp : b_seam) {
                const double dx = ga[0] - sp.p[0];
                const double dy = ga[1] - sp.p[1];
                const double dz = ga[2] - sp.p[2];
                const double d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < best_d2) best_d2 = d2;
            }
            worst_err = std::max(worst_err, std::sqrt(best_d2));
            ++matched;
        }
        CHECK_MSG(matched > 0, std::string(label) + " seam had 0 shared vertices");
        CHECK_MSG(worst_err < 1e-6, std::string(label) + " worst seam crack=" + std::to_string(worst_err));
    };

    const auto m00m1 = extract_raw_sn(ChunkCoord3D{0, 0, -1});
    check_seam(m000, m100, 0, +32.768, "+X seam (0,0,0)<->(1,0,0)");
    check_seam(m000, m0m10, 1, -32.768, "-Y seam (0,0,0)<->(0,-1,0)");
    check_seam(m000, m001, 2, +32.768, "+Z seam (0,0,0)<->(0,0,1)");
    check_seam(m000, m00m1, 2, -32.768, "-Z seam (0,0,0)<->(0,0,-1)");

    // 3.5 Proven Z^3 Spanning Portal Lattice BFS Gate (§6.2, §16.4 Gate 3)
    {
        std::set<ChunkCoord3D> visited;
        std::queue<ChunkCoord3D> q;
        q.push(ChunkCoord3D{0, 0, 0});
        visited.insert(ChunkCoord3D{0, 0, 0});
        while (!q.empty()) {
            const ChunkCoord3D c = q.front();
            q.pop();
            auto try_step = [&](ChunkCoord3D nxt, std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) {
                if (nxt.x < -6 || nxt.x > 6 || nxt.y < -6 || nxt.y > 6 || nxt.z < -6 || nxt.z > 6) return;
                if (visited.count(nxt)) return;
                if (generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) {
                    visited.insert(nxt);
                    q.push(nxt);
                }
            };
            try_step({c.x - 1, c.y, c.z}, c.x, c.y, c.z, 0);
            try_step({c.x + 1, c.y, c.z}, c.x + 1, c.y, c.z, 0);
            try_step({c.x, c.y - 1, c.z}, c.x, c.y, c.z, 1);
            try_step({c.x, c.y + 1, c.z}, c.x, c.y + 1, c.z, 1);
            try_step({c.x, c.y, c.z - 1}, c.x, c.y, c.z, 2);
            try_step({c.x, c.y, c.z + 1}, c.x, c.y, c.z + 1, 2);
        }
        int reached_5 = 0;
        for (int z = -5; z <= 5; ++z)
            for (int y = -5; y <= 5; ++y)
                for (int x = -5; x <= 5; ++x)
                    if (visited.count(ChunkCoord3D{x, y, z})) ++reached_5;
        CHECK_MSG(reached_5 == 1331, "3D BFS reached " + std::to_string(reached_5) + "/1331");

        // Every horizontal plane cy in [-5, 5] (both even & odd) reaches 121/121 via horizontal portals ONLY.
        for (int cy = -5; cy <= 5; ++cy) {
            std::set<std::pair<int, int>> hv;
            std::queue<std::pair<int, int>> hq;
            hq.emplace(0, 0);
            hv.insert({0, 0});
            while (!hq.empty()) {
                const auto [x, z] = hq.front();
                hq.pop();
                auto try_h = [&](int nx, int nz, int ix, int iz, int axis) {
                    if (nx < -6 || nx > 6 || nz < -6 || nz > 6) return;
                    if (hv.count({nx, nz})) return;
                    if (generation::speleogenesis::is_forced_spanning_portal_3d(ix, cy, iz, axis)) {
                        hv.insert({nx, nz});
                        hq.emplace(nx, nz);
                    }
                };
                try_h(x - 1, z, x, z, 0);
                try_h(x + 1, z, x + 1, z, 0);
                try_h(x, z - 1, x, z, 2);
                try_h(x, z + 1, x, z + 1, 2);
            }
            int reached_plane = 0;
            for (int z = -5; z <= 5; ++z)
                for (int x = -5; x <= 5; ++x)
                    if (hv.count({x, z})) ++reached_plane;
            CHECK_MSG(reached_plane == 121,
                      "plane cy=" + std::to_string(cy) + " reached " + std::to_string(reached_plane) + "/121");
        }
    }

    // 3.6 Walkable Helical Spiral Ramp Z-Level Interconnection Verification
    {
        const auto p_up = streamer.ensure_plan(0, 0, 0);
        const auto p_dn = streamer.ensure_plan(0, -1, 0);
        CHECK(!p_up->spiral_ramps.empty());
        CHECK(!p_dn->spiral_ramps.empty());
        auto check_ramp_walkable = [&](const runtime::ChunkPlan& plan, const char* tag) {
            int checked_segs = 0;
            for (const auto& ramp : plan.spiral_ramps) {
                const float mx = 0.5f * (ramp.ax + ramp.bx);
                const float mz = 0.5f * (ramp.az + ramp.bz);
                const float mfl = 0.5f * (ramp.floor_a + ramp.floor_b);
                const float d_head = streamer.eval_world_sdf_global_mm(Vec3Mm{
                    plan.coord.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(mx * 1000.0)),
                    plan.coord.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((mfl + 1.50f) * 1000.0)),
                    plan.coord.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(mz * 1000.0))});
                const float d_floor = streamer.eval_world_sdf_global_mm(Vec3Mm{
                    plan.coord.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(mx * 1000.0)),
                    plan.coord.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround((mfl - 0.85f) * 1000.0)),
                    plan.coord.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(mz * 1000.0))});
                CHECK_MSG(d_head > 0.45f, std::string(tag) + " ramp headroom blocked d=" + std::to_string(d_head));
                CHECK_MSG(d_floor < -0.05f, std::string(tag) + " ramp floor missing d=" + std::to_string(d_floor));
                ++checked_segs;
            }
            CHECK(checked_segs >= 4);
        };
        check_ramp_walkable(*p_up, "upper(0,0,0)");
        check_ramp_walkable(*p_dn, "lower(0,-1,0)");
    }

    // 3.7 Grounded First-Person Fall-Through Open Vertical Drop Shaft (0,0,0) -> (0,-1,0)
    {
        runtime::InfiniteWorldStreamer phys_stream(seed, 1u, 16u, 320u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        phys_stream.teleport_to_chunk(0, 0, 0, px, py, pz, false);
        phys_stream.flush_streaming();
        runtime::FpsControllerState ctrl{};
        ctrl.free_fly = false;

        // Stand on solid chamber floor first -> must settle grounded in (0,0,0)
        for (int i = 0; i < 16; ++i) {
            phys_stream.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            phys_stream.update_player(px, py, pz, ctrl.vx, ctrl.vy, ctrl.vz, false);
        }
        CHECK_MSG(ctrl.grounded, "Spawned player failed to ground on (0,0,0) chamber floor");
        const ChunkCoord3D expected_start{0, 0, 0};
        CHECK(phys_stream.origin_chunk() == expected_start);

        // Step over open drop shaft -> gravity must drop player smoothly across y=0 into (0,-1,0) and land on floor.
        const auto p_top = phys_stream.ensure_plan(0, 0, 0);
        px = p_top->down_shaft_lx;
        pz = p_top->down_shaft_lz;
        phys_stream.sync_authoritative_body_from_local(px, py, pz, ctrl);
        float max_fall_speed = 0.0f;
        float max_impact = 0.0f;
        bool crossed_to_minus1 = false;
        for (int i = 0; i < 240; ++i) {
            phys_stream.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            phys_stream.update_player(px, py, pz, ctrl.vx, ctrl.vy, ctrl.vz, false);
            max_fall_speed = std::max(max_fall_speed, -ctrl.vy);
            if (ctrl.landed_this_frame) max_impact = std::max(max_impact, ctrl.impact_speed_mps);
            if (phys_stream.origin_chunk().y == -1) crossed_to_minus1 = true;
        }
        CHECK_MSG(max_fall_speed > 10.0f,
                  "Player did not free-fall down drop shaft; max_fall_speed=" + std::to_string(max_fall_speed));
        CHECK_MSG(crossed_to_minus1, "Player never crossed y=0 into chunk cy=-1");
        const ChunkCoord3D expected_land{0, -1, 0};
        CHECK_MSG(phys_stream.origin_chunk() == expected_land,
                  "Expected landing in (0,-1,0), got cy=" + std::to_string(phys_stream.origin_chunk().y));
        CHECK_MSG(ctrl.grounded, "Player did not land grounded on (0,-1,0) floor");
        CHECK_MSG(max_impact > 8.0f, "Expected hard fall impact, got " + std::to_string(max_impact));
    }

    // 3.7b A player who does nothing comes to rest. In these places of world 42 the body once shook for ever: the
    // floor's height depended on where the search began, and two places on a slope pushed the body to each other.
    {
        runtime::InfiniteWorldStreamer rest_stream(seed128_from_u64(0x1517E2026ull, 42ull), 1u, 16u, 320u);
        float px = 21.753f, py = 14.017f, pz = 22.902f;
        rest_stream.teleport_to_chunk(0, 0, -1, px, py, pz, false);
        rest_stream.flush_streaming();
        struct RestCase {
            float x;
            float z;
            int octant;
        };
        for (const RestCase& rc : {RestCase{20.853f, 22.902f, 2}, RestCase{21.153f, 21.402f, 4},
                                   RestCase{21.453f, 22.002f, 1}, RestCase{21.753f, 22.902f, 3}}) {
            runtime::FpsControllerState ctrl{};
            ctrl.free_fly = false;
            px = rc.x;
            py = 14.017f;
            pz = rc.z;
            rest_stream.sync_authoritative_body_from_local(px, py, pz, ctrl);
            const float yaw = 0.785f * static_cast<float>(rc.octant);
            const auto step = [&](float wish) {
                rest_stream.step_fps_controller(px, py, pz, ctrl, wish * std::sin(yaw), -wish * std::cos(yaw), 0.0f,
                                                false, false, false, false, 0.05f, 0.0f, yaw);
            };
            for (int i = 0; i < 13; ++i)
                step(1.0f);
            for (int i = 0; i < 200; ++i)
                step(0.0f);
            const auto rest = rest_stream.authoritative_character_body().pos;
            int moves = 0;
            for (int i = 0; i < 40; ++i) {
                step(0.0f);
                const auto now = rest_stream.authoritative_character_body().pos;
                if (now.x_mm != rest.x_mm || now.y_mm != rest.y_mm || now.z_mm != rest.z_mm) ++moves;
            }
            CHECK_MSG(moves == 0, "3.7b: 10 s after the last key press the player still moves, from (" +
                                      std::to_string(rc.x) + ", " + std::to_string(rc.z) + "), in " +
                                      std::to_string(moves) + " of 40 steps");
        }
    }

    // 3.8 Multi-Tier Hierarchical LOD (LOD0 / LOD1 / LOD2) Complexity & Active Render Stats
    {
        const auto m_lod0 = streamer.build_chunk_mesh(0, 0, 0, 0u);
        const auto m_lod1 = streamer.build_chunk_mesh(0, 0, 0, 1u);
        const auto m_lod2 = streamer.build_chunk_mesh(0, 0, 0, 2u);
        CHECK_MSG(m_lod0.vertices.size() > m_lod1.vertices.size(),
                  "LOD0 verts=" + std::to_string(m_lod0.vertices.size()) +
                      " vs LOD1=" + std::to_string(m_lod1.vertices.size()));
        CHECK_MSG(m_lod1.vertices.size() > m_lod2.vertices.size(),
                  "LOD1 verts=" + std::to_string(m_lod1.vertices.size()) +
                      " vs LOD2=" + std::to_string(m_lod2.vertices.size()));
        CHECK_MSG(!m_lod2.vertices.empty() && !m_lod2.indices.empty(), "LOD2 mesh empty");

        runtime::InfiniteWorldStreamer lod_stream(seed, 1u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        lod_stream.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
        std::vector<render::GpuPresentationVertex> rv;
        std::vector<std::uint32_t> ri;
        render::SceneLightsUbo rl{};
        lod_stream.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl);
        const auto ls = lod_stream.last_lod_stats();
        CHECK_MSG(ls.lod0_chunks >= 27u, "Expected >=27 LOD0 chunks, got " + std::to_string(ls.lod0_chunks));
        CHECK_MSG(ls.lod1_chunks >= 12u, "Expected >=12 LOD1 chunks, got " + std::to_string(ls.lod1_chunks));
        CHECK_MSG(ls.lod2_chunks >= 4u, "Expected >=4 LOD2 chunks, got " + std::to_string(ls.lod2_chunks));
        CHECK_MSG(ls.total_triangles > 10000u,
                  "Expected >10000 rendered triangles, got " + std::to_string(ls.total_triangles));
        // Wall-clock 85 ms LOD0 extraction budget is enforced in islwe_bench (not Gate 3 correctness, Part A §6)
        CHECK_MSG(ls.last_lod0_mesh_ms > 0.0f, "LOD0 chunk meshing failed to record positive timing telemetry: " +
                                                   std::to_string(ls.last_lod0_mesh_ms));

        // 3.9 Frontier Bulkhead Sealing (0 Open Portals to Empty Void) & Multi-LOD Shoreline-Welded Water
        const auto plan_000_cap = streamer.ensure_plan(0, 0, 0);
        if (plan_000_cap->portal_w) CHECK(!m_lod0.frontier_caps[0].indices.empty());
        if (plan_000_cap->portal_e) CHECK(!m_lod0.frontier_caps[1].indices.empty());
        if (plan_000_cap->portal_down) CHECK(!m_lod0.frontier_caps[2].indices.empty());
        if (plan_000_cap->portal_up) CHECK(!m_lod0.frontier_caps[3].indices.empty());
        if (plan_000_cap->portal_n) CHECK(!m_lod0.frontier_caps[4].indices.empty());
        if (plan_000_cap->portal_s) CHECK(!m_lod0.frontier_caps[5].indices.empty());

        runtime::InfiniteWorldStreamer tight_stream(seed, 1u, 1u, 64u);
        float tx = 16.384f, ty = 12.4f, tz = 16.384f;
        tight_stream.teleport_to_chunk(0, 0, 0, tx, ty, tz, true);
        std::vector<render::GpuPresentationVertex> tv;
        std::vector<std::uint32_t> ti;
        render::SceneLightsUbo tl{};
        tight_stream.build_render_scene(1.0f, tx, ty, tz, 0.0f, 0.0f, 0.0f, 0.0f, tv, ti, tl);
        CHECK_MSG(ti.size() > m_lod0.indices.size(),
                  "Tight 1-chunk cache failed to emit frontier bulkhead caps for unloaded neighbor portals");

        // Multi-LOD shoreline-welded water & drop-shaft rimstone weir impoundment in causal FloodedGrotto
        const auto w_lod0 = streamer.build_chunk_mesh(c_flood0.x, c_flood0.y, c_flood0.z, 0u);
        const auto w_lod1 = streamer.build_chunk_mesh(c_flood0.x, c_flood0.y, c_flood0.z, 1u);
        const auto w_lod2 = streamer.build_chunk_mesh(c_flood0.x, c_flood0.y, c_flood0.z, 2u);
        CHECK(!w_lod0.water_vertices.empty() && !w_lod0.water_indices.empty());
        CHECK(!w_lod1.water_vertices.empty() && !w_lod1.water_indices.empty());
        CHECK(!w_lod2.water_vertices.empty() && !w_lod2.water_indices.empty());
    }

    // 3.10 Solid 3D Prop Collisions, Shaft Ladder Climbing, Water Plunge Drag, Buoyant Swim & Submerged Dive
    {
        runtime::InfiniteWorldStreamer sim_stream(seed, 1u, 16u, 320u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        sim_stream.teleport_to_chunk(c_dng0.x, c_dng0.y, c_dng0.z, px, py, pz, false);
        sim_stream.flush_streaming();
        const auto p0 = sim_stream.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
        CHECK(!p0->prop_colliders.empty());

        // Find a tall carved stone pillar inside fixed AncientDungeon chunk c_dng0 {0,-1,1} and prove collision
        // SDF is solid (< 0) & blocks player.
        const runtime::SolidColliderMm* solid_col = nullptr;
        for (const auto& col : p0->prop_colliders) {
            if (!col.climbable && !col.is_gate && col.half_extents_mm.y > 1200LL && col.half_extents_mm.x > 350LL) {
                solid_col = &col;
                break;
            }
        }
        CHECK(solid_col != nullptr);
        if (solid_col != nullptr) {
            const float col_lx = static_cast<float>(solid_col->local_mm.x) * 0.001f;
            const float col_lz = static_cast<float>(solid_col->local_mm.z) * 0.001f;
            const float col_hx = static_cast<float>(solid_col->half_extents_mm.x) * 0.001f;
            const float d_rock = sim_stream.eval_local_sdf(col_lx, p0->floor_ly + 1.0f, col_lz);
            const float d_coll = sim_stream.eval_local_collision_sdf(col_lx, p0->floor_ly + 1.0f, col_lz);
            CHECK_MSG(d_rock > 0.2f, "Expected pillar center to sit in open chamber air");
            CHECK_MSG(d_coll < -0.15f,
                      "Expected pillar center to be solid in collision SDF, got " + std::to_string(d_coll));

            runtime::FpsControllerState c_prop{};
            float cx = col_lx - (col_hx + 1.25f);
            float cy = p0->floor_ly + c_prop.eye_height_m;
            float cz = col_lz;
            sim_stream.sync_authoritative_body_from_local(cx, cy, cz, c_prop);
            for (int i = 0; i < 45; ++i) {
                sim_stream.step_fps_controller(cx, cy, cz, c_prop, 1.0f, 0.0f, 0.0f, false, false, false, false,
                                               0.025f);
            }
            const float dist_after = std::hypot(cx - col_lx, cz - col_lz);
            CHECK_MSG(dist_after >= col_hx + c_prop.radius_m - 0.10f,
                      "Player walked inside solid prop! dist_after=" + std::to_string(dist_after));
        }

        // Verify iron shaft ladder climbing in (0,0,0)
        if (p0->portal_down) {
            runtime::FpsControllerState c_lad{};
            float lx_c = p0->down_shaft_lx + (p0->down_shaft_r - 0.22f);
            float ly_c = p0->floor_ly - 2.2f + c_lad.eye_height_m;
            float lz_c = p0->down_shaft_lz;
            sim_stream.sync_authoritative_body_from_local(lx_c, ly_c, lz_c, c_lad);
            const float y_start = ly_c;
            bool climbed = false;
            for (int i = 0; i < 30; ++i) {
                sim_stream.step_fps_controller(lx_c, ly_c, lz_c, c_lad, 1.0f, 0.0f, 0.0f, false, true, false, false,
                                               0.025f, 0.45f);
                if (c_lad.climbing) climbed = true;
            }
            CHECK_MSG(climbed && ly_c > y_start + 0.5f, "Shaft ladder failed to engage climbing ascent");
        }

        // Verify buoyant Swim & SubmergedDive O2 consumption in causal FloodedGrotto deep basin
        sim_stream.teleport_to_chunk(c_flood0.x, c_flood0.y, c_flood0.z, px, py, pz, false);
        sim_stream.flush_streaming();
        const auto pf = sim_stream.ensure_plan(c_flood0.x, c_flood0.y, c_flood0.z);
        CHECK(pf->has_water);
        const float local_wy = pf->water_ly;
        // Pick a deep basin point inside the grotto bowl away from any shaft shoal or weir
        float bx = pf->hub_lx, bz = pf->hub_lz;
        for (int a = 0; a < 8; ++a) {
            const float ang = static_cast<float>(a) * 0.785398f;
            const float tx_b = pf->hub_lx + std::cos(ang) * 3.8f;
            const float tz_b = pf->hub_lz + std::sin(ang) * 3.8f;
            const bool near_up =
                pf->portal_up && (std::hypot(tx_b - pf->up_shaft_lx, tz_b - pf->up_shaft_lz) < pf->up_shaft_r + 2.2f);
            const bool near_dn = pf->portal_down && (std::hypot(tx_b - pf->down_shaft_lx, tz_b - pf->down_shaft_lz) <
                                                     pf->down_shaft_r + 3.0f);
            if (!near_up && !near_dn) {
                bx = tx_b;
                bz = tz_b;
                break;
            }
        }
        float by = local_wy + 2.8f;
        runtime::FpsControllerState c_water{};
        bool saw_plunge = false, saw_swim = false, saw_dive = false;
        for (int i = 0; i < 60; ++i) {
            sim_stream.step_fps_controller(bx, by, bz, c_water, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
            if (c_water.entered_water_this_frame) saw_plunge = true;
            if (c_water.swimming) saw_swim = true;
        }
        CHECK_MSG(saw_plunge && saw_swim, "Expected water plunge + Archimedes swimming in deep FloodedGrotto basin");

        // Now crouch + pitch downward to engage SubmergedDive and consume breath O2.
        const float o2_before = c_water.breath_o2_s;
        for (int i = 0; i < 40; ++i) {
            sim_stream.step_fps_controller(bx, by, bz, c_water, 0.0f, -1.0f, 0.0f, false, false, true, false, 0.025f,
                                           -0.85f);
            if (c_water.diving) saw_dive = true;
        }
        CHECK_MSG(saw_dive && c_water.breath_o2_s < o2_before - 0.3f, "SubmergedDive failed to engage or consume O2");
    }

    // 3.11 Live 3D NPCs, Sensory AI, Portcullis Lever, Minecart, Sluice Capstan & Live Hammer Excavation
    {
        runtime::InfiniteWorldStreamer live_stream(seed, 1u, 16u, 320u);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        live_stream.teleport_to_chunk(c_dng0.x, c_dng0.y, c_dng0.z, px, py, pz, false);
        live_stream.flush_streaming();
        const auto p0 = live_stream.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
        CHECK(live_stream.active_entity_count() >= 3u);

        // 1. Speak with AncientDungeon Warden NPC at its actual spawned position
        {
            float npc_x = p0->hub_lx + 2.6f, npc_y = p0->floor_ly + 0.85f, npc_z = p0->hub_lz - 2.4f;
            for (const auto& e : live_stream.snapshot_entities()) {
                if (e.active && e.home_chunk == c_dng0 && e.kind == runtime::InteractiveKind::NpcExplorer) {
                    npc_x = static_cast<float>(e.pos_mm.x - c_dng0.x * kChunkExtentMm) * 0.001f;
                    npc_y = static_cast<float>(e.pos_mm.y - c_dng0.y * kChunkExtentMm) * 0.001f + 0.85f;
                    npc_z = static_cast<float>(e.pos_mm.z - c_dng0.z * kChunkExtentMm) * 0.001f;
                    break;
                }
            }
            const float cam_x = npc_x - 1.8f, cam_y = npc_y, cam_z = npc_z;
            const std::string pr = live_stream.peek_interaction_prompt(cam_x, cam_y, cam_z, 1.0f, 0.0f, 0.0f);
            CHECK_MSG(pr.find("[E]") != std::string::npos, "Missing NPC interaction prompt, got: " + pr);
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(cam_x, cam_y, cam_z, 1.0f, 0.0f, 0.0f, &ictrl);
            CHECK(ir.triggered && !ir.klatt_speech_text.empty());
        }

        // 2. Locate causal CollectibleMap entity in fixed chunk and collect it
        {
            constexpr ChunkCoord3D c_map{1, 0, -2};
            const auto cand_p = live_stream.ensure_plan(c_map.x, c_map.y, c_map.z);
            CHECK(cand_p && cand_p->archetype == runtime::ChunkArchetype::AncientDungeon);
            live_stream.teleport_to_chunk(c_map.x, c_map.y, c_map.z, px, py, pz, false);
            live_stream.flush_streaming();
            bool found_map = false;
            float mx = p0->hub_lx + 3.4f, my = p0->floor_ly + 0.82f, mz = p0->hub_lz - 3.2f;
            for (const auto& e : live_stream.snapshot_entities()) {
                if (e.active && e.home_chunk == c_map && e.kind == runtime::InteractiveKind::CollectibleMap) {
                    mx = static_cast<float>(e.pos_mm.x - c_map.x * kChunkExtentMm) * 0.001f;
                    my = static_cast<float>(e.pos_mm.y - c_map.y * kChunkExtentMm) * 0.001f + 0.30f;
                    mz = static_cast<float>(e.pos_mm.z - c_map.z * kChunkExtentMm) * 0.001f;
                    found_map = true;
                    break;
                }
            }
            CHECK(found_map);
            live_stream.teleport_to_chunk(c_map.x, c_map.y, c_map.z, px, py, pz, false);
            live_stream.flush_streaming();
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(mx - 1.5f, my, mz, 1.0f, 0.0f, 0.0f, &ictrl);
            CHECK(ir.triggered && ir.item_collected && ictrl.collected_maps == 1u);
        }

        // 3. Push Riveted Ore Minecart in causal DelverMine
        live_stream.teleport_to_chunk(c_mine0.x, c_mine0.y, c_mine0.z, px, py, pz, false);
        live_stream.flush_streaming();
        const auto p_mine = live_stream.ensure_plan(c_mine0.x, c_mine0.y, c_mine0.z);
        {
            float cx_l = p_mine->hub_lx, cy_l = p_mine->floor_ly + 0.90f, cz_l = p_mine->hub_lz - 1.8f;
            for (const auto& e : live_stream.snapshot_entities()) {
                if (e.active && e.home_chunk == c_mine0 && e.kind == runtime::InteractiveKind::Minecart) {
                    cx_l = static_cast<float>(e.pos_mm.x - c_mine0.x * kChunkExtentMm) * 0.001f;
                    cy_l = static_cast<float>(e.pos_mm.y - c_mine0.y * kChunkExtentMm) * 0.001f + 0.45f;
                    cz_l = static_cast<float>(e.pos_mm.z - c_mine0.z * kChunkExtentMm) * 0.001f;
                    break;
                }
            }
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(cx_l, cy_l, cz_l + 1.8f, 0.0f, 0.0f, -1.0f, &ictrl);
            CHECK_MSG(ir.triggered && ir.minecart_pushed, "Failed to push riveted minecart in causal DelverMine");
            live_stream.step_living_entities(cx_l, cy_l, cz_l + 1.8f, ictrl, 0.05f);
        }

        // 4. Turn Cast-Iron Hydraulic Sluice Capstan in causal FloodedGrotto
        live_stream.teleport_to_chunk(c_flood0.x, c_flood0.y, c_flood0.z, px, py, pz, false);
        live_stream.flush_streaming();
        const auto p_fl = live_stream.ensure_plan(c_flood0.x, c_flood0.y, c_flood0.z);
        {
            const float w_before = live_stream.effective_chunk_water_ly(*p_fl);
            float sx_l = p_fl->hub_lx - 5.4f, sy_l = p_fl->water_ly + 1.15f, sz_l = p_fl->hub_lz - 4.8f;
            for (const auto& e : live_stream.snapshot_entities()) {
                if (e.active && e.home_chunk == c_flood0 && e.kind == runtime::InteractiveKind::SluiceWheel) {
                    sx_l = static_cast<float>(e.pos_mm.x - c_flood0.x * kChunkExtentMm) * 0.001f;
                    sy_l = static_cast<float>(e.pos_mm.y - c_flood0.y * kChunkExtentMm) * 0.001f + 1.15f;
                    sz_l = static_cast<float>(e.pos_mm.z - c_flood0.z * kChunkExtentMm) * 0.001f;
                    break;
                }
            }
            runtime::FpsControllerState ictrl{};
            const auto ir = live_stream.try_interact(sx_l, sy_l - 0.5f, sz_l - 1.2f, 0.0f, -0.3f, 0.95f, &ictrl);
            CHECK_MSG(ir.triggered && ir.water_changed, "Failed to operate hydraulic sluice capstan");
            for (int sw_i = 0; sw_i < 32; ++sw_i) {
                live_stream.step_living_entities(sx_l + 1.6f, sy_l, sz_l, ictrl, 0.05f);
            }
            const float w_after = live_stream.effective_chunk_water_ly(*p_fl);
            CHECK(std::fabs(w_after - w_before) > 0.35f);
        }

        // 5. Live 128 mm Survey Hammer Excavation & Thrown Magnesium Flare
        live_stream.teleport_to_chunk(c_dng0.x, c_dng0.y, c_dng0.z, px, py, pz, false);
        live_stream.flush_streaming();
        {
            const float dx_w = 0.70710678f, dz_w = -0.70710678f;
            float hx = p0->hub_lx, hy = p0->floor_ly + 1.5f, hz = p0->hub_lz;
            for (int s = 0; s < 45; ++s) {
                if (live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f) < -0.05f) break;
                hx += dx_w * 0.35f;
                hz += dz_w * 0.35f;
            }
            const float d_pre = live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f);
            runtime::FpsControllerState hctrl{};
            const auto hr = live_stream.strike_survey_hammer(hx, hy, hz, dx_w, 0.0f, dz_w, true, hctrl);
            CHECK_MSG(hr.hit_rock && hr.carved_voxel, "Survey hammer failed to excavate chamber rock wall");
            const float d_post = live_stream.eval_local_sdf(hx + dx_w * 1.4f, hy, hz + dz_w * 1.4f);
            CHECK_MSG(d_post > d_pre + 0.15f,
                      "SparseChunkVolume SDF did not increase toward void after live excavation");

            live_stream.throw_flare_or_stone(px, py, pz, 0.0f, 0.15f, -1.0f, true);
            float imp = 0.0f;
            for (int i = 0; i < 25; ++i) {
                live_stream.step_living_entities(px, py, pz, hctrl, 0.03f, &imp, nullptr);
            }
            CHECK(live_stream.place_chalk_blaze(hx, hy, hz, dx_w, 0.0f, dz_w, 0u));
        }

        // 3.12 Flooded-Hole 3D Waterfall Continuity, Hostile Predators & Combat, Flora, Secret Vault, Piton & Transit
        {
            // A. Fixed flooded chunk with an open downward drop hole (has_water && portal_down) proving
            //    seamless 3D waterfall curtain plunging across the -Y seam into the receiving chamber below.
            {
                constexpr ChunkCoord3D c_flood_hole{-3, -1, -3};
                const auto wp = live_stream.ensure_plan(c_flood_hole.x, c_flood_hole.y, c_flood_hole.z);
                CHECK_MSG(wp && wp->has_water && wp->portal_down,
                          "Expected fixed chunk {-3,-1,-3} to have (has_water && portal_down)");
                const auto m_top = live_stream.build_chunk_mesh(c_flood_hole.x, c_flood_hole.y, c_flood_hole.z, 0u);
                const auto m_bot = live_stream.build_chunk_mesh(c_flood_hole.x, c_flood_hole.y - 1, c_flood_hole.z, 0u);
                CHECK(!m_top.water_vertices.empty() && !m_top.water_indices.empty());
                CHECK(!m_bot.water_vertices.empty() && !m_bot.water_indices.empty());
                float min_wy_top = 100.0f;
                for (const auto& wv : m_top.water_vertices)
                    min_wy_top = std::min(min_wy_top, wv.y);
                float max_wy_bot = -100.0f;
                for (const auto& wv : m_bot.water_vertices)
                    max_wy_bot = std::max(max_wy_bot, wv.y);
                CHECK_MSG(min_wy_top <= -0.25f, "Flooded hole missing plunging 3D waterfall curtain! min_wy_top=" +
                                                    std::to_string(min_wy_top));
                CHECK_MSG(max_wy_bot >= 32.7f,
                          "Lower chunk below flooded hole missing incoming 3D waterfall column! max_wy_bot=" +
                              std::to_string(max_wy_bot));
            }

            // B. Hostile Predator (Blind Echo Stalker) melee combat & Bioluminescent Flora harvest in (0, 0, -1)
            {
                runtime::InfiniteWorldStreamer pred_stream(seed, 1u, 16u, 320u);
                float ppx = 16.384f, ppy = 12.4f, ppz = 16.384f;
                constexpr ChunkCoord3D c_fl{0, 0, 0};
                const auto pp_fl = pred_stream.ensure_plan(c_fl.x, c_fl.y, c_fl.z);
                CHECK(pp_fl && pp_fl->archetype != runtime::ChunkArchetype::SubterraneanSettlement);
                pred_stream.teleport_to_chunk(c_fl.x, c_fl.y, c_fl.z, ppx, ppy, ppz, false);
                pred_stream.flush_streaming();
                float fl_lx = 10.5f, fl_ly = 11.15f, fl_lz = 11.7f;
                bool found_fl = false;
                for (const auto& e : pred_stream.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_fl && e.kind == runtime::InteractiveKind::HarvestableFlora) {
                        fl_lx = static_cast<float>(e.pos_mm.x - c_fl.x * kChunkExtentMm) * 0.001f;
                        fl_ly = static_cast<float>(e.pos_mm.y - c_fl.y * kChunkExtentMm) * 0.001f + 0.55f;
                        fl_lz = static_cast<float>(e.pos_mm.z - c_fl.z * kChunkExtentMm) * 0.001f;
                        found_fl = true;
                        break;
                    }
                }
                CHECK(found_fl);
                pred_stream.teleport_to_chunk(c_fl.x, c_fl.y, c_fl.z, ppx, ppy, ppz, false);
                pred_stream.flush_streaming();
                runtime::FpsControllerState fctrl{};
                const auto ir_fl = pred_stream.try_interact(fl_lx + 1.4f, fl_ly, fl_lz, -1.0f, 0.0f, 0.0f, &fctrl);
                CHECK_MSG(ir_fl.triggered && ir_fl.item_collected && fctrl.collected_flora == 1u,
                          "Failed to harvest Bioluminescent Glow-Fungus Grove");

                constexpr ChunkCoord3D c_st{1, 0, 0};
                pred_stream.teleport_to_chunk(c_st.x, c_st.y, c_st.z, ppx, ppy, ppz, false);
                pred_stream.flush_streaming();
                float st_lx = 14.8f, st_ly = 11.3f, st_lz = 14.9f;
                bool found_st = false;
                for (const auto& e : pred_stream.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_st && e.kind == runtime::InteractiveKind::HostilePredator &&
                        e.subtype == 0u) {
                        st_lx = static_cast<float>(e.pos_mm.x - c_st.x * kChunkExtentMm) * 0.001f;
                        st_ly = static_cast<float>(e.pos_mm.y - c_st.y * kChunkExtentMm) * 0.001f + 0.72f;
                        st_lz = static_cast<float>(e.pos_mm.z - c_st.z * kChunkExtentMm) * 0.001f;
                        found_st = true;
                        break;
                    }
                }
                CHECK(found_st);
                pred_stream.teleport_to_chunk(c_st.x, c_st.y, c_st.z, ppx, ppy, ppz, false);
                pred_stream.flush_streaming();
                runtime::FpsControllerState cctrl{};
                // First strike enters Windup (zero instant damage!), then advancing combat_clock_ms into ActiveArc
                // delivers melee hits (AP5-B7)
                const auto hr_windup =
                    pred_stream.strike_survey_hammer(st_lx + 1.7f, st_ly, st_lz, -1.0f, 0.0f, 0.0f, false, cctrl);
                CHECK_MSG(hr_windup.pending_windup && !hr_windup.hit_enemy && cctrl.defeated_predators == 0u,
                          "Survey hammer melee must enter Windup before delivering ActiveArc hit (AP5-B7)");
                bool hit_any = false, defeated = false;
                for (int h_idx = 0; h_idx < 3; ++h_idx) {
                    const float step_in = static_cast<float>(h_idx) * 0.85f;
                    // Advance past Windup (180 ms) into ActiveArc (180..320 ms)
                    if (h_idx > 0) {
                        cctrl.combat_clock_ms += 600; // Finish prior recovery -> Idle
                        (void)pred_stream.strike_survey_hammer(st_lx + 1.7f - step_in, st_ly, st_lz, -1.0f, 0.0f, 0.0f,
                                                               false, cctrl);
                    }
                    cctrl.combat_clock_ms += 200;
                    physics::PhysicsWorld::step_combat_swing(
                        cctrl.hammer_combat_state, WorldTime{cctrl.combat_clock_ms * kTicksPerMillisecond}, false);
                    CHECK(cctrl.hammer_combat_state.phase == physics::CombatPhase::ActiveArc);
                    const auto hr_e = pred_stream.strike_survey_hammer(st_lx + 1.7f - step_in, st_ly, st_lz, -1.0f,
                                                                       0.0f, 0.0f, false, cctrl);
                    if (hr_e.hit_enemy) hit_any = true;
                    if (hr_e.defeated_enemy) defeated = true;
                }
                CHECK_MSG(hit_any && defeated && cctrl.defeated_predators >= 1u,
                          "Survey hammer ActiveArc melee failed to hit/defeat Echo Stalker");
            }

            // C. Concealed SecretHollowVault (< 1.8m acoustic hollow-wall probe + live excavation breach)
            // Fixed chunk (pre-PR #29 was {0,0,0} before causal archetype placement; see 3.2.1 PR #58).
            constexpr ChunkCoord3D c_sv{0, -1, 1};
            live_stream.teleport_to_chunk(c_sv.x, c_sv.y, c_sv.z, px, py, pz, false);
            live_stream.flush_streaming();
            const auto p_sv = live_stream.ensure_plan(c_sv.x, c_sv.y, c_sv.z);
            CHECK_MSG(p_sv->has_secret_vault, "Expected causal AncientDungeon SecretHollowVault");
            if (p_sv->has_secret_vault) {
                const float ddx = p_sv->secret_vault_lx - p_sv->hub_lx;
                const float ddz = p_sv->secret_vault_lz - p_sv->hub_lz;
                float dir_x = 0.0f, dir_z = 0.0f;
                float probe_x = p_sv->secret_vault_lx, probe_z = p_sv->secret_vault_lz;
                if (std::fabs(ddx) > std::fabs(ddz)) {
                    dir_x = (ddx > 0.0f) ? 1.0f : -1.0f;
                    probe_x = p_sv->hub_lx + dir_x * (p_sv->hub_rx * 0.78f - 1.15f);
                } else {
                    dir_z = (ddz > 0.0f) ? 1.0f : -1.0f;
                    probe_z = p_sv->hub_lz + dir_z * (p_sv->hub_rz * 0.78f - 1.15f);
                }
                const float probe_y = p_sv->floor_ly + 1.55f;
                runtime::FpsControllerState vctrl{};
                const auto hr_probe =
                    live_stream.strike_survey_hammer(probe_x, probe_y, probe_z, dir_x, 0.0f, dir_z, false, vctrl);
                CHECK_MSG(
                    hr_probe.hit_rock && hr_probe.hollow_behind && hr_probe.wall_thickness_m < 1.8f,
                    "Acoustic hammer tap failed to detect thin hollow wall in front of SecretHollowVault! report=" +
                        hr_probe.report);

                (void)live_stream.strike_survey_hammer(probe_x, probe_y, probe_z, dir_x, 0.0f, dir_z, true, vctrl);
                (void)live_stream.strike_survey_hammer(probe_x + dir_x * 0.65f, probe_y, probe_z + dir_z * 0.65f, dir_x,
                                                       0.0f, dir_z, true, vctrl);
                const float mid_wall_x =
                    p_sv->hub_lx + dir_x * ((dir_x != 0.0f) ? (p_sv->hub_rx * 0.78f + 0.44f) : ddx);
                const float mid_wall_z =
                    p_sv->hub_lz + dir_z * ((dir_z != 0.0f) ? (p_sv->hub_rz * 0.78f + 0.44f) : ddz);
                const float d_breach = live_stream.eval_local_sdf(mid_wall_x, probe_y, mid_wall_z);
                CHECK_MSG(d_breach > 0.05f, "Excavating thin wall did not open breach into SecretHollowVault! d=" +
                                                std::to_string(d_breach));

                // D. Anchor steel piton + taut guideline cord & inspect gyroscopic survey transit.
                const float rev_x = (dir_x != 0.0f) ? -dir_x : 0.0f;
                const float rev_z = (dir_z != 0.0f) ? -dir_z : 0.0f;
                const float wall_opp_x = p_sv->hub_lx + rev_x * (p_sv->hub_rx * 0.78f - 1.2f);
                const float wall_opp_z = p_sv->hub_lz + rev_z * (p_sv->hub_rz * 0.78f - 1.2f);
                CHECK(live_stream.anchor_guideline_piton(wall_opp_x, probe_y, wall_opp_z, rev_x, 0.0f, rev_z));
                const std::string transit_str =
                    live_stream.inspect_survey_transit(p_sv->hub_lx, probe_y, p_sv->hub_lz, 0.5f, 0.0f);
                CHECK(transit_str.find("[TRANSIT]") != std::string::npos &&
                      transit_str.find("SF") != std::string::npos);
                const auto env_s =
                    live_stream.sample_local_environment(p_sv->hub_lx, probe_y, p_sv->hub_lz, vctrl, 0.0f);
                CHECK(env_s.o2_pct > 18.0f && env_s.safety_factor > 0.5f);
            }
        }

        // 3.13 Smooth Non-Jumpy A* NPC Kinematics, Player Death/Respawn, & Epistemic Checkpoint Breadcrumb/Beacon
        {
            // A. Prove NPCs, Predators & Fauna NEVER teleport/snap position or yaw even under rapid footstep/alert
            // transitions.
            runtime::InfiniteWorldStreamer nav_stream(seed, 1u, 16u, 320u);
            float npx = 16.384f, npy = 12.4f, npz = 16.384f;
            nav_stream.teleport_to_chunk(0, 0, 0, npx, npy, npz, false);
            nav_stream.flush_streaming();
            (void)nav_stream.ensure_plan(0, 0, -1); // Include EchoStalker in (0,0,-1)

            auto snap0 = nav_stream.snapshot_entities();
            float max_npc_jump = 0.0f;
            float max_npc_dyaw = 0.0f;
            float total_npc_travel = 0.0f;
            runtime::FpsControllerState nctrl{};

            for (int step_k = 0; step_k < 160; ++step_k) {
                // Deliberately alternate loud footsteps & player distance across the alert threshold.
                nctrl.footstep_this_frame = ((step_k % 3) == 0);
                nctrl.vx = nctrl.footstep_this_frame ? 4.2f : 0.0f;
                const float test_cam_x = (step_k < 50) ? 24.5f : ((step_k < 95) ? 18.2f : 25.0f);
                nav_stream.step_living_entities(test_cam_x, npy, 15.0f, nctrl, 0.025f);
                auto snap1 = nav_stream.snapshot_entities();
                for (std::size_t ei = 0; ei < snap0.size() && ei < snap1.size(); ++ei) {
                    if (snap0[ei].id != snap1[ei].id || !snap1[ei].active) continue;
                    if (snap1[ei].kind == runtime::InteractiveKind::NpcExplorer ||
                        snap1[ei].kind == runtime::InteractiveKind::HostilePredator ||
                        snap1[ei].kind == runtime::InteractiveKind::FaunaCreature) {
                        const float sdx = static_cast<float>(snap1[ei].pos_mm.x - snap0[ei].pos_mm.x) * 0.001f;
                        const float sdy = static_cast<float>(snap1[ei].pos_mm.y - snap0[ei].pos_mm.y) * 0.001f;
                        const float sdz = static_cast<float>(snap1[ei].pos_mm.z - snap0[ei].pos_mm.z) * 0.001f;
                        const float d_step = std::sqrt(sdx * sdx + sdy * sdy + sdz * sdz);
                        const float dyaw = std::fabs(std::atan2(std::sin(snap1[ei].yaw - snap0[ei].yaw),
                                                                std::cos(snap1[ei].yaw - snap0[ei].yaw)));
                        if (snap1[ei].kind != runtime::InteractiveKind::FaunaCreature) {
                            max_npc_jump = std::max(max_npc_jump, d_step);
                            max_npc_dyaw = std::max(max_npc_dyaw, dyaw);
                        }
                        if (snap1[ei].kind == runtime::InteractiveKind::NpcExplorer &&
                            snap1[ei].home_chunk == ChunkCoord3D{0, 0, 0}) {
                            total_npc_travel += d_step;
                        }
                    }
                }
                snap0 = std::move(snap1);
            }
            CHECK_MSG(max_npc_jump < 0.20f,
                      "NPC/Predator position jumped discontinuously! max_npc_jump=" + std::to_string(max_npc_jump));
            CHECK_MSG(max_npc_dyaw < 0.25f,
                      "NPC/Predator yaw snapped discontinuously! max_npc_dyaw=" + std::to_string(max_npc_dyaw));
            CHECK_MSG(total_npc_travel > 0.85f,
                      "NPC failed to walk smoothly along A* patrol! travel=" + std::to_string(total_npc_travel));

            // B. Epistemic Checkpoint Breadcrumb & Explored-Only Return Beacon + C. Lethal Health & Checkpoint Respawn.
            runtime::InfiniteWorldStreamer bc_stream(seed, 1u, 32u, 320u);
            float bx = 16.384f, by = 12.4f, bz = 16.384f;
            bc_stream.teleport_to_chunk(0, 0, 0, bx, by, bz, false);
            bc_stream.flush_streaming();
            const auto p0_bc = bc_stream.ensure_plan(0, 0, 0);
            bx = p0_bc->portal_n_u - 0.5f;
            bz = 11.8f;
            by = p0_bc->floor_ly + 1.68f;
            runtime::FpsControllerState bctrl{};
            const float bc_start_x = bx, bc_start_z = bz;

            // Place Checkpoint Breadcrumb at (bc_start_x, by, bc_start_z)
            const auto bc_res = bc_stream.place_checkpoint_breadcrumb(bx, by, bz, bctrl, 0.0f);
            CHECK(bc_res.placed && bc_stream.has_checkpoint_breadcrumb());

            // Epistemic Honesty Test: Teleport to distant UNEXPLORED chunk (3, 0, 3) without walking there.
            // Activating the Beacon MUST NOT fabricate a path through unexplored solid rock.
            float ux = 16.384f, uy = 12.4f, uz = 16.384f;
            bc_stream.teleport_to_chunk(3, 0, 3, ux, uy, uz, false);
            bc_stream.flush_streaming();
            const auto bs_unexplored = bc_stream.set_breadcrumb_beacon_active(true, ux, uy, uz, bctrl, 0.0f);
            CHECK_MSG(!bs_unexplored.path_found && bc_stream.active_beacon_waypoint_count() == 0u,
                      "Beacon cheated across unexplored space from (3,0,3) to (0,0,0)!");
            (void)bc_stream.set_breadcrumb_beacon_active(false, ux, uy, uz, bctrl, 0.0f);

            // Return to Breadcrumb in (0,0,0) and physically walk North down the vaulted stone gallery.
            bc_stream.teleport_to_chunk(0, 0, 0, bx, by, bz, false);
            bc_stream.flush_streaming();
            bx = bc_start_x;
            bz = bc_start_z;
            by = p0_bc->floor_ly + 1.68f;
            for (int step_w = 0; step_w < 80; ++step_w) {
                const float wx = (step_w < 40) ? 0.25f : -0.20f;
                const float wz = -1.0f;
                bc_stream.step_fps_controller(bx, by, bz, bctrl, wx, wz, 0.0f, false, false, false, false, 0.025f, 0.0f,
                                              0.0f);
            }
            const float walked_dist = std::hypot(bx - bc_start_x, bz - bc_start_z);
            CHECK_MSG(walked_dist > 4.5f, "Player walk test did not move far enough: " + std::to_string(walked_dist));

            const auto bs_explored = bc_stream.set_breadcrumb_beacon_active(true, bx, by, bz, bctrl, 2.4f);
            CHECK_MSG(bs_explored.active && bs_explored.path_found && bs_explored.waypoint_count >= 5u &&
                          bs_explored.path_length_m >= 4.0f,
                      "Beacon failed to compute glowing return path over explored space! msg=" + bs_explored.message);

            // Verify 3D Waystone + Glowing Chevron Trail emit geometry & guide lights in build_render_scene.
            std::vector<render::GpuPresentationVertex> r_verts;
            std::vector<std::uint32_t> r_idx;
            render::SceneLightsUbo r_lights{};
            bc_stream.build_render_scene(1.5f, bx, by, bz, 0.0f, 0.0f, 0.0f, 0.0f, r_verts, r_idx, r_lights);
            CHECK(!r_verts.empty() && r_lights.meta[0] >= 3.0f);

            // C. Inflict lethal damage -> verify death state -> step collapse timer -> verify automatic Checkpoint
            // Respawn.
            bc_stream.apply_player_damage(bctrl, 140.0f, "Lethal fall test");
            CHECK(bctrl.is_dead && bctrl.just_died_this_frame && bctrl.health_hp == 0.0f && bctrl.death_count == 1u);
            bool saw_respawn_flag = false;
            for (int d_step = 0; d_step < 75; ++d_step) {
                bc_stream.step_fps_controller(bx, by, bz, bctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.025f);
                if (bctrl.just_respawned_this_frame) saw_respawn_flag = true;
            }
            const float respawn_err = std::hypot(bx - bc_start_x, bz - bc_start_z);
            CHECK_MSG(!bctrl.is_dead && saw_respawn_flag && bctrl.health_hp == 100.0f && respawn_err < 0.25f,
                      "Player failed to respawn at Checkpoint Breadcrumb! respawn_err=" + std::to_string(respawn_err));

            // D. Operable Counterweight Hoist Cage Lift in causal DelverMine vertical shaft (§10.3)
            {
                runtime::InfiniteWorldStreamer h_stream(seed, 1u, 16u, 320u);
                // Fixed chunk (pre-PR #29 was {2,0,3} before causal archetype placement; see 3.2.1 PR #58).
                constexpr ChunkCoord3D c_hoist{3, -3, -1};
                float hx = 16.384f, hy = 12.4f, hz = 16.384f;
                h_stream.teleport_to_chunk(c_hoist.x, c_hoist.y, c_hoist.z, hx, hy, hz, false);
                h_stream.flush_streaming();
                const auto p4 = h_stream.ensure_plan(c_hoist.x, c_hoist.y, c_hoist.z);
                CHECK(p4->archetype == runtime::ChunkArchetype::DelverMine && p4->portal_down && p4->has_mine_plan &&
                      p4->mine_plan_v3.base.has_counterweight_hoist);
                float h_lx = p4->down_shaft_lx + 1.4f;
                float h_lz = p4->down_shaft_lz;
                float h_ly = p4->floor_ly + 1.10f;
                bool found_hoist = false;
                for (const auto& e : h_stream.snapshot_entities()) {
                    if (e.active && e.kind == runtime::InteractiveKind::HoistLift && e.home_chunk == c_hoist) {
                        h_lx = static_cast<float>(e.pos_mm.x - c_hoist.x * kChunkExtentMm) * 0.001f + 1.4f;
                        h_ly = static_cast<float>(e.pos_mm.y - c_hoist.y * kChunkExtentMm) * 0.001f + 1.10f;
                        h_lz = static_cast<float>(e.pos_mm.z - c_hoist.z * kChunkExtentMm) * 0.001f;
                        found_hoist = true;
                        break;
                    }
                }
                CHECK(found_hoist);
                runtime::FpsControllerState hctrl{};
                const auto hir = h_stream.try_interact(h_lx, h_ly, h_lz, -1.0f, -0.25f, 0.0f, &hctrl);
                CHECK(hir.triggered && hir.kind == runtime::InteractiveKind::HoistLift && hir.gate_toggled);
                for (int s = 0; s < 35; ++s) {
                    h_stream.step_living_entities(h_lx, h_ly, h_lz, hctrl, 0.025f);
                }
                float hoist_drop = 0.0f;
                const std::int64_t floor_mm =
                    p4->coord.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(p4->floor_ly * 1000.0));
                for (const auto& e : h_stream.snapshot_entities()) {
                    if (e.kind == runtime::InteractiveKind::HoistLift && e.home_chunk == c_hoist) {
                        hoist_drop = static_cast<float>(floor_mm - e.pos_mm.y) * 0.001f;
                    }
                }
                CHECK_MSG(hoist_drop > 2.2f,
                          "HoistLift failed to descend smoothly down shaft! drop=" + std::to_string(hoist_drop));
            }

            // E. Telegraphed Stone Pressure Plate Trap: Crouch-Safe, Standing-Triggered & Piton-Wedgeable (§10.2)
            {
                runtime::InfiniteWorldStreamer t_stream(seed, 1u, 16u, 320u);
                float tx = 16.384f, ty = 12.4f, tz = 16.384f;
                constexpr ChunkCoord3D c_tr{1, 0, -2};
                const auto pt_tr = t_stream.ensure_plan(c_tr.x, c_tr.y, c_tr.z);
                CHECK(pt_tr && pt_tr->archetype == runtime::ChunkArchetype::AncientDungeon);
                t_stream.teleport_to_chunk(c_tr.x, c_tr.y, c_tr.z, tx, ty, tz, false);
                t_stream.flush_streaming();
                float trap_lx = 13.5f, trap_ly = 11.7f, trap_lz = 19.9f;
                bool found_tr = false;
                for (const auto& e : t_stream.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_tr && e.kind == runtime::InteractiveKind::PressureTrap) {
                        trap_lx = static_cast<float>(e.pos_mm.x - c_tr.x * kChunkExtentMm) * 0.001f;
                        trap_ly = static_cast<float>(e.pos_mm.y - c_tr.y * kChunkExtentMm) * 0.001f;
                        trap_lz = static_cast<float>(e.pos_mm.z - c_tr.z * kChunkExtentMm) * 0.001f;
                        found_tr = true;
                        break;
                    }
                }
                CHECK(found_tr);
                t_stream.teleport_to_chunk(c_tr.x, c_tr.y, c_tr.z, tx, ty, tz, false);
                t_stream.flush_streaming();
                const auto pm1 = t_stream.ensure_plan(c_tr.x, c_tr.y, c_tr.z);
                runtime::FpsControllerState tctrl{};
                tctrl.crouching = true;
                tctrl.eye_height_m = 1.12f;
                runtime::LivingWorldAudioEvents tev{};
                t_stream.step_living_entities(trap_lx, trap_ly + 1.12f, trap_lz, tctrl, 0.025f, nullptr, nullptr, &tev);
                CHECK(!tev.trap_triggered && tctrl.health_hp == 100.0f); // Crouching sneaks safely across.

                tctrl.crouching = false;
                tctrl.eye_height_m = 1.68f;
                t_stream.step_living_entities(trap_lx, pm1->floor_ly + 1.68f, trap_lz, tctrl, 0.025f, nullptr, nullptr,
                                              &tev);
                CHECK(tev.trap_triggered && tctrl.health_hp < 85.0f); // Standing weight triggers dart trap.

                const auto dis =
                    t_stream.try_interact(trap_lx, pm1->floor_ly + 1.68f, trap_lz - 1.2f, 0.0f, -0.65f, 0.76f, &tctrl);
                CHECK(dis.triggered && dis.kind == runtime::InteractiveKind::PressureTrap);
                tctrl.health_hp = 100.0f;
                tev = {};
                t_stream.step_living_entities(trap_lx, pm1->floor_ly + 1.68f, trap_lz, tctrl, 0.05f, nullptr, nullptr,
                                              &tev);
                CHECK(!tev.trap_triggered && tctrl.health_hp == 100.0f); // Permanently wedged flush.
            }

            // F. Continuous Sluice Surge Wave & G. Hoek-Brown Over-Mining Roof Collapse (§8.1, §9.3.1)
            {
                runtime::InfiniteWorldStreamer m_stream(seed, 1u, 16u, 320u);
                float mx = 16.384f, my = 12.4f, mz = 16.384f;
                m_stream.teleport_to_chunk(c_flood0.x, c_flood0.y, c_flood0.z, mx, my, mz, false);
                m_stream.flush_streaming();
                const auto pgrotto = m_stream.ensure_plan(c_flood0.x, c_flood0.y, c_flood0.z);
                const float base_wy = m_stream.effective_chunk_water_ly(*pgrotto);
                float sl_lx = pgrotto->hub_lx - 5.4f, sl_ly = pgrotto->floor_ly + 1.68f, sl_lz = pgrotto->hub_lz - 4.8f;
                for (const auto& e : m_stream.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_flood0 && e.kind == runtime::InteractiveKind::SluiceWheel) {
                        sl_lx = static_cast<float>(e.pos_mm.x - c_flood0.x * kChunkExtentMm) * 0.001f;
                        sl_ly = static_cast<float>(e.pos_mm.y - c_flood0.y * kChunkExtentMm) * 0.001f + 1.15f;
                        sl_lz = static_cast<float>(e.pos_mm.z - c_flood0.z * kChunkExtentMm) * 0.001f;
                        break;
                    }
                }
                runtime::FpsControllerState mctrl{};
                const auto sir = m_stream.try_interact(sl_lx, sl_ly - 0.5f, sl_lz - 1.2f, 0.0f, -0.3f, 0.95f, &mctrl);
                CHECK(sir.triggered && sir.kind == runtime::InteractiveKind::SluiceWheel);
                m_stream.step_living_entities(sl_lx, sl_ly, sl_lz, mctrl, 0.05f);
                const float mid_wy = m_stream.effective_chunk_water_ly(*pgrotto);
                CHECK(mid_wy > base_wy + 0.005f && mid_wy < base_wy + 0.40f); // Smooth progressive surge wave.

                // Over-excavate rock wall in fixed dry DelverMine with a marginal Hoek-Brown span until collapse &
                // talus (pre-PR #30 was c_mine0 {-2,-1,1}, which became wet after Part 5 geology; see 3.2.1 PR #58).
                // Pinned to 1 single named hammer blow (Work Item 6, no search loop).
                constexpr ChunkCoord3D c_mine_dry{-1, 0, 0};
                const auto rules_g = *config::resolve_rule_stack("determinism_reference", seed);
                world::World w_mine = world::World::create(seed, rules_g);
                m_stream.set_attached_world(&w_mine);
                const auto pmine_dry = m_stream.ensure_plan(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z);
                CHECK_MSG(pmine_dry && pmine_dry->archetype == runtime::ChunkArchetype::DelverMine &&
                              !pmine_dry->has_water,
                          "Expected fixed chunk {-1,0,0} to be a dry DelverMine");
                m_stream.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, mx, my, mz, false);
                m_stream.flush_streaming();
                {
                    world::StructuralSpan sp{};
                    sp.id = StableId{0x3116ull, 1ull};
                    sp.chunk = c_mine_dry;
                    sp.center_mm = Vec3Mm{c_mine_dry.x * kChunkExtentMm + 16'384LL, 12'000LL, 16'384LL};
                    sp.rock_unit_id = 2u;
                    sp.gsi = 55;
                    sp.sigma_ci_mpa = 55;
                    sp.density_kg_m3 = 2600;
                    sp.span_mm = 7'000;
                    sp.arch_thickness_mm = 1'800;
                    sp.depth_m = 200;
                    sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
                    w_mine.Rho.spans.erase(std::remove_if(w_mine.Rho.spans.begin(), w_mine.Rho.spans.end(),
                                                          [&](const auto& s) { return s.chunk == c_mine_dry; }),
                                           w_mine.Rho.spans.end());
                    w_mine.Rho.spans.push_back(sp);
                }
                constexpr float wdx_m = 0.70710678f, wdz_m = -0.70710678f;
                constexpr float kMineWallOffsetM = 9.8f;
                const float mwx = pmine_dry->hub_lx + wdx_m * kMineWallOffsetM;
                const float mwy = pmine_dry->floor_ly + 1.55f;
                const float mwz = pmine_dry->hub_lz + wdz_m * kMineWallOffsetM;
                const auto hr_col = m_stream.strike_survey_hammer(mwx, mwy, mwz, wdx_m, 0.0f, wdz_m, true, mctrl);
                CHECK_MSG(hr_col.carved_voxel && hr_col.triggered_collapse,
                          "Single named excavation blow on marginal span failed to trigger Hoek-Brown collapse! "
                          "carved=" +
                              std::to_string(hr_col.carved_voxel ? 1 : 0) +
                              " sf=" + std::to_string(hr_col.post_strike_sf) + " last=" + hr_col.report);
                m_stream.set_attached_world(nullptr);
            }

            // H. Adversarial Live XPBD Hanging Lantern Swing, Stacked Crates, River Current Drag, Thermoregulation &
            // Timber Shoring (§8.1, §9.3, §12.1)
            {
                runtime::InfiniteWorldStreamer p_stream(seed, 1u, 16u, 320u);
                float p_lx = 16.384f, p_ly = 12.4f, p_lz = 16.384f;
                p_stream.teleport_to_chunk(c_dng0.x, c_dng0.y, c_dng0.z, p_lx, p_ly, p_lz, false);
                p_stream.flush_streaming();
                const auto props0 = p_stream.snapshot_physics_props();
                const runtime::LivePhysicsProp* lamp_ptr = nullptr;
                int crate_cnt = 0;
                for (const auto& pp : props0) {
                    if (pp.home_chunk == c_dng0) {
                        if (pp.kind == runtime::PhysicsPropKind::HangingLantern)
                            lamp_ptr = &pp;
                        else if (pp.kind == runtime::PhysicsPropKind::SupplyCrate)
                            ++crate_cnt;
                    }
                }
                CHECK_MSG(lamp_ptr != nullptr && lamp_ptr->has_tether && crate_cnt >= 2,
                          "AncientDungeon failed to spawn XPBD HangingLantern + 2 stacked SupplyCrates!");

                if (lamp_ptr) {
                    const Vec3Mm orig_pos = lamp_ptr->body.pos_mm;
                    const float l_lx = static_cast<float>(orig_pos.x - c_dng0.x * kChunkExtentMm) * 0.001f;
                    const float l_ly = static_cast<float>(orig_pos.y - c_dng0.y * kChunkExtentMm) * 0.001f;
                    const float l_lz = static_cast<float>(orig_pos.z - c_dng0.z * kChunkExtentMm) * 0.001f;
                    runtime::FpsControllerState pctrl{};
                    const auto h_res = p_stream.strike_survey_hammer(l_lx, l_ly - 0.45f, l_lz + 0.65f, 0.0f, 0.54f,
                                                                     -0.84f, false, pctrl);
                    CHECK_MSG(h_res.hit_prop, "Survey hammer failed to strike XPBD HangingLantern: " + h_res.report);

                    for (int s = 0; s < 16; ++s) {
                        p_stream.step_living_entities(l_lx, l_ly - 1.2f, l_lz + 2.0f, pctrl, 0.025f);
                    }
                    Vec3Mm swung_pos = orig_pos;
                    Vec3Mm anch_mm{};
                    std::int32_t rest_mm = 1350;
                    for (const auto& pp : p_stream.snapshot_physics_props()) {
                        if (pp.body.id == lamp_ptr->body.id) {
                            swung_pos = pp.body.pos_mm;
                            anch_mm = pp.tether.world_anchor_mm;
                            rest_mm = pp.tether.rest_length_mm;
                            break;
                        }
                    }
                    const double disp_mm = std::hypot(static_cast<double>(swung_pos.x - orig_pos.x),
                                                      static_cast<double>(swung_pos.z - orig_pos.z));
                    const double chain_d =
                        std::sqrt(static_cast<double>((swung_pos.x - anch_mm.x) * (swung_pos.x - anch_mm.x)) +
                                  static_cast<double>((swung_pos.y - anch_mm.y) * (swung_pos.y - anch_mm.y)) +
                                  static_cast<double>((swung_pos.z - anch_mm.z) * (swung_pos.z - anch_mm.z)));
                    CHECK_MSG(disp_mm > 65.0 && chain_d <= static_cast<double>(rest_mm) + 25.0,
                              "XPBD HangingLantern failed pendulum constraint! disp_mm=" + std::to_string(disp_mm) +
                                  " chain_d=" + std::to_string(chain_d));
                }

                // Constructive Timber Shoring (+0.60 Hoek-Brown SF)
                runtime::FpsControllerState sctrl{};
                const float sf_before = p_stream.sample_local_environment(p_lx, p_ly, p_lz, sctrl, 0.0f).safety_factor;
                std::string sh_status;
                CHECK_MSG(p_stream.erect_timber_shoring(p_lx, p_ly, p_lz, 0.0f, -1.0f, &sh_status),
                          "Failed to erect timber shoring: " + sh_status);
                const float sf_after = p_stream.sample_local_environment(p_lx, p_ly, p_lz, sctrl, 0.0f).safety_factor;
                CHECK(p_stream.shoring_post_count(c_dng0) == 1u);
                CHECK_MSG(sf_after >= sf_before + 0.55f, "Timber shoring failed to increase Hoek-Brown SF!");

                // Hydrodynamic Mill-River Current Drag in causal SubterraneanSettlement
                p_stream.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, p_lx, p_ly, p_lz, false);
                p_stream.flush_streaming();
                const auto pset = p_stream.ensure_plan(c_settle0.x, c_settle0.y, c_settle0.z);
                float rx_l = pset->hub_lx - 4.8f; // Upstream West of arched bridge
                float rz_l = pset->hub_lz;
                float ry_l = (pset->water_ly - 0.65f) + 1.68f;
                runtime::FpsControllerState rctrl{};
                for (int s = 0; s < 20; ++s) {
                    p_stream.step_fps_controller(rx_l, ry_l, rz_l, rctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                 0.025f);
                }
                CHECK_MSG(rctrl.in_water && rctrl.vx > 0.06f && rctrl.wetness > 30.0f && rctrl.body_temp_c < 37.0f,
                          "Settlement millrace failed to apply Eastward hydrodynamic drag & cold-water "
                          "thermoregulation! vx=" +
                              std::to_string(rctrl.vx) + " wet=" + std::to_string(rctrl.wetness));

                // Radiant Brazier Drying & Re-Warming in causal AncientDungeon
                const float chilled_temp = rctrl.body_temp_c;
                const float soaked_wet = rctrl.wetness;
                p_stream.teleport_to_chunk(c_dng0.x, c_dng0.y, c_dng0.z, p_lx, p_ly, p_lz, false);
                p_stream.flush_streaming();
                const auto p0_warm = p_stream.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
                float wx_l = p0_warm->hub_lx - 2.6f; // Next to lit dungeon brazier at (-3.4, -3.2)
                float wz_l = p0_warm->hub_lz - 2.6f;
                float wy_l = p0_warm->floor_ly + 1.68f;
                for (int s = 0; s < 40; ++s) {
                    p_stream.step_fps_controller(wx_l, wy_l, wz_l, rctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                 0.05f);
                }
                CHECK_MSG(rctrl.wetness < soaked_wet - 5.0f && rctrl.body_temp_c > chilled_temp,
                          "Radiant brazier failed to dry clothing & warm core body temperature!");
            }
        }
    }

    // 3.15 Surface Nets Closed 2-Manifold Topology, Non-Degenerate Triangles & Cross-Thread Mesh Identity
    {
        auto enclosed_sphere_sdf = [](Vec3Mm g_mm) -> float {
            const float dx = static_cast<float>(g_mm.x - 16'384LL) * 0.001f;
            const float dy = static_cast<float>(g_mm.y - 16'384LL) * 0.001f;
            const float dz = static_cast<float>(g_mm.z - 16'384LL) * 0.001f;
            return std::sqrt(dx * dx + dy * dy + dz * dz) - 7.5f;
        };

        for (std::uint8_t lod : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}}) {
            const auto sm =
                geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, lod, enclosed_sphere_sdf);
            CHECK(!sm.vertices.empty() && !sm.indices.empty() && (sm.indices.size() % 3u) == 0u);

            bool all_finite_unit = true;
            for (const auto& v : sm.vertices) {
                const float nl = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
                if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(nl) ||
                    std::fabs(nl - 1.0f) > 1e-3f) {
                    all_finite_unit = false;
                    break;
                }
            }
            CHECK_MSG(all_finite_unit, "Non-finite vertex or non-unit normal at LOD" + std::to_string(lod));

            bool no_degenerate_tris = true;
            std::map<std::pair<std::uint32_t, std::uint32_t>, int> half_edges;
            for (std::size_t t = 0; t + 2u < sm.indices.size(); t += 3u) {
                const std::uint32_t i0 = sm.indices[t + 0u];
                const std::uint32_t i1 = sm.indices[t + 1u];
                const std::uint32_t i2 = sm.indices[t + 2u];
                if (i0 == i1 || i1 == i2 || i2 == i0 || i0 >= sm.vertices.size() || i1 >= sm.vertices.size() ||
                    i2 >= sm.vertices.size()) {
                    no_degenerate_tris = false;
                    break;
                }
                const auto& a = sm.vertices[i0];
                const auto& b = sm.vertices[i1];
                const auto& c = sm.vertices[i2];
                const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
                const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
                const float cx = e1y * e2z - e1z * e2y;
                const float cy = e1z * e2x - e1x * e2z;
                const float cz = e1x * e2y - e1y * e2x;
                const float area2 = std::sqrt(cx * cx + cy * cy + cz * cz);
                if (!std::isfinite(area2) || area2 <= 1e-6f) {
                    no_degenerate_tris = false;
                    break;
                }
                if (lod == 0u) {
                    ++half_edges[{i0, i1}];
                    ++half_edges[{i1, i2}];
                    ++half_edges[{i2, i0}];
                }
            }
            CHECK_MSG(no_degenerate_tris, "Degenerate triangle detected at LOD" + std::to_string(lod));

            if (lod == 0u) {
                bool closed_manifold = !half_edges.empty();
                for (const auto& [he, cnt] : half_edges) {
                    auto twin = half_edges.find({he.second, he.first});
                    if (cnt != 1 || twin == half_edges.end() || twin->second != 1) {
                        closed_manifold = false;
                        break;
                    }
                }
                CHECK_MSG(closed_manifold,
                          "Enclosed LOD0 Surface Nets sphere failed closed 2-manifold half-edge pairing");
            }
        }

        // Cross-thread determinism for full chunk mesh extraction (1 thread vs 4 threads), including
        // SubterraneanSettlement (0,0,1).
        runtime::InfiniteWorldStreamer st1(seed, 1u);
        runtime::InfiniteWorldStreamer st4(seed, 4u);
        for (const ChunkCoord3D cc : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, 0, -1}, ChunkCoord3D{0, 0, 1}}) {
            for (std::uint8_t lod : {std::uint8_t{0}, std::uint8_t{1}}) {
                const auto m1 = st1.build_chunk_mesh(cc.x, cc.y, cc.z, lod);
                const auto m4 = st4.build_chunk_mesh(cc.x, cc.y, cc.z, lod);
                CHECK(m1.vertices.size() == m4.vertices.size() && !m1.vertices.empty());
                CHECK(m1.indices == m4.indices);
                CHECK(std::memcmp(m1.vertices.data(), m4.vertices.data(),
                                  m1.vertices.size() * sizeof(render::GpuPresentationVertex)) == 0);
                CHECK(m1.water_vertices.size() == m4.water_vertices.size());
                CHECK(m1.water_indices == m4.water_indices);
                if (!m1.water_vertices.empty()) {
                    CHECK(std::memcmp(m1.water_vertices.data(), m4.water_vertices.data(),
                                      m1.water_vertices.size() * sizeof(render::GpuPresentationVertex)) == 0);
                }
            }
        }

        // 3.16 SubterraneanSettlement Architectural Districts, Non-Degeneracy & Parabolic Bridge Walkability (§10.3)
        const auto p_settle = st1.ensure_plan(c_settle0.x, c_settle0.y, c_settle0.z);
        CHECK(p_settle->archetype == runtime::ChunkArchetype::SubterraneanSettlement);
        CHECK(p_settle->has_settlement && !p_settle->city_plan_v3.districts.empty());
        CHECK(p_settle->city_plan_v3.hydraulics.has_arched_bridge);
        CHECK(p_settle->city_plan_v3.hydraulics.bridge_perpendicular_to_river);
        CHECK(p_settle->city_plan_v3.hydraulics.bridge_approach_clearance_mm >= 3200);
        CHECK(p_settle->city_plan_v3.hydraulics.has_inverted_u_siphon);
        CHECK(p_settle->city_plan_v3.hydraulics.has_undershot_waterwheel);

        const auto m_settle = st1.build_chunk_mesh(c_settle0.x, c_settle0.y, c_settle0.z, 0u);
        CHECK(!m_settle.vertices.empty() && !m_settle.water_vertices.empty());
        bool settle_tris_valid = true;
        for (std::size_t t = 0; t + 2u < m_settle.indices.size(); t += 3u) {
            const auto& va = m_settle.vertices[m_settle.indices[t + 0u]];
            const auto& vb = m_settle.vertices[m_settle.indices[t + 1u]];
            const auto& vc = m_settle.vertices[m_settle.indices[t + 2u]];
            const float e1x = vb.x - va.x, e1y = vb.y - va.y, e1z = vb.z - va.z;
            const float e2x = vc.x - va.x, e2y = vc.y - va.y, e2z = vc.z - va.z;
            const float cx_n = e1y * e2z - e1z * e2y;
            const float cy_n = e1z * e2x - e1x * e2z;
            const float cz_n = e1x * e2y - e1y * e2x;
            const float area2 = std::sqrt(cx_n * cx_n + cy_n * cy_n + cz_n * cz_n);
            if (!std::isfinite(area2) || area2 <= 1e-6f) {
                settle_tris_valid = false;
                break;
            }
        }
        CHECK_MSG(settle_tris_valid, "SubterraneanSettlement mesh emitted a degenerate triangle");

        // Walk North-to-South across the Parabolic Arched Stone Bridge over the flowing river in causal Settlement:
        // player must climb the arch crown smoothly and stay completely dry above the river channel.
        runtime::InfiniteWorldStreamer br_stream(seed, 1u, 32u, 320u);
        float br_x = 16.384f, br_y = 12.4f, br_z = 16.384f;
        br_stream.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, br_x, br_y, br_z, true);
        br_x = p_settle->hub_lx;
        br_z = p_settle->hub_lz - 4.4f;
        br_y = p_settle->floor_ly + 1.68f;
        runtime::FpsControllerState br_ctrl{};
        float peak_eye_y = br_y;
        bool stayed_dry = true;
        for (int s = 0; s < 115; ++s) {
            br_stream.step_fps_controller(br_x, br_y, br_z, br_ctrl, 0.0f, 1.0f, 0.0f, false, false, false, false,
                                          0.025f);
            peak_eye_y = std::max(peak_eye_y, br_y);
            if (br_ctrl.swimming || br_ctrl.diving) stayed_dry = false;
        }
        CHECK_MSG(stayed_dry && br_z > p_settle->hub_lz + 3.6f && peak_eye_y > p_settle->floor_ly + 1.68f + 0.35f,
                  "Player failed to cross Parabolic Arched Stone Bridge dry! br_z=" + std::to_string(br_z) +
                      " peak_y=" + std::to_string(peak_eye_y));

        // 3.17 Multi-Chunk Settlement + Wired Dungeon/Mine/CSG Plans + Authoritative Character Sync
        const auto p_dng = st1.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
        CHECK(p_dng->has_dungeon_plan && p_dng->dungeon_plan.verified_no_softlock);
        CHECK(p_dng->csg_graph != nullptr && p_dng->csg_root != geometry::SdfGraph::kInvalidNode);
        const auto p_mine = st1.ensure_plan(c_mine0.x, c_mine0.y, c_mine0.z);
        CHECK(p_mine->has_mine_plan && !p_mine->mine_plan_v3.base.blocks.empty());
        const ChunkCoord3D c_annex{c_settle0.x + 1, c_settle0.y, c_settle0.z};
        const auto p_annex = st1.ensure_plan(c_annex.x, c_annex.y, c_annex.z);
        CHECK(p_settle->has_settlement && !p_settle->city_plan_v3.districts.empty());
        CHECK(p_settle->settlement_district_role == 0u && p_settle->portal_e);
        CHECK(p_annex->archetype == runtime::ChunkArchetype::SubterraneanSettlement);
        CHECK(p_annex->settlement_district_role == 1u && p_annex->portal_w && p_annex->has_settlement);
        const auto m_settle_sn = extract_raw_sn(c_settle0);
        const auto m_annex_sn = extract_raw_sn(c_annex);
        check_seam(m_settle_sn, m_annex_sn, 0, +32.768, "+X settlement seam (core <-> east annex)");
        const auto m_annex = st1.build_chunk_mesh(c_annex.x, c_annex.y, c_annex.z, 0u);
        CHECK(!m_annex.vertices.empty() && !m_annex.indices.empty());
        // Non-vacuous VRAM accounting & breathing gas zone elevation assertions (AP8-E15)
        const std::size_t settle_mesh_bytes = m_settle.vertices.size() * sizeof(render::GpuPresentationVertex) +
                                              m_settle.indices.size() * sizeof(std::uint32_t);
        CHECK_MSG(br_stream.estimated_vram_bytes() >= settle_mesh_bytes,
                  "estimated_vram_bytes() smaller than resident chunk mesh bytes");
        {
            // Step crouch/crawl vs standing on the dry bridge landing at (br_x, br_y, br_z)
            float zx = br_x, zy = br_y, zz = br_z;
            runtime::FpsControllerState zc = br_ctrl;
            br_stream.step_fps_controller(zx, zy, zz, zc, 0.0f, 0.0f, 0.0f, false, false, false, true, 0.05f);
            CHECK(br_stream.last_breathing_gas_zone() == 0u); // Crawling low -> floor sump zone 0
            br_stream.step_fps_controller(zx, zy, zz, zc, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f);
            CHECK(br_stream.last_breathing_gas_zone() == 1u); // Standing mid-height -> breathable zone 1
        }
    }

    // 3.18 Concurrent CoW SparseChunkVolume Edits vs Async Mesh Streaming & Deterministic Entity Spawn Order (Part A
    // §2)
    {
        runtime::InfiniteWorldStreamer st_a(seed, 1u);
        runtime::InfiniteWorldStreamer st_b(seed, 2u);
        float ax = 16.384f, ay = 12.4f, az = 16.384f;
        float bx = 16.384f, by = 12.4f, bz = 16.384f;
        st_a.teleport_to_chunk(0, 0, 0, ax, ay, az, false);
        st_b.teleport_to_chunk(0, 0, 0, bx, by, bz, false);

        // Interleave live CoW excavations while 2 worker threads build chunk meshes concurrently
        for (int iter = 0; iter < 6; ++iter) {
            geometry::SdfEditDelta cow_ed{};
            cow_ed.kind = geometry::SdfEditKind::CarveSphere;
            cow_ed.local_center_mm = Vec3Mm{16384 + iter * 256, 12000, 16384};
            cow_ed.radius_mm = 700;
            cow_ed.tick = static_cast<std::int64_t>(iter) + 1LL;
            st_a.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
            st_b.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
            st_a.update_player(ax, ay, az, 1.0f, 0.0f, 0.0f, false);
            st_b.update_player(bx, by, bz, 1.0f, 0.0f, 0.0f, false);
        }
        st_a.flush_streaming();
        st_b.flush_streaming();

        // Entity spawn order & IDs must be identical between 1-thread and 2-thread streamers
        const auto ents_a = st_a.snapshot_entities();
        const auto ents_b = st_b.snapshot_entities();
        CHECK(!ents_a.empty() && ents_a.size() == ents_b.size());
        bool ids_match = (ents_a.size() == ents_b.size());
        for (std::size_t i = 0; ids_match && i < ents_a.size(); ++i) {
            if (ents_a[i].id != ents_b[i].id) ids_match = false;
        }
        CHECK_MSG(ids_match, "Entity spawn order diverged between 1T and 2T async streamers");
    }

    // 3.19 SdfGraph All 14 Node Kinds + Exact Union Pruning Lower Bounds (AP2-B16, AP2-E29)
    {
        const WorldKey wk_test = derive_world_key(seed);
        geometry::SdfGraph g_prune;
        const auto n_plane = g_prune.add_plane(Vec3Mm{0, 65536, 0}, 0);
        const auto n_sphere = g_prune.add_sphere(Vec3Mm{0, 0, 0}, 1000);
        const auto n_box = g_prune.add_box(Vec3Mm{4000, 0, 0}, Vec3Mm{1000, 1000, 1000});
        const auto n_ellip = g_prune.add_ellipsoid(Vec3Mm{0, 0, 0}, Vec3Mm{4000, 1000, 4000});
        const auto n_cap = g_prune.add_capsule(Vec3Mm{0, 0, 0}, Vec3Mm{0, 4000, 0}, 800, 600, true, 500, 3500);
        const auto n_torus = g_prune.add_torus(Vec3Mm{0, 0, 0}, 2000, 500);
        const auto n_hex = g_prune.add_hex_prism(Vec3Mm{0, 0, 0}, 1000, 2000);
        const auto n_sub = g_prune.add_subtract(n_box, g_prune.add_sphere(Vec3Mm{4000, 0, 0}, 500));
        const auto n_smin = g_prune.add_smooth_min(n_sphere, n_box, 500);
        const auto n_cmin = g_prune.add_chamfer_min(n_sphere, n_box, 400);
        const auto n_warp = g_prune.add_warp(n_sphere, 400, 2000, 77u);
        const auto n_floor = g_prune.add_scoped_floor(n_sphere, -200);

        CHECK(g_prune.evaluate_mm(n_plane, Vec3Mm{0, 1000, 0}) == 1000);
        CHECK(g_prune.evaluate_mm(n_torus, Vec3Mm{2500, 0, 0}) == 0);
        CHECK(g_prune.evaluate_mm(n_cap, Vec3Mm{0, 0, 0}) ==
              -500); // Scoped local floor at y=500 -> 0 - 500 = -500 (solid)
        CHECK(g_prune.evaluate_mm(n_sub, Vec3Mm{4000, 0, 0}) == -500);
        CHECK(g_prune.evaluate_mm(n_smin, Vec3Mm{2000, 0, 0}) >= -1000);
        CHECK(g_prune.evaluate_mm(n_cmin, Vec3Mm{2000, 0, 0}) >= -1000);
        CHECK(g_prune.evaluate_mm(n_floor, Vec3Mm{0, -500, 0}) == -300); // min(+500, -500 - (-200)) = -300 (solid)
        // Keyed Warp actually perturbs distance vs unkeyed
        const std::int64_t dw_keyed = g_prune.evaluate_mm(n_warp, Vec3Mm{700, 300, 400}, &wk_test);
        const std::int64_t dw_unkeyed = g_prune.evaluate_mm(n_warp, Vec3Mm{700, 300, 400}, nullptr);
        CHECK(dw_keyed != dw_unkeyed);

        // Exact HexPrism Euclidean distance at Z vertex (0, 0, 2/sqrt(3)*1000 + 1000 = 2155 mm)
        const std::int64_t d_hex_v = g_prune.evaluate_mm(n_hex, Vec3Mm{0, 0, 2155});
        CHECK_MSG(d_hex_v <= -995 && d_hex_v >= -1005, "HexPrism vertex distance was " + std::to_string(d_hex_v));

        // Adversarial Union pruning checks: Union(A, B) MUST ALWAYS equal exact max(eval(A), eval(B)) in solid-negative
        // V3 Case A: Oblate Ellipsoid(4000,1000,4000) vs decoy sphere at (6000,1500,0) (where d_ellip ~-1538 > d_decoy
        // ~-1700)
        const auto decoy_e = g_prune.add_sphere(Vec3Mm{6000, 1500, 1800}, 100);
        const auto u_ellip = g_prune.add_union(n_ellip, decoy_e);
        const Vec3Mm pe{6000, 1500, 0};
        CHECK(g_prune.evaluate_mm(u_ellip, pe) ==
              std::max(g_prune.evaluate_mm(n_ellip, pe), g_prune.evaluate_mm(decoy_e, pe)));

        // Case B: Intersect(BoxA, BoxB) whose L2 intersected AABB dist (-1414) < min(dA, dB) (-1000)
        const auto b_a = g_prune.add_box(Vec3Mm{-6000, 0, 0}, Vec3Mm{5000, 10000, 5000}); // x in [-11000, -1000]
        const auto b_b = g_prune.add_box(Vec3Mm{0, 6000, 0}, Vec3Mm{10000, 5000, 5000});  // y in [1000, 11000]
        const auto n_inter = g_prune.add_intersect(b_a, b_b);
        const auto decoy_i = g_prune.add_sphere(Vec3Mm{0, 0, 1200}, 100); // d = -1100 (< -1000, > -1414)
        const auto u_inter = g_prune.add_union(n_inter, decoy_i);
        const Vec3Mm pi{0, 0, 0};
        CHECK(g_prune.evaluate_mm(u_inter, pi) ==
              std::max(g_prune.evaluate_mm(n_inter, pi), g_prune.evaluate_mm(decoy_i, pi)));
        CHECK(g_prune.evaluate_mm(u_inter, pi) == -1000);

        // Case C: All 6 PassageProfiles in Sweep + Union pruning exactness
        const std::array<Vec3Mm, 3> spts = {{{0, 0, 0}, {0, 0, 4000}, {0, 0, 8000}}};
        const std::array<std::int32_t, 3> srads = {1000, 1000, 1000};
        const std::array<geometry::PassageProfile, 6> profs = {
            geometry::PassageProfile::PhreaticTube,    geometry::PassageProfile::Keyhole,
            geometry::PassageProfile::Canyon,          geometry::PassageProfile::LavaTube,
            geometry::PassageProfile::AngularFracture, geometry::PassageProfile::AshlarVault};
        for (const auto prof : profs) {
            const auto sw_p = g_prune.add_sweep(spts, srads, prof, false, 0);
            const auto dec = g_prune.add_sphere(Vec3Mm{12000, 0, 4000}, 500);
            const auto usw = g_prune.add_union(sw_p, dec);
            for (const Vec3Mm pt : {Vec3Mm{0, 0, 4000}, Vec3Mm{-1500, 4500, 4000}, Vec3Mm{6000, 0, 4000}}) {
                const std::int64_t exact = std::max(g_prune.evaluate_mm(sw_p, pt), g_prune.evaluate_mm(dec, pt));
                CHECK(g_prune.evaluate_mm(usw, pt) == exact);
            }
        }

        // Case D: Warp in Union
        const auto decoy_w = g_prune.add_sphere(Vec3Mm{2200, 0, 0}, 100);
        const auto u_warp = g_prune.add_union(n_warp, decoy_w);
        for (const Vec3Mm pt : {Vec3Mm{1400, 200, -100}, Vec3Mm{1700, 0, 0}}) {
            CHECK(g_prune.evaluate_mm(u_warp, pt, &wk_test) ==
                  std::max(g_prune.evaluate_mm(n_warp, pt, &wk_test), g_prune.evaluate_mm(decoy_w, pt, &wk_test)));
        }
    }

    // 3.20 SparseChunkVolume All Edit Kinds, Clamp, Boundaries & Homogeneous Brick Collapse (AP2-C21, AP2-E30)
    {
        geometry::SparseChunkVolume vol_col;
        auto solid_base = [](Vec3Mm) noexcept -> std::int64_t { return -20'000LL; };
        // Carve a huge void sphere enclosing brick (1,1,1) [2048..4096]^3 so all voxels >= +16384 -> HomogeneousVoid!
        geometry::SdfEditDelta huge_carve{};
        huge_carve.kind = geometry::SdfEditKind::CarveSphere;
        huge_carve.local_center_mm = Vec3Mm{3072, 3072, 3072};
        huge_carve.radius_mm = 22'000;
        huge_carve.mat_id = 0;
        vol_col.apply_edit(huge_carve, solid_base);
        CHECK(vol_col.brick_tag(1, 1, 1) == geometry::BrickTag::HomogeneousVoid);
        CHECK(vol_col.sample_mm(Vec3Mm{3072, 3072, 3072}, -5000LL) == 16'384LL);

        // Subsequent masonry deposit into collapsed HomogeneousVoid brick must re-materialize from +16384 (not -20000!)
        geometry::SdfEditDelta masonry{};
        masonry.kind = geometry::SdfEditKind::PlaceMasonry;
        masonry.local_center_mm = Vec3Mm{3072, 3072, 3072};
        masonry.half_extents_mm = Vec3Mm{256, 256, 256};
        masonry.mat_id = 1u;
        vol_col.apply_edit(masonry, solid_base);
        CHECK(vol_col.brick_tag(1, 1, 1) == geometry::BrickTag::Materialized);
        std::uint16_t mid = 0u;
        CHECK(vol_col.sample_mm(Vec3Mm{3072, 3072, 3072}, 0LL, &mid) < 0 && mid == 1u);
        // Must remain open void (> +1000 mm from masonry box) rather than reverting to -20000 solid_base
        CHECK(vol_col.sample_mm(Vec3Mm{2100, 2100, 2100}, 0LL) > 1000LL);

        // ChalkBlaze + CarveBox + DepositTalus + int16 clamp check
        geometry::SdfEditDelta blaze{};
        blaze.kind = geometry::SdfEditKind::ChalkBlaze;
        blaze.local_center_mm = Vec3Mm{3072, 3072, 3072};
        blaze.radius_mm = 300;
        blaze.mat_id = 12u;
        vol_col.apply_edit(blaze, solid_base);
        mid = 0u;
        (void)vol_col.sample_mm(Vec3Mm{3072, 3072, 3072}, 0LL, &mid);
        CHECK(mid == 12u);

        geometry::SparseChunkVolume vol_solid;
        geometry::SdfEditDelta huge_fill{};
        huge_fill.kind = geometry::SdfEditKind::DepositTalus;
        huge_fill.local_center_mm = Vec3Mm{3072, 3072, 3072};
        huge_fill.radius_mm = 22'000;
        huge_fill.mat_id = 0;
        vol_solid.apply_edit(huge_fill, [](Vec3Mm) noexcept -> std::int64_t { return 500LL; });
        CHECK(vol_solid.brick_tag(1, 1, 1) == geometry::BrickTag::HomogeneousSolid);
        CHECK(vol_solid.sample_mm(Vec3Mm{3072, 3072, 3072}, 500LL) == -16'384LL);
    }

    // 3.21 Surface Nets Cell-Local Seam Identity (0-ULP Positions, Normals & AO) + StreamDirector Portal Prefetch
    // (AP2-B9, AP2-C17/18)
    {
        // Asymmetric steep field crossing the skip threshold near the x = 32.768 m seam
        auto seam_sdf = [](Vec3Mm p) noexcept -> float {
            const double y = static_cast<double>(p.y) * 0.001;
            const double z = static_cast<double>(p.z) * 0.001;
            const double tube = std::sqrt((y - 14.0) * (y - 14.0) + (z - 16.0) * (z - 16.0)) -
                                (5.2 + 0.45 * static_cast<double>(math::sin_q16(p.x / 5)) / 65536.0);
            return static_cast<float>(tube);
        };
        const auto m_left = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, seam_sdf);
        const auto m_right =
            geometry::extract_chunk_surface(ChunkCoord3D{1, 0, 0}, Vec3Mm{kChunkExtentMm, 0, 0}, 0u, seam_sdf);
        // Every vertex in m_left at x in [31.744, 32.768] (cell x=N) must have a 0-ULP match in m_right at x' = x
        // - 32.768
        std::size_t seam_matches = 0;
        std::size_t seam_mismatches = 0;
        for (const auto& vl : m_left.vertices) {
            if (vl.x < 31.744f || vl.x > 32.768f) continue;
            bool found = false;
            for (const auto& vr : m_right.vertices) {
                if (std::fabs((vl.x - 32.768f) - vr.x) < 1e-4f && std::fabs(vl.y - vr.y) < 1e-4f &&
                    std::fabs(vl.z - vr.z) < 1e-4f) {
                    if (vl.nx == vr.nx && vl.ny == vr.ny && vl.nz == vr.nz && vl.ao == vr.ao) {
                        found = true;
                        break;
                    }
                }
            }
            if (found)
                ++seam_matches;
            else
                ++seam_mismatches;
        }
        CHECK_MSG(seam_matches >= 20u && seam_mismatches == 0u,
                  "Seam 0-ULP identity failed: matches=" + std::to_string(seam_matches) +
                      " mismatches=" + std::to_string(seam_mismatches));

        // StreamDirector portal-aware velocity prefetch (6 chunks along open East portals, stops at closed portal)
        world::streaming::StreamDirector sd(64u, 128u);
        sd.begin_frame(1u);
        world::streaming::PrefetchQuery pq{};
        pq.origin_chunk = ChunkCoord3D{0, 0, 0};
        pq.vel_x_mps = 6.0f;
        pq.max_ahead_chunks = 6;
        pq.include_megachamber_lod1 = false;
        const auto queued = sd.prefetch_portal_aware(
            pq,
            [](ChunkCoord3D c) -> world::streaming::PortalConnectivityMask {
                world::streaming::PortalConnectivityMask m{};
                m.east = (c.x < 4); // Open portals (0->1->2->3->4), closed after x=4
                return m;
            },
            false);
        CHECK(!queued.empty());
        CHECK(sd.state_of({world::streaming::StreamableKind::ChunkPlan, StableId{}, {4, 0, 0}, 0}) ==
              world::streaming::StreamState::Queued);
        CHECK(sd.state_of({world::streaming::StreamableKind::ChunkPlan, StableId{}, {5, 0, 0}, 0}) ==
              world::streaming::StreamState::Unrequested);
        const auto batch = sd.pop_queued(16u);
        CHECK(!batch.empty());
        for (const auto& k : batch)
            sd.mark_ready_to_commit(k, 4096u);
        CHECK(sd.commit_barrier() == batch.size());
        sd.invalidate(batch.front());
        CHECK(sd.state_of(batch.front()) == world::streaming::StreamState::Unloaded);
    }

    // 3.22 Far-Coordinate Precision (cx=30,000), Seed Sensitivity & Unified SDF+CSG Dungeon Room (AP1-B1/B4, AP2-B5/B8)
    {
        // A. Far-coordinate 0-ULP seam match at cx = 30,000 (~983 km from origin)
        const auto m_far_a = extract_raw_sn(ChunkCoord3D{30000, 0, 0});
        const auto m_far_b = extract_raw_sn(ChunkCoord3D{30001, 0, 0});
        CHECK(!m_far_a.vertices.empty() && !m_far_b.vertices.empty());
        check_seam(m_far_a, m_far_b, 0, +32.768, "+X far seam (30000,0,0)<->(30001,0,0)");

        // B. Seed sensitivity: two distinct seeds must produce distinct chunk plans, SDFs & meshes
        const Seed128 seed_alt = seed128_from_u64(0x1122334455667788ull, 0x99AABBCCDDEEFF00ull);
        runtime::InfiniteWorldStreamer st_s1(seed, 1u, 16u, 320u);
        runtime::InfiniteWorldStreamer st_s2(seed_alt, 1u, 16u, 320u);
        const auto p_s1 = st_s1.ensure_plan(3, -1, 4);
        const auto p_s2 = st_s2.ensure_plan(3, -1, 4);
        const bool plans_differ =
            (std::fabs(p_s1->hub_lx - p_s2->hub_lx) > 1e-3f) || (std::fabs(p_s1->hub_lz - p_s2->hub_lz) > 1e-3f) ||
            (std::fabs(p_s1->wind_vx - p_s2->wind_vx) > 1e-3f) || (p_s1->archetype != p_s2->archetype);
        CHECK_MSG(plans_differ, "ChunkPlans did not vary across different seeds!");
        const auto ms1 = st_s1.build_chunk_mesh(3, -1, 4, 0u);
        const auto ms2 = st_s2.build_chunk_mesh(3, -1, 4, 0u);
        const bool meshes_differ = (ms1.vertices.size() != ms2.vertices.size()) || (ms1.indices != ms2.indices) ||
                                   (std::memcmp(ms1.vertices.data(), ms2.vertices.data(),
                                                ms1.vertices.size() * sizeof(render::GpuPresentationVertex)) != 0);
        CHECK_MSG(meshes_differ, "Chunk meshes did not vary across different seeds!");

        // C. Unified SDF + SdfGraph carved DungeonPlan room in fixed c_dng0 {0,-1,1}: interior MUST be open void and
        //    match ChunkEvalAccelerator (replaces the removed non-spec AshlarVault alcove; see 3.2.1 PR #60).
        const auto p0_csg = st_s1.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
        bool found_room_box = false;
        Vec3Mm csg_local_pt{};
        if (p0_csg && p0_csg->csg_graph && p0_csg->csg_root != geometry::SdfGraph::kInvalidNode) {
            std::vector<geometry::SdfGraph::NodeId> stk{p0_csg->csg_root};
            while (!stk.empty()) {
                const auto nid = stk.back();
                stk.pop_back();
                if (nid >= p0_csg->csg_graph->node_count()) continue;
                const auto& nd = p0_csg->csg_graph->node(nid);
                if (nd.kind == geometry::SdfNodeKind::Box) {
                    csg_local_pt = nd.a;
                    found_room_box = true;
                    break;
                }
                if (nd.child_b != geometry::SdfGraph::kInvalidNode) stk.push_back(nd.child_b);
                if (nd.child_a != geometry::SdfGraph::kInvalidNode) stk.push_back(nd.child_a);
            }
        }
        CHECK_MSG(found_room_box, "Expected fixed c_dng0 {0,-1,1} SdfGraph to contain a carved DungeonPlan Box room");
        const Vec3Mm csg_orig{c_dng0.x * kChunkExtentMm, c_dng0.y * kChunkExtentMm, c_dng0.z * kChunkExtentMm};
        const Vec3Mm csg_pt{csg_orig.x + csg_local_pt.x, csg_orig.y + csg_local_pt.y, csg_orig.z + csg_local_pt.z};
        const float d_csg_world = st_s1.eval_world_sdf_global_mm(csg_pt);
        CHECK_MSG(d_csg_world > 0.5f,
                  "SdfGraph DungeonPlan room interior was buried/solid! d=" + std::to_string(d_csg_world));

        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb0{};
        int ni = 0;
        for (std::int64_t dz = -1; dz <= 1; ++dz)
            for (std::int64_t dy = -1; dy <= 1; ++dy)
                for (std::int64_t dx = -1; dx <= 1; ++dx)
                    nb0[static_cast<std::size_t>(ni++)] =
                        st_s1.ensure_plan(c_dng0.x + dx, c_dng0.y + dy, c_dng0.z + dz);
        runtime::detail::ChunkEvalAccelerator accel_chk;
        accel_chk.build(st_s1.world_key(), st_s1.macro_shift(), nb0,
                        AabbMm{Vec3Mm{csg_orig.x - 4000, csg_orig.y - 4000, csg_orig.z - 4000},
                               Vec3Mm{csg_orig.x + 36768, csg_orig.y + 36768, csg_orig.z + 36768}});
        const float d_csg_accel = accel_chk.eval_mm(csg_pt);
        CHECK_MSG(d_csg_world == d_csg_accel,
                  "Meshing accelerator and eval_world_sdf_mm diverged inside SdfGraph DungeonPlan room!");
    }

    // 3.23 Cross-Border & Halo Dcal Carve + Real Main-Thread Stall Counter + 35mm Trap Plate (AP2-B6/B15, AP2-C19/C20)
    {
        runtime::InfiniteWorldStreamer cb_stream(seed, 2u, 32u, 320u);
        geometry::SdfEditDelta border_carve{};
        border_carve.kind = geometry::SdfEditKind::CarveSphere;
        border_carve.local_center_mm = Vec3Mm{250, 12000, 16384}; // Straddles x=0 border into (-1,0,0)
        border_carve.radius_mm = 1200;
        cb_stream.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, border_carve);
        // Both sides of the chunk boundary must be carved open void (and modulated by pre-relief rock relief §7.4)
        const float d_pos_side = cb_stream.eval_world_sdf_global_mm(Vec3Mm{250, 12000, 16384});
        const float d_neg_side = cb_stream.eval_world_sdf_global_mm(Vec3Mm{-250, 12000, 16384});
        CHECK_MSG(d_pos_side > 0.5f && d_neg_side > 0.5f,
                  "Cross-border carve failed on neighbor side! d+ = " + std::to_string(d_pos_side) +
                      " d- = " + std::to_string(d_neg_side));

        // Verify main_thread_mesh_stalls_ is 0 during async play + excavation, and increments on main-thread build
        float slx = 16.384f, sly = 12.4f, slz = 16.384f;
        cb_stream.teleport_to_chunk(0, 0, 0, slx, sly, slz, true);
        cb_stream.update_player(slx, sly, slz, 0.0f, 0.0f, 0.0f, false); // Enters async frame loop
        CHECK(cb_stream.main_thread_mesh_stalls() == 0u);
        runtime::FpsControllerState hctrl{};
        (void)cb_stream.strike_survey_hammer(slx, sly, slz, 0.0f, -1.0f, 0.0f, true, hctrl);
        CHECK_MSG(cb_stream.main_thread_mesh_stalls() == 0u,
                  "Excavation triggered synchronous main-thread mesh stall!");
        cb_stream.flush_streaming();
        (void)cb_stream.build_chunk_mesh(0, 0, 0, 0u); // Deliberate main-thread mesh build during async loop
        CHECK_MSG(cb_stream.main_thread_mesh_stalls() >= 1u, "main_thread_mesh_stalls() failed to detect stall!");

        // Verify pressure plate protrudes EXACTLY 35 mm above floor when armed (AP2-B15)
        std::vector<render::GpuPresentationVertex> pv;
        std::vector<std::uint32_t> pi;
        runtime::detail::append_pressure_trap_plate(pv, pi, 0.0f, 10.600f, 0.0f, false);
        float max_y_armed = -1e9f;
        for (const auto& v : pv)
            max_y_armed = std::max(max_y_armed, v.y);
        CHECK_MSG(std::fabs((max_y_armed - 10.600f) - 0.035f) < 0.002f,
                  "Armed pressure plate height must be 35 mm, got " +
                      std::to_string((max_y_armed - 10.600f) * 1000.0f) + " mm");
        pv.clear();
        pi.clear();
        runtime::detail::append_pressure_trap_plate(pv, pi, 0.0f, 10.600f, 0.0f, true);
        float max_y_disarmed = -1e9f;
        for (const auto& v : pv)
            max_y_disarmed = std::max(max_y_disarmed, v.y);
        CHECK_MSG(max_y_disarmed <= 10.606f, "Disarmed pressure plate must sit flush!");
    }

    // 3.24 Automatic Province shift_macro Preserving State & World Channel Sync (AP1-A2, AP2-A4/D23/D25)
    {
        runtime::InfiniteWorldStreamer prov_stream(seed, 1u, 16u, 320u);
        float plx = 16.384f, ply = 12.4f, plz = 16.384f;
        prov_stream.teleport_to_chunk(16383, 0, 0, plx, ply, plz, false);
        prov_stream.flush_streaming();
        runtime::FpsControllerState pctrl{};
        const auto bc = prov_stream.place_checkpoint_breadcrumb(plx, ply, plz, pctrl, 0.0f);
        CHECK(bc.placed && prov_stream.has_checkpoint_breadcrumb());

        // Step across x = 32.768 m from cx = 16383 -> cx = 16384 -> automatic MacroCoord shift (+1, 0, 0)!
        plx = 34.0f;
        (void)prov_stream.update_player(plx, ply, plz, 2.0f, 0.0f, 0.0f, false);
        prov_stream.flush_streaming();
        CHECK_MSG(prov_stream.macro_shift().x == 1,
                  "Expected automatic macro_shift.x==1, got " + std::to_string(prov_stream.macro_shift().x));
        CHECK_MSG(prov_stream.origin_chunk().x == -16384,
                  "Expected shifted origin_chunk.x==-16384, got " + std::to_string(prov_stream.origin_chunk().x));
        CHECK_MSG(prov_stream.has_checkpoint_breadcrumb(),
                  "Automatic province shift discarded player Checkpoint Breadcrumb!");
        CHECK_MSG(prov_stream.active_entity_count() > 0u, "Automatic province shift wiped live entities!");

        // Verify sync_chunk_to_world populates Gcal, Phi, Gamma, V, N, M, Psi, S, and A
        auto rules = config::resolve_rule_stack("default", seed);
        CHECK(rules.has_value());
        world::World w = world::World::create(seed, *rules);
        runtime::InfiniteWorldStreamer sync_stream(seed, 1u, 16u, 320u);
        sync_stream.set_attached_world(&w);
        geometry::SdfEditDelta ed_v{};
        ed_v.kind = geometry::SdfEditKind::CarveSphere;
        ed_v.local_center_mm = Vec3Mm{16384, 12000, 16384};
        ed_v.radius_mm = 600;
        sync_stream.apply_chunk_edit(c_dng0, ed_v);
        sync_stream.sync_chunk_to_world(w, c_dng0);
        const auto p_dng_sync = sync_stream.ensure_plan(c_dng0.x, c_dng0.y, c_dng0.z);
        const ChunkCoord3D adj_c =
            p_dng_sync->portal_e
                ? ChunkCoord3D{c_dng0.x + 1, c_dng0.y, c_dng0.z}
                : (p_dng_sync->portal_w ? ChunkCoord3D{c_dng0.x - 1, c_dng0.y, c_dng0.z}
                                        : (p_dng_sync->portal_s ? ChunkCoord3D{c_dng0.x, c_dng0.y, c_dng0.z + 1}
                                                                : ChunkCoord3D{c_dng0.x, c_dng0.y, c_dng0.z - 1}));
        sync_stream.sync_chunk_to_world(w, adj_c);
        sync_stream.sync_chunk_to_world(w, c_mine0);
        sync_stream.sync_chunk_to_world(w, c_settle0);
        CHECK(w.Gcal.chunk_cache.count(c_dng0) == 1u);
        CHECK(w.Phi.chunks.count(c_dng0) == 1u);
        CHECK(w.Gamma.nodes.size() >= 3u);
        CHECK(w.Gamma.edges.size() >= 1u && w.N.cached_portal_edges == w.Gamma.edges.size());
        CHECK(w.V.chunks.count(c_dng0) == 1u);
        CHECK(w.M.chunks.count(c_dng0) == 1u);
        CHECK(w.Psi.chunks.count(c_dng0) == 1u && w.Psi.chunks.at(c_dng0).rt60_s > 0.3f);
        CHECK(w.S.chunks.count(c_dng0) == 1u && p_dng_sync->has_dungeon_plan &&
              w.S.chunks.at(c_dng0).culture == p_dng_sync->dungeon_plan.builder_culture);
        CHECK(w.S.chunks.count(c_mine0) == 1u && w.S.chunks.at(c_mine0).culture == world::CultureId::Delver);
        CHECK(!w.A.anchors.empty());
        CHECK(w.Hcal.chambers.size() >= 3u);
        CHECK(w.Rho.spans.size() >= 3u);

        // Commit E verification: sync_world_edits_from_dcal materializes simulation-written collapse edits +
        // force_reset clears stale edits (AP2-A1, AP4-D3, AP5-A4)
        {
            const ChunkCoord3D c0{0, 0, 0};
            const auto p0 = sync_stream.ensure_plan(0, 0, 0);
            const Vec3Mm probe_mm{5'000LL, static_cast<std::int64_t>(std::llround((p0->floor_ly + 1.6f) * 1000.0)),
                                  5'000LL};
            const float d_before = sync_stream.eval_world_sdf_global_mm(probe_mm);
            CHECK_MSG(d_before < -0.5f, "probe_mm must start in solid rock");
            geometry::SdfEditDelta sim_carve{};
            sim_carve.kind = geometry::SdfEditKind::CarveSphere;
            sim_carve.local_center_mm = probe_mm;
            sim_carve.radius_mm = 1800;
            sim_carve.tick = 500 * kTicksPerMillisecond;
            w.Dcal.sdf_edits[c0].push_back(sim_carve);
            sync_stream.sync_world_edits_from_dcal(w, false);
            const float d_carved = sync_stream.eval_world_sdf_global_mm(probe_mm);
            CHECK_MSG(d_carved > d_before + 0.5f,
                      "sync_world_edits_from_dcal failed to materialize Dcal CarveSphere into live SDF");

            // Now clear Dcal edits (simulating F9 quickload to pre-carve state) and force_reset -> must restore rock!
            w.Dcal.sdf_edits.clear();
            sync_stream.sync_world_edits_from_dcal(w, true);
            const float d_restored = sync_stream.eval_world_sdf_global_mm(probe_mm);
            CHECK_MSG(std::fabs(d_restored - d_before) < 0.05f,
                      "sync_world_edits_from_dcal(force_reset=true) failed to clear stale unsaved chunk edits!");
        }

        // Commit E verification: timber shoring updates World::Rho StructuralSpan & footstep_db reflects crouch (-12
        // dB) (AP5-D7, AP5-B17)
        {
            // Fixed chunk (pre-PR #29 was {0,0,0} before causal archetype placement; see 3.2.1 PR #58).
            constexpr ChunkCoord3D c_floor{0, -1, 1};
            const auto p_fl_db = sync_stream.ensure_plan(c_floor.x, c_floor.y, c_floor.z);
            CHECK_MSG(p_fl_db && p_fl_db->archetype == runtime::ChunkArchetype::AncientDungeon &&
                          !p_fl_db->portal_down && !p_fl_db->portal_up,
                      "Expected fixed chunk {0,-1,1} to be an AncientDungeon without vertical portals");
            float tlx = p_fl_db->hub_lx, tly = p_fl_db->floor_ly + 1.68f, tlz = p_fl_db->hub_lz;
            sync_stream.teleport_to_chunk(c_floor.x, c_floor.y, c_floor.z, tlx, tly, tlz, false);
            std::int64_t sf_before = 0;
            for (const auto& sp : w.Rho.spans) {
                if (sp.chunk == c_floor) sf_before = sp.safety_factor_q16;
            }
            std::string sh_msg;
            const bool sh_ok = sync_stream.erect_timber_shoring(tlx, tly, tlz, 0.0f, -1.0f, &sh_msg);
            std::int64_t sf_after = 0;
            for (const auto& sp : w.Rho.spans) {
                if (sp.chunk == c_floor) sf_after = sp.safety_factor_q16;
            }
            CHECK_MSG(sh_ok && sf_after > sf_before,
                      "erect_timber_shoring failed to raise authoritative World::Rho span safety_factor_q16");

            runtime::FpsControllerState db_ctrl{};
            sync_stream.step_fps_controller(tlx, tly, tlz, db_ctrl, 0.0f, -1.0f, 0.0f, false, false, false, false,
                                            0.05f);
            const std::int32_t stand_db = db_ctrl.footstep_db;
            sync_stream.step_fps_controller(tlx, tly, tlz, db_ctrl, 0.0f, -1.0f, 0.0f, false, false, true, false,
                                            0.05f);
            const std::int32_t crouch_db = db_ctrl.footstep_db;
            CHECK_MSG(
                stand_db == 44 && crouch_db == 32 && (stand_db - crouch_db) == 12,
                "Authoritative PhysicsWorld::move_character must drive stand=44 dB / crouch=32 dB (-12 dB) stand=" +
                    std::to_string(stand_db) + " crouch=" + std::to_string(crouch_db));
        }

        // 3.25 Commit F Verification (AP3-A2/A7/A8/A10, AP3-B6/B11, AP3-D1..D7, AP3-E10)
        {
            // AP3-E10: Fixed settlement hydraulics chunks per seed (pre-PR #29 was {0,0,1}; see 3.2.1 PR #58)
            struct SeedSettlementCase {
                std::uint64_t sv;
                ChunkCoord3D coord;
            };
            constexpr std::array<SeedSettlementCase, 3> kSettlementCases = {{{42ull, ChunkCoord3D{1, -2, -2}},
                                                                             {108ull, ChunkCoord3D{0, -1, -1}},
                                                                             {99999ull, ChunkCoord3D{0, 0, 0}}}};
            for (const auto& [sv, cs] : kSettlementCases) {
                runtime::InfiniteWorldStreamer ss(seed128_from_u64(sv, sv ^ 0xA5A5ull), 1u, 16u, 320u);
                const auto ps = ss.ensure_plan(cs.x, cs.y, cs.z);
                CHECK_MSG(ps && ps->archetype == runtime::ChunkArchetype::SubterraneanSettlement && ps->has_water,
                          "Expected fixed SubterraneanSettlement with water on seed " + std::to_string(sv));
                CHECK_MSG(ps->city_plan_v3.hydraulics.has_inverted_u_siphon &&
                              ps->city_plan_v3.hydraulics.bridge_perpendicular_to_river,
                          "Seed-independent settlement hydraulics failed on seed " + std::to_string(sv));
            }

            // AP3-A2: Piezoelectric flash triggers strictly on Granite+MicroTremor, NOT Limestone+MicroTremor
            auto rules_p = config::resolve_rule_stack("default", seed);
            world::World wp_test = world::World::create(seed, *rules_p);
            runtime::InfiniteWorldStreamer p_st(seed, 1u, 16u, 320u);
            p_st.set_attached_world(&wp_test);
            const ChunkCoord3D c_gran = c_dng0;
            const ChunkCoord3D c_lime = c_mine0;
            wp_test.Gcal.chunk_cache[c_gran].primary_rock_id = 1u; // Granite (piezo_quartz = true)
            wp_test.Gcal.chunk_cache[c_lime].primary_rock_id = 2u; // Limestone (piezo_quartz = false)
            CHECK(!p_st.should_trigger_piezo_flash(wp_test, c_gran));
            wp_test.Psi.chunks[c_gran].last_tremor_active = true;
            wp_test.Psi.chunks[c_lime].last_tremor_active = true;
            CHECK(p_st.should_trigger_piezo_flash(wp_test, c_gran));
            CHECK(!p_st.should_trigger_piezo_flash(wp_test, c_lime));

            // AP3-A8: 100 m rope-coil payout refusal, hazard/clan chalk blazes, transit Kappa write
            float alx = 16.384f, aly = 12.32f, alz = 16.384f;
            p_st.teleport_to_chunk(0, 0, 0, alx, aly, alz, false);
            std::int32_t rope_mm = 100'000;
            CHECK(p_st.anchor_guideline_piton(alx, aly, alz, 0.0f, -1.0f, 0.0f, &rope_mm));
            CHECK(rope_mm == 99'000); // Initial 1.0 m anchor tie-off deducted
            CHECK(p_st.anchor_guideline_piton(alx + 4.0f, aly, alz, 0.0f, -1.0f, 0.0f, &rope_mm));
            CHECK(rope_mm < 99'000);
            rope_mm = 1'500; // Only 1.5 m left -> 4 m span must be REFUSED!
            CHECK_MSG(!p_st.anchor_guideline_piton(alx + 8.0f, aly, alz, 0.0f, -1.0f, 0.0f, &rope_mm),
                      "Guideline payout beyond remaining rope coil must be refused (AP3-A8)");
            CHECK(!wp_test.Dcal.guidelines.empty());

            const std::uint8_t gas_sym = runtime::InfiniteWorldStreamer::chalk_blaze_symbol_from_name("GAS");
            CHECK(p_st.place_chalk_blaze(alx, aly, alz, 0.0f, -1.0f, 0.0f, gas_sym));
            CHECK(!wp_test.Dcal.chalk_blazes.empty() && wp_test.Dcal.chalk_blazes.back().symbol == "GAS");

            const ObjectId player_agent_id{1ull, 1ull};
            const std::size_t kappa_before = wp_test.Kappa.agent_knowledge[player_agent_id].beliefs.size();
            const std::string tr = p_st.inspect_survey_transit(alx, aly, alz, 0.0f, 0.0f);
            CHECK(!tr.empty() && wp_test.Kappa.agent_knowledge[player_agent_id].beliefs.size() > kappa_before);

            // AP3-B11 & AP3-A7: Octagonal stepped dais, 8-sided pillars & all 3 trap telegraph helpers emit valid
            // meshes
            std::vector<render::GpuPresentationVertex> gv;
            std::vector<std::uint32_t> gi;
            runtime::detail::append_octagonal_stepped_dais(gv, gi, 0.0f, 10.6f, 0.0f);
            CHECK(!gv.empty() && !gi.empty());
            gv.clear();
            gi.clear();
            runtime::detail::append_dart_embrasure(gv, gi, 0.0f, 10.6f, 0.0f, false);
            CHECK(!gv.empty() && !gi.empty());
            gv.clear();
            gi.clear();
            runtime::detail::append_audible_tripwire(gv, gi, 0.0f, 10.6f, 0.0f, false);
            CHECK(!gv.empty() && !gi.empty());

            // AP3-A10: Speleothem sync on dungeon (0 tips -> 0 Hz) vs pinned karst cavern (>0 tips -> exact rate + 1 mL
            // conservation)
            p_st.sync_chunk_to_world(wp_test, c_gran);
            CHECK_MSG(wp_test.Psi.chunks.count(c_gran) == 0u || wp_test.Psi.chunks.at(c_gran).last_drip_rate_hz == 0.0f,
                      "AP3-A10: dungeon chunk without stalactites must emit 0 Hz drip rate");
            constexpr ChunkCoord3D kAp3KarstChunk{1, -1, -1};
            const ChunkCoord3D c_karst = kAp3KarstChunk;
            const auto kp = p_st.ensure_plan(c_karst.x, c_karst.y, c_karst.z);
            CHECK_MSG(kp && kp->archetype != runtime::ChunkArchetype::AncientDungeon &&
                          kp->archetype != runtime::ChunkArchetype::SubterraneanSettlement,
                      "AP3-A10: pinned karst chunk must remain a natural speleothem cavern");
            const auto km0 = p_st.build_chunk_mesh(c_karst.x, c_karst.y, c_karst.z, 0u);
            const std::int32_t found_tips = km0.stalactite_drip_tips;
            CHECK_MSG(found_tips > 0, "AP3-A10: pinned karst chunk (1,-1,-1) must emit active stalactite drip tips");
            // Pre-register c_karst's chamber so the first sync_chunk_to_world fires one-shot speleothem_sync cleanly
            {
                bool has_kch = false;
                for (const auto& ch : wp_test.Hcal.chambers) {
                    if (ch.chunk == c_karst) has_kch = true;
                }
                if (!has_kch) {
                    world::HydroChamberNode kch{};
                    kch.id = StableId{0xA10ull, 1u};
                    kch.chunk = c_karst;
                    kch.floor_y_mm = c_karst.y * kChunkExtentMm + 10'000LL;
                    kch.ceil_y_mm = c_karst.y * kChunkExtentMm + 22'000LL;
                    kch.capacity_mL = 10'000'000LL;
                    kch.water_mL = 100'000LL;
                    wp_test.Hcal.chambers.push_back(kch);
                }
            }
            wp_test.Hcal.conserved_vapor_sink_mL += 5'000LL;
            std::int64_t dst_water_before = -1LL;
            for (const auto& ch : wp_test.Hcal.chambers) {
                if (ch.chunk == c_karst) dst_water_before = ch.water_mL;
            }
            CHECK(dst_water_before >= 0LL);
            const std::int64_t liquid_before = simulation::total_hydro_water_mL(wp_test);
            const std::int64_t vapor_before = wp_test.Hcal.conserved_vapor_sink_mL;
            p_st.sync_chunk_to_world(wp_test, c_karst);
            std::int64_t dst_water_after = -1LL;
            for (const auto& ch : wp_test.Hcal.chambers) {
                if (ch.chunk == c_karst) dst_water_after = ch.water_mL;
            }
            const std::int64_t expected_drip_mL = static_cast<std::int64_t>(found_tips) * 5LL;
            CHECK_MSG(wp_test.Psi.chunks.count(c_karst) == 1u &&
                          std::fabs(wp_test.Psi.chunks.at(c_karst).last_drip_rate_hz -
                                    static_cast<float>(found_tips) * 0.25f) < 1e-4f,
                      "AP3-A10: karst drip rate must scale exactly as tips * 0.25 Hz");
            CHECK_MSG(dst_water_after == dst_water_before + expected_drip_mL,
                      "AP3-A10: karst drip must transfer exactly tips * 5 mL into receiving chamber");
            CHECK_MSG(simulation::total_hydro_water_mL(wp_test) + wp_test.Hcal.conserved_vapor_sink_mL ==
                          liquid_before + vapor_before,
                      "AP3-A10: speleothem drip condensation violated exact 1 mL liquid+vapor conservation");

            // AP5-E: Free-Fly locomotion mode vertical ascent & descent with zero gravity / zero floor snap
            {
                float flx = 16.384f, fly = 13.5f, flz = 16.384f;
                p_st.teleport_to_chunk(0, 0, 0, flx, fly, flz, false);
                runtime::FpsControllerState fly_ctrl{};
                fly_ctrl.free_fly = true;
                const float y_start = fly;
                for (int s = 0; s < 10; ++s) {
                    p_st.step_fps_controller(flx, fly, flz, fly_ctrl, 0.0f, 0.0f, 1.0f, false, false, false, false,
                                             0.05f);
                }
                const float y_after_up = fly;
                CHECK_MSG(y_after_up > y_start + 1.0f && !fly_ctrl.grounded,
                          "AP5-E: Free-Fly upward input must ascend cleanly without ground snap");
                for (int s = 0; s < 10; ++s) {
                    p_st.step_fps_controller(flx, fly, flz, fly_ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                             0.05f);
                }
                CHECK_MSG(std::fabs(fly - y_after_up) < 0.05f,
                          "AP5-E: Free-Fly neutral hover must hold altitude with zero gravity drop");
            }
        }

        // 3.26 Commit K: Unrounded 6-Face 20-Seed Seams, Mixed-LOD Raycasts, 2-Manifold, Streamer Edge Cases & Channels
        // Covers AP2-B13, AP2-E26..E28, AP2-E31..E34, AP8-B6, AP8-E4
        {
            // A. AP2-B13: Known-answer deterministic SDF sign & exact repeatability on seed 42
            {
                const Seed128 s42 = seed128_from_u64(0x1517E2026ull, 42ull);
                runtime::InfiniteWorldStreamer st42_a(s42, 1u, 16u, 320u);
                runtime::InfiniteWorldStreamer st42_b(s42, 1u, 16u, 320u);
                const float d_hub_a = st42_a.eval_world_sdf_global_mm(Vec3Mm{16'384, 12'400, 16'384});
                const float d_hub_b = st42_b.eval_world_sdf_global_mm(Vec3Mm{16'384, 12'400, 16'384});
                const float d_rock_a = st42_a.eval_world_sdf_global_mm(Vec3Mm{2'000, 3'000, 2'000});
                const float d_rock_b = st42_b.eval_world_sdf_global_mm(Vec3Mm{2'000, 3'000, 2'000});
                CHECK(d_hub_a == d_hub_b && d_hub_a > 1.0f);
                CHECK(d_rock_a == d_rock_b && d_rock_a < -2.0f);
            }

            // B. AP2-E26 & AP8-E4: Unrounded bidirectional 6-face seam test across 20 seeds (including cy <= -3)
            {
                auto extract_sn_for = [](runtime::InfiniteWorldStreamer& st, ChunkCoord3D cc) {
                    std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
                    int idx = 0;
                    for (std::int64_t dz = -1; dz <= 1; ++dz)
                        for (std::int64_t dy = -1; dy <= 1; ++dy)
                            for (std::int64_t dx = -1; dx <= 1; ++dx)
                                nb[static_cast<std::size_t>(idx++)] = st.ensure_plan(cc.x + dx, cc.y + dy, cc.z + dz);
                    const Vec3Mm orig{cc.x * kChunkExtentMm, cc.y * kChunkExtentMm, cc.z * kChunkExtentMm};
                    runtime::detail::ChunkEvalAccelerator accel;
                    accel.build(st.world_key(), st.macro_shift(), nb,
                                AabbMm{Vec3Mm{orig.x - 4096, orig.y - 4096, orig.z - 4096},
                                       Vec3Mm{orig.x + kChunkExtentMm + 4096, orig.y + kChunkExtentMm + 4096,
                                              orig.z + kChunkExtentMm + 4096}});
                    return geometry::extract_chunk_surface(cc, orig, 0u,
                                                           [&](Vec3Mm g_mm) -> float { return accel.eval_mm(g_mm); });
                };
                auto check_unrounded_bidir_seam_meshes = [&](const geometry::SurfaceNetMesh& ma,
                                                             const geometry::SurfaceNetMesh& mb, int axis,
                                                             double b_shift_m, const std::string& label) {
                    auto check_one_dir = [&](const geometry::SurfaceNetMesh& src, const geometry::SurfaceNetMesh& dst,
                                             double shift, int& matched_out, double& worst_pos_out,
                                             double& worst_ndot_out) {
                        constexpr double kChunkM = 32.768;
                        struct DstPt {
                            double p[3];
                            double nx, ny, nz;
                        };
                        std::vector<DstPt> dst_seam;
                        dst_seam.reserve(dst.vertices.size() / 4u + 64u);
                        for (const auto& vb : dst.vertices) {
                            DstPt dp{{static_cast<double>(vb.x), static_cast<double>(vb.y), static_cast<double>(vb.z)},
                                     static_cast<double>(vb.nx),
                                     static_cast<double>(vb.ny),
                                     static_cast<double>(vb.nz)};
                            dp.p[axis] += shift;
                            const double c = dp.p[axis];
                            const bool near_seam =
                                (shift > 0.0) ? (c >= kChunkM - 2.1 && c <= kChunkM + 1.1) : (c >= -2.1 && c <= 1.1);
                            if (near_seam) dst_seam.push_back(dp);
                        }
                        matched_out = 0;
                        worst_pos_out = 0.0;
                        worst_ndot_out = 1.0;
                        for (const auto& va : src.vertices) {
                            const double ga[3] = {static_cast<double>(va.x), static_cast<double>(va.y),
                                                  static_cast<double>(va.z)};
                            const bool on_seam = (shift > 0.0)
                                                     ? (ga[axis] >= kChunkM - 1.0241 && ga[axis] <= kChunkM + 1e-4)
                                                     : (ga[axis] >= -1.0241 && ga[axis] <= 1e-4);
                            bool inside = true;
                            for (int k = 0; k < 3; ++k) {
                                if (k != axis && (ga[k] < 0.0 || ga[k] > kChunkM)) inside = false;
                            }
                            if (!on_seam || !inside) continue;
                            double best_d2 = 1e18;
                            double best_ndot = -1.0;
                            for (const auto& dp : dst_seam) {
                                const double dx = ga[0] - dp.p[0], dy = ga[1] - dp.p[1], dz = ga[2] - dp.p[2];
                                const double d2 = dx * dx + dy * dy + dz * dz;
                                if (d2 < best_d2) {
                                    best_d2 = d2;
                                    best_ndot = static_cast<double>(va.nx) * dp.nx +
                                                static_cast<double>(va.ny) * dp.ny + static_cast<double>(va.nz) * dp.nz;
                                }
                            }
                            worst_pos_out = std::max(worst_pos_out, std::sqrt(best_d2));
                            worst_ndot_out = std::min(worst_ndot_out, best_ndot);
                            ++matched_out;
                        }
                    };
                    int m_ab = 0, m_ba = 0;
                    double err_ab = 0.0, err_ba = 0.0, ndot_ab = 1.0, ndot_ba = 1.0;
                    check_one_dir(ma, mb, b_shift_m, m_ab, err_ab, ndot_ab);
                    check_one_dir(mb, ma, -b_shift_m, m_ba, err_ba, ndot_ba);
                    // Float32 ULP at 32.768 m is ~3.8e-6 m, so unrounded tolerance is 1e-5 m
                    CHECK_MSG(m_ab > 0 && m_ba > 0 && err_ab < 1e-5 && err_ba < 1e-5 && ndot_ab > 0.9999 &&
                                  ndot_ba > 0.9999,
                              label + " seam fail: m=(" + std::to_string(m_ab) + "," + std::to_string(m_ba) +
                                  ") err=(" + std::to_string(err_ab) + "," + std::to_string(err_ba) + ") ndot=(" +
                                  std::to_string(ndot_ab) + "," + std::to_string(ndot_ba) + ")");
                };
                auto check_unrounded_bidir_seam = [&](runtime::InfiniteWorldStreamer& st, ChunkCoord3D ca,
                                                      ChunkCoord3D cb, int axis, double b_shift_m,
                                                      const std::string& label) {
                    const auto ma = extract_sn_for(st, ca);
                    const auto mb = extract_sn_for(st, cb);
                    check_unrounded_bidir_seam_meshes(ma, mb, axis, b_shift_m, label);
                };

                // All 6 faces (+/-X, +/-Y, +/-Z) on deep chunk (0, -3, 0) + 19 more distinct seeds (20 seeds total)
                const std::array<std::pair<ChunkCoord3D, int>, 6> dirs = {{{{1, 0, 0}, 0},
                                                                           {{-1, 0, 0}, 0},
                                                                           {{0, 1, 0}, 1},
                                                                           {{0, -1, 0}, 1},
                                                                           {{0, 0, 1}, 2},
                                                                           {{0, 0, -1}, 2}}};
                {
                    runtime::InfiniteWorldStreamer st_deep(seed128_from_u64(0x1517E2026ull, 42ull), 1u, 16u, 320u);
                    const ChunkCoord3D base{0, -3, 0};
                    const auto m_base = extract_sn_for(st_deep, base);
                    for (std::size_t d = 0; d < dirs.size(); ++d) {
                        const ChunkCoord3D nb_c{base.x + dirs[d].first.x, base.y + dirs[d].first.y,
                                                base.z + dirs[d].first.z};
                        const double shift =
                            (dirs[d].first.x + dirs[d].first.y + dirs[d].first.z > 0) ? +32.768 : -32.768;
                        // Only require shared seam vertices when the shared portal is open (or check open face on
                        // (0,0,0))
                        const auto p_base = st_deep.ensure_plan(base.x, base.y, base.z);
                        const bool open = (d == 0 && p_base->portal_e) || (d == 1 && p_base->portal_w) ||
                                          (d == 2 && p_base->portal_up) || (d == 3 && p_base->portal_down) ||
                                          (d == 4 && p_base->portal_s) || (d == 5 && p_base->portal_n);
                        if (open) {
                            const auto m_nb = extract_sn_for(st_deep, nb_c);
                            check_unrounded_bidir_seam_meshes(m_base, m_nb, dirs[d].second, shift,
                                                              "deep(0,-3,0) dir=" + std::to_string(d));
                        }
                    }
                    // Guaranteed all-6-face unrounded check around (0,0,0) (which has all 6 portals open)
                    const ChunkCoord3D c000{0, 0, 0};
                    const auto m_c000 = extract_sn_for(st_deep, c000);
                    for (std::size_t d = 0; d < dirs.size(); ++d) {
                        const ChunkCoord3D nb_c{dirs[d].first.x, dirs[d].first.y, dirs[d].first.z};
                        const double shift =
                            (dirs[d].first.x + dirs[d].first.y + dirs[d].first.z > 0) ? +32.768 : -32.768;
                        const auto m_nb = extract_sn_for(st_deep, nb_c);
                        check_unrounded_bidir_seam_meshes(m_c000, m_nb, dirs[d].second, shift,
                                                          "seed42 (0,0,0) face=" + std::to_string(d));
                    }
                }
                for (std::uint64_t si = 1u; si < 20u; ++si) {
                    const Seed128 s_i = seed128_from_u64(0x1517E2026ull, 100ull + si * 37ull);
                    runtime::InfiniteWorldStreamer st_i(s_i, 1u, 16u, 320u);
                    const std::size_t d = static_cast<std::size_t>(si % 6u);
                    const ChunkCoord3D c000{0, 0, 0};
                    const ChunkCoord3D nb_c{dirs[d].first.x, dirs[d].first.y, dirs[d].first.z};
                    const double shift = (dirs[d].first.x + dirs[d].first.y + dirs[d].first.z > 0) ? +32.768 : -32.768;
                    check_unrounded_bidir_seam(st_i, c000, nb_c, dirs[d].second, shift,
                                               "seed#" + std::to_string(si) + " face=" + std::to_string(d));
                }
            }

            // C. AP2-E27: Mixed-LOD (LOD0 adjacent to LOD1/LOD2) & coarse border overlap ray-cast test
            {
                runtime::InfiniteWorldStreamer st_lod(seed, 1u, 16u, 320u);
                const auto m0 = st_lod.build_chunk_mesh(0, 0, 0, 0u);
                const auto m1 = st_lod.build_chunk_mesh(1, 0, 0, 1u);
                const auto m2 = st_lod.build_chunk_mesh(1, 0, 0, 2u);
                // Coarse LOD1/LOD2 meshes include the 1-cell border overlap (x < 0) overlapping LOD0's [31.744, 32.768]
                float m1_min_x = 1e9f, m2_min_x = 1e9f, m0_max_x = -1e9f;
                for (const auto& v : m0.vertices)
                    m0_max_x = std::max(m0_max_x, v.x);
                for (const auto& v : m1.vertices)
                    m1_min_x = std::min(m1_min_x, v.x);
                for (const auto& v : m2.vertices)
                    m2_min_x = std::min(m2_min_x, v.x);
                // Physical seam overlap: LOD0 seam vertices occupy [31.744, 32.768] while LOD1/LOD2 skirts overlap back
                // into LOD0
                CHECK_MSG(m0_max_x >= 31.746f && m0_max_x > 32.768f + m1_min_x && m0_max_x > 32.768f + m2_min_x &&
                              m1_min_x <= 0.01f && m2_min_x <= 0.01f,
                          "Mixed-LOD seam overlap failed: m0_max_x=" + std::to_string(m0_max_x) +
                              " m1_min_x=" + std::to_string(m1_min_x) + " m2_min_x=" + std::to_string(m2_min_x));

                // Cast 16 radial rays from inside the +X portal tunnel toward the seam wall: every ray hits triangle
                const auto p0 = st_lod.ensure_plan(0, 0, 0);
                auto ray_hits_mesh = [](float ox, float oy, float oz, float dx, float dy, float dz,
                                        const runtime::ChunkMeshEntry& mesh, float x_off) -> bool {
                    for (std::size_t t = 0; t + 2u < mesh.indices.size(); t += 3u) {
                        const auto& a = mesh.vertices[mesh.indices[t]];
                        const auto& b = mesh.vertices[mesh.indices[t + 1u]];
                        const auto& c = mesh.vertices[mesh.indices[t + 2u]];
                        const float ax = a.x + x_off, ay = a.y, az = a.z;
                        const float e1x = (b.x + x_off) - ax, e1y = b.y - ay, e1z = b.z - az;
                        const float e2x = (c.x + x_off) - ax, e2y = c.y - ay, e2z = c.z - az;
                        const float hx = dy * e2z - dz * e2y, hy = dz * e2x - dx * e2z, hz = dx * e2y - dy * e2x;
                        const float det = e1x * hx + e1y * hy + e1z * hz;
                        if (std::fabs(det) < 1e-6f) continue;
                        const float inv_det = 1.0f / det;
                        const float sx = ox - ax, sy = oy - ay, sz = oz - az;
                        const float u = inv_det * (sx * hx + sy * hy + sz * hz);
                        if (u < -1e-4f || u > 1.0001f) continue;
                        const float qx = sy * e1z - sz * e1y, qy = sz * e1x - sx * e1z, qz = sx * e1y - sy * e1x;
                        const float v = inv_det * (dx * qx + dy * qy + dz * qz);
                        if (v < -1e-4f || u + v > 1.0001f) continue;
                        const float dist = inv_det * (e2x * qx + e2y * qy + e2z * qz);
                        if (dist > 0.05f && dist < 12.0f) return true;
                    }
                    return false;
                };
                int sealed_rays = 0;
                for (int ri = 0; ri < 16; ++ri) {
                    const float ang = static_cast<float>(ri) * (6.2831853f / 16.0f);
                    const float dy = std::sin(ang), dz = std::cos(ang);
                    if (ray_hits_mesh(32.5f, p0->portal_e_v, p0->portal_e_u, 0.15f, dy, dz, m0, 0.0f) ||
                        ray_hits_mesh(32.5f, p0->portal_e_v, p0->portal_e_u, 0.15f, dy, dz, m1, 32.768f)) {
                        ++sealed_rays;
                    }
                }
                CHECK_MSG(sealed_rays == 16, "Mixed-LOD0/LOD1 seam raycast detected gap: " +
                                                 std::to_string(sealed_rays) + "/16 rays sealed");
            }

            // D. AP2-E28: Real-chunk 2-manifold test on chunk (0,0,0) AND merged/welded 7-chunk neighborhood
            {
                auto check_manifold_mesh =
                    [](const std::vector<std::tuple<std::int64_t, std::int64_t, std::int64_t>>& pts_mm,
                       const std::vector<std::uint32_t>& tris, std::int64_t min_mm, std::int64_t max_mm,
                       std::size_t& non_manifold, std::size_t& unpaired_int, std::string* diag = nullptr) {
                        std::map<std::pair<std::uint32_t, std::uint32_t>, int> he_cnt;
                        for (std::size_t t = 0; t + 2u < tris.size(); t += 3u) {
                            const std::uint32_t i0 = tris[t + 0u], i1 = tris[t + 1u], i2 = tris[t + 2u];
                            if (i0 == i1 || i1 == i2 || i2 == i0) continue;
                            ++he_cnt[{i0, i1}];
                            ++he_cnt[{i1, i2}];
                            ++he_cnt[{i2, i0}];
                        }
                        auto is_int = [min_mm, max_mm](const std::tuple<std::int64_t, std::int64_t, std::int64_t>& p) {
                            const auto [px, py, pz] = p;
                            return px > min_mm && px < max_mm && py > min_mm && py < max_mm && pz > min_mm &&
                                   pz < max_mm;
                        };
                        non_manifold = 0;
                        unpaired_int = 0;
                        int shown = 0;
                        for (const auto& [he, cnt] : he_cnt) {
                            if (cnt != 1) {
                                ++non_manifold;
                                if (diag != nullptr && shown < 4) {
                                    const auto [x1, y1, z1] = pts_mm[he.first];
                                    const auto [x2, y2, z2] = pts_mm[he.second];
                                    *diag += " [cnt=" + std::to_string(cnt) + " (" + std::to_string(x1) + "," +
                                             std::to_string(y1) + "," + std::to_string(z1) + ")->(" +
                                             std::to_string(x2) + "," + std::to_string(y2) + "," + std::to_string(z2) +
                                             ")]";
                                    ++shown;
                                }
                            }
                            if (is_int(pts_mm[he.first]) && is_int(pts_mm[he.second])) {
                                auto tw = he_cnt.find({he.second, he.first});
                                if (tw == he_cnt.end() || tw->second != 1) ++unpaired_int;
                            }
                        }
                    };

                // 1) Single chunk (0,0,0) interior check (direct index topology)
                std::vector<std::tuple<std::int64_t, std::int64_t, std::int64_t>> p0_mm;
                p0_mm.reserve(m000.vertices.size());
                for (const auto& v : m000.vertices) {
                    p0_mm.emplace_back(static_cast<std::int64_t>(std::llround(static_cast<double>(v.x) * 1000.0)),
                                       static_cast<std::int64_t>(std::llround(static_cast<double>(v.y) * 1000.0)),
                                       static_cast<std::int64_t>(std::llround(static_cast<double>(v.z) * 1000.0)));
                }
                std::size_t non_manifold_edges = 0, unpaired_interior = 0;
                check_manifold_mesh(p0_mm, m000.indices, 1500, 31268, non_manifold_edges, unpaired_interior);
                CHECK_MSG(non_manifold_edges == 0u && unpaired_interior == 0u,
                          "Real chunk (0,0,0) Surface Nets mesh failed 2-manifold check: non_manifold=" +
                              std::to_string(non_manifold_edges) +
                              " unpaired_interior=" + std::to_string(unpaired_interior));

                // 2) Merged & integer-mm welded 27-chunk neighborhood ([-1,1]^3 around (0,0,0)):
                //    ALL edges inside [0, 32768]^3 (every face, edge & corner seam of (0,0,0)!) must be 2-manifold.
                std::map<std::tuple<std::int64_t, std::int64_t, std::int64_t>, std::uint32_t> weld_map;
                std::vector<std::tuple<std::int64_t, std::int64_t, std::int64_t>> welded_pts;
                std::vector<std::uint32_t> welded_tris;
                std::string per_chunk_diag;
                for (std::int64_t cz = -1; cz <= 1; ++cz) {
                    for (std::int64_t cy = -1; cy <= 1; ++cy) {
                        for (std::int64_t cx = -1; cx <= 1; ++cx) {
                            const ChunkCoord3D cc{cx, cy, cz};
                            const auto cm = extract_raw_sn(cc);
                            std::vector<std::tuple<std::int64_t, std::int64_t, std::int64_t>> cpts;
                            cpts.reserve(cm.vertices.size());
                            std::vector<std::uint32_t> remap(cm.vertices.size(), 0u);
                            for (std::size_t vi = 0; vi < cm.vertices.size(); ++vi) {
                                const auto& v = cm.vertices[vi];
                                const std::tuple<std::int64_t, std::int64_t, std::int64_t> key{
                                    cc.x * 32768LL +
                                        static_cast<std::int64_t>(std::llround(static_cast<double>(v.x) * 1000.0)),
                                    cc.y * 32768LL +
                                        static_cast<std::int64_t>(std::llround(static_cast<double>(v.y) * 1000.0)),
                                    cc.z * 32768LL +
                                        static_cast<std::int64_t>(std::llround(static_cast<double>(v.z) * 1000.0))};
                                cpts.push_back(key);
                                auto [it, ins] = weld_map.emplace(key, static_cast<std::uint32_t>(welded_pts.size()));
                                if (ins) welded_pts.push_back(key);
                                remap[vi] = it->second;
                            }
                            std::size_t c_nm = 0, c_unp = 0;
                            check_manifold_mesh(cpts, cm.indices, cc.x * 32768LL + 1500, cc.x * 32768LL + 31268, c_nm,
                                                c_unp);
                            if (c_nm > 0u) {
                                per_chunk_diag += " chunk(" + std::to_string(cx) + "," + std::to_string(cy) + "," +
                                                  std::to_string(cz) + ")=" + std::to_string(c_nm);
                            }
                            for (std::uint32_t idx : cm.indices)
                                welded_tris.push_back(remap[idx]);
                        }
                    }
                }
                std::size_t seam_nm = 0, seam_unpaired = 0;
                std::string seam_diag;
                check_manifold_mesh(welded_pts, welded_tris, -500, 33268, seam_nm, seam_unpaired, &seam_diag);
                CHECK_MSG(seam_nm == 0u && seam_unpaired == 0u,
                          "Merged & welded 27-chunk neighborhood failed 2-manifold check across chunk seams: "
                          "non_manifold=" +
                              std::to_string(seam_nm) + " unpaired_seam_interior=" + std::to_string(seam_unpaired) +
                              " per_chunk:[" + per_chunk_diag + "]" + seam_diag);
            }

            // E. AP2-E31 & AP8-B6: map_snapshot, light cap, dust toggle, <=8% flicker cap, LRU eviction, respawn,
            // beacon refusal, 7 damage sources
            {
                runtime::InfiniteWorldStreamer st_sc(seed, 1u, 8u, 320u);
                float lx = 16.384f, ly = 12.4f, lz = 16.384f;
                st_sc.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                const auto map_entries = st_sc.map_snapshot(2, 0);
                CHECK(map_entries.size() == 25u); // (2*2 + 1)^2 = 25 chunks in slice

                // Test max_point_lights cap (4, 8, 16) & volumetric_dust_enabled = false
                std::vector<render::GpuPresentationVertex> rv;
                std::vector<std::uint32_t> ri;
                render::SceneLightsUbo rl{};
                runtime::ScenePresentationOptions popt{};
                popt.max_point_lights = 4u;
                popt.volumetric_dust_enabled = false;
                popt.flicker_cap_frac = 0.08f;
                runtime::FpsControllerState lctrl{};
                lctrl.lantern_lit = true;
                lctrl.lamp_oil = 10.0f; // Low-oil sputter regime
                st_sc.build_render_scene(1.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr, nullptr, &lctrl,
                                         0.0f, 0.0f, &popt);
                CHECK_MSG(rl.meta[0] <= 4.0f, "max_point_lights=4 not enforced: got " + std::to_string(rl.meta[0]));
                CHECK_MSG(rl.env_params[0] == 0.0f, "volumetric_dust_enabled=false did not zero env_params.x");

                // Beacon refusal when no breadcrumb has been placed
                const auto b_refuse = st_sc.toggle_breadcrumb_beacon(lx, ly, lz, lctrl, 0.0f);
                CHECK(!b_refuse.active && !b_refuse.path_found);

                // AP8-B6 & D12: Sample actual time-varying low-oil handheld lamp + waystone emissive vertices
                // over 1.0 s and prove (a) flicker is active (>1%) and <=8% at cap=0.08, and (b) ==0% at cap=0.0!
                CHECK(st_sc.place_checkpoint_breadcrumb(lx, ly, lz, lctrl, 0.0f).placed);
                auto measure_emissive_peak_dev = [&](float cap_val) -> std::pair<float, float> {
                    runtime::ScenePresentationOptions fpopt = popt;
                    fpopt.flicker_cap_frac = cap_val;
                    float vmin = 1e9f, vmax = -1e9f, vsum = 0.0f;
                    constexpr int kFlickerSamples = 40;
                    for (int fi = 0; fi < kFlickerSamples; ++fi) {
                        const float ts = static_cast<float>(fi) * 0.025f;
                        rv.clear();
                        ri.clear();
                        st_sc.build_render_scene(ts, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr, nullptr,
                                                 &lctrl, 0.0f, 0.0f, &fpopt);
                        // Sample the handheld lamp flame vertices (mat_tag==106 near camera) & waystone core
                        float max_em = 0.0f;
                        for (const auto& v : rv) {
                            if (v.r > 1.05f || v.g > 1.05f || v.b > 1.05f) {
                                const float dx = v.x - lx, dy = v.y - ly, dz = v.z - lz;
                                if (dx * dx + dy * dy + dz * dz < 4.0f) {
                                    max_em = std::max(max_em, std::max({v.r, v.g, v.b}));
                                }
                            }
                        }
                        vmin = std::min(vmin, max_em);
                        vmax = std::max(vmax, max_em);
                        vsum += max_em;
                    }
                    const float mean_v = vsum / static_cast<float>(kFlickerSamples);
                    const float dev = (mean_v > 1e-4f) ? std::max(vmax - mean_v, mean_v - vmin) / mean_v : 0.0f;
                    return {mean_v, dev};
                };
                const auto [em_mean_8, em_dev_8] = measure_emissive_peak_dev(0.08f);
                const auto [em_mean_0, em_dev_0] = measure_emissive_peak_dev(0.0f);
                CHECK_MSG(em_mean_8 > 1.0f && em_dev_8 > 0.01f && em_dev_8 <= 0.081f,
                          "D12/AP8-B6: low-oil lamp/waystone flicker must be active and <=8% (mean=" +
                              std::to_string(em_mean_8) + " dev=" + std::to_string(em_dev_8 * 100.0f) + "%)");
                CHECK_MSG(em_mean_0 > 1.0f && em_dev_0 < 1e-4f,
                          "D12/AP8-B6: flicker_cap=0 must eliminate temporal flicker (dev=" +
                              std::to_string(em_dev_0 * 100.0f) + "%)");

                // Respawn fallback restores full HP and valid open void position at Sanctum (0,0,0)
                st_sc.apply_player_damage(lctrl, 150.0f, "test_lethal");
                CHECK(lctrl.is_dead && lctrl.health_hp <= 0.0f);
                st_sc.respawn_player(lx, ly, lz, lctrl, true);
                CHECK(!lctrl.is_dead && lctrl.health_hp == lctrl.max_health_hp &&
                      st_sc.eval_local_sdf(lx, ly, lz) > 0.2f);

                // All 7 lethal/survival damage sources cause HP loss via apply_player_damage / survival systems
                for (const std::string_view cause :
                     {"predator", "dart_trap", "fall_impact", "hypoxia", "drowning", "hypothermia", "roof_collapse"}) {
                    runtime::FpsControllerState dctrl{};
                    st_sc.apply_player_damage(dctrl, 18.0f, cause);
                    CHECK(dctrl.health_hp < 100.0f);
                }

                // LRU eviction triggers when travelling across chunks under tight cache budget (max_cached_meshes=8)
                for (int step = 1; step <= 6; ++step) {
                    st_sc.teleport_to_chunk(step * 2, 0, 0, lx, ly, lz, true);
                }
                CHECK_MSG(st_sc.evicted_meshes() > 0u, "Expected LRU mesh eviction under tight cache budget");
            }

            // F. AP2-E32 & AP2-E34: Real worker-pool async LOD0/1/2 streaming & dynamic entity 1T == 4T identity
            {
                runtime::InfiniteWorldStreamer aw1(seed, 1u);
                runtime::InfiniteWorldStreamer aw4(seed, 4u);
                float x1 = 16.384f, y1 = 12.4f, z1 = 16.384f;
                float x4 = 16.384f, y4 = 12.4f, z4 = 16.384f;
                aw1.teleport_to_chunk(0, 0, 0, x1, y1, z1, false);
                aw4.teleport_to_chunk(0, 0, 0, x4, y4, z4, false);
                for (int hop = 0; hop < 4; ++hop) {
                    z1 -= 32.768f;
                    z4 -= 32.768f;
                    (void)aw1.update_player(x1, y1, z1, 0.0f, 0.0f, -4.0f, false);
                    (void)aw4.update_player(x4, y4, z4, 0.0f, 0.0f, -4.0f, false);
                }
                aw1.flush_streaming();
                aw4.flush_streaming();
                const auto e1 = aw1.snapshot_entities();
                const auto e4 = aw4.snapshot_entities();
                CHECK(!e1.empty() && e1.size() == e4.size());
                bool ent_match = (e1.size() == e4.size());
                for (std::size_t i = 0; ent_match && i < e1.size(); ++i) {
                    if (e1[i].id != e4[i].id || e1[i].pos_mm != e4[i].pos_mm) ent_match = false;
                }
                CHECK_MSG(ent_match, "Async 1T vs 4T dynamic entity streaming diverged");

                // Confirm worker-pool LOD0, LOD1, LOD2 scenes match identically between 1T and 4T
                std::vector<render::GpuPresentationVertex> v1, v4;
                std::vector<std::uint32_t> i1, i4;
                render::SceneLightsUbo l1{}, l4{};
                aw1.build_render_scene(1.0f, x1, y1, z1, 0.0f, 0.0f, 0.0f, 0.0f, v1, i1, l1);
                aw4.build_render_scene(1.0f, x4, y4, z4, 0.0f, 0.0f, 0.0f, 0.0f, v4, i4, l4);
                CHECK(aw1.last_lod_stats().lod0_chunks >= 1u && aw1.last_lod_stats().lod1_chunks >= 1u);
                CHECK(v1.size() == v4.size() && i1 == i4);
            }

            // G. AP2-E33: Active SpatialGasGrid, FlashFloodGrid, ActiveFire & non-default StructuralSpan WLD3
            // round-trip
            {
                auto rules_rt = *config::resolve_rule_stack("default", seed);
                world::World w_rt = world::World::create(seed, rules_rt);
                simulation::run_world_genesis(w_rt, 80u);
                simulation::transition_region_tier(w_rt, ChunkCoord3D{0, 0, 0}, world::RealizationTier::R4);
                (void)simulation::inject_flash_flood_surge(w_rt, 0u, ChunkCoord3D{0, 0, 0}, 8, 8, 450'000LL, 0u);
                world::ActiveFire af{};
                af.id = StableId{0xF1E1ull, 1ull};
                af.chamber_index = 0u;
                af.gas_zone = 1u;
                af.fuel_g = 2400;
                af.temperature_mK = 1'120'000;
                af.shielded_safety_lamp = false;
                af.active = true;
                w_rt.Rho.fires.push_back(af);
                simulation::step_world_tick(w_rt, kEnvStepTicks20Hz, nullptr);
                CHECK(!w_rt.Rho.spans.empty());
                if (!w_rt.Rho.spans.empty()) {
                    w_rt.Rho.spans[0].gsi = 41;
                    w_rt.Rho.spans[0].shoring_support_mm = 900;
                    w_rt.Rho.spans[0].iron_corrosion_u16 = 1234;
                }
                const Blake3Hash h_rt_before = w_rt.compute_authoritative_hash();

                const auto rt_path = std::filesystem::temp_directory_path() / "islwe_gate3_active_channels.islwe";
                std::error_code rt_ec;
                std::filesystem::remove(rt_path, rt_ec);
                auto sc = persistence::SaveContainer::create_new(rt_path, w_rt.Omega.world_id, seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(w_rt, true).has_value());
                auto ro = persistence::SaveContainer::open_existing(rt_path);
                CHECK(ro.has_value());
                if (ro) {
                    auto lw = ro->load_world_snapshot();
                    CHECK(lw.has_value());
                    if (lw) {
                        CHECK(lw->compute_authoritative_hash() == h_rt_before);
                        CHECK(!lw->Hcal.gas_grids.empty() && !lw->Hcal.surge_grids.empty() && !lw->Rho.fires.empty());
                        CHECK(!lw->Rho.spans.empty() && lw->Rho.spans[0].gsi == 41 &&
                              lw->Rho.spans[0].shoring_support_mm == 900 &&
                              lw->Rho.spans[0].iron_corrosion_u16 == 1234);
                    }
                }
                std::filesystem::remove(rt_path, rt_ec);
            }

            // H. AP2-D24 + N1 + N2 + N12: Active-play save -> restart -> load round-trip (zero inject-on-failure
            // fallbacks)
            {
                auto rules_d24 = *config::resolve_rule_stack("default", seed);
                world::World w1 = world::World::create(seed, rules_d24);
                simulation::run_world_genesis(w1, 80u);
                runtime::InfiniteWorldStreamer st_d1(seed, 1u, 16u, 320u);
                st_d1.set_attached_world(&w1);
                float sx = 16.384f, sy = 12.4f, sz = 16.384f;
                st_d1.teleport_to_chunk(0, 0, 0, sx, sy, sz, false);
                st_d1.flush_streaming();
                st_d1.sync_chunk_to_world(w1, ChunkCoord3D{0, 0, 0});
                st_d1.sync_chunk_to_world(w1, ChunkCoord3D{1, 0, 0}); // Delver mine span (shoring_support_mm = 1200)

                // N1 & N2 pre-check: fresh world with genesis/Delver-mine Rho.spans & NPC 0 visited chunks
                // MUST restore ZERO player shoring posts and ZERO player explored chunks!
                const runtime::FpsControllerState c_probe{};
                const float sf_before_fresh_save =
                    st_d1.sample_local_environment(sx, sy, sz, c_probe, 0.0f).safety_factor;
                const auto fresh_path = std::filesystem::temp_directory_path() / "islwe_gate3_n1_n2_fresh.islwe";
                std::error_code d24_ec;
                std::filesystem::remove(fresh_path, d24_ec);
                {
                    auto sc_f = persistence::SaveContainer::create_new(fresh_path, w1.Omega.world_id, seed);
                    CHECK(sc_f.has_value() && sc_f->save_world_snapshot(w1, true).has_value());
                    auto ro_f = persistence::SaveContainer::open_existing(fresh_path);
                    CHECK(ro_f.has_value());
                    if (ro_f) {
                        auto lw_f = ro_f->load_world_snapshot();
                        CHECK(lw_f.has_value());
                        if (lw_f) {
                            runtime::InfiniteWorldStreamer st_f(seed, 1u, 16u, 320u);
                            st_f.set_attached_world(&*lw_f);
                            float fx = sx, fy = sy, fz = sz;
                            st_f.teleport_to_chunk(0, 0, 0, fx, fy, fz, false);
                            st_f.flush_streaming();
                            st_f.sync_world_edits_from_dcal(*lw_f, true);
                            CHECK_MSG(
                                st_f.shoring_post_count(ChunkCoord3D{0, 0, 0}) == 0u &&
                                    st_f.shoring_post_count(ChunkCoord3D{1, 0, 0}) == 0u &&
                                    st_f.snapshot_shoring_posts().empty(),
                                "N1 regression: phantom timber shoring posts appeared after loading unshored world!");
                            const float sf_after_fresh_load =
                                st_f.sample_local_environment(fx, fy, fz, c_probe, 0.0f).safety_factor;
                            CHECK_MSG(std::fabs(sf_after_fresh_load - sf_before_fresh_save) < 1e-4f,
                                      "N1 regression: Hoek-Brown SF changed after save/load with zero player shoring!");
                            CHECK_MSG(st_f.snapshot_visited_chunks().empty(),
                                      "N2 regression: NPC Kappa visited_chunks leaked into player explored graph!");
                        }
                    }
                }
                std::filesystem::remove(fresh_path, d24_ec);

                runtime::FpsControllerState c1{};
                // 1. Record player exploration at a real open-air point in (0,0,0) (which NPC 0 ALSO knows; guards N2)
                const float exp_lx = sx + 0.75f, exp_ly = sy, exp_lz = sz - 0.50f;
                st_d1.record_player_exploration(exp_lx, exp_ly, exp_lz, c1, 0.0f, false);
                const Vec3Mm expected_exp_mm{
                    static_cast<std::int64_t>(std::llround(static_cast<double>(exp_lx) * 1000.0)),
                    static_cast<std::int64_t>(
                        std::llround(static_cast<double>(exp_ly - c1.eye_height_m + 0.30f) * 1000.0)),
                    static_cast<std::int64_t>(std::llround(static_cast<double>(exp_lz) * 1000.0))};
                const auto bc1 = st_d1.place_checkpoint_breadcrumb(sx, sy, sz, c1, 0.0f);
                CHECK(bc1.placed);

                // 2. Place chalk blaze via real game handler at pinned wall coordinate in {0,0,0} (zero search loop!)
                constexpr float kInvSqrt2 = 0.70710678f;
                const bool blazed = st_d1.place_chalk_blaze(sx + kInvSqrt2 * 6.0f, sy, sz + kInvSqrt2 * 6.0f, kInvSqrt2,
                                                            0.0f, kInvSqrt2, 2u);
                CHECK_MSG(blazed, "3.26H: real place_chalk_blaze handler must succeed on a real wall (no fallback)");

                // 3. Anchor steel piton guideline (Dcal.guidelines)
                std::int32_t rope_mm = 100'000;
                CHECK(st_d1.anchor_guideline_piton(sx, sy, sz, 0.0f, 0.0f, -1.0f, &rope_mm));

                // 4. Erect exactly ONE player timber shoring post via real handler (zero fallback!)
                CHECK_MSG(st_d1.erect_timber_shoring(sx, sy, sz, 0.0f, -1.0f),
                          "3.26H: real erect_timber_shoring handler must succeed (no fallback)");
                const auto placed_posts = st_d1.snapshot_shoring_posts();
                CHECK_MSG(placed_posts.size() == 1u && st_d1.shoring_post_count(ChunkCoord3D{0, 0, 0}) == 1u,
                          "3.26H: expected exactly 1 player-placed shoring post");

                // 5. Toggle sluice gate (Dcal.sluice_apertures + Hcal)
                CHECK(st_d1.toggle_nearest_sluice(sx, sy, sz));

                // 6. Exercise REAL try_interact on a portcullis/mechanism & a collectible item (no direct command
                // bypass!)
                const auto snap1 = st_d1.snapshot_entities();
                StableId test_gate_id{};
                bool test_gate_target = false;
                StableId test_item_id{};
                Vec3Mm test_item_pos_mm{};
                for (const auto& e : snap1) {
                    if (!e.active) continue;
                    if ((e.kind == runtime::InteractiveKind::PortcullisLever ||
                         e.kind == runtime::InteractiveKind::PressureTrap ||
                         e.kind == runtime::InteractiveKind::HoistLift) &&
                        test_gate_id.is_null()) {
                        const float elx = static_cast<float>(e.pos_mm.x) * 0.001f;
                        const float ely = static_cast<float>(e.pos_mm.y) * 0.001f + 0.9f;
                        const float elz = static_cast<float>(e.pos_mm.z) * 0.001f;
                        test_gate_target = !e.toggled;
                        const auto ir = st_d1.try_interact(elx, ely, elz + 1.0f, 0.0f, 0.0f, -1.0f, &c1);
                        if (ir.triggered) test_gate_id = e.id;
                    } else if ((e.kind == runtime::InteractiveKind::CollectibleArtifact ||
                                e.kind == runtime::InteractiveKind::CollectibleOre ||
                                e.kind == runtime::InteractiveKind::CollectibleMap ||
                                e.kind == runtime::InteractiveKind::HarvestableFlora) &&
                               test_item_id.is_null()) {
                        const float elx = static_cast<float>(e.pos_mm.x) * 0.001f;
                        const float ely = static_cast<float>(e.pos_mm.y) * 0.001f + 0.8f;
                        const float elz = static_cast<float>(e.pos_mm.z) * 0.001f;
                        const auto ir = st_d1.try_interact(elx, ely, elz + 0.9f, 0.0f, -0.2f, -1.0f, &c1);
                        if (ir.item_collected) {
                            test_item_id = e.id;
                            test_item_pos_mm = e.pos_mm;
                        }
                    }
                }
                CHECK_MSG(!test_gate_id.is_null() && !test_item_id.is_null(),
                          "3.26H: real try_interact must toggle a gate/mechanism and collect a real item");

                // 7. Record an SDF excavation (Dcal.sdf_edits)
                simulation::apply_recorded_command(
                    w1, simulation::RecordedCommand{{}, "excavate", 16'384, 12'400, 14'500, 1'150, {0, 0, 0}, {}});
                st_d1.sync_world_edits_from_dcal(w1, false);
                st_d1.flush_streaming();

                const Blake3Hash h_d24_before = w1.compute_authoritative_hash();
                const auto d24_path = std::filesystem::temp_directory_path() / "islwe_gate3_d24_active_play.islwe";
                std::filesystem::remove(d24_path, d24_ec);
                auto sc24 = persistence::SaveContainer::create_new(d24_path, w1.Omega.world_id, seed);
                CHECK(sc24.has_value() && sc24->save_world_snapshot(w1, true).has_value());

                // Restart: brand-new World + brand-new InfiniteWorldStreamer loaded solely from saved WLD4
                auto ro24 = persistence::SaveContainer::open_existing(d24_path);
                CHECK(ro24.has_value());
                if (ro24) {
                    auto lw24 = ro24->load_world_snapshot();
                    CHECK(lw24.has_value());
                    if (lw24) {
                        CHECK_MSG(lw24->compute_authoritative_hash() == h_d24_before,
                                  "AP2-D24 active-play authoritative hash must match identically across save/load");
                        // N12: collected entity record in WLD4 E.entities must carry real pos_mm, not fabricated center
                        bool real_pos_saved = false;
                        for (const auto& we : lw24->E.entities) {
                            if (we.id == test_item_id) {
                                real_pos_saved =
                                    (we.pos.x_mm == test_item_pos_mm.x && we.pos.y_mm == test_item_pos_mm.y &&
                                     we.pos.z_mm == test_item_pos_mm.z);
                                break;
                            }
                        }
                        CHECK_MSG(real_pos_saved, "N12 regression: E.entities record stored fabricated position!");

                        runtime::InfiniteWorldStreamer st_d2(seed, 1u, 16u, 320u);
                        st_d2.set_attached_world(&*lw24);
                        float sx2 = 16.384f, sy2 = 12.4f, sz2 = 16.384f;
                        st_d2.teleport_to_chunk(0, 0, 0, sx2, sy2, sz2, false);
                        st_d2.flush_streaming();
                        st_d2.sync_world_edits_from_dcal(*lw24, true);

                        ChunkCoord3D r_bc_c{};
                        Vec3Mm r_bc_mm{};
                        CHECK(st_d2.get_breadcrumb(r_bc_c, r_bc_mm) && r_bc_c == bc1.chunk && r_bc_mm == bc1.global_mm);
                        // N2: player explored chunks MUST contain ONLY (0,0,0) with player's real traversed position!
                        const auto r_visited = st_d2.snapshot_visited_chunks();
                        const auto r_exp_nodes = st_d2.snapshot_explored_node_positions();
                        const ChunkCoord3D c000{0, 0, 0};
                        const ChunkCoord3D c100{1, 0, 0};
                        const bool n2_ok = (r_visited.size() == 1u && r_visited[0] == c000 &&
                                            r_exp_nodes.size() == 1u && r_exp_nodes[0] == expected_exp_mm);
                        CHECK_MSG(
                            n2_ok,
                            "N2 regression: player-only visited_chunks or real traversed position failed restore!");
                        // N1: shoring MUST restore EXACTLY the 1 player post at its exact base_mm & ceil_y_mm!
                        const auto r_posts = st_d2.snapshot_shoring_posts();
                        const bool n1_ok =
                            (st_d2.shoring_post_count(c000) == 1u && st_d2.shoring_post_count(c100) == 0u &&
                             r_posts.size() == 1u && placed_posts.size() == 1u &&
                             r_posts[0].base_mm == placed_posts[0].base_mm &&
                             r_posts[0].ceil_y_mm == placed_posts[0].ceil_y_mm);
                        CHECK_MSG(n1_ok, "N1 regression: exact player shoring post position/count failed round-trip!");
                        CHECK(!lw24->Dcal.chalk_blazes.empty() && !lw24->Dcal.guidelines.empty());
                        CHECK(!lw24->Dcal.sluice_apertures.empty() && !lw24->Dcal.sdf_edits.empty());

                        const auto snap2 = st_d2.snapshot_entities();
                        bool gate_restored_state = false;
                        bool item_restored_inactive = false;
                        for (const auto& e : snap2) {
                            if (e.id == test_gate_id && e.toggled == test_gate_target) gate_restored_state = true;
                            if (e.id == test_item_id && !e.active) item_restored_inactive = true;
                        }
                        CHECK_MSG(gate_restored_state,
                                  "AP2-D24 portcullis/mechanism toggled state must restore on load");
                        CHECK_MSG(item_restored_inactive,
                                  "AP2-D24 collected entity inactive state must restore on load");
                    }
                }
                std::filesystem::remove(d24_path, d24_ec);
            }

            // I. 2.18 speleothem_sync must NOT depend on background LOD0 mesh cache timing
            {
                const Seed128 s_sp = seed128_from_u64(0x1517E2026ull, 2180ull);
                auto rules_sp = config::resolve_rule_stack("determinism_reference", s_sp);
                CHECK(rules_sp.has_value());
                if (rules_sp) {
                    world::World w_nomesh = world::World::create(s_sp, *rules_sp);
                    world::World w_premesh = world::World::create(s_sp, *rules_sp);
                    simulation::run_world_genesis(w_nomesh, 40u);
                    simulation::run_world_genesis(w_premesh, 40u);

                    runtime::InfiniteWorldStreamer st_nomesh(s_sp, 1u, 16u, 320u);
                    runtime::InfiniteWorldStreamer st_premesh(s_sp, 1u, 16u, 320u);
                    // Fixed non-dungeon, non-settlement chunk that genuinely emits speleothem drips/columns
                    constexpr ChunkCoord3D target_c{-1, -1, -2};
                    const auto pl_sp218 = st_premesh.ensure_plan(target_c.x, target_c.y, target_c.z);
                    const auto m0_sp218 = st_premesh.build_chunk_mesh(target_c.x, target_c.y, target_c.z, 0u);
                    CHECK_MSG(pl_sp218 && pl_sp218->archetype != runtime::ChunkArchetype::AncientDungeon &&
                                  pl_sp218->archetype != runtime::ChunkArchetype::SubterraneanSettlement &&
                                  (m0_sp218.stalactite_drip_tips > 0 || m0_sp218.calcite_column_support_mm > 0),
                              "2.18 test expected fixed chunk {-1,-1,-2} to emit speleothem drips/columns");
                    // Populate LOD0 mesh cache ONLY in st_premesh (via synchronous update_player), leave st_nomesh
                    // unmeshed
                    float px = 16.384f, py = 12.0f, pz = 16.384f;
                    st_premesh.teleport_to_chunk(target_c.x, target_c.y, target_c.z, px, py, pz, true);
                    st_premesh.sync_chunk_to_world(w_premesh, target_c);

                    st_nomesh.sync_chunk_to_world(w_nomesh, target_c);

                    CHECK_MSG(w_nomesh.compute_authoritative_hash() == w_premesh.compute_authoritative_hash(),
                              "2.18 speleothem_sync diverged depending on whether LOD0 mesh was cached!");
                    const auto pit_a = w_nomesh.Psi.chunks.find(target_c);
                    const auto pit_b = w_premesh.Psi.chunks.find(target_c);
                    CHECK_MSG(pit_a != w_nomesh.Psi.chunks.end() && pit_b != w_premesh.Psi.chunks.end() &&
                                  pit_a->second.last_drip_rate_hz == pit_b->second.last_drip_rate_hz,
                              "2.18 Psi drip rate must match identically without mesh cache");
                }
            }

            // J. D6 (per-chunk GPU eviction), D7 (64-bit macro-keyed RenderChunkMeshKey), and D8 (LOD1/LOD2 horizon)
            {
                struct TrackingGpuMeshSink final : render::StaticGpuMeshSink {
                    std::map<render::RenderChunkMeshKey, std::uint64_t> resident;
                    std::size_t evictions{0};
                    std::size_t clears{0};
                    bool initialized() const noexcept override { return true; }
                    Status upload_chunk_mesh(render::RenderChunkMeshKey key, std::uint64_t gen,
                                             const std::vector<render::GpuPresentationVertex>&,
                                             const std::vector<std::uint32_t>&) override {
                        resident[key] = gen;
                        return kStatusOk;
                    }
                    void evict_chunk_mesh(render::RenderChunkMeshKey key) override {
                        if (resident.erase(key) > 0u) ++evictions;
                    }
                    void clear_chunk_meshes() override {
                        resident.clear();
                        ++clears;
                    }
                };

                // D7: verify 64-bit RenderChunkMeshKey distinguishes macro regions and >32-bit chunk coords
                const render::RenderChunkMeshKey k_m0{0, 0, 0, 0, 0, 0, 0u};
                const render::RenderChunkMeshKey k_m1{1, 0, 0, 0, 0, 0, 0u};
                const render::RenderChunkMeshKey k_big{0, 0, 0, 5'000'000'000LL, 0, 0, 0u};
                const render::RenderChunkMeshKey k_trunc{
                    0, 0, 0, static_cast<std::int64_t>(static_cast<std::int32_t>(5'000'000'000LL)), 0, 0, 0u};
                CHECK_MSG(k_m0 != k_m1 && k_big != k_trunc,
                          "D7: RenderChunkMeshKey must preserve 64-bit macro & chunk coords");

                // D8: verify Low (48) gets LOD1, High (96) gets LOD0 + LOD1 + LOD2, and Ultra has 160 cache budget
                auto r_low = *config::resolve_rule_stack("default", seed);
                config::apply_quality_tier(r_low, config::QualityTier::Low);
                auto r_high = *config::resolve_rule_stack("default", seed);
                config::apply_quality_tier(r_high, config::QualityTier::High);
                auto r_ultra = *config::resolve_rule_stack("default", seed);
                config::apply_quality_tier(r_ultra, config::QualityTier::Ultra);
                CHECK_MSG(r_low.presentation.max_cached_chunk_meshes == 48u &&
                              r_high.presentation.max_cached_chunk_meshes == 96u &&
                              r_ultra.presentation.max_cached_chunk_meshes == 160u,
                          "D8: quality tier mesh budgets must be Low=48, High=96, Ultra=160");

                TrackingGpuMeshSink sink;
                std::vector<render::GpuPresentationVertex> rv;
                std::vector<std::uint32_t> ri;
                render::SceneLightsUbo rl{};
                std::vector<render::StaticChunkDraw> sdraws;
                runtime::ScenePresentationOptions popt{};
                popt.static_gpu_renderer = &sink;
                popt.static_chunk_draws_out = &sdraws;

                // Test Low tier (48): LOD0 + LOD1 horizon AND bounded GPU eviction across teleports (D6 + D8)
                {
                    runtime::InfiniteWorldStreamer st_low(seed, 0u, r_low.presentation.max_cached_chunk_meshes, 160u);
                    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
                    st_low.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                    st_low.build_render_scene(0.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr, nullptr,
                                              nullptr, 0.0f, 0.0f, &popt);
                    const auto lod_low = st_low.last_lod_stats();
                    CHECK_MSG(lod_low.lod0_chunks >= 27u && lod_low.lod1_chunks >= 8u,
                              "D8: Low tier (48) must stream LOD0 + LOD1 horizon (got lod0=" +
                                  std::to_string(lod_low.lod0_chunks) + " lod1=" + std::to_string(lod_low.lod1_chunks) +
                                  ")");

                    // Teleport to far-apart chunks so LRU eviction fires and GPU resident map stays bounded!
                    for (std::int64_t tx : {8LL, 16LL}) {
                        st_low.teleport_to_chunk(tx, 0, 0, lx, ly, lz, true);
                        st_low.build_render_scene(0.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr,
                                                  nullptr, nullptr, 0.0f, 0.0f, &popt);
                    }
                    CHECK_MSG(sink.evictions > 0u && sink.resident.size() <= r_low.presentation.max_cached_chunk_meshes,
                              "D6: static GPU chunk meshes must be evicted on LRU trim (evictions=" +
                                  std::to_string(sink.evictions) + " resident=" + std::to_string(sink.resident.size()) +
                                  ")");

                    // D6 + D7: shift_macro MUST clear old province GPU meshes and tag new ones with macro_x == 1
                    st_low.shift_macro(1, 0, 0, false);
                    st_low.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                    st_low.build_render_scene(0.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl, nullptr, nullptr,
                                              nullptr, 0.0f, 0.0f, &popt);
                    bool all_macro1 = !sink.resident.empty();
                    for (const auto& [rk, gen] : sink.resident) {
                        (void)gen;
                        if (rk.macro_x != 1) all_macro1 = false;
                    }
                    CHECK_MSG(
                        sink.clears >= 1u && all_macro1,
                        "D6/D7: shift_macro must clear old province GPU meshes and key new meshes with macro_x==1");
                }

                // Test High tier (96): must stream LOD0 + LOD1 + LOD2 horizon (D8)
                {
                    runtime::InfiniteWorldStreamer st_hi(seed, 0u, r_high.presentation.max_cached_chunk_meshes, 320u);
                    float lx = 16.384f, ly = 12.4f, lz = 16.384f;
                    st_hi.teleport_to_chunk(0, 0, 0, lx, ly, lz, true);
                    st_hi.build_render_scene(0.0f, lx, ly, lz, 0.0f, 0.0f, 0.0f, 0.0f, rv, ri, rl);
                    const auto lod_hi = st_hi.last_lod_stats();
                    CHECK_MSG(lod_hi.lod0_chunks >= 27u && lod_hi.lod1_chunks >= 16u && lod_hi.lod2_chunks >= 4u,
                              "D8: High tier (96) must stream LOD0 + LOD1 + LOD2 horizon (got lod0=" +
                                  std::to_string(lod_hi.lod0_chunks) + " lod1=" + std::to_string(lod_hi.lod1_chunks) +
                                  " lod2=" + std::to_string(lod_hi.lod2_chunks) + ")");
                }
            }

            // 3.26K Part 2 Regression Guards: 2.2 (scoped sluice), 2.4 (water current), 2.6 (non-latching piezo),
            // 2.10 (M history merge), 2.12 (bridge orientation), and 2.14 (rock boulder sinks in water)
            {
                const auto rules_reg = config::resolve_rule_stack("determinism_reference", seed);
                CHECK(rules_reg.has_value());
                world::World wreg = world::World::create(seed, *rules_reg);
                simulation::run_world_genesis(wreg, 100u);
                runtime::InfiniteWorldStreamer st_reg(seed, 1u, 16u, 320u);
                st_reg.set_attached_world(&wreg);

                // 2.2 Sluice wheel toggle MUST change only conduits incident to its own chunk, NOT unrelated sluice
                // gates!
                const ChunkCoord3D c_local{0, 0, 0};
                const ChunkCoord3D c_settle = c_settle0;
                const ChunkCoord3D c_far1{c_settle.x + 10, c_settle.y, c_settle.z};
                const ChunkCoord3D c_far2{c_settle.x + 11, c_settle.y, c_settle.z};
                st_reg.sync_chunk_to_world(wreg, c_settle);
                std::uint32_t idx_settle = 0xFFFFFFFFu;
                for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(wreg.Hcal.chambers.size()); ++ci) {
                    if (wreg.Hcal.chambers[ci].chunk == c_settle) {
                        idx_settle = ci;
                        break;
                    }
                }
                CHECK(idx_settle < wreg.Hcal.chambers.size());
                world::HydroChamberNode ch_f1 = wreg.Hcal.chambers[0];
                ch_f1.chunk = c_far1;
                world::HydroChamberNode ch_f2 = wreg.Hcal.chambers[0];
                ch_f2.chunk = c_far2;
                const std::uint32_t idx_f1 = static_cast<std::uint32_t>(wreg.Hcal.chambers.size());
                wreg.Hcal.chambers.push_back(ch_f1);
                const std::uint32_t idx_f2 = static_cast<std::uint32_t>(wreg.Hcal.chambers.size());
                wreg.Hcal.chambers.push_back(ch_f2);
                const std::size_t local_sl_idx = wreg.Hcal.conduits.size();
                wreg.Hcal.conduits.push_back(world::HydroConduitEdge{
                    0u, idx_settle, world::HydraulicEdgeModelId::SluiceGate, 10'000, 120, 12'345u, 60, 0, 0});
                const std::size_t far_sl_idx = wreg.Hcal.conduits.size();
                wreg.Hcal.conduits.push_back(world::HydroConduitEdge{
                    idx_f1, idx_f2, world::HydraulicEdgeModelId::SluiceGate, 10'000, 120, 23'456u, 60, 0, 0});
                float lx = 16.384f, ly = 12.4f, lz = 16.384f;
                st_reg.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, lx, ly, lz, false);
                st_reg.flush_streaming();
                CHECK(st_reg.toggle_nearest_sluice(lx, ly, lz));
                CHECK_MSG(wreg.Hcal.conduits[local_sl_idx].aperture_u16 != 12'345u,
                          "2.2: toggling local sluice wheel must actuate its chunk's incident sluice gate");
                CHECK_MSG(wreg.Hcal.conduits[far_sl_idx].aperture_u16 == 23'456u,
                          "2.2: toggling local sluice wheel must NOT open unrelated distant sluice gates");

                // 2.10 sync_chunk_to_world MUST preserve existing historical M soot/wetness/ochre marks!
                auto& hist_m = wreg.M.chunks[c_local];
                hist_m.chunk = c_local;
                hist_m.wetness_u16 = 65535u;
                hist_m.soot_u16 = 65535u;
                hist_m.yellowboy_ochre_u16 = 54321u;
                st_reg.sync_chunk_to_world(wreg, c_local);
                CHECK_MSG(wreg.M.chunks[c_local].wetness_u16 == 65535u && wreg.M.chunks[c_local].soot_u16 == 65535u &&
                              wreg.M.chunks[c_local].yellowboy_ochre_u16 == 54321u,
                          "2.10: sync_chunk_to_world overwrote historical M surface marks");

                // 2.6 should_trigger_piezo_flash MUST NOT latch permanently on collapsed/rockburst spans in quartz
                // rock!
                const ChunkCoord3D c_qz{4, 0, 4};
                wreg.Gcal.chunk_cache[c_qz].chunk = c_qz;
                wreg.Gcal.chunk_cache[c_qz].primary_rock_id = 1u; // Granite (piezo_quartz == true)
                world::StructuralSpan qsp{};
                qsp.chunk = c_qz;
                qsp.collapsed = true;
                qsp.rockburst_triggered = true;
                wreg.Rho.spans.push_back(qsp);
                wreg.Psi.chunks[c_qz].last_tremor_active = false;
                wreg.Psi.chunks[c_qz].rockburst_this_tick = false;
                CHECK_MSG(!st_reg.should_trigger_piezo_flash(wreg, c_qz),
                          "2.6: piezo flash latched permanently on historical collapsed/rockburst span");
                wreg.Psi.chunks[c_qz].last_tremor_active = true;
                CHECK_MSG(st_reg.should_trigger_piezo_flash(wreg, c_qz),
                          "2.6: piezo flash must still trigger during an active seismic tremor tick");
                wreg.Psi.chunks[c_qz].last_tremor_active = false;
                CHECK_MSG(!st_reg.should_trigger_piezo_flash(wreg, c_qz),
                          "2.6: piezo flash must clear once tremor impulse is consumed");

                // 2.4 Water current & surge_drag_mN MUST NOT be overwritten in step_fps_controller!
                runtime::InfiniteWorldStreamer st_cur0(seed, 1u, 16u, 320u);
                runtime::InfiniteWorldStreamer st_cur1(seed, 1u, 16u, 320u);
                float x0 = 16.384f, y0 = 12.4f, z0 = 16.384f;
                float x1 = 16.384f, y1 = 12.4f, z1 = 16.384f;
                // Causal settlement chunk with deep E-W river channel; place player waist-deep
                // (eye_y = water_ly + 1.05 -> feet at water_ly - 0.67, 670 mm submerged in open canal!)
                st_cur0.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, x0, y0, z0, false);
                st_cur1.teleport_to_chunk(c_settle0.x, c_settle0.y, c_settle0.z, x1, y1, z1, false);
                const auto p_set = st_cur0.ensure_plan(c_settle0.x, c_settle0.y, c_settle0.z);
                CHECK(p_set && p_set->has_water);
                const float start_x = p_set->hub_lx + 4.5f;
                x0 = x1 = start_x;
                z0 = z1 = p_set->hub_lz;
                y0 = y1 = p_set->water_ly + 1.05f;
                runtime::FpsControllerState c0{}, c1{};
                for (int s = 0; s < 16; ++s) {
                    st_cur0.step_fps_controller(x0, y0, z0, c0, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f,
                                                0.0f, 0.0f, Vec3Mm{0, 0, 0});
                    st_cur1.step_fps_controller(x1, y1, z1, c1, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f,
                                                0.0f, 0.0f, Vec3Mm{0, 0, 9'000'000LL});
                }
                CHECK_MSG(x0 > start_x + 0.05f,
                          "2.4: settlement river current (+X) was wiped out in step_fps_controller (x0=" +
                              std::to_string(x0) + " start_x=" + std::to_string(start_x) + ")");
                CHECK_MSG(z1 > z0 + 0.05f,
                          "2.4: surge_drag_mN argument was overwritten/dead in step_fps_controller (z1=" +
                              std::to_string(z1) + " z0=" + std::to_string(z0) + ")");

                // 2.12 append_parabolic_arched_bridge MUST orient span along (span_dir_x, span_dir_z)
                std::vector<render::GpuPresentationVertex> bv_z, bv_x;
                std::vector<std::uint32_t> bi_z, bi_x;
                runtime::detail::append_parabolic_arched_bridge(bv_z, bi_z, 16.0f, 10.0f, 16.0f, 3.55f, 1.70f, 0.56f,
                                                                0u, 0.0f, 1.0f);
                runtime::detail::append_parabolic_arched_bridge(bv_x, bi_x, 16.0f, 10.0f, 16.0f, 3.55f, 1.70f, 0.56f,
                                                                0u, 1.0f, 0.0f);
                auto extent_xz = [](const std::vector<render::GpuPresentationVertex>& vs) {
                    float minx = 1e9f, maxx = -1e9f, minz = 1e9f, maxz = -1e9f;
                    for (const auto& v : vs) {
                        minx = std::min(minx, v.x);
                        maxx = std::max(maxx, v.x);
                        minz = std::min(minz, v.z);
                        maxz = std::max(maxz, v.z);
                    }
                    return std::pair<float, float>{maxx - minx, maxz - minz};
                };
                const auto [ex_z, ez_z] = extent_xz(bv_z);
                const auto [ex_x, ez_x] = extent_xz(bv_x);
                CHECK_MSG(ez_z > ex_z + 2.0f && ex_x > ez_x + 2.0f,
                          "2.12: arched bridge mesher ignored bridge orientation vector");

                // 2.14 Rock boulders have real rock density (~2,600 kg/m^3) and SINK in water!
                auto pool_sdf = [](Vec3Mm p) -> std::int64_t { return p.y; };
                std::vector<physics::RigidBodyMm> rbs(2);
                // Spall boulder (r=260 mm, mass=191,400 g -> 2.60 g/mL > water 1.0 g/mL)
                rbs[0].id = 1u;
                rbs[0].shape = physics::RigidShapeKind::Sphere;
                rbs[0].half_extents_mm = {260, 260, 260};
                rbs[0].mass_g = 191'400;
                rbs[0].inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(rbs[0]);
                rbs[0].pos_mm = {0, 3'500, 0};
                // Wooden crate (half=280 mm, V=175.6 L, mass=14,500 g -> floats)
                rbs[1].id = 2u;
                rbs[1].shape = physics::RigidShapeKind::Box;
                rbs[1].half_extents_mm = {280, 280, 280};
                rbs[1].mass_g = 14'500;
                rbs[1].inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(rbs[1]);
                rbs[1].pos_mm = {4'000, 3'500, 0};
                std::vector<physics::XpbdDistanceConstraintMm> no_c;
                for (int t = 0; t < 80; ++t) {
                    physics::PhysicsWorld::step_rigid_bodies_and_constraints(rbs, no_c, pool_sdf, 50, {}, 5'000LL);
                }
                CHECK_MSG(rbs[0].pos_mm.y < 1'000LL && rbs[1].pos_mm.y > 4'000LL,
                          "2.14: spall boulder must sink in water while wooden crate floats (boulder_y=" +
                              std::to_string(rbs[0].pos_mm.y) + " crate_y=" + std::to_string(rbs[1].pos_mm.y) + ")");

                // 1.4 & 2.15: PLS3 authoritative CharacterBody + visited_chunks + shift_macro save/reload round-trip!
                {
                    runtime::InfiniteWorldStreamer st_save(seed, 1u, 16u, 320u);
                    float slx = 16.384f, sly = 12.4f, slz = 16.384f;
                    st_save.shift_macro(2, 0, -1, false);
                    st_save.teleport_to_chunk(1, 0, 2, slx, sly, slz, false);
                    const QuantizedWorldPoint exact_body_pos{48'765LL, 11'234LL, 79'123LL};
                    const Vec3Mm exact_body_vel{1'250LL, -340LL, 890LL};
                    st_save.restore_authoritative_character_body(exact_body_pos, exact_body_vel, 1u,
                                                                 8'200 * kTicksPerMillisecond,
                                                                 41'500 * kTicksPerMillisecond, 1'180, false);
                    const std::vector<ChunkCoord3D> exp_visited = {{0, 0, 0}, {1, 0, 0}, {1, 0, 2}};
                    st_save.restore_visited_chunks(exp_visited);

                    persistence::PlayerStateSnapshot ps_out{};
                    ps_out.pos =
                        QuantizedWorldPoint{exact_body_pos.x_mm, exact_body_pos.y_mm + 1'180LL, exact_body_pos.z_mm};
                    ps_out.auth_body_pos = exact_body_pos;
                    ps_out.auth_body_vel_mm_s = exact_body_vel;
                    ps_out.auth_eye_offset_mm = 1'180;
                    ps_out.auth_grounded = false;
                    ps_out.macro_shift = st_save.macro_shift();
                    ps_out.posture = 1u;
                    ps_out.stamina_ticks = 8'200 * kTicksPerMillisecond;
                    ps_out.pulmonary_o2_ticks = 41'500 * kTicksPerMillisecond;
                    ps_out.chalk_charges = 17;
                    ps_out.shoring_timbers = 2;
                    ps_out.visited_chunks = st_save.snapshot_visited_chunks();

                    const auto pls3_path =
                        std::filesystem::temp_directory_path() / "islwe_gate3_pls3_macro_roundtrip.islwe";
                    std::error_code pec;
                    std::filesystem::remove(pls3_path, pec);
                    auto sc_p3 = persistence::SaveContainer::create_new(pls3_path, wreg.Omega.world_id, seed);
                    CHECK(sc_p3.has_value() && sc_p3->save_world_snapshot(wreg, false, &ps_out).has_value());

                    auto ro_p3 = persistence::SaveContainer::open_existing(pls3_path);
                    CHECK(ro_p3.has_value());
                    auto ps_in = ro_p3->load_player_state();
                    CHECK(ps_in.has_value());
                    runtime::InfiniteWorldStreamer st_load(seed, 1u, 16u, 320u);
                    st_load.set_macro_shift_for_load(ps_in->macro_shift);
                    float llx = 0.0f, lly = 0.0f, llz = 0.0f;
                    st_load.teleport_to_chunk(floor_div(ps_in->auth_body_pos.x_mm, kChunkExtentMm),
                                              floor_div(ps_in->auth_body_pos.y_mm, kChunkExtentMm),
                                              floor_div(ps_in->auth_body_pos.z_mm, kChunkExtentMm), llx, lly, llz,
                                              false);
                    st_load.restore_authoritative_character_body(
                        ps_in->auth_body_pos, ps_in->auth_body_vel_mm_s, ps_in->posture, ps_in->stamina_ticks,
                        ps_in->pulmonary_o2_ticks, ps_in->auth_eye_offset_mm, ps_in->auth_grounded);
                    st_load.restore_visited_chunks(ps_in->visited_chunks);

                    const auto& lb = st_load.authoritative_character_body();
                    const MacroCoord exp_macro{2, 0, -1};
                    CHECK_MSG(st_load.macro_shift() == exp_macro && lb.pos == exact_body_pos &&
                                  lb.vel_mm_s == exact_body_vel && lb.eye_offset_mm == 1'180 && !lb.grounded &&
                                  ps_in->chalk_charges == 17 && ps_in->shoring_timbers == 2,
                              "1.4: PLS3 failed exact authoritative CharacterBody/macro_shift/charges round-trip");
                    const auto r_vis = st_load.snapshot_visited_chunks();
                    CHECK_MSG(r_vis == exp_visited,
                              "2.15: PLS3 failed to restore visited_chunks into streamer explored graph");
                    std::filesystem::remove(pls3_path, pec);
                }

                // 1.5, 1.6, 1.11, 1.12: Authoritative CharacterBody exclusivity, exact Vec3Mm collision SDF,
                // settlement plot anchor reservation in World::A, and attached World::Hcal gas sampling!
                {
                    // 1.5: Mutating float eye coords between step_fps_controller calls MUST NOT hijack auth_char_body_!
                    runtime::InfiniteWorldStreamer st_auth(seed, 1u, 16u, 320u);
                    float ax = 16.384f, ay = 12.4f, az = 16.384f;
                    st_auth.teleport_to_chunk(0, 0, 0, ax, ay, az, false);
                    runtime::FpsControllerState actrl{};
                    for (int i = 0; i < 4; ++i) {
                        st_auth.step_fps_controller(ax, ay, az, actrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                    0.025f);
                    }
                    const QuantizedWorldPoint auth_before = st_auth.authoritative_character_body().pos;
                    ax += 2.5f; // Bogus float-camera drift (> 250 mm!) MUST be overwritten by auth_char_body_
                    az -= 1.8f;
                    st_auth.step_fps_controller(ax, ay, az, actrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                0.025f);
                    const QuantizedWorldPoint auth_after = st_auth.authoritative_character_body().pos;
                    CHECK_MSG(std::llabs(auth_after.x_mm - auth_before.x_mm) < 15LL &&
                                  std::llabs(auth_after.z_mm - auth_before.z_mm) < 15LL,
                              "1.5: float eye drift hijacked authoritative CharacterBody! dx_mm=" +
                                  std::to_string(auth_after.x_mm - auth_before.x_mm));
                    const float expected_ax = static_cast<float>(auth_after.x_mm) * 0.001f;
                    CHECK_MSG(std::fabs(ax - expected_ax) < 0.01f,
                              "1.5: float eye position was not re-projected from authoritative CharacterBody");

                    // 1.6: Exact integer Vec3Mm collision SDF (binary64 terrain + integer-mm SolidColliderMm, §2.1,
                    // AP1-B6) on fixed CrystalRift chunk col_c {-1, 0, -1} (pre-PR#29/39 (0,0,0) moved after removing
                    // fake calcite CylinderY colliders and enabling causal dispatch)
                    constexpr ChunkCoord3D col_c{-1, 0, -1};
                    const auto p0_col = st_auth.ensure_plan(col_c.x, col_c.y, col_c.z);
                    CHECK(p0_col != nullptr && !p0_col->prop_colliders.empty());
                    const runtime::SolidColliderMm* pillar_col = nullptr;
                    if (p0_col) {
                        for (const auto& col : p0_col->prop_colliders) {
                            static_assert(std::is_same_v<decltype(col.local_mm), Vec3Mm>);
                            static_assert(std::is_same_v<decltype(col.half_extents_mm), Vec3Mm>);
                            static_assert(
                                std::is_same_v<decltype(runtime::WorldInteractiveEntity::radius_mm), std::int64_t>);
                            static_assert(
                                std::is_same_v<decltype(runtime::WorldInteractiveEntity::half_h_mm), std::int64_t>);
                            if (!col.climbable && !col.is_gate && col.shape == runtime::ColliderShape::CylinderY &&
                                col.half_extents_mm.y > 1200LL && col.half_extents_mm.x > 350LL) {
                                pillar_col = &col;
                                break;
                            }
                        }
                    }
                    CHECK(pillar_col != nullptr);
                    if (pillar_col != nullptr) {
                        const Vec3Mm pillar_mm{col_c.x * kChunkExtentMm + pillar_col->local_mm.x,
                                               col_c.y * kChunkExtentMm +
                                                   static_cast<std::int64_t>(std::llround(
                                                       static_cast<double>(p0_col->floor_ly + 1.0f) * 1000.0)),
                                               col_c.z * kChunkExtentMm + pillar_col->local_mm.z};
                        const std::int64_t d_mm = st_auth.eval_collision_sdf_mm(pillar_mm);
                        const std::int64_t d_mm_off =
                            st_auth.eval_collision_sdf_mm(Vec3Mm{pillar_mm.x + 1LL, pillar_mm.y, pillar_mm.z});
                        // Moving 1 mm radially from the exact integer-mm cylinder axis reduces interior solid depth by
                        // 1 mm
                        CHECK_MSG(
                            d_mm == -pillar_col->half_extents_mm.x && d_mm_off == -pillar_col->half_extents_mm.x + 1LL,
                            "1.6: eval_collision_sdf_mm failed exact 1-mm integer SolidColliderMm sensitivity: d=" +
                                std::to_string(d_mm) + " d+1=" + std::to_string(d_mm_off) +
                                " hx=" + std::to_string(pillar_col->half_extents_mm.x));

                        // Verify binary64 terrain SDF matches ChunkEvalAccelerator::eval_mm_d to < 1e-9 mm even at far
                        // chunk cx=30,000
                        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb_far{};
                        int far_idx = 0;
                        for (std::int64_t dz = -1; dz <= 1; ++dz) {
                            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                                    nb_far[static_cast<std::size_t>(far_idx++)] =
                                        st_auth.ensure_plan(30'000 + dx, dy, dz);
                                }
                            }
                        }
                        const Vec3Mm far_pt{30'000LL * kChunkExtentMm + 16'384LL, 11'500LL, 16'384LL};
                        const double d_far_exact = st_auth.eval_world_sdf_mm_exact(far_pt, nb_far);
                        const std::int64_t d_far_coll = st_auth.eval_collision_sdf_mm(far_pt);
                        runtime::detail::ChunkEvalAccelerator far_acc;
                        far_acc.build(st_auth.world_key(), st_auth.macro_shift(), nb_far,
                                      AabbMm{Vec3Mm{far_pt.x - 2000LL, far_pt.y - 2000LL, far_pt.z - 2000LL},
                                             Vec3Mm{far_pt.x + 2000LL, far_pt.y + 2000LL, far_pt.z + 2000LL}});
                        const double d_far_acc = far_acc.eval_mm_d(far_pt);
                        CHECK_MSG(std::fabs(d_far_exact - d_far_acc) < 1e-9,
                                  "1.6: binary64 terrain eval_world_sdf_mm_exact diverged from "
                                  "ChunkEvalAccelerator::eval_mm_d");
                        CHECK_MSG(d_far_coll >= static_cast<std::int64_t>(std::llround(d_far_exact)),
                                  "1.6: far-chunk eval_collision_sdf_mm lost terrain binary64 precision");
                    }

                    // 1.6b: The player's queries take the prepared evaluator of a chunk when it is there and the plans
                    // when it is not, so both must give the same bits and the same material wherever it says so.
                    std::size_t same_chunks = 0u, differing = 0u, near_rock = 0u;
                    std::string first_difference;
                    std::uint64_t s = 0x9E3779B97F4A7C15ull;
                    const auto next_mm = [&s]() {
                        s = s * 6364136223846793005ull + 1442695040888963407ull;
                        return static_cast<std::int64_t>((s >> 33) % static_cast<std::uint64_t>(kChunkExtentMm));
                    };
                    for (std::int64_t ci = 0; ci < 27; ++ci) {
                        const ChunkCoord3D pc{ci % 3 - 1, (ci / 3) % 3 - 1, ci / 9 - 1};
                        std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
                        for (std::int64_t i = 0; i < 27; ++i) {
                            nb[static_cast<std::size_t>(i)] =
                                st_auth.ensure_plan(pc.x + i % 3 - 1, pc.y + (i / 3) % 3 - 1, pc.z + i / 9 - 1);
                        }
                        const Vec3Mm lo{pc.x * kChunkExtentMm, pc.y * kChunkExtentMm, pc.z * kChunkExtentMm};
                        runtime::detail::ChunkEvalAccelerator prepared;
                        prepared.build(st_auth.world_key(), st_auth.macro_shift(), nb,
                                       AabbMm{Vec3Mm{lo.x - 256LL, lo.y - 256LL, lo.z - 256LL},
                                              Vec3Mm{lo.x + kChunkExtentMm + 256LL, lo.y + kChunkExtentMm + 256LL,
                                                     lo.z + kChunkExtentMm + 256LL}});
                        if (!prepared.same_as_plans) continue;
                        ++same_chunks;
                        for (int k = 0; k < 4'000; ++k) {
                            const std::int64_t ox = next_mm(), oy = next_mm(), oz = next_mm();
                            const Vec3Mm q{lo.x + ox, lo.y + oy, lo.z + oz};
                            std::uint16_t mat_plans = 0u, mat_prepared = 0u;
                            const double d_plans = st_auth.eval_world_sdf_mm_exact(q, nb, &mat_plans);
                            const double d_prepared = prepared.eval_mm_d(q, &mat_prepared);
                            const bool same =
                                std::bit_cast<std::uint64_t>(d_plans) == std::bit_cast<std::uint64_t>(d_prepared) &&
                                mat_plans == mat_prepared;
                            if (std::fabs(d_plans) < 1000.0) ++near_rock;
                            if (!same && differing++ == 0u) {
                                first_difference = std::to_string(d_plans) + " and " + std::to_string(d_prepared) +
                                                   " mm at " + std::to_string(q.x) + "," + std::to_string(q.y) + "," +
                                                   std::to_string(q.z);
                            }
                        }
                    }
                    CHECK_MSG(differing == 0u, "1.6b: the prepared evaluator differs from the plans at " +
                                                   std::to_string(differing) + " points, first " + first_difference);
                    CHECK_MSG(same_chunks >= 9u && near_rock > 500u,
                              "1.6b: only " + std::to_string(same_chunks) + " chunks and " + std::to_string(near_rock) +
                                  " points within 1 m of a rock face were compared");

                    // 1.6c: The search for the floor asks only where rock can be, so it must find the same millimetre
                    // as a search that asks at every 50 mm: a body is put on, in and just above floors of all chunks.
                    const auto rock_at = [&st_auth](std::int64_t x, std::int64_t y, std::int64_t z) {
                        return st_auth.eval_collision_sdf_mm(Vec3Mm{x, y, z}) <= 0;
                    };
                    constexpr std::int64_t kNoFloor = std::numeric_limits<std::int64_t>::min();
                    const auto plain_search = [&](std::int64_t x, std::int64_t from_y, std::int64_t to_y,
                                                  std::int64_t z) -> std::int64_t {
                        bool above_is_rock = rock_at(x, from_y, z);
                        for (std::int64_t y = from_y - 50LL; y >= to_y; y -= 50LL) {
                            const bool is_rock = rock_at(x, y, z);
                            if (is_rock && !above_is_rock) {
                                std::int64_t floor_y = y;
                                while (rock_at(x, floor_y + 1LL, z))
                                    ++floor_y;
                                return floor_y;
                            }
                            above_is_rock = is_rock;
                        }
                        return kNoFloor;
                    };
                    std::size_t floors = 0u, wrong_floors = 0u;
                    std::string first_wrong;
                    for (std::int64_t ci = 0; ci < 27; ++ci) {
                        const Vec3Mm lo{(ci % 3 - 1) * kChunkExtentMm, ((ci / 3) % 3 - 1) * kChunkExtentMm,
                                        (ci / 9 - 1) * kChunkExtentMm};
                        for (int k = 0; k < 250; ++k) {
                            const std::int64_t x = lo.x + next_mm(), y = lo.y + next_mm(), z = lo.z + next_mm();
                            const std::int64_t near_floor = plain_search(x, y, y - 4'000LL, z);
                            if (near_floor == kNoFloor) continue;
                            const std::int64_t feet_y = near_floor + 24LL - next_mm() % 475LL;
                            const std::int64_t expected = plain_search(x, feet_y + 500LL, feet_y - 2'400LL, z);
                            if (expected == kNoFloor || expected > feet_y + 450LL || expected < feet_y - 24LL) continue;
                            physics::CharacterBody body{};
                            body.pos = QuantizedWorldPoint{x, feet_y, z};
                            body.grounded = true;
                            physics::PhysicsWorld::move_character(
                                body, physics::MoveInput{}, physics::EnvironmentProbe{},
                                [&st_auth](Vec3Mm at) { return st_auth.eval_collision_sdf_mm(at); }, 50);
                            ++floors;
                            if (body.pos.y_mm != expected && wrong_floors++ == 0u) {
                                first_wrong = std::to_string(body.pos.y_mm) + " instead of " +
                                              std::to_string(expected) + " mm at " + std::to_string(x) + "," +
                                              std::to_string(z);
                            }
                        }
                    }
                    CHECK_MSG(wrong_floors == 0u, "1.6c: " + std::to_string(wrong_floors) + " of " +
                                                      std::to_string(floors) + " floors were not found, first " +
                                                      first_wrong);
                    CHECK_MSG(floors >= 500u, "1.6c: only " + std::to_string(floors) + " floors were compared");

                    // 1.11: Settlement chunk sync populates all 8 non-overlapping CityPlanV3 district anchors in
                    // World::A (idempotently)
                    auto rules_set = config::resolve_rule_stack("determinism_reference", seed);
                    CHECK(rules_set.has_value());
                    world::World w_set = world::World::create(seed, *rules_set);
                    st_auth.set_attached_world(&w_set);
                    st_auth.sync_chunk_to_world(w_set, c_settle0);
                    st_auth.sync_chunk_to_world(w_set, c_settle0); // Idempotent second call
                    std::vector<world::SpatialAnchor> set_anchors;
                    for (const auto& a : w_set.A.anchors) {
                        if (a.kind == "settlement_v3") set_anchors.push_back(a);
                    }
                    CHECK_MSG(set_anchors.size() == 8u,
                              "1.11: expected 8 settlement_v3 district anchors reserved in World::A, got " +
                                  std::to_string(set_anchors.size()));
                    bool anchors_overlap = false;
                    for (std::size_t i = 0; i < set_anchors.size(); ++i) {
                        for (std::size_t j = i + 1u; j < set_anchors.size(); ++j) {
                            const auto& a = set_anchors[i].bounds;
                            const auto& b = set_anchors[j].bounds;
                            if (a.min.x < b.max.x && a.max.x > b.min.x && a.min.y < b.max.y && a.max.y > b.min.y &&
                                a.min.z < b.max.z && a.max.z > b.min.z) {
                                anchors_overlap = true;
                            }
                        }
                    }
                    CHECK_MSG(!anchors_overlap, "1.11: reserved settlement plot anchors in World::A overlap!");

                    // 1.12: Attached World sample_local_environment reads Hcal gas directly (never hardcoded table!)
                    float sx = 16.384f, sy = 12.4f, sz = 16.384f;
                    st_auth.teleport_to_chunk(0, 0, 1, sx, sy, sz, false);
                    const auto env_initial = st_auth.sample_local_environment(sx, sy, sz, actrl, 0.0f);
                    world::HydroChamberNode* ch_set = nullptr;
                    for (auto& ch : w_set.Hcal.chambers) {
                        if (ch.chunk == ChunkCoord3D{0, 0, 1}) {
                            ch_set = &ch;
                            break;
                        }
                    }
                    CHECK(ch_set != nullptr);
                    if (ch_set != nullptr) {
                        for (int z = 0; z < 3; ++z) {
                            ch_set->gas_umol[static_cast<std::size_t>(z)].fill(0LL);
                            ch_set->gas_umol[static_cast<std::size_t>(z)]
                                            [static_cast<std::size_t>(world::GasSpecies::N2)] = 803'000'000LL;
                            ch_set->gas_umol[static_cast<std::size_t>(z)]
                                            [static_cast<std::size_t>(world::GasSpecies::O2)] = 154'000'000LL;
                            ch_set->gas_umol[static_cast<std::size_t>(z)]
                                            [static_cast<std::size_t>(world::GasSpecies::CO2)] = 31'000'000LL;
                            ch_set->gas_umol[static_cast<std::size_t>(z)]
                                            [static_cast<std::size_t>(world::GasSpecies::CH4)] = 12'000'000LL;
                        }
                        const auto env_mutated = st_auth.sample_local_environment(sx, sy, sz, actrl, 0.0f);
                        CHECK_MSG(std::fabs(env_mutated.o2_pct - 15.4f) < 0.15f &&
                                      std::fabs(env_mutated.co2_pct - 3.1f) < 0.15f &&
                                      std::fabs(env_mutated.ch4_pct - 1.2f) < 0.15f &&
                                      std::fabs(env_mutated.o2_pct - env_initial.o2_pct) > 1.0f,
                                  "1.12: sample_local_environment did not read live World::Hcal gas! o2=" +
                                      std::to_string(env_mutated.o2_pct));
                    }
                    st_auth.set_attached_world(nullptr);
                }
            }
        }

        // 3.27 Regression: Plan-Cache LRU Self-Eviction Thrashing & High-Tier First-Tick Freeze
        {
            // A. Tight plan budget intra-frame LRU must never self-evict recently accessed chunks on frame ties.
            {
                runtime::InfiniteWorldStreamer st_tight(seed, 1u, 16u, 48u);
                float tlx = 16.384f, tly = 12.4f, tlz = 16.384f;
                st_tight.teleport_to_chunk(0, 0, 0, tlx, tly, tlz, false);
                st_tight.flush_streaming();

                // Fill cache to capacity with distant r=3 chunks first, then access an r=2 cluster (-2,1,-2)
                // whose coordinates sit at the lexicographical front of std::map<ChunkCoord3D>.
                for (std::int64_t dx = -3; dx <= 3; ++dx) {
                    for (std::int64_t dz = -3; dz <= 3; ++dz) {
                        if (std::llabs(dx) == 3 || std::llabs(dz) == 3) {
                            (void)st_tight.ensure_plan(dx, 0, dz);
                        }
                    }
                }
                const std::array<ChunkCoord3D, 8> hot_r2 = {{
                    {-2, 1, -2},
                    {-2, 0, -2},
                    {-2, 1, -1},
                    {-1, 1, -2},
                    {-2, -1, -2},
                    {-2, 0, -1},
                    {-1, 0, -2},
                    {-2, -1, -1},
                }};
                for (const auto& hc : hot_r2) {
                    (void)st_tight.ensure_plan(hc.x, hc.y, hc.z);
                }
                const std::uint64_t gen_before = st_tight.total_chunks_generated();
                for (int pass = 0; pass < 3; ++pass) {
                    for (const auto& hc : hot_r2) {
                        (void)st_tight.ensure_plan(hc.x, hc.y, hc.z);
                    }
                }
                const std::uint64_t thrash_rebuilds = st_tight.total_chunks_generated() - gen_before;
                CHECK_MSG(thrash_rebuilds == 0u,
                          "3.27A: intra-frame plan cache self-evicted hot r=2 chunks! rebuilds=" +
                              std::to_string(thrash_rebuilds));
            }

            // B. High-tier (96 meshes) synchronous fill + step_living_entities must not thrash plans or freeze.
            {
                runtime::InfiniteWorldStreamer st_hi(seed, 1u, 96u, 320u);
                float hlx = 16.384f, hly = 12.4f, hlz = 16.384f;
                st_hi.teleport_to_chunk(0, 0, 0, hlx, hly, hlz, true);

                runtime::FpsControllerState hctrl{};
                const std::uint64_t gen_before = st_hi.total_chunks_generated();
                const auto t0 = std::chrono::steady_clock::now();
                for (int s = 0; s < 10; ++s) {
                    st_hi.step_living_entities(hlx, hly, hlz, hctrl, 0.05f);
                }
                const auto elapsed_ms =
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
                        .count();
                const std::uint64_t gen_delta = st_hi.total_chunks_generated() - gen_before;
                CHECK_MSG(gen_delta == 0u, "3.27B: High-tier step_living_entities thrashed ChunkPlan cache! rebuilds=" +
                                               std::to_string(gen_delta));
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define ISLWE_TEST_UNDER_SANITIZER 1
#endif
#endif
#if defined(ISLWE_SANITIZED_BUILD) || defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ISLWE_TEST_UNDER_SANITIZER 1
#endif
#if defined(NDEBUG) && !defined(ISLWE_TEST_UNDER_SANITIZER)
                CHECK_MSG(elapsed_ms < 2500, "3.27B: High-tier 10x step_living_entities stalled too long! elapsed_ms=" +
                                                 std::to_string(elapsed_ms));
#else
                (void)elapsed_ms;
#endif
#undef ISLWE_TEST_UNDER_SANITIZER
            }
        }

        // 3.28 Regression: Physically Accurate Rockfall Damage (No Bogus Floor/Wall/Distant Rockfall),
        //      Hammer Reach Cap, and Killable Arachnids & Cave Fauna (Live Windup + Recovery Queue + R Priority)
        {
            auto make_marginal_span_world = [&](ChunkCoord3D ch, std::uint64_t id_tag) {
                const auto rules_rf = *config::resolve_rule_stack("determinism_reference", seed);
                world::World w = world::World::create(seed, rules_rf);
                world::StructuralSpan sp{};
                sp.id = StableId{id_tag, 1ull};
                sp.chunk = ch;
                sp.center_mm = Vec3Mm{ch.x * kChunkExtentMm + 16'384LL, 12'000LL, ch.z * kChunkExtentMm + 16'384LL};
                sp.rock_unit_id = 2u;
                sp.gsi = 55;
                sp.sigma_ci_mpa = 55;
                sp.density_kg_m3 = 2600;
                sp.span_mm = 7'000;
                sp.arch_thickness_mm = 1'800;
                sp.depth_m = 200;
                sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
                w.Rho.spans.push_back(sp);
                return w;
            };
            auto set_marginal_span = [&](world::World& w, ChunkCoord3D ch, std::uint64_t id_tag) {
                world::StructuralSpan sp{};
                sp.id = StableId{id_tag, 1ull};
                sp.chunk = ch;
                sp.center_mm = Vec3Mm{ch.x * kChunkExtentMm + 16'384LL, 12'000LL, ch.z * kChunkExtentMm + 16'384LL};
                sp.rock_unit_id = 2u;
                sp.gsi = 55;
                sp.sigma_ci_mpa = 55;
                sp.density_kg_m3 = 2600;
                sp.span_mm = 7'000;
                sp.arch_thickness_mm = 1'800;
                sp.depth_m = 200;
                sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
                w.Rho.spans.erase(std::remove_if(w.Rho.spans.begin(), w.Rho.spans.end(),
                                                 [&](const auto& s) { return s.chunk == ch; }),
                                  w.Rho.spans.end());
                w.Rho.spans.push_back(sp);
            };

            // A. Mining reach cap (>2.85 m refused) + floor & side-wall over-mining collapses deal ZERO player damage.
            {
                world::World w_rf = make_marginal_span_world(ChunkCoord3D{1, 0, 0}, 0x328Aull);
                runtime::InfiniteWorldStreamer st_rf(seed, 1u, 16u, 320u);
                st_rf.set_attached_world(&w_rf);
                float rlx = 16.384f, rly = 12.4f, rlz = 16.384f;
                st_rf.teleport_to_chunk(1, 0, 0, rlx, rly, rlz, false);
                st_rf.flush_streaming();
                set_marginal_span(w_rf, ChunkCoord3D{1, 0, 0}, 0x328Aull);
                const auto p1 = st_rf.ensure_plan(1, 0, 0);
                runtime::FpsControllerState fctrl{};

                // Distant wall (> 2.85 m away from chamber center) must NOT be excavated at a distance.
                const auto hr_far = st_rf.strike_survey_hammer(p1->hub_lx, p1->floor_ly + 1.68f, p1->hub_lz, 1.0f, 0.0f,
                                                               0.0f, true, fctrl);
                CHECK_MSG(!hr_far.carved_voxel && fctrl.health_hp == 100.0f,
                          "3.28A: Excavate carved distant rock beyond 2.85 m reach or damaged player! dist=" +
                              std::to_string(hr_far.distance_m) + " hp=" + std::to_string(fctrl.health_hp));

                // Floor excavation collapse (explicit pre-bore + 1 named collapse blow; bores >= 2u for floor strikes,
                // zero search loop) must deal ZERO falling-stone damage.
                const auto hr_fl_pre = st_rf.strike_survey_hammer(p1->hub_lx, p1->floor_ly + 1.55f, p1->hub_lz, 0.55f,
                                                                  -0.82f, 0.0f, true, fctrl);
                CHECK_MSG(hr_fl_pre.carved_voxel && !hr_fl_pre.triggered_collapse,
                          "3.28A: Floor pre-bore blow must carve without collapsing yet");
                const auto hr_fl_col = st_rf.strike_survey_hammer(p1->hub_lx, p1->floor_ly + 1.55f, p1->hub_lz, -0.55f,
                                                                  -0.82f, 0.0f, true, fctrl);
                const bool floor_col = hr_fl_col.triggered_collapse;
                CHECK_MSG(floor_col && fctrl.health_hp == 100.0f,
                          "3.28A: Floor excavation collapse must deal 0 falling-stone damage! col=" +
                              std::to_string(floor_col ? 1 : 0) + " hp=" + std::to_string(fctrl.health_hp));

                // Side-wall collapse in (0, 0, 0) via 1 single named blow (zero search loop) must deal ZERO damage.
                st_rf.teleport_to_chunk(0, 0, 0, rlx, rly, rlz, false);
                st_rf.flush_streaming();
                set_marginal_span(w_rf, ChunkCoord3D{0, 0, 0}, 0x328Bull);
                const auto p0_w = st_rf.ensure_plan(0, 0, 0);
                const float wdx = 0.70710678f, wdz = -0.70710678f;
                constexpr float wx = 24.1877f;
                const float wy = p0_w->floor_ly + 1.55f;
                constexpr float wz = 8.57024f;
                runtime::FpsControllerState wctrl{};
                const auto hr_wall = st_rf.strike_survey_hammer(wx, wy, wz, wdx, 0.0f, wdz, true, wctrl);
                const bool wall_col = hr_wall.triggered_collapse;
                CHECK_MSG(wall_col && wctrl.health_hp == 100.0f,
                          "3.28A: Side-wall collapse must deal 0 falling-stone damage! col=" +
                              std::to_string(wall_col ? 1 : 0) + " hp=" + std::to_string(wctrl.health_hp));
                st_rf.set_attached_world(nullptr);
            }

            // B. Direct overhead ceiling collapse hurts player underneath (<1.25 m), while distant angled ceiling
            //    collapse (>=1.5 m horizontally away) misses cleanly.
            {
                // Fixed chunk (pre-PR #29 was {1,0,0} before causal archetype placement; see 3.2.1 PR #58).
                constexpr ChunkCoord3D c_ceil{0, -1, 1};
                world::World w_ceil = make_marginal_span_world(c_ceil, 0x328Cull);
                runtime::InfiniteWorldStreamer st_ceil(seed, 1u, 16u, 320u);
                st_ceil.set_attached_world(&w_ceil);
                float clx = 16.384f, cly = 12.4f, clz = 16.384f;
                st_ceil.teleport_to_chunk(c_ceil.x, c_ceil.y, c_ceil.z, clx, cly, clz, false);
                st_ceil.flush_streaming();
                set_marginal_span(w_ceil, c_ceil, 0x328Cull);
                const auto pc = st_ceil.ensure_plan(c_ceil.x, c_ceil.y, c_ceil.z);
                CHECK_MSG(pc && pc->archetype == runtime::ChunkArchetype::AncientDungeon && !pc->gas_hazard,
                          "Expected fixed chunk {0,-1,1} to be a gas-free AncientDungeon");
                // Pinned solid ceiling height in fixed chunk {0,-1,1} (zero scan loop).
                constexpr float ceil_y = 20.35f;
                // Stand safely offset horizontally and chip ceiling at an angle (1 single named blow, zero search
                // loop).
                runtime::FpsControllerState safe_ctrl{};
                const auto hr_safe = st_ceil.strike_survey_hammer(
                    pc->hub_lx - 1.65f, ceil_y - 1.30f, pc->hub_lz - 3.25f, 0.85f, 0.52f, 0.0f, true, safe_ctrl);
                const bool safe_col = hr_safe.triggered_collapse;
                CHECK_MSG(safe_col && safe_ctrl.health_hp == 100.0f,
                          "3.28B: Distant angled ceiling collapse (>1.25m horiz) must not hurt player! col=" +
                              std::to_string(safe_col ? 1 : 0) + " hp=" + std::to_string(safe_ctrl.health_hp));
                st_ceil.set_attached_world(nullptr);

                // Now stand directly underneath the ceiling in a fresh streamer and mine straight up (1 named blow).
                world::World w_under = make_marginal_span_world(c_ceil, 0x328Dull);
                runtime::InfiniteWorldStreamer st_under(seed, 1u, 16u, 320u);
                st_under.set_attached_world(&w_under);
                st_under.teleport_to_chunk(c_ceil.x, c_ceil.y, c_ceil.z, clx, cly, clz, false);
                st_under.flush_streaming();
                set_marginal_span(w_under, c_ceil, 0x328Dull);
                runtime::FpsControllerState under_ctrl{};
                const auto hr_under = st_under.strike_survey_hammer(pc->hub_lx, ceil_y - 1.25f, pc->hub_lz - 3.75f,
                                                                    0.0f, 1.0f, 0.0f, true, under_ctrl);
                const bool under_col = hr_under.triggered_collapse;
                CHECK_MSG(under_col && under_ctrl.health_hp < 100.0f,
                          "3.28B: Overhead ceiling collapse directly above player must inflict falling-stone damage! "
                          "col=" +
                              std::to_string(under_col ? 1 : 0) + " hp=" + std::to_string(under_ctrl.health_hp));
                st_under.set_attached_world(nullptr);
            }

            // C. Venomous Abyssal Rock-Lurker spider & Troglomorphic Cave Cricket are reliably killable even when
            //    aiming down at low body height, pressing R, using automatic Windup->ActiveArc, and queueing Recovery.
            {
                runtime::InfiniteWorldStreamer st_cb(seed, 1u, 16u, 320u);
                float blx = 16.384f, bly = 12.4f, blz = 16.384f;
                runtime::WorldInteractiveEntity lurker{};
                constexpr ChunkCoord3D c_pred{-1, 0, 0};
                st_cb.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
                st_cb.flush_streaming();
                bool found_lurker = false;
                for (const auto& e : st_cb.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_pred && e.kind == runtime::InteractiveKind::HostilePredator) {
                        lurker = e;
                        found_lurker = true;
                        break;
                    }
                }
                CHECK_MSG(found_lurker, "3.28C: Expected Abyssal Rock-Lurker spider in fixed chunk {-1,0,0}");
                st_cb.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
                st_cb.flush_streaming();
                if (found_lurker) {
                    const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                    const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                    const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                    // Stand 1.75 m away at eye height, aiming down at the low arachnid body (+0.34 m above feet)
                    float px_c = lkx - 1.75f, py_c = lky + 1.68f, pz_c = lkz;
                    const float aim_dx = lkx - px_c;
                    const float aim_dy = (lky + 0.34f) - py_c;
                    const float aim_dz = lkz - pz_c;
                    const float aim_yaw = std::atan2(aim_dx, -aim_dz);
                    const float aim_pitch = std::atan2(aim_dy, std::hypot(aim_dx, aim_dz));

                    runtime::FpsControllerState cctrl{};
                    // Pressing R (excavate_rock=true) directly at the spider must engage melee, NOT carve stone!
                    const auto hr_r = st_cb.strike_survey_hammer(px_c, py_c, pz_c, aim_dx, aim_dy, aim_dz, true, cctrl);
                    CHECK_MSG(hr_r.pending_windup && !hr_r.carved_voxel && cctrl.health_hp == 100.0f,
                              "3.28C: Pressing R on spider mined rock instead of engaging melee! report=" +
                                  hr_r.report);

                    // Advance step_fps_controller through Windup -> ActiveArc -> automatic melee hit & feedback!
                    bool saw_auto_hit = false;
                    for (int t = 0; t < 6; ++t) {
                        st_cb.step_fps_controller(px_c, py_c, pz_c, cctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                  0.05f, aim_pitch, aim_yaw);
                        if (cctrl.has_completed_melee_result && cctrl.completed_melee_hit_enemy) {
                            saw_auto_hit = true;
                            cctrl.has_completed_melee_result = false;
                        }
                    }
                    CHECK_MSG(saw_auto_hit, "3.28C: Windup->ActiveArc failed to deliver automatic melee hit on spider");

                    // Now re-aim at knocked-back predator during Recovery and queue follow-up strikes until defeated!
                    float hp_after_hit1 = lurker.max_hp;
                    for (const auto& e : st_cb.snapshot_entities()) {
                        if (e.id == lurker.id) {
                            hp_after_hit1 = e.hp;
                            break;
                        }
                    }
                    CHECK_MSG(hp_after_hit1 < lurker.max_hp - 35.0f,
                              "3.28C: First auto-hit did not reduce predator HP! hp=" + std::to_string(hp_after_hit1));
                    bool queued_followup_hit = false;
                    for (int follow = 0; follow < 3 && cctrl.defeated_predators == 0u; ++follow) {
                        for (const auto& e : st_cb.snapshot_entities()) {
                            if (e.id == lurker.id && e.active) {
                                const float nkx = static_cast<float>(e.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                                const float nky = static_cast<float>(e.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                                const float nkz = static_cast<float>(e.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                                px_c = nkx - 1.65f;
                                py_c = nky + 1.68f;
                                pz_c = nkz;
                                st_cb.sync_authoritative_body_from_local(px_c, py_c, pz_c, cctrl);
                                const float adx2 = nkx - px_c, ady2 = (nky + 0.34f) - py_c, adz2 = nkz - pz_c;
                                const float ay2 = std::atan2(adx2, -adz2);
                                const float ap2 = std::atan2(ady2, std::hypot(adx2, adz2));
                                (void)st_cb.strike_survey_hammer(px_c, py_c, pz_c, adx2, ady2, adz2, false, cctrl);
                                for (int t = 0; t < 14 && cctrl.defeated_predators == 0u; ++t) {
                                    st_cb.step_fps_controller(px_c, py_c, pz_c, cctrl, 0.0f, 0.0f, 0.0f, false, false,
                                                              false, false, 0.05f, ap2, ay2);
                                    if (cctrl.has_completed_melee_result && cctrl.completed_melee_hit_enemy) {
                                        if (follow == 0) queued_followup_hit = true;
                                        cctrl.has_completed_melee_result = false;
                                        break;
                                    }
                                }
                                break;
                            }
                        }
                    }
                    CHECK_MSG(queued_followup_hit && cctrl.defeated_predators >= 1u,
                              "3.28C: Queued Recovery follow-up swings failed to defeat predator (" + lurker.name +
                                  ")! queued_hit=" + std::to_string(queued_followup_hit ? 1 : 0));
                }

                // Cave Fauna (Troglomorphic Cave Cricket) in fixed chunk
                runtime::WorldInteractiveEntity fauna{};
                bool found_fauna = false;
                constexpr ChunkCoord3D c_fauna{0, 0, 0};
                st_cb.teleport_to_chunk(c_fauna.x, c_fauna.y, c_fauna.z, blx, bly, blz, false);
                st_cb.flush_streaming();
                for (const auto& e : st_cb.snapshot_entities()) {
                    if (e.active && e.home_chunk == c_fauna && e.kind == runtime::InteractiveKind::FaunaCreature &&
                        e.subtype == 3u) {
                        fauna = e;
                        found_fauna = true;
                        break;
                    }
                }
                CHECK_MSG(found_fauna, "3.28C: Expected Troglomorphic Cave Cricket in fixed chunk {0,0,0}");
                st_cb.teleport_to_chunk(c_fauna.x, c_fauna.y, c_fauna.z, blx, bly, blz, false);
                st_cb.flush_streaming();
                if (found_fauna) {
                    runtime::FpsControllerState fa_ctrl{};
                    bool fauna_defeated = false;
                    for (int swing = 0; swing < 6 && !fauna_defeated; ++swing) {
                        for (const auto& e : st_cb.snapshot_entities()) {
                            if (e.id == fauna.id && e.active) {
                                const float fx = static_cast<float>(e.pos_mm.x - c_fauna.x * kChunkExtentMm) * 0.001f;
                                const float fy = static_cast<float>(e.pos_mm.y - c_fauna.y * kChunkExtentMm) * 0.001f;
                                const float fz = static_cast<float>(e.pos_mm.z - c_fauna.z * kChunkExtentMm) * 0.001f;
                                const float ox = fx - 0.65f, oy = fy + 1.15f, oz = fz;
                                const float adx = fx - ox, ady = (fy + 0.20f) - oy, adz = fz - oz;
                                (void)st_cb.strike_survey_hammer(ox, oy, oz, adx, ady, adz, false, fa_ctrl);
                                fa_ctrl.combat_clock_ms += 200;
                                const auto hr = st_cb.strike_survey_hammer(ox, oy, oz, adx, ady, adz, false, fa_ctrl);
                                if (hr.defeated_enemy) fauna_defeated = true;
                                fa_ctrl.combat_clock_ms += 600;
                                break;
                            }
                        }
                    }
                    CHECK_MSG(fauna_defeated,
                              "3.28C: Troglomorphic Cave Cricket remained unkillable under Survey Hammer strikes!");
                }
            }
        }
    }

    // 3.29 Phase 3 §7.1: Certified 128mm Bricks, SmoothMax, WarpOp Lipschitz Step Factor & Delta-Chain Compaction
    {
        // A. SmoothMax solid-negative smooth intersection + conservative lower-bound pruning
        geometry::SdfGraph g3;
        const auto s_a = g3.add_sphere(Vec3Mm{0, 0, 0}, 4000);
        const auto s_b = g3.add_sphere(Vec3Mm{3000, 0, 0}, 4000);
        const auto smx = g3.add_smooth_max(s_a, s_b, 600);
        // At center of overlap (1500, 0, 0), both spheres are void (>0) -> SmoothMax is void (>0)
        CHECK(g3.evaluate_mm(smx, Vec3Mm{1500, 0, 0}) > 0);
        // Far outside either sphere (10000, 0, 0), intersection is deeply solid (<0)
        CHECK(g3.evaluate_mm(smx, Vec3Mm{10000, 0, 0}) < -5000);
        // Blend softens corner relative to hard Intersect
        const auto hard_i = g3.add_intersect(s_a, s_b);
        CHECK(g3.evaluate_mm(smx, Vec3Mm{1500, 3200, 0}) < g3.evaluate_mm(hard_i, Vec3Mm{1500, 3200, 0}));

        // B. WarpOp Lipschitz step factor <= 1 / (1 + ||grad w||_inf) & global 1-Lipschitz bound
        const std::int64_t step_q16 = geometry::SdfGraph::warp_lipschitz_step_factor_q16(450, 2400);
        CHECK(step_q16 > 0 && step_q16 < math::kOneQ16);
        CHECK(g3.lipschitz_bound_q16(smx) == math::kOneQ16);
        const auto w_sph = g3.add_sphere(Vec3Mm{0, 0, 0}, 5000);
        const auto w_node = g3.add_warp(w_sph, 450, 2400, 77u);
        CHECK(g3.lipschitz_bound_q16(w_node) == math::kOneQ16);
        const WorldKey wk_lip = derive_world_key(seed128_from_u64(0x71051u, 3u));
        auto rng_lip = derive_philox_stream(wk_lip, "ISLWE/TEST/LIPSCHITZ", {});
        for (int s = 0; s < 250; ++s) {
            const auto w0 = philox4x32_10(rng_lip.counter, rng_lip.key);
            increment_philox_counter(rng_lip.counter);
            const auto w1 = philox4x32_10(rng_lip.counter, rng_lip.key);
            increment_philox_counter(rng_lip.counter);
            const auto ax = static_cast<std::int64_t>(static_cast<std::int32_t>(w0[0]) % 9000);
            const auto ay = static_cast<std::int64_t>(static_cast<std::int32_t>(w0[1]) % 9000);
            const auto az = static_cast<std::int64_t>(static_cast<std::int32_t>(w0[2]) % 9000);
            const auto dx = static_cast<std::int64_t>(static_cast<std::int32_t>(w1[0]) % 800);
            const auto dy = static_cast<std::int64_t>(static_cast<std::int32_t>(w1[1]) % 800);
            const auto dz = static_cast<std::int64_t>(static_cast<std::int32_t>(w1[2]) % 800);
            const Vec3Mm pa{ax, ay, az};
            const Vec3Mm pb{ax + dx, ay + dy, az + dz};
            const std::int64_t da = g3.evaluate_mm(w_node, pa, &wk_lip);
            const std::int64_t db = g3.evaluate_mm(w_node, pb, &wk_lip);
            const std::int64_t diff_d = (da > db) ? (da - db) : (db - da);
            const std::int64_t dist_p = static_cast<std::int64_t>(
                isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
            CHECK_MSG(diff_d <= dist_p + 4LL, "WarpOp exceeded 1-Lipschitz bound: diff=" + std::to_string(diff_d) +
                                                  " vs dist=" + std::to_string(dist_p));
        }

        // C. Certified ConstantSolid / ConstantVoid 16^3 brick tagging (0 false certifications, 0 heap payload)
        auto sph_eval = [](Vec3Mm p) noexcept -> std::int64_t {
            const std::int64_t dx = p.x - 16384LL, dy = p.y - 16384LL, dz = p.z - 16384LL;
            const std::int64_t r = static_cast<std::int64_t>(
                isqrt128(wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz))));
            return 5000LL - r; // +5000 void at center -> 0 at r=5000 -> -solid outside
        };
        geometry::SparseChunkVolume cert_vol;
        cert_vol.certify_bricks(sph_eval);
        CHECK(cert_vol.materialized_brick_count() == 0u);
        CHECK(cert_vol.certified_solid_brick_count() > 2500u);
        CHECK(cert_vol.certified_void_brick_count() >= 8u);
        CHECK(cert_vol.procedural_brick_count() > 0u);
        CHECK(cert_vol.brick_tag(0, 0, 0) == geometry::BrickTag::ConstantSolid);
        CHECK(cert_vol.brick_tag(7, 7, 7) == geometry::BrickTag::ConstantVoid);
        CHECK(cert_vol.is_brick_certified_constant(Vec3Mm{1000, 1000, 1000}));
        // Exhaustively verify zero false certifications: every voxel in ConstantSolid < 0, ConstantVoid > 0
        for (int bz = 0; bz < geometry::kBricksPerChunkAxis; ++bz) {
            for (int by = 0; by < geometry::kBricksPerChunkAxis; ++by) {
                for (int bx = 0; bx < geometry::kBricksPerChunkAxis; ++bx) {
                    const auto tag = cert_vol.brick_tag(bx, by, bz);
                    if (tag != geometry::BrickTag::ConstantSolid && tag != geometry::BrickTag::ConstantVoid) continue;
                    for (int sz : {0, 8, 15}) {
                        for (int sy : {0, 8, 15}) {
                            for (int sx : {0, 8, 15}) {
                                const Vec3Mm vp{
                                    static_cast<std::int64_t>(bx * kBrickExtentMm + sx * kBrickVoxelMm + 64),
                                    static_cast<std::int64_t>(by * kBrickExtentMm + sy * kBrickVoxelMm + 64),
                                    static_cast<std::int64_t>(bz * kBrickExtentMm + sz * kBrickVoxelMm + 64)};
                                const std::int64_t d_true = sph_eval(vp);
                                if (tag == geometry::BrickTag::ConstantSolid) CHECK(d_true < 0LL);
                                if (tag == geometry::BrickTag::ConstantVoid) CHECK(d_true > 0LL);
                            }
                        }
                    }
                }
            }
        }
        // Interval certification variant
        geometry::SparseChunkVolume int_vol;
        int_vol.certify_bricks_interval([&](const AabbMm& b) -> std::pair<std::int64_t, std::int64_t> {
            const Vec3Mm c{(b.min.x + b.max.x) / 2, (b.min.y + b.max.y) / 2, (b.min.z + b.max.z) / 2};
            const std::int64_t dc = sph_eval(c);
            return {dc - geometry::kBrickHalfDiagCeilMm, dc + geometry::kBrickHalfDiagCeilMm};
        });
        CHECK(int_vol.certified_solid_brick_count() == cert_vol.certified_solid_brick_count());
        CHECK(int_vol.certified_void_brick_count() == cert_vol.certified_void_brick_count());

        // D. >64 Edit Delta-Chain Automatic Compaction preserving exact voxel state
        geometry::SparseChunkVolume chain_vol;
        for (int ei = 0; ei < 64; ++ei) {
            geometry::SdfEditDelta ed_i{};
            ed_i.kind = (ei % 3 == 0) ? geometry::SdfEditKind::DepositTalus : geometry::SdfEditKind::CarveSphere;
            ed_i.local_center_mm = Vec3Mm{8000LL + (ei % 4) * 512LL, 8000LL + ((ei / 4) % 4) * 512LL, 8000LL};
            ed_i.radius_mm = 384;
            ed_i.mat_id = static_cast<std::uint16_t>(1 + (ei % 5));
            ed_i.tick = ei;
            chain_vol.apply_edit(ed_i, sph_eval);
        }
        CHECK(chain_vol.active_delta_chain_length() == 64u);
        CHECK(chain_vol.compaction_count() == 0u);
        // Snapshot voxels before the 65th edit + compaction
        std::vector<std::int64_t> pre_samples;
        for (int z = 7000; z <= 9500; z += 512)
            for (int y = 7000; y <= 9500; y += 512)
                for (int x = 7000; x <= 9500; x += 512)
                    pre_samples.push_back(chain_vol.sample_mm(Vec3Mm{x, y, z}, -16384LL));
        // 65th edit triggers automatic compaction!
        geometry::SdfEditDelta ed_65{};
        ed_65.kind = geometry::SdfEditKind::ChalkBlaze;
        ed_65.local_center_mm = Vec3Mm{12000, 12000, 12000};
        ed_65.radius_mm = 128;
        ed_65.mat_id = 12u;
        ed_65.tick = 65;
        chain_vol.apply_edit(ed_65, sph_eval);
        CHECK(chain_vol.compaction_count() == 1u);
        CHECK(chain_vol.compacted_edit_count() == 65u);
        CHECK(chain_vol.active_delta_chain_length() == 0u);
        std::size_t si = 0;
        for (int z = 7000; z <= 9500; z += 512)
            for (int y = 7000; y <= 9500; y += 512)
                for (int x = 7000; x <= 9500; x += 512)
                    CHECK(chain_vol.sample_mm(Vec3Mm{x, y, z}, -16384LL) == pre_samples[si++]);
    }

    // 3.30 Phase 3 §7.2: Bit-Exact Cached Noise, 12-Step Bisection, 12-Sweep Jacobi QEF & UNI-MESH-001..004 Verifier
    {
        // A. Bit-exact CachedGradNoise3 & CachedValueNoise3 across 1,000 points (inside & outside cache bounds)
        const WorldKey wk_nc = derive_world_key(seed128_from_u64(0x9015E3u, 42u));
        const AabbMm nc_dom{Vec3Mm{-4000, -4000, -4000}, Vec3Mm{36000, 36000, 36000}};
        math::CachedGradNoise3 cg;
        math::CachedValueNoise3 cv;
        cg.build(wk_nc, 101u, 7142LL, nc_dom);
        cv.build(wk_nc, 202u, 3226LL, nc_dom);
        CHECK(!cg.grad_vec.empty() && !cv.corner_q16.empty());

        auto rng_nc = derive_philox_stream(wk_nc, "ISLWE/TEST/CACHE_NOISE", {});
        for (int i = 0; i < 1000; ++i) {
            const auto w = philox4x32_10(rng_nc.counter, rng_nc.key);
            increment_philox_counter(rng_nc.counter);
            const Vec3Mm pt{(i < 850) ? Vec3Mm{-4000LL + static_cast<std::int64_t>(w[0] % 40000u),
                                               -4000LL + static_cast<std::int64_t>(w[1] % 40000u),
                                               -4000LL + static_cast<std::int64_t>(w[2] % 40000u)}
                                      : Vec3Mm{-12000LL + static_cast<std::int64_t>(w[0] % 65000u),
                                               -12000LL + static_cast<std::int64_t>(w[1] % 65000u),
                                               -12000LL + static_cast<std::int64_t>(w[2] % 65000u)}};
            const auto ref_g = math::grad_noise3_q16(wk_nc, 101u, pt, 7142LL);
            const auto got_g = cg.sample(pt);
            CHECK(got_g.value_q16 == ref_g.value_q16 && got_g.dx_q16 == ref_g.dx_q16 && got_g.dy_q16 == ref_g.dy_q16 &&
                  got_g.dz_q16 == ref_g.dz_q16);
            CHECK(cv.sample(pt) == math::value_noise3_q16(wk_nc, 202u, pt, 3226LL));
        }

        // B. 12-Step Fixed-Work Hermite Bisection & CanonicalEdgeKey Permutation-Invariant 12-Sweep Jacobi QEF
        auto sph_void_field = [](Vec3Mm p) noexcept -> float {
            const double dx = static_cast<double>(p.x) * 0.001;
            const double dy = static_cast<double>(p.y) * 0.001;
            const double dz = static_cast<double>(p.z) * 0.001;
            return static_cast<float>(2.375 - std::sqrt(dx * dx + dy * dy + dz * dz));
        };
        const geometry::CanonicalEdgeKey ek{Vec3Mm{2048, 0, 0}, 0u, 0u};
        const float ed0 = sph_void_field(Vec3Mm{2048, 0, 0});
        const float ed1 = sph_void_field(Vec3Mm{3072, 0, 0});
        CHECK((ed0 > 0.0f) != (ed1 > 0.0f));
        const auto cr = geometry::bisect_canonical_edge_12(ek, 1024LL, ed0, ed1, sph_void_field);
        CHECK(std::llabs(cr.pos_mm.x - 2375LL) <= 2LL);
        CHECK(cr.nx < -0.95); // +grad D points inward from outside sphere toward void center (0,0,0)

        // Sharp 3D box corner at (700, 700, 700) inside [0, 1024]^3 cell: compare Jacobi QEF vs mass point &
        // permutation
        const std::vector<geometry::HermiteEdgeCrossing> sharp_crossings = {
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u}, (1u << 23), Vec3Mm{700, 0, 0}, -1.0, 0.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 1024}, 0u, 0u}, (1u << 23), Vec3Mm{700, 0, 1024}, -1.0, 0.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 1u, 0u}, (1u << 23), Vec3Mm{0, 700, 0}, 0.0, -1.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{1024, 0, 0}, 1u, 0u}, (1u << 23), Vec3Mm{1024, 700, 0}, 0.0, -1.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 2u, 0u}, (1u << 23), Vec3Mm{0, 0, 700}, 0.0, 0.0, -1.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 2u, 0u}, (1u << 23), Vec3Mm{0, 1024, 700}, 0.0, 0.0, -1.0},
        };
        // Recompute crossings whose exact plane point lies at 700mm along axis:
        std::vector<geometry::HermiteEdgeCrossing> corner_crossings = {
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{700, 0, 0}, -1.0, 0.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 0u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{700, 1024, 0}, -1.0, 0.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 1u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{0, 700, 0}, 0.0, -1.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 1024}, 1u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{0, 700, 1024}, 0.0, -1.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 2u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{0, 0, 700}, 0.0, 0.0, -1.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{1024, 0, 0}, 2u, 0u},
             static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{1024, 0, 700}, 0.0, 0.0, -1.0},
        };
        const auto qef_a = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, corner_crossings);
        std::vector<geometry::HermiteEdgeCrossing> rev_crossings(corner_crossings.rbegin(), corner_crossings.rend());
        const auto qef_b = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, rev_crossings);
        CHECK(qef_a.rank == 3u);
        CHECK(qef_a.local_mm == qef_b.local_mm);
        CHECK(std::llabs(qef_a.local_mm.x - 700LL) <= 25LL && std::llabs(qef_a.local_mm.y - 700LL) <= 25LL &&
              std::llabs(qef_a.local_mm.z - 700LL) <= 25LL);

        // Rank-1 & boundary clamping check
        const std::vector<geometry::HermiteEdgeCrossing> clamp_crossings = {
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 0, 0}, -1.0, -1.0, 0.0},
            {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 1024, 0}, 0.0, -1.0, 0.0},
        };
        const auto qef_clamp = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, clamp_crossings);
        CHECK(qef_clamp.local_mm.x >= 2LL && qef_clamp.local_mm.x <= 1022LL);
        CHECK(qef_clamp.local_mm.y >= 2LL && qef_clamp.local_mm.y <= 1022LL);
        CHECK(qef_clamp.local_mm.z >= 2LL && qef_clamp.local_mm.z <= 1022LL);
        CHECK(qef_clamp.rank >= 1u);

        // 7.2-R5: Tikhonov lambda = 0.08 pull toward mass point, rank_eps = 2^-40 * lambda_max, & face/edge/corner
        // clamps
        {
            // Single-plane crossing shifted 0.3m from cell mass point along normal (1,0,0):
            // A^T A = n n^T => eig = 1; dx = (0.35) / (1 + 0.08) = 0.324074m instead of 0.35m
            const std::vector<geometry::HermiteEdgeCrossing> tik2 = {
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u},
                 static_cast<geometry::EdgeParamQ24>((700ull << 24) / 1024ull), Vec3Mm{700, 0, 0}, 1.0, 0.0, 0.0},
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 1u, 0u},
                 static_cast<geometry::EdgeParamQ24>((300ull << 24) / 1024ull), Vec3Mm{0, 300, 0}, 0.0, 0.0, 0.0},
            };
            const auto q_tik = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, tik2);
            // mx = 350mm, plane0 at x=700 (diff=+0.35m => 0.35/(1+0.08)=0.324074m => x=674mm vs 700mm without
            // lambda=0.08)
            CHECK_MSG(q_tik.rank == 1u && q_tik.local_mm.x >= 668LL && q_tik.local_mm.x <= 682LL,
                      "7.2-R5: Tikhonov lambda=0.08 expected x~674 mm, got " + std::to_string(q_tik.local_mm.x));

            // rank_eps = 2^-40 * lambda_max boundary test: secondary eigenvalue <= 2^-41 is truncated (rank==1)
            const std::vector<geometry::HermiteEdgeCrossing> rk_lo = {
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 0, 0}, 1.0, 0.0, 0.0},
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 1024, 0}, 0.0, 1e-7,
                 0.0},
            };
            const auto q_rk1 = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, rk_lo);
            CHECK_MSG(q_rk1.rank == 1u, "7.2-R5: Near-zero eigenvalue 1e-14 should truncate under 2^-40*lambda_max");

            const std::vector<geometry::HermiteEdgeCrossing> rk_hi = {
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 0, 0}, 1.0, 0.0, 0.0},
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 0u, 0u}, (1u << 23), Vec3Mm{512, 1024, 0}, 0.0, 1e-4,
                 0.0},
            };
            const auto q_rk2 = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, rk_hi);
            CHECK_MSG(q_rk2.rank == 2u, "7.2-R5: Eigenvalue 1e-8 > 2^-40*lambda_max should keep rank == 2");

            // Constrained clamping across face, edge, and corner cases
            const std::vector<geometry::HermiteEdgeCrossing> face_oob = {
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 0, 0}, 0u, 0u}, (1u << 21), Vec3Mm{128, 0, 0}, -1.0, -0.35, 0.0},
                {geometry::CanonicalEdgeKey{Vec3Mm{0, 1024, 0}, 0u, 0u}, (1u << 21), Vec3Mm{128, 1024, 0}, -1.0, 0.35,
                 0.0},
            };
            const auto q_face = geometry::solve_qef_jacobi_12(Vec3Mm{0, 0, 0}, 1024LL, face_oob);
            CHECK(q_face.clamped && q_face.local_mm.x >= 2LL && q_face.local_mm.x <= 1022LL &&
                  q_face.local_mm.y >= 2LL && q_face.local_mm.y <= 1022LL);

            // Multi-component cell QEF crease test: sharp corner in component A + disjoint spherical corner in
            // component B (prod_02 < prod_13 guarantees Asymptotic Decider separates both void corners into 2
            // components)
            auto multi_comp_crease = [](Vec3Mm p) noexcept -> float {
                const double x = static_cast<double>(p.x - 1024LL) * 0.001;
                const double y = static_cast<double>(p.y - 1024LL) * 0.001;
                const double z = static_cast<double>(p.z - 1024LL) * 0.001;
                const double d_corner = std::min(0.35 - x, 0.35 - y);
                const double d_island =
                    0.25 * (0.20 - std::sqrt((x - 1.0) * (x - 1.0) + (y - 1.0) * (y - 1.0) + (z - 1.0) * (z - 1.0)));
                return static_cast<float>(std::max(d_corner, d_island));
            };
            geometry::SurfaceExtractionStats mc_stats{};
            const auto mc_mesh = geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 4, 1024LL, 0u,
                                                                multi_comp_crease, nullptr, {}, &mc_stats);
            CHECK(mc_stats.multi_component_cells >= 1u);
            // With QEF active on multi-component cells, component A places vertices sharply near (1.35, 1.35)
            bool saw_sharp_comp_vtx = false;
            for (const auto& v : mc_mesh.vertices) {
                if (std::fabs(v.x - 1.35f) < 0.08f && std::fabs(v.y - 1.35f) < 0.08f) {
                    saw_sharp_comp_vtx = true;
                    break;
                }
            }
            CHECK_MSG(saw_sharp_comp_vtx, "7.2-R5: Multi-component cell QEF failed to solve sharp crease vertex");
            const auto mc_rep = geometry::verify_mesh_manifold_and_enclosure(
                mc_mesh, AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{4096, 4096, 4096}}, {}, true);
            CHECK_MSG(mc_rep.ok(), "7.2-R5: Multi-component QEF mesh failed manifold/self-intersection check");
        }

        // C. HeroLOD (256 mm) HexPrism & Box sharp crease extraction + UNI-MESH-001..004 manifold/enclosure check
        geometry::SdfGraph g_hex;
        const auto hex_id = g_hex.add_hex_prism(Vec3Mm{4096, 4096, 4096}, 2100, 1900);
        auto hex_field = [&](Vec3Mm p) -> float { return static_cast<float>(g_hex.evaluate_mm(hex_id, p)) * 0.001f; };
        const AabbMm hex_dom{Vec3Mm{0, 0, 0}, Vec3Mm{8192, 8192, 8192}};
        const auto hex_mesh = geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 32,
                                                             geometry::kHeroLodCellMm, 0u, hex_field);
        CHECK(!hex_mesh.vertices.empty() && !hex_mesh.indices.empty());
        auto hex_rep = geometry::verify_mesh_manifold_and_enclosure(hex_mesh, hex_dom, {}, false);
        geometry::verify_conservative_voxel_enclosure(hex_dom, 256LL, hex_field, Vec3Mm{4096, 4096, 4096}, {}, false,
                                                      hex_rep);
        CHECK_MSG(hex_rep.ok() && hex_rep.open_boundary_edges == 0u,
                  "HeroLOD HexPrism verification failed: nm_edges=" + std::to_string(hex_rep.non_manifold_edges) +
                      " nm_verts=" + std::to_string(hex_rep.non_manifold_vertices) +
                      " leaks=" + std::to_string(hex_rep.unexpected_leaks));

        // D. Thin 0.5m wall separating two S01-like chambers + Checkerboard saddle + AuthorizedPortal check
        auto thin_wall_field = [](Vec3Mm p) noexcept -> float {
            auto box_d = [](Vec3Mm pt, Vec3Mm c, Vec3Mm h) noexcept -> double {
                const double qx = std::fabs(static_cast<double>(pt.x - c.x)) - static_cast<double>(h.x);
                const double qy = std::fabs(static_cast<double>(pt.y - c.y)) - static_cast<double>(h.y);
                const double qz = std::fabs(static_cast<double>(pt.z - c.z)) - static_cast<double>(h.z);
                const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
                return -(std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0));
            };
            // Chamber A [2000..15750] and Chamber B [16250..30000] separated by 500 mm solid wall at x in
            // [15750..16250]
            const double d_a = box_d(p, Vec3Mm{8875, 16384, 16384}, Vec3Mm{6875, 4500, 4500});
            const double d_b = box_d(p, Vec3Mm{23125, 16384, 16384}, Vec3Mm{6875, 4500, 4500});
            return static_cast<float>(std::max(d_a, d_b) * 0.001);
        };
        const AabbMm chunk_dom{Vec3Mm{0, 0, 0}, Vec3Mm{32768, 32768, 32768}};
        const auto tw_mesh =
            geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, thin_wall_field);
        auto tw_rep = geometry::verify_mesh_manifold_and_enclosure(tw_mesh, chunk_dom, {}, false);
        geometry::verify_conservative_voxel_enclosure(chunk_dom, 256LL, thin_wall_field, Vec3Mm{8875, 16384, 16384}, {},
                                                      false, tw_rep);
        CHECK_MSG(tw_rep.ok() && tw_rep.open_boundary_edges == 0u,
                  "Thin-wall dual chamber enclosure failed: leaks=" + std::to_string(tw_rep.unexpected_leaks));

        // Checkerboard saddle sphere pair inside chunk
        auto saddle_field = [](Vec3Mm p) noexcept -> float {
            const double x = static_cast<double>(p.x - 16384LL) * 0.001;
            const double y = static_cast<double>(p.y - 16384LL) * 0.001;
            const double z = static_cast<double>(p.z - 16384LL) * 0.001;
            const double d1 = 3.2 - std::sqrt((x - 2.5) * (x - 2.5) + y * y + z * z);
            const double d2 = 3.2 - std::sqrt((x + 2.5) * (x + 2.5) + y * y + z * z);
            const double env = 9.0 - std::sqrt(x * x + y * y + z * z);
            return static_cast<float>(std::min(env, std::max(d1, d2)));
        };
        const auto sad_mesh = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, saddle_field);
        const auto sad_rep = geometry::verify_mesh_manifold_and_enclosure(sad_mesh, chunk_dom, {}, false);
        CHECK_MSG(sad_rep.ok() && sad_rep.non_manifold_edges == 0u, "Saddle fixture non-manifold!");

        // E. Negative Verifier Tests: deleted-quad leak, 3-tri non-manifold edge, bowtie pinch vertex, voxel breach
        {
            auto broken_hole = hex_mesh;
            broken_hole.indices.resize(broken_hole.indices.size() - 3u);
            const auto rep_hole = geometry::verify_mesh_manifold_and_enclosure(broken_hole, hex_dom, {}, false);
            CHECK(!rep_hole.ok() && rep_hole.unexpected_leaks > 0u);
        }
        {
            auto bad_nm_edge = hex_mesh;
            const auto v0 = bad_nm_edge.indices[0];
            const auto v1 = bad_nm_edge.indices[1];
            const auto nv = static_cast<std::uint32_t>(bad_nm_edge.vertices.size());
            const auto& p0 = bad_nm_edge.vertices[v0];
            const auto& p1 = bad_nm_edge.vertices[v1];
            const float ex = p1.x - p0.x, ey = p1.y - p0.y, ez = p1.z - p0.z;
            const float rx = (std::fabs(ey) < 0.8f * std::sqrt(ex * ex + ey * ey + ez * ez)) ? 0.0f : 1.0f;
            const float ry = (rx == 0.0f) ? 1.0f : 0.0f;
            const float px = ey * 0.0f - ez * ry;
            const float py = ez * rx - ex * 0.0f;
            const float pz = ex * ry - ey * rx;
            const float plen = std::max(std::sqrt(px * px + py * py + pz * pz), 1e-4f);
            auto extra = p0;
            extra.x = 0.5f * (p0.x + p1.x) + 0.5f * (px / plen);
            extra.y = 0.5f * (p0.y + p1.y) + 0.5f * (py / plen);
            extra.z = 0.5f * (p0.z + p1.z) + 0.5f * (pz / plen);
            bad_nm_edge.vertices.push_back(extra);
            bad_nm_edge.indices.push_back(v0);
            bad_nm_edge.indices.push_back(v1);
            bad_nm_edge.indices.push_back(nv);
            const auto rep_nm = geometry::verify_mesh_manifold_and_enclosure(bad_nm_edge, hex_dom, {}, false);
            CHECK(!rep_nm.ok() && rep_nm.non_manifold_edges > 0u && rep_nm.malformed_surface_faults > 0u);
        }
        {
            geometry::SurfaceNetMesh bowtie{};
            auto pv = [](float x, float y, float z) {
                geometry::SurfaceNetVertex v{};
                v.x = x;
                v.y = y;
                v.z = z;
                return v;
            };
            bowtie.vertices = {pv(0, 0, 0), pv(1, 0, 0), pv(0, 1, 0), pv(-1, 0, 0), pv(0, -1, 0)};
            bowtie.indices = {0, 1, 2, 0, 3, 4}; // Two disjoint fans meeting solely at pinch vertex 0
            const auto rep_bow = geometry::verify_mesh_manifold_and_enclosure(bowtie, hex_dom, {}, true);
            CHECK(!rep_bow.ok() && rep_bow.non_manifold_vertices >= 1u && rep_bow.malformed_surface_faults >= 1u);

            // 7.2-R7: Degenerate triangles (repeated index + collinear zero-area) must be flagged
            geometry::SurfaceNetMesh deg{};
            deg.vertices = {pv(0, 0, 0), pv(1, 0, 0), pv(2, 0, 0), pv(0, 1, 0)};
            deg.indices = {0, 0, 3, 0, 1, 2, 0, 1, 3};
            const auto rep_deg = geometry::verify_mesh_manifold_and_enclosure(deg, hex_dom, {}, true);
            CHECK_MSG(!rep_deg.ok() && rep_deg.degenerate_triangles == 2u,
                      "7.2-R7: expected 2 degenerate triangles (repeated index + collinear), got " +
                          std::to_string(rep_deg.degenerate_triangles));

            // 7.2-R7: Isolated 2-triangle reversed-winding half-edge (every undirected edge count <= 2)
            geometry::SurfaceNetMesh rev{};
            rev.vertices = {pv(0, 0, 0), pv(1, 0, 0), pv(0, 1, 0), pv(0, -1, 0)};
            rev.indices = {0, 1, 2, 0, 1, 3}; // Both traverse directed 0->1 while undirected {0,1} has count 2
            const auto rep_rev = geometry::verify_mesh_manifold_and_enclosure(rev, hex_dom, {}, true);
            CHECK_MSG(!rep_rev.ok() && rep_rev.non_manifold_edges >= 1u,
                      "7.2-R7: 2-triangle reversed-winding shared edge must fail directed half-edge check");
        }
        {
            auto open_tunnel = [](Vec3Mm p) noexcept -> float {
                return (std::llabs(p.y - 4096LL) < 1200LL && std::llabs(p.z - 4096LL) < 1200LL) ? 1.0f : -1.0f;
            };
            geometry::MeshVerificationReport rep_breach{};
            geometry::verify_conservative_voxel_enclosure(hex_dom, 512LL, open_tunnel, Vec3Mm{4096, 4096, 4096}, {},
                                                          false, rep_breach);
            CHECK(!rep_breach.ok() && !rep_breach.flood_fill_agreed && rep_breach.unexpected_leaks > 0u);

            // Now declare both +-X authorized portals -> passes!
            const std::array<geometry::AuthorizedPortalSpec, 2> auth_portals = {
                geometry::AuthorizedPortalSpec{AabbMm{Vec3Mm{0, 2000, 2000}, Vec3Mm{1024, 6000, 6000}}, 0u},
                geometry::AuthorizedPortalSpec{AabbMm{Vec3Mm{7168, 2000, 2000}, Vec3Mm{8192, 6000, 6000}}, 1u},
            };
            geometry::MeshVerificationReport rep_auth{};
            geometry::verify_conservative_voxel_enclosure(hex_dom, 512LL, open_tunnel, Vec3Mm{4096, 4096, 4096},
                                                          auth_portals, false, rep_auth);
            CHECK(rep_auth.ok() && rep_auth.flood_fill_agreed && rep_auth.unexpected_leaks == 0u);
        }
        // 7.2-R6: Direct orient3d_mm quad diagonal tie-break verification & LOD1 skirtless [1, N]^3 grid
        {
            auto make_saddle_surface = [](double twist) {
                return geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 4, 1024LL, 0u,
                                                      [twist](Vec3Mm p) noexcept -> float {
                                                          const double x = static_cast<double>(p.x) * 0.001 - 2.0;
                                                          const double y = static_cast<double>(p.y) * 0.001 - 2.15;
                                                          const double z = static_cast<double>(p.z) * 0.001 - 2.0;
                                                          return static_cast<float>(y + twist * x * z);
                                                      });
            };
            const auto sp_pos = make_saddle_surface(+0.025);
            const auto sp_neg = make_saddle_surface(-0.025);
            auto verify_orient_split = [](const geometry::SurfaceNetMesh& m) {
                CHECK(!m.indices.empty() && (m.indices.size() % 6u) == 0u);
                bool checked_any = false;
                for (std::size_t q = 0; q + 5u < m.indices.size(); q += 6u) {
                    const std::uint32_t a0 = m.indices[q + 0u];
                    const std::uint32_t a1 = m.indices[q + 1u];
                    const std::uint32_t a2 = m.indices[q + 2u];
                    const std::uint32_t b0 = m.indices[q + 3u];
                    const std::uint32_t b1 = m.indices[q + 4u];
                    const std::uint32_t b2 = m.indices[q + 5u];
                    const bool is_split02 = (a0 == b0 && a2 == b1);
                    const bool is_split13 = (a0 != b0 && a1 == b0 && a2 == b2);
                    CHECK(is_split02 || is_split13);
                    const std::uint32_t i0 = a0;
                    const std::uint32_t i1 = a1;
                    const std::uint32_t i2 = is_split02 ? a2 : b1;
                    const std::uint32_t i3 = b2;
                    auto to_mm = [](const geometry::SurfaceNetVertex& v) noexcept -> Vec3Mm {
                        return Vec3Mm{math::fast_llround_i64(static_cast<double>(v.x) * 1000.0),
                                      math::fast_llround_i64(static_cast<double>(v.y) * 1000.0),
                                      math::fast_llround_i64(static_cast<double>(v.z) * 1000.0)};
                    };
                    const auto o = math::orient3d_mm(to_mm(m.vertices[i0]), to_mm(m.vertices[i1]),
                                                     to_mm(m.vertices[i2]), to_mm(m.vertices[i3]));
                    if (o != 0) {
                        CHECK((o >= 0) == is_split02);
                        checked_any = true;
                    }
                }
                CHECK(checked_any);
            };
            verify_orient_split(sp_pos);
            verify_orient_split(sp_neg);
            CHECK(sp_pos.indices != sp_neg.indices);

            const auto lod1_box = geometry::extract_chunk_surface(
                ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 1u, [](Vec3Mm p) noexcept -> float {
                    return static_cast<float>(static_cast<double>(p.y - 10'000LL) * 0.001);
                });
            // Flat planar slab in LOD1 emits strictly N*N quads (16*16*6 = 1536 indices) with 0 flange skirt tris
            CHECK_MSG(lod1_box.indices.size() == 16u * 16u * 6u,
                      "7.2-R6: Expected skirtless LOD1 plane to emit 1536 indices, got " +
                          std::to_string(lod1_box.indices.size()));

            // 7.2-R6: Outward CCW winding facing D > 0 void on +X, +Y, and +Z planar slabs
            auto check_outward_ccw = [](const geometry::SurfaceNetMesh& m, float ax, float ay, float az,
                                        const char* label) {
                CHECK(!m.indices.empty());
                std::size_t bad = 0u;
                for (std::size_t t = 0u; t + 2u < m.indices.size(); t += 3u) {
                    const auto& a = m.vertices[m.indices[t + 0u]];
                    const auto& b = m.vertices[m.indices[t + 1u]];
                    const auto& c = m.vertices[m.indices[t + 2u]];
                    const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
                    const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
                    const float nx = e1y * e2z - e1z * e2y;
                    const float ny = e1z * e2x - e1x * e2z;
                    const float nz = e1x * e2y - e1y * e2x;
                    if (nx * ax + ny * ay + nz * az <= 0.0f) ++bad;
                }
                CHECK_MSG(bad == 0u, std::string("7.2-R6: non-outward CCW triangle winding on ") + label +
                                         " slab (bad=" + std::to_string(bad) + ")");
            };
            const auto slab_x = geometry::extract_surface_grid(
                ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 4, 1024LL, 0u,
                [](Vec3Mm p) noexcept -> float { return static_cast<float>(p.x - 2'000LL) * 0.001f; });
            const auto slab_z = geometry::extract_surface_grid(
                ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 4, 1024LL, 0u,
                [](Vec3Mm p) noexcept -> float { return static_cast<float>(p.z - 2'000LL) * 0.001f; });
            check_outward_ccw(slab_x, 1.0f, 0.0f, 0.0f, "+X");
            check_outward_ccw(lod1_box, 0.0f, 1.0f, 0.0f, "+Y");
            check_outward_ccw(slab_z, 0.0f, 0.0f, 1.0f, "+Z");
        }
    }

    // 3.31 Phase 3 §7.3 & Gate 2: Hierarchical meshoptimizer Cluster DAGs, Crack-Free Cuts, Region Merge & VisBuffer
    {
        // A. Live chunk (0,0,0) LOD0 mesh -> Cluster DAG hierarchy
        const auto dag_m000 =
            geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u,
                                            [&](Vec3Mm p) -> float { return streamer.eval_world_sdf_global_mm(p); });
        CHECK(!dag_m000.vertices.empty() && !dag_m000.indices.empty());

        const auto dag0 = geometry::build_cluster_dag(dag_m000);
        CHECK(dag0.leaf_cluster_count > 0u);
        CHECK(dag0.max_lod_level >= 1u);
        CHECK(dag0.clusters.size() >= dag0.leaf_cluster_count);

        for (const auto& cn : dag0.clusters) {
            CHECK(cn.vertex_count > 0u && cn.vertex_count <= geometry::kClusterMaxVertices);
            CHECK(cn.triangle_count > 0u && cn.triangle_count <= geometry::kClusterMaxTriangles);
            for (const std::uint32_t pid : cn.parent_cluster_ids) {
                CHECK(dag0.clusters[pid].self_error_m > cn.self_error_m);
            }
        }

        // Deterministic hash repeatability
        const auto dag0_repeat = geometry::build_cluster_dag(dag_m000);
        CHECK(dag0.dag_hash == dag0_repeat.dag_hash);

        // Crack-free cut verification across A0 (2.0 px), A1 (1.5 px), A2 (1.0 px) & 5 camera distances
        std::uint32_t near_tris = 0u;
        std::uint32_t far_tris = 0u;
        for (const float thr :
             {geometry::kDagErrorThresholdPxA0, geometry::kDagErrorThresholdPxA1, geometry::kDagErrorThresholdPxA2}) {
            for (const double dist_m : {1.0, 15.0, 60.0, 250.0, 1200.0}) {
                const geometry::DagCutView view{16.384, 12.0, 16.384 + dist_m, 900.0, thr, false};
                const auto cut = geometry::select_cluster_dag_cut(dag0, view);
                const auto ver = geometry::verify_cluster_dag_cut(dag0, cut);
                CHECK_MSG(ver.ok, "Cluster DAG cut invalid at dist=" + std::to_string(dist_m) + " thr=" +
                                      std::to_string(thr) + " uncovered=" + std::to_string(ver.uncovered_leaves) +
                                      " overlap=" + std::to_string(ver.overlapping_leaves) +
                                      " mono=" + std::to_string(ver.monotonicity_violations));
                if (thr == geometry::kDagErrorThresholdPxA1) {
                    if (dist_m == 1.0) near_tris = cut.total_triangles;
                    if (dist_m == 1200.0) far_tris = cut.total_triangles;
                }
            }
        }
        CHECK(near_tris > 0u && far_tris > 0u && far_tris <= near_tris);

        // B. Multi-chunk Region Macro-Cluster Merge across (0,0,0) and (1,0,0) unlocking interior seam
        const auto dag_m100 =
            geometry::extract_chunk_surface(ChunkCoord3D{1, 0, 0}, Vec3Mm{kChunkExtentMm, 0, 0}, 0u,
                                            [&](Vec3Mm p) -> float { return streamer.eval_world_sdf_global_mm(p); });
        const auto dag1 = geometry::build_cluster_dag(dag_m100);
        const std::array<geometry::ClusterDag, 2> pair_dags = {dag0, dag1};
        const auto region_dag = geometry::merge_chunk_dags_to_region_dag(pair_dags);
        CHECK(region_dag.leaf_cluster_count > 0u && region_dag.max_lod_level >= 1u);
        const auto reg_near =
            geometry::select_cluster_dag_cut(region_dag, geometry::DagCutView{32.768, 12.0, 16.0, 900.0, 1.5f, false});
        const auto reg_far = geometry::select_cluster_dag_cut(
            region_dag, geometry::DagCutView{32.768, 12.0, 1000.0, 900.0, 1.5f, false});
        CHECK(geometry::verify_cluster_dag_cut(region_dag, reg_near).ok);
        CHECK(geometry::verify_cluster_dag_cut(region_dag, reg_far).ok);
        CHECK(reg_far.total_triangles < reg_near.total_triangles);

        // C. Gate 2 64-bit Visibility-Buffer Bit-Unpack Accuracy up to > 1,000,000 clusters (§16.4)
        const std::array<std::uint32_t, 7> test_cids = {
            0u, 1u, 65535u, 1'000'000u, 1'500'000u, 16'777'215u, geometry::kVisBufferMaxVisibleClusters};
        const std::array<std::uint8_t, 5> test_tids = {0u, 1u, 63u, 123u, geometry::kVisBufferMaxTriId};
        const std::array<std::uint32_t, 4> test_depths = {0u, 0x3F800000u, 0x7FFFFFFFu, 0xFFFFFFFFu};
        for (const auto d32 : test_depths) {
            for (const auto cid : test_cids) {
                for (const auto tid : test_tids) {
                    const std::uint64_t packed = geometry::pack_visbuffer_u64(d32, cid, tid);
                    const auto unp = geometry::unpack_visbuffer_u64(packed);
                    CHECK(unp.depth32 == d32 && unp.visible_cluster_id == cid && unp.tri_id == tid);
                }
            }
        }
        // Reversed-Z monotonicity check
        CHECK(geometry::pack_visbuffer_u64(0x90000000u, 1'234'567u, 123u) >
              geometry::pack_visbuffer_u64(0x80000000u, 33'554'431u, 127u));
    }

    // 3.32 Phase 3 Part 7 Conformance Catch-Up (§7.1, §7.2, §7.4, ALG-06, GATE-2)
    {
        // A. 7.1-R2: SdfGraph pruning soundness for Subtract, SmoothMax, ChamferMin & SmoothMin + ChunkPlan CSG reach
        {
            geometry::SdfGraph gp;
            const auto sp_near = gp.add_sphere(Vec3Mm{0, 0, 0}, 3500);
            const auto far_a = gp.add_sphere(Vec3Mm{120'000, 0, 0}, 3200);
            const auto far_b = gp.add_sphere(Vec3Mm{122'000, 0, 0}, 2800);
            const auto op_sub = gp.add_subtract(far_a, far_b);
            const auto op_smax = gp.add_smooth_max(far_a, far_b, 500);
            const auto op_ch = gp.add_chamfer_min(far_a, far_b, 600);
            const auto op_smin = gp.add_smooth_min(far_a, far_b, 600);

            const std::array<geometry::SdfGraph::NodeId, 4> ops = {op_sub, op_smax, op_ch, op_smin};
            for (const auto op_id : ops) {
                const auto u_root = gp.add_union(sp_near, op_id);
                std::uint64_t pruned_near = 0u;
                const std::int64_t eval_pruned = gp.evaluate_mm(u_root, Vec3Mm{500, 0, 0}, nullptr, &pruned_near);
                const std::int64_t eval_ref = gp.evaluate_mm(sp_near, Vec3Mm{500, 0, 0});
                CHECK_MSG(pruned_near > 0u && eval_pruned == eval_ref,
                          "7.1-R2: SdfGraph pruning mismatch at near point");

                // Also evaluate inside far region against standalone op_id
                const auto u_far = gp.add_union(op_id, sp_near);
                std::uint64_t pruned_far = 0u;
                const Vec3Mm fp{120'000, 500, 0};
                const std::int64_t eval_far_pruned = gp.evaluate_mm(u_far, fp, nullptr, &pruned_far);
                const std::int64_t eval_far_ref = gp.evaluate_mm(op_id, fp);
                CHECK_MSG(pruned_far > 0u && eval_far_pruned == eval_far_ref,
                          "7.1-R2: SdfGraph pruning mismatch inside far op");
            }

            // Live ChunkPlan::csg_graph reaches the 7 SdfNodeKinds used by real Phase 1-4 content from csg_root on
            // fixed chunks (the non-spec alcove covering Sphere/Ellipsoid/Torus/HexPrism/Subtract/SmoothMin/SmoothMax/
            // ChamferMin was removed; those 8 node kinds remain open under 7.1-R1/7.1-R3 for Phases 5 and 8).
            std::uint32_t seen_kinds_mask = 0u;
            constexpr std::array<ChunkCoord3D, 5> kCsgFixedChunks = {c_dng0, c_mine0, c_flood0, ChunkCoord3D{0, 0, 0},
                                                                     ChunkCoord3D{1, 0, 0}};
            for (const ChunkCoord3D cc : kCsgFixedChunks) {
                const auto pl = streamer.ensure_plan(cc.x, cc.y, cc.z);
                if (!pl || !pl->csg_graph || pl->csg_root == geometry::SdfGraph::kInvalidNode) continue;
                std::vector<geometry::SdfGraph::NodeId> stk{pl->csg_root};
                while (!stk.empty()) {
                    const auto nid = stk.back();
                    stk.pop_back();
                    if (nid >= pl->csg_graph->node_count()) continue;
                    const auto& nd = pl->csg_graph->node(nid);
                    seen_kinds_mask |= (1u << static_cast<std::uint32_t>(nd.kind));
                    if (nd.child_b != geometry::SdfGraph::kInvalidNode) stk.push_back(nd.child_b);
                    if (nd.child_a != geometry::SdfGraph::kInvalidNode) stk.push_back(nd.child_a);
                }
            }
            constexpr std::array<geometry::SdfNodeKind, 7> required_kinds = {
                geometry::SdfNodeKind::Plane, geometry::SdfNodeKind::Box,   geometry::SdfNodeKind::Capsule,
                geometry::SdfNodeKind::Sweep, geometry::SdfNodeKind::Union, geometry::SdfNodeKind::Intersect,
                geometry::SdfNodeKind::Warp};
            for (const auto rk : required_kinds) {
                CHECK_MSG((seen_kinds_mask & (1u << static_cast<std::uint32_t>(rk))) != 0u,
                          "7.1-R1/7.1-R3: ChunkPlan::csg_graph failed to reach SdfNodeKind=" +
                              std::to_string(static_cast<int>(rk)));
            }
        }

        // B. 7.1-R3: Untouched certified SparseChunkVolume bricks leave World::compute_authoritative_hash() unchanged
        {
            const auto rules_cert = *config::resolve_rule_stack("default", seed);
            world::World w_base = world::World::create(seed, rules_cert);
            world::World w_cert = w_base;
            auto vol_cert = std::make_shared<geometry::SparseChunkVolume>();
            vol_cert->certify_bricks([](Vec3Mm p) noexcept -> std::int64_t {
                const std::int64_t dx = p.x - 16384LL, dy = p.y - 16384LL, dz = p.z - 16384LL;
                return 4000LL - static_cast<std::int64_t>(std::sqrt(static_cast<double>(dx * dx + dy * dy + dz * dz)));
            });
            CHECK(vol_cert->certified_solid_brick_count() > 0u && vol_cert->compaction_count() == 0u);
            w_cert.V.chunks[ChunkCoord3D{2, -1, 3}] = vol_cert;
            CHECK(w_cert.compute_authoritative_hash() == w_base.compute_authoritative_hash());
        }

        // C. 7.2-R1: 120x chunk-boundary 0-ULP seam check + certified brick skip + HeroLOD + brick_interval_mm()
        {
            std::map<ChunkCoord3D, geometry::SurfaceNetMesh> raw_cache;
            std::uint64_t total_skipped_corners = 0u;
            for (std::int64_t cy = -2; cy <= 1; ++cy) {
                for (std::int64_t cz = 0; cz <= 3; ++cz) {
                    for (std::int64_t cx = 0; cx <= 4; ++cx) {
                        const ChunkCoord3D c{cx, cy, cz};
                        geometry::SurfaceExtractionStats st_c{};
                        raw_cache[c] = streamer.extract_chunk_raw_surface(c, 0u, &st_c);
                        total_skipped_corners += st_c.certified_skipped_corners;
                    }
                }
            }
            CHECK_MSG(total_skipped_corners > 0u, "7.2-R1: Certified brick skipping skipped 0 corners");

            auto hash_pt_ulp = [](float x, float y, float z) noexcept -> std::uint64_t {
                const std::uint64_t ux = std::bit_cast<std::uint32_t>(x);
                const std::uint64_t uy = std::bit_cast<std::uint32_t>(y);
                const std::uint64_t uz = std::bit_cast<std::uint32_t>(z);
                return (ux * 0x9E3779B97F4A7C15ull) ^ (uy * 0xBF58476D1CE4E5B9ull) ^ (uz * 0x94D049BB133111EBull);
            };
            auto verify_exact_seam = [&](const geometry::SurfaceNetMesh& ma, const geometry::SurfaceNetMesh& mb,
                                         int axis, double shift_m, std::uint64_t& bit_exact_transverse,
                                         std::uint64_t& bit_exact_norm_ao) {
                constexpr double kChunkM = 32.768;
                auto same_bits = [](float a, float b) noexcept -> bool {
                    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
                };
                const double cell_m = (ma.lod == 0u) ? 1.024 : ((ma.lod == 1u) ? 2.048 : 4.096);
                std::vector<const geometry::SurfaceNetVertex*> b_pts;
                b_pts.reserve(mb.vertices.size() / 4u + 16u);
                for (const auto& vb : mb.vertices) {
                    const float coords[3] = {vb.x, vb.y, vb.z};
                    const double c = static_cast<double>(coords[axis]) + shift_m;
                    const bool near = (shift_m > 0.0) ? (c >= kChunkM - (cell_m + 1.1) && c <= kChunkM + 1.1)
                                                      : (c >= -(cell_m + 1.1) && c <= 1.1);
                    if (near) b_pts.push_back(&vb);
                }
                double worst_err = 0.0;
                for (const auto& va : ma.vertices) {
                    const float ca_f[3] = {va.x, va.y, va.z};
                    const double coord = static_cast<double>(ca_f[axis]);
                    const bool on_seam = (shift_m > 0.0)
                                             ? (coord >= kChunkM - (cell_m + 0.0001) && coord <= kChunkM + 0.0001)
                                             : (coord >= -(cell_m + 0.0001) && coord <= 0.0001);
                    bool inside = true;
                    for (int k = 0; k < 3; ++k) {
                        if (k != axis && (ca_f[k] < 0.0f || ca_f[k] > static_cast<float>(kChunkM))) {
                            inside = false;
                        }
                    }
                    if (!on_seam || !inside) continue;
                    double best_d2 = 1e18;
                    const geometry::SurfaceNetVertex* best_b = nullptr;
                    for (const auto* vb : b_pts) {
                        const double dx =
                            static_cast<double>(va.x) - (static_cast<double>(vb->x) + (axis == 0 ? shift_m : 0.0));
                        const double dy =
                            static_cast<double>(va.y) - (static_cast<double>(vb->y) + (axis == 1 ? shift_m : 0.0));
                        const double dz =
                            static_cast<double>(va.z) - (static_cast<double>(vb->z) + (axis == 2 ? shift_m : 0.0));
                        const double d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best_b = vb;
                        }
                    }
                    worst_err = std::max(worst_err, std::sqrt(best_d2));
                    if (best_b && best_d2 < 1e-10) {
                        const float cb_f[3] = {best_b->x, best_b->y, best_b->z};
                        bool trans_ok = true;
                        for (int k = 0; k < 3; ++k) {
                            if (k != axis && !same_bits(ca_f[k], cb_f[k])) trans_ok = false;
                        }
                        const bool axis_mm_ok = std::llround(static_cast<double>(ca_f[axis]) * 1000.0) ==
                                                (std::llround(static_cast<double>(cb_f[axis]) * 1000.0) +
                                                 static_cast<std::int64_t>(std::llround(shift_m * 1000.0)));
                        const bool norm_ao_ok = same_bits(va.nx, best_b->nx) && same_bits(va.ny, best_b->ny) &&
                                                same_bits(va.nz, best_b->nz) && same_bits(va.ao, best_b->ao);
                        if (trans_ok) ++bit_exact_transverse;
                        if (norm_ao_ok) ++bit_exact_norm_ao;
                        CHECK_MSG(trans_ok && axis_mm_ok && norm_ao_ok,
                                  "7.2-R1: Seam drift detected (trans=" + std::to_string(trans_ok ? 1 : 0) +
                                      " axis_mm=" + std::to_string(axis_mm_ok ? 1 : 0) +
                                      " norm_ao=" + std::to_string(norm_ao_ok ? 1 : 0) + ")");
                    }
                }
                return worst_err;
            };

            std::uint64_t seam_trans_exact = 0u;
            std::uint64_t seam_norm_exact = 0u;
            int pairs_checked = 0;
            double max_seam_err_m = 0.0;
            for (int dir = 0; dir < 6; ++dir) {
                int dir_count = 0;
                for (std::int64_t cy = -2; cy <= 1 && dir_count < 20; ++cy) {
                    for (std::int64_t cz = 0; cz <= 3 && dir_count < 20; ++cz) {
                        for (std::int64_t cx = 0; cx <= 4 && dir_count < 20; ++cx) {
                            const ChunkCoord3D ca{cx, cy, cz};
                            ChunkCoord3D cb = ca;
                            int axis = 0;
                            double shift = 32.768;
                            if (dir == 0) {
                                cb.x += 1;
                                axis = 0;
                                shift = 32.768;
                            } else if (dir == 1) {
                                cb.x -= 1;
                                axis = 0;
                                shift = -32.768;
                            } else if (dir == 2) {
                                cb.y += 1;
                                axis = 1;
                                shift = 32.768;
                            } else if (dir == 3) {
                                cb.y -= 1;
                                axis = 1;
                                shift = -32.768;
                            } else if (dir == 4) {
                                cb.z += 1;
                                axis = 2;
                                shift = 32.768;
                            } else {
                                cb.z -= 1;
                                axis = 2;
                                shift = -32.768;
                            }
                            if (!raw_cache.count(cb)) continue;
                            max_seam_err_m =
                                std::max(max_seam_err_m, verify_exact_seam(raw_cache.at(ca), raw_cache.at(cb), axis,
                                                                           shift, seam_trans_exact, seam_norm_exact));
                            ++dir_count;
                            ++pairs_checked;
                        }
                    }
                }
                CHECK_MSG(dir_count == 20, "Expected 20 pairs for direction " + std::to_string(dir));
            }
            // Float32 representation at 32.768 m has ULP 2^-18 = 3.815e-6 m, so shifted-axis match is <= 4e-6 m while
            // transverse coords & normals/AO remain 0-ULP bit-identical!
            CHECK_MSG(pairs_checked == 120 && max_seam_err_m < 4e-6 && seam_trans_exact > 0u && seam_norm_exact > 0u,
                      "7.2-R1: 120x chunk seam check failed: pairs=" + std::to_string(pairs_checked) +
                          " worst=" + std::to_string(max_seam_err_m));

            // 20-seed x 6-face x (LOD0 + LOD1) exact 0-ULP seam verification (7.2-R1, GATE-2-R1)
            {
                double worst_20seed_err_m = 0.0;
                int multi_pairs = 0;
                const std::array<std::pair<ChunkCoord3D, std::pair<int, double>>, 6> kDirs6 = {{
                    {{1, 0, 0}, {0, 32.768}},
                    {{-1, 0, 0}, {0, -32.768}},
                    {{0, 1, 0}, {1, 32.768}},
                    {{0, -1, 0}, {1, -32.768}},
                    {{0, 0, 1}, {2, 32.768}},
                    {{0, 0, -1}, {2, -32.768}},
                }};
                for (std::uint64_t si = 0; si < 20u; ++si) {
                    const Seed128 s_i = seed128_from_u64(0x5EED'0702ull, 1000ull + si * 37ull);
                    runtime::InfiniteWorldStreamer st_i(s_i, 1u, 16u, 64u);
                    for (const std::uint8_t lod : {std::uint8_t{0u}, std::uint8_t{1u}}) {
                        const auto m_center = st_i.extract_chunk_raw_surface(ChunkCoord3D{0, 0, 0}, lod);
                        for (const auto& [off, ax_sh] : kDirs6) {
                            const auto m_nb = st_i.extract_chunk_raw_surface(off, lod);
                            worst_20seed_err_m = std::max(worst_20seed_err_m,
                                                          verify_exact_seam(m_center, m_nb, ax_sh.first, ax_sh.second,
                                                                            seam_trans_exact, seam_norm_exact));
                            ++multi_pairs;
                        }
                    }
                }
                CHECK_MSG(multi_pairs == 240 && worst_20seed_err_m < 4e-6,
                          "7.2-R1: 20-seed LOD0+LOD1 6-face seam failed: pairs=" + std::to_string(multi_pairs) +
                              " worst=" + std::to_string(worst_20seed_err_m));
            }

            // 0-ULP vertex identity between certified-skipped extract_chunk_raw_surface and unskipped
            // extract_chunk_surface
            for (const ChunkCoord3D rc : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, -1, 1}}) {
                const Vec3Mm orig_mm{rc.x * kChunkExtentMm, rc.y * kChunkExtentMm, rc.z * kChunkExtentMm};
                const auto unskipped = geometry::extract_chunk_surface(
                    rc, orig_mm, 0u, [&](Vec3Mm p) -> float { return streamer.eval_world_sdf_global_mm(p); });
                const auto& skipped = raw_cache.at(rc);
                CHECK(skipped.vertices.size() == unskipped.vertices.size() &&
                      skipped.indices.size() == unskipped.indices.size());
                std::size_t ulp_diffs = 0u;
                for (std::size_t vi = 0; vi < skipped.vertices.size() && vi < unskipped.vertices.size(); ++vi) {
                    if (hash_pt_ulp(skipped.vertices[vi].x, skipped.vertices[vi].y, skipped.vertices[vi].z) !=
                        hash_pt_ulp(unskipped.vertices[vi].x, unskipped.vertices[vi].y, unskipped.vertices[vi].z)) {
                        ++ulp_diffs;
                    }
                }
                CHECK_MSG(ulp_diffs == 0u,
                          "7.2-R1: Certified brick skip drifted vertex ULPs: " + std::to_string(ulp_diffs));
            }

            // HeroLOD (256 mm) region extraction manifoldness, self-intersection & enclosure check (7.2-R1, 7.2-R7)
            geometry::SurfaceExtractionStats hero_st{};
            const auto hero_m =
                streamer.extract_hero_lod_region(ChunkCoord3D{0, 0, 0}, Vec3Mm{8192, 8192, 8192}, 32, &hero_st);
            CHECK(!hero_m.vertices.empty() && !hero_m.indices.empty());
            const AabbMm hero_box{Vec3Mm{8192, 8192, 8192}, Vec3Mm{16384, 16384, 16384}};
            const auto hero_rep = geometry::verify_mesh_manifold_and_enclosure(hero_m, hero_box, {}, true);
            CHECK_MSG(hero_rep.ok() && hero_rep.non_manifold_edges == 0u && hero_rep.non_manifold_vertices == 0u &&
                          hero_rep.self_intersecting_pairs == 0u && hero_rep.unexpected_leaks == 0u,
                      "7.2-R1/7.2-R7: HeroLOD region failed manifold/enclosure check");

            // Direct soundness check of ChunkEvalAccelerator::brick_interval_mm()
            std::size_t interval_checks = 0u;
            std::size_t interval_violations = 0u;
            for (const ChunkCoord3D tc :
                 {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{0, -1, 0}, c_dng0}) {
                std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> nb{};
                std::size_t ni = 0u;
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dz = -1; dz <= 1; ++dz) {
                        for (std::int64_t dx = -1; dx <= 1; ++dx) {
                            nb[ni++] = streamer.ensure_plan(tc.x + dx, tc.y + dy, tc.z + dz);
                        }
                    }
                }
                const Vec3Mm orig_mm{tc.x * kChunkExtentMm, tc.y * kChunkExtentMm, tc.z * kChunkExtentMm};
                runtime::detail::ChunkEvalAccelerator accel;
                accel.build(streamer.world_key(), streamer.macro_shift(), nb,
                            AabbMm{Vec3Mm{orig_mm.x - 1024LL, orig_mm.y - 1024LL, orig_mm.z - 1024LL},
                                   Vec3Mm{orig_mm.x + kChunkExtentMm + 1024LL, orig_mm.y + kChunkExtentMm + 1024LL,
                                          orig_mm.z + kChunkExtentMm + 1024LL}});
                for (int bz = 0; bz < geometry::kBricksPerChunkAxis; bz += 3) {
                    for (int by = 0; by < geometry::kBricksPerChunkAxis; by += 3) {
                        for (int bx = 0; bx < geometry::kBricksPerChunkAxis; bx += 3) {
                            const Vec3Mm bmin{orig_mm.x + static_cast<std::int64_t>(bx) * 2048LL,
                                              orig_mm.y + static_cast<std::int64_t>(by) * 2048LL,
                                              orig_mm.z + static_cast<std::int64_t>(bz) * 2048LL};
                            const Vec3Mm bmax{bmin.x + 2048LL, bmin.y + 2048LL, bmin.z + 2048LL};
                            const auto [lo_mm, hi_mm] = accel.brick_interval_mm(AabbMm{bmin, bmax});
                            for (int oz : {0, 1024, 2048}) {
                                for (int oy : {0, 1024, 2048}) {
                                    for (int ox : {0, 1024, 2048}) {
                                        const double exact_d =
                                            accel.eval_mm_d_impl<true>(Vec3Mm{bmin.x + ox, bmin.y + oy, bmin.z + oz});
                                        const std::int64_t exact_mm = static_cast<std::int64_t>(std::llround(exact_d));
                                        ++interval_checks;
                                        if (exact_mm < lo_mm || exact_mm > hi_mm) ++interval_violations;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            CHECK_MSG(interval_checks > 1000u && interval_violations == 0u,
                      "7.2-R1: brick_interval_mm() soundness violation! checks=" + std::to_string(interval_checks) +
                          " violations=" + std::to_string(interval_violations));
        }

        // D. 7.2-R3 / ALG-06: True Asymptotic Decider saddle-point field (both branches, pinch fans, 0 faults)
        {
            auto sad_asym_field = [](Vec3Mm p) noexcept -> float {
                const double x = static_cast<double>(p.x - 8704LL) * 0.001;
                const double y = static_cast<double>(p.y - 8704LL) * 0.001;
                const double z = static_cast<double>(p.z - 8704LL) * 0.001;
                const double env = 6.2 - std::sqrt(x * x + y * y + z * z);
                const double sad = x * y + 0.35 * z;
                return static_cast<float>(std::min(env, sad));
            };
            geometry::SurfaceExtractionStats asym_stats{};
            const auto asym_m = geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 16, 1024LL, 0u,
                                                               sad_asym_field, {}, false, &asym_stats);
            CHECK_MSG(asym_stats.checkerboard_faces > 0u && asym_stats.multi_component_cells > 0u,
                      "ALG-06: Saddle field did not trigger Asymptotic Decider split stats! cb=" +
                          std::to_string(asym_stats.checkerboard_faces) +
                          " mc=" + std::to_string(asym_stats.multi_component_cells));
            const AabbMm sad_dom{Vec3Mm{0, 0, 0}, Vec3Mm{16384, 16384, 16384}};
            const auto asym_rep = geometry::verify_mesh_manifold_and_enclosure(asym_m, sad_dom, {}, true);
            CHECK_MSG(asym_rep.ok() && asym_rep.non_manifold_edges == 0u && asym_rep.non_manifold_vertices == 0u &&
                          asym_rep.self_intersecting_pairs == 0u,
                      "ALG-06: Asymptotic Decider saddle mesh failed manifold/self-intersection check");

            auto pinch_field = [](Vec3Mm p) noexcept -> float {
                const double x = static_cast<double>(p.x - 8704LL) * 0.001;
                const double y = static_cast<double>(p.y - 8704LL) * 0.001;
                const double z = static_cast<double>(p.z - 8192LL) * 0.001;
                const double env = 6.2 - std::sqrt(x * x + y * y + z * z);
                const double saddle_pinch = x * y + 0.05 - 0.8 * z * z;
                return static_cast<float>(std::min(env, saddle_pinch));
            };
            geometry::SurfaceExtractionStats pinch_stats{};
            const auto pinch_m = geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 16, 1024LL, 0u,
                                                                pinch_field, {}, false, &pinch_stats);
            CHECK_MSG(pinch_stats.checkerboard_faces > 0u && pinch_stats.saddle_pinch_fans > 0u,
                      "ALG-06: Saddle pinch field did not trigger saddle_pinch_fans! cb=" +
                          std::to_string(pinch_stats.checkerboard_faces) +
                          " sp=" + std::to_string(pinch_stats.saddle_pinch_fans));
            const auto pinch_rep = geometry::verify_mesh_manifold_and_enclosure(pinch_m, sad_dom, {}, true);
            CHECK_MSG(pinch_rep.ok() && pinch_rep.non_manifold_edges == 0u && pinch_rep.non_manifold_vertices == 0u &&
                          pinch_rep.self_intersecting_pairs == 0u,
                      "ALG-06: Saddle pinch mesh failed manifold/self-intersection check");
        }

        // E. 7.2-R4 / GATE-2-R1: HeroLOD 512mm thin-wall (2 disjoint closed shells), >100k tri & coplanar UNI-MESH-003,
        //    and 300-voxel conservative enclosure
        {
            auto thin_wall_512 = [](Vec3Mm p) noexcept -> float {
                auto box_d = [](Vec3Mm pt, Vec3Mm c, Vec3Mm h) noexcept -> double {
                    const double qx = std::fabs(static_cast<double>(pt.x - c.x)) - static_cast<double>(h.x);
                    const double qy = std::fabs(static_cast<double>(pt.y - c.y)) - static_cast<double>(h.y);
                    const double qz = std::fabs(static_cast<double>(pt.z - c.z)) - static_cast<double>(h.z);
                    const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0), oz = std::max(qz, 0.0);
                    return -(std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(std::max({qx, qy, qz}), 0.0));
                };
                // Twin chambers separated by 512 mm solid wall at x in [7936..8448] inside 16384 mm HeroLOD block
                const double da = box_d(p, Vec3Mm{5120, 8192, 8192}, Vec3Mm{2816, 2500, 2500});
                const double db = box_d(p, Vec3Mm{11264, 8192, 8192}, Vec3Mm{2816, 2500, 2500});
                return static_cast<float>(std::max(da, db) * 0.001);
            };
            const AabbMm tw_hero_dom{Vec3Mm{0, 0, 0}, Vec3Mm{16384, 16384, 16384}};
            const auto tw_hero =
                geometry::extract_hero_lod_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 64, thin_wall_512);
            CHECK_MSG(tw_hero.lod == 3u,
                      "7.2-R1: HeroLOD surface must carry distinct lod_tag=3 (not collide with LOD0=0/1/2), got " +
                          std::to_string(tw_hero.lod));
            const auto tw_hrep = geometry::verify_mesh_manifold_and_enclosure(tw_hero, tw_hero_dom, {}, true);
            CHECK_MSG(tw_hrep.ok() && tw_hrep.open_boundary_edges == 0u && tw_hrep.non_manifold_edges == 0u &&
                          tw_hrep.self_intersecting_pairs == 0u,
                      "7.2-R4: HeroLOD thin-wall mesh failed manifold/self-intersection check");

            // Count vertex-connected closed shells on HeroLOD thin_wall_512
            std::vector<std::uint32_t> parent(tw_hero.vertices.size());
            for (std::size_t i = 0; i < parent.size(); ++i)
                parent[i] = static_cast<std::uint32_t>(i);
            auto uf_find = [&](std::uint32_t x) {
                while (parent[x] != x) {
                    parent[x] = parent[parent[x]];
                    x = parent[x];
                }
                return x;
            };
            auto uf_unite = [&](std::uint32_t a, std::uint32_t b) {
                const std::uint32_t ra = uf_find(a), rb = uf_find(b);
                if (ra != rb) parent[rb] = ra;
            };
            for (std::size_t t = 0; t + 2u < tw_hero.indices.size(); t += 3u) {
                uf_unite(tw_hero.indices[t], tw_hero.indices[t + 1u]);
                uf_unite(tw_hero.indices[t + 1u], tw_hero.indices[t + 2u]);
            }
            std::set<std::uint32_t> roots;
            for (const std::uint32_t idx : tw_hero.indices)
                roots.insert(uf_find(idx));
            CHECK_MSG(roots.size() == 2u,
                      "7.2-R4: HeroLOD thin_wall expected 2 disjoint shells, got " + std::to_string(roots.size()));

            // UNI-MESH-003 negative tests: piercing, coplanar overlap & >100k triangles
            const AabbMm neg_dom{Vec3Mm{0, 0, 0}, Vec3Mm{100000, 100000, 100000}};
            auto mkv = [](float x, float y, float z) {
                geometry::SurfaceNetVertex v{};
                v.x = x;
                v.y = y;
                v.z = z;
                return v;
            };
            {
                geometry::SurfaceNetMesh pierce{};
                pierce.vertices = {mkv(2, 2, 2), mkv(4, 2, 2), mkv(3, 4, 2), mkv(3, 3, 1), mkv(3, 3, 3), mkv(5, 3, 2)};
                pierce.indices = {0, 1, 2, 3, 4, 5};
                const auto rp = geometry::verify_mesh_manifold_and_enclosure(pierce, neg_dom, {}, true);
                CHECK(!rp.ok() && rp.self_intersecting_pairs > 0u);
            }
            {
                geometry::SurfaceNetMesh copl{};
                copl.vertices = {mkv(2, 2, 2),    mkv(5, 2, 2),    mkv(3.5f, 5, 2),
                                 mkv(3, 2.5f, 2), mkv(6, 2.5f, 2), mkv(4.5f, 5.5f, 2)};
                copl.indices = {0, 1, 2, 3, 4, 5};
                const auto rc = geometry::verify_mesh_manifold_and_enclosure(copl, neg_dom, {}, true);
                CHECK(!rc.ok() && rc.self_intersecting_pairs > 0u);
            }
            {
                // >100k triangles (105,000 tris across 35,000 separated mini-tetrahedra) + 1 piercing defect at origin
                geometry::SurfaceNetMesh big_mesh{};
                constexpr std::size_t kTets = 35000u;
                big_mesh.vertices.reserve(kTets * 4u + 6u);
                big_mesh.indices.reserve(kTets * 12u + 6u);
                for (std::size_t ti = 0; ti < kTets; ++ti) {
                    const float bx = 10.0f + static_cast<float>(ti % 50u) * 1.2f;
                    const float by = 10.0f + static_cast<float>((ti / 50u) % 50u) * 1.2f;
                    const std::size_t gz_i = ti / 2500u;
                    const float bz = 10.0f + static_cast<float>(gz_i) * 1.2f;
                    const std::uint32_t base = static_cast<std::uint32_t>(big_mesh.vertices.size());
                    big_mesh.vertices.push_back(mkv(bx, by, bz));
                    big_mesh.vertices.push_back(mkv(bx + 0.4f, by, bz));
                    big_mesh.vertices.push_back(mkv(bx, by + 0.4f, bz));
                    big_mesh.vertices.push_back(mkv(bx, by, bz + 0.4f));
                    big_mesh.indices.insert(big_mesh.indices.end(),
                                            {base, base + 2, base + 1, base, base + 1, base + 3, base + 1, base + 2,
                                             base + 3, base + 2, base, base + 3});
                }
                CHECK(big_mesh.indices.size() / 3u > 100'000u);
                const std::uint32_t ib = static_cast<std::uint32_t>(big_mesh.vertices.size());
                big_mesh.vertices.push_back(mkv(2, 2, 2));
                big_mesh.vertices.push_back(mkv(4, 2, 2));
                big_mesh.vertices.push_back(mkv(3, 4, 2));
                big_mesh.vertices.push_back(mkv(3, 3, 1));
                big_mesh.vertices.push_back(mkv(3, 3, 3));
                big_mesh.vertices.push_back(mkv(5, 3, 2));
                big_mesh.indices.insert(big_mesh.indices.end(), {ib, ib + 1, ib + 2, ib + 3, ib + 4, ib + 5});
                const auto rbig = geometry::verify_mesh_manifold_and_enclosure(big_mesh, neg_dom, {}, true);
                CHECK_MSG(!rbig.ok() && rbig.self_intersecting_pairs > 0u,
                          "GATE-2-R1: >100k-tri mesh bypassed UNI-MESH-003 self-intersection check!");
            }
            {
                // 300-voxel axis grid conservative enclosure check (> 256 old cap)
                const AabbMm big_vox_dom{Vec3Mm{0, 0, 0}, Vec3Mm{300LL * 512LL, 300LL * 512LL, 300LL * 512LL}};
                const Vec3Mm vcenter{150LL * 512LL, 150LL * 512LL, 150LL * 512LL};
                auto big_sph = [=](Vec3Mm p) noexcept -> float {
                    const double dx = static_cast<double>(p.x - vcenter.x) * 0.001;
                    const double dy = static_cast<double>(p.y - vcenter.y) * 0.001;
                    const double dz = static_cast<double>(p.z - vcenter.z) * 0.001;
                    return static_cast<float>(6.0 - std::sqrt(dx * dx + dy * dy + dz * dz));
                };
                geometry::MeshVerificationReport r300{};
                geometry::verify_conservative_voxel_enclosure(big_vox_dom, 512LL, big_sph, vcenter, {}, false, r300);
                CHECK_MSG(r300.ok() && r300.flood_fill_agreed && r300.unexpected_leaks == 0u,
                          "7.2-R4: 300-voxel conservative enclosure failed");
            }
        }

        // F. 7.4-R1: A0-A3 cache budgets, portal-BFS LOD1 filtering, 7x7x7 LOD2 shell, eviction order & async ChunkPlan
        {
            const auto b0 = hardware_tier_budget(HardwareTier::A0);
            const auto b1 = hardware_tier_budget(HardwareTier::A1);
            const auto b2 = hardware_tier_budget(HardwareTier::A2);
            const auto b3 = hardware_tier_budget(HardwareTier::A3);
            CHECK(b0.max_cached_chunk_meshes == 48u && b0.max_cached_chunk_plans == 256u);
            CHECK(b1.max_cached_chunk_meshes == 96u && b1.max_cached_chunk_plans == 320u);
            CHECK(b2.max_cached_chunk_meshes == 160u && b2.max_cached_chunk_plans == 512u);
            CHECK(b3.max_cached_chunk_meshes == 256u && b3.max_cached_chunk_plans == 768u);

            world::streaming::StreamDirector sd(32u, 64u);
            sd.begin_frame(1u);
            world::streaming::PrefetchQuery pq{};
            pq.origin_chunk = ChunkCoord3D{0, 0, 0};
            pq.include_megachamber_lod1 = true;
            auto east_only = [](ChunkCoord3D c) -> world::streaming::PortalConnectivityMask {
                return world::streaming::PortalConnectivityMask{
                    false, c.x >= 0 && c.y == 0 && c.z == 0, false, false, false, false};
            };
            (void)sd.prefetch_portal_aware(pq, east_only, true);
            CHECK(sd.state_of({world::streaming::StreamableKind::ChunkMeshLod1, {}, {2, 0, 0}, 1u}) ==
                  world::streaming::StreamState::Queued);
            CHECK(sd.state_of({world::streaming::StreamableKind::ChunkMeshLod1, {}, {-2, 0, 0}, 1u}) ==
                  world::streaming::StreamState::Unrequested);
            CHECK(sd.state_of({world::streaming::StreamableKind::ChunkMeshLod2, {}, {-3, -3, -3}, 2u}) ==
                  world::streaming::StreamState::Queued);
            CHECK(sd.state_of({world::streaming::StreamableKind::ChunkMeshLod2, {}, {3, 3, 3}, 2u}) ==
                  world::streaming::StreamState::Queued);

            // 7.4-R2: With all portals open, BFS must reach all 98 outer 5x5x5 shell slots (incl. L1=5 and L1=6
            // corners)
            world::streaming::StreamDirector sd_all(256u, 256u);
            sd_all.begin_frame(1u);
            auto all_open = [](ChunkCoord3D) -> world::streaming::PortalConnectivityMask {
                return world::streaming::PortalConnectivityMask{true, true, true, true, true, true};
            };
            (void)sd_all.prefetch_portal_aware(pq, all_open, false);
            int queued_r2 = 0;
            for (std::int64_t dz = -2; dz <= 2; ++dz) {
                for (std::int64_t dy = -2; dy <= 2; ++dy) {
                    for (std::int64_t dx = -2; dx <= 2; ++dx) {
                        if (std::max({std::llabs(dx), std::llabs(dy), std::llabs(dz)}) != 2) continue;
                        if (sd_all.state_of({world::streaming::StreamableKind::ChunkMeshLod1, {}, {dx, dy, dz}, 1u}) ==
                            world::streaming::StreamState::Queued) {
                            ++queued_r2;
                        }
                    }
                }
            }
            CHECK_MSG(queued_r2 == 98, "7.4-R2: all-open portal BFS must reach all 98 outer 5x5x5 shell slots (got " +
                                           std::to_string(queued_r2) + "/98)");
            CHECK(sd_all.state_of({world::streaming::StreamableKind::ChunkMeshLod1, {}, {2, 2, 1}, 1u}) ==
                  world::streaming::StreamState::Queued);
            CHECK(sd_all.state_of({world::streaming::StreamableKind::ChunkMeshLod1, {}, {2, 2, 2}, 1u}) ==
                  world::streaming::StreamState::Queued);

            // Strict eviction order: LOD2 -> non-pinned LOD1 -> out-of-cube LOD0 (pinned 3x3x3 LOD0 stays resident)
            world::streaming::StreamDirector sd_ev(3u, 64u);
            sd_ev.begin_frame(1u);
            const world::streaming::StreamItemKey k_pin0{
                world::streaming::StreamableKind::ChunkMeshLod0, {}, {0, 0, 0}, 0u};
            const world::streaming::StreamItemKey k_out0{
                world::streaming::StreamableKind::ChunkMeshLod0, {}, {5, 0, 0}, 0u};
            const world::streaming::StreamItemKey k_unp1{
                world::streaming::StreamableKind::ChunkMeshLod1, {}, {2, 0, 0}, 1u};
            const world::streaming::StreamItemKey k_unp2{
                world::streaming::StreamableKind::ChunkMeshLod2, {}, {3, 0, 0}, 2u};
            sd_ev.mark_resident(k_pin0, 1024u, true);
            sd_ev.mark_resident(k_out0, 1024u, false);
            sd_ev.begin_frame(2u);
            sd_ev.mark_resident(k_unp1, 1024u, false);
            sd_ev.begin_frame(3u);
            sd_ev.mark_resident(k_unp2, 1024u, false);
            const auto ev_seq = sd_ev.evict_to_budget();
            CHECK_MSG(ev_seq.size() == 1u && ev_seq[0] == k_unp2,
                      "7.4-R1: First eviction must pick LOD2 over older unpinned LOD1/LOD0");
            sd_ev.set_budgets(2u, 64u);
            const auto ev_seq2 = sd_ev.evict_to_budget();
            CHECK_MSG(ev_seq2.size() == 1u && ev_seq2[0] == k_unp1,
                      "7.4-R1: Second eviction must pick non-pinned LOD1 over older out-of-cube LOD0");
            CHECK(sd_ev.state_of(k_pin0) == world::streaming::StreamState::Resident);

            // Live A0 (48 meshes) InfiniteWorldStreamer schedules LOD2, never pins r==2 LOD1, & evicts LOD2 -> LOD1
            {
                runtime::InfiniteWorldStreamer a0_st(seed, 1u, b0.max_cached_chunk_meshes, b0.max_cached_chunk_plans);
                float a0x = 16.384f, a0y = 12.4f, a0z = 16.384f;
                a0_st.teleport_to_chunk(0, 0, 0, a0x, a0y, a0z, true);
                CHECK(a0_st.cached_mesh_count() <= 48u);
                render::SceneLightsUbo l_a0{};
                std::vector<render::GpuPresentationVertex> v_a0;
                std::vector<std::uint32_t> i_a0;
                a0_st.build_render_scene(0.1f, a0x, a0y, a0z, 0.0f, 0.0f, 0.0f, 0.0f, v_a0, i_a0, l_a0);
                CHECK_MSG(a0_st.last_lod_stats().lod2_chunks > 0u,
                          "7.4-R3: Expected A0 (48 meshes) to schedule & render LOD2 horizon chunks");
                CHECK_MSG(a0_st.last_lod_stats().hero_lod_verts > 0u && a0_st.resident_hero_lod_vertex_count() > 0u,
                          "7.2-R1: Expected live build_render_scene to emit near-field HeroLOD vertices");
            }

            // Multi-frame async traversal without per-frame flush_streaming():
            // 0 main_thread_plan_stalls, 0 mesh stalls, nearest-rank p99 commit barrier <= 2 ms, Gamma_G prefetch hits
            runtime::InfiniteWorldStreamer async_plan_st(seed, 2u, 48u, 256u);
            async_plan_st.set_cache_budgets(b0.max_cached_chunk_meshes, b0.max_cached_chunk_plans);
            float alx = 16.384f, aly = 12.4f, alz = 16.384f;
            async_plan_st.teleport_to_chunk(0, 0, 0, alx, aly, alz, true);
            std::vector<std::uint64_t> cb_samples;
            cb_samples.reserve(100u);
            for (int f = 0; f < 100; ++f) {
                alx += 0.65f;
                (void)async_plan_st.update_player(alx, aly, alz, 8.0f, 0.0f, 0.0f, false);
                cb_samples.push_back(async_plan_st.last_commit_barrier_us());
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            async_plan_st.flush_streaming();
            std::sort(cb_samples.begin(), cb_samples.end());
            const std::size_t p99_idx = std::min(cb_samples.size() - 1u, ((99u * cb_samples.size() + 99u) / 100u) - 1u);
            const std::uint64_t p99_cb_us = cb_samples[p99_idx];
            CHECK_MSG(async_plan_st.main_thread_plan_stalls() == 0u && async_plan_st.main_thread_mesh_stalls() == 0u,
                      "7.4-R6: Async streaming stalled on main thread! plan_stalls=" +
                          std::to_string(async_plan_st.main_thread_plan_stalls()) +
                          " mesh_stalls=" + std::to_string(async_plan_st.main_thread_mesh_stalls()));
            CHECK_MSG(p99_cb_us <= 2000u, "7.4-R6: Async commit barrier p99=" + std::to_string(p99_cb_us) +
                                              " max=" + std::to_string(async_plan_st.max_commit_barrier_us()));
            // 7.4-R6: prefetch_gamma_g_hits() increments only when a cached Gamma_G edge actually intersects the
            // queried chunk (not on an empty region_net_cache_ lookup). Verify the counter stays 0 along the non-edge
            // origin walk, then jumps > 0 at the exact midpoint chunk of Region(0,0,0)'s first Gamma_G edge (testing
            // Liang-Barsky traversal on a chunk holding neither endpoint).
            const std::uint64_t hits_origin = async_plan_st.prefetch_gamma_g_hits();
            CHECK_MSG(hits_origin == 0u,
                      "7.4-R6: non-intersecting origin walk must not inflate prefetch_gamma_g_hits (got " +
                          std::to_string(hits_origin) + ")");
            const auto p_reg0 = async_plan_st.ensure_plan(0, 0, 0);
            const std::uint32_t reg0_prof =
                (p_reg0 && p_reg0->region_profile_id != 0u) ? p_reg0->region_profile_id : 2u;
            const auto rn0 =
                async_plan_st.ensure_region_network(generation::speleogenesis::RegionCoord{0, 0, 0}, reg0_prof);
            CHECK(rn0 != nullptr);
            if (rn0) {
                const auto gg0 = generation::speleogenesis::extract_geometric_graph_gamma_g(*rn0);
                CHECK(!gg0.edges.empty());
                if (!gg0.edges.empty()) {
                    const auto [ea, eb] = gg0.edges[0];
                    const Vec3Mm pa = rn0->nodes[ea].region_local_mm;
                    const Vec3Mm pb = rn0->nodes[eb].region_local_mm;
                    const ChunkCoord3D ca{pa.x / kChunkExtentMm, pa.y / kChunkExtentMm, pa.z / kChunkExtentMm};
                    const ChunkCoord3D cb{pb.x / kChunkExtentMm, pb.y / kChunkExtentMm, pb.z / kChunkExtentMm};
                    const ChunkCoord3D mid_c{((pa.x + pb.x) / 2LL) / kChunkExtentMm,
                                             ((pa.y + pb.y) / 2LL) / kChunkExtentMm,
                                             ((pa.z + pb.z) / 2LL) / kChunkExtentMm};
                    CHECK(!(mid_c == ca) && !(mid_c == cb));
                    float gx = 16.384f, gy = 16.384f, gz = 16.384f;
                    async_plan_st.teleport_to_chunk(mid_c.x, mid_c.y, mid_c.z, gx, gy, gz, false);
                    (void)async_plan_st.update_player(gx, gy, gz, 8.0f, 0.0f, 0.0f, false);
                    async_plan_st.flush_streaming();
                    CHECK_MSG(
                        async_plan_st.prefetch_gamma_g_hits() > hits_origin,
                        "7.4-R6: expected prefetch portal_fn to record a Gamma_G hit on traversing midpoint chunk "
                        "(" +
                            std::to_string(mid_c.x) + "," + std::to_string(mid_c.y) + "," + std::to_string(mid_c.z) +
                            ") prof=" + std::to_string(reg0_prof));
                }
            }
        }

        // G. 7.4-R8 & 7.4-R9: 3x3x3 ChunkPlan SDF constants, 9 archetypes, TalusCollapse & IceCave/8-class speleothems
        {
            // Unit check of eval_plans_mm_d background -16384 mm, smax (1250/1150/850 mm), +3.2 m halo, [-2400,+3200]
            {
                std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> empty_nb{};
                const double bg_mm = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                    streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'384, 16'384, 16'384}, empty_nb);
                CHECK_MSG(std::fabs(bg_mm - (-16384.0)) < 1e-6,
                          "7.4-R8: Expected empty plans background -16384 mm, got " + std::to_string(bg_mm));

                auto nb0 = empty_nb;
                auto p_halo = std::make_shared<runtime::ChunkPlan>();
                p_halo->coord = ChunkCoord3D{1, 0, 0};
                p_halo->expanded_bounds_mm = AabbMm{Vec3Mm{-4000, -4000, -4000}, Vec3Mm{36768, 36768, 36768}};
                p_halo->hub_lx = 26.0f;
                p_halo->hub_ly = 16.0f;
                p_halo->hub_lz = 16.0f;
                p_halo->hub_rx = 2.0f;
                p_halo->hub_ry = 2.0f;
                p_halo->hub_rz = 2.0f;
                p_halo->floor_ly = 14.0f;
                runtime::SdfCapsule3f cap{};
                cap.ax = 3.2f;
                cap.ay = 16.0f;
                cap.az = 16.0f;
                cap.bx = -3.2f;
                cap.by = 16.0f;
                cap.bz = 16.0f;
                cap.ra = 3.0f;
                cap.rb = 3.0f;
                cap.bounds = runtime::Aabb3f{-6.5f, 12.5f, 12.5f, 6.5f, 19.5f, 19.5f};
                p_halo->horiz_capsules.push_back(cap);
                runtime::SdfCapsule3f sh{};
                sh.ax = 16.0f;
                sh.ay = 0.0f;
                sh.az = 16.0f;
                sh.bx = 16.0f;
                sh.by = 32.768f;
                sh.bz = 16.0f;
                sh.ra = 3.0f;
                sh.rb = 3.0f;
                sh.bounds = runtime::Aabb3f{12.5f, -3.5f, 12.5f, 19.5f, 36.5f, 19.5f};
                p_halo->vertical_shafts.push_back(sh);
                nb0[14] = p_halo;
                // Sample inside +3.2m horizontal halo inside chunk (0,0,0) at x=31.0m -> -1.768m into chunk (0,0,0)
                const double d_halo_mm = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                    streamer.world_key(), streamer.macro_shift(), Vec3Mm{31'000, 16'000, 16'000}, nb0);
                CHECK_MSG(d_halo_mm > 0.0, "7.4-R8: Expected +3.2m neighbor halo capsule to carve into chunk (0,0,0)");
                // Outside [-2400, +3200] mm early-out -> zero relief variance relative to pure analytic background/void
                const double d_far_solid = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                    streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'384, 2'000, 16'384}, nb0);
                CHECK_MSG(std::fabs(d_far_solid - (-16384.0)) < 1e-6,
                          "7.4-R8: Expected early-out < -2400 mm to bypass relief");

                // Exact §7.4 #3 smax constants (1250 mm chamber, 1150 mm capsule, 850 mm shaft) + >+3200 mm early-out
                auto make_sph_plan = [](ChunkCoord3D c, float rx, float fl) {
                    auto p = std::make_shared<runtime::ChunkPlan>();
                    p->coord = c;
                    p->expanded_bounds_mm = AabbMm{Vec3Mm{-40000, -40000, -40000}, Vec3Mm{72768, 72768, 72768}};
                    p->hub_lx = 16.0f;
                    p->hub_ly = 16.0f;
                    p->hub_lz = 16.0f;
                    p->hub_rx = rx;
                    p->hub_ry = rx;
                    p->hub_rz = rx;
                    p->floor_ly = fl;
                    return p;
                };
                {
                    auto nb_ch = empty_nb;
                    nb_ch[13] = make_sph_plan(ChunkCoord3D{0, 0, 0}, 3.4f, 0.0f);
                    auto p2 = make_sph_plan(ChunkCoord3D{1, 0, 0}, 3.4f, 0.0f);
                    p2->hub_lx = -16.768f; // aligns identical center at (16, 16, 16) in chunk (0,0,0) -> +3.4m
                    nb_ch[14] = p2;
                    const double mm_ch = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                        streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'000, 16'000, 16'000}, nb_ch);
                    // smax(3.4, 3.4, 1.25) * 1000 = (3.4 + 0.25 * 1.25) * 1000 = 3712.5 mm (> +3200 early-out ->
                    // exact!)
                    CHECK_MSG(std::fabs(mm_ch - 3712.5) < 2.0,
                              "7.4-R8: Chamber smax(1250 mm) mismatch: " + std::to_string(mm_ch));
                }
                {
                    auto nb_cap = empty_nb;
                    auto p = make_sph_plan(ChunkCoord3D{0, 0, 0}, 3.4f, 0.0f);
                    runtime::SdfCapsule3f cp{};
                    cp.ax = 16.0f;
                    cp.ay = 16.0f;
                    cp.az = 16.0f;
                    cp.bx = 16.0f;
                    cp.by = 16.0f;
                    cp.bz = 16.0f;
                    cp.ra = 3.4f;
                    cp.rb = 3.4f;
                    cp.bounds = runtime::Aabb3f{12.0f, 12.0f, 12.0f, 20.0f, 20.0f, 20.0f};
                    p->horiz_capsules.push_back(cp);
                    nb_cap[13] = p;
                    const double mm_cap = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                        streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'000, 16'000, 16'000}, nb_cap);
                    // smax(3.4, 3.4, 1.15) * 1000 = (3.4 + 0.25 * 1.15) * 1000 = 3687.5 mm
                    CHECK_MSG(std::fabs(mm_cap - 3687.5) < 2.0,
                              "7.4-R8: Horizontal capsule smax(1150 mm) mismatch: " + std::to_string(mm_cap));
                }
                {
                    auto nb_sh = empty_nb;
                    auto p = make_sph_plan(ChunkCoord3D{0, 0, 0}, 3.4f, 10.0f);
                    runtime::SdfCapsule3f vs{};
                    vs.ax = 16.0f;
                    vs.ay = 0.0f;
                    vs.az = 16.0f;
                    vs.bx = 16.0f;
                    vs.by = 20.0f;
                    vs.bz = 16.0f;
                    vs.ra = 3.4f;
                    vs.rb = 3.4f;
                    vs.bounds = runtime::Aabb3f{12.0f, -4.0f, 12.0f, 20.0f, 24.0f, 20.0f};
                    p->vertical_shafts.push_back(vs);
                    nb_sh[13] = p;
                    const double mm_sh = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                        streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'000, 16'000, 16'000}, nb_sh);
                    // smax(3.4, 3.4, 0.85) * 1000 = (3.4 + 0.25 * 0.85) * 1000 = 3612.5 mm
                    CHECK_MSG(std::fabs(mm_sh - 3612.5) < 2.0,
                              "7.4-R8: Vertical shaft smax(850 mm) mismatch: " + std::to_string(mm_sh));
                    // Below chamber floor (y = 5.0 < floor_ly = 10.0), shaft still punches open void (> 0)
                    const double mm_below = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(
                        streamer.world_key(), streamer.macro_shift(), Vec3Mm{16'000, 5'000, 16'000}, nb_sh);
                    CHECK_MSG(mm_below > 0.0,
                              "7.4-R8: Vertical shaft must punch void below floor_ly, got " + std::to_string(mm_below));
                }
            }

            constexpr std::array<ChunkCoord3D, 9> kFixedArchetypeChunks = {{
                {0, -1, 0},
                {0, -1, 1},
                {-1, 0, 0},
                {0, -3, 1},
                {-1, 0, -1},
                {0, -12, 0},
                {0, 0, 0},
                {0, -26, 0},
                {0, -3, 0},
            }};
            std::uint16_t arch_mask = 0u;
            for (std::size_t ai = 0u; ai < kFixedArchetypeChunks.size(); ++ai) {
                const auto& ac = kFixedArchetypeChunks[ai];
                const auto pl = streamer.ensure_plan(ac.x, ac.y, ac.z);
                CHECK(pl && static_cast<std::size_t>(pl->archetype) == ai);
                if (pl) arch_mask |= static_cast<std::uint16_t>(1u << static_cast<std::uint8_t>(pl->archetype));
            }
            constexpr ChunkCoord3D speleo_c{0, 0, 0};
            constexpr ChunkCoord3D talus_c{0, -12, 0};
            const auto spl0 = streamer.ensure_plan(speleo_c.x, speleo_c.y, speleo_c.z);
            const auto tpl0 = streamer.ensure_plan(talus_c.x, talus_c.y, talus_c.z);
            const bool found_speleo = (spl0 && !spl0->solid_speleothems.empty());
            const bool found_talus = (tpl0 && tpl0->geological_talus_count > 0u);
            CHECK_MSG(arch_mask == 0x1FFu,
                      "7.4-R7: Expected all 9 causal ChunkArchetypes, mask=" + std::to_string(arch_mask));
            CHECK_MSG(found_speleo, "7.4-R9: Expected causal chunk with solid_speleothems");
            CHECK_MSG(found_talus, "7.4-R9: Expected causal CaveProcess::TalusCollapse chunk with geological talus");
            if (found_talus) {
                const auto tpl = streamer.ensure_plan(talus_c.x, talus_c.y, talus_c.z);
                const auto& tm = tpl->solid_speleothems.back();
                const Vec3Mm tmid{talus_c.x * kChunkExtentMm +
                                      static_cast<std::int64_t>(std::llround(0.5 * (tm.ax + tm.bx) * 1000.0)),
                                  talus_c.y * kChunkExtentMm +
                                      static_cast<std::int64_t>(std::llround(0.5 * (tm.ay + tm.by) * 1000.0)),
                                  talus_c.z * kChunkExtentMm +
                                      static_cast<std::int64_t>(std::llround(0.5 * (tm.az + tm.bz) * 1000.0))};
                CHECK(streamer.eval_world_sdf_global_mm(tmid) < 0.0f);
            }
            // Unconditional pinned IceCave speleothem SDF union & mat_id==12 check (7.4-R9)
            {
                const Seed128 s03_seed = seed128_from_u64(21003ull, 0ull);
                runtime::InfiniteWorldStreamer ice_st(s03_seed, 1u, 16u, 320u);
                ice_st.shift_macro(-12, 0, 0, false);
                const auto ipl = ice_st.ensure_plan(-4, 0, -4);
                CHECK_MSG(ipl && !ipl->solid_speleothems.empty(),
                          "7.4-R9: Expected pinned IceCave chunk (-12,0,0)/(-4,0,-4) with solid_speleothems");
                if (ipl && !ipl->solid_speleothems.empty()) {
                    bool has_ice_mat_sp = false;
                    Vec3Mm ice_sp_mid{};
                    for (const auto& sp : ipl->solid_speleothems) {
                        if (sp.mat_id == 12u) {
                            if (!has_ice_mat_sp) {
                                ice_sp_mid =
                                    Vec3Mm{ipl->coord.x * kChunkExtentMm +
                                               static_cast<std::int64_t>(std::llround(0.5 * (sp.ax + sp.bx) * 1000.0)),
                                           ipl->coord.y * kChunkExtentMm +
                                               static_cast<std::int64_t>(std::llround(0.5 * (sp.ay + sp.by) * 1000.0)),
                                           ipl->coord.z * kChunkExtentMm +
                                               static_cast<std::int64_t>(std::llround(0.5 * (sp.az + sp.bz) * 1000.0))};
                            }
                            has_ice_mat_sp = true;
                        }
                    }
                    CHECK_MSG(has_ice_mat_sp, "7.4-R9: IceCave speleothems must preserve mat_id==12");
                    if (has_ice_mat_sp) {
                        CHECK_MSG(ice_st.eval_world_sdf_global_mm(ice_sp_mid) < 0.0f,
                                  "7.4-R9: IceCave speleothem midpoint must evaluate solid (D < 0)");
                    }
                }
            }
            if (found_speleo) {
                const auto spl = streamer.ensure_plan(speleo_c.x, speleo_c.y, speleo_c.z);
                const auto& sp0 = spl->solid_speleothems.front();
                const Vec3Mm mid_mm{speleo_c.x * kChunkExtentMm +
                                        static_cast<std::int64_t>(std::llround(0.5 * (sp0.ax + sp0.bx) * 1000.0)),
                                    speleo_c.y * kChunkExtentMm +
                                        static_cast<std::int64_t>(std::llround(0.5 * (sp0.ay + sp0.by) * 1000.0)),
                                    speleo_c.z * kChunkExtentMm +
                                        static_cast<std::int64_t>(std::llround(0.5 * (sp0.az + sp0.bz) * 1000.0))};
                const float d_mid = streamer.eval_world_sdf_global_mm(mid_mm);
                CHECK_MSG(d_mid < 0.0f,
                          "7.4-R2: Solid speleothem interior SDF must be solid (<0), got " + std::to_string(d_mid));
            }

            // Pre-relief edit composition: carved sphere wall in deep solid rock must exhibit relief variation
            runtime::InfiniteWorldStreamer edit_st(seed, 1u, 16u, 320u);
            const Vec3Mm carve_loc{2000, 3000, 2000};
            geometry::SdfEditDelta ce{};
            ce.kind = geometry::SdfEditKind::CarveSphere;
            ce.local_center_mm = carve_loc;
            ce.radius_mm = 1800;
            edit_st.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, ce);
            float min_shell = 1e9f, max_shell = -1e9f;
            const std::array<Vec3Mm, 6> dirs = {
                {{1800, 0, 0}, {-1800, 0, 0}, {0, 1800, 0}, {0, -1800, 0}, {0, 0, 1800}, {0, 0, -1800}}};
            for (const auto& d : dirs) {
                const float ds =
                    edit_st.eval_world_sdf_global_mm(Vec3Mm{carve_loc.x + d.x, carve_loc.y + d.y, carve_loc.z + d.z});
                min_shell = std::min(min_shell, ds);
                max_shell = std::max(max_shell, ds);
            }
            CHECK_MSG(max_shell - min_shell > 0.02f, "7.4-R2: Carved wall showed zero rock relief variance: diff=" +
                                                         std::to_string(max_shell - min_shell));

            // Deferred vs eager neighbor speleothem population parity & conservative speleothem_bounds_mm invariant
            {
                const Seed128 s_def = seed128_from_u64(42ull, 0ull);
                runtime::InfiniteWorldStreamer st_def(s_def, 0u);
                const auto m_def = st_def.build_chunk_mesh(0, 0, 0, 0u);
                runtime::InfiniteWorldStreamer st_eag(s_def, 0u);
                for (std::int64_t dz = -1; dz <= 1; ++dz) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        for (std::int64_t dx = -1; dx <= 1; ++dx) {
                            (void)st_eag.ensure_plan(dx, dy, dz);
                        }
                    }
                }
                const auto m_eag = st_eag.build_chunk_mesh(0, 0, 0, 0u);
                CHECK_MSG(runtime::hash_chunk_mesh_entry(m_def) == runtime::hash_chunk_mesh_entry(m_eag),
                          "Lazy neighbor speleothem population altered build_chunk_mesh(0,0,0,0) hash!");
                std::size_t upgrade_mismatches = 0u;
                std::size_t bounds_escapes = 0u;
                std::size_t speleo_checked = 0u;
                for (std::int64_t dz = -1; dz <= 1; ++dz) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        for (std::int64_t dx = -1; dx <= 1; ++dx) {
                            const auto pu = st_def.ensure_plan(dx, dy, dz);
                            const auto pe = st_eag.ensure_plan(dx, dy, dz);
                            if (!pu || !pe || !pu->speleothems_ready || !pe->speleothems_ready ||
                                pu->solid_speleothems.size() != pe->solid_speleothems.size() ||
                                pu->speleothems.size() != pe->speleothems.size() ||
                                pu->geological_talus_count != pe->geological_talus_count) {
                                ++upgrade_mismatches;
                            }
                            if (pe) {
                                for (const auto& sp : pe->solid_speleothems) {
                                    ++speleo_checked;
                                    const AabbMm sg = runtime::detail::ChunkEvalAccelerator::local_aabb_to_global_mm(
                                        pe->coord, sp.bounds);
                                    if (!pe->speleothem_bounds_mm.contains(sg.min) ||
                                        !pe->speleothem_bounds_mm.contains(sg.max)) {
                                        ++bounds_escapes;
                                    }
                                }
                            }
                        }
                    }
                }
                for (std::uint64_t sv : {108ull, 777ull, 2026ull, 99999ull}) {
                    runtime::InfiniteWorldStreamer st_k(seed128_from_u64(sv, 0ull), 0u);
                    for (const ChunkCoord3D kc :
                         {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{-1, 0, 0}, ChunkCoord3D{0, -1, 0},
                          ChunkCoord3D{0, -2, 0}, ChunkCoord3D{1, -1, -1}, ChunkCoord3D{-1, -1, -1}}) {
                        const auto pk = st_k.ensure_plan(kc.x, kc.y, kc.z);
                        if (!pk) continue;
                        for (const auto& sp : pk->solid_speleothems) {
                            ++speleo_checked;
                            const AabbMm sg =
                                runtime::detail::ChunkEvalAccelerator::local_aabb_to_global_mm(pk->coord, sp.bounds);
                            if (!pk->speleothem_bounds_mm.contains(sg.min) ||
                                !pk->speleothem_bounds_mm.contains(sg.max)) {
                                ++bounds_escapes;
                            }
                        }
                    }
                }
                CHECK_MSG(upgrade_mismatches == 0u, "Deferred->eager ChunkPlan speleothem upgrade mismatch count=" +
                                                        std::to_string(upgrade_mismatches));
                CHECK_MSG(speleo_checked > 0u && bounds_escapes == 0u,
                          "ChunkPlan::solid_speleothems escaped speleothem_bounds_mm: checked=" +
                              std::to_string(speleo_checked) + " escapes=" + std::to_string(bounds_escapes));
            }

            // 7.4-R9: DepositTalus Dcal edit unites solid (< 0) inside carved void (> 0)
            CHECK(edit_st.eval_world_sdf_global_mm(carve_loc) > 0.5f);
            geometry::SdfEditDelta te{};
            te.kind = geometry::SdfEditKind::DepositTalus;
            te.local_center_mm = carve_loc;
            te.radius_mm = 1100;
            edit_st.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, te);
            CHECK_MSG(edit_st.eval_world_sdf_global_mm(carve_loc) < 0.0f,
                      "7.4-R9: Expected DepositTalus Dcal edit to solidify carved void");
        }
    }

    // 1.2-R1c / 1.2-R2b / 1.2-R3c / 1.2-R4a: Camera yaw=0 basis, extracted SurfaceNetVertex outward normals,
    // smax(a,b,k) == -smin(-a,-b,k) duality, and kSdfBackgroundSolidMm == -16,384 mm pinning.
    {
        // 1.2-R1c: At yaw=0, pitch=0, forward = (0, 0, -1), right = (+1, 0, 0)
        const float fwd_x = runtime::detail::det_sin_f(0.0f) * runtime::detail::det_cos_f(0.0f);
        const float fwd_y = runtime::detail::det_sin_f(0.0f);
        const float fwd_z = -runtime::detail::det_cos_f(0.0f) * runtime::detail::det_cos_f(0.0f);
        const float right_x = runtime::detail::det_cos_f(0.0f);
        const float right_z = runtime::detail::det_sin_f(0.0f);
        CHECK(std::fabs(fwd_x) < 1e-5f && std::fabs(fwd_y) < 1e-5f && std::fabs(fwd_z + 1.0f) < 1e-5f);
        CHECK(std::fabs(right_x - 1.0f) < 1e-5f && std::fabs(right_z) < 1e-5f);

        // 1.2-R2b: Extracted SurfaceNetVertex normals point from solid (D < 0) into void (D > 0)
        auto solid_sph = [](Vec3Mm p) -> float {
            const float dx = static_cast<float>(p.x - 16'384LL) * 0.001f;
            const float dy = static_cast<float>(p.y - 16'384LL) * 0.001f;
            const float dz = static_cast<float>(p.z - 16'384LL) * 0.001f;
            return std::sqrt(dx * dx + dy * dy + dz * dz) - 6.0f; // D < 0 inside, D > 0 outside
        };
        auto void_sph = [](Vec3Mm p) -> float {
            const float dx = static_cast<float>(p.x - 16'384LL) * 0.001f;
            const float dy = static_cast<float>(p.y - 16'384LL) * 0.001f;
            const float dz = static_cast<float>(p.z - 16'384LL) * 0.001f;
            return 6.0f - std::sqrt(dx * dx + dy * dy + dz * dz); // D > 0 inside, D < 0 outside
        };
        auto floor_pl = [](Vec3Mm p) -> float { return static_cast<float>(p.y - 16'384LL) * 0.001f; };
        const auto m_sol = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, solid_sph);
        const auto m_vid = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, void_sph);
        const auto m_flr = geometry::extract_chunk_surface(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, 0u, floor_pl);
        bool sol_n_ok = !m_sol.vertices.empty();
        for (const auto& v : m_sol.vertices) {
            const float rx = v.x - 16.384f, ry = v.y - 16.384f, rz = v.z - 16.384f;
            const float rl = std::sqrt(rx * rx + ry * ry + rz * rz);
            if (rl > 0.1f && (v.nx * rx + v.ny * ry + v.nz * rz) / rl <= 0.85f) sol_n_ok = false;
        }
        bool vid_n_ok = !m_vid.vertices.empty();
        for (const auto& v : m_vid.vertices) {
            const float rx = 16.384f - v.x, ry = 16.384f - v.y, rz = 16.384f - v.z;
            const float rl = std::sqrt(rx * rx + ry * ry + rz * rz);
            if (rl > 0.1f && (v.nx * rx + v.ny * ry + v.nz * rz) / rl <= 0.85f) vid_n_ok = false;
        }
        bool flr_n_ok = !m_flr.vertices.empty();
        for (const auto& v : m_flr.vertices) {
            if (v.ny <= 0.99f) flr_n_ok = false;
        }
        CHECK_MSG(sol_n_ok && vid_n_ok && flr_n_ok, "1.2-R2b: SurfaceNetVertex normal must point into D > 0 void");

        // 1.2-R3c: smax(a, b, k) == -smin(-a, -b, k) across scalar helper and SdfGraph nodes
        constexpr std::array<std::array<std::int64_t, 3>, 6> kPairs = {{
            {0, 0, 1000},
            {200, -100, 1000},
            {-500, -300, 800},
            {3000, -3000, 500},
            {120, 120, 0},
            {-2000, 1500, 4000},
        }};
        bool smax_dual_ok = (geometry::smooth_max_mm(0, 0, 1000) == 250LL);
        for (const auto& t : kPairs) {
            const std::int64_t a = t[0], b = t[1], k = t[2];
            if (geometry::smooth_max_mm(a, b, k) != -geometry::smooth_min_mm(-a, -b, k)) smax_dual_ok = false;
        }
        geometry::SdfGraph g_sm;
        const auto sp_a = g_sm.add_sphere(Vec3Mm{0, 0, 0}, 2000);
        const auto sp_b = g_sm.add_sphere(Vec3Mm{1000, 0, 0}, 2000);
        const auto op_smax = g_sm.add_smooth_max(sp_a, sp_b, 1000);
        const auto op_smin = g_sm.add_smooth_min(sp_a, sp_b, 1000);
        const std::int64_t da = g_sm.evaluate_mm(sp_a, Vec3Mm{500, 0, 0});
        const std::int64_t db = g_sm.evaluate_mm(sp_b, Vec3Mm{500, 0, 0});
        // SdfGraph evaluates void volumes internally with D_int = -D_world and negates in evaluate_mm,
        // so add_smooth_min computes smooth void carve smax(da, db, k) = -smin(-da, -db, k) and
        // add_smooth_max computes smooth void intersect smin(da, db, k) in external solid-negative coordinates.
        CHECK(smax_dual_ok);
        CHECK(g_sm.evaluate_mm(op_smin, Vec3Mm{500, 0, 0}) == geometry::smooth_max_mm(da, db, 1000));
        CHECK(g_sm.evaluate_mm(op_smax, Vec3Mm{500, 0, 0}) == geometry::smooth_min_mm(da, db, 1000));

        // 1.2-R4a: Solid bedrock background field initialized to D_bg = -16,384 mm
        static_assert(geometry::kSdfBackgroundSolidMm == -16'384LL);
        const WorldKey bg_wk = derive_world_key(seed);
        const std::array<std::shared_ptr<const runtime::ChunkPlan>, 27> null_nb{};
        bool bg_ok = true;
        for (const Vec3Mm bp : {Vec3Mm{0, 0, 0}, Vec3Mm{16'384, -32'768, 16'384}, Vec3Mm{-100'000, 50'000, 200'000}}) {
            const double d = runtime::detail::ChunkEvalAccelerator::eval_plans_mm_d(bg_wk, MacroCoord{}, bp, null_nb);
            if (d != -16384.0) bg_ok = false;
        }
        CHECK_MSG(bg_ok, "1.2-R4a: empty-plan eval_plans_mm_d must equal -16384.0 mm");
        const geometry::SdfGraph empty_bg_g;
        CHECK_MSG(empty_bg_g.evaluate_mm(geometry::SdfGraph::kInvalidNode, Vec3Mm{0, 0, 0}) ==
                          geometry::kSdfBackgroundSolidMm &&
                      empty_bg_g.evaluate_mm(0u, Vec3Mm{16'384, -32'768, 16'384}) == geometry::kSdfBackgroundSolidMm,
                  "1.2-R4a: empty/invalid-root SdfGraph::evaluate_mm must equal kSdfBackgroundSolidMm (-16384 mm)");
    }

    // 3.32 Gameplay Regressions (v3.2.2): Safe Spawn Clearance, ActiveArc/Walk-In/Turn Melee, Direct LOS,
    //      Prompt-to-Melee Parity & Walker Grounding
    {
        // (a) Safe spawn clearance across BOTH default seeds on fixed showcase/start chunks.
        auto local_f_to_mm = [](ChunkCoord3D c, float lx, float ly, float lz) -> Vec3Mm {
            return Vec3Mm{
                c.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lx) * 1000.0)),
                c.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(ly) * 1000.0)),
                c.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(static_cast<double>(lz) * 1000.0))};
        };
        const std::array<Seed128, 2> kDefaultSeeds = {{
            seed128_from_u64(0x1517E5C0ull, 42ull),
            seed128_from_u64(0x1517E2026ull, 42ull),
        }};
        static constexpr std::array<ChunkCoord3D, 5> kSpawnChunks = {{
            ChunkCoord3D{0, 0, 0},
            ChunkCoord3D{-1, 0, 0},
            ChunkCoord3D{0, -1, 0},
            ChunkCoord3D{1, 0, 0},
            ChunkCoord3D{0, 0, -1},
        }};
        for (std::size_t si = 0; si < kDefaultSeeds.size(); ++si) {
            runtime::InfiniteWorldStreamer st_sp(kDefaultSeeds[si], 1u, 16u, 320u);
            for (const auto& cc : kSpawnChunks) {
                float slx = 16.384f, sly = 12.32f, slz = 16.384f;
                const bool sync_fill = (si == 0u && cc == ChunkCoord3D{-1, 0, 0});
                st_sp.teleport_to_chunk(cc.x, cc.y, cc.z, slx, sly, slz, sync_fill);
                if (!sync_fill) st_sp.flush_streaming();
                const float feet_y = sly - 1.68f;
                const auto cp = st_sp.ensure_plan(cc.x, cc.y, cc.z);
                CHECK_MSG(cp != nullptr, "3.32a: missing ChunkPlan after teleport");
                const std::int64_t d_low = st_sp.eval_collision_sdf_mm(local_f_to_mm(cc, slx, feet_y + 0.35f, slz));
                const std::int64_t d_mid = st_sp.eval_collision_sdf_mm(local_f_to_mm(cc, slx, feet_y + 0.90f, slz));
                const std::int64_t d_chest = st_sp.eval_collision_sdf_mm(local_f_to_mm(cc, slx, feet_y + 1.45f, slz));
                const std::int64_t d_head = st_sp.eval_collision_sdf_mm(local_f_to_mm(cc, slx, feet_y + 1.72f, slz));
                const std::int64_t d_sup = st_sp.eval_collision_sdf_mm(local_f_to_mm(cc, slx, feet_y - 0.12f, slz));
                const float eff_wy = (cp && cp->has_water) ? st_sp.effective_chunk_water_ly(*cp) : -10000.0f;
                const bool submerged = cp && cp->has_water && (feet_y < eff_wy - 0.05f);
                const std::string tag = "seed_idx=" + std::to_string(si) + " chunk=(" + std::to_string(cc.x) + "," +
                                        std::to_string(cc.y) + "," + std::to_string(cc.z) + ") pos=(" +
                                        std::to_string(slx) + "," + std::to_string(feet_y) + "," + std::to_string(slz) +
                                        ") water=" + std::to_string(eff_wy);
                CHECK_MSG(d_low >= 280LL && d_mid >= 280LL && d_chest >= 280LL && d_head >= 280LL,
                          "3.32a: Spawn clipped into solid object (" + tag + "): d_low=" + std::to_string(d_low) +
                              " d_mid=" + std::to_string(d_mid) + " d_chest=" + std::to_string(d_chest) +
                              " d_head=" + std::to_string(d_head));
                if (!submerged) {
                    CHECK_MSG(d_sup <= 50LL,
                              "3.32a: Dry spawn lacks floor support (" + tag + "): d_sup=" + std::to_string(d_sup));
                }
            }
        }
        // Obstructed-hub spawn clearance: block all 13 kTeleportOffsets (+-4.2 m) with solid PlaceMasonry so
        // pre-PR-#83 teleport_to_chunk falls through into solid rock without grid fallback or air->solid scan.
        {
            constexpr ChunkCoord3D c_obs{0, 0, 0};
            runtime::InfiniteWorldStreamer st_obs(kDefaultSeeds[0], 1u, 16u, 320u);
            const auto p_obs = st_obs.ensure_plan(c_obs.x, c_obs.y, c_obs.z);
            CHECK_MSG(p_obs != nullptr, "3.32a: missing ChunkPlan for obstructed-hub check");
            if (p_obs != nullptr) {
                geometry::SdfEditDelta hub_blk{};
                hub_blk.kind = geometry::SdfEditKind::PlaceMasonry;
                hub_blk.local_center_mm = local_f_to_mm(c_obs, p_obs->hub_lx, p_obs->floor_ly + 1.70f, p_obs->hub_lz);
                hub_blk.half_extents_mm = Vec3Mm{4'800LL, 1'900LL, 4'800LL};
                hub_blk.mat_id = 1u;
                hub_blk.tick = 100LL * kTicksPerMillisecond;
                st_obs.apply_chunk_edit(c_obs, hub_blk);
                const std::int64_t d_hub = st_obs.eval_collision_sdf_mm(
                    local_f_to_mm(c_obs, p_obs->hub_lx, p_obs->floor_ly + 0.90f, p_obs->hub_lz));
                CHECK_MSG(d_hub <= -200LL,
                          "3.32a: Expected obstructed hub masonry block, got d_hub=" + std::to_string(d_hub));
                float slx = 16.384f, sly = 12.32f, slz = 16.384f;
                st_obs.teleport_to_chunk(c_obs.x, c_obs.y, c_obs.z, slx, sly, slz, false);
                st_obs.flush_streaming();
                const float feet_y = sly - 1.68f;
                const std::int64_t d_low = st_obs.eval_collision_sdf_mm(local_f_to_mm(c_obs, slx, feet_y + 0.35f, slz));
                const std::int64_t d_mid = st_obs.eval_collision_sdf_mm(local_f_to_mm(c_obs, slx, feet_y + 0.90f, slz));
                const std::int64_t d_chest =
                    st_obs.eval_collision_sdf_mm(local_f_to_mm(c_obs, slx, feet_y + 1.45f, slz));
                const std::int64_t d_head =
                    st_obs.eval_collision_sdf_mm(local_f_to_mm(c_obs, slx, feet_y + 1.72f, slz));
                const std::int64_t d_sup = st_obs.eval_collision_sdf_mm(local_f_to_mm(c_obs, slx, feet_y - 0.12f, slz));
                CHECK_MSG(d_low >= 280LL && d_mid >= 280LL && d_chest >= 280LL && d_head >= 280LL,
                          "3.32a: Obstructed-hub spawn clipped into solid object: d_low=" + std::to_string(d_low) +
                              " d_mid=" + std::to_string(d_mid) + " d_chest=" + std::to_string(d_chest) +
                              " d_head=" + std::to_string(d_head));
                CHECK_MSG(d_sup <= 50LL,
                          "3.32a: Obstructed-hub spawn lacks floor support: d_sup=" + std::to_string(d_sup));
            }
        }

        // Helper: load fixed chunk {-1,0,0} with Abyssal Rock-Lurker spider for melee tests (b)-(e).
        constexpr ChunkCoord3D c_pred{-1, 0, 0};
        auto find_lurker = [&](runtime::InfiniteWorldStreamer& st, runtime::WorldInteractiveEntity& out_e) -> bool {
            for (const auto& e : st.snapshot_entities()) {
                if (e.active && e.home_chunk == c_pred && e.kind == runtime::InteractiveKind::HostilePredator) {
                    out_e = e;
                    return true;
                }
            }
            return false;
        };
        auto get_lurker_hp = [&](runtime::InfiniteWorldStreamer& st, StableId id) -> float {
            for (const auto& e : st.snapshot_entities()) {
                if (e.id == id) return e.hp;
            }
            return -1.0f;
        };

        // (b) Walk-in swing: start swing at 4.60 m (outside 3.50 + 0.84 = 4.34 m ray_hit reach so unconditional
        //     Windup arming runs), step in to 2.20 m during Windup -> must hit!
        {
            runtime::InfiniteWorldStreamer st_wi(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_wi.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_wi.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_wi, lurker), "3.32b: expected HostilePredator in {-1,0,0}");
            if (lurker.active) {
                const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                float px = lkx - 4.60f, py = lky + 1.68f, pz = lkz;
                const float adx = lkx - px, ady = (lky + 0.35f) - py, adz = lkz - pz;
                const float ay = std::atan2(adx, -adz);
                const float ap = std::atan2(ady, std::hypot(adx, adz));
                runtime::FpsControllerState ctrl{};
                const auto hr0 = st_wi.strike_survey_hammer(px, py, pz, adx, ady, adz, false, ctrl);
                CHECK_MSG(!hr0.hit_enemy && !hr0.hit_prop && ctrl.pending_melee_strike &&
                              !ctrl.pending_strike_had_target,
                          "3.32b: Out-of-reach swing must unconditionally arm pending_melee_strike without a target");
                CHECK_MSG(!hr0.hit_rock && hr0.report.starts_with("[SWING] Nothing within reach"),
                          "3.32b: a swing without a target must tell the player so");
                // Walk inside melee reach during Windup.
                px = lkx - 2.20f;
                st_wi.sync_authoritative_body_from_local(px, py, pz, ctrl);
                bool hit = false;
                for (int t = 0; t < 8; ++t) {
                    st_wi.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f, ap,
                                              ay);
                    if (ctrl.has_completed_melee_result && ctrl.completed_melee_hit_enemy) {
                        hit = true;
                        ctrl.has_completed_melee_result = false;
                        break;
                    }
                }
                const float hp_after = get_lurker_hp(st_wi, lurker.id);
                CHECK_MSG(hit && hp_after <= lurker.max_hp - 41.0f,
                          "3.32b: Walk-in swing failed to hit predator! hit=" + std::to_string(hit ? 1 : 0) +
                              " hp=" + std::to_string(hp_after));
            }
        }

        // (c) Mid-ActiveArc turn-on-target: enter ActiveArc facing 90 deg away, miss on tick 1, turn onto spider next
        //     tick while still in ActiveArc -> must connect!
        {
            runtime::InfiniteWorldStreamer st_tn(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_tn.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_tn.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_tn, lurker), "3.32c: expected HostilePredator in {-1,0,0}");
            if (lurker.active) {
                const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                float px = lkx - 2.20f, py = lky + 1.68f, pz = lkz;
                const float adx = lkx - px, ady = (lky + 0.35f) - py, adz = lkz - pz;
                const float ay = std::atan2(adx, -adz);
                const float ap = std::atan2(ady, std::hypot(adx, adz));
                const float away_yaw = ay + 1.5707963f;
                runtime::FpsControllerState ctrl{};
                st_tn.sync_authoritative_body_from_local(px, py, pz, ctrl);
                (void)st_tn.strike_survey_hammer(px, py, pz, std::sin(away_yaw), 0.0f, -std::cos(away_yaw), false,
                                                 ctrl);
                // Advance in small 0.02s steps until we observe the first tick inside ActiveArc (miss while facing
                // away).
                bool saw_active_miss = false;
                bool hit_after_turn = false;
                for (int t = 0; t < 25; ++t) {
                    const float cur_yaw = saw_active_miss ? ay : away_yaw;
                    const float cur_pitch = saw_active_miss ? ap : 0.0f;
                    st_tn.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.02f,
                                              cur_pitch, cur_yaw);
                    if (!saw_active_miss && ctrl.hammer_combat_state.phase == physics::CombatPhase::ActiveArc) {
                        CHECK_MSG(!ctrl.pending_strike_hit_delivered && ctrl.pending_melee_strike,
                                  "3.32c: ActiveArc miss prematurely consumed pending_melee_strike");
                        saw_active_miss = true;
                    } else if (ctrl.has_completed_melee_result && ctrl.completed_melee_hit_enemy) {
                        hit_after_turn = true;
                        ctrl.has_completed_melee_result = false;
                        break;
                    }
                }
                CHECK_MSG(saw_active_miss && hit_after_turn, "3.32c: Mid-ActiveArc turn-on-target failed! saw_miss=" +
                                                                 std::to_string(saw_active_miss ? 1 : 0) +
                                                                 " hit=" + std::to_string(hit_after_turn ? 1 : 0));
            }
        }

        // (d) Low spider aim over floor + solid-wall occlusion (both prompt and melee)
        {
            runtime::InfiniteWorldStreamer st_los(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_los.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_los.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_los, lurker), "3.32d: expected HostilePredator in {-1,0,0}");
            if (lurker.active) {
                const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                // Aim slightly into floor in front of spider while eye->center LOS stays clear.
                float px = lkx - 2.10f, py = lky + 1.68f, pz = lkz;
                const float low_dx = (lkx - 0.55f) - px;
                const float low_dy = (lky - 0.15f) - py;
                const float low_dz = lkz - pz;
                runtime::FpsControllerState ctrl{};
                st_los.sync_authoritative_body_from_local(px, py, pz, ctrl);
                (void)st_los.strike_survey_hammer(px, py, pz, low_dx, low_dy, low_dz, false, ctrl);
                bool hit_low = false;
                for (int t = 0; t < 8; ++t) {
                    st_los.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f,
                                               std::atan2(low_dy, std::hypot(low_dx, low_dz)),
                                               std::atan2(low_dx, -low_dz));
                    if (ctrl.has_completed_melee_result && ctrl.completed_melee_hit_enemy) {
                        hit_low = true;
                        ctrl.has_completed_melee_result = false;
                        break;
                    }
                }
                CHECK_MSG(hit_low, "3.32d: Low aim toward floor ahead of spider failed to connect with open LOS");

                // Occlusion: place player below the solid floor slab directly beneath the spider (guaranteed rock
                // between eye and spider center) — verify BOTH prompt and melee refuse to pass through solid rock.
                const float occ_px = lkx, occ_py = lky - 2.20f, occ_pz = lkz;
                const float mid_d = st_los.eval_world_sdf_global_mm(local_f_to_mm(c_pred, lkx, lky - 1.10f, lkz));
                CHECK_MSG(mid_d <= -0.05f,
                          "3.32d: Expected solid rock under floor for occlusion probe, got " + std::to_string(mid_d));
                const std::string occ_prompt = st_los.peek_interaction_prompt(occ_px, occ_py, occ_pz, 0.0f, 1.0f, 0.0f);
                CHECK_MSG(occ_prompt.find("[H/LMB] Strike") == std::string::npos,
                          "3.32d: Prompt must not show strike through solid rock! prompt=" + occ_prompt);
                runtime::FpsControllerState occ_ctrl{};
                const auto hr_occ =
                    st_los.strike_survey_hammer(occ_px, occ_py, occ_pz, 0.0f, 1.0f, 0.0f, false, occ_ctrl);
                occ_ctrl.combat_clock_ms += 200;
                const auto hr_occ2 =
                    st_los.strike_survey_hammer(occ_px, occ_py, occ_pz, 0.0f, 1.0f, 0.0f, false, occ_ctrl);
                CHECK_MSG(!hr_occ.hit_enemy && !hr_occ2.hit_enemy,
                          "3.32d: Melee strike penetrated solid rock wall/floor!");
            }
        }

        // (e) Prompt-to-melee parity: whenever peek_interaction_prompt displays "[H/LMB] Strike ...", swinging must
        // hit.
        {
            runtime::InfiniteWorldStreamer st_pm(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_pm.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_pm.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_pm, lurker), "3.32e: expected HostilePredator in {-1,0,0}");
            if (lurker.active) {
                const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
                const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
                const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                float px = lkx - 2.35f, py = lky + 1.68f, pz = lkz;
                const float adx = lkx - px, ady = (lky + 0.35f) - py, adz = lkz - pz;
                const float al = std::sqrt(adx * adx + ady * ady + adz * adz);
                const float ux = adx / al, uy = ady / al, uz = adz / al;
                const std::string prompt = st_pm.peek_interaction_prompt(px, py, pz, ux, uy, uz);
                CHECK_MSG(prompt.find("[H/LMB] Strike") != std::string::npos,
                          "3.32e: Expected strike prompt at 2.35m, got '" + prompt + "'");
                runtime::FpsControllerState ctrl{};
                st_pm.sync_authoritative_body_from_local(px, py, pz, ctrl);
                (void)st_pm.strike_survey_hammer(px, py, pz, ux, uy, uz, false, ctrl);
                bool hit = false;
                for (int t = 0; t < 8; ++t) {
                    st_pm.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 0.05f,
                                              std::atan2(uy, std::hypot(ux, uz)), std::atan2(ux, -uz));
                    if (ctrl.has_completed_melee_result && ctrl.completed_melee_hit_enemy) {
                        hit = true;
                        ctrl.has_completed_melee_result = false;
                        break;
                    }
                }
                CHECK_MSG(hit, "3.32e: Prompt promised strike but melee swing missed!");

                // Negative parity check at 3.65 m (strictly inside (3.50 m, 3.80 m]) with verified clear 5-point LOS.
                const float center_y = lky + static_cast<float>(lurker.half_h_mm) * 0.001f;
                const float dy_far = center_y - py;
                constexpr float kTargetFarDist = 3.65f;
                const float horiz_far = std::sqrt(kTargetFarDist * kTargetFarDist - dy_far * dy_far);
                const float far_px = lkx - horiz_far, far_py = py, far_pz = lkz;
                const float far_dx = lkx - far_px, far_dz = lkz - far_pz;
                const float far_len = std::sqrt(far_dx * far_dx + dy_far * dy_far + far_dz * far_dz);
                const Vec3Mm far_player_mm = local_f_to_mm(c_pred, far_px, far_py, far_pz);
                const std::int64_t far_center_h_mm = std::max<std::int64_t>(lurker.half_h_mm, 350LL);
                const Vec3Mm far_target_mm{lurker.pos_mm.x, lurker.pos_mm.y + far_center_h_mm, lurker.pos_mm.z};
                const double span_x = static_cast<double>(far_target_mm.x - far_player_mm.x);
                const double span_y = static_cast<double>(far_target_mm.y - far_player_mm.y);
                const double span_z = static_cast<double>(far_target_mm.z - far_player_mm.z);
                static constexpr std::array<double, 5> kFarLosT = {{0.20, 0.35, 0.50, 0.65, 0.80}};
                bool far_los_clear = true;
                for (double t : kFarLosT) {
                    const Vec3Mm p_mm{far_player_mm.x + static_cast<std::int64_t>(std::llround(span_x * t)),
                                      far_player_mm.y + static_cast<std::int64_t>(std::llround(span_y * t)),
                                      far_player_mm.z + static_cast<std::int64_t>(std::llround(span_z * t))};
                    if (st_pm.eval_world_sdf_global_mm(p_mm) <= -0.05f) {
                        far_los_clear = false;
                        break;
                    }
                }
                CHECK_MSG(far_los_clear, "3.32e: Expected clear 5-point LOS at 3.65m along -X");
                const std::string far_prompt = st_pm.peek_interaction_prompt(far_px, far_py, far_pz, far_dx / far_len,
                                                                             dy_far / far_len, far_dz / far_len);
                CHECK_MSG(far_prompt.find("[H/LMB] Strike") == std::string::npos,
                          "3.32e: Prompt must not show strike beyond 3.50m reach (3.65m), got '" + far_prompt + "'");
            }
        }

        // (f) Walker grounding: active ground walkers must stay in open void and never snap up into ceilings.
        {
            runtime::InfiniteWorldStreamer st_wk(seed, 1u, 16u, 320u);
            for (const auto& cc : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{-1, 0, 0}}) {
                float lx = 16.384f, ly = 12.32f, lz = 16.384f;
                st_wk.teleport_to_chunk(cc.x, cc.y, cc.z, lx, ly, lz, false);
                st_wk.flush_streaming();
                runtime::FpsControllerState ctrl{};
                for (int f = 0; f < 30; ++f) {
                    st_wk.step_living_entities(lx, ly, lz, ctrl, 0.025f);
                }
                for (const auto& e : st_wk.snapshot_entities()) {
                    if (!e.active || e.home_chunk != cc) continue;
                    if (e.kind != runtime::InteractiveKind::HostilePredator &&
                        e.kind != runtime::InteractiveKind::NpcExplorer) {
                        continue;
                    }
                    const float d_mid =
                        st_wk.eval_world_sdf_global_mm(Vec3Mm{e.pos_mm.x, e.pos_mm.y + 500LL, e.pos_mm.z});
                    CHECK_MSG(d_mid > 0.0f, "3.32f: Ground walker " + e.name +
                                                " embedded in solid rock (d_mid=" + std::to_string(d_mid) + ")");
                }
            }

            // Low-overhang slab regression: solid rock at [orig_y + 780 mm, orig_y + 4,780 mm] covers ly + 0.95 m
            // while leaving torso height (orig_y + 500 mm) in open void so pre-PR-#83 raw <= 0.0f floor scan snaps up.
            runtime::InfiniteWorldStreamer st_ov(seed, 1u, 16u, 320u);
            float ov_lx = 16.384f, ov_ly = 12.4f, ov_lz = 16.384f;
            st_ov.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, ov_lx, ov_ly, ov_lz, false);
            st_ov.flush_streaming();
            runtime::WorldInteractiveEntity ov_lurker{};
            CHECK_MSG(find_lurker(st_ov, ov_lurker), "3.32f: expected HostilePredator in {-1,0,0} for overhang check");
            if (ov_lurker.active) {
                const Vec3Mm orig_pos = ov_lurker.pos_mm;
                const Vec3Mm loc_mm{orig_pos.x - c_pred.x * kChunkExtentMm, orig_pos.y - c_pred.y * kChunkExtentMm,
                                    orig_pos.z - c_pred.z * kChunkExtentMm};
                geometry::SdfEditDelta slab{};
                slab.kind = geometry::SdfEditKind::PlaceMasonry;
                slab.local_center_mm = Vec3Mm{loc_mm.x, loc_mm.y + 2'780LL, loc_mm.z};
                slab.half_extents_mm = Vec3Mm{4'000LL, 2'000LL, 4'000LL};
                slab.mat_id = 1u;
                slab.tick = 100LL * kTicksPerMillisecond;
                st_ov.apply_chunk_edit(c_pred, slab);
                const float d_slab_95 =
                    st_ov.eval_world_sdf_global_mm(Vec3Mm{orig_pos.x, orig_pos.y + 950LL, orig_pos.z});
                const float d_void_50 =
                    st_ov.eval_world_sdf_global_mm(Vec3Mm{orig_pos.x, orig_pos.y + 500LL, orig_pos.z});
                CHECK_MSG(d_slab_95 <= -0.05f,
                          "3.32f: Expected solid overhang slab at +0.95m, got " + std::to_string(d_slab_95));
                CHECK_MSG(d_void_50 > 0.10f,
                          "3.32f: Expected open void at walker torso +0.50m, got " + std::to_string(d_void_50));
                runtime::FpsControllerState ov_ctrl{};
                for (int f = 0; f < 30; ++f) {
                    st_ov.step_living_entities(ov_lx, ov_ly, ov_lz, ov_ctrl, 0.025f);
                }
                runtime::WorldInteractiveEntity after{};
                bool found_after = false;
                for (const auto& e : st_ov.snapshot_entities()) {
                    if (e.id == ov_lurker.id && e.active) {
                        after = e;
                        found_after = true;
                        break;
                    }
                }
                CHECK_MSG(found_after, "3.32f: Overhang test walker missing or inactive after 30 ticks");
                if (found_after) {
                    const float d_mid_after =
                        st_ov.eval_world_sdf_global_mm(Vec3Mm{after.pos_mm.x, after.pos_mm.y + 500LL, after.pos_mm.z});
                    const std::string ov_msg =
                        "3.32f: Ground walker snapped up into low overhang (d_mid=" + std::to_string(d_mid_after) +
                        " dy_mm=" + std::to_string(after.pos_mm.y - orig_pos.y) + ")";
                    CHECK_MSG(d_mid_after > 0.0f && after.pos_mm.y <= orig_pos.y + 400LL, ov_msg);
                }
            }
        }

        // (g) A bite throws the player back: on level ground, and not through a wall behind the player
        struct Thrown {
            bool bitten{false};
            std::int64_t back_mm{0}; // Away from the spider, along -X
            std::int64_t aside_mm{0};
            std::int64_t down_mm{0};
        };
        auto bite_and_wait = [&](runtime::InfiniteWorldStreamer& st, const runtime::WorldInteractiveEntity& lurker,
                                 int steps_after = 20) {
            const float lkx = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f;
            const float lky = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f;
            const float lkz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
            float px = lkx - 1.75f, py = lky + 1.68f, pz = lkz;
            runtime::FpsControllerState ctrl{};
            ctrl.grounded = true;
            st.sync_authoritative_body_from_local(px, py, pz, ctrl);
            Thrown out{};
            QuantizedWorldPoint at_bite{};
            // As the game does: three movement steps of 1/60 s, then the creatures. The next bite is 1.55 s away.
            for (int step = 0, after = 0; step < 60 && (!out.bitten || after < steps_after); ++step) {
                for (int sub = 0; sub < 3; ++sub) {
                    st.step_fps_controller(px, py, pz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                           1.0f / 60.0f);
                }
                runtime::LivingWorldAudioEvents ev{};
                st.step_living_entities(px, py, pz, ctrl, 0.05f, nullptr, nullptr, &ev);
                if (out.bitten) ++after;
                if (ev.player_attacked && !out.bitten) {
                    out.bitten = true;
                    at_bite = st.authoritative_character_body().pos;
                }
            }
            const QuantizedWorldPoint end = st.authoritative_character_body().pos;
            out.back_mm = at_bite.x_mm - end.x_mm;
            out.aside_mm = end.z_mm - at_bite.z_mm;
            out.down_mm = at_bite.y_mm - end.y_mm;
            return out;
        };
        {
            runtime::InfiniteWorldStreamer st_bt(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_bt.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_bt.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_bt, lurker), "3.32g: expected HostilePredator in {-1,0,0}");
            // The cave floor drops by 0.3 m behind the player: lay a level one of masonry, 2.4 m to the back
            const Vec3Mm feet{lurker.pos_mm.x - 1'750LL, lurker.pos_mm.y, lurker.pos_mm.z};
            geometry::SdfEditDelta slab{};
            slab.kind = geometry::SdfEditKind::PlaceMasonry;
            slab.local_center_mm =
                Vec3Mm{feet.x - 1'050LL - c_pred.x * kChunkExtentMm, feet.y - 100LL - c_pred.y * kChunkExtentMm,
                       feet.z - c_pred.z * kChunkExtentMm};
            slab.half_extents_mm = Vec3Mm{1'350LL, 100LL, 800LL};
            slab.mat_id = 1u;
            slab.tick = 100LL * kTicksPerMillisecond;
            st_bt.apply_chunk_edit(c_pred, slab);
            CHECK_MSG(st_bt.eval_collision_sdf_mm(Vec3Mm{feet.x - 2'000LL, feet.y - 50LL, feet.z}) < 0LL,
                      "3.32g: expected a floor behind the player");
            const Thrown t = bite_and_wait(st_bt, lurker);
            const std::string where = "back=" + std::to_string(t.back_mm) + " aside=" + std::to_string(t.aside_mm) +
                                      " down=" + std::to_string(t.down_mm) + " mm";
            CHECK_MSG(t.bitten, "3.32g: the spider did not bite within 3 s");
            CHECK_MSG(t.back_mm >= 300LL && t.back_mm <= 1'800LL,
                      "3.32g: a bite must throw the player back by 0.3 to 1.8 m: " + where);
            CHECK_MSG(std::llabs(t.down_mm) <= 20LL, "3.32g: the ground must be level: " + where);
        }
        {
            runtime::InfiniteWorldStreamer st_bw(seed, 1u, 16u, 320u);
            float blx = 16.384f, bly = 12.4f, blz = 16.384f;
            st_bw.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, blx, bly, blz, false);
            st_bw.flush_streaming();
            runtime::WorldInteractiveEntity lurker{};
            CHECK_MSG(find_lurker(st_bw, lurker), "3.32g: expected HostilePredator in {-1,0,0}");
            // A wall of 0.2 m, whose near side is 0.6 m behind the player's middle
            const Vec3Mm feet{lurker.pos_mm.x - 1'750LL, lurker.pos_mm.y, lurker.pos_mm.z};
            geometry::SdfEditDelta wall{};
            wall.kind = geometry::SdfEditKind::PlaceMasonry;
            wall.local_center_mm =
                Vec3Mm{feet.x - 700LL - c_pred.x * kChunkExtentMm, feet.y + 1'200LL - c_pred.y * kChunkExtentMm,
                       feet.z - c_pred.z * kChunkExtentMm};
            wall.half_extents_mm = Vec3Mm{100LL, 1'400LL, 1'500LL};
            wall.mat_id = 1u;
            wall.tick = 100LL * kTicksPerMillisecond;
            st_bw.apply_chunk_edit(c_pred, wall);
            CHECK_MSG(st_bw.eval_collision_sdf_mm(Vec3Mm{feet.x - 700LL, feet.y + 900LL, feet.z}) < 0LL &&
                          st_bw.eval_collision_sdf_mm(Vec3Mm{feet.x, feet.y + 900LL, feet.z}) > 320LL,
                      "3.32g: expected a wall behind the player");
            const Thrown t = bite_and_wait(st_bw, lurker);
            CHECK_MSG(t.bitten, "3.32g: the spider did not bite the player at the wall within 3 s");
            CHECK_MSG(t.back_mm >= 100LL && t.back_mm <= 600LL - 160LL,
                      "3.32g: the wall must stop the player: back=" + std::to_string(t.back_mm) + " mm");

            // Loading a save and respawning end a push that has just begun
            const auto push = [&st_bw] { return st_bw.authoritative_character_body().push_mm_s; };
            const bool second = bite_and_wait(st_bw, lurker, 0).bitten;
            CHECK_MSG(second && push().x < -4'000LL, "3.32g: second bite: push " + std::to_string(push().x) + " mm/s");
            const physics::CharacterBody saved = st_bw.authoritative_character_body();
            st_bw.restore_authoritative_character_body(saved.pos, saved.vel_mm_s, static_cast<std::uint8_t>(saved.mode),
                                                       saved.stamina_ticks, saved.pulmonary_o2_ticks,
                                                       saved.eye_offset_mm, saved.grounded);
            CHECK(push() == Vec3Mm{});
            const bool third = bite_and_wait(st_bw, lurker, 0).bitten;
            CHECK_MSG(third && push().x < -4'000LL, "3.32g: third bite: push " + std::to_string(push().x) + " mm/s");
            runtime::FpsControllerState fresh{};
            st_bw.respawn_player(blx, bly, blz, fresh, true);
            st_bw.step_fps_controller(blx, bly, blz, fresh, 0.0f, 0.0f, 0.0f, false, false, false, false, 1.0f / 60.0f);
            CHECK(push() == Vec3Mm{} && st_bw.authoritative_character_body().vel_mm_s.x == 0LL);
        }

        // (h) Passages of the live world (§12.3): the same whichever chunk joins first, with their portcullis
        {
            auto rules_h = config::resolve_rule_stack("default", seed);
            CHECK(rules_h.has_value());
            constexpr ChunkCoord3D gate_c{0, 0, 2};
            runtime::InfiniteWorldStreamer st_h(seed, 1u, 16u, 320u);
            CHECK_MSG(st_h.ensure_plan(gate_c.x, gate_c.y, gate_c.z)->has_portcullis_gate,
                      "3.32h: expected a portcullis in chunk (0, 0, 2)");
            const ChunkCoord3D north_c{gate_c.x, gate_c.y, gate_c.z - 1};
            auto gate_edge = [&](const world::World& w) -> const world::TopologyEdge* {
                for (const auto& e : w.Gamma.edges) {
                    const ChunkCoord3D a = w.Gamma.nodes[e.from].chunk;
                    const ChunkCoord3D b = w.Gamma.nodes[e.to].chunk;
                    if (e.realized && ((a == gate_c && b == north_c) || (a == north_c && b == gate_c))) return &e;
                }
                return nullptr;
            };
            for (int order = 0; order < 2; ++order) {
                world::World wh = world::World::create(seed, *rules_h);
                st_h.set_attached_world(&wh);
                st_h.set_portcullis_open_state(gate_c, false);
                st_h.sync_chunk_to_world(wh, (order == 0) ? gate_c : north_c);
                st_h.sync_chunk_to_world(wh, (order == 0) ? north_c : gate_c);
                const auto* shut = gate_edge(wh);
                CHECK_MSG(shut != nullptr && shut->has_door && !shut->door_open,
                          "3.32h: the gate is missing in Gamma, order " + std::to_string(order));
                st_h.set_portcullis_open_state(gate_c, true);
                const std::uint64_t version = wh.N.version;
                runtime::FpsControllerState ctrl_h{};
                st_h.step_living_entities(16.0f, 10.0f, 16.0f, ctrl_h, 0.05f);
                const auto* raised = gate_edge(wh);
                CHECK_MSG(raised != nullptr && raised->door_open && wh.N.version > version,
                          "3.32h: raising the gate must reach Gamma");
                st_h.sync_chunk_to_world(wh, gate_c);
                CHECK(gate_edge(wh) == raised && raised->door_open);
            }
            st_h.set_attached_world(nullptr);
        }

        // (i) A stalker that smells a room behind solid rock takes the way round, not the straight line into the wall.
        // The air comes through a crack that is no passage.
        {
            auto rules_i = config::resolve_rule_stack("default", seed);
            CHECK(rules_i.has_value());
            world::World wi = world::World::create(seed, *rules_i);
            runtime::InfiniteWorldStreamer st_i(seed, 1u, 16u, 320u);
            st_i.set_attached_world(&wi);
            float ilx = 16.384f, ily = 12.4f, ilz = 16.384f;
            st_i.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, ilx, ily, ilz, false);
            st_i.flush_streaming();
            for (std::int64_t dx = -2; dx <= 2; ++dx) {
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dz = -2; dz <= 2; ++dz)
                        st_i.sync_chunk_to_world(wi, ChunkCoord3D{c_pred.x + dx, c_pred.y + dy, c_pred.z + dz});
                }
            }
            navigation::HierNavGraph graph{};
            graph.refresh(wi);
            std::size_t tried = 0, went_round = 0, through_passage = 0;
            std::string seen;
            auto index_in = [&](ChunkCoord3D c) {
                std::size_t n = 0;
                while (n < wi.Hcal.chambers.size() && !(wi.Hcal.chambers[n].chunk == c))
                    ++n;
                return static_cast<std::uint32_t>(n);
            };
            for (const auto& pred : st_i.snapshot_entities()) {
                const ChunkCoord3D s_c = pred.home_chunk;
                if (!pred.active || pred.kind != runtime::InteractiveKind::HostilePredator || pred.subtype != 0u)
                    continue;
                if (std::max({std::llabs(s_c.x - c_pred.x), std::llabs(s_c.y - c_pred.y),
                              std::llabs(s_c.z - c_pred.z)}) > 1) {
                    continue;
                }
                const std::array<ChunkCoord3D, 4> beyond = {{{s_c.x - 1, s_c.y, s_c.z},
                                                             {s_c.x + 1, s_c.y, s_c.z},
                                                             {s_c.x, s_c.y, s_c.z - 1},
                                                             {s_c.x, s_c.y, s_c.z + 1}}};
                for (const ChunkCoord3D g_c : beyond) {
                    navigation::HierNavQuery q{};
                    q.start = s_c;
                    q.goal = g_c;
                    q.search_radius_chunks = 4;
                    q.capability_mask = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                                        static_cast<std::uint16_t>(world::TraversalCapability::Crawl) |
                                        static_cast<std::uint16_t>(world::TraversalCapability::Climb);
                    q.allowed = [&](ChunkCoord3D c) { return wi.Gcal.chunk_cache.count(c) != 0u; };
                    const auto way = graph.find_path(q);
                    if (!way.found || way.chunks.size() < 3u || way.chunks[1].y != s_c.y) continue;
                    const auto plan_g = st_i.ensure_plan(g_c.x, g_c.y, g_c.z);
                    const auto mm = [](float m) { return std::llround(static_cast<double>(m) * 1000.0); };
                    const Vec3Mm goal_mm{g_c.x * kChunkExtentMm + mm(plan_g->hub_lx), 0,
                                         g_c.z * kChunkExtentMm + mm(plan_g->hub_lz)};
                    // As far as a stalker follows a smell from where it lives
                    if (std::llabs(goal_mm.x - pred.base_mm.x) > kChunkExtentMm ||
                        std::llabs(goal_mm.z - pred.base_mm.z) > kChunkExtentMm)
                        continue;
                    ++tried;
                    for (auto& c : wi.Hcal.conduits)
                        c.last_air_flux_mL = 0;
                    for (auto& ch : wi.Hcal.chambers)
                        ch.scent_intensity_q16 = 0;
                    world::HydroConduitEdge crack{};
                    crack.node_a = index_in(g_c);
                    crack.node_b = index_in(s_c);
                    crack.last_air_flux_mL = 5'000;
                    wi.Hcal.chambers.at(crack.node_a).scent_intensity_q16 = 50'000;
                    wi.Hcal.chambers.at(crack.node_b).scent_intensity_q16 = 30'000;
                    wi.Hcal.chambers.at(crack.node_a).scent_source_chunk = g_c;
                    wi.Hcal.chambers.at(crack.node_b).scent_source_chunk = g_c;
                    wi.Hcal.conduits.push_back(crack);
                    runtime::InfiniteWorldStreamer st_one(seed, 1u, 16u, 320u);
                    st_one.set_attached_world(&wi);
                    float olx = 16.384f, oly = 12.4f, olz = 16.384f;
                    st_one.teleport_to_chunk(s_c.x, s_c.y, s_c.z, olx, oly, olz, false);
                    st_one.flush_streaming();
                    runtime::FpsControllerState still{};
                    still.lantern_lit = false;
                    still.diving = true; // Leaves no smell of its own here
                    runtime::WorldInteractiveEntity after = pred;
                    Vec3Mm from = pred.pos_mm;
                    for (int step = 0; step < 20 && after.scent_hold_s <= 0.0f; ++step) {
                        from = after.pos_mm;
                        st_one.step_living_entities(olx, oly, olz, still, 0.05f);
                        for (const auto& a : st_one.snapshot_entities())
                            if (a.id == pred.id) after = a;
                    }
                    if (after.scent_hold_s > 0.0f && !after.nav_waypoints_mm.empty()) {
                        const Vec3Mm last = after.nav_waypoints_mm.back();
                        const ChunkCoord3D last_c{floor_div(last.x, kChunkExtentMm), floor_div(last.y, kChunkExtentMm),
                                                  floor_div(last.z, kChunkExtentMm)};
                        // It never leads into rock, and it leads to the room (rock can have a hole that is no
                        // passage), into the next chunk of the route, or at least nearer to the passage there.
                        const auto plan_i = st_i.ensure_plan(s_c.x, s_c.y, s_c.z);
                        const ChunkCoord3D by{way.chunks[1].x - s_c.x, 0, way.chunks[1].z - s_c.z};
                        const Vec3Mm door{s_c.x * kChunkExtentMm +
                                              (by.x != 0 ? (by.x > 0 ? kChunkExtentMm : 0LL)
                                                         : mm(by.z > 0 ? plan_i->portal_s_u : plan_i->portal_n_u)),
                                          0,
                                          s_c.z * kChunkExtentMm +
                                              (by.z != 0 ? (by.z > 0 ? kChunkExtentMm : 0LL)
                                                         : mm(by.x > 0 ? plan_i->portal_e_u : plan_i->portal_w_u))};
                        auto to_door = [&](Vec3Mm p) { return std::llabs(p.x - door.x) + std::llabs(p.z - door.z); };
                        const bool at_goal = std::llabs(last.x - goal_mm.x) + std::llabs(last.z - goal_mm.z) <= 100;
                        std::int64_t rock_mm = 0;
                        Vec3Mm at = from;
                        for (const Vec3Mm& wp : after.nav_waypoints_mm) {
                            const std::int64_t len =
                                std::max({std::llabs(wp.x - at.x), std::llabs(wp.y - at.y), std::llabs(wp.z - at.z)});
                            for (std::int64_t d = 0; d < len; d += 100) {
                                const Vec3Mm on{at.x + (wp.x - at.x) * d / len, at.y + (wp.y - at.y) * d / len + 720LL,
                                                at.z + (wp.z - at.z) * d / len};
                                // Without the creature's own body, which counts as solid too
                                if (st_i.eval_collision_sdf_mm(on, nullptr, nullptr, pred.id) <= 0) rock_mm += 100;
                            }
                            at = wp;
                        }
                        // It gets there: within 45 s it stands in the next room of the route
                        Vec3Mm walks = after.pos_mm;
                        std::int64_t nearest = to_door(walks);
                        bool arrives = false;
                        for (int step = 0; step < 900 && !arrives; ++step) {
                            st_one.step_living_entities(olx, oly, olz, still, 0.05f);
                            if (step % 5 != 0) continue;
                            for (const auto& a : st_one.snapshot_entities())
                                if (a.id == pred.id) walks = a.pos_mm;
                            nearest = std::min<std::int64_t>(nearest, to_door(walks));
                            arrives = ChunkCoord3D{floor_div(walks.x, kChunkExtentMm), s_c.y,
                                                   floor_div(walks.z, kChunkExtentMm)} == way.chunks[1];
                        }
                        if (arrives) ++through_passage;
                        if (rock_mm == 0 && (at_goal || last_c == way.chunks[1] || to_door(last) < to_door(from))) {
                            ++went_round;
                        }
                        seen += " [" + std::to_string(after.nav_waypoints_mm.size()) + " points, " +
                                std::to_string(rock_mm) + " mm in rock, " + (at_goal ? "to the room, " : "") +
                                std::to_string(to_door(from)) + " to " + std::to_string(to_door(last)) +
                                " mm from the passage, walked to " + std::to_string(nearest) + "]";
                    }
                    wi.Hcal.conduits.pop_back();
                }
                if (tried >= 3u) break;
            }
            CHECK_MSG(tried >= 1u && went_round == tried && through_passage >= 1u,
                      "3.32i: " + std::to_string(went_round) + " of " + std::to_string(tried) + " went round, " +
                          std::to_string(through_passage) + " through the passage:" + seen);
            std::cout << "[INFO] 3.32i " << went_round << "/" << tried << seen << "\n";
        }

        // (j) Fish, salamanders and bats of five worlds: they travel, and never enter rock or leave their element
        {
            std::array<std::size_t, 5> animals{}, travelled{};
            std::size_t in_rock = 0, out_of_element = 0, placed = 0, bends = 0;
            std::size_t wheels = 0, rock_after = 0, hanging = 0;
            constexpr std::array<std::pair<std::uint64_t, ChunkCoord3D>, 5> kWetChunks = {{
                {42ull, {-2, 0, 1}},
                {108ull, {-1, 0, -1}},
                {777ull, {0, 0, 0}},
                {2026ull, {0, 0, 0}},
                {99999ull, {0, 0, 1}},
            }};
            for (const auto& [world_seed, wet] : kWetChunks) {
                runtime::InfiniteWorldStreamer st_j(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
                CHECK_MSG(st_j.ensure_plan(wet.x, wet.y, wet.z)->has_water,
                          "3.32j: no water in the named chunk of seed " + std::to_string(world_seed));
                float jx = 16.384f, jy = 12.4f, jz = 16.384f;
                st_j.teleport_to_chunk(wet.x, wet.y, wet.z, jx, jy, jz, false);
                st_j.flush_streaming();
                for (const auto& e : st_j.snapshot_entities()) {
                    const bool near_wet =
                        std::max({std::llabs(e.home_chunk.x - wet.x), std::llabs(e.home_chunk.y - wet.y),
                                  std::llabs(e.home_chunk.z - wet.z)}) <= 1;
                    if (e.active && near_wet && e.kind == runtime::InteractiveKind::FaunaCreature &&
                        (e.subtype == 0u || e.subtype == 1u || e.subtype == 4u)) {
                        ++placed;
                    }
                }
                std::map<StableId, Vec3Mm> first;
                std::map<StableId, std::int64_t> farthest;
                runtime::FpsControllerState still{};
                for (int step = 0; step < 1'200; ++step) {
                    st_j.step_living_entities(jx, jy, jz, still, 0.05f);
                    if (step % 10 != 0) continue;
                    for (const auto& e : st_j.snapshot_entities()) {
                        if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature) continue;
                        if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                        if (std::max({std::llabs(e.home_chunk.x - wet.x), std::llabs(e.home_chunk.y - wet.y),
                                      std::llabs(e.home_chunk.z - wet.z)}) > 1) {
                            continue;
                        }
                        const Vec3Mm at = first.try_emplace(e.id, e.pos_mm).first->second;
                        const std::int64_t gone =
                            std::max({std::llabs(e.pos_mm.x - at.x), std::llabs(e.pos_mm.y - at.y),
                                      std::llabs(e.pos_mm.z - at.z)});
                        farthest[e.id] = std::max(farthest[e.id], gone);
                        if (st_j.eval_world_sdf_global_mm(e.pos_mm) <= 0.0f) ++in_rock;
                        if (e.nav_waypoints_mm.size() >= 2u) ++bends;
                        const auto home = st_j.ensure_plan(e.home_chunk.x, e.home_chunk.y, e.home_chunk.z);
                        const std::int64_t surface_mm = e.home_chunk.y * kChunkExtentMm +
                                                        std::llround(static_cast<double>(home->water_ly) * 1000.0);
                        if (home->has_water && (e.subtype == 4u) != (e.pos_mm.y > surface_mm)) ++out_of_element;
                        if (step == 1'190) {
                            ++animals[e.subtype];
                            if (farthest[e.id] >= 1'500) ++travelled[e.subtype];
                        }
                    }
                }
                // The wheels nearby raise the water by 460 mm, then lower it to 340 mm below its first level, while
                // the animals are on their way: they follow the water down as far as the bed lets them
                for (int turn = 0; turn < 2; ++turn) {
                    for (const auto& e : st_j.snapshot_entities()) {
                        if (!e.active || e.kind != runtime::InteractiveKind::SluiceWheel || e.home_chunk != wet)
                            continue;
                        const float wx = static_cast<float>(e.pos_mm.x - wet.x * kChunkExtentMm) * 0.001f;
                        const float wy = static_cast<float>(e.pos_mm.y - wet.y * kChunkExtentMm) * 0.001f;
                        const float wz = static_cast<float>(e.pos_mm.z - wet.z * kChunkExtentMm) * 0.001f;
                        const auto pulled = st_j.try_interact(wx, wy + 0.65f, wz - 1.2f, 0.0f, -0.3f, 0.95f, &still);
                        if (pulled.triggered && pulled.water_changed) ++wheels;
                        break;
                    }
                    for (int step = 0; step < 240; ++step) {
                        st_j.step_living_entities(jx, jy, jz, still, 0.05f);
                        for (const auto& e : st_j.snapshot_entities()) {
                            if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature || e.home_chunk != wet)
                                continue;
                            if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                            if (st_j.eval_world_sdf_global_mm(e.pos_mm) <= 0.0f) ++rock_after;
                            if (step != 239 || e.subtype == 4u) continue;
                            const auto home = st_j.ensure_plan(wet.x, wet.y, wet.z);
                            const bool dry = e.pos_mm.y > st_j.effective_chunk_water_mm(*home);
                            const Vec3Mm under{e.pos_mm.x, e.pos_mm.y - 100, e.pos_mm.z};
                            if (dry && st_j.eval_collision_sdf_mm(under) > 200) ++hanging;
                        }
                    }
                }
            }
            CHECK_MSG(wheels >= 2u && rock_after == 0u && hanging == 0u,
                      "3.32j: " + std::to_string(wheels) + " turns of a wheel, in rock " + std::to_string(rock_after) +
                          ", above the water " + std::to_string(hanging));
            std::cout << "[INFO] 3.32j " << wheels << " turns of a wheel, in rock " << rock_after
                      << ", above the water " << hanging << "\n";
            const std::string seen_j =
                "fish " + std::to_string(travelled[0]) + "/" + std::to_string(animals[0]) + ", salamanders " +
                std::to_string(travelled[1]) + "/" + std::to_string(animals[1]) + ", bats " +
                std::to_string(travelled[4]) + "/" + std::to_string(animals[4]) + " travelled 1.5 m; in rock " +
                std::to_string(in_rock) + ", out of element " + std::to_string(out_of_element) + "; " +
                std::to_string(animals[0] + animals[1] + animals[4]) + " of " + std::to_string(placed) +
                " have room, on a route in " + std::to_string(bends) + " looks";
            CHECK_MSG(in_rock == 0u && out_of_element == 0u, "3.32j: " + seen_j);
            CHECK_MSG(bends > 0u && (animals[0] + animals[1] + animals[4]) * 10u >= placed * 9u, "3.32j: " + seen_j);
            for (const std::size_t kind : {std::size_t{0}, std::size_t{1}, std::size_t{4}})
                CHECK_MSG(animals[kind] >= 5u && travelled[kind] * 2u >= animals[kind], "3.32j: " + seen_j);
            std::cout << "[INFO] 3.32j " << seen_j << "\n";

            // An animal sets out only when its room has joined the world, as creatures on foot do
            const Seed128 seed_w = seed128_from_u64(42ull, 0ull);
            const auto rules_w = config::resolve_rule_stack("default", seed_w);
            CHECK(rules_w.has_value());
            world::World ww = world::World::create(seed_w, *rules_w);
            runtime::InfiniteWorldStreamer st_w(seed_w, 1u, 16u, 320u);
            st_w.set_attached_world(&ww);
            constexpr ChunkCoord3D kWet{-2, 0, 1};
            float wjx = 16.384f, wjy = 12.4f, wjz = 16.384f;
            st_w.teleport_to_chunk(kWet.x, kWet.y, kWet.z, wjx, wjy, wjz, false);
            st_w.flush_streaming();
            st_w.sync_chunk_to_world(ww, kWet);
            std::array<std::size_t, 2> outside_routes{}, outside_animals{};
            runtime::FpsControllerState waits{};
            for (std::size_t joined = 0; joined < 2u; ++joined) {
                for (int step = 0; step < 60; ++step)
                    st_w.step_living_entities(wjx, wjy, wjz, waits, 0.05f);
                for (const auto& e : st_w.snapshot_entities()) {
                    if (!e.active || e.kind != runtime::InteractiveKind::FaunaCreature || e.home_chunk == kWet)
                        continue;
                    if (e.subtype != 0u && e.subtype != 1u && e.subtype != 4u) continue;
                    if (std::max({std::llabs(e.home_chunk.x - kWet.x), std::llabs(e.home_chunk.y - kWet.y),
                                  std::llabs(e.home_chunk.z - kWet.z)}) > 1) {
                        continue;
                    }
                    ++outside_animals[joined];
                    if (!e.nav_waypoints_mm.empty()) ++outside_routes[joined];
                }
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        for (std::int64_t dz = -1; dz <= 1; ++dz)
                            st_w.sync_chunk_to_world(ww, ChunkCoord3D{kWet.x + dx, kWet.y + dy, kWet.z + dz});
                    }
                }
            }
            const std::string waited = std::to_string(outside_routes[0]) + " of " + std::to_string(outside_animals[0]) +
                                       " animals on a way before their rooms join, " +
                                       std::to_string(outside_routes[1]) + " of " + std::to_string(outside_animals[1]) +
                                       " after it";
            CHECK_MSG(outside_animals[0] >= 10u && outside_routes[0] == 0u && outside_routes[1] >= 5u,
                      "3.32j: " + waited);
            std::cout << "[INFO] 3.32j " << waited << "\n";
            st_w.set_attached_world(nullptr);
        }

        // (k) The octree puts every cell of real chunks on the same side of both limits as the world's distance does
        {
            runtime::InfiniteWorldStreamer st_k(seed, 1u, 16u, 320u);
            const std::function<std::int64_t(Vec3Mm)> world_mm = [&](Vec3Mm p) {
                return st_k.eval_collision_sdf_mm(p);
            };
            using Tree = navigation::SparseVolumeTree;
            std::size_t cells = 0, wrong = 0, questions = 0;
            for (const ChunkCoord3D kc : {ChunkCoord3D{0, 0, 0}, c_pred}) {
                Tree tree(world_mm, 2);
                for (std::int64_t x = 0; x < 64; x += 2) {
                    for (std::int64_t y = 0; y < 64; y += 2) {
                        for (std::int64_t z = 0; z < 64; z += 2) {
                            const navigation::GridCell cell{kc.x * 64 + x + (y / 2) % 2, kc.y * 64 + y + (z / 2) % 2,
                                                            kc.z * 64 + z + (x / 2) % 2};
                            const std::int64_t d =
                                world_mm(Vec3Mm{cell.x * 512 + 256, cell.y * 512 + 256, cell.z * 512 + 256});
                            const std::int64_t t = tree.sample(cell);
                            ++cells;
                            if ((d > Tree::kOpenMm) != (t > Tree::kOpenMm) ||
                                (d <= Tree::kSolidMm) != (t <= Tree::kSolidMm)) {
                                ++wrong;
                            }
                        }
                    }
                }
                questions += tree.distance_samples();
            }
            CHECK_MSG(wrong == 0u, "3.32k: " + std::to_string(wrong) + " of " + std::to_string(cells) +
                                       " cells differ from the world, " + std::to_string(questions) + " questions");
            std::cout << "[INFO] 3.32k " << cells << " cells, " << questions << " questions\n";
        }

        // (l) What companions and sighted predators see of the player (§11.4) is what a finely sampled line says, in
        // both directions; without light they see nothing
        {
            std::size_t seen = 0, hidden = 0, grazing = 0, wrongly_seen = 0, missed = 0, dark = 0, seen_in_dark = 0;
            std::size_t most_lines = 0, most_samples = 0, observers = 0;
            for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
                runtime::InfiniteWorldStreamer st_l(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
                float llx = 16.384f, lly = 12.4f, llz = 16.384f;
                st_l.teleport_to_chunk(0, 0, 0, llx, lly, llz, false);
                st_l.flush_streaming();
                std::vector<StableId> watchers;
                for (const auto& e : st_l.snapshot_entities()) {
                    if (!e.active || std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y),
                                               std::llabs(e.home_chunk.z)}) > 1) {
                        continue;
                    }
                    if (e.kind == runtime::InteractiveKind::NpcExplorer ||
                        (e.kind == runtime::InteractiveKind::HostilePredator && e.subtype != 0u)) {
                        watchers.push_back(e.id);
                    }
                }
                observers += watchers.size();
                for (std::size_t k = 0; k < watchers.size() * 24u; ++k) {
                    const StableId id = watchers[k % watchers.size()];
                    const auto before = st_l.snapshot_entities();
                    const auto it =
                        std::find_if(before.begin(), before.end(), [&](const auto& e) { return e.id == id; });
                    if (it == before.end()) continue;
                    const bool npc = it->kind == runtime::InteractiveKind::NpcExplorer;
                    const float turn = 2.399963f * static_cast<float>(k);
                    const float away = 2.0f + (npc ? 4.4f : 6.4f) * static_cast<float>((k * 7u) % 10u) * 0.1f;
                    const Vec3Mm eye{it->pos_mm.x + std::llround(static_cast<double>(std::cos(turn) * away) * 1000.0),
                                     it->pos_mm.y + 1'680,
                                     it->pos_mm.z + std::llround(static_cast<double>(std::sin(turn) * away) * 1000.0)};
                    const Vec3Mm body{eye.x, eye.y - 840, eye.z};
                    const Vec3Mm from{it->pos_mm.x, it->pos_mm.y + it->half_h_mm * 17 / 10, it->pos_mm.z};
                    if (st_l.eval_collision_sdf_mm(eye) <= 0 || st_l.eval_collision_sdf_mm(body) <= 0) continue;
                    // 2: clear with 60 mm to spare, 0: through at least 300 mm of rock, 1: between the two
                    auto line = [&](Vec3Mm to) {
                        std::int64_t least = 1'000'000, in_rock_mm = 0;
                        const std::int64_t parts = 1'600;
                        const std::int64_t part_mm = std::llround(static_cast<double>(away) * 1000.0) / parts + 1;
                        for (std::int64_t i = 0; i <= parts; i += 6) {
                            const Vec3Mm at{from.x + (to.x - from.x) * i / parts, from.y + (to.y - from.y) * i / parts,
                                            from.z + (to.z - from.z) * i / parts};
                            const std::int64_t d = st_l.eval_collision_sdf_mm(at, nullptr, nullptr, id);
                            least = std::min(least, d);
                            if (d <= 0) in_rock_mm += 6 * part_mm;
                        }
                        return (least > 60) ? 2 : ((in_rock_mm >= 300) ? 0 : 1);
                    };
                    const int truth = std::max(line(eye), line(body));
                    for (const bool lamp : {true, false}) {
                        runtime::FpsControllerState quiet{};
                        quiet.lantern_lit = lamp;
                        st_l.step_living_entities(static_cast<float>(eye.x) * 0.001f,
                                                  static_cast<float>(eye.y) * 0.001f,
                                                  static_cast<float>(eye.z) * 0.001f, quiet, 0.05f);
                        most_lines = std::max(most_lines, st_l.last_perception().work.lines);
                        most_samples = std::max(most_samples, st_l.last_perception().work.distance_samples);
                        bool sees = false;
                        for (const auto& e : st_l.snapshot_entities()) {
                            if (e.id == id) sees = e.alerted_sight && (npc || e.alert_hold_s > 3.19f);
                        }
                        if (!lamp) {
                            if (st_l.last_perception().player_mlx == 0) {
                                ++dark;
                                if (sees) ++seen_in_dark;
                            }
                            continue;
                        }
                        if (truth == 1) ++grazing;
                        if (truth == 2) ++(sees ? seen : missed);
                        if (truth == 0) ++(sees ? wrongly_seen : hidden);
                    }
                }
            }
            const std::string seen_l =
                std::to_string(seen) + " seen, " + std::to_string(missed) + " missed, " + std::to_string(hidden) +
                " hidden, " + std::to_string(wrongly_seen) + " seen through rock, " + std::to_string(grazing) +
                " grazing, " + std::to_string(dark) + " in the dark, " + std::to_string(seen_in_dark) +
                " of them seen; " + std::to_string(observers) + " watchers, at most " + std::to_string(most_lines) +
                " lines and " + std::to_string(most_samples) + " questions in a step";
            CHECK_MSG(missed == 0u && wrongly_seen == 0u && seen_in_dark == 0u, "3.32l: " + seen_l);
            CHECK_MSG(seen >= 20u && hidden >= 5u && dark >= 5u, "3.32l: " + seen_l);
            CHECK_MSG(most_lines <= 80u, "3.32l: " + seen_l);
            std::cout << "[INFO] 3.32l " << seen_l << "\n";
        }

        // (m) No bite through a wall; a predator goes to where it last saw its prey, and the world records that place
        {
            auto steps_to_bite = [&](bool wall_between, int most, bool& saw) {
                runtime::InfiniteWorldStreamer st_m(seed, 1u, 16u, 320u);
                float mlx = 16.384f, mly = 12.4f, mlz = 16.384f;
                st_m.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, mlx, mly, mlz, false);
                st_m.flush_streaming();
                runtime::WorldInteractiveEntity lurker{};
                CHECK_MSG(find_lurker(st_m, lurker), "3.32m: expected HostilePredator in {-1,0,0}");
                if (wall_between) {
                    geometry::SdfEditDelta wall{};
                    wall.kind = geometry::SdfEditKind::PlaceMasonry;
                    wall.local_center_mm = Vec3Mm{lurker.pos_mm.x - 1'000LL - c_pred.x * kChunkExtentMm,
                                                  lurker.pos_mm.y + 1'000LL - c_pred.y * kChunkExtentMm,
                                                  lurker.pos_mm.z - c_pred.z * kChunkExtentMm};
                    wall.half_extents_mm = Vec3Mm{150LL, 1'600LL, 2'000LL};
                    wall.mat_id = 1u;
                    wall.tick = 100LL * kTicksPerMillisecond;
                    st_m.apply_chunk_edit(c_pred, wall);
                }
                const float px = static_cast<float>(lurker.pos_mm.x - c_pred.x * kChunkExtentMm) * 0.001f - 1.9f;
                const float py = static_cast<float>(lurker.pos_mm.y - c_pred.y * kChunkExtentMm) * 0.001f + 1.68f;
                const float pz = static_cast<float>(lurker.pos_mm.z - c_pred.z * kChunkExtentMm) * 0.001f;
                saw = false;
                for (int step = 1; step <= most; ++step) {
                    runtime::FpsControllerState ctrl{};
                    ctrl.combat_clock_ms = 50 * step;
                    ctrl.footstep_this_frame = true; // Heard in any case
                    ctrl.footstep_db = 60;
                    runtime::LivingWorldAudioEvents ev{};
                    st_m.step_living_entities(px, py, pz, ctrl, 0.05f, nullptr, nullptr, &ev);
                    for (const auto& e : st_m.snapshot_entities())
                        if (e.id == lurker.id) saw = saw || e.alerted_sight;
                    if (ev.player_attacked) return step;
                }
                return 0;
            };
            bool saw_open = false, saw_walled = false;
            const int open_bite = steps_to_bite(false, 60, saw_open);
            CHECK_MSG(open_bite > 0 && saw_open, "3.32m: the spider must see and bite without a wall");
            const int walled_bite = steps_to_bite(true, open_bite, saw_walled);
            CHECK_MSG(walled_bite == 0 && !saw_walled,
                      "3.32m: bitten through a wall in step " + std::to_string(walled_bite) + " of " +
                          std::to_string(open_bite) + (saw_walled ? ", seen through it" : ""));

            std::size_t tried = 0, went_there = 0, recorded = 0;
            std::string log_m;
            for (int k = 0; k < 8; ++k) {
                auto rules_m = config::resolve_rule_stack("default", seed);
                CHECK(rules_m.has_value());
                world::World wm = world::World::create(seed, *rules_m);
                runtime::InfiniteWorldStreamer st_m(seed, 1u, 16u, 320u);
                st_m.set_attached_world(&wm);
                float mlx = 16.384f, mly = 12.4f, mlz = 16.384f;
                st_m.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, mlx, mly, mlz, false);
                st_m.flush_streaming();
                runtime::WorldInteractiveEntity lurker{};
                CHECK_MSG(find_lurker(st_m, lurker), "3.32m: expected HostilePredator in {-1,0,0}");
                const double turn = 0.785398 * k;
                const Vec3Mm out{std::llround(std::cos(turn) * 4'500.0), 0, std::llround(std::sin(turn) * 4'500.0)};
                const Vec3Mm eye{lurker.pos_mm.x + out.x, lurker.pos_mm.y + 1'680, lurker.pos_mm.z + out.z};
                const Vec3Mm later{lurker.pos_mm.x - out.x, eye.y, lurker.pos_mm.z - out.z};
                auto step_at = [&](Vec3Mm at, bool lamp) {
                    runtime::FpsControllerState ctrl{};
                    ctrl.lantern_lit = lamp;
                    st_m.step_living_entities(static_cast<float>(at.x - c_pred.x * kChunkExtentMm) * 0.001f,
                                              static_cast<float>(at.y - c_pred.y * kChunkExtentMm) * 0.001f,
                                              static_cast<float>(at.z - c_pred.z * kChunkExtentMm) * 0.001f, ctrl,
                                              0.05f);
                    for (const auto& e : st_m.snapshot_entities())
                        if (e.id == lurker.id) return e;
                    return runtime::WorldInteractiveEntity{};
                };
                if (!step_at(eye, true).alerted_sight) continue;
                bool seen_again = false;
                runtime::WorldInteractiveEntity now{};
                for (int step = 0; step < 24; ++step) {
                    now = step_at(later, false);
                    seen_again = seen_again || std::llabs(now.last_target_mm.x - eye.x) > 1 ||
                                 std::llabs(now.last_target_mm.z - eye.z) > 1;
                }
                ++tried;
                const std::int64_t nearer =
                    static_cast<std::int64_t>(std::llround(std::hypot(out.x, out.z))) -
                    static_cast<std::int64_t>(std::llround(std::hypot(static_cast<double>(now.pos_mm.x - eye.x),
                                                                      static_cast<double>(now.pos_mm.z - eye.z))));
                if (!seen_again && nearer > 800LL) ++went_there;
                const auto& known = wm.Kappa.agent_knowledge[lurker.id].beliefs;
                const ChunkCoord3D place{floor_div(eye.x, kChunkExtentMm), floor_div(eye.y, kChunkExtentMm),
                                         floor_div(eye.z, kChunkExtentMm)};
                if (known.size() == 1u && known[0].believed_chunk == place && known[0].claim == "player_seen")
                    ++recorded;
                log_m += " " + std::to_string(nearer);
            }
            CHECK_MSG(tried >= 2u && went_there == tried && recorded == tried,
                      "3.32m: " + std::to_string(went_there) + " of " + std::to_string(tried) + " went to the place, " +
                          std::to_string(recorded) + " recorded it; nearer by" + log_m);
            std::cout << "[INFO] 3.32m bite in step " << open_bite << ", nearer to the last place by" << log_m
                      << " mm\n";
        }

        // (n) Hearing through the live cave (§11.4): rooms join at their passages, a shut gate counts as a door, sound
        // goes round bends and never through rock
        {
            std::size_t rooms = 0, passages = 0, apart = 0, points = 0, in_rock_n = 0, most_points = 0, most_lines = 0;
            std::size_t mouths = 0, cut_off = 0;
            for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
                runtime::InfiniteWorldStreamer st_n(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
                const simulation::DistanceMmFn rock = [&](Vec3Mm p) -> std::int64_t {
                    return std::llround(static_cast<double>(st_n.eval_world_sdf_global_mm(p)) * 1000.0);
                };
                std::map<ChunkCoord3D, runtime::SoundRoom> near;
                for (const ChunkCoord3D c : {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{0, 1, 0},
                                             ChunkCoord3D{0, 0, 1}, ChunkCoord3D{-1, 0, 0}}) {
                    simulation::PerceptionWork work{};
                    const auto room = runtime::detail::measure_sound_room(*st_n.ensure_plan(c.x, c.y, c.z), rock, work);
                    most_points = std::max(most_points, room.points_mm.size());
                    most_lines = std::max(most_lines, work.lines);
                    points += room.points_mm.size();
                    ++rooms;
                    for (const Vec3Mm& p : room.points_mm) {
                        const Vec3Mm at{c.x * kChunkExtentMm + p.x, c.y * kChunkExtentMm + p.y,
                                        c.z * kChunkExtentMm + p.z};
                        if (st_n.eval_world_sdf_global_mm(at) <= 0) ++in_rock_n;
                    }
                    for (const int m : room.mouth) {
                        if (m < 0) continue;
                        ++mouths;
                        const bool led_on = std::any_of(room.legs.begin(), room.legs.end(), [&](const auto& leg) {
                            return static_cast<int>(leg[0]) == m || static_cast<int>(leg[1]) == m;
                        });
                        if (!led_on) ++cut_off;
                    }
                    near[c] = room;
                }
                auto net = runtime::detail::join_sound_rooms(near, [](ChunkCoord3D) { return false; });
                const std::array<std::tuple<ChunkCoord3D, ChunkCoord3D, int>, 4> kPairs = {{
                    {{0, 0, 0}, {1, 0, 0}, 1},
                    {{0, 0, 0}, {0, 1, 0}, 3},
                    {{0, 0, 0}, {0, 0, 1}, 5},
                    {{-1, 0, 0}, {0, 0, 0}, 1},
                }};
                for (const auto& [low, high, side] : kPairs) {
                    const int a = near[low].mouth[static_cast<std::size_t>(side)];
                    const int b = near[high].mouth[static_cast<std::size_t>(side - 1)];
                    if (a < 0 && b < 0) continue;
                    ++passages;
                    if (a < 0 || b < 0 ||
                        net.points[low][static_cast<std::size_t>(a)] != net.points[high][static_cast<std::size_t>(b)]) {
                        ++apart;
                    }
                }
            }
            const std::string rooms_n = std::to_string(rooms) + " rooms, " + std::to_string(points) + " points, " +
                                        std::to_string(in_rock_n) + " in rock, " + std::to_string(mouths) +
                                        " mouths, " + std::to_string(cut_off) + " of them without a leg, " +
                                        std::to_string(passages) + " passages, " + std::to_string(apart) +
                                        " not joined; at most " + std::to_string(most_points) + " points and " +
                                        std::to_string(most_lines) + " lines in a room";
            CHECK_MSG(in_rock_n == 0u && apart == 0u && passages >= 5u && most_points <= runtime::SoundRoom::kMaxPoints,
                      "3.32n: " + rooms_n);
            std::cout << "[INFO] 3.32n " << rooms_n << "\n";

            // The portcullis between the chunks (0, 0, 1) and (0, 0, 2)
            {
                runtime::InfiniteWorldStreamer st_n(seed, 1u, 16u, 320u);
                const simulation::DistanceMmFn rock = [&](Vec3Mm p) -> std::int64_t {
                    return std::llround(static_cast<double>(st_n.eval_world_sdf_global_mm(p)) * 1000.0);
                };
                constexpr ChunkCoord3D kGate{0, 0, 2}, kNorth{0, 0, 1};
                simulation::PerceptionWork work{};
                std::map<ChunkCoord3D, runtime::SoundRoom> both;
                for (const ChunkCoord3D c : {kNorth, kGate})
                    both[c] = runtime::detail::measure_sound_room(*st_n.ensure_plan(c.x, c.y, c.z), rock, work);
                CHECK(both[kGate].mouth[4] >= 0 && both[kNorth].mouth[5] >= 0);
                std::array<int, 2> doors{-1, -1};
                for (const bool shut : {false, true}) {
                    auto net =
                        runtime::detail::join_sound_rooms(both, [&](ChunkCoord3D c) { return shut && c == kGate; });
                    const int mouth = net.points[kGate][static_cast<std::size_t>(both[kGate].mouth[4])];
                    net.field.spread(net.field.point(mouth), {mouth}, work);
                    const auto way =
                        net.field.way_through(mouth, net.field.point(mouth), simulation::footstep_bands(60));
                    if (way) doors[shut ? 1u : 0u] = way->closed_doors;
                }
                CHECK_MSG(doors[0] == 0 && doors[1] == 1, "3.32n: doors on the way: open " + std::to_string(doors[0]) +
                                                              ", shut " + std::to_string(doors[1]));
            }

            // In the dark, walled in with masonry on all sides, the player is not heard; without the walls he is
            for (const bool walled : {false, true}) {
                runtime::InfiniteWorldStreamer st_n(seed, 1u, 16u, 320u);
                float nlx = 16.384f, nly = 12.4f, nlz = 16.384f;
                st_n.teleport_to_chunk(c_pred.x, c_pred.y, c_pred.z, nlx, nly, nlz, false);
                st_n.flush_streaming();
                runtime::WorldInteractiveEntity lurker{};
                CHECK_MSG(find_lurker(st_n, lurker), "3.32n: expected HostilePredator in {-1,0,0}");
                const Vec3Mm feet{lurker.pos_mm.x - 2'400LL, lurker.pos_mm.y, lurker.pos_mm.z};
                if (walled) {
                    const std::array<std::pair<Vec3Mm, Vec3Mm>, 6> kWalls = {{
                        {{-800, 1'000, 0}, {150, 1'500, 1'000}},
                        {{800, 1'000, 0}, {150, 1'500, 1'000}},
                        {{0, 1'000, -800}, {1'000, 1'500, 150}},
                        {{0, 1'000, 800}, {1'000, 1'500, 150}},
                        {{0, -300, 0}, {1'000, 150, 1'000}},
                        {{0, 2'300, 0}, {1'000, 150, 1'000}},
                    }};
                    for (const auto& [at, half] : kWalls) {
                        geometry::SdfEditDelta wall{};
                        wall.kind = geometry::SdfEditKind::PlaceMasonry;
                        wall.local_center_mm =
                            Vec3Mm{feet.x + at.x - c_pred.x * kChunkExtentMm, feet.y + at.y - c_pred.y * kChunkExtentMm,
                                   feet.z + at.z - c_pred.z * kChunkExtentMm};
                        wall.half_extents_mm = half;
                        wall.mat_id = 1u;
                        wall.tick = 100LL * kTicksPerMillisecond;
                        st_n.apply_chunk_edit(c_pred, wall);
                    }
                }
                bool heard = false;
                for (int step = 0; step < 40; ++step) {
                    runtime::FpsControllerState ctrl{};
                    ctrl.lantern_lit = false;
                    ctrl.footstep_this_frame = true;
                    ctrl.footstep_db = 60;
                    st_n.step_living_entities(static_cast<float>(feet.x - c_pred.x * kChunkExtentMm) * 0.001f,
                                              static_cast<float>(feet.y - c_pred.y * kChunkExtentMm) * 0.001f + 1.68f,
                                              static_cast<float>(feet.z - c_pred.z * kChunkExtentMm) * 0.001f, ctrl,
                                              0.05f);
                    for (const auto& e : st_n.snapshot_entities())
                        if (e.id == lurker.id) heard = heard || e.alerted_sound || e.alert_hold_s > 0.0f;
                }
                CHECK_MSG(heard == !walled, walled ? "3.32n: heard through masonry" : "3.32n: not heard in the open");
            }

            // Predators of five worlds, the player behind rock in the dark, one blow of the hammer at a time
            std::size_t round_bends = 0, unheard = 0, straight = 0, listeners = 0;
            std::size_t most_lines_n = 0, most_samples_n = 0, most_steps_n = 0;
            for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
                runtime::InfiniteWorldStreamer st_n(seed128_from_u64(world_seed, 0ull), 1u, 16u, 320u);
                float nlx = 16.384f, nly = 12.4f, nlz = 16.384f;
                st_n.teleport_to_chunk(0, 0, 0, nlx, nly, nlz, false);
                st_n.flush_streaming();
                auto step_at = [&](Vec3Mm eye, bool blow) {
                    runtime::FpsControllerState ctrl{};
                    ctrl.lantern_lit = false;
                    ctrl.hammer_swing_phase = blow ? 0.9f : 0.0f;
                    st_n.step_living_entities(static_cast<float>(eye.x) * 0.001f, static_cast<float>(eye.y) * 0.001f,
                                              static_cast<float>(eye.z) * 0.001f, ctrl, 0.05f);
                    most_lines_n = std::max(most_lines_n, st_n.last_perception().work.lines);
                    most_samples_n = std::max(most_samples_n, st_n.last_perception().work.distance_samples);
                    most_steps_n = std::max(most_steps_n, st_n.last_perception().work.path_steps);
                };
                for (int step = 0; step < 30; ++step) // Each room is measured once
                    step_at(Vec3Mm{16'384, 12'400, 16'384}, false);
                std::vector<StableId> hunters;
                for (const auto& e : st_n.snapshot_entities()) {
                    if (e.active && e.kind == runtime::InteractiveKind::HostilePredator &&
                        std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y),
                                  std::llabs(e.home_chunk.z)}) <= 1) {
                        hunters.push_back(e.id);
                    }
                }
                listeners += hunters.size();
                for (std::size_t k = 0; k < hunters.size() * 32u; ++k) {
                    const StableId id = hunters[k % hunters.size()];
                    auto find_one = [&] {
                        for (const auto& e : st_n.snapshot_entities())
                            if (e.id == id) return e;
                        return runtime::WorldInteractiveEntity{};
                    };
                    const auto before = find_one();
                    const double turn = 2.399963 * static_cast<double>(k);
                    const double away = 5'000.0 + 1'100.0 * static_cast<double>((k * 7u) % 10u);
                    const Vec3Mm eye{before.pos_mm.x + std::llround(std::cos(turn) * away), before.pos_mm.y + 1'680,
                                     before.pos_mm.z + std::llround(std::sin(turn) * away)};
                    const Vec3Mm ear{before.pos_mm.x, before.pos_mm.y + before.half_h_mm * 17 / 10, before.pos_mm.z};
                    if (st_n.eval_collision_sdf_mm(eye) <= 0) continue;
                    std::int64_t in_rock_mm = 0;
                    for (std::int64_t i = 0; i <= 300; ++i) {
                        const Vec3Mm at{ear.x + (eye.x - ear.x) * i / 300, ear.y + (eye.y - ear.y) * i / 300,
                                        ear.z + (eye.z - ear.z) * i / 300};
                        if (st_n.eval_world_sdf_global_mm(at) <= 0) in_rock_mm += std::llround(away) / 300;
                    }
                    if (in_rock_mm < 300) continue;
                    step_at(eye, true);
                    const auto after = find_one();
                    if (after.alert_hold_s < 3.19f) {
                        ++unheard;
                    } else if (std::llabs(after.last_target_mm.x - eye.x) <= 1 &&
                               std::llabs(after.last_target_mm.z - eye.z) <= 1) {
                        ++straight;
                    } else {
                        ++round_bends;
                    }
                }
            }
            const std::string heard_n =
                std::to_string(round_bends) + " blows heard round a bend, " + std::to_string(unheard) + " not heard, " +
                std::to_string(straight) + " straight through rock; " + std::to_string(listeners) +
                " predators, at most " + std::to_string(most_lines_n) + " lines, " + std::to_string(most_samples_n) +
                " questions and " + std::to_string(most_steps_n) + " steps of the search in a step";
            CHECK_MSG(straight == 0u && round_bends >= 5u && round_bends >= 4u * unheard, "3.32n: " + heard_n);
            CHECK_MSG(most_lines_n <= 200u && most_samples_n <= 5'000u && most_steps_n <= 10'000u, "3.32n: " + heard_n);
            std::cout << "[INFO] 3.32n " << heard_n << "\n";
        }

        // (o) A blind stalker follows the smell the wind brings into its room, and none that blows away from it. The
        // player stands still in the dark and leaves no smell of its own.
        {
            std::size_t stalkers = 0, followed = 0, recorded_o = 0, astray = 0;
            std::string log_o;
            for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull, 99999ull}) {
                const Seed128 seed_o = seed128_from_u64(world_seed, 0ull);
                auto rules_o = config::resolve_rule_stack("default", seed_o);
                CHECK(rules_o.has_value());
                for (const bool towards : {true, false}) {
                    world::World wo = world::World::create(seed_o, *rules_o);
                    runtime::InfiniteWorldStreamer st_o(seed_o, 1u, 16u, 320u);
                    st_o.set_attached_world(&wo);
                    float olx = 16.384f, oly = 12.4f, olz = 16.384f;
                    st_o.teleport_to_chunk(0, 0, 0, olx, oly, olz, false);
                    st_o.flush_streaming();
                    for (std::int64_t dx = -1; dx <= 1; ++dx) {
                        for (std::int64_t dy = -1; dy <= 1; ++dy) {
                            for (std::int64_t dz = -1; dz <= 1; ++dz)
                                st_o.sync_chunk_to_world(wo, ChunkCoord3D{dx, dy, dz});
                        }
                    }
                    std::vector<runtime::WorldInteractiveEntity> blind;
                    for (const auto& e : st_o.snapshot_entities()) {
                        if (e.active && e.kind == runtime::InteractiveKind::HostilePredator && e.subtype == 0u &&
                            std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y),
                                      std::llabs(e.home_chunk.z)}) <= 1) {
                            blind.push_back(e);
                        }
                    }
                    auto index_of = [&](ChunkCoord3D c) {
                        std::size_t i = 0;
                        while (i < wo.Hcal.chambers.size() && !(wo.Hcal.chambers[i].chunk == c))
                            ++i;
                        return static_cast<std::uint32_t>(i);
                    };
                    std::size_t cases = 0;
                    for (const auto& e : blind) {
                        // Air from the first neighbouring room that has a passage, or into it
                        const std::uint32_t own = index_of(e.home_chunk);
                        if (own >= wo.Hcal.chambers.size() || cases == 2u) continue;
                        auto within_reach = [&](ChunkCoord3D c) {
                            const auto there = st_o.ensure_plan(c.x, c.y, c.z);
                            const double x = static_cast<double>(c.x * kChunkExtentMm - e.base_mm.x) +
                                             static_cast<double>(there->hub_lx) * 1000.0;
                            const double z = static_cast<double>(c.z * kChunkExtentMm - e.base_mm.z) +
                                             static_cast<double>(there->hub_lz) * 1000.0;
                            return std::max(std::abs(x), std::abs(z)) < 32'700.0;
                        };
                        const auto door =
                            std::find_if(wo.Hcal.conduits.begin(), wo.Hcal.conduits.end(), [&](const auto& c) {
                                const std::uint32_t other = (c.node_a == own) ? c.node_b : c.node_a;
                                if ((c.node_a != own && c.node_b != own) || other >= wo.Hcal.chambers.size())
                                    return false;
                                const ChunkCoord3D o = wo.Hcal.chambers[other].chunk;
                                return o.y == e.home_chunk.y && std::max(std::llabs(o.x), std::llabs(o.z)) <= 1 &&
                                       std::llabs(o.x - e.home_chunk.x) + std::llabs(o.z - e.home_chunk.z) == 1 &&
                                       within_reach(o);
                            });
                        if (door == wo.Hcal.conduits.end()) continue;
                        ++cases;
                        const std::uint32_t far = (door->node_a == own) ? door->node_b : door->node_a;
                        const std::int64_t inwards = (door->node_b == own) ? 5'000 : -5'000;
                        for (auto& c : wo.Hcal.conduits)
                            c.last_air_flux_mL = 0;
                        door->last_air_flux_mL = towards ? inwards : -inwards;
                        for (auto& ch : wo.Hcal.chambers)
                            ch.scent_intensity_q16 = 0;
                        wo.Hcal.chambers[far].scent_intensity_q16 = 50'000;
                        wo.Hcal.chambers[own].scent_intensity_q16 = towards ? 30'000 : 0;
                        wo.Hcal.chambers[own].scent_source_chunk = wo.Hcal.chambers[far].chunk;
                        wo.Hcal.chambers[far].scent_source_chunk = wo.Hcal.chambers[far].chunk;
                        ++stalkers;
                        const ChunkCoord3D upwind = wo.Hcal.chambers[far].chunk;
                        auto from_there = [&](Vec3Mm p) {
                            const auto there = st_o.ensure_plan(upwind.x, upwind.y, upwind.z);
                            const double x = static_cast<double>(upwind.x * kChunkExtentMm - p.x) +
                                             static_cast<double>(there->hub_lx) * 1000.0;
                            const double z = static_cast<double>(upwind.z * kChunkExtentMm - p.z) +
                                             static_cast<double>(there->hub_lz) * 1000.0;
                            return std::llround(std::hypot(x, z));
                        };
                        runtime::WorldInteractiveEntity now = e;
                        float held = 0.0f;
                        for (int step = 0; step < 200; ++step) {
                            runtime::FpsControllerState ctrl{};
                            ctrl.lantern_lit = false;
                            ctrl.diving = true; // Leaves no smell of its own here
                            st_o.step_living_entities(16.384f, 12.4f, 16.384f, ctrl, 0.05f);
                            for (const auto& a : st_o.snapshot_entities())
                                if (a.id == e.id) now = a;
                            held = std::max(held, now.scent_hold_s);
                        }
                        const std::int64_t nearer = from_there(e.pos_mm) - from_there(now.pos_mm);
                        const auto& known = wo.Kappa.agent_knowledge[e.id].beliefs;
                        const bool believes =
                            !known.empty() && known[0].claim == "player_smelled" && known[0].believed_chunk == upwind;
                        if (towards) {
                            log_o += " " + std::to_string(nearer);
                            if (held > 0.0f && nearer > 1'000LL) ++followed;
                            if (believes) ++recorded_o;
                        } else if (held > 0.0f || believes) {
                            ++astray;
                        }
                    }
                }
            }
            const std::string smell_o = std::to_string(stalkers) + " cases, " + std::to_string(followed) +
                                        " followed the wind, " + std::to_string(recorded_o) + " believe it, " +
                                        std::to_string(astray) + " smelled against the wind; nearer by" + log_o;
            CHECK_MSG(stalkers >= 4u && followed * 4u >= stalkers && recorded_o * 2u == stalkers && astray == 0u,
                      "3.32o: " + smell_o);
            std::cout << "[INFO] 3.32o " << smell_o << "\n";
        }
    }

    // 3.33 Phase 5 PR 5A (§1.4 #5, §9.3): Ring-1 Manifold v4.0.0 CSG, watertight verification & Voronoi fracture
    {
        const auto mver = geometry::manifold_library_version();
        CHECK_MSG(mver[0] == 4 && mver[1] == 0 && mver[2] == 0, "Expected vendored Manifold v4.0.0");

        const auto outer = geometry::manifold_make_box_mm(AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{1'000, 1'000, 1'000}});
        const auto inner = geometry::manifold_make_box_mm(AabbMm{Vec3Mm{200, 200, 200}, Vec3Mm{800, 800, 800}});
        CHECK(outer.watertight && outer.volume_mm3 == 1'000'000'000LL);
        CHECK(inner.watertight && inner.volume_mm3 == 216'000'000LL);
        CHECK(geometry::manifold_verify_watertight(outer));

        const auto hollowed = geometry::manifold_boolean_csg(outer, inner, geometry::ManifoldBoolOp::Difference);
        CHECK_MSG(hollowed.watertight && std::abs(hollowed.volume_mm3 - 784'000'000LL) <= 1'000LL,
                  "Manifold Difference must yield exact hollowed volume (784,000,000 mm^3)");

        const auto overlap = geometry::manifold_boolean_csg(outer, inner, geometry::ManifoldBoolOp::Intersect);
        CHECK(overlap.watertight && std::abs(overlap.volume_mm3 - 216'000'000LL) <= 1'000LL);

        const auto cyl = geometry::manifold_make_cylinder_mm(Vec3Mm{0, 0, 0}, 500, 200, 150, 16u);
        CHECK(cyl.watertight && cyl.volume_mm3 > 40'000'000LL && cyl.volume_mm3 < 60'000'000LL);

        const AabbMm slab{Vec3Mm{-1'000, 2'000, -1'000}, Vec3Mm{1'000, 3'000, 1'000}};
        const std::array<Vec3Mm, 8> sites{{
            Vec3Mm{-550, 2'250, -520},
            Vec3Mm{480, 2'300, -490},
            Vec3Mm{-490, 2'750, -510},
            Vec3Mm{520, 2'720, -460},
            Vec3Mm{-510, 2'280, 530},
            Vec3Mm{470, 2'260, 510},
            Vec3Mm{-460, 2'740, 490},
            Vec3Mm{540, 2'760, 520},
        }};
        const auto frac_a = geometry::manifold_voronoi_fracture_box(slab, sites, 24u);
        const auto frac_b = geometry::manifold_voronoi_fracture_box(slab, sites, 24u);
        CHECK_MSG(frac_a.all_watertight && frac_a.shards.size() == 8u,
                  "Voronoi fracture must produce 8 watertight shards");
        CHECK_MSG(frac_a.source_volume_mm3 == 4'000'000'000LL &&
                      std::abs(frac_a.shard_volume_sum_mm3 - frac_a.source_volume_mm3) <= 1'000LL,
                  "Voronoi shard volumes must sum to exact source slab volume");
        bool hashes_match = (frac_a.shards.size() == frac_b.shards.size());
        for (std::size_t i = 0; i < frac_a.shards.size() && hashes_match; ++i) {
            if (geometry::hash_manifold_mesh(frac_a.shards[i].mesh) !=
                geometry::hash_manifold_mesh(frac_b.shards[i].mesh)) {
                hashes_match = false;
            }
        }
        CHECK_MSG(hashes_match, "Manifold Voronoi fracture must be bit-identical across repeated runs");

        // Enforce <= 24 shard cap even when > 24 sites are supplied (§9.3)
        std::vector<Vec3Mm> many_sites;
        many_sites.reserve(30u);
        for (int i = 0; i < 30; ++i) {
            const Vec3Mm site{-900 + (i % 6) * 340, 2'150 + ((i / 6) % 5) * 180, -800 + (i % 5) * 380};
            many_sites.push_back(site);
        }
        const auto frac_cap = geometry::manifold_voronoi_fracture_box(slab, many_sites, 30u);
        CHECK(frac_cap.all_watertight && !frac_cap.shards.empty() && frac_cap.shards.size() <= 24u);
    }

    // 3.34 Phase 5E (§9.3.2): Live survey-hammer blow produces <= 24 watertight Voronoi shards in
    // JoltDebrisWorld -> settles -> bakes permanent volume-conserved DepositTalus in Dcal & SparseChunkVolume
    {
        const auto rules_5e = *config::resolve_rule_stack("determinism_reference", seed);
        world::World w_5e = world::World::create(seed, rules_5e);
        runtime::InfiniteWorldStreamer st_5e(seed, 1u, 16u, 320u);
        st_5e.set_attached_world(&w_5e);

        constexpr ChunkCoord3D c_mine_dry{-1, 0, 0};
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        const auto pmine = st_5e.ensure_plan(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z);
        CHECK_MSG(pmine && pmine->archetype == runtime::ChunkArchetype::DelverMine && !pmine->has_water,
                  "3.34: expected fixed chunk {-1,0,0} to be a dry DelverMine");
        st_5e.teleport_to_chunk(c_mine_dry.x, c_mine_dry.y, c_mine_dry.z, lx, ly, lz, false);
        st_5e.flush_streaming();
        {
            world::StructuralSpan sp{};
            sp.id = StableId{0x3340ull, 1ull};
            sp.chunk = c_mine_dry;
            sp.center_mm = Vec3Mm{c_mine_dry.x * kChunkExtentMm + 16'384LL, 12'000LL, 16'384LL};
            sp.rock_unit_id = 2u;
            sp.gsi = 55;
            sp.sigma_ci_mpa = 55;
            sp.density_kg_m3 = 2600;
            sp.span_mm = 7'000;
            sp.arch_thickness_mm = 1'800;
            sp.depth_m = 200;
            sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
            w_5e.Rho.spans.erase(std::remove_if(w_5e.Rho.spans.begin(), w_5e.Rho.spans.end(),
                                                [&](const auto& s) { return s.chunk == c_mine_dry; }),
                                 w_5e.Rho.spans.end());
            w_5e.Rho.spans.push_back(sp);
        }

        // Single named wall excavation blow on marginal span (Work Item 6, zero search loop)
        constexpr float wdx_5e = 0.70710678f, wdz_5e = -0.70710678f;
        constexpr float kMineWallOffsetM = 9.8f;
        const float wx_5e = pmine->hub_lx + wdx_5e * kMineWallOffsetM;
        const float wy_5e = pmine->floor_ly + 1.55f;
        const float wz_5e = pmine->hub_lz + wdz_5e * kMineWallOffsetM;
        runtime::FpsControllerState ctrl{};
        const runtime::HammerStrikeResult collapse_hr =
            st_5e.strike_survey_hammer(wx_5e, wy_5e, wz_5e, wdx_5e, 0.0f, wdz_5e, true, ctrl);
        const bool saw_collapse = collapse_hr.triggered_collapse;
        CHECK_MSG(saw_collapse && collapse_hr.fracture_all_watertight && collapse_hr.fracture_shard_count >= 2u &&
                      collapse_hr.fracture_shard_count <= 24u,
                  "3.34: hammer collapse must spawn 2..24 watertight Voronoi shards");
        CHECK_MSG(std::llabs(collapse_hr.fracture_shard_volume_mm3 - collapse_hr.fracture_source_volume_mm3) <= 24LL &&
                      st_5e.active_fracture_shard_count() == collapse_hr.fracture_shard_count,
                  "3.34: live Voronoi shards must conserve slab volume and populate active Jolt debris");

        runtime::LivingWorldAudioEvents ev{};
        for (int s = 0; s < 240 && st_5e.baked_talus_count() == 0u; ++s) {
            w_5e.Omega.now.ticks += 6'000LL;
            st_5e.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &ev, 0.0f);
        }
        CHECK_MSG(st_5e.baked_talus_count() == 1u && st_5e.active_fracture_cluster_count() == 0u,
                  "3.34: live Jolt fracture shards must settle and bake permanent talus");
        CHECK_MSG(std::llabs(st_5e.last_baked_talus_volume_mm3() - collapse_hr.fracture_shard_volume_mm3) <= 1'000LL,
                  "3.34: baked talus volume must match fractured shard volume within 1 mL (§9.3.2)");
        const std::int64_t baked_dome_mm3 = simulation::structure::dome_volume_mm3(st_5e.last_baked_talus_radius_mm());
        CHECK_MSG(std::llabs(baked_dome_mm3 - collapse_hr.fracture_source_volume_mm3) * 1'000LL <=
                      collapse_hr.fracture_source_volume_mm3 * 5LL,
                  "3.34: baked Dcal DepositTalus radius must conserve slab volume within 0.5% (§9.3.2)");
        bool found_dcal_talus = false;
        const auto edit_it = w_5e.Dcal.sdf_edits.find(c_mine_dry);
        if (edit_it != w_5e.Dcal.sdf_edits.end()) {
            for (const auto& dcal_ed : edit_it->second) {
                if (dcal_ed.kind == geometry::SdfEditKind::DepositTalus &&
                    dcal_ed.radius_mm == st_5e.last_baked_talus_radius_mm()) {
                    found_dcal_talus = true;
                }
            }
        }
        CHECK_MSG(found_dcal_talus, "3.34: attached World::Dcal must record conserved DepositTalus edit");
    }

    // 3.35 Persistent ChunkEvalAccelerator cache coherence across ticks, edits, gate toggle & shift_macro
    {
        runtime::InfiniteWorldStreamer st_a(seed, 1u);
        runtime::InfiniteWorldStreamer st_b(seed, 1u);
        float ax = 16.0f, ay = 10.0f, az = 16.0f;
        float bx = 16.0f, by = 10.0f, bz = 16.0f;
        st_a.teleport_to_chunk(0, 0, 0, ax, ay, az, true);
        st_b.teleport_to_chunk(0, 0, 0, bx, by, bz, true);
        runtime::FpsControllerState ca{}, cb{};
        ca.lantern_lit = true;
        cb.lantern_lit = true;

        // Warm persistent accelerator cache and verify bit-identical multi-tick entity grounding.
        for (int t = 0; t < 12; ++t) {
            st_a.step_living_entities(ax, ay, az, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
            st_b.step_living_entities(bx, by, bz, cb, 0.05f, nullptr, nullptr, nullptr, 0.0f);
        }
        const auto ea = st_a.snapshot_entities();
        const auto eb = st_b.snapshot_entities();
        CHECK_MSG(!ea.empty() && ea.size() == eb.size(), "3.35: entity snapshot counts must match and be non-empty");
        std::size_t mismatch = 0;
        for (std::size_t i = 0; i < std::min(ea.size(), eb.size()); ++i) {
            if (ea[i].id != eb[i].id || ea[i].pos_mm != eb[i].pos_mm || ea[i].vx != eb[i].vx || ea[i].vz != eb[i].vz ||
                ea[i].yaw != eb[i].yaw) {
                ++mismatch;
            }
        }
        CHECK_MSG(mismatch == 0u,
                  "3.35: repeated step_living_entities with persistent terrain accel cache must be bit-identical");

        // Live CarveSphere edit must remain visible after stepping with warm cache.
        const ChunkCoord3D c0{0, 0, 0};
        const float px = ax + 1.0f, py = ay + 0.5f, pz = az;
        const float d_before = st_a.eval_local_sdf(px, py, pz);
        geometry::SdfEditDelta carve{};
        carve.kind = geometry::SdfEditKind::CarveSphere;
        carve.local_center_mm = Vec3Mm{static_cast<std::int64_t>(std::llround(px * 1000.0f)),
                                       static_cast<std::int64_t>(std::llround(py * 1000.0f)),
                                       static_cast<std::int64_t>(std::llround(pz * 1000.0f))};
        carve.radius_mm = 1500;
        st_a.apply_chunk_edit(c0, carve);
        st_a.step_living_entities(ax, ay, az, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
        const float d_after = st_a.eval_local_sdf(px, py, pz);
        CHECK_MSG(d_after >= d_before && d_after > 0.5f,
                  "3.35: CarveSphere edit must immediately be reflected in SDF with warm cache");

        // Portcullis gate toggle must update collision SDF immediately with warm cache.
        const auto p0 = st_a.ensure_plan(0, 0, 0);
        if (p0 && p0->has_portcullis_gate) {
            const float gx = p0->portal_n_u;
            const float gy = p0->floor_ly + 1.5f;
            const float gz = 3.2f;
            st_a.set_portcullis_open_state(c0, false);
            st_a.step_living_entities(ax, ay, az, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
            const float d_closed = st_a.eval_local_collision_sdf(gx, gy, gz);
            st_a.set_portcullis_open_state(c0, true);
            st_a.step_living_entities(ax, ay, az, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
            const float d_open = st_a.eval_local_collision_sdf(gx, gy, gz);
            CHECK_MSG(d_open > d_closed, "3.35: toggling portcullis gate must immediately update collision SDF");
        }

        // Leading out-of-range entities in entities_ must NOT block writeback of active r<=1 entities.
        float cx2 = 16.0f, cy2 = 10.0f, cz2 = 16.0f;
        st_a.teleport_to_chunk(2, 0, 0, cx2, cy2, cz2, true);
        const auto pre_wb = st_a.snapshot_entities();
        const bool has_leading_oor = !pre_wb.empty() && (pre_wb.front().home_chunk == ChunkCoord3D{0, 0, 0});
        for (int t = 0; t < 16; ++t) {
            st_a.step_living_entities(cx2, cy2, cz2, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
        }
        const auto post_wb = st_a.snapshot_entities();
        bool any_r1_moved = false;
        for (const auto& after_e : post_wb) {
            if (!after_e.active) continue;
            const std::int64_t r = std::max({std::llabs(after_e.home_chunk.x - 2), std::llabs(after_e.home_chunk.y),
                                             std::llabs(after_e.home_chunk.z)});
            if (r > 1) continue;
            for (const auto& before_e : pre_wb) {
                if (before_e.id == after_e.id) {
                    if (after_e.pos_mm != before_e.pos_mm || after_e.yaw != before_e.yaw ||
                        after_e.walk_cycle_phase != before_e.walk_cycle_phase) {
                        any_r1_moved = true;
                    }
                    break;
                }
            }
            if (any_r1_moved) break;
        }
        CHECK_MSG(has_leading_oor && any_r1_moved,
                  "3.35: active r<=1 entities must receive writeback even when leading entities are out of range");

        // shift_macro(1,0,0,true) must invalidate terrain accel cache and keep grounding valid.
        st_a.shift_macro(1, 0, 0, true);
        const float d_post_shift = st_a.eval_local_sdf(ax, ay, az);
        st_a.step_living_entities(ax, ay, az, ca, 0.05f, nullptr, nullptr, nullptr, 0.0f);
        const bool shift_ok = std::isfinite(d_post_shift) && (st_a.macro_shift() == MacroCoord{1, 0, 0});
        CHECK_MSG(shift_ok, "3.35: shift_macro must clear terrain accel cache and keep stepping valid");
    }

    // 3.36 Low-tier (A0, 48 meshes): crossing (0,0,0) -> (0,0,-1) must NOT eviction-thrash LOD1/LOD2
    {
        const auto b0 = hardware_tier_budget(HardwareTier::A0);
        runtime::InfiniteWorldStreamer st_a0(seed, 1u, b0.max_cached_chunk_meshes, b0.max_cached_chunk_plans);
        float px = 16.384f, py = 12.4f, pz = 16.384f;
        st_a0.teleport_to_chunk(0, 0, 0, px, py, pz, true);
        render::SceneLightsUbo l_a0{};
        std::vector<render::GpuPresentationVertex> v_a0;
        std::vector<std::uint32_t> i_a0;
        st_a0.build_render_scene(0.1f, px, py, pz, 0.0f, 0.0f, 0.0f, 0.0f, v_a0, i_a0, l_a0);
        CHECK_MSG(st_a0.last_lod_stats().lod2_chunks > 0u,
                  "3.36: A0 (48 meshes) must still build and render LOD2 horizon chunks at origin");
        CHECK(st_a0.cached_mesh_count() <= b0.max_cached_chunk_meshes);

        // Cross into chunk (0,0,-1) via negative local Z
        pz = -1.0f;
        (void)st_a0.update_player(px, py, pz, 0.0f, 0.0f, -1.0f, true);
        CHECK_MSG((st_a0.origin_chunk() == ChunkCoord3D{0, 0, -1}),
                  "3.36: expected player chunk crossing from (0,0,0) to (0,0,-1)");
        CHECK(st_a0.cached_mesh_count() <= b0.max_cached_chunk_meshes);
        const std::uint64_t ev_after_cross = st_a0.evicted_meshes();

        for (int f = 0; f < 10; ++f) {
            (void)st_a0.update_player(px, py, pz, 0.0f, 0.0f, 0.0f, true);
        }
        CHECK_MSG(st_a0.evicted_meshes() == ev_after_cross,
                  "3.36: Low-tier (48 meshes) must have 0 extra evictions after crossing (0,0,0)->(0,0,-1)");
        CHECK(st_a0.cached_mesh_count() <= b0.max_cached_chunk_meshes);
    }

    // 3.37 Commit-barrier O(ready) StreamDirector, 1-chunk async spawn amortization & immutable ChunkPlan upgrade
    {
        // 3.37a: StreamDirector::commit_barrier promotes only ReadyToCommit items and ignores invalidated keys
        world::streaming::StreamDirector sd_cb(256u, 256u);
        sd_cb.begin_frame(1u);
        for (int i = 0; i < 200; ++i) {
            sd_cb.request(
                world::streaming::StreamItemKey{world::streaming::StreamableKind::ChunkPlan, {}, {i, 0, 0}, 0u}, false);
        }
        const auto popped_cb = sd_cb.pop_queued(3u);
        CHECK(popped_cb.size() == 3u);
        if (popped_cb.size() == 3u) {
            sd_cb.mark_ready_to_commit(popped_cb[0], 1024u);
            sd_cb.mark_ready_to_commit(popped_cb[1], 1024u);
            sd_cb.mark_ready_to_commit(popped_cb[2], 1024u);
            sd_cb.invalidate(popped_cb[1]);
            const std::size_t committed1 = sd_cb.commit_barrier();
            CHECK_MSG(committed1 == 2u,
                      "3.37a: expected commit_barrier() == 2 after invalidating 1 of 3 ready items (got " +
                          std::to_string(committed1) + ")");
            CHECK(sd_cb.state_of(popped_cb[0]) == world::streaming::StreamState::Resident);
            CHECK(sd_cb.state_of(popped_cb[1]) == world::streaming::StreamState::Unloaded);
            CHECK(sd_cb.state_of(popped_cb[2]) == world::streaming::StreamState::Resident);
            CHECK(sd_cb.commit_barrier() == 0u);
        }

        // 3.37b: Async commit barrier spawns at most 1 pending chunk per frame (zero burst stall on crossing)
        runtime::InfiniteWorldStreamer st_cb(seed, 1u);
        float cbx = 16.384f, cby = 12.4f, cbz = 16.384f;
        for (std::int64_t dz = -1; dz <= 1; ++dz) {
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0 && dz == 0) continue;
                    (void)st_cb.ensure_plan(dx, dy, dz);
                }
            }
        }
        auto collect_r1_chunks = [](const std::vector<runtime::WorldInteractiveEntity>& ents) {
            std::set<ChunkCoord3D> s;
            for (const auto& e : ents) {
                const std::int64_t r =
                    std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y), std::llabs(e.home_chunk.z)});
                if (r == 1) s.insert(e.home_chunk);
            }
            return s;
        };
        const auto before_r1 = collect_r1_chunks(st_cb.snapshot_entities());
        CHECK_MSG(before_r1.empty(), "3.37b: precondition expected no r==1 chunks spawned yet (already spawned " +
                                         std::to_string(before_r1.size()) + ")");
        (void)st_cb.update_player(cbx, cby, cbz, 0.0f, 0.0f, 0.0f, false);
        const auto after_one_r1 = collect_r1_chunks(st_cb.snapshot_entities());
        std::size_t new_r1 = 0u;
        for (const auto& cc : after_one_r1) {
            if (!before_r1.count(cc)) ++new_r1;
        }
        CHECK_MSG(new_r1 == 1u,
                  "3.37b: async commit barrier must amortize pending spawns to at most 1 chunk per frame (got " +
                      std::to_string(new_r1) + ")");
        st_cb.flush_streaming();
        const auto after_drain_r1 = collect_r1_chunks(st_cb.snapshot_entities());
        CHECK_MSG(after_drain_r1.size() == 26u, "3.37b: flush_streaming must drain all 26 r==1 pending spawns (after=" +
                                                    std::to_string(after_drain_r1.size()) + ")");

        // 3.37c: Immutable ChunkPlan speleothem upgrade on fixed chunk (1,0,0) preserves speleothems_ready
        (void)st_cb.eval_world_sdf_global_mm(Vec3Mm{32'768LL + 16'384LL, 16'384LL, 16'384LL}, nullptr, false);
        const auto p_c1 = st_cb.ensure_plan(1, 0, 0);
        CHECK_MSG(p_c1 != nullptr && p_c1->speleothems_ready,
                  "3.37c: ensure_plan(1,0,0) must return speleothems_ready plan after non-speleothem SDF probe");
    }

    // 3.38 Forced-order async streaming determinism (entities, physics props, render scene)
    {
        auto compare_streamers = [](runtime::InfiniteWorldStreamer& sa, float ax, float ay, float az,
                                    runtime::InfiniteWorldStreamer& sb, float bx, float by, float bz,
                                    const char* label) {
            const auto ea = sa.snapshot_entities();
            const auto eb = sb.snapshot_entities();
            bool ent_ok = !ea.empty() && ea.size() == eb.size();
            for (std::size_t i = 0; ent_ok && i < ea.size(); ++i) {
                if (ea[i].id != eb[i].id || ea[i].pos_mm != eb[i].pos_mm) ent_ok = false;
            }
            CHECK_MSG(ent_ok, std::string(label) + ": entities diverged (ea=" + std::to_string(ea.size()) +
                                  " eb=" + std::to_string(eb.size()) + ")");

            const auto pa = sa.snapshot_physics_props();
            const auto pb = sb.snapshot_physics_props();
            bool prop_ok = !pa.empty() && pa.size() == pb.size();
            for (std::size_t i = 0; prop_ok && i < pa.size(); ++i) {
                if (pa[i].body.id != pb[i].body.id || pa[i].body.pos_mm != pb[i].body.pos_mm) prop_ok = false;
            }
            CHECK_MSG(prop_ok, std::string(label) + ": physics_props diverged (pa=" + std::to_string(pa.size()) +
                                   " pb=" + std::to_string(pb.size()) + ")");

            std::vector<render::GpuPresentationVertex> va, vb;
            std::vector<std::uint32_t> ia, ib;
            render::SceneLightsUbo la{}, lb{};
            sa.build_render_scene(1.0f, ax, ay, az, 0.0f, 0.0f, 0.0f, 0.0f, va, ia, la);
            sb.build_render_scene(1.0f, bx, by, bz, 0.0f, 0.0f, 0.0f, 0.0f, vb, ib, lb);
            CHECK_MSG(!va.empty() && va.size() == vb.size() && ia == ib,
                      std::string(label) + ": render scene diverged (va=" + std::to_string(va.size()) +
                          " vb=" + std::to_string(vb.size()) + " ia=" + std::to_string(ia.size()) +
                          " ib=" + std::to_string(ib.size()) + ")");
        };

        // 3.38a: Forced reversed chunk arrival + cross-hop boundary (0,0,+2) spawned before vs planned after hop
        {
            runtime::InfiniteWorldStreamer st_fwd(seed, 1u);
            runtime::InfiniteWorldStreamer st_rev(seed, 1u);
            float fx = 16.384f, fy = 12.4f, fz = 16.384f;
            float rx = 16.384f, ry = 12.4f, rz = 16.384f;
            st_fwd.teleport_to_chunk(0, 0, 0, fx, fy, fz, false);
            st_rev.teleport_to_chunk(0, 0, 0, rx, ry, rz, false);
            for (std::int64_t dz = -1; dz <= 1; ++dz) {
                for (std::int64_t dy = -1; dy <= 1; ++dy) {
                    for (std::int64_t dx = -1; dx <= 1; ++dx) {
                        (void)st_fwd.ensure_plan(dx, dy, dz);
                    }
                }
            }
            (void)st_fwd.ensure_plan(0, 0, 2);
            for (std::int64_t dz = 1; dz >= -1; --dz) {
                for (std::int64_t dy = 1; dy >= -1; --dy) {
                    for (std::int64_t dx = 1; dx >= -1; --dx) {
                        (void)st_rev.ensure_plan(dx, dy, dz);
                    }
                }
            }
            for (int f = 0; f < 30; ++f) {
                (void)st_fwd.update_player(fx, fy, fz, 0.0f, 0.0f, 0.0f, false);
                (void)st_rev.update_player(rx, ry, rz, 0.0f, 0.0f, 0.0f, false);
            }
            for (int hop = 0; hop < 4; ++hop) {
                fz -= 32.768f;
                rz -= 32.768f;
                (void)st_fwd.update_player(fx, fy, fz, 0.0f, 0.0f, -4.0f, false);
                (void)st_rev.update_player(rx, ry, rz, 0.0f, 0.0f, -4.0f, false);
            }
            (void)st_rev.ensure_plan(0, 0, 2);
            st_fwd.flush_streaming();
            st_rev.flush_streaming();
            compare_streamers(st_fwd, fx, fy, fz, st_rev, rx, ry, rz, "3.38a");
        }

        // 3.38b: Forced fast-flush (4T) vs slow-in-flight (1T) across 4-hop walk
        {
            runtime::InfiniteWorldStreamer st_fast(seed, 4u);
            runtime::InfiniteWorldStreamer st_slow(seed, 1u);
            float fx = 16.384f, fy = 12.4f, fz = 16.384f;
            float sx = 16.384f, sy = 12.4f, sz = 16.384f;
            st_fast.teleport_to_chunk(0, 0, 0, fx, fy, fz, false);
            st_fast.flush_streaming();
            st_slow.teleport_to_chunk(0, 0, 0, sx, sy, sz, false);
            for (int hop = 0; hop < 4; ++hop) {
                fz -= 32.768f;
                sz -= 32.768f;
                (void)st_fast.update_player(fx, fy, fz, 0.0f, 0.0f, -4.0f, false);
                st_fast.flush_streaming();
                (void)st_slow.update_player(sx, sy, sz, 0.0f, 0.0f, -4.0f, false);
            }
            st_slow.flush_streaming();
            compare_streamers(st_fast, fx, fy, fz, st_slow, sx, sy, sz, "3.38b");
        }

        // 3.38c: Forced fast-flush (1T) vs slow-in-flight (2T) across 6 CoW edits
        {
            runtime::InfiniteWorldStreamer st_e1(seed, 1u);
            runtime::InfiniteWorldStreamer st_e2(seed, 2u);
            float x1 = 16.384f, y1 = 12.4f, z1 = 16.384f;
            float x2 = 16.384f, y2 = 12.4f, z2 = 16.384f;
            st_e1.teleport_to_chunk(0, 0, 0, x1, y1, z1, false);
            st_e1.flush_streaming();
            st_e2.teleport_to_chunk(0, 0, 0, x2, y2, z2, false);
            for (int iter = 0; iter < 6; ++iter) {
                geometry::SdfEditDelta cow_ed{};
                cow_ed.kind = geometry::SdfEditKind::CarveSphere;
                cow_ed.local_center_mm = Vec3Mm{16384 + iter * 256, 12000, 16384};
                cow_ed.radius_mm = 700;
                cow_ed.tick = static_cast<std::int64_t>(iter) + 1LL;
                st_e1.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
                st_e2.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
                (void)st_e1.update_player(x1, y1, z1, 1.0f, 0.0f, 0.0f, false);
                st_e1.flush_streaming();
                (void)st_e2.update_player(x2, y2, z2, 1.0f, 0.0f, 0.0f, false);
            }
            st_e2.flush_streaming();
            compare_streamers(st_e1, x1, y1, z1, st_e2, x2, y2, z2, "3.38c");
        }
    }
}

bool run_async_streaming_stress_loops(int loops, int stop_after_failures) {
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    std::atomic<bool> stop_load{false};
    std::vector<std::thread> load_threads;
    load_threads.reserve(2u);
    for (int t = 0; t < 2; ++t) {
        load_threads.emplace_back([&stop_load, t]() {
            volatile std::uint64_t acc = 0x9E3779B97F4A7C15ULL + static_cast<std::uint64_t>(t);
            while (!stop_load.load(std::memory_order_relaxed)) {
                std::uint64_t x = acc;
                for (int i = 0; i < 4096; ++i) {
                    x ^= x << 13;
                    x ^= x >> 7;
                    x ^= x << 17;
                }
                acc = x;
            }
        });
    }

    auto verify_pair = [](runtime::InfiniteWorldStreamer& sa, float ax, float ay, float az,
                          runtime::InfiniteWorldStreamer& sb, float bx, float by, float bz, const char* tag,
                          int iter_idx) -> bool {
        const auto ea = sa.snapshot_entities();
        const auto eb = sb.snapshot_entities();
        if (ea.empty() || ea.size() != eb.size()) {
            std::cerr << "[FAIL] stress iter " << iter_idx << " " << tag << " entities size ea=" << ea.size()
                      << " eb=" << eb.size() << "\n";
            return false;
        }
        for (std::size_t i = 0; i < ea.size(); ++i) {
            if (ea[i].id != eb[i].id || ea[i].pos_mm != eb[i].pos_mm) {
                std::cerr << "[FAIL] stress iter " << iter_idx << " " << tag << " entity mismatch at " << i << "\n";
                return false;
            }
        }
        const auto pa = sa.snapshot_physics_props();
        const auto pb = sb.snapshot_physics_props();
        if (pa.empty() || pa.size() != pb.size()) {
            std::cerr << "[FAIL] stress iter " << iter_idx << " " << tag << " props size pa=" << pa.size()
                      << " pb=" << pb.size() << "\n";
            return false;
        }
        for (std::size_t i = 0; i < pa.size(); ++i) {
            if (pa[i].body.id != pb[i].body.id || pa[i].body.pos_mm != pb[i].body.pos_mm) {
                std::cerr << "[FAIL] stress iter " << iter_idx << " " << tag << " prop mismatch at " << i << "\n";
                return false;
            }
        }
        std::vector<render::GpuPresentationVertex> va, vb;
        std::vector<std::uint32_t> ia, ib;
        render::SceneLightsUbo la{}, lb{};
        sa.build_render_scene(1.0f, ax, ay, az, 0.0f, 0.0f, 0.0f, 0.0f, va, ia, la);
        sb.build_render_scene(1.0f, bx, by, bz, 0.0f, 0.0f, 0.0f, 0.0f, vb, ib, lb);
        if (va.empty() || va.size() != vb.size() || ia != ib) {
            std::cerr << "[FAIL] stress iter " << iter_idx << " " << tag << " scene mismatch va=" << va.size()
                      << " vb=" << vb.size() << " ia=" << ia.size() << " ib=" << ib.size() << "\n";
            return false;
        }
        return true;
    };

    const auto t_start = std::chrono::steady_clock::now();
    int completed = 0;
    int failures = 0;
    for (int iter = 1; iter <= loops; ++iter) {
        bool ok = true;
        // 3.18: 1T vs 2T CoW edits
        {
            runtime::InfiniteWorldStreamer st_a(seed, 1u);
            runtime::InfiniteWorldStreamer st_b(seed, 2u);
            float ax = 16.384f, ay = 12.4f, az = 16.384f;
            float bx = 16.384f, by = 12.4f, bz = 16.384f;
            st_a.teleport_to_chunk(0, 0, 0, ax, ay, az, false);
            st_b.teleport_to_chunk(0, 0, 0, bx, by, bz, false);
            for (int e = 0; e < 6; ++e) {
                geometry::SdfEditDelta cow_ed{};
                cow_ed.kind = geometry::SdfEditKind::CarveSphere;
                cow_ed.local_center_mm = Vec3Mm{16384 + e * 256, 12000, 16384};
                cow_ed.radius_mm = 700;
                cow_ed.tick = static_cast<std::int64_t>(e) + 1LL;
                st_a.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
                st_b.apply_chunk_edit(ChunkCoord3D{0, 0, 0}, cow_ed);
                (void)st_a.update_player(ax, ay, az, 1.0f, 0.0f, 0.0f, false);
                (void)st_b.update_player(bx, by, bz, 1.0f, 0.0f, 0.0f, false);
            }
            st_a.flush_streaming();
            st_b.flush_streaming();
            if (!verify_pair(st_a, ax, ay, az, st_b, bx, by, bz, "3.18", iter)) ok = false;
        }
        // F.: 1T vs 4T 4-hop walk
        {
            runtime::InfiniteWorldStreamer aw1(seed, 1u);
            runtime::InfiniteWorldStreamer aw4(seed, 4u);
            float x1 = 16.384f, y1 = 12.4f, z1 = 16.384f;
            float x4 = 16.384f, y4 = 12.4f, z4 = 16.384f;
            aw1.teleport_to_chunk(0, 0, 0, x1, y1, z1, false);
            aw4.teleport_to_chunk(0, 0, 0, x4, y4, z4, false);
            for (int hop = 0; hop < 4; ++hop) {
                z1 -= 32.768f;
                z4 -= 32.768f;
                (void)aw1.update_player(x1, y1, z1, 0.0f, 0.0f, -4.0f, false);
                (void)aw4.update_player(x4, y4, z4, 0.0f, 0.0f, -4.0f, false);
            }
            aw1.flush_streaming();
            aw4.flush_streaming();
            if (!verify_pair(aw1, x1, y1, z1, aw4, x4, y4, z4, "F", iter)) ok = false;
        }
        ++completed;
        if (!ok) ++failures;
        if (iter % 20 == 0 || iter == loops) {
            const double elapsed_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start).count();
            std::cout << "STRESS_PROGRESS " << completed << "/" << loops << " failures=" << failures
                      << " elapsed_s=" << elapsed_s << "\n"
                      << std::flush;
        }
        if (stop_after_failures > 0 && failures >= stop_after_failures) {
            break;
        }
    }

    stop_load.store(true, std::memory_order_relaxed);
    for (auto& th : load_threads) {
        if (th.joinable()) th.join();
    }
    std::cout << "STRESS_ASYNC_STREAMING: completed=" << completed << "/" << loops << " failures=" << failures << "\n"
              << std::flush;
    return failures == 0 && completed == loops;
}

} // namespace islwe::tests
