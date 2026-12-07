#include "infinite_world_geom_helpers.hpp"
#include "islwe/platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

ChunkMeshEntry InfiniteWorldStreamer::build_chunk_mesh(std::int64_t cx, std::int64_t cy, std::int64_t cz,
                                                       std::uint8_t lod) {
    const std::uint64_t t_start_us = (lod == 0) ? platform::Platform::monotonic_time_us() : 0u;
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    const auto& self_plan = nb[13];
    const Vec3Mm origin_mm{cx * kChunkExtentMm, cy * kChunkExtentMm, cz * kChunkExtentMm};

    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;
    const float delta_m = (lod == 0) ? 1.024f : ((lod == 1) ? 2.048f : 4.096f);
    const float halo_m = 2.15f * delta_m;

    ChunkEvalAccelerator accel;
    accel.build(nb, Aabb3f{ox - halo_m, oy - halo_m, oz - halo_m, ox + kChunkM + halo_m, oy + kChunkM + halo_m,
                           oz + kChunkM + halo_m});

    std::shared_ptr<const geometry::SparseChunkVolume> edits;
    std::uint64_t edit_epoch = 0ull;
    float water_delta = 0.0f;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        const ChunkCoord3D key{cx, cy, cz};
        if (auto it = sparse_edits_.find(key); it != sparse_edits_.end()) {
            edits = it->second;
        }
        if (auto eit = chunk_edit_epoch_.find(key); eit != chunk_edit_epoch_.end()) {
            edit_epoch = eit->second;
        }
        if (auto wit = sluice_water_deltas_.find(key); wit != sluice_water_deltas_.end()) {
            water_delta = wit->second;
        }
    }

    auto field_fn = [&](Vec3Mm g_mm) -> float {
        float d = accel.eval(static_cast<float>(static_cast<double>(g_mm.x) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.y) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.z) * 0.001));
        if (edits) {
            const Vec3Mm loc{g_mm.x - origin_mm.x, g_mm.y - origin_mm.y, g_mm.z - origin_mm.z};
            if (loc.x >= 0 && loc.x < kChunkExtentMm && loc.y >= 0 && loc.y < kChunkExtentMm && loc.z >= 0 &&
                loc.z < kChunkExtentMm) {
                const auto d_mm = edits->sample_mm(loc, static_cast<std::int64_t>(std::llround(d * 1000.0f)));
                d = static_cast<float>(d_mm) * 0.001f;
            }
        }
        return d;
    };

    auto mat_fn = [&](Vec3Mm g_mm, float /*nx*/, float /*ny*/, float /*nz*/) -> geometry::SurfaceMaterialSample {
        geometry::SurfaceMaterialSample ms{};
        std::uint16_t mid = self_plan->primary_mat_id;
        if (accel.uniform_mat) {
            mid = accel.single_mat_id;
        } else {
            (void)accel.eval(static_cast<float>(static_cast<double>(g_mm.x) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.y) * 0.001),
                             static_cast<float>(static_cast<double>(g_mm.z) * 0.001), &mid);
        }
        ms.mat_id = mid;
        ms.r = self_plan->rock_r;
        ms.g = self_plan->rock_g;
        ms.b = self_plan->rock_b;
        ms.a = self_plan->rock_wet;
        return ms;
    };

    const auto sn = geometry::extract_chunk_surface(ChunkCoord3D{cx, cy, cz}, origin_mm, lod, field_fn, mat_fn);

    ChunkMeshEntry out{};
    out.coord = ChunkCoord3D{cx, cy, cz};
    out.lod = lod;
    out.edit_epoch = edit_epoch;
    out.last_used_frame = frame_counter_.load(std::memory_order_relaxed);
    out.vertices.reserve(sn.vertices.size() + (lod == 0 ? 1800u : 256u));
    out.indices = sn.indices;

    const float lod_u_bias = static_cast<float>(std::min<std::uint8_t>(lod, 2u)) * 20.0f;
    for (const auto& v : sn.vertices) {
        out.vertices.push_back(render::GpuPresentationVertex{v.x, v.y, v.z, v.nx, v.ny, v.nz,
                                                             100.0f + static_cast<float>(v.mat_id) + lod_u_bias, v.ao,
                                                             v.r, v.g, v.b, v.a});
    }

    // Build 6 Frontier Bulkhead Caps (rendered ONLY when an outer chunk's neighbor is not yet resident -> ZERO open
    // holes)
    if (self_plan->portal_w)
        build_portal_bulkhead(out.frontier_caps[0], 0.45f, self_plan->portal_w_v, self_plan->portal_w_u, 0.55f,
                              self_plan->portal_w_r + 1.4f, self_plan->portal_w_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_e)
        build_portal_bulkhead(out.frontier_caps[1], kChunkM - 0.45f, self_plan->portal_e_v, self_plan->portal_e_u,
                              0.55f, self_plan->portal_e_r + 1.4f, self_plan->portal_e_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_down)
        build_portal_bulkhead(out.frontier_caps[2], self_plan->down_shaft_x - ox, 0.45f, self_plan->down_shaft_z - oz,
                              self_plan->down_shaft_r + 1.4f, 0.55f, self_plan->down_shaft_r + 1.4f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_up)
        build_portal_bulkhead(out.frontier_caps[3], self_plan->up_shaft_x - ox, kChunkM - 0.45f,
                              self_plan->up_shaft_z - oz, self_plan->up_shaft_r + 1.4f, 0.55f,
                              self_plan->up_shaft_r + 1.4f, self_plan->rock_r, self_plan->rock_g, self_plan->rock_b,
                              self_plan->primary_mat_id, lod);
    if (self_plan->portal_n)
        build_portal_bulkhead(out.frontier_caps[4], self_plan->portal_n_u, self_plan->portal_n_v, 0.45f,
                              self_plan->portal_n_r + 1.4f, self_plan->portal_n_r + 1.4f, 0.55f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);
    if (self_plan->portal_s)
        build_portal_bulkhead(out.frontier_caps[5], self_plan->portal_s_u, self_plan->portal_s_v, kChunkM - 0.45f,
                              self_plan->portal_s_r + 1.4f, self_plan->portal_s_r + 1.4f, 0.55f, self_plan->rock_r,
                              self_plan->rock_g, self_plan->rock_b, self_plan->primary_mat_id, lod);

    const float loc_fl = self_plan->floor_y - oy;
    const float cx_l = self_plan->hub_cx - ox;
    const float cz_l = self_plan->hub_cz - oz;

    // Grounded 2-Manifold Props across BOTH LOD0 (full detail) & LOD1 (distant silhouettes -> ZERO pop-in)
    if (lod <= 1) {
        auto find_surface_y = [&](float lx, float lz, float start_ly, float dir, float max_d, float& hit_ly) -> bool {
            const float gx = ox + lx, gz = oz + lz;
            float prev = accel.eval(gx, oy + start_ly, gz);
            if (prev >= 0.0f) return false;
            const int max_steps = static_cast<int>(max_d / 0.25f) + 1;
            for (int step = 1; step <= max_steps; ++step) {
                const float s = static_cast<float>(step) * 0.25f;
                if (s > max_d) break;
                const float y_try = start_ly + dir * s;
                const float d = accel.eval(gx, oy + y_try, gz);
                if (d >= 0.0f) {
                    const float t = (d - prev > 1e-4f) ? (-prev / (d - prev)) : 0.5f;
                    hit_ly = (y_try - dir * 0.25f) + dir * (0.25f * std::clamp(t, 0.0f, 1.0f));
                    return true;
                }
                prev = d;
            }
            return false;
        };

        auto near_drop_shaft = [&](float lx, float lz, float margin) -> bool {
            if (self_plan->portal_down) {
                const float dx = (ox + lx) - self_plan->down_shaft_x;
                const float dz = (oz + lz) - self_plan->down_shaft_z;
                if (dx * dx + dz * dz < (self_plan->down_shaft_r + margin) * (self_plan->down_shaft_r + margin))
                    return true;
            }
            if (self_plan->portal_up) {
                const float dx = (ox + lx) - self_plan->up_shaft_x;
                const float dz = (oz + lz) - self_plan->up_shaft_z;
                if (dx * dx + dz * dz < (self_plan->up_shaft_r + margin) * (self_plan->up_shaft_r + margin))
                    return true;
            }
            return false;
        };

        // Climbable shaft ladders anchored cleanly inside rock shaft walls (never freestanding in open chamber air)
        if (self_plan->portal_down) {
            append_shaft_ladder(out.vertices, out.indices,
                                (self_plan->down_shaft_x - ox) + self_plan->down_shaft_r - 0.14f, 0.0f, loc_fl + 0.65f,
                                self_plan->down_shaft_z - oz, lod);
        }
        if (self_plan->portal_up) {
            const float ux_l = (self_plan->up_shaft_x - ox) + self_plan->up_shaft_r - 0.14f;
            const float uz_l = self_plan->up_shaft_z - oz;
            float cy_ceil = loc_fl + 7.2f;
            (void)find_surface_y(self_plan->up_shaft_x - ox - self_plan->up_shaft_r - 0.6f, uz_l, loc_fl + 2.5f, +1.0f,
                                 12.0f, cy_ceil);
            append_shaft_ladder(out.vertices, out.indices, ux_l, cy_ceil - 0.35f, kChunkM, uz_l, lod);
        }

        if (self_plan->archetype == ChunkArchetype::AncientDungeon) {
            for (float px : {-4.4f, 4.4f}) {
                for (float pz : {-4.4f, 4.4f}) {
                    const float x = cx_l + px, z = cz_l + pz;
                    if (near_drop_shaft(x, z, 1.4f)) continue;
                    float fy = loc_fl, cy_hit = loc_fl + 7.2f;
                    if (find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy) &&
                        find_surface_y(x, z, loc_fl + 2.5f, +1.0f, 9.0f, cy_hit)) {
                        append_fluted_column(out.vertices, out.indices, x, fy - 0.15f, cy_hit + 0.15f, z,
                                             self_plan->rock_r, self_plan->rock_g, self_plan->rock_b, lod);
                    }
                }
            }
            if (lod == 0) {
                for (auto [bx_off, bz_off] : std::array<std::pair<float, float>, 2>{{{-3.4f, -3.2f}, {3.4f, 3.2f}}}) {
                    const float x = cx_l + bx_off, z = cz_l + bz_off;
                    float fy = loc_fl;
                    if (!near_drop_shaft(x, z, 1.2f) && find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.0f, fy)) {
                        append_brazier(out.vertices, out.indices, x, fy, z, true);
                    }
                }
                if (!near_drop_shaft(cx_l + 3.4f, cz_l - 3.2f, 1.0f)) {
                    append_box_mesh(out.vertices, out.indices, cx_l + 3.4f, loc_fl + 0.25f, cz_l - 3.2f, 0.65f, 0.26f,
                                    0.65f, 1u, 0.58f, 0.54f, 0.48f, 0.20f);
                }
                // Damp corner bioluminescent fungi & ceiling glowworm threads in ancient dungeon alcoves.
                for (auto [fx_o, fz_o] : std::array<std::pair<float, float>, 2>{{{-6.2f, 5.4f}, {6.2f, -5.4f}}}) {
                    float fy_d = loc_fl;
                    if (!near_drop_shaft(cx_l + fx_o, cz_l + fz_o, 1.4f) &&
                        find_surface_y(cx_l + fx_o, cz_l + fz_o, loc_fl + 2.2f, -1.0f, 3.5f, fy_d)) {
                        append_biolum_mushroom_cluster(out.vertices, out.indices, cx_l + fx_o, fy_d, cz_l + fz_o);
                    }
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::SubterraneanSettlement) {
            if (self_plan->settlement_district_role == 0u) {
                append_settlement_districts(out.vertices, out.indices, cx_l, loc_fl, cz_l, lod);
                if (lod == 0 && !tpl_survey_transit_.verts.empty()) {
                    append_transformed_template(out.vertices, out.indices, tpl_survey_transit_.verts,
                                                tpl_survey_transit_.indices, cx_l + 4.15f, loc_fl + 1.26f, cz_l + 7.2f,
                                                0.45f, 0.0f, 1.25f);
                }
            } else {
                // Multi-chunk East Settlement Annex (1,0,1): Market Terrace, Canal Quay, Granary Silos & Bastion
                // Pillars (§9.3)
                append_box_mesh(out.vertices, out.indices, cx_l, loc_fl - 0.18f, cz_l - 3.6f, 6.2f, 0.24f, 1.6f, 1u,
                                0.56f, 0.52f, 0.45f, 0.18f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l, loc_fl - 0.18f, cz_l + 3.6f, 6.2f, 0.24f, 1.6f, 1u,
                                0.56f, 0.52f, 0.45f, 0.18f, lod);
                for (float px : {-4.8f, 0.0f, 4.8f}) {
                    for (float pz : {-4.4f, 4.4f}) {
                        append_box_mesh(out.vertices, out.indices, cx_l + px, loc_fl + 2.2f, cz_l + pz, 0.42f, 2.3f,
                                        0.42f, 1u, 0.58f, 0.54f, 0.48f, 0.16f, lod);
                    }
                }
                // Terraced fungal-oil granary & market stalls along north/south quays
                append_box_mesh(out.vertices, out.indices, cx_l - 2.6f, loc_fl + 0.65f, cz_l - 4.0f, 1.55f, 0.65f,
                                0.85f, 2u, 0.48f, 0.35f, 0.22f, 0.20f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l + 2.6f, loc_fl + 0.65f, cz_l - 4.0f, 1.55f, 0.65f,
                                0.85f, 2u, 0.46f, 0.33f, 0.20f, 0.20f, lod);
                append_box_mesh(out.vertices, out.indices, cx_l + 1.8f, loc_fl + 1.05f, cz_l + 4.2f, 1.85f, 1.05f,
                                1.05f, 1u, 0.52f, 0.48f, 0.42f, 0.18f, lod);
                if (lod == 0) {
                    append_brazier(out.vertices, out.indices, cx_l - 3.6f, loc_fl, cz_l - 2.4f, true);
                    append_brazier(out.vertices, out.indices, cx_l + 3.6f, loc_fl, cz_l + 2.4f, true);
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::DelverMine) {
            for (float dz : {-4.6f, 0.0f, 4.6f}) {
                const float z = cz_l + dz;
                if (near_drop_shaft(cx_l, z, 1.5f)) continue;
                float fy = loc_fl, cy_hit = loc_fl + 5.2f;
                if (find_surface_y(cx_l, z, loc_fl + 2.2f, -1.0f, 3.5f, fy)) {
                    (void)find_surface_y(cx_l, z, loc_fl + 2.2f, +1.0f, 8.0f, cy_hit);
                    const float bh = std::clamp(cy_hit - fy - 0.15f, 3.6f, 5.4f);
                    append_mine_shoring_bent(out.vertices, out.indices, cx_l, fy, z, 3.5f, bh, lod);
                }
            }
            if (lod <= 1) {
                float rail_lx = cx_l;
                if (self_plan->portal_down &&
                    std::fabs((ox + rail_lx) - self_plan->down_shaft_x) < self_plan->down_shaft_r + 1.4f) {
                    rail_lx = (self_plan->down_shaft_x - ox) + ((ox + cx_l >= self_plan->down_shaft_x)
                                                                    ? (self_plan->down_shaft_r + 1.5f)
                                                                    : -(self_plan->down_shaft_r + 1.5f));
                }
                // Graded timber sleepers + two unbroken continuous 12.0m forged-steel haulage rails.
                append_box_mesh(out.vertices, out.indices, rail_lx - 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f,
                                3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                append_box_mesh(out.vertices, out.indices, rail_lx + 0.56f, loc_fl + 0.22f, cz_l, 0.045f, 0.065f, 6.0f,
                                3u, 0.58f, 0.61f, 0.66f, 0.14f, lod);
                if (lod == 0) {
                    for (int tie = 0; tie <= 12; ++tie) {
                        const float dz = -5.8f + static_cast<float>(tie) * 0.95f;
                        if (dz > 5.8f) break;
                        append_box_mesh(out.vertices, out.indices, rail_lx, loc_fl + 0.02f, cz_l + dz, 0.92f, 0.15f,
                                        0.11f, 2u, 0.38f, 0.27f, 0.18f, 0.30f);
                    }
                }
            }
        } else if (self_plan->archetype == ChunkArchetype::CrystalRift ||
                   self_plan->archetype == ChunkArchetype::SeleniteGeode) {
            const std::array<std::array<float, 6>, 4> cspecs = {{
                {3.0f, -2.5f, 1.25f, 0.42f, 0.88f, 1.42f},
                {-3.8f, 2.8f, 1.10f, 0.82f, 0.52f, 1.45f},
                {1.2f, 4.2f, 0.85f, 0.34f, 0.96f, 1.32f},
                {-4.5f, -3.6f, 0.95f, 0.55f, 0.78f, 1.40f},
            }};
            for (std::size_t i = 0; i < cspecs.size(); ++i) {
                const float x = cx_l + cspecs[i][0], z = cz_l + cspecs[i][1];
                float fy = loc_fl;
                if (!near_drop_shaft(x, z, 1.2f) && find_surface_y(x, z, loc_fl + 2.5f, -1.0f, 4.5f, fy)) {
                    append_crystal_cluster(out.vertices, out.indices, x, fy, z, cspecs[i][2], cspecs[i][3],
                                           cspecs[i][4], cspecs[i][5], static_cast<float>(i) * 1.4f, lod);
                }
            }
        }

        if (self_plan->archetype == ChunkArchetype::SeleniteGeode) {
            // Giant hydrothermal spanning selenite megacrystal beams (§7.4 #8)
            append_tilted_crystal(out.vertices, out.indices, cx_l - 3.5f, loc_fl - 0.3f, cz_l - 2.0f, 0.44f, 7.2f,
                                  0.55f, 0.28f, 0.88f, 0.94f, 1.18f, lod);
            append_tilted_crystal(out.vertices, out.indices, cx_l + 3.2f, loc_fl - 0.3f, cz_l + 2.4f, 0.38f, 6.4f,
                                  -0.48f, -0.32f, 0.84f, 0.92f, 1.15f, lod);
        }

        // Conductive bioluminescent floor mycelial cord webs (§10.2 #4 — organic swept-tube rhizomorph tendrils)
        if (lod == 0 && !tpl_mycelial_cord_.verts.empty()) {
            for (std::size_t mwi = 0; mwi < self_plan->mycelial_webs.size(); ++mwi) {
                const auto& mw = self_plan->mycelial_webs[mwi];
                const float mx_l = mw[0] - ox, mz_l = mw[2] - oz;
                float mfy = loc_fl;
                if (find_surface_y(mx_l, mz_l, loc_fl + 2.0f, -1.0f, 3.2f, mfy)) {
                    append_transformed_template(out.vertices, out.indices, tpl_mycelial_cord_.verts,
                                                tpl_mycelial_cord_.indices, mx_l, mfy + 0.01f, mz_l,
                                                static_cast<float>(mwi) * 1.1f, 0.0f, 1.35f, 0.45f, 1.25f, 1.05f);
                }
            }
        }

        if (self_plan->archetype != ChunkArchetype::AncientDungeon &&
            self_plan->archetype != ChunkArchetype::SubterraneanSettlement) {
            const std::uint32_t s_max = (lod == 0) ? 9u : 4u;
            for (std::uint32_t si = 0; si < s_max; ++si) {
                const float ang = deterministic_unit(cx, cy, cz, 200u + si) * 2.0f * kPiF;
                const float dist = 3.0f + deterministic_unit(cx, cy, cz, 210u + si) * 6.0f;
                const float x = cx_l + det_cos_f(ang) * dist;
                const float z = cz_l + det_sin_f(ang) * dist;
                if (near_drop_shaft(x, z, 1.4f)) continue;

                float cy_hit = 0.0f;
                const bool has_ceil = find_surface_y(x, z, loc_fl + 2.8f, +1.0f, 9.5f, cy_hit);
                float fy_hit = 0.0f;
                const bool has_flr = find_surface_y(x, z, loc_fl + 2.8f, -1.0f, 5.2f, fy_hit);

                if (si == 5u && has_ceil && has_flr && (cy_hit - fy_hit) < 7.8f) {
                    // Joined floor-to-ceiling calcite column (§7.4 #3).
                    append_fluted_column(out.vertices, out.indices, x, fy_hit - 0.25f, cy_hit + 0.25f, z,
                                         self_plan->rock_r * 1.08f, self_plan->rock_g * 1.06f, self_plan->rock_b, lod);
                    continue;
                }

                if (has_ceil) {
                    if (si == 6u && lod == 0) {
                        // Inclined translucent ceiling calcite "bacon-rind" drapery (§7.4 #4).
                        append_ceiling_drapery(out.vertices, out.indices, x, cy_hit, z, ang, 1.65f, 2.2f,
                                               self_plan->rock_r * 1.15f, self_plan->rock_g * 1.12f,
                                               self_plan->rock_b * 1.05f);
                    } else if (si >= 7u && lod == 0) {
                        // Starry ceiling Arachnocampa snare_glowworm colony (§10.2 #9).
                        for (int gw = 0; gw < 4; ++gw) {
                            const float gx_o = (static_cast<float>(gw & 1) - 0.5f) * 0.65f;
                            const float gz_o = (static_cast<float>(gw >> 1) - 0.5f) * 0.65f;
                            const float sl = 0.75f + 0.35f * static_cast<float>(gw);
                            append_box_mesh(out.vertices, out.indices, x + gx_o, cy_hit - sl * 0.5f, z + gz_o, 0.012f,
                                            sl * 0.5f, 0.012f, 6u, 0.22f, 1.35f, 1.55f, 0.90f);
                            append_box_mesh(out.vertices, out.indices, x + gx_o, cy_hit - 0.06f, z + gz_o, 0.045f,
                                            0.045f, 0.045f, 6u, 0.35f, 1.85f, 1.95f, 0.95f);
                        }
                    } else {
                        const float slen = 1.1f + deterministic_unit(cx, cy, cz, 220u + si) * 2.0f;
                        append_stalactite(out.vertices, out.indices, x, cy_hit, z, slen, 0.24f + slen * 0.07f,
                                          self_plan->rock_r * 1.06f, self_plan->rock_g * 1.04f,
                                          self_plan->rock_b * 0.98f, lod);
                    }
                }
                if (has_flr && si < 6u) {
                    const bool dry_spot = !self_plan->has_water || (fy_hit > (self_plan->water_y - oy) - 0.12f);
                    if ((si == 0u || si == 2u || si == 4u) && lod == 0 && dry_spot) {
                        if (self_plan->archetype == ChunkArchetype::AbyssalVentChamber && si == 0u) {
                            append_vent_tubeworm_colony(out.vertices, out.indices, x, fy_hit, z, lod);
                        } else {
                            append_biolum_mushroom_cluster(out.vertices, out.indices, x, fy_hit, z);
                        }
                    } else if (si < 4u) {
                        const float sh = 0.9f + deterministic_unit(cx, cy, cz, 230u + si) * 1.9f;
                        append_stalagmite(out.vertices, out.indices, x, fy_hit, z, sh, 0.26f + sh * 0.08f,
                                          self_plan->rock_r * 1.04f, self_plan->rock_g * 1.00f,
                                          self_plan->rock_b * 0.94f, lod);
                    }
                }
            }
        }
    }

    // =========================================================================
    // Gap-Free Radial-Snapped Shoreline-Welded Water + 3D Flooded-Hole Waterfalls.
    //   1. Penetrates +2.65 m inside solid rock walls & sloped floors -> 0.000 mm shoreline gap.
    //   2. Snaps straddling vertices onto exact circle r = R_stitch around flooded drop holes -> ZERO square cutouts.
    //   3. Stitches seamless 3D polar annular meniscus + cylindrical plunging waterfall down flooded shafts.
    // =========================================================================
    const float w_tag = 105.0f + lod_u_bias;
    const float wy_l = (self_plan->water_y + water_delta) - oy;
    if (self_plan->has_water) {
        const int w_grid = (lod == 0) ? 28 : ((lod == 1) ? 10 : 4);
        const float step = kChunkM / static_cast<float>(w_grid);
        const float dsx_l = self_plan->down_shaft_x - ox;
        const float dsz_l = self_plan->down_shaft_z - oz;
        const bool has_flooded_hole = self_plan->portal_down;
        const float r_stitch = has_flooded_hole ? (self_plan->down_shaft_r + 1.95f) : -1.0f;

        auto snap_hole_vtx = [&](float& vx, float& vz) noexcept {
            if (!has_flooded_hole) return;
            const float dx = vx - dsx_l, dz = vz - dsz_l;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (r < r_stitch) {
                if (r > 1e-4f) {
                    vx = dsx_l + dx * (r_stitch / r);
                    vz = dsz_l + dz * (r_stitch / r);
                } else {
                    vx = dsx_l + r_stitch;
                    vz = dsz_l;
                }
            }
        };

        for (int gz = 0; gz < w_grid; ++gz) {
            const float z0_raw = static_cast<float>(gz) * step;
            const float z1_raw = z0_raw + step;
            for (int gx = 0; gx < w_grid; ++gx) {
                const float x0_raw = static_cast<float>(gx) * step;
                const float x1_raw = x0_raw + step;

                if (has_flooded_hole) {
                    const float r00 = std::hypot(x0_raw - dsx_l, z0_raw - dsz_l);
                    const float r10 = std::hypot(x1_raw - dsx_l, z0_raw - dsz_l);
                    const float r11 = std::hypot(x1_raw - dsx_l, z1_raw - dsz_l);
                    const float r01 = std::hypot(x0_raw - dsx_l, z1_raw - dsz_l);
                    if (r00 < r_stitch && r10 < r_stitch && r11 < r_stitch && r01 < r_stitch) {
                        continue; // Strictly inside polar waterfall collar.
                    }
                }

                float p0x = x0_raw, p0z = z0_raw;
                snap_hole_vtx(p0x, p0z);
                float p1x = x1_raw, p1z = z0_raw;
                snap_hole_vtx(p1x, p1z);
                float p2x = x1_raw, p2z = z1_raw;
                snap_hole_vtx(p2x, p2z);
                float p3x = x0_raw, p3z = z1_raw;
                snap_hole_vtx(p3x, p3z);
                const float xm = 0.25f * (p0x + p1x + p2x + p3x);
                const float zm = 0.25f * (p0z + p1z + p2z + p3z);

                // Include quad whenever ANY corner/center is inside void or <= 2.65m into surrounding rock.
                const float d_c =
                    std::min({accel.eval(ox + xm, oy + wy_l, oz + zm), accel.eval(ox + p0x, oy + wy_l, oz + p0z),
                              accel.eval(ox + p1x, oy + wy_l, oz + p1z), accel.eval(ox + p2x, oy + wy_l, oz + p2z),
                              accel.eval(ox + p3x, oy + wy_l, oz + p3z)});
                if (d_c > 2.65f) continue;

                // Top water surface
                const auto wb = static_cast<std::uint32_t>(out.water_vertices.size());
                out.water_vertices.push_back({p0x, wy_l, p0z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p1x, wy_l, p1z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p2x, wy_l, p2z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_vertices.push_back({p3x, wy_l, p3z, 0, 1, 0, w_tag, 0.95f, 0.12f, 0.36f, 0.44f, 0.08f});
                out.water_indices.push_back(wb + 0);
                out.water_indices.push_back(wb + 1);
                out.water_indices.push_back(wb + 2);
                out.water_indices.push_back(wb + 0);
                out.water_indices.push_back(wb + 2);
                out.water_indices.push_back(wb + 3);

                // Underside Snell's-window water surface (viewed when diving underwater)
                if (lod <= 1) {
                    const auto ub = static_cast<std::uint32_t>(out.water_vertices.size());
                    out.water_vertices.push_back(
                        {p0x, wy_l - 0.01f, p0z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p1x, wy_l - 0.01f, p1z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p2x, wy_l - 0.01f, p2z, 0, -1, 0, w_tag, 0.90f, 0.12f, 0.42f, 0.52f, 0.08f});
                    out.water_vertices.push_back(
                        {p3x, wy_l - 0.01f, p3z, 0, -1, 0, w_tag, 0.90f, 0.14f, 0.42f, 0.52f, 0.08f});
                    out.water_indices.push_back(ub + 0);
                    out.water_indices.push_back(ub + 2);
                    out.water_indices.push_back(ub + 1);
                    out.water_indices.push_back(ub + 0);
                    out.water_indices.push_back(ub + 3);
                    out.water_indices.push_back(ub + 2);
                }
            }
        }

        // Stitch continuous 3D polar waterfall collar & plunging shaft curtain for flooded holes.
        if (has_flooded_hole) {
            append_polar_waterfall_collar(out.water_vertices, out.water_indices, dsx_l, dsz_l, wy_l,
                                          self_plan->down_shaft_r, r_stitch, w_tag, lod);
        }
    }

    // If chunk above (cx, cy + 1, cz) is flooded with an open downward shaft, cascade its 3D waterfall column into this
    // room.
    if (self_plan->portal_up && nb[16] && nb[16]->has_water && nb[16]->portal_down) {
        const float usx_l = self_plan->up_shaft_x - ox;
        const float usz_l = self_plan->up_shaft_z - oz;
        const float y_fall_bot = self_plan->has_water ? wy_l : (loc_fl - 0.10f);
        append_incoming_waterfall_column(out.water_vertices, out.water_indices, usx_l, usz_l, y_fall_bot,
                                         kChunkM + 0.30f, std::max(1.15f, self_plan->up_shaft_r - 0.35f), w_tag, lod);
    }

    if (lod == 0) {
        const std::uint64_t dt_us = platform::Platform::monotonic_time_us() - t_start_us;
        last_lod0_mesh_ms_.store(static_cast<float>(dt_us) * 0.001f, std::memory_order_relaxed);
    }
    return out;
}

void InfiniteWorldStreamer::evict_lru_locked() {
    auto is_protected = [&](const MeshKey& mk) -> bool {
        const std::int64_t adx = std::llabs(mk.c.x - origin_chunk_.x);
        const std::int64_t ady = std::llabs(mk.c.y - origin_chunk_.y);
        const std::int64_t adz = std::llabs(mk.c.z - origin_chunk_.z);
        const std::int64_t r = std::max({adx, ady, adz});
        if (mk.lod == 0) return r <= 1;
        if (mk.lod == 1) return r == 2 && max_cached_meshes_ >= 140u;
        return false;
    };

    while (meshes_.size() > max_cached_meshes_) {
        auto victim = meshes_.end();
        for (auto it = meshes_.begin(); it != meshes_.end(); ++it) {
            if (is_protected(it->first)) continue;
            if (victim == meshes_.end() || it->second->last_used_frame < victim->second->last_used_frame) {
                victim = it;
            }
        }
        if (victim == meshes_.end()) break;
        meshes_.erase(victim);
        evicted_meshes_.fetch_add(1u, std::memory_order_relaxed);
    }

    while (plans_.size() > max_cached_plans_) {
        auto victim = plans_.end();
        for (auto it = plans_.begin(); it != plans_.end(); ++it) {
            const std::int64_t r =
                std::max({std::llabs(it->first.x - origin_chunk_.x), std::llabs(it->first.y - origin_chunk_.y),
                          std::llabs(it->first.z - origin_chunk_.z)});
            if (r <= 1) continue;
            if (victim == plans_.end() || it->second->last_used_frame < victim->second->last_used_frame) {
                victim = it;
            }
        }
        if (victim == plans_.end()) break;
        plans_.erase(victim);
    }
}

bool InfiniteWorldStreamer::update_player(float& lx_m, float& ly_m, float& lz_m, float vx_mps, float vy_mps,
                                          float vz_mps, bool synchronous_fill) {
    const std::uint64_t fnum = frame_counter_.fetch_add(1u, std::memory_order_relaxed) + 1u;
    double dx = lx_m, dy = ly_m, dz = lz_m;
    ChunkCoord3D cur_origin{};
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        cur_origin = origin_chunk_;
    }
    const auto reb = rebase_origin(cur_origin, dx, dy, dz);
    if (reb.rebased) {
        lx_m = static_cast<float>(dx);
        ly_m = static_cast<float>(dy);
        lz_m = static_cast<float>(dz);
        {
            std::lock_guard<std::mutex> lk(cache_mtx_);
            origin_chunk_ = cur_origin;
        }
        rebase_events_.fetch_add(1u, std::memory_order_relaxed);
    }

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (auto& m : ready_queue_) {
            const MeshKey mk{m->coord, m->lod};
            in_flight_.erase(mk);
            const auto eit = chunk_edit_epoch_.find(m->coord);
            const std::uint64_t cur_ep = (eit != chunk_edit_epoch_.end()) ? eit->second : 0ull;
            if (m->edit_epoch == cur_ep) {
                meshes_[mk] = std::move(m);
            }
        }
        ready_queue_.clear();
        flush_pending_spawns_locked();
        evict_lru_locked();
    }

    director_.begin_frame(fnum);
    world::streaming::PrefetchQuery pq{};
    pq.origin_chunk = cur_origin;
    pq.vel_x_mps = vx_mps;
    pq.vel_y_mps = vy_mps;
    pq.vel_z_mps = vz_mps;
    pq.include_megachamber_lod1 = true;
    (void)director_.prefetch(pq);

    struct MissingReq {
        MeshKey mk;
        int dy_abs;
        int dist2;
    };
    std::vector<MissingReq> missing;
    const int max_shell = (max_cached_meshes_ >= 360u) ? 3 : ((max_cached_meshes_ >= 120u) ? 2 : 1);

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        for (int dz_i = -max_shell; dz_i <= max_shell; ++dz_i) {
            for (int dy_i = -max_shell; dy_i <= max_shell; ++dy_i) {
                for (int dx_i = -max_shell; dx_i <= max_shell; ++dx_i) {
                    const int r = std::max({std::abs(dx_i), std::abs(dy_i), std::abs(dz_i)});
                    const std::uint8_t req_lod = (r <= 1) ? 0u : ((r == 2) ? 1u : 2u);
                    if (req_lod == 2u && std::abs(dy_i) > 2) continue;

                    const ChunkCoord3D c{cur_origin.x + dx_i, cur_origin.y + dy_i, cur_origin.z + dz_i};
                    const MeshKey mk{c, req_lod};
                    if (auto it = meshes_.find(mk); it != meshes_.end()) {
                        it->second->last_used_frame = fnum;
                    } else if (!in_flight_.count(mk)) {
                        const int d2 = dx_i * dx_i + dy_i * dy_i + dz_i * dz_i;
                        missing.push_back({mk, std::abs(dy_i), d2});
                    }
                }
            }
        }
    }

    std::sort(missing.begin(), missing.end(), [](const MissingReq& a, const MissingReq& b) {
        if (a.mk.lod != b.mk.lod) return a.mk.lod < b.mk.lod;
        return a.dist2 < b.dist2;
    });

    if (synchronous_fill) {
        for (const auto& req : missing) {
            const bool fill_now = (req.mk.lod == 0u) || (req.mk.lod == 1u && req.dy_abs <= 1 && req.dist2 <= 8) ||
                                  (req.mk.lod == 2u && req.dy_abs == 0 && req.dist2 <= 10);
            if (fill_now) {
                auto entry =
                    std::make_shared<ChunkMeshEntry>(build_chunk_mesh(req.mk.c.x, req.mk.c.y, req.mk.c.z, req.mk.lod));
                std::lock_guard<std::mutex> lk(cache_mtx_);
                const auto eit = chunk_edit_epoch_.find(req.mk.c);
                const std::uint64_t cur_ep = (eit != chunk_edit_epoch_.end()) ? eit->second : 0ull;
                if (entry->edit_epoch == cur_ep) {
                    meshes_[req.mk] = std::move(entry);
                }
                flush_pending_spawns_locked();
                evict_lru_locked();
            }
        }
    } else if (!missing.empty()) {
        const auto tok = cancel_token_;
        const std::size_t batch = std::min<std::size_t>(12u, missing.size());
        for (std::size_t i = 0; i < batch; ++i) {
            const MeshKey mk = missing[i].mk;
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (in_flight_.count(mk)) continue;
                in_flight_.insert(mk);
            }
            jobs_.enqueue([this, mk, tok]() {
                if (tok && tok->stop_requested()) {
                    std::lock_guard<std::mutex> lk(cache_mtx_);
                    in_flight_.erase(mk);
                    return;
                }
                auto entry = std::make_shared<ChunkMeshEntry>(build_chunk_mesh(mk.c.x, mk.c.y, mk.c.z, mk.lod));
                std::lock_guard<std::mutex> lk(cache_mtx_);
                if (tok && tok->stop_requested()) {
                    in_flight_.erase(mk);
                    return;
                }
                ready_queue_.push_back(std::move(entry));
            });
        }
    }

    director_.commit_barrier();
    (void)director_.evict_to_budget();
    return reb.rebased;
}

