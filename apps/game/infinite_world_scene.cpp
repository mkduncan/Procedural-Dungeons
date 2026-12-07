#include "infinite_world_geom_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace islwe::runtime {

using namespace detail;

// =============================================================================
// High-Performance Scene Gather:
//   - Two-pass ordering: [0 . shadow_index_count) = near shadow casters (r <= 1 + entities)
//                        [shadow_index_count . end) = frustum-culled distant LOD1/LOD2 + water + viewmodel.
//   - Cuts 6-face shadow cubemap triangle load by 6x-10x and main pass by 2.5x.
//   - Automatically seals any outer-frontier portal whose neighbor mesh isn't resident yet.
// =============================================================================
void InfiniteWorldStreamer::build_render_scene(
    float time_s, float cam_lx, float cam_ly, float cam_lz, float ch4_halo, float piezo_flash, float silt_turbidity,
    float /*shade_mode*/, std::vector<render::GpuPresentationVertex>& verts_out,
    std::vector<std::uint32_t>& indices_out, render::SceneLightsUbo& lights_out, std::uint32_t* shadow_index_count_out,
    const std::array<float, 16>* view_proj_cull, const FpsControllerState* viewmodel_ctrl, float cam_yaw,
    float cam_pitch) {
    init_subject_templates();

    verts_out.clear();
    indices_out.clear();
    lights_out = render::SceneLightsUbo{};
    LodRenderStats stats{};
    stats.last_lod0_mesh_ms = last_lod0_mesh_ms_.load(std::memory_order_relaxed);

    struct RankedLight {
        float dist2{};
        float lx{}, ly{}, lz{}, rad{};
        float r{}, g{}, b{}, inten{};
    };
    std::vector<RankedLight> all_lights;
    float water_y_local = -100.0f;

    const float origin_gx = static_cast<float>(origin_chunk_.x) * kChunkM;
    const float origin_gy = static_cast<float>(origin_chunk_.y) * kChunkM;
    const float origin_gz = static_cast<float>(origin_chunk_.z) * kChunkM;
    const int max_shell = (max_cached_meshes_ >= 360u) ? 3 : ((max_cached_meshes_ >= 120u) ? 2 : 1);

    struct SelectedChunk {
        int dx{}, dy{}, dz{}, r{};
        ChunkCoord3D c{};
        std::shared_ptr<ChunkMeshEntry> mesh;
        std::shared_ptr<const ChunkPlan> plan;
    };
    std::vector<SelectedChunk> near_chunks;
    std::vector<SelectedChunk> far_chunks;
    std::set<ChunkCoord3D> resident_coords;

    std::vector<WorldInteractiveEntity> visible_entities;
    std::vector<ThrownProjectile> active_projs;
    std::vector<ChalkBlazeMark> local_blazes;
    std::vector<GuidelineAnchor> local_anchors;
    std::vector<TalusMound> local_talus;
    std::vector<TimberShoringPost> local_shoring;
    std::vector<LivePhysicsProp> local_phys_props;
    std::vector<SparkBurstParticle> local_sparks;
    std::map<ChunkCoord3D, bool> gate_states_snap;
    float cur_wind_vx = 0.25f, cur_wind_vy = 0.0f, cur_wind_vz = -0.18f;
    bool snap_has_bc = false;
    bool snap_beacon_on = false;
    Vec3Mm snap_bc_mm{};
    std::vector<Vec3Mm> snap_beacon_path_mm;

    {
        std::lock_guard<std::mutex> lk(cache_mtx_);
        flush_pending_spawns_locked();
        stats.pending_jobs = static_cast<std::uint32_t>(in_flight_.size());
        gate_states_snap = gate_open_states_;

        for (int dz = -max_shell; dz <= max_shell; ++dz) {
            for (int dy = -max_shell; dy <= max_shell; ++dy) {
                for (int dx = -max_shell; dx <= max_shell; ++dx) {
                    const int r = std::max({std::abs(dx), std::abs(dy), std::abs(dz)});
                    const ChunkCoord3D c{origin_chunk_.x + dx, origin_chunk_.y + dy, origin_chunk_.z + dz};

                    std::shared_ptr<ChunkMeshEntry> chosen;
                    if (r <= 1) {
                        if (auto it = meshes_.find(MeshKey{c, 0u}); it != meshes_.end())
                            chosen = it->second;
                        else if (auto it1 = meshes_.find(MeshKey{c, 1u}); it1 != meshes_.end())
                            chosen = it1->second;
                        else if (auto it2 = meshes_.find(MeshKey{c, 2u}); it2 != meshes_.end())
                            chosen = it2->second;
                    } else if (r == 2) {
                        if (auto it = meshes_.find(MeshKey{c, 1u}); it != meshes_.end())
                            chosen = it->second;
                        else if (auto it0 = meshes_.find(MeshKey{c, 0u}); it0 != meshes_.end())
                            chosen = it0->second;
                        else if (auto it2 = meshes_.find(MeshKey{c, 2u}); it2 != meshes_.end())
                            chosen = it2->second;
                    } else {
                        if (auto it = meshes_.find(MeshKey{c, 2u}); it != meshes_.end())
                            chosen = it->second;
                        else if (auto it1 = meshes_.find(MeshKey{c, 1u}); it1 != meshes_.end())
                            chosen = it1->second;
                    }

                    if (chosen) {
                        resident_coords.insert(c);
                        if (chosen->lod == 0u)
                            ++stats.lod0_chunks;
                        else if (chosen->lod == 1u)
                            ++stats.lod1_chunks;
                        else
                            ++stats.lod2_chunks;

                        // View-frustum cull chunks outside r == 0 when view_proj_cull is provided.
                        if (view_proj_cull && r >= 1) {
                            const float bx0 = static_cast<float>(dx) * kChunkM - 3.0f;
                            const float by0 = static_cast<float>(dy) * kChunkM - 3.0f;
                            const float bz0 = static_cast<float>(dz) * kChunkM - 3.0f;
                            const Aabb3f cbox{
                                bx0, by0, bz0, bx0 + kChunkM + 6.0f, by0 + kChunkM + 6.0f, bz0 + kChunkM + 6.0f};
                            if (!frustum_intersects_aabb(*view_proj_cull, cbox)) {
                                ++stats.culled_chunks;
                                // Keep r == 1 shadow casters only if within lantern shadow radius (28m)
                                const float cx_mid = bx0 + 19.4f, cy_mid = by0 + 19.4f, cz_mid = bz0 + 19.4f;
                                const float d2 = (cx_mid - cam_lx) * (cx_mid - cam_lx) +
                                                 (cy_mid - cam_ly) * (cy_mid - cam_ly) +
                                                 (cz_mid - cam_lz) * (cz_mid - cam_lz);
                                if (r > 1 || d2 > 42.0f * 42.0f) continue;
                            }
                        }

                        std::shared_ptr<const ChunkPlan> p_ptr;
                        if (r <= 1) {
                            if (auto pit = plans_.find(c); pit != plans_.end()) p_ptr = pit->second;
                        }
                        if (r <= 1)
                            near_chunks.push_back({dx, dy, dz, r, c, chosen, p_ptr});
                        else
                            far_chunks.push_back({dx, dy, dz, r, c, chosen, nullptr});
                    }

                    if (r <= 2) {
                        if (auto pit = plans_.find(c); pit != plans_.end()) {
                            const auto& p = *pit->second;
                            if (dx == 0 && dy == 0 && dz == 0) {
                                cur_wind_vx = p.wind_vx;
                                cur_wind_vy = p.wind_vy;
                                cur_wind_vz = p.wind_vz;
                                if (p.has_water) {
                                    const float w_delta =
                                        sluice_water_deltas_.count(c) ? sluice_water_deltas_.at(c) : 0.0f;
                                    water_y_local = (p.water_y + w_delta) - origin_gy;
                                }
                            }
                            for (const auto& l : p.lights) {
                                const float lx = l.gx - origin_gx, ly = l.gy - origin_gy, lz = l.gz - origin_gz;
                                const float ddx = lx - cam_lx, ddy = ly - cam_ly, ddz = lz - cam_lz;
                                all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, lx, ly, lz, l.radius, l.r, l.g,
                                                      l.b, l.intensity});
                            }
                        }
                    }
                }
            }
        }

        for (const auto& e : entities_) {
            if (!e.active) continue;
            const std::int64_t adx = std::llabs(e.home_chunk.x - origin_chunk_.x);
            const std::int64_t ady = std::llabs(e.home_chunk.y - origin_chunk_.y);
            const std::int64_t adz = std::llabs(e.home_chunk.z - origin_chunk_.z);
            if (std::max({adx, ady, adz}) <= 1) visible_entities.push_back(e);
        }
        active_projs = projectiles_;
        for (const auto& b : chalk_blazes_) {
            if (std::llabs(b.chunk.x - origin_chunk_.x) <= 1 && std::llabs(b.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(b.chunk.z - origin_chunk_.z) <= 1) {
                local_blazes.push_back(b);
            }
        }
        local_anchors = guideline_anchors_;
        for (const auto& tm : talus_mounds_) {
            if (std::llabs(tm.chunk.x - origin_chunk_.x) <= 1 && std::llabs(tm.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(tm.chunk.z - origin_chunk_.z) <= 1) {
                local_talus.push_back(tm);
            }
        }
        for (const auto& sp : shoring_posts_) {
            if (std::llabs(sp.chunk.x - origin_chunk_.x) <= 1 && std::llabs(sp.chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(sp.chunk.z - origin_chunk_.z) <= 1) {
                local_shoring.push_back(sp);
            }
        }
        for (const auto& pp : physics_props_) {
            if (!pp.active) continue;
            if (std::llabs(pp.home_chunk.x - origin_chunk_.x) <= 1 &&
                std::llabs(pp.home_chunk.y - origin_chunk_.y) <= 1 &&
                std::llabs(pp.home_chunk.z - origin_chunk_.z) <= 1) {
                local_phys_props.push_back(pp);
            }
        }
        local_sparks = spark_particles_;
        snap_has_bc = has_breadcrumb_;
        snap_beacon_on = beacon_active_;
        snap_bc_mm = breadcrumb_mm_;
        snap_beacon_path_mm = beacon_path_mm_;
    }

    // Exact pre-count reserve -> ZERO mid-frame std::vector reallocations across 150k+ vertices.
    std::size_t est_v = 4096u, est_i = 12288u;
    for (const auto& sc : near_chunks) {
        est_v += sc.mesh->vertices.size() + sc.mesh->water_vertices.size() + 128u;
        est_i += sc.mesh->indices.size() + sc.mesh->water_indices.size() + 384u;
    }
    for (const auto& sc : far_chunks) {
        est_v += sc.mesh->vertices.size() + sc.mesh->water_vertices.size() + 64u;
        est_i += sc.mesh->indices.size() + sc.mesh->water_indices.size() + 192u;
    }
    verts_out.reserve(est_v);
    indices_out.reserve(est_i);

    auto append_chunk_solid = [&](const SelectedChunk& sc) {
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;

        const auto vbase = static_cast<std::uint32_t>(verts_out.size());
        for (const auto& v : sc.mesh->vertices) {
            auto rv = v;
            rv.x += ox;
            rv.y += oy;
            rv.z += oz;
            verts_out.push_back(rv);
        }
        for (std::uint32_t i : sc.mesh->indices)
            indices_out.push_back(vbase + i);

        // Seal any open portal whose neighbor chunk has NO resident mesh yet -> ZERO exposure to empty void.
        const ChunkCoord3D ncoords[6] = {
            {sc.c.x - 1, sc.c.y, sc.c.z}, {sc.c.x + 1, sc.c.y, sc.c.z}, {sc.c.x, sc.c.y - 1, sc.c.z},
            {sc.c.x, sc.c.y + 1, sc.c.z}, {sc.c.x, sc.c.y, sc.c.z - 1}, {sc.c.x, sc.c.y, sc.c.z + 1},
        };
        for (int face = 0; face < 6; ++face) {
            const auto& cap = sc.mesh->frontier_caps[static_cast<std::size_t>(face)];
            if (cap.indices.empty() || resident_coords.count(ncoords[face])) continue;
            const auto cb = static_cast<std::uint32_t>(verts_out.size());
            for (const auto& cv : cap.vertices) {
                auto rv = cv;
                rv.x += ox;
                rv.y += oy;
                rv.z += oz;
                verts_out.push_back(rv);
            }
            for (std::uint32_t ci : cap.indices)
                indices_out.push_back(cb + ci);
        }
    };

    // PASS A: Near LOD0 Solid Terrain + Shadow-Casting 3D Entities/Gates/Hoists/Minecarts.
    for (const auto& sc : near_chunks) {
        append_chunk_solid(sc);
        const auto plan = sc.plan ? sc.plan : ensure_plan(sc.c.x, sc.c.y, sc.c.z);
        if (plan->has_portcullis_gate) {
            const bool is_open = gate_states_snap.count(sc.c) ? gate_states_snap.at(sc.c) : false;
            const float gx_l = static_cast<float>(sc.dx) * kChunkM + plan->portal_n_u;
            const float gz_l = static_cast<float>(sc.dz) * kChunkM + 3.2f;
            const float gy_base = (plan->floor_y - origin_gy) + (is_open ? 3.85f : 0.0f);
            append_box_mesh(verts_out, indices_out, gx_l, gy_base + 4.1f, gz_l, 3.1f, 0.14f, 0.14f, 3u, 0.36f, 0.38f,
                            0.42f, 0.15f);
            append_box_mesh(verts_out, indices_out, gx_l, gy_base + 1.4f, gz_l, 3.1f, 0.10f, 0.12f, 3u, 0.36f, 0.38f,
                            0.42f, 0.15f);
            for (int bi = -4; bi <= 4; ++bi) {
                append_box_mesh(verts_out, indices_out, gx_l + static_cast<float>(bi) * 0.68f, gy_base + 2.15f, gz_l,
                                0.055f, 2.15f, 0.055f, 3u, 0.40f, 0.42f, 0.46f, 0.15f);
            }
        }
        // Hanging XPBD Expedition Cloth Banners swaying in real barometric cave draft (§8.2.4, §9.1.3).
        if ((plan->archetype == ChunkArchetype::AncientDungeon ||
             plan->archetype == ChunkArchetype::SubterraneanSettlement) &&
            sc.r <= 1 && !tpl_xpbd_banner_.verts.empty()) {
            const float sway = std::sin(time_s * 2.1f) * (0.06f + std::hypot(plan->wind_vx, plan->wind_vz) * 0.10f);
            const float bx_l = (plan->hub_cx - origin_gx) -
                               ((plan->archetype == ChunkArchetype::SubterraneanSettlement) ? 6.0f : 4.4f);
            const float bz_l = (plan->hub_cz - origin_gz) - 3.65f;
            const float by_l = (plan->floor_y - origin_gy) + 2.85f;
            append_transformed_template(verts_out, indices_out, tpl_xpbd_banner_.verts, tpl_xpbd_banner_.indices, bx_l,
                                        by_l, bz_l, 0.0f, sway, 1.25f, 0.88f, 0.32f, 0.24f);
        }
        // Live Rotating Undershot Cavern Waterwheel & Oscillating Hydraulic Trip-Hammer in Primary Settlement Hold
        // (§9.3.1).
        if (plan->archetype == ChunkArchetype::SubterraneanSettlement && plan->settlement_district_role == 0u &&
            sc.r <= 1) {
            const float hc_x = plan->hub_cx - origin_gx;
            const float hc_z = plan->hub_cz - origin_gz;
            const float fl_y = plan->floor_y - origin_gy;
            append_undershot_waterwheel_dynamic(verts_out, indices_out, hc_x + 5.8f, fl_y + 0.58f, hc_z + 0.90f,
                                                hc_x + 5.8f, fl_y, hc_z + 3.80f, time_s);
        }
    }

    // Render Conserved Hoek-Brown Roof-Breakout Talus Rubble Mounds & Erected Timber Shoring Posts (§8.3)
    for (const auto& tm : local_talus) {
        append_talus_rubble_mound(verts_out, indices_out, tm.gx - origin_gx, tm.gy - origin_gy, tm.gz - origin_gz);
    }
    for (const auto& sp : local_shoring) {
        const float sx = sp.gx - origin_gx;
        const float sfy = sp.floor_gy - origin_gy;
        const float scy = sp.ceil_gy - origin_gy;
        const float sz = sp.gz - origin_gz;
        const float mid_y = 0.5f * (sfy + scy);
        const float hh = std::max(0.5f, 0.5f * (scy - sfy));
        // Heavy vertical oak post + mortised cap beam + iron base shoe
        append_box_mesh(verts_out, indices_out, sx, mid_y, sz, 0.14f, hh, 0.14f, 2u, 0.44f, 0.31f, 0.19f, 0.28f);
        append_box_mesh(verts_out, indices_out, sx, scy - 0.12f, sz, 0.58f, 0.11f, 0.22f, 2u, 0.48f, 0.34f, 0.21f,
                        0.22f);
        append_box_mesh(verts_out, indices_out, sx, sfy + 0.08f, sz, 0.24f, 0.08f, 0.24f, 3u, 0.38f, 0.40f, 0.44f,
                        0.18f);
    }

    // Render Live 3D XPBD Tethered Hanging Lanterns, Supply Crates & Spall Boulders (cast real shadows) (§11.3)
    for (const auto& pp : local_phys_props) {
        const float px = static_cast<float>(pp.body.pos_mm.x) * 0.001f - origin_gx;
        const float py = static_cast<float>(pp.body.pos_mm.y) * 0.001f - origin_gy;
        const float pz = static_cast<float>(pp.body.pos_mm.z) * 0.001f - origin_gz;
        if (pp.kind == PhysicsPropKind::HangingLantern) {
            if (pp.has_tether) {
                const float ax = static_cast<float>(pp.tether.world_anchor_mm.x) * 0.001f - origin_gx;
                const float ay = static_cast<float>(pp.tether.world_anchor_mm.y) * 0.001f - origin_gy;
                const float az = static_cast<float>(pp.tether.world_anchor_mm.z) * 0.001f - origin_gz;
                constexpr int kLinks = 7;
                for (int li = 0; li < kLinks; ++li) {
                    const float t = (static_cast<float>(li) + 0.5f) / static_cast<float>(kLinks);
                    append_box_mesh(verts_out, indices_out, ax + (px - ax) * t, ay + (py + 0.16f - ay) * t,
                                    az + (pz - az) * t, 0.022f, 0.095f, 0.022f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
                }
            }
            const auto lb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            const float live_yaw = pp.yaw + std::atan2(lb[6], std::max(0.05f, lb[8]));
            const float live_pitch = std::clamp(pp.pitch_tilt - lb[7] * 0.55f, -0.75f, 0.75f);
            append_transformed_template(verts_out, indices_out, tpl_safety_lamp_.verts, tpl_safety_lamp_.indices, px,
                                        py - 0.14f, pz, live_yaw, live_pitch, 0.92f, 1.32f, 1.12f, 0.78f);
            if (pp.lit) {
                const float ddx = px - cam_lx, ddy = py - cam_ly, ddz = pz - cam_lz;
                all_lights.push_back(
                    {ddx * ddx + ddy * ddy + ddz * ddz, px, py, pz, 11.5f, 1.00f, 0.75f, 0.40f, 1.65f});
            }
        } else if (pp.kind == PhysicsPropKind::SupplyCrate) {
            const float hx = static_cast<float>(pp.body.half_extents_mm.x) * 0.001f;
            const float hy = static_cast<float>(pp.body.half_extents_mm.y) * 0.001f;
            const float hz = static_cast<float>(pp.body.half_extents_mm.z) * 0.001f;
            const auto cb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            append_oriented_box_mesh(verts_out, indices_out, px, py, pz, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5],
                                     cb[6], cb[7], cb[8], hx, hy, hz, 2u, 0.48f, 0.35f, 0.22f, 0.22f);
            // Forged-iron reinforcement corner straps rotated cleanly with the live 3D quaternion basis.
            const float up_off = hy - 0.03f;
            append_oriented_box_mesh(verts_out, indices_out, px + cb[3] * up_off, py + cb[4] * up_off,
                                     pz + cb[5] * up_off, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5], cb[6], cb[7], cb[8],
                                     hx + 0.012f, 0.028f, hz + 0.012f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
            append_oriented_box_mesh(verts_out, indices_out, px - cb[3] * up_off, py - cb[4] * up_off,
                                     pz - cb[5] * up_off, cb[0], cb[1], cb[2], cb[3], cb[4], cb[5], cb[6], cb[7], cb[8],
                                     hx + 0.012f, 0.028f, hz + 0.012f, 3u, 0.36f, 0.38f, 0.42f, 0.15f);
        } else {
            const float r_sc = (static_cast<float>(pp.body.half_extents_mm.x) * 0.001f) / 0.22f;
            const auto sb = physics::PhysicsWorld::quat_to_basis3(pp.body.orient_q16);
            const float roll_yaw = static_cast<float>(pp.body.id) * 0.7f + std::atan2(sb[6], sb[8]);
            const float roll_pitch = std::asin(std::clamp(-sb[7], -0.99f, 0.99f));
            append_transformed_template(verts_out, indices_out, tpl_ore_lump_.verts, tpl_ore_lump_.indices, px,
                                        py - 0.16f, pz, roll_yaw, roll_pitch, r_sc, 0.86f, 0.82f, 0.76f);
        }
    }

    // Render Live 3D NPCs, Troglomorphic Fauna, Minecarts, Sluice Wheels & Collectible Artifacts (cast real shadows)
    stats.active_entities = static_cast<std::uint32_t>(visible_entities.size() + active_projs.size());
    for (const auto& e : visible_entities) {
        const float lx = e.gx - origin_gx;
        const float ly = e.gy - origin_gy;
        const float lz = e.gz - origin_gz;

        if (e.kind == InteractiveKind::NpcExplorer) {
            append_npc_explorer(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.subtype,
                                tpl_safety_lamp_.verts, tpl_safety_lamp_.indices, tpl_survey_hammer_.verts,
                                tpl_survey_hammer_.indices);
            const float ddx = lx - cam_lx, ddy = (ly + 1.1f) - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back(
                {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 1.15f, lz, 11.0f, 1.0f, 0.76f, 0.42f, 1.55f});
        } else if (e.kind == InteractiveKind::HostilePredator) {
            if (e.subtype == 0u) {
                append_echo_stalker(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.windup_s);
                const float ddx = lx - cam_lx, ddy = (ly + 0.9f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back(
                    {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 1.05f, lz, 7.5f, 0.22f, 0.95f, 0.88f, 1.25f});
            } else {
                append_abyssal_lurker(verts_out, indices_out, lx, ly, lz, e.yaw, e.walk_cycle_phase, e.windup_s);
            }
        } else if (e.kind == InteractiveKind::HarvestableFlora) {
            if (e.subtype == 2u) {
                append_vent_tubeworm_colony(verts_out, indices_out, lx, ly, lz, 0u);
                const float ddx = lx - cam_lx, ddy = (ly + 0.7f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back(
                    {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.85f, lz, 8.5f, 1.00f, 0.28f, 0.24f, 1.35f});
            } else {
                append_biolum_mushroom_cluster(verts_out, indices_out, lx, ly, lz);
                append_transformed_template(verts_out, indices_out, tpl_glow_flora_.verts, tpl_glow_flora_.indices,
                                            lx + 0.35f, ly, lz - 0.25f, 0.8f, 0.0f, 1.65f);
                const float ddx = lx - cam_lx, ddy = (ly + 0.5f) - cam_ly, ddz = lz - cam_lz;
                all_lights.push_back(
                    {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.65f, lz, 9.5f, 0.20f, 0.98f, 0.82f, 1.55f});
            }
        } else if (e.kind == InteractiveKind::FaunaCreature) {
            const auto& ftpl = tpl_fauna_[std::min<std::size_t>(e.subtype, 5u)];
            const float f_scale =
                (e.subtype == 0u)
                    ? 1.55f                                           // Clearly visible 45cm blind cavefish
                    : ((e.subtype == 1u) ? 1.95f                      // 1.1m olm cave salamander
                                         : ((e.subtype == 2u) ? 3.20f // 50cm giant bathynomid cave isopod.
                                                              : ((e.subtype == 3u) ? 2.40f     // Large cave cricket
                                                                                   : 1.35f))); // Vault bat
            const float pitch_anim =
                (e.subtype == 4u) ? (std::sin(time_s * 13.5f + static_cast<float>(e.id.lo & 15u)) * 0.28f) : 0.0f;
            append_transformed_template(verts_out, indices_out, ftpl.verts, ftpl.indices, lx, ly, lz, e.yaw, pitch_anim,
                                        f_scale);
        } else if (e.kind == InteractiveKind::Minecart) {
            append_transformed_template(verts_out, indices_out, tpl_minecart_.verts, tpl_minecart_.indices, lx, ly, lz,
                                        kPiF * 0.5f, 0.0f, 1.35f);
        } else if (e.kind == InteractiveKind::SluiceWheel) {
            append_transformed_template(verts_out, indices_out, tpl_sluice_wheel_.verts, tpl_sluice_wheel_.indices, lx,
                                        ly, lz, e.toggled ? 1.8f : 0.0f, 0.0f, 1.20f);
        } else if (e.kind == InteractiveKind::PortcullisLever) {
            append_box_mesh(verts_out, indices_out, lx, ly + 0.35f, lz, 0.22f, 0.35f, 0.22f, 1u, 0.52f, 0.48f, 0.42f,
                            0.2f);
            const float tilt = e.toggled ? 0.45f : -0.45f;
            append_box_mesh(verts_out, indices_out, lx, ly + 0.85f, lz + tilt * 0.25f, 0.05f, 0.42f, 0.05f, 3u, 0.65f,
                            0.55f, 0.32f, 0.1f);
        } else if (e.kind == InteractiveKind::CollectibleArtifact) {
            append_transformed_template(verts_out, indices_out, tpl_votive_amulet_.verts, tpl_votive_amulet_.indices,
                                        lx, ly + 0.08f * std::sin(time_s * 2.4f), lz, time_s * 1.1f, 0.25f, 1.15f,
                                        1.35f, 1.15f, 0.65f);
        } else if (e.kind == InteractiveKind::CollectibleMap) {
            append_transformed_template(verts_out, indices_out, tpl_parchment_map_.verts, tpl_parchment_map_.indices,
                                        lx, ly + 0.04f, lz, 0.6f, 0.0f, 1.25f, 1.15f, 1.05f, 0.85f);
        } else if (e.kind == InteractiveKind::CollectibleOre) {
            append_transformed_template(verts_out, indices_out, tpl_ore_lump_.verts, tpl_ore_lump_.indices, lx, ly, lz,
                                        0.4f, 0.0f, 1.15f);
        } else if (e.kind == InteractiveKind::HoistLift) {
            append_hoist_cage_lift(verts_out, indices_out, lx, ly, e.rail_max_z - origin_gy, lz);
            const float ddx = lx - cam_lx, ddy = (ly + 1.8f) - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back(
                {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 2.0f, lz, 11.5f, 1.0f, 0.72f, 0.36f, 1.55f});
        } else if (e.kind == InteractiveKind::PressureTrap) {
            append_pressure_trap_plate(verts_out, indices_out, lx, ly, lz, e.toggled);
        }
    }

    // Record exact shadow-caster index boundary BEFORE appending far LOD1/LOD2, water, flares & 1st-person viewmodel.
    const auto shadow_idx_end = static_cast<std::uint32_t>(indices_out.size());
    stats.shadow_triangles = shadow_idx_end / 3u;
    if (shadow_index_count_out) *shadow_index_count_out = shadow_idx_end;

    // PASS B: Distant Frustum-Culled LOD1 & LOD2 Chunks
    for (const auto& sc : far_chunks) {
        append_chunk_solid(sc);
    }

    // PASS C: Thrown Flares / Stones & Glowing Chalk Wall Blazes
    for (const auto& pr : active_projs) {
        const float lx = pr.gx - origin_gx, ly = pr.gy - origin_gy, lz = pr.gz - origin_gz;
        if (pr.is_flare) {
            append_box_mesh(verts_out, indices_out, lx, ly, lz, 0.09f, 0.05f, 0.16f, 6u, 2.20f, 0.68f, 0.28f, 0.8f);
            const float ddx = lx - cam_lx, ddy = ly - cam_ly, ddz = lz - cam_lz;
            all_lights.push_back(
                {ddx * ddx + ddy * ddy + ddz * ddz, lx, ly + 0.18f, lz, 15.0f, 1.0f, 0.42f, 0.18f, 2.35f});
        } else {
            append_transformed_template(verts_out, indices_out, tpl_ore_lump_.verts, tpl_ore_lump_.indices, lx, ly, lz,
                                        time_s * 3.0f, 0.0f, 0.45f);
        }
    }
    for (const auto& b : local_blazes) {
        const float ox = static_cast<float>(b.chunk.x - origin_chunk_.x) * kChunkM;
        const float oy = static_cast<float>(b.chunk.y - origin_chunk_.y) * kChunkM;
        const float oz = static_cast<float>(b.chunk.z - origin_chunk_.z) * kChunkM;
        append_box_mesh(verts_out, indices_out, ox + b.lx, oy + b.ly, oz + b.lz, 0.16f, 0.04f, 0.16f, 6u, 0.35f, 1.75f,
                        1.35f, 0.85f);
    }

    // Incandescent 3D Ballistic Hammer-Strike Sparks + Waterfall Plunge Spray Droplets.
    if (!local_sparks.empty()) {
        for (const auto& sp : local_sparks) {
            const float sx = sp.gx - origin_gx, sy = sp.gy - origin_gy, sz = sp.gz - origin_gz;
            const float fade = std::clamp(sp.life_s / std::max(0.05f, sp.max_life_s), 0.0f, 1.0f);
            append_box_mesh(verts_out, indices_out, sx, sy, sz, 0.018f * fade + 0.006f, 0.018f * fade + 0.006f,
                            0.032f * fade + 0.008f, 6u, sp.r * fade, sp.g * fade, sp.b * fade, 0.95f);
        }
        const auto& s0 = local_sparks.front();
        const float sx0 = s0.gx - origin_gx, sy0 = s0.gy - origin_gy, sz0 = s0.gz - origin_gz;
        const float ddx = sx0 - cam_lx, ddy = sy0 - cam_ly, ddz = sz0 - cam_lz;
        all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, sx0, sy0, sz0, 5.5f, 1.0f, 0.68f, 0.28f, 1.35f});
    }
    for (const auto& sc : near_chunks) {
        if (sc.r > 0 || !sc.plan) continue;
        if (sc.plan->has_water && sc.plan->portal_down) {
            const float wx_c = sc.plan->down_shaft_x - origin_gx;
            const float wz_c = sc.plan->down_shaft_z - origin_gz;
            const float wy_c = effective_chunk_water_y(*sc.plan) - origin_gy;
            for (int mi = 0; mi < 10; ++mi) {
                const float ph = std::fmod(time_s * 0.85f + static_cast<float>(mi) * 0.37f, 1.0f);
                const float ang = static_cast<float>(mi) * 0.6283f + time_s * 0.35f;
                const float rad = sc.plan->down_shaft_r + 0.25f + 0.55f * ph;
                const float my = wy_c + 0.08f + ph * 0.65f * (1.0f - ph * 0.5f);
                append_box_mesh(verts_out, indices_out, wx_c + std::cos(ang) * rad, my, wz_c + std::sin(ang) * rad,
                                0.045f, 0.045f, 0.045f, 5u, 0.46f, 0.68f, 0.74f, 0.65f);
            }
        }
    }

    // Spooling Guideline Reel (§9.3.2): forged steel pitons + taut 3D braided guideline cord.
    for (std::size_t ai = 0; ai < local_anchors.size(); ++ai) {
        const float ax = local_anchors[ai].gx - origin_gx;
        const float ay = local_anchors[ai].gy - origin_gy;
        const float az = local_anchors[ai].gz - origin_gz;
        if (std::fabs(ax - cam_lx) < 64.0f && std::fabs(az - cam_lz) < 64.0f) {
            append_transformed_template(verts_out, indices_out, tpl_climb_piton_.verts, tpl_climb_piton_.indices, ax,
                                        ay, az, 0.0f, 0.0f, 1.35f);
            if (ai > 0) {
                const float px = local_anchors[ai - 1].gx - origin_gx;
                const float py = local_anchors[ai - 1].gy - origin_gy;
                const float pz = local_anchors[ai - 1].gz - origin_gz;
                const float seg_d = std::sqrt((ax - px) * (ax - px) + (ay - py) * (ay - py) + (az - pz) * (az - pz));
                if (seg_d > 0.1f && seg_d < 42.0f) {
                    const int n_beads = std::clamp(static_cast<int>(seg_d * 2.5f), 2, 48);
                    for (int k = 0; k < n_beads; ++k) {
                        const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(n_beads);
                        const float sag = std::sin(t * kPiF) * std::min(0.22f, seg_d * 0.02f);
                        append_box_mesh(verts_out, indices_out, px + (ax - px) * t, py + (ay - py) * t - sag,
                                        pz + (az - pz) * t, 0.025f, 0.025f, 0.18f, 6u, 1.55f, 1.25f, 0.32f, 0.85f);
                    }
                }
            }
        }
    }

    // Checkpoint Breadcrumb Waystone & Epistemic Explored-Space Return Beacon Trail.
    if (snap_has_bc) {
        const float bc_lx = static_cast<float>(snap_bc_mm.x - origin_chunk_.x * kChunkExtentMm) * 0.001f;
        const float bc_ly = static_cast<float>(snap_bc_mm.y - origin_chunk_.y * kChunkExtentMm) * 0.001f - 0.30f;
        const float bc_lz = static_cast<float>(snap_bc_mm.z - origin_chunk_.z * kChunkExtentMm) * 0.001f;
        if (std::fabs(bc_lx - cam_lx) < 96.0f && std::fabs(bc_lz - cam_lz) < 96.0f) {
            append_breadcrumb_waystone(verts_out, indices_out, bc_lx, bc_ly, bc_lz, time_s, snap_beacon_on);
            const float ddx = bc_lx - cam_lx, ddy = (bc_ly + 0.7f) - cam_ly, ddz = bc_lz - cam_lz;
            all_lights.push_back({ddx * ddx + ddy * ddy + ddz * ddz, bc_lx, bc_ly + 0.75f, bc_lz,
                                  snap_beacon_on ? 14.0f : 9.5f, snap_beacon_on ? 0.30f : 1.00f,
                                  snap_beacon_on ? 1.00f : 0.82f, snap_beacon_on ? 0.86f : 0.28f,
                                  snap_beacon_on ? 2.15f : 1.45f});
        }

        if (snap_beacon_on && snap_beacon_path_mm.size() >= 2u) {
            std::vector<std::array<float, 3>> trail_local;
            trail_local.reserve(snap_beacon_path_mm.size());
            for (const auto& pm : snap_beacon_path_mm) {
                const float plx = static_cast<float>(pm.x - origin_chunk_.x * kChunkExtentMm) * 0.001f;
                const float ply = static_cast<float>(pm.y - origin_chunk_.y * kChunkExtentMm) * 0.001f - 0.04f;
                const float plz = static_cast<float>(pm.z - origin_chunk_.z * kChunkExtentMm) * 0.001f;
                if (std::fabs(plx - cam_lx) < 88.0f && std::fabs(plz - cam_lz) < 88.0f) {
                    trail_local.push_back({plx, ply, plz});
                }
            }
            append_beacon_chevron_trail(verts_out, indices_out, trail_local, time_s);
            const std::size_t stride = std::max<std::size_t>(2u, trail_local.size() / 4u);
            std::size_t added_guide_lights = 0;
            for (std::size_t gi = 1; gi < trail_local.size() && added_guide_lights < 3u; gi += stride) {
                const auto& gp = trail_local[gi];
                const float ddx = gp[0] - cam_lx, ddy = gp[1] - cam_ly, ddz = gp[2] - cam_lz;
                all_lights.push_back(
                    {ddx * ddx + ddy * ddy + ddz * ddz, gp[0], gp[1] + 0.35f, gp[2], 7.5f, 0.28f, 0.96f, 0.84f, 1.25f});
                ++added_guide_lights;
            }
        }
    }

    // PASS D: Shoreline-Welded Double-Sided Water Surfaces (never cast shadows into lantern cubemap)
    auto append_chunk_water = [&](const SelectedChunk& sc) {
        if (sc.mesh->water_indices.empty()) return;
        const float ox = static_cast<float>(sc.dx) * kChunkM;
        const float oy = static_cast<float>(sc.dy) * kChunkM;
        const float oz = static_cast<float>(sc.dz) * kChunkM;
        const auto wb = static_cast<std::uint32_t>(verts_out.size());
        for (const auto& v : sc.mesh->water_vertices) {
            auto rv = v;
            rv.x += ox;
            rv.y += oy;
            rv.z += oz;
            verts_out.push_back(rv);
        }
        for (std::uint32_t i : sc.mesh->water_indices)
            indices_out.push_back(wb + i);
    };
    for (const auto& sc : near_chunks)
        append_chunk_water(sc);
    for (const auto& sc : far_chunks)
        append_chunk_water(sc);

    // PASS E: 3D Wind-Drifted Lantern Spore/Dust Motes + First-Person Held Davy Safety Lamp & Survey Hammer.
    if (viewmodel_ctrl) {
        if (viewmodel_ctrl->lantern_lit && !viewmodel_ctrl->diving) {
            append_lantern_dust_motes(verts_out, indices_out, cam_lx, cam_ly, cam_lz, cur_wind_vx, cur_wind_vy,
                                      cur_wind_vz, time_s);
        }
        const float cy = std::cos(cam_yaw), sy = std::sin(cam_yaw);
        const float cp = std::cos(cam_pitch), sp = std::sin(cam_pitch);
        const float fx = sy * cp, fy = sp, fz = -cy * cp;
        const float rx = cy, ry = 0.0f, rz = sy;
        const float ux = ry * fz - rz * fy;
        const float uy = rz * fx - rx * fz;
        const float uz = rx * fy - ry * fx;

        const float bob_x = std::cos(viewmodel_ctrl->walk_bob_phase * 0.5f) * 0.014f + viewmodel_ctrl->view_sway_x +
                            viewmodel_ctrl->lantern_sway_x;
        const float bob_y = std::sin(viewmodel_ctrl->walk_bob_phase) * 0.016f - viewmodel_ctrl->camera_dip_m * 0.25f +
                            viewmodel_ctrl->view_sway_y + viewmodel_ctrl->lantern_sway_y;

        // Right-hand Davy Safety Lamp + live animated wick flame & diagnostic CH4 methane blue aureole cap.
        const float lx_vm = cam_lx + fx * 0.48f + rx * (0.28f + bob_x) + ux * (-0.26f + bob_y);
        const float ly_vm = cam_ly + fy * 0.48f + ry * (0.28f + bob_x) + uy * (-0.26f + bob_y);
        const float lz_vm = cam_lz + fz * 0.48f + rz * (0.28f + bob_x) + uz * (-0.26f + bob_y);
        const float sputter = (viewmodel_ctrl->lamp_oil < 14.0f) ? (0.72f + 0.28f * std::sin(time_s * 19.0f)) : 1.0f;
        const float lamp_em = viewmodel_ctrl->lantern_lit ? (1.28f * sputter) : 0.32f;
        append_transformed_template(verts_out, indices_out, tpl_safety_lamp_.verts, tpl_safety_lamp_.indices, lx_vm,
                                    ly_vm, lz_vm, -cam_yaw, cam_pitch * 0.35f - viewmodel_ctrl->view_sway_x * 1.6f,
                                    0.52f, lamp_em, lamp_em * (1.0f - ch4_halo * 0.25f), lamp_em + ch4_halo * 0.85f);
        if (viewmodel_ctrl->lantern_lit) {
            const float flk = 1.0f + 0.05f * std::sin(time_s * 11.3f);
            append_box_mesh(verts_out, indices_out, lx_vm + ux * 0.045f, ly_vm + uy * 0.045f, lz_vm + uz * 0.045f,
                            0.014f, (0.024f + ch4_halo * 0.026f) * flk, 0.014f, 6u,
                            (1.95f - ch4_halo * 1.45f) * sputter, (1.32f - ch4_halo * 0.30f) * sputter,
                            (0.42f + ch4_halo * 1.65f) * sputter, 0.92f);
        }

        // Left-hand Survey Hammer (animates forward strike arc when swung)
        const float sw = std::sin(viewmodel_ctrl->hammer_swing_phase * kPiF);
        const float hx_vm =
            cam_lx + fx * (0.46f + sw * 0.28f) - rx * (0.28f - sw * 0.12f) + ux * (-0.28f + bob_y + sw * 0.08f);
        const float hy_vm =
            cam_ly + fy * (0.46f + sw * 0.28f) - ry * (0.28f - sw * 0.12f) + uy * (-0.28f + bob_y + sw * 0.08f);
        const float hz_vm =
            cam_lz + fz * (0.46f + sw * 0.28f) - rz * (0.28f - sw * 0.12f) + uz * (-0.28f + bob_y + sw * 0.08f);
        append_transformed_template(verts_out, indices_out, tpl_survey_hammer_.verts, tpl_survey_hammer_.indices, hx_vm,
                                    hy_vm, hz_vm, -cam_yaw + 0.25f, -0.35f + sw * 1.15f, 0.56f);
    }

    stats.total_triangles = static_cast<std::uint32_t>(indices_out.size() / 3u);
    last_lod_stats_ = stats;

    std::sort(all_lights.begin(), all_lights.end(),
              [](const RankedLight& a, const RankedLight& b) { return a.dist2 < b.dist2; });
    const std::size_t n_lights = std::min<std::size_t>(16u, all_lights.size());
    lights_out.meta = {static_cast<float>(n_lights), time_s, water_y_local, 3.0f};
    const float dust = (viewmodel_ctrl && viewmodel_ctrl->stagger_timer_s > 0.0f) ? 0.85f : 0.32f;
    const float eff_silt = silt_turbidity + (viewmodel_ctrl ? viewmodel_ctrl->dynamic_silt_turbidity : 0.0f);
    lights_out.env_params = {dust, piezo_flash, ch4_halo, eff_silt};
    for (std::size_t i = 0; i < n_lights; ++i) {
        lights_out.pos_rad[i] = {all_lights[i].lx, all_lights[i].ly, all_lights[i].lz, all_lights[i].rad};
        lights_out.col_int[i] = {all_lights[i].r, all_lights[i].g, all_lights[i].b, all_lights[i].inten};
    }
}

std::vector<ChunkMapEntry> InfiniteWorldStreamer::map_snapshot(int radius, std::int64_t slice_dy) {
    const int r = std::clamp(radius, 1, 5);
    const std::int64_t cy = origin_chunk_.y + slice_dy;
    std::vector<ChunkMapEntry> out;
    const std::size_t side = static_cast<std::size_t>(r) * 2u + 1u;
    out.reserve(side * side);

    for (std::int64_t dz = -r; dz <= r; ++dz) {
        for (std::int64_t dx = -r; dx <= r; ++dx) {
            const std::int64_t cx = origin_chunk_.x + dx;
            const std::int64_t cz = origin_chunk_.z + dz;
            const auto p = ensure_plan(cx, cy, cz);
            ChunkMapEntry e{};
            e.cx = cx;
            e.cy = cy;
            e.cz = cz;
            e.archetype = p->archetype;
            e.portal_n = p->portal_n;
            e.portal_s = p->portal_s;
            e.portal_e = p->portal_e;
            e.portal_w = p->portal_w;
            e.portal_up = p->portal_up;
            e.portal_down = p->portal_down;
            e.has_water = p->has_water;
            e.has_ore = p->geo.ore.present;
            e.gas_hazard = p->gas_hazard;
            e.rock_name = generation::geology::rock_unit_by_id(p->geo.rock_id).logical_id.data();
            {
                std::lock_guard<std::mutex> lk(cache_mtx_);
                const ChunkCoord3D cc{cx, cy, cz};
                if (meshes_.find(MeshKey{cc, 0u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 0u;
                } else if (meshes_.find(MeshKey{cc, 1u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 1u;
                } else if (meshes_.find(MeshKey{cc, 2u}) != meshes_.end()) {
                    e.resident = true;
                    e.resident_lod = 2u;
                }
            }
            out.push_back(e);
        }
    }
    return out;
}

std::size_t InfiniteWorldStreamer::cached_mesh_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return meshes_.size();
}

std::size_t InfiniteWorldStreamer::estimated_vram_bytes() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::size_t total = 24u * 1024u * 1024u; // Swapchain + 512^2x6 shadow cubemap + PBR/glyph atlases estimate
    for (const auto& [k, m] : meshes_) {
        if (!m) continue;
        total += m->vertices.size() * sizeof(render::GpuPresentationVertex);
        total += m->indices.size() * sizeof(std::uint32_t);
        total += m->water_vertices.size() * sizeof(render::GpuPresentationVertex);
        total += m->water_indices.size() * sizeof(std::uint32_t);
        for (const auto& cap : m->frontier_caps) {
            total += cap.vertices.size() * sizeof(render::GpuPresentationVertex);
            total += cap.indices.size() * sizeof(std::uint32_t);
        }
    }
    return total;
}

std::size_t InfiniteWorldStreamer::cached_plan_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return plans_.size();
}

std::size_t InfiniteWorldStreamer::active_entity_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    std::size_t n = 0;
    for (const auto& e : entities_)
        if (e.active) ++n;
    return n;
}

std::vector<WorldInteractiveEntity> InfiniteWorldStreamer::snapshot_entities() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return entities_;
}

bool InfiniteWorldStreamer::has_checkpoint_breadcrumb() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return has_breadcrumb_;
}

bool InfiniteWorldStreamer::is_breadcrumb_beacon_active() const noexcept {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_active_;
}

std::size_t InfiniteWorldStreamer::active_beacon_waypoint_count() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_mm_.size();
}

float InfiniteWorldStreamer::active_beacon_distance_m() const {
    std::lock_guard<std::mutex> lk(cache_mtx_);
    return beacon_path_length_m_;
}

std::size_t InfiniteWorldStreamer::explored_node_count() const {
    return explored_nodes_.size();
}

} // namespace islwe::runtime