void InfiniteWorldStreamer::flush_streaming() {
    jobs_.wait_idle();
    std::lock_guard<std::mutex> lk(cache_mtx_);
    in_flight_.clear();
    for (auto& m : ready_queue_) {
        const auto eit = chunk_edit_epoch_.find(m->coord);
        const std::uint64_t cur_ep = (eit != chunk_edit_epoch_.end()) ? eit->second : 0ull;
        if (m->edit_epoch == cur_ep) {
            meshes_[MeshKey{m->coord, m->lod}] = std::move(m);
        }
    }
    ready_queue_.clear();
    flush_pending_spawns_locked();
    evict_lru_locked();
}

void InfiniteWorldStreamer::teleport_to_chunk(std::int64_t cx, std::int64_t cy, std::int64_t cz, float& lx_m,
                                              float& ly_m, float& lz_m, bool synchronous_fill) {
    flush_streaming();
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        origin_chunk_ = ChunkCoord3D{cx, cy, cz};
    }
    const auto p = ensure_plan(cx, cy, cz);
    const float ox = static_cast<float>(cx) * kChunkM;
    const float oy = static_cast<float>(cy) * kChunkM;
    const float oz = static_cast<float>(cz) * kChunkM;

    lx_m = p->hub_cx - ox;
    lz_m = p->hub_cz - oz;
    if (p->portal_down) {
        const float dx = (ox + lx_m) - p->down_shaft_x;
        const float dz = (oz + lz_m) - p->down_shaft_z;
        if (dx * dx + dz * dz < (p->down_shaft_r + 2.4f) * (p->down_shaft_r + 2.4f)) {
            lx_m = std::clamp(lx_m + ((dx >= 0.0f) ? 4.2f : -4.2f), 9.0f, 23.0f);
            lz_m = std::clamp(lz_m + ((dz >= 0.0f) ? 4.2f : -4.2f), 9.0f, 23.0f);
        }
    }
    float ground_y = p->floor_y - oy;
    const auto nb = gather_neighbors_3x3x3(cx, cy, cz);
    for (int step = 0; step <= 62; ++step) {
        const float y_try = (ground_y + 3.2f) - static_cast<float>(step) * 0.10f;
        if (y_try < ground_y - 3.0f) break;
        if (eval_world_sdf_3d(static_cast<double>(ox + lx_m), static_cast<double>(oy + y_try),
                              static_cast<double>(oz + lz_m), nb) >= 0.0f) {
            ground_y = y_try;
            break;
        }
    }
    if (p->has_water) {
        ground_y = std::max(ground_y, (p->water_y - oy) - 0.35f);
    }
    ly_m = ground_y + 1.68f;
    update_player(lx_m, ly_m, lz_m, 0.0f, 0.0f, 0.0f, synchronous_fill);
}

void InfiniteWorldStreamer::shift_macro(std::int64_t dmx, std::int64_t dmy, std::int64_t dmz) {
    if (cancel_token_) cancel_token_->request_stop();
    jobs_.wait_idle();
    cancel_token_ = std::make_shared<CancellationToken>();
    macro_shift_.x += dmx;
    macro_shift_.y += dmy;
    macro_shift_.z += dmz;
    std::lock_guard<std::mutex> lk(cache_mtx_);
    plans_.clear();
    meshes_.clear();
    spawned_entity_chunks_.clear();
    pending_spawn_chunks_.clear();
    chunk_edit_epoch_.clear();
    sparse_edits_.clear();
    entities_.clear();
    physics_props_.clear();
    shoring_posts_.clear();
    chunk_shoring_count_.clear();
    spark_particles_.clear();
    projectiles_.clear();
    chalk_blazes_.clear();
    guideline_anchors_.clear();
    explored_nodes_.clear();
    has_breadcrumb_ = false;
    beacon_active_ = false;
    beacon_path_mm_.clear();
    beacon_path_length_m_ = 0.0f;
    in_flight_.clear();
    ready_queue_.clear();
}

void InfiniteWorldStreamer::apply_chunk_edit(ChunkCoord3D c, const geometry::SdfEditDelta& delta) {
    const auto nb = gather_neighbors_3x3x3(c.x, c.y, c.z);
    const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
    // Immutable Copy-on-Write snapshot so background mesh workers reading old SparseChunkVolume never race (Part A §2)
    std::shared_ptr<const geometry::SparseChunkVolume> prev_vol;
    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        if (auto it = sparse_edits_.find(c); it != sparse_edits_.end()) {
            prev_vol = it->second;
        }
    }
    auto next_vol = prev_vol ? prev_vol->clone() : std::make_shared<geometry::SparseChunkVolume>();
    next_vol->apply_edit(delta, [&](Vec3Mm local_mm) -> std::int64_t {
        const double gx = static_cast<double>(origin_mm.x + local_mm.x) * 0.001;
        const double gy = static_cast<double>(origin_mm.y + local_mm.y) * 0.001;
        const double gz = static_cast<double>(origin_mm.z + local_mm.z) * 0.001;
        return static_cast<std::int64_t>(std::llround(eval_world_sdf_3d(gx, gy, gz, nb) * 1000.0f));
    });
    std::lock_guard<std::mutex> lk(cache_mtx_);
    sparse_edits_[c] = std::move(next_vol);
    ++chunk_edit_epoch_[c];
    meshes_.erase(MeshKey{c, 0u});
    meshes_.erase(MeshKey{c, 1u});
    meshes_.erase(MeshKey{c, 2u});
}

void InfiniteWorldStreamer::reset_chunk_edits(ChunkCoord3D c, const std::vector<geometry::SdfEditDelta>& edits) {
    std::shared_ptr<const geometry::SparseChunkVolume> next_vol;
    if (!edits.empty()) {
        const auto nb = gather_neighbors_3x3x3(c.x, c.y, c.z);
        const Vec3Mm origin_mm{c.x * kChunkExtentMm, c.y * kChunkExtentMm, c.z * kChunkExtentMm};
        auto built = std::make_shared<geometry::SparseChunkVolume>();
        for (const auto& delta : edits) {
            built->apply_edit(delta, [&](Vec3Mm local_mm) -> std::int64_t {
                const double gx = static_cast<double>(origin_mm.x + local_mm.x) * 0.001;
                const double gy = static_cast<double>(origin_mm.y + local_mm.y) * 0.001;
                const double gz = static_cast<double>(origin_mm.z + local_mm.z) * 0.001;
                return static_cast<std::int64_t>(std::llround(eval_world_sdf_3d(gx, gy, gz, nb) * 1000.0f));
            });
        }
        next_vol = std::move(built);
    }
    std::lock_guard<std::mutex> lk(cache_mtx_);
    if (next_vol) {
        sparse_edits_[c] = std::move(next_vol);
    } else {
        sparse_edits_.erase(c);
    }
    ++chunk_edit_epoch_[c];
    meshes_.erase(MeshKey{c, 0u});
    meshes_.erase(MeshKey{c, 1u});
    meshes_.erase(MeshKey{c, 2u});
}

} // namespace islwe::runtime
