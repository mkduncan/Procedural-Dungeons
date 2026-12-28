#include "test_harness.hpp"

#include "infinite_world.hpp"
#include "infinite_world_geom_helpers.hpp"

#include "islwe/config/config.hpp"
#include "islwe/core/checked_math.hpp"
#include "islwe/core/crypto.hpp"
#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"
#include "islwe/generation/constraint_coordinator.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/manifold_adapter.hpp"
#include "islwe/geometry/mesh_verifier.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/navigation/navigation.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/physics/jolt_adapter.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/world/channels.hpp"

#include <algorithm>
#include <array>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <queue>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace islwe::tests {

namespace {

// 4.39 A blind stalker follows the smell the wind brings into its room, and none that blows away from it. The
// player stands still in the dark and leaves no smell of its own.
void smell_on_the_wind() {
    std::size_t stalkers = 0, followed = 0, recorded_o = 0, astray = 0, on_scent = 0, moved_along = 0;
    std::string log_o;
    for (const std::uint64_t world_seed : {42ull, 108ull, 777ull, 2026ull}) {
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
                    std::max({std::llabs(e.home_chunk.x), std::llabs(e.home_chunk.y), std::llabs(e.home_chunk.z)}) <=
                        1) {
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
                if (own >= wo.Hcal.chambers.size() || cases == 1u) continue;
                auto within_reach = [&](ChunkCoord3D c) {
                    const auto there = st_o.ensure_plan(c.x, c.y, c.z);
                    const double x = static_cast<double>(c.x * kChunkExtentMm - e.base_mm.x) +
                                     static_cast<double>(there->hub_lx) * 1000.0;
                    const double z = static_cast<double>(c.z * kChunkExtentMm - e.base_mm.z) +
                                     static_cast<double>(there->hub_lz) * 1000.0;
                    return std::max(std::abs(x), std::abs(z)) < 32'700.0;
                };
                const auto door = std::find_if(wo.Hcal.conduits.begin(), wo.Hcal.conduits.end(), [&](const auto& c) {
                    const std::uint32_t other = (c.node_a == own) ? c.node_b : c.node_a;
                    if ((c.node_a != own && c.node_b != own) || other >= wo.Hcal.chambers.size()) return false;
                    const ChunkCoord3D o = wo.Hcal.chambers[other].chunk;
                    return o.y == e.home_chunk.y && std::max(std::llabs(o.x), std::llabs(o.z)) <= 1 &&
                           std::llabs(o.x - e.home_chunk.x) + std::llabs(o.z - e.home_chunk.z) == 1 && within_reach(o);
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
                for (int step = 0; step < (towards ? 200 : 60); ++step) {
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
                if (now.scent_hold_s <= 0.0f) continue;
                // When the origin of the world moves, the place it walks to moves with it
                ++on_scent;
                st_o.shift_macro(1, 0, 0, true);
                for (const auto& a : st_o.snapshot_entities()) {
                    if (a.id == e.id && a.pos_mm.x != now.pos_mm.x &&
                        a.scent_goal_mm.x - a.pos_mm.x == now.scent_goal_mm.x - now.pos_mm.x) {
                        ++moved_along;
                    }
                }
            }
        }
    }
    const std::string smell_o = std::to_string(stalkers) + " cases, " + std::to_string(followed) +
                                " followed the wind, " + std::to_string(recorded_o) + " believe it, " +
                                std::to_string(astray) + " smelled against the wind; nearer by" + log_o;
    CHECK_MSG(stalkers >= 4u && followed * 4u >= stalkers && recorded_o * 2u == stalkers && astray == 0u,
              "4.39: " + smell_o);
    CHECK_MSG(on_scent >= 2u && moved_along == on_scent, "4.39: the place of the smell moved along with " +
                                                             std::to_string(moved_along) + " of " +
                                                             std::to_string(on_scent));
    std::cout << "[INFO] 4.39 " << smell_o << "; " << on_scent << " still follow it when the origin moves\n";
}

// 4.40 A shut portcullis gate must block every movement the player has (Stand, Crouch, Crawl, Climb, Mantle, Swim,
// Dive) in a box around the gate across 200 seeds without live worlds; opening the gate restores passage.
void shut_gates_are_shut_200_seeds() {
    constexpr std::array<ChunkCoord3D, 4> kProbeChunks = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0},
                                                          ChunkCoord3D{0, 0, 1}, ChunkCoord3D{0, 0, 2}};
    constexpr std::int64_t kCellMm = 250LL;
    constexpr std::int64_t kZMinMm = 200LL;
    constexpr std::int64_t kZMaxMm = 4'200LL;
    constexpr int kNz = static_cast<int>((kZMaxMm - kZMinMm) / kCellMm) + 1; // 17 slices (z=0.2..4.2 m)
    constexpr int kGateIz = static_cast<int>((3'200LL - kZMinMm) / kCellMm); // Exact gate plane z=3.2 m

    std::size_t gated_rooms = 0u;
    std::size_t shut_breached = 0u;
    std::size_t open_tested = 0u;
    std::size_t open_passed = 0u;
    std::string breach_info;

    for (std::uint64_t s = 1ull; s <= 200ull; ++s) {
        runtime::InfiniteWorldStreamer st(seed128_from_u64(s, 0ull), 0u, 4u, 32u);
        for (const ChunkCoord3D& cc : kProbeChunks) {
            const auto plan = st.ensure_plan(cc.x, cc.y, cc.z);
            if (!plan || !plan->has_portcullis_gate) continue;
            const auto north_plan = st.ensure_plan(cc.x, cc.y, cc.z - 1);
            ++gated_rooms;
            const Vec3Mm orig_mm{cc.x * kChunkExtentMm, cc.y * kChunkExtentMm, cc.z * kChunkExtentMm};
            const std::int64_t portal_u_mm = std::llround(static_cast<double>(plan->portal_n_u) * 1000.0);
            std::int64_t gate_lo_x = portal_u_mm - 6'500LL;
            std::int64_t gate_hi_x = portal_u_mm + 6'500LL;
            for (const auto& col : plan->prop_colliders) {
                if (col.is_gate) {
                    gate_lo_x = std::min(gate_lo_x, col.local_mm.x - col.half_extents_mm.x);
                    gate_hi_x = std::max(gate_hi_x, col.local_mm.x + col.half_extents_mm.x);
                    break;
                }
            }
            const std::int64_t x_min_mm = std::max<std::int64_t>(0LL, ((gate_lo_x - 1'500LL) / kCellMm) * kCellMm);
            const std::int64_t x_max_mm =
                std::min<std::int64_t>(kChunkExtentMm - kCellMm, ((gate_hi_x + 1'500LL) / kCellMm + 1LL) * kCellMm);
            const float floor_lo = north_plan ? std::min(plan->floor_ly, north_plan->floor_ly) : plan->floor_ly;
            const float floor_hi = north_plan ? std::max(plan->floor_ly, north_plan->floor_ly) : plan->floor_ly;
            const std::int64_t y_min_mm = std::max<std::int64_t>(
                0LL, ((std::llround(static_cast<double>(floor_lo) * 1000.0) - 1'000LL) / kCellMm) * kCellMm);
            const std::int64_t y_max_mm = std::min<std::int64_t>(
                kChunkExtentMm - 600LL,
                ((std::llround(static_cast<double>(floor_hi) * 1000.0) + 10'500LL) / kCellMm + 1LL) * kCellMm);
            const int kNx = static_cast<int>((x_max_mm - x_min_mm) / kCellMm) + 1;
            const int kNy = static_cast<int>((y_max_mm - y_min_mm) / kCellMm) + 1;

            runtime::InfiniteWorldStreamer::CollisionSurroundings around{};
            around.may_use_prepared = true;
            around.has_box_domain = true;
            around.box_domain_mm =
                AabbMm{Vec3Mm{orig_mm.x + x_min_mm, orig_mm.y + y_min_mm, orig_mm.z + kZMinMm},
                       Vec3Mm{orig_mm.x + x_max_mm, orig_mm.y + y_max_mm + 600LL, orig_mm.z + kZMaxMm}};

            Vec3Mm last_breach_loc{};
            auto box_bfs_crosses = [&](bool gate_open) -> bool {
                st.set_portcullis_open_state(cc, gate_open);
                // Every non-Fly movement mode in PhysicsWorld::move_character requires at least Crawl clearance
                // (h=680 mm, r=320 mm -> margin 160 mm at y+350, y+340, y+560).
                auto eval_cell = [&](int ix, int iy, int iz) -> bool {
                    const std::int64_t gx = orig_mm.x + x_min_mm + static_cast<std::int64_t>(ix) * kCellMm;
                    const std::int64_t gy = orig_mm.y + y_min_mm + static_cast<std::int64_t>(iy) * kCellMm;
                    const std::int64_t gz = orig_mm.z + kZMinMm + static_cast<std::int64_t>(iz) * kCellMm;
                    return st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 350LL, gz}, around) >= 160LL &&
                           st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 560LL, gz}, around) >= 160LL &&
                           st.eval_collision_sdf_mm(Vec3Mm{gx, gy + 340LL, gz}, around) >= 160LL;
                };
                // Any 6-connected path from iz=0 (z=0.2 m) to iz=kNz-1 (z=4.2 m) must cross the gate plane
                // iz=kGateIz (z=3.2 m) through a passable cell. Check the gate plane first; only if a passable
                // cell exists there, run 3D BFS to verify whether its component reaches both z=0.2 m and z=4.2 m.
                std::vector<std::pair<int, int>> plane_open;
                for (int iy = 0; iy < kNy; ++iy) {
                    for (int ix = 0; ix < kNx; ++ix) {
                        if (eval_cell(ix, iy, kGateIz)) plane_open.emplace_back(ix, iy);
                    }
                }
                if (plane_open.empty()) return false;

                // 0 = unknown, 1 = solid, 2 = crawl-passable, 3 = visited
                std::vector<std::uint8_t> state(
                    static_cast<std::size_t>(kNx) * static_cast<std::size_t>(kNy) * static_cast<std::size_t>(kNz), 0u);
                auto lin = [&](int ix, int iy, int iz) -> std::size_t {
                    return (static_cast<std::size_t>(iz) * static_cast<std::size_t>(kNy) +
                            static_cast<std::size_t>(iy)) *
                               static_cast<std::size_t>(kNx) +
                           static_cast<std::size_t>(ix);
                };
                for (int iy = 0; iy < kNy; ++iy) {
                    for (int ix = 0; ix < kNx; ++ix) {
                        state[lin(ix, iy, kGateIz)] = 1u;
                    }
                }
                for (const auto& [px, py] : plane_open) {
                    state[lin(px, py, kGateIz)] = 2u;
                }
                auto cell_passable = [&](int ix, int iy, int iz) -> bool {
                    const std::size_t idx = lin(ix, iy, iz);
                    if (state[idx] >= 2u) return true;
                    if (state[idx] == 1u) return false;
                    const bool ok = eval_cell(ix, iy, iz);
                    state[idx] = ok ? 2u : 1u;
                    return ok;
                };
                static constexpr std::array<std::array<int, 3>, 6> kDirs = {
                    {{{1, 0, 0}}, {{-1, 0, 0}}, {{0, 1, 0}}, {{0, -1, 0}}, {{0, 0, 1}}, {{0, 0, -1}}}};
                std::vector<std::array<int, 3>> q;
                for (const auto& [px, py] : plane_open) {
                    const std::size_t seed_idx = lin(px, py, kGateIz);
                    if (state[seed_idx] == 3u) continue;
                    q.clear();
                    state[seed_idx] = 3u;
                    q.push_back({px, py, kGateIz});
                    bool hit_north = false;
                    bool hit_south = false;
                    for (std::size_t qi = 0; qi < q.size(); ++qi) {
                        const auto cur = q[qi];
                        if (cur[2] == 0) hit_north = true;
                        if (cur[2] == kNz - 1) hit_south = true;
                        if (hit_north && hit_south) {
                            last_breach_loc = Vec3Mm{x_min_mm + static_cast<std::int64_t>(px) * kCellMm,
                                                     y_min_mm + static_cast<std::int64_t>(py) * kCellMm, 3'200LL};
                            return true;
                        }
                        for (const auto& d : kDirs) {
                            const int nx = cur[0] + d[0];
                            const int ny = cur[1] + d[1];
                            const int nz = cur[2] + d[2];
                            if (nx < 0 || nx >= kNx || ny < 0 || ny >= kNy || nz < 0 || nz >= kNz) continue;
                            const std::size_t nidx = lin(nx, ny, nz);
                            if (state[nidx] == 3u) continue;
                            if (cell_passable(nx, ny, nz)) {
                                state[nidx] = 3u;
                                q.push_back({nx, ny, nz});
                            }
                        }
                    }
                }
                return false;
            };

            if (box_bfs_crosses(false)) {
                ++shut_breached;
                if (shut_breached <= 5u) {
                    breach_info += " [seed=" + std::to_string(s) + " chunk=(" + std::to_string(cc.x) + "," +
                                   std::to_string(cc.y) + "," + std::to_string(cc.z) + ") at=(" +
                                   std::to_string(last_breach_loc.x) + "," + std::to_string(last_breach_loc.y) + "," +
                                   std::to_string(last_breach_loc.z) + ")]";
                }
            }
            if (open_tested < 5u) {
                ++open_tested;
                if (box_bfs_crosses(true)) ++open_passed;
            }
        }
    }

    const std::string summary = std::to_string(gated_rooms) +
                                " gated rooms across 200 seeds: " + std::to_string(shut_breached) +
                                " breached while shut, " + std::to_string(open_passed) + "/" +
                                std::to_string(open_tested) + " passable when open" + breach_info;
    CHECK_MSG(gated_rooms >= 40u && shut_breached == 0u && open_passed == open_tested && open_tested >= 5u,
              "4.40: " + summary);

    // Direct controller check on pinned chunk (0, 0, 2) (same seed as 3.32h): walking, crawling, and climbing
    // against the shut gate cannot cross z = 3.2 m; opening the gate lets the player walk straight through.
    {
        constexpr ChunkCoord3D kGateChunk{0, 0, 2};
        runtime::InfiniteWorldStreamer st_ctrl(seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull), 1u, 16u,
                                               320u);
        const auto gp = st_ctrl.ensure_plan(kGateChunk.x, kGateChunk.y, kGateChunk.z);
        CHECK_MSG(gp && gp->has_portcullis_gate, "4.40: expected portcullis in chunk (0,0,2)");
        if (gp && gp->has_portcullis_gate) {
            const float r_use = std::max(3.3f, gp->portal_n_r);
            const float end_y = std::max(gp->floor_ly + 2.2f, gp->portal_n_v);
            const float end_fl = std::max(gp->floor_ly, end_y - r_use * 0.62f);
            float lz = 5.4f;
            const float t_start = std::clamp((gp->hub_lz - lz) / (gp->hub_lz + 3.2f), 0.0f, 1.0f);
            float lx = gp->hub_lx + (gp->portal_n_u - gp->hub_lx) * t_start;
            float ly = gp->floor_ly + (end_fl - gp->floor_ly) * t_start + 1.93f;
            const float dir_x = gp->portal_n_u - gp->hub_lx;
            const float dir_z = -3.2f - gp->hub_lz;
            const float dir_l = std::max(std::hypot(dir_x, dir_z), 1e-3f);
            const float wx = dir_x / dir_l;
            const float wz = dir_z / dir_l;
            st_ctrl.teleport_to_chunk(kGateChunk.x, kGateChunk.y, kGateChunk.z, lx, ly, lz, false);
            st_ctrl.set_portcullis_open_state(kGateChunk, false);
            lx = gp->hub_lx + (gp->portal_n_u - gp->hub_lx) * t_start;
            ly = gp->floor_ly + (end_fl - gp->floor_ly) * t_start + 1.93f;
            lz = 5.4f;
            runtime::FpsControllerState ctrl{};
            ctrl.grounded = true;
            st_ctrl.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
            // Walk, crawl, and jump/climb north along the passage toward z = 0 against the shut gate
            for (int step = 0; step < 120; ++step) {
                const bool crawl = (step >= 40 && step < 80);
                const bool climb = (step >= 80);
                st_ctrl.step_fps_controller(lx, ly, lz, ctrl, wx, wz, 0.0f, false, climb, false, crawl, 1.0f / 60.0f,
                                            0.0f, 0.0f);
            }
            const std::int64_t shut_z_mm =
                st_ctrl.authoritative_character_body().pos.z_mm - kGateChunk.z * kChunkExtentMm;
            CHECK_MSG(shut_z_mm > 3'200LL && shut_z_mm < 4'600LL,
                      "4.40: player must reach and stop at shut portcullis in (0,0,2), z_mm=" +
                          std::to_string(shut_z_mm));

            st_ctrl.set_portcullis_open_state(kGateChunk, true);
            for (int step = 0; step < 180; ++step) {
                st_ctrl.step_fps_controller(lx, ly, lz, ctrl, wx, wz, 0.0f, false, false, false, false, 1.0f / 60.0f,
                                            0.0f, 0.0f);
            }
            const std::int64_t open_z_mm =
                st_ctrl.authoritative_character_body().pos.z_mm - kGateChunk.z * kChunkExtentMm;
            CHECK_MSG(open_z_mm < 2'600LL,
                      "4.40: player could not pass open portcullis in (0,0,2), z_mm=" + std::to_string(open_z_mm));
        }
    }
    std::cout << "[INFO] 4.40 " << summary << "\n";
}

// 4.41 Flash-flood sluice surge is a water current in step_fps_controller: a standing player in water drifts with the
// rising (+X/+Z) and draining (-X/-Z) wave, stops drifting extra once settled, and dry rock is unaffected.
void flash_flood_surge_carries_player() {
    const Seed128 seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
    constexpr ChunkCoord3D kWaterChunk{1, 0, -1}; // Pinned settlement river channel (same as 3.14)

    auto run_water_case = [&](int mode) -> std::pair<float, float> {
        // mode 0 = calm, 1 = rising surge (+0.46 m), 2 = draining surge (-0.34 m after rise), 3 = dry rock + surge
        runtime::InfiniteWorldStreamer st(seed, 1u, 16u, 320u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        st.teleport_to_chunk(kWaterChunk.x, kWaterChunk.y, kWaterChunk.z, lx, ly, lz, false);
        const auto plan = st.ensure_plan(kWaterChunk.x, kWaterChunk.y, kWaterChunk.z);
        CHECK(plan && plan->has_water);
        if (mode == 3) {
            lx = plan->hub_lx - 4.8f;
            lz = plan->hub_lz + 4.8f; // Dry settlement embankment above millrace
            ly = plan->floor_ly + 1.68f;
        } else {
            lx = plan->hub_lx - 4.8f;
            lz = plan->hub_lz;
            ly = (plan->water_ly - 0.65f) + 1.68f;
        }
        runtime::FpsControllerState ctrl{};
        ctrl.lantern_lit = false;
        st.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
        if (mode == 1 || mode == 3) {
            st.toggle_nearest_sluice(lx, ly, lz);
        } else if (mode == 2) {
            st.toggle_nearest_sluice(lx, ly, lz); // +0.46
            st.toggle_nearest_sluice(lx, ly, lz); // -0.34 (draining from 0)
        }
        for (int step = 0; step < 20; ++step) {
            for (int sub = 0; sub < 3; ++sub) {
                st.step_fps_controller(lx, ly, lz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 1.0f / 60.0f);
            }
            st.step_living_entities(lx, ly, lz, ctrl, 0.05f);
        }
        return {lx, lz};
    };

    const auto [x_calm, z_calm] = run_water_case(0);
    const auto [x_rise, z_rise] = run_water_case(1);
    const auto [x_drain, z_drain] = run_water_case(2);
    const auto [x_dry, z_dry] = run_water_case(3);
    runtime::InfiniteWorldStreamer st_ref(seed, 1u, 16u, 320u);
    const auto p_ref = st_ref.ensure_plan(kWaterChunk.x, kWaterChunk.y, kWaterChunk.z);
    const float dry_start_x = p_ref->hub_lx - 4.8f;
    const float dry_start_z = p_ref->hub_lz + 4.8f;

    CHECK_MSG(x_rise > x_calm + 0.15f && z_rise > z_calm + 0.12f,
              "4.41: rising sluice surge must carry standing player in +X/+Z (calm=" + std::to_string(x_calm) + "," +
                  std::to_string(z_calm) + " rise=" + std::to_string(x_rise) + "," + std::to_string(z_rise) + ")");
    CHECK_MSG(x_drain < x_calm - 0.10f && z_drain < z_calm - 0.10f,
              "4.41: draining sluice surge must pull standing player in -X/-Z (calm=" + std::to_string(x_calm) + "," +
                  std::to_string(z_calm) + " drain=" + std::to_string(x_drain) + "," + std::to_string(z_drain) + ")");
    CHECK_MSG(std::fabs(x_dry - dry_start_x) < 0.05f && std::fabs(z_dry - dry_start_z) < 0.05f,
              "4.41: sluice surge must not move a player standing on dry rock");
    std::cout << "[INFO] 4.41 surge drift: calm=(" << x_calm << "," << z_calm << ") rise=(" << x_rise << "," << z_rise
              << ") drain=(" << x_drain << "," << z_drain << ")\n";
}

// 4.42 Firedamp CH4 deflagration throws the player via PhysicsWorld::push_character, capped at 6 m/s (~2.6 m on dry
// rock), only when the line from blast to player is clear, and never through a wall behind the player (§12.1).
void firedamp_explosion_throws_player() {
    const Seed128 seed = seed128_from_u64(42ull, 0ull);
    auto rules = config::resolve_rule_stack("default", seed);
    CHECK(rules.has_value());
    constexpr ChunkCoord3D kChunk{0, 0, 0};

    auto make_explosive_world = [&](world::World& w, runtime::InfiniteWorldStreamer& st, float& lx, float& ly,
                                    float& lz) {
        st.set_attached_world(&w);
        st.teleport_to_chunk(kChunk.x, kChunk.y, kChunk.z, lx, ly, lz, false);
        st.flush_streaming();
        st.sync_chunk_to_world(w, kChunk);
        bool patched_ch = false;
        for (auto& ch : w.Hcal.chambers) {
            if (ch.chunk == kChunk) {
                for (std::size_t z = 0; z < 3u; ++z) {
                    ch.gas_umol[z].fill(0LL);
                    ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::N2)] = 710'000'000LL;
                    ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::O2)] = 200'000'000LL;
                    ch.gas_umol[z][static_cast<std::size_t>(world::GasSpecies::CH4)] = 90'000'000LL; // 9% CH4 explosive
                }
                patched_ch = true;
            }
        }
        CHECK_MSG(patched_ch, "4.42: expected synced Hcal chamber for chunk (0,0,0)");
        const auto plan = st.ensure_plan(kChunk.x, kChunk.y, kChunk.z);
        lx = plan->hub_lx;
        ly = plan->floor_ly + 1.68f;
        lz = plan->hub_lz;
        // Level dry masonry deck so slide distance is measured on flat dry rock (mu = 0.70)
        geometry::SdfEditDelta deck{};
        deck.kind = geometry::SdfEditKind::PlaceMasonry;
        deck.local_center_mm = Vec3Mm{std::llround(static_cast<double>(lx - 1.5f) * 1000.0),
                                      std::llround(static_cast<double>(plan->floor_ly - 0.10f) * 1000.0),
                                      std::llround(static_cast<double>(lz) * 1000.0)};
        deck.half_extents_mm = Vec3Mm{4'000LL, 100LL, 2'000LL};
        deck.mat_id = 1u;
        deck.tick = 100LL * kTicksPerMillisecond;
        st.apply_chunk_edit(kChunk, deck);
    };

    // (a) Close clear-line blast (~0.7 m away): push capped at 6,000 mm/s, slides ~2.6 m on dry rock (not 0 m, not 42
    // m)
    {
        world::World w = world::World::create(seed, *rules);
        runtime::InfiniteWorldStreamer st(seed, 1u, 16u, 320u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        make_explosive_world(w, st, lx, ly, lz);
        runtime::FpsControllerState ctrl{};
        ctrl.grounded = true;
        st.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
        const std::int64_t start_x_mm = st.authoritative_character_body().pos.x_mm;
        const float hp0 = ctrl.health_hp;
        st.throw_flare_or_stone(lx + 0.15f, ly, lz, 1.0f, 0.0f, 0.0f, true);
        runtime::LivingWorldAudioEvents ev{};
        st.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &ev);
        const Vec3Mm push_mm_s = st.authoritative_character_body().push_mm_s;
        const std::int64_t push_mag = static_cast<std::int64_t>(
            isqrt64(static_cast<std::uint64_t>(push_mm_s.x * push_mm_s.x + push_mm_s.z * push_mm_s.z)));
        CHECK_MSG(ev.firedamp_deflagration && ctrl.health_hp < hp0,
                  "4.42a: close firedamp blast on clear line must detonate and damage player");
        CHECK_MSG(push_mm_s.x <= -5'500LL && push_mag <= 6'001LL,
                  "4.42a: blast push must be capped at 6,000 mm/s away from blast (got vx=" +
                      std::to_string(push_mm_s.x) + " mag=" + std::to_string(push_mag) + ")");
        for (int sub = 0; sub < 90; ++sub) {
            st.step_fps_controller(lx, ly, lz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 1.0f / 60.0f);
        }
        const std::int64_t slide_mm = start_x_mm - st.authoritative_character_body().pos.x_mm;
        CHECK_MSG(slide_mm >= 1'900LL && slide_mm <= 3'000LL,
                  "4.42a: capped 6 m/s blast must throw player ~2.6 m on dry rock (got " + std::to_string(slide_mm) +
                      " mm)");
        st.set_attached_world(nullptr);
    }

    // (b) Masonry wall between blast and player: blast detonates, but player takes zero damage and zero throw
    {
        world::World w = world::World::create(seed, *rules);
        runtime::InfiniteWorldStreamer st(seed, 1u, 16u, 320u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        make_explosive_world(w, st, lx, ly, lz);
        const auto plan = st.ensure_plan(kChunk.x, kChunk.y, kChunk.z);
        geometry::SdfEditDelta wall{};
        wall.kind = geometry::SdfEditKind::PlaceMasonry;
        wall.local_center_mm = Vec3Mm{std::llround(static_cast<double>(lx + 1.0f) * 1000.0),
                                      std::llround(static_cast<double>(plan->floor_ly + 1.6f) * 1000.0),
                                      std::llround(static_cast<double>(lz) * 1000.0)};
        wall.half_extents_mm = Vec3Mm{180LL, 2'000LL, 2'000LL};
        wall.mat_id = 1u;
        wall.tick = 120LL * kTicksPerMillisecond;
        st.apply_chunk_edit(kChunk, wall);
        runtime::FpsControllerState ctrl{};
        ctrl.grounded = true;
        st.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
        const float hp0 = ctrl.health_hp;
        st.throw_flare_or_stone(lx + 1.6f, ly, lz, 1.0f, 0.0f, 0.0f, true);
        runtime::LivingWorldAudioEvents ev{};
        st.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &ev);
        CHECK_MSG(ev.firedamp_deflagration, "4.42b: flare behind wall must still ignite explosive CH4 pocket");
        CHECK_MSG(st.authoritative_character_body().push_mm_s == Vec3Mm{} && ctrl.health_hp == hp0,
                  "4.42b: blast behind solid wall must neither push nor damage player");
        st.set_attached_world(nullptr);
    }

    // (c) Wall 0.6 m behind player stops the throw
    {
        world::World w = world::World::create(seed, *rules);
        runtime::InfiniteWorldStreamer st(seed, 1u, 16u, 320u);
        float lx = 16.384f, ly = 12.4f, lz = 16.384f;
        make_explosive_world(w, st, lx, ly, lz);
        const auto plan = st.ensure_plan(kChunk.x, kChunk.y, kChunk.z);
        geometry::SdfEditDelta back_wall{};
        back_wall.kind = geometry::SdfEditKind::PlaceMasonry;
        back_wall.local_center_mm = Vec3Mm{std::llround(static_cast<double>(lx - 0.70f) * 1000.0),
                                           std::llround(static_cast<double>(plan->floor_ly + 1.6f) * 1000.0),
                                           std::llround(static_cast<double>(lz) * 1000.0)};
        back_wall.half_extents_mm = Vec3Mm{100LL, 2'000LL, 2'000LL};
        back_wall.mat_id = 1u;
        back_wall.tick = 120LL * kTicksPerMillisecond;
        st.apply_chunk_edit(kChunk, back_wall);
        runtime::FpsControllerState ctrl{};
        ctrl.grounded = true;
        st.sync_authoritative_body_from_local(lx, ly, lz, ctrl);
        const std::int64_t start_x_mm = st.authoritative_character_body().pos.x_mm;
        st.throw_flare_or_stone(lx + 0.15f, ly, lz, 1.0f, 0.0f, 0.0f, true);
        runtime::LivingWorldAudioEvents ev{};
        st.step_living_entities(lx, ly, lz, ctrl, 0.05f, nullptr, nullptr, &ev);
        CHECK_MSG(ev.firedamp_deflagration, "4.42c: expected firedamp blast");
        for (int sub = 0; sub < 60; ++sub) {
            st.step_fps_controller(lx, ly, lz, ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false, 1.0f / 60.0f);
        }
        const std::int64_t back_mm = start_x_mm - st.authoritative_character_body().pos.x_mm;
        CHECK_MSG(back_mm >= 100LL && back_mm <= 600LL - 160LL,
                  "4.42c: back wall must stop blast throw (back=" + std::to_string(back_mm) + " mm)");
        st.set_attached_world(nullptr);
    }
}

} // namespace

// =============================================================================
// GATE 4: Geology, Speleogenesis, Hydrology, 3-Zone Gas, Hoek-Brown, Dungeons, Physics, Nav
// =============================================================================
void gate_4_geology_hydro_gas_structure_dungeons() {
    std::cout << "[Gate 4] Causal Geology, Caves, Surge Hydrology, 3-Zone Gas, Hoek-Brown & Dungeons...\n";

    const Seed128 seed = seed128_from_u64(0x1020304050607080ull, 0xA1B2C3D4E5F60718ull);
    const auto wk = derive_world_key(seed);
    generation::geology::GeologyContext gctx{};
    gctx.world_key = wk;

    // 4.1 All 12 RockUnits & 6 DepthRegimes
    const auto& rocks = generation::geology::rock_unit_catalog();
    CHECK(rocks.size() == 12u);
    for (std::uint8_t id = 1; id <= 12; ++id) {
        CHECK(generation::geology::rock_unit_by_id(id).id == id);
    }
    CHECK(generation::geology::depth_regime_from_y_mm(50'000LL) == generation::geology::DepthRegime::EpikarstVadose);
    CHECK(generation::geology::depth_regime_from_y_mm(-300'000LL) ==
          generation::geology::DepthRegime::EpiphreaticKarstCoal);
    CHECK(generation::geology::depth_regime_from_y_mm(-1'000'000LL) ==
          generation::geology::DepthRegime::DeepPhreaticHypogene);
    CHECK(generation::geology::depth_regime_from_y_mm(-2'500'000LL) ==
          generation::geology::DepthRegime::MesothermalSkarn);
    CHECK(generation::geology::depth_regime_from_y_mm(-5'500'000LL) ==
          generation::geology::DepthRegime::CratonicRadiolytic);
    CHECK(generation::geology::depth_regime_from_y_mm(-8'500'000LL) ==
          generation::geology::DepthRegime::AbyssalUltramafic);

    // Verify intrusion, contact aureole, dipping fault, and magnetite deflection at fixed crust chunks (GATE-2-R1)
    {
        constexpr ChunkCoord3D kIntrChunk{12, -45, 9};
        constexpr ChunkCoord3D kAureoleChunk{-12, -60, 9};
        constexpr ChunkCoord3D kFaultChunk{3, -60, -6};
        constexpr ChunkCoord3D kMagChunk{-12, -90, -12};
        CHECK(generation::geology::sample_geology(gctx, *chunk_to_world_center(MacroCoord{0, 0, 0}, kIntrChunk))
                  .intrusion.is_intrusion);
        CHECK(generation::geology::sample_geology(gctx, *chunk_to_world_center(MacroCoord{0, 0, 0}, kAureoleChunk))
                  .intrusion.in_contact_aureole);
        CHECK(generation::geology::sample_geology(gctx, *chunk_to_world_center(MacroCoord{0, 0, 0}, kFaultChunk))
                  .fault.in_damage_zone);
        CHECK(generation::geology::sample_geology(gctx, *chunk_to_world_center(MacroCoord{0, 0, 0}, kMagChunk))
                  .magnetic_deflection_mdeg != 0);
    }

    // 4.2 Piezometric Vadose -> Keyhole -> Phreatic transition across W(x, z)
    WorldPosition wp_ref{};
    const std::int64_t wt_y = generation::speleogenesis::sample_water_table_y_mm(gctx, wp_ref);
    generation::geology::GeologySample lim_geo{};
    lim_geo.rock_id = 2; // Soluble limestone
    lim_geo.effective_gsi = 72;
    auto wp_above = *offset_world_position(wp_ref, Vec3Mm{0, wt_y + 20'000LL, 0});
    auto wp_at = *offset_world_position(wp_ref, Vec3Mm{0, wt_y, 0});
    auto wp_below = *offset_world_position(wp_ref, Vec3Mm{0, wt_y - 20'000LL, 0});
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_above, lim_geo).process ==
          generation::speleogenesis::CaveProcess::VadoseKarst);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_at, lim_geo).process ==
          generation::speleogenesis::CaveProcess::EpiphreaticKeyhole);
    CHECK(generation::speleogenesis::sample_cave(gctx, wp_below, lim_geo).process ==
          generation::speleogenesis::CaveProcess::PhreaticConduit);

    // 4.3 Exact Millilitre Conservation in HydroGraph + FlashFloodGrid Surge + AMD
    auto rs = *config::resolve_rule_stack("default", seed);
    world::World w = world::World::create(seed, rs);
    w.Hcal.chambers.clear();
    w.Hcal.conduits.clear();
    generation::geology::GeologySample sulf_geo{};
    sulf_geo.rock_id = 2;
    sulf_geo.ore.amd_reactive = true;
    sulf_geo.ore.emits_ch4 = true;

    auto ch0 = generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{0, 0, 0}, 10'000, 18'000, 5000, 49152, false,
                                                         sulf_geo);
    auto ch1 =
        generation::hydrology::make_hydro_chamber(wk, ChunkCoord3D{1, 0, 0}, 2'000, 10'000, 5000, 8192, true, sulf_geo);
    ch0.exposes_sulfide = true;
    ch1.exposes_sulfide = true;
    w.Hcal.chambers.push_back(ch0);
    w.Hcal.chambers.push_back(ch1);
    world::HydroConduitEdge edge{};
    edge.node_a = 0;
    edge.node_b = 1;
    edge.crest_y_mm = 11'000;
    edge.conductance = 500;
    edge.aperture_u16 = 65535;
    w.Hcal.conduits.push_back(edge);

    const std::int64_t initial_water_mL = simulation::total_hydro_water_mL(w);
    CHECK(initial_water_mL > 0);
    for (int i = 0; i < 20; ++i)
        simulation::step_hydrology(w, 6'000);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    CHECK(simulation::inject_flash_flood_surge(w, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 250'000LL, 1u));
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);
    for (int i = 0; i < 30; ++i)
        simulation::step_flash_flood_grids(w, 6'000);
    CHECK(simulation::total_hydro_water_mL(w) == initial_water_mL);

    // Multi-chunk coupled FlashFloodGrid boundary spillover (0,0,0) -> (0,0,1) + Hydrodynamic Surge Drag (§8.1)
    {
        const ChunkCoord3D c000{0, 0, 0};
        const ChunkCoord3D c001{0, 0, 1};
        auto& g0 = simulation::enable_coupled_surge_grid(w, c000, 1u);
        auto& nb_grid = simulation::enable_coupled_surge_grid(w, c001, 1u);
        // Gently southward-graded subterranean gallery floor sloping from (0,0,0) down into (0,0,1)
        for (int z = 0; z < 32; ++z) {
            for (int x = 0; x < 32; ++x) {
                g0.floor_mm[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] = 2'000 - z * 40;
                nb_grid.floor_mm[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] = 680 - z * 20;
            }
        }
        w.Hcal.chambers[0].water_mL += 600'000LL;
        const std::int64_t mc_water_mL = simulation::total_hydro_water_mL(w);
        CHECK(simulation::inject_flash_flood_surge(w, 0u, c000, 16, 31, 500'000LL, 1u));
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL);
        simulation::step_flash_flood_grids(w, 6'000);
        CHECK(simulation::total_hydro_water_mL(w) == mc_water_mL); // Exact 1 mL conservation across chunk seam.
        CHECK_MSG(w.Hcal.surge_grids[c001].water_mL[0u * 32u + 16u] > 0,
                  "Surge failed to spill across +Z chunk boundary into (0,0,1)");
        const Vec3Mm drag_f =
            simulation::compute_surge_drag_force_mN(w.Hcal.surge_grids[c000], 16, 31, Vec3Mm{0, 0, 0}, 5000);
        CHECK_MSG(drag_f.z > 0, "Expected positive +Z hydrodynamic surge drag force, got " + std::to_string(drag_f.z));
    }

    // Acid Mine Drainage lowers pH & corrodes iron
    const std::int32_t ph_before = w.Hcal.chambers[0].pH_q8;
    world::StructuralSpan iron_span{};
    iron_span.chunk = ChunkCoord3D{0, 0, 0};
    w.Rho.spans.push_back(iron_span);
    for (int i = 0; i < 60; ++i)
        simulation::step_acid_mine_drainage(w, 120'000);
    CHECK(w.Hcal.chambers[0].pH_q8 < ph_before);
    CHECK(w.Rho.spans[0].iron_corrosion_u16 > 0);

    // 4.4 3-Zone Buoyancy Stratification (quiescent) + Turbulent Draft Mixing, Safety Lamp & Firedamp Deflagration
    w.Hcal.conduits.clear(); // Quiescent chamber: verify pure buoyancy stratification without turbulent mixing.
    auto& gc = w.Hcal.chambers[0];
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CO2)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CO2)] = 10'000;
    gc.gas_umol[0][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    gc.gas_umol[1][static_cast<int>(world::GasSpecies::CH4)] = 80'000;
    gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] = 10'000;
    const std::int64_t co2_tot_before = gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2];
    const std::int64_t co2_z0_before = gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)];
    const std::int64_t ch4_z2_before = gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)];
    for (int i = 0; i < 20; ++i)
        simulation::step_three_zone_gases_and_wind(w, 30'000);
    CHECK(gc.gas_umol[0][static_cast<int>(world::GasSpecies::CO2)] > co2_z0_before);      // CO2 sinks to floor sump
    CHECK(gc.gas_umol[2][static_cast<int>(world::GasSpecies::CH4)] > ch4_z2_before);      // CH4 rises to dome crown
    CHECK((gc.gas_umol[0][2] + gc.gas_umol[1][2] + gc.gas_umol[2][2]) == co2_tot_before); // Exact umol conservation.

    // Safety lamp thresholds
    world::HydroChamberNode lamp_ch{};
    lamp_ch.gas_umol[1] = {760'000, 209'000, 6'000, 25'000, 0, 0, 0, 0}; // 2.5% CH4, 20.9% O2
    auto lr_halo = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_halo.methane_halo_q16 > 0 && !lr_halo.flame_dim_red && !lr_halo.explosive_envelope);

    lamp_ch.gas_umol[1] = {840'000, 150'000, 10'000, 0, 0, 0, 0, 0}; // 15.0% O2 -> dim red
    auto lr_dim = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_dim.flame_dim_red && !lr_dim.flame_extinguished);

    lamp_ch.gas_umol[1] = {880'000, 110'000, 10'000, 0, 0, 0, 0, 0}; // 11.0% O2 -> extinguished
    auto lr_ext = simulation::evaluate_safety_lamp(lamp_ch, 1u);
    CHECK(lr_ext.flame_extinguished);

    // Shielded Davy lamp must NOT detonate 8% CH4; unshielded open flame MUST trigger firedamp deflagration.
    w.Hcal.chambers[1].gas_umol[2] = {720'000, 200'000, 0, 80'000, 0, 0, 0, 0}; // 8.0% CH4 in Zone 2
    w.Rho.fires.clear();
    world::ActiveFire shielded{};
    shielded.id = StableId{0xF1AE01ull, 1ull};
    shielded.chamber_index = 1;
    shielded.gas_zone = 2;
    shielded.fuel_g = 500;
    shielded.shielded_safety_lamp = true;
    shielded.active = true;
    w.Rho.fires.push_back(shielded);
    const std::size_t ev_before_fire = w.Theta.events.size();
    auto rep_shielded = simulation::step_fire_and_deflagration(w, 6'000);
    CHECK(rep_shielded.firedamp_deflagrations == 0u);
    CHECK(w.Theta.events.size() == ev_before_fire);

    w.Rho.fires[0].shielded_safety_lamp = false;
    auto rep_boom = simulation::step_fire_and_deflagration(w, 6'000);
    CHECK(rep_boom.firedamp_deflagrations == 1u);
    CHECK_MSG(w.Theta.events.size() == ev_before_fire + 1u &&
                  w.Theta.events.back().type == world::WorldEventType::FiredampBlast &&
                  w.Theta.events.back().actor_id == shielded.id &&
                  w.Theta.events.back().target_id == w.Hcal.chambers[1].id &&
                  w.Theta.events.back().location_chunk == w.Hcal.chambers[1].chunk,
              "Unshielded CH4 deflagration must emit WorldEventType::FiredampBlast (11) into Theta (§4.2)");

    // Multi-chamber wind gas & spore/smoke advection across conduits with exact umol conservation (§9.1)
    {
        world::World w_wind = world::World::create(seed, rs);
        w_wind.Hcal.chambers.clear();
        w_wind.Hcal.conduits.clear();
        world::HydroChamberNode ca{}, cb{};
        ca.capacity_mL = 2'000'000LL;
        cb.capacity_mL = 2'000'000LL;
        ca.pressure_Pa = 104'500;
        cb.pressure_Pa = 101'325;
        ca.gas_umol[1] = {750'000, 200'000, 10'000, 0, 0, 0, 0, 90'000}; // Radon_Spores tracer in chamber A
        cb.gas_umol[1] = {780'000, 209'000, 11'000, 0, 0, 0, 0, 0};
        w_wind.Hcal.chambers.push_back(ca);
        w_wind.Hcal.chambers.push_back(cb);
        world::HydroConduitEdge c_edge{};
        c_edge.node_a = 0;
        c_edge.node_b = 1;
        c_edge.air_conductance = 600;
        w_wind.Hcal.conduits.push_back(c_edge);
        auto sum_species = [&](std::size_t sp) -> std::int64_t {
            std::int64_t s = 0;
            for (const auto& ch : w_wind.Hcal.chambers)
                for (std::size_t z = 0; z < 3u; ++z)
                    s += ch.gas_umol[z][sp];
            return s;
        };
        const std::int64_t smoke_tot_0 = sum_species(static_cast<std::size_t>(world::GasSpecies::Radon_Spores));
        for (int i = 0; i < 10; ++i)
            simulation::step_three_zone_gases_and_wind(w_wind, 12'000);
        const std::int64_t smoke_in_b = w_wind.Hcal.chambers[1].gas_umol[0][7] +
                                        w_wind.Hcal.chambers[1].gas_umol[1][7] + w_wind.Hcal.chambers[1].gas_umol[2][7];
        CHECK_MSG(smoke_in_b > 0, "Multi-chamber wind failed to advect Radon_Spores into downstream chamber");
        CHECK(sum_species(static_cast<std::size_t>(world::GasSpecies::Radon_Spores)) == smoke_tot_0);
    }

    // 4.5 Hoek-Brown Safety Factor (SF < 1.0 thin wide shale; SF > 2.0 thick limestone; deep rockburst)
    world::StructuralSpan weak_shale{};
    weak_shale.rock_unit_id = 3; // Shale
    weak_shale.gsi = 34;
    weak_shale.sigma_ci_mpa = 22;
    weak_shale.density_kg_m3 = 2450;
    weak_shale.span_mm = 18'000;
    weak_shale.arch_thickness_mm = 600;
    weak_shale.depth_m = 450;
    const std::int64_t sf_weak = simulation::structure::compute_hoek_brown_sf_q16(weak_shale);
    CHECK_MSG(sf_weak < math::kOneQ16, "weak shale SF_q16=" + std::to_string(sf_weak));

    world::StructuralSpan strong_lime{};
    strong_lime.rock_unit_id = 2; // Limestone
    strong_lime.gsi = 78;
    strong_lime.sigma_ci_mpa = 95;
    strong_lime.density_kg_m3 = 2650;
    strong_lime.span_mm = 5'000;
    strong_lime.arch_thickness_mm = 3'500;
    strong_lime.depth_m = 120;
    const std::int64_t sf_strong = simulation::structure::compute_hoek_brown_sf_q16(strong_lime);
    CHECK_MSG(sf_strong > 2 * math::kOneQ16, "strong limestone SF_q16=" + std::to_string(sf_strong));

    world::StructuralSpan deep_granite{};
    deep_granite.rock_unit_id = 1; // Brittle granite
    deep_granite.gsi = 80;
    deep_granite.sigma_ci_mpa = 150;
    deep_granite.density_kg_m3 = 2700;
    deep_granite.depth_m = 3600; // sigma_theta = 2.4 * 2700 * 9.81 * 3600 = 228 MPa > 0.45 * 150 = 67.5 MPa.
    CHECK(simulation::structure::check_deep_rockburst_risk(deep_granite));

    // 4.6 100% State-Space Non-Softlock Dungeon Verification + Adversarial Negative Softlock Detection
    for (int i = 0; i < 6; ++i) {
        const AabbMm bounds{{0, 0, 0}, {32'768, 32'768, 32'768}};
        auto dp = generation::constructed::generate_dungeon(wk, ChunkCoord3D{i, -i, 0}, bounds);
        CHECK(dp.verified_no_softlock);
        CHECK(generation::constructed::verify_no_softlock_states(dp));
        // Adversarial injection: gate every edge incident to sanctum_room behind an unplaced key bit 3 -> MUST FAIL
        // verification.
        for (auto& ed : dp.edges) {
            if (ed.from == dp.sanctum_room || ed.to == dp.sanctum_room) {
                ed.gated = true;
                ed.gate_bit = 3;
            }
        }
        CHECK(!generation::constructed::verify_no_softlock_states(dp));
    }

    // Historical mine optimization + Settlement
    const auto mine = generation::constructed::plan_historical_mine_v3(gctx, ChunkCoord3D{1, 0, 0}, wp_ref);
    CHECK(!mine.base.blocks.empty());
    world::SpatialAnchorChannel anchors{};
    const auto wid_46 = derive_stable_id(wk, "ISLWE/WORLD", {}, 0u);
    const auto settle = generation::constructed::grow_settlement_epochs(
        wk, wid_46, ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, world::CultureId::Delver, anchors);
    CHECK(!settle.districts.empty());

    // 4.7 6-Mode Millimetre Physics & 2-Tier 3D A* Navigation
    physics::CharacterBody body{};
    body.pos = QuantizedWorldPoint{16'384, 10'000, 16'384};
    auto flat_floor_sdf = [](Vec3Mm p) -> std::int64_t {
        return p.y - 10'000LL; // y < 10000 is solid (<0), y > 10000 is void (>0)
    };
    physics::MoveInput crawl_in{};
    crawl_in.want_crawl = true;
    physics::EnvironmentProbe env{};
    physics::PhysicsWorld::move_character(body, crawl_in, env, flat_floor_sdf, 50);
    CHECK(body.mode == physics::LocomotionMode::Crawl);
    CHECK(body.height_mm == 680);
    CHECK(body.breathing_gas_zone == 0u); // Floor Sump Zone 0.

    // SubmergedDive drains pulmonary O2; calm dive stays clear, kicking near sediment triggers silt-out.
    physics::MoveInput dive_in{};
    dive_in.want_dive = true;
    dive_in.wish_dir_x_q16 = 65536;
    env.water_y_mm = 16'000;
    env.over_sediment_floor = true;
    const std::int32_t o2_before = body.pulmonary_o2_ticks;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.mode == physics::LocomotionMode::SubmergedDive);
    CHECK(body.pulmonary_o2_ticks < o2_before);
    CHECK(body.silt_turbidity_q16 == 0); // Calm dive does not kick up silt.
    dive_in.jump_or_kick = true;
    physics::PhysicsWorld::move_character(body, dive_in, env, flat_floor_sdf, 500);
    CHECK(body.silt_plume_triggered && body.silt_turbidity_q16 == 121'242); // Frantic kick triggers silt-out.

    // Survey hammer hollow-wall detection (< 1.8 m thin slab separating two voids)
    auto thin_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Wall spans x in [3000, 3850] (thickness 850 mm < 1800 mm); solid < 0, void > 0
        if (p.x < 3000) return 3000 - p.x;
        if (p.x > 3850) return p.x - 3850;
        return -std::min(p.x - 3000, 3850 - p.x);
    };
    const auto echo_res = physics::PhysicsWorld::survey_hammer_echolocation_probe(Vec3Mm{0, 0, 0}, Vec3Mm{65536, 0, 0},
                                                                                  thin_wall_sdf, 12'000);
    CHECK(echo_res.hit_surface);
    CHECK(echo_res.hollow_behind_wall);
    CHECK(echo_res.drumminess_pitch_ratio < 0.99f);

    // 2-tier 3D A* Navigation across forced spanning portal lattice & local 512 mm voxel A*
    const auto portal_pred = [](ChunkCoord3D from, int axis, int dir) -> std::uint16_t {
        const std::int64_t ix = from.x + ((axis == 0 && dir > 0) ? 1 : 0);
        const std::int64_t iy = from.y + ((axis == 1 && dir > 0) ? 1 : 0);
        const std::int64_t iz = from.z + ((axis == 2 && dir > 0) ? 1 : 0);
        if (!generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) return 0u;
        return (axis == 1) ? static_cast<std::uint16_t>(world::TraversalCapability::Climb)
                           : static_cast<std::uint16_t>(world::TraversalCapability::Walk);
    };
    const std::uint16_t cap_walk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
    const std::uint16_t cap_climb = static_cast<std::uint16_t>(world::TraversalCapability::Climb);
    const std::uint16_t cap_swim = static_cast<std::uint16_t>(world::TraversalCapability::Swim);
    const std::uint16_t cap_dive = static_cast<std::uint16_t>(world::TraversalCapability::Dive);
    const std::uint16_t cap_fly = static_cast<std::uint16_t>(world::TraversalCapability::Fly);

    const auto mpath = navigation::NavigationRuntime::find_macro_path_3d(ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2},
                                                                         cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath.found && mpath.chunks.size() >= 5u);
    CHECK(mpath.chunks.front() == (ChunkCoord3D{0, 0, 0}) && mpath.chunks.back() == (ChunkCoord3D{2, -1, 2}));

    // Deterministic repeatability of macro A*
    const auto mpath_repeat = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{2, -1, 2}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_repeat.found && mpath_repeat.chunks == mpath.chunks && mpath_repeat.total_cost == mpath.total_cost);

    // Start == Goal trivial macro path & null predicate guard
    const auto mpath_same = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{1, -1, 0}, ChunkCoord3D{1, -1, 0}, cap_walk, portal_pred, 4);
    CHECK(mpath_same.found && mpath_same.chunks.size() == 1u && mpath_same.total_cost == 0);
    const auto mpath_null = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, cap_walk, nullptr, 4);
    CHECK(!mpath_null.found);

    // Capability filtering: Walk-only agent cannot traverse Climb-gated vertical shaft; radius bound rejects far goal
    const auto mpath_no_climb = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk, portal_pred, 8);
    CHECK(!mpath_no_climb.found);
    const auto mpath_climb_ok = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{0, -1, 0}, cap_walk | cap_climb, portal_pred, 8);
    CHECK(mpath_climb_ok.found && mpath_climb_ok.chunks.size() == 2u && mpath_climb_ok.total_cost == 14);
    const auto mpath_oob = navigation::NavigationRuntime::find_macro_path_3d(
        ChunkCoord3D{0, 0, 0}, ChunkCoord3D{4, 0, 0}, cap_walk | cap_climb, portal_pred, 2);
    CHECK(!mpath_oob.found);
    CHECK(!navigation::NavigationRuntime::find_macro_path_3d(ChunkCoord3D{1, -1, 0}, ChunkCoord3D{1, -1, 0}, 0u,
                                                             portal_pred, 4)
               .found);

    // ALG-NAV-HIER-ASTAR-v3 (§12.3): three levels over the passages of Gamma, against a plain flood fill
    {
        using Edge = std::pair<ChunkCoord3D, ChunkCoord3D>;
        auto world_of = [&](const std::vector<Edge>& passages) {
            world::World w{};
            std::map<ChunkCoord3D, std::uint32_t> index;
            auto node = [&](ChunkCoord3D c) {
                const auto [it, added] = index.try_emplace(c, static_cast<std::uint32_t>(w.Gamma.nodes.size()));
                if (added) {
                    world::TopologyNode n{};
                    n.chunk = c;
                    n.joined = true;
                    w.Gamma.nodes.push_back(n);
                }
                return it->second;
            };
            for (const auto& [a, b] : passages) {
                world::TopologyEdge e{};
                e.from = node(a);
                e.to = node(b);
                e.capabilities = (a.y != b.y) ? cap_climb : cap_walk;
                e.realized = true;
                w.Gamma.edges.push_back(e);
            }
            w.N.version = 1u;
            return w;
        };
        auto query = [&](ChunkCoord3D from, ChunkCoord3D to, std::uint16_t caps, std::int64_t radius) {
            navigation::HierNavQuery q{};
            q.start = from;
            q.goal = to;
            q.capability_mask = caps;
            q.search_radius_chunks = radius;
            return q;
        };
        const std::uint16_t both = static_cast<std::uint16_t>(cap_walk | cap_climb);

        // Costs: 10 on the level, 14 in a shaft. Two equal ways: the one through the smaller chunk, whatever the order
        // in which the passages are stored.
        std::vector<Edge> ring = {{{0, 0, 0}, {1, 0, 0}},
                                  {{1, 0, 0}, {1, 0, 1}},
                                  {{0, 0, 0}, {0, 0, 1}},
                                  {{0, 0, 1}, {1, 0, 1}},
                                  {{1, 0, 1}, {1, 1, 1}}};
        for (int order = 0; order < 2; ++order) {
            const world::World ring_world = world_of(ring);
            navigation::HierNavGraph g{};
            g.refresh(ring_world);
            const auto up = g.find_path(query({0, 0, 0}, {1, 1, 1}, both, 4));
            CHECK(up.found && up.total_cost == 34 &&
                  up.chunks == (std::vector<ChunkCoord3D>{{0, 0, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}}));
            CHECK(!g.find_path(query({0, 0, 0}, {1, 1, 1}, cap_walk, 4)).found);
            CHECK(!g.find_path(query({0, 0, 0}, {0, 0, 0}, 0u, 4)).found);
            CHECK(g.find_path(query({0, 0, 0}, {0, 0, 0}, cap_walk, 4)).found);
            std::reverse(ring.begin(), ring.end());
        }

        // A closed gate means a detour, or no way. An intended route is no passage. Nobody knows unjoined chunks.
        {
            world::World ring_world = world_of(ring);
            navigation::HierNavGraph g{};
            auto edge_between = [&](ChunkCoord3D a, ChunkCoord3D b) -> world::TopologyEdge& {
                return *std::find_if(ring_world.Gamma.edges.begin(), ring_world.Gamma.edges.end(), [&](const auto& e) {
                    const ChunkCoord3D ea = ring_world.Gamma.nodes[e.from].chunk;
                    const ChunkCoord3D eb = ring_world.Gamma.nodes[e.to].chunk;
                    return (ea == a && eb == b) || (ea == b && eb == a);
                });
            };
            const auto q = query({0, 0, 0}, {0, 0, 1}, both, 4);
            g.refresh(ring_world);
            CHECK(g.find_path(q).total_cost == 10);
            auto& gate = edge_between({0, 0, 0}, {0, 0, 1});
            gate.has_door = true;
            gate.door_open = false;
            ++ring_world.N.version;
            g.refresh(ring_world);
            CHECK(g.find_path(q).total_cost == 30 && g.find_path(q).chunks.size() == 4u);
            edge_between({0, 0, 0}, {1, 0, 0}).blocked = true;
            ++ring_world.N.version;
            g.refresh(ring_world);
            CHECK(!g.find_path(q).found);
            gate.door_open = true;
            ++ring_world.N.version;
            g.refresh(ring_world);
            CHECK(g.find_path(q).total_cost == 10);
            gate.realized = false;
            ++ring_world.N.version;
            g.refresh(ring_world);
            CHECK(!g.find_path(q).found && g.portal_mask({0, 0, 0}, 2, 1) == std::uint16_t{0});
            ring_world.Gamma.nodes[gate.from].joined = false;
            ring_world.Gamma.nodes[gate.to].joined = false;
            navigation::HierNavGraph fresh{};
            fresh.refresh(ring_world);
            CHECK(!fresh.portal_mask({0, 0, 0}, 2, 1).has_value() && !fresh.portal_mask({9, 9, 9}, 0, 1).has_value());
        }

        // Two rules of one world step can contradict each other at the same passage. The later one holds, and routes
        // see one change, not one at every step: 0 a shut sluice and a dig, 1 an open door and a collapse, 2 an open
        // sluice and a shut door.
        for (int rule = 0; rule < 3; ++rule) {
            const Seed128 seed_p = seed128_from_u64(42ull, 0ull);
            const auto rules_p = config::resolve_rule_stack("default", seed_p);
            CHECK(rules_p.has_value());
            world::World wp = world::World::create(seed_p, *rules_p);
            simulation::run_world_genesis(wp, 1u);
            constexpr std::size_t kSluice = 1; // Of the five conduits that every world begins with
            CHECK(wp.Hcal.conduits.at(kSluice).model == world::HydraulicEdgeModelId::SluiceGate);
            const ChunkCoord3D near_c = wp.Hcal.chambers.at(wp.Hcal.conduits[kSluice].node_a).chunk;
            world::TopologyEdge e{};
            e.from = static_cast<std::uint32_t>(wp.Gamma.nodes.size());
            e.to = e.from + 1u;
            e.capabilities = cap_walk;
            e.realized = true;
            const std::size_t passage = wp.Gamma.edges.size();
            for (const std::uint32_t end : {wp.Hcal.conduits[kSluice].node_a, wp.Hcal.conduits[kSluice].node_b}) {
                world::TopologyNode n{};
                n.chunk = wp.Hcal.chambers.at(end).chunk;
                n.joined = true;
                wp.Gamma.nodes.push_back(n);
            }
            wp.Gamma.edges.push_back(e);
            wp.Dcal.sluice_apertures[StableId{0x5101CEull, kSluice}] =
                (rule == 2) ? std::uint16_t{32'768} : std::uint16_t{0};
            if (rule == 0) {
                wp.Dcal.sdf_edits[near_c].push_back(geometry::SdfEditDelta{
                    geometry::SdfEditKind::CarveSphere, Vec3Mm{16'000, 2'000, 16'000}, Vec3Mm{}, 1'500, 0, 0, 1LL});
            } else {
                wp.Dcal.door_states[StableId{0xD002ED6Eull, passage}] = rule == 1;
            }
            if (rule == 1) {
                world::StructuralSpan fallen{};
                fallen.id = StableId{0x59AA0002ull, 1u};
                fallen.chunk = near_c;
                fallen.collapsed = true;
                wp.Rho.spans.push_back(fallen);
            }
            navigation::HierNavGraph g{};
            simulation::step_world_tick(wp, kEnvStepTicks20Hz);
            g.refresh(wp);
            const std::uint64_t scans = g.scans();
            for (int step = 0; step < 10; ++step) {
                simulation::step_world_tick(wp, kEnvStepTicks20Hz);
                g.refresh(wp);
            }
            CHECK_MSG(scans == 1u && g.scans() == scans, "4.25 HIER: rule " + std::to_string(rule) +
                                                             ", passages read " + std::to_string(g.scans()) +
                                                             " times in 11 steps without a change");
            const world::TopologyEdge& now = wp.Gamma.edges.at(passage);
            const bool fluid = (now.capabilities & static_cast<std::uint16_t>(world::TraversalCapability::Fluid)) != 0u;
            const bool walk = (now.capabilities & cap_walk) != 0u;
            CHECK_MSG(now.blocked == (rule != 0) && fluid == (rule != 2) && walk == (rule == 0),
                      "4.25 HIER: rule " + std::to_string(rule) + " left the passage in another state");
            // A real change is still seen, and once
            if (rule == 0) wp.Dcal.sdf_edits.clear();
            if (rule == 1) wp.Rho.spans.pop_back();
            if (rule == 2) wp.Dcal.door_states[StableId{0xD002ED6Eull, passage}] = true;
            for (int step = 0; step < 5; ++step) {
                simulation::step_world_tick(wp, kEnvStepTicks20Hz);
                g.refresh(wp);
            }
            CHECK_MSG(g.scans() == scans + 1u, "4.25 HIER: rule " + std::to_string(rule) + ", " +
                                                   std::to_string(g.scans() - scans) + " reads after one change");
        }

        // A maze of 45 x 6 x 45 chunks around the corner of eight regions: about half of the passages are open
        std::vector<Edge> maze;
        auto maze_open = [](ChunkCoord3D c, int axis) {
            std::uint64_t h = static_cast<std::uint64_t>(c.x + 1'000) * 0x9E3779B97F4A7C15ull +
                              static_cast<std::uint64_t>(c.y + 1'000) * 0xBF58476D1CE4E5B9ull +
                              static_cast<std::uint64_t>(c.z + 1'000) * 0x94D049BB133111EBull +
                              static_cast<std::uint64_t>(axis);
            h ^= h >> 31;
            h *= 0xD6E8FEB86659FD93ull;
            h ^= h >> 32;
            return (h % 100u) < ((axis == 1) ? 16u : 50u);
        };
        auto in_maze = [](ChunkCoord3D c) {
            return c.x >= -22 && c.x <= 22 && c.y >= -3 && c.y <= 2 && c.z >= -22 && c.z <= 22;
        };
        for (std::int64_t x = -22; x <= 22; ++x) {
            for (std::int64_t y = -3; y <= 2; ++y) {
                for (std::int64_t z = -22; z <= 22; ++z) {
                    const ChunkCoord3D c{x, y, z};
                    const ChunkCoord3D nbs[3] = {{x + 1, y, z}, {x, y + 1, z}, {x, y, z + 1}};
                    for (int axis = 0; axis < 3; ++axis) {
                        if (in_maze(nbs[axis]) && maze_open(c, axis)) maze.emplace_back(c, nbs[axis]);
                    }
                }
            }
        }
        // Two halls of 5 x 1 x 5 chunks, 400 chunks apart, joined by one long road with dead ends
        for (std::int64_t x = 0; x < 400; ++x) {
            maze.push_back({{x, 40, 0}, {x + 1, 40, 0}});
            if (x % 7 == 0) maze.push_back({{x, 40, 0}, {x, 40, 1}});
        }
        const world::World mw = world_of(maze);
        navigation::HierNavGraph mg{};
        mg.refresh(mw);
        std::map<ChunkCoord3D, std::vector<std::pair<ChunkCoord3D, std::int64_t>>> links;
        for (const auto& [a, b] : maze) {
            const std::int64_t cost = (a.y != b.y) ? 14 : 10;
            links[a].emplace_back(b, cost);
            links[b].emplace_back(a, cost);
        }
        auto cheapest = [&](ChunkCoord3D from) { // Plain Dijkstra, without levels, heuristic or radius
            std::map<ChunkCoord3D, std::int64_t> cost{{from, 0}};
            std::set<std::pair<std::int64_t, ChunkCoord3D>> open{{0, from}};
            while (!open.empty()) {
                const auto [g, c] = *open.begin();
                open.erase(open.begin());
                for (const auto& [nb, step] : links[c]) {
                    const auto it = cost.find(nb);
                    if (it != cost.end() && it->second <= g + step) continue;
                    if (it != cost.end()) open.erase({it->second, nb});
                    cost[nb] = g + step;
                    open.insert({g + step, nb});
                }
            }
            return cost;
        };
        auto pick = [](std::uint64_t n) {
            const std::uint64_t h = (n + 1u) * 0x9E3779B97F4A7C15ull;
            return ChunkCoord3D{static_cast<std::int64_t>((h >> 8) % 45u) - 22,
                                static_cast<std::int64_t>((h >> 24) % 6u) - 3,
                                static_cast<std::int64_t>((h >> 40) % 45u) - 22};
        };
        auto cost_of_way = [&](const std::vector<ChunkCoord3D>& way) -> std::int64_t {
            std::int64_t sum = 0;
            for (std::size_t i = 1; i < way.size(); ++i) {
                const auto& out = links[way[i - 1]];
                const auto it = std::find_if(out.begin(), out.end(), [&](const auto& l) { return l.first == way[i]; });
                if (it == out.end()) return -1;
                sum += it->second;
            }
            return sum;
        };
        std::size_t near_pairs = 0, near_wrong = 0, far_pairs = 0, far_wrong = 0, far_found = 0;
        std::int64_t far_cost = 0, far_cheapest = 0;
        navigation::HierNavStats far_stats{};
        for (std::uint64_t s = 0; s < 24u; ++s) {
            const ChunkCoord3D from = pick(s);
            const auto best = cheapest(from);
            for (std::uint64_t k = 0; k < 24u; ++k) {
                const ChunkCoord3D to = pick(1'000u + s * 24u + k);
                const auto it = best.find(to);
                const std::int64_t dd = std::max({std::llabs(floor_div(from.x, 16LL) - floor_div(to.x, 16LL)),
                                                  std::llabs(floor_div(from.y, 16LL) - floor_div(to.y, 16LL)),
                                                  std::llabs(floor_div(from.z, 16LL) - floor_div(to.z, 16LL))});
                navigation::HierNavStats one{};
                const auto way = mg.find_path(query(from, to, both, 64), &one);
                const bool right = way.found == (it != best.end()) &&
                                   (!way.found || (way.chunks.front() == from && way.chunks.back() == to &&
                                                   cost_of_way(way.chunks) == way.total_cost));
                if (dd <= 1) {
                    ++near_pairs;
                    if (!right || (way.found && way.total_cost != it->second)) ++near_wrong;
                } else {
                    ++far_pairs;
                    far_stats.region_expansions += one.region_expansions;
                    if (!right || (way.found && way.total_cost < it->second)) ++far_wrong;
                    if (way.found) {
                        ++far_found;
                        far_cost += way.total_cost;
                        far_cheapest += it->second;
                    }
                }
            }
        }
        const std::string counts = "near " + std::to_string(near_wrong) + "/" + std::to_string(near_pairs) + " far " +
                                   std::to_string(far_wrong) + "/" + std::to_string(far_pairs) + " found " +
                                   std::to_string(far_found) + " cost " + std::to_string(far_cost) + " cheapest " +
                                   std::to_string(far_cheapest) + " region expansions " +
                                   std::to_string(far_stats.region_expansions);
        CHECK_MSG(near_pairs >= 200u && near_wrong == 0u, "4.25 HIER: a near way must be the cheapest: " + counts);
        CHECK_MSG(far_pairs >= 100u && far_wrong == 0u && far_found >= 50u && far_stats.region_expansions > 0u,
                  "4.25 HIER: a far way must exist exactly when the flood fill finds one: " + counts);
        CHECK_MSG(far_cost * 100 <= far_cheapest * 125, "4.25 HIER: far ways at most 25% dearer: " + counts);
        std::cout << "[INFO] 4.25 HIER " << counts << "\n";

        // 400 chunks along the road: the macro level is used, and the way is right
        navigation::HierNavStats road{};
        const auto long_way = mg.find_path(query({0, 40, 0}, {400, 40, 0}, both, 512), &road);
        CHECK(long_way.found && long_way.total_cost == 4'000 && long_way.chunks.size() == 401u);
        CHECK(road.macro_expansions >= 3u && road.region_expansions >= 25u && road.district_expansions >= 401u);
        CHECK(!mg.find_path(query({0, 40, 0}, {400, 40, 0}, both, 399)).found);
        CHECK(!mg.find_path(query({0, 40, 0}, {22, 2, 22}, both, 512)).found); // Not connected
        navigation::HierNavStats again{};
        (void)mg.find_path(query({0, 40, 0}, {400, 40, 0}, both, 512), &again);
        CHECK(road.area_chunks > 0u && again.area_chunks == 0u); // Connected areas are kept until a passage changes

        // Work in a crowded place: every passage open, the radius of a creature. No more than the 9 x 9 x 9 chunks.
        std::vector<Edge> open_block;
        for (std::int64_t x = -8; x <= 8; ++x) {
            for (std::int64_t y = -8; y <= 8; ++y) {
                for (std::int64_t z = -8; z <= 8; ++z) {
                    if (x < 8) open_block.push_back({{x, y, z}, {x + 1, y, z}});
                    if (y < 8) open_block.push_back({{x, y, z}, {x, y + 1, z}});
                    if (z < 8) open_block.push_back({{x, y, z}, {x, y, z + 1}});
                }
            }
        }
        const world::World bw = world_of(open_block);
        navigation::HierNavGraph bg{};
        bg.refresh(bw);
        navigation::HierNavStats crowded{};
        CHECK(bg.find_path(query({0, 0, 0}, {4, 4, 4}, both, 4), &crowded).total_cost == 136);
        CHECK_MSG(crowded.district_expansions <= 729u && crowded.area_chunks == 0u && crowded.region_expansions == 0u,
                  "4.25 HIER: " + std::to_string(crowded.district_expansions) + " expansions");
    }

    // Tier 2 local 3D voxel A* (512 mm cells): wall-with-doorway detour, blocked room, underwater dive, vertical climb
    auto room_with_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        // Open box x in [0, 8000], y in [0, 4000], z in [0, 8000]; solid < 0, void > 0
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) {
            return -1000LL;
        }
        // Solid dividing wall at x in [3500, 4500] except doorway at z in [5000, 6800]
        if (p.x >= 3500 && p.x <= 4500 && (p.z < 5000 || p.z > 6800)) {
            return -800LL;
        }
        return 1000LL;
    };
    const auto lpath_same = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1200, 768, 1200}, Vec3Mm{1300, 768, 1300}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_same.found && lpath_same.waypoints_mm.size() == 1u);

    const auto lpath_detour = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, room_with_wall_sdf);
    CHECK(lpath_detour.found && lpath_detour.waypoints_mm.size() >= 10u);
    bool passed_doorway = false;
    bool all_open_void = true;
    for (const auto& wp : lpath_detour.waypoints_mm) {
        if (room_with_wall_sdf(wp) <= 200LL) all_open_void = false;
        if (wp.x >= 3500 && wp.x <= 4500 && wp.z >= 5000 && wp.z <= 6800) passed_doorway = true;
    }
    CHECK(all_open_void && passed_doorway);

    // Completely sealed wall with no doorway must fail cleanly
    auto sealed_wall_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 256 || p.x >= 7744 || p.y <= 0 || p.y >= 3800 || p.z <= 256 || p.z >= 7744) return -1000LL;
        if (p.x >= 3500 && p.x <= 4500) return -800LL;
        return 1000LL;
    };
    const auto lpath_blocked = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{6000, 768, 1500}, cap_walk, sealed_wall_sdf, -1'000'000LL, 512u);
    CHECK(!lpath_blocked.found);

    // Submerged siphon conduit: water at y = 2500 mm, corridor at y = 768 mm (< water - 500 mm)
    const auto lpath_no_dive = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim, room_with_wall_sdf, 2500LL, 1024u);
    CHECK(!lpath_no_dive.found);
    const auto lpath_dive_ok = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 5600}, Vec3Mm{6000, 768, 5600}, cap_walk | cap_swim | cap_dive, room_with_wall_sdf, 2500LL,
        1024u);
    CHECK(lpath_dive_ok.found && lpath_dive_ok.waypoints_mm.size() >= 8u);

    // Open vertical chimney ascent: Walk-only cannot climb mid-air, Climb and Fly succeed
    auto open_chimney_sdf = [](Vec3Mm p) -> std::int64_t {
        if (p.x <= 0 || p.x >= 3000 || p.z <= 0 || p.z >= 3000 || p.y <= 0 || p.y >= 6000) return -1000LL;
        return 1000LL;
    };
    const auto lpath_no_climb = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(!lpath_no_climb.found);
    const auto lpath_climb_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_walk | cap_climb, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_climb_local.found && lpath_climb_local.waypoints_mm.size() >= 6u);
    const auto lpath_fly_local = navigation::NavigationRuntime::find_local_path_3d(
        Vec3Mm{1500, 768, 1500}, Vec3Mm{1500, 4096, 1500}, cap_fly, open_chimney_sdf, -1'000'000LL, 1024u);
    CHECK(lpath_fly_local.found && lpath_fly_local.waypoints_mm.size() >= 6u);

    // ALG-NAV-VOLUME-SPARSE3D-v3 (§12.3, §12.3.1)
    {
        using Nav = navigation::NavigationRuntime;
        using Tree = navigation::SparseVolumeTree;
        constexpr std::int64_t kCell = Tree::kCellMm;
        const std::uint16_t cap_crawl = static_cast<std::uint16_t>(world::TraversalCapability::Crawl);
        const std::uint16_t cap_fish = static_cast<std::uint16_t>(cap_swim | cap_dive);
        auto middle = [](std::int64_t x, std::int64_t y, std::int64_t z) {
            return Vec3Mm{x * kCell + 256, y * kCell + 256, z * kCell + 256};
        };
        // Distance to the walls of open boxes: at least the true one inside their union
        auto open_boxes = [](const std::vector<AabbMm>& boxes) {
            return [open = boxes](Vec3Mm p) -> std::int64_t {
                std::int64_t d = -20'000;
                for (const auto& b : open) {
                    d = std::max(d, std::min({p.x - b.min.x, b.max.x - p.x, p.y - b.min.y, b.max.y - p.y, p.z - b.min.z,
                                              b.max.z - p.z}));
                }
                return d;
            };
        };
        constexpr std::int64_t kDry = -1'000'000LL;

        // Crawling: 680 mm of height is enough, 679 mm is not
        for (const std::int64_t height : {679LL, 680LL}) {
            const auto tube = open_boxes({AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{8'192, height, 1'536}}});
            const auto crawl = Nav::find_local_path_3d(middle(1, 0, 1), middle(12, 0, 1), cap_walk | cap_crawl, tube);
            CHECK_MSG(crawl.found == (height == 680LL), "4.25 VOLUME: crawl at " + std::to_string(height) + " mm");
            CHECK(!Nav::find_local_path_3d(middle(1, 0, 1), middle(12, 0, 1), cap_walk, tube).found);
        }
        // Walking: a step of 450 mm, not of 451 mm
        for (const std::int64_t rise : {450LL, 451LL}) {
            const auto step = open_boxes({AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{3'072, 4'096, 1'536}},
                                          AabbMm{Vec3Mm{2'048, rise, 0}, Vec3Mm{8'192, 4'096, 1'536}}});
            const auto up = Nav::find_local_path_3d(middle(1, 0, 1), middle(12, 1, 1), cap_walk, step);
            CHECK_MSG(up.found == (rise == 450LL), "4.25 VOLUME: step of " + std::to_string(rise) + " mm");
        }

        // Dropping: off a ledge of 2,048 mm, not of 2,560 mm
        for (const std::int64_t cells : {4LL, 5LL}) {
            const auto ledge = open_boxes({AabbMm{Vec3Mm{0, cells * kCell, 0}, Vec3Mm{3'072, 6'144, 1'536}},
                                           AabbMm{Vec3Mm{2'048, 0, 0}, Vec3Mm{8'192, 6'144, 1'536}}});
            const auto down = Nav::find_local_path_3d(middle(1, cells, 1), middle(12, 0, 1), cap_walk, ledge);
            CHECK_MSG(down.found == (cells == 4), "4.25 VOLUME: drop of " + std::to_string(cells * kCell) + " mm");
        }

        // Flying uses all 26 neighbours: 10 along one axis, 14 along two, 17 along three
        const auto hall = open_boxes({AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{16'384, 16'384, 16'384}}});
        CHECK(Nav::find_local_path_3d(middle(5, 5, 5), middle(8, 8, 8), cap_fly, hall).total_cost == 51);
        CHECK(Nav::find_local_path_3d(middle(5, 5, 5), middle(10, 7, 5), cap_fly, hall).total_cost == 58);
        CHECK(Nav::find_local_path_3d(middle(5, 5, 5), middle(5, 9, 5), cap_fly, hall).total_cost == 40);
        // Not through the edge where two blocks touch: round one of them
        const auto touching = open_boxes({AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{4'096, 4'096, 4'096}},
                                          AabbMm{Vec3Mm{4'096, 0, 4'096}, Vec3Mm{8'192, 4'096, 8'192}},
                                          AabbMm{Vec3Mm{3'072, 0, 3'072}, Vec3Mm{4'096, 4'096, 5'120}}});
        const auto through = Nav::find_local_path_3d(middle(7, 3, 7), middle(8, 3, 8), cap_fly, touching);
        CHECK_MSG(!through.found, "4.25 VOLUME: flew through the edge of two blocks");
        // Nor diagonally between two slim pillars, although the middle between them is open: 60 round them, not 14
        auto two_pillars = [&hall](Vec3Mm p) -> std::int64_t {
            const Vec3Mm q{p.x - 256, p.y, p.z - 256};
            const std::int64_t first = std::max(std::llabs(q.x - 8 * kCell), std::llabs(q.z - 7 * kCell)) - 106;
            const std::int64_t second = std::max(std::llabs(q.x - 7 * kCell), std::llabs(q.z - 8 * kCell)) - 106;
            return std::min({hall(p), first, second});
        };
        CHECK(two_pillars(Vec3Mm{8 * kCell, 1'792, 8 * kCell}) > Tree::kSolidMm);
        const auto between = Nav::find_local_path_3d(middle(7, 3, 7), middle(8, 3, 8), cap_fly, two_pillars);
        CHECK_MSG(between.found && between.total_cost == 60,
                  "4.25 VOLUME: between two pillars at a cost of " + std::to_string(between.total_cost));
        // Equal ways round a pillar in the middle: the one through the smaller cells
        auto pillar = [&hall](Vec3Mm p) -> std::int64_t {
            const std::int64_t out = std::max(std::llabs(p.x - 4'352), std::llabs(p.z - 4'352)) - 700;
            return std::min(hall(p), out);
        };
        const auto round_it = Nav::find_local_path_3d(middle(4, 8, 8), middle(12, 8, 8), cap_fly, pillar);
        bool on_small_side = round_it.found;
        for (const auto& wp : round_it.waypoints_mm)
            on_small_side = on_small_side && wp.z <= middle(0, 0, 8).z;
        CHECK_MSG(on_small_side, "4.25 VOLUME: equal ways must take the smaller cells");

        // Two halls joined by a flooded siphon and, higher up, by a dry gallery
        const std::vector<AabbMm> halls = {AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{6'144, 10'240, 4'096}},
                                           AabbMm{Vec3Mm{12'288, 0, 0}, Vec3Mm{18'432, 10'240, 4'096}}};
        const AabbMm siphon{Vec3Mm{5'120, 0, 1'024}, Vec3Mm{13'312, 1'536, 3'072}};
        const AabbMm gallery{Vec3Mm{5'120, 7'168, 1'024}, Vec3Mm{13'312, 9'216, 3'072}};
        constexpr std::int64_t kSurface = 4'096;
        auto with = [&](std::initializer_list<AabbMm> more) {
            std::vector<AabbMm> all = halls;
            all.insert(all.end(), more);
            return open_boxes(all);
        };
        const Vec3Mm air_a = middle(4, 15, 4), air_b = middle(30, 15, 4);
        const Vec3Mm pool_a = middle(4, 3, 4), pool_b = middle(30, 3, 4);
        CHECK(Nav::find_local_path_3d(air_a, air_b, cap_fly, with({siphon, gallery}), kSurface, 16'384u).found);
        CHECK_MSG(!Nav::find_local_path_3d(air_a, air_b, cap_fly, with({siphon}), kSurface, 16'384u).found,
                  "4.25 VOLUME: a bat must not fly through a flooded passage");
        CHECK(Nav::find_local_path_3d(pool_a, pool_b, cap_fish, with({siphon, gallery}), kSurface, 16'384u).found);
        CHECK_MSG(!Nav::find_local_path_3d(pool_a, pool_b, cap_fish, with({gallery}), kSurface, 16'384u).found,
                  "4.25 VOLUME: a fish must not leave the water");
        CHECK(!Nav::find_local_path_3d(pool_a, air_a, cap_fish, with({siphon}), kSurface, 16'384u).found);
        // The last cell below the surface, not the first one above it
        CHECK(Nav::find_local_path_3d(pool_a, middle(4, 7, 4), cap_fish, with({siphon}), kSurface, 16'384u).found);
        CHECK_MSG(!Nav::find_local_path_3d(pool_a, middle(4, 8, 4), cap_fish, with({siphon}), kSurface, 16'384u).found,
                  "4.25 VOLUME: a fish must not go into the air above the water");
        const auto dive =
            Nav::find_local_path_3d(pool_a, pool_b, cap_walk | cap_fish, with({siphon}), kSurface, 16'384u);
        CHECK_MSG(dive.found, "4.25 VOLUME: a diver must pass the siphon");
        CHECK(!Nav::find_local_path_3d(pool_a, pool_b, cap_walk | cap_swim, with({siphon}), kSurface, 16'384u).found);

        // Against a plain flood over the same 26 moves, in a building of rooms and doors
        std::vector<AabbMm> rooms;
        for (std::int64_t rx = 0; rx < 3; ++rx) {
            for (std::int64_t ry = 0; ry < 2; ++ry) {
                for (std::int64_t rz = 0; rz < 3; ++rz) {
                    const Vec3Mm at{rx * 5'120, ry * 5'120, rz * 5'120};
                    rooms.push_back(AabbMm{at, Vec3Mm{at.x + 4'608, at.y + 4'608, at.z + 4'608}});
                    const std::int64_t door = 1'024 * ((rx + 2 * ry + 3 * rz) % 3);
                    if (rx < 2 && (rx + ry + rz) % 3 != 1) {
                        rooms.push_back(AabbMm{Vec3Mm{at.x + 3'584, at.y, at.z + door},
                                               Vec3Mm{at.x + 6'144, at.y + 1'536, at.z + door + 1'536}});
                    }
                    if (rz < 2 && (rx + ry) % 2 == 0) {
                        rooms.push_back(AabbMm{Vec3Mm{at.x + door, at.y + 1'024, at.z + 3'584},
                                               Vec3Mm{at.x + door + 1'536, at.y + 2'560, at.z + 6'144}});
                    }
                    if (ry == 0 && (rx + rz) % 2 == 1) {
                        rooms.push_back(AabbMm{Vec3Mm{at.x + door, at.y + 3'584, at.z + 1'024},
                                               Vec3Mm{at.x + door + 1'536, at.y + 6'144, at.z + 2'560}});
                    }
                }
            }
        }
        const auto building = open_boxes(rooms);
        using navigation::GridCell;
        auto cell_open = [&](GridCell c) { return building(middle(c.x, c.y, c.z)) > 200; };
        auto flood_costs = [&](GridCell from) {
            std::map<GridCell, std::int64_t> cost{{from, 0}};
            std::set<std::pair<std::int64_t, GridCell>> todo{{0, from}};
            while (!todo.empty()) {
                const auto [g, c] = *todo.begin();
                todo.erase(todo.begin());
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        for (std::int64_t dz = -1; dz <= 1; ++dz) {
                            const std::int64_t axes = dx * dx + dy * dy + dz * dz;
                            bool box_open = axes != 0;
                            for (int part = 1; part < 8 && box_open; ++part) {
                                box_open =
                                    cell_open({c.x + ((part & 1) != 0 ? dx : 0), c.y + ((part & 2) != 0 ? dy : 0),
                                               c.z + ((part & 4) != 0 ? dz : 0)});
                            }
                            const GridCell nb{c.x + dx, c.y + dy, c.z + dz};
                            const Vec3Mm a = middle(c.x, c.y, c.z), b = middle(nb.x, nb.y, nb.z);
                            if (!box_open || building(Vec3Mm{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2}) <= 100)
                                continue;
                            const std::int64_t ng = g + ((axes == 1) ? 10 : ((axes == 2) ? 14 : 17));
                            const auto it = cost.find(nb);
                            if (it != cost.end() && it->second <= ng) continue;
                            if (it != cost.end()) todo.erase({it->second, nb});
                            cost[nb] = ng;
                            todo.insert({ng, nb});
                        }
                    }
                }
            }
            return cost;
        };
        std::size_t pairs = 0, reached = 0, wrong = 0, most_samples = 0, most_single = 0;
        for (std::int64_t a = 0; a < 6; ++a) {
            const GridCell from{4 + 10 * (a % 3), 4 + 10 * (a % 2), 4 + 10 * (a / 2)};
            const auto truth = flood_costs(from);
            for (std::int64_t b = 0; b < 18; ++b) {
                const GridCell to{4 + 10 * (b % 3), 4 + 10 * ((b / 3) % 2), 4 + 10 * (b / 6)};
                const auto fast = Nav::find_local_path_3d(middle(from.x, from.y, from.z), middle(to.x, to.y, to.z),
                                                          cap_fly, building, kDry, 60'000u, {}, nullptr, 1);
                const auto each = Nav::find_local_path_3d(middle(from.x, from.y, from.z), middle(to.x, to.y, to.z),
                                                          cap_fly, building, kDry, 60'000u);
                const auto it = truth.find(to);
                ++pairs;
                reached += fast.found ? 1u : 0u;
                if (fast.found != (it != truth.end()) || (fast.found && fast.total_cost != it->second) ||
                    fast.waypoints_mm != each.waypoints_mm) {
                    ++wrong;
                }
                most_samples = std::max(most_samples, fast.distance_samples);
                most_single = std::max(most_single, each.distance_samples);
            }
        }
        CHECK_MSG(wrong == 0u && reached >= 40u && reached < pairs + 1u,
                  "4.25 VOLUME: " + std::to_string(wrong) + " of " + std::to_string(pairs) +
                      " ways differ from the flood, " + std::to_string(reached) + " found");

        // Work: the search stops at its limit, and a large open space costs fewer questions than cells
        const auto sealed = Nav::find_local_path_3d(middle(5, 5, 5), middle(40, 5, 5), cap_fly, hall, kDry, 512u);
        CHECK(!sealed.found && sealed.expansions == 512u && sealed.distance_samples <= 512u * 27u);
        // Its way ends at the wall in front of the goal, not at the start and not in the rock
        CHECK(sealed.waypoints_mm.front() == middle(5, 5, 5) && sealed.waypoints_mm.back() == middle(31, 5, 5));
        const std::function<std::int64_t(Vec3Mm)> hall_fn =
            open_boxes({AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{kChunkExtentMm, kChunkExtentMm, kChunkExtentMm}}});
        Tree blocks(hall_fn, 1), leaves(hall_fn, 0);
        bool same_side = true;
        for (std::int64_t x = -4; x < 68; ++x) {
            for (std::int64_t y = -4; y < 68; ++y) {
                for (std::int64_t z = -4; z < 68; ++z) {
                    const std::int64_t d = leaves.sample({x, y, z}), b = blocks.sample({x, y, z});
                    same_side = same_side && (d > Tree::kOpenMm) == (b > Tree::kOpenMm) &&
                                (d <= Tree::kSolidMm) == (b <= Tree::kSolidMm);
                }
            }
        }
        CHECK(same_side && leaves.distance_samples() == 373'248u);
        CHECK_MSG(blocks.distance_samples() * 2u < leaves.distance_samples(),
                  "4.25 VOLUME: " + std::to_string(blocks.distance_samples()) + " questions");
        std::cout << "[INFO] 4.25 VOLUME " << reached << "/" << pairs << " found, " << most_samples << " and "
                  << most_single << " questions, blocks " << blocks.distance_samples() << "\n";
    }

    // 4.8 Millimetre Multi-Body Rigid-Body Stacking, XPBD Rope/Cable Tension & Telegraphed Combat State Machine (§12.2,
    // §12.1)
    {
        // A. Two 500 mm stone crates dropped onto flat SDF floor y = 10,000 mm -> exact vertical stacking equilibrium.
        std::array<physics::RigidBodyMm, 2> stack_boxes{};
        stack_boxes[0].id = 0;
        stack_boxes[0].shape = physics::RigidShapeKind::Box;
        stack_boxes[0].pos_mm = Vec3Mm{0, 10'380, 0};
        stack_boxes[0].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[0].mass_g = 12'000;
        stack_boxes[0].restitution_u16 = 0;

        stack_boxes[1].id = 1;
        stack_boxes[1].shape = physics::RigidShapeKind::Box;
        stack_boxes[1].pos_mm = Vec3Mm{0, 11'050, 0};
        stack_boxes[1].half_extents_mm = Vec3Mm{250, 250, 250};
        stack_boxes[1].mass_g = 8'000;
        stack_boxes[1].restitution_u16 = 0;

        std::span<physics::XpbdDistanceConstraintMm> no_constraints{};
        for (int s = 0; s < 60; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(stack_boxes, no_constraints, flat_floor_sdf, 25);
        }
        CHECK_MSG(stack_boxes[0].grounded && std::llabs(stack_boxes[0].pos_mm.y - 10'250LL) <= 8LL,
                  "Lower crate y=" + std::to_string(stack_boxes[0].pos_mm.y));
        CHECK_MSG(stack_boxes[1].grounded && std::llabs(stack_boxes[1].pos_mm.y - 10'750LL) <= 12LL,
                  "Stacked upper crate y=" + std::to_string(stack_boxes[1].pos_mm.y));

        // B. Unilateral XPBD piton rope: slack when dist < rest_length_mm, taut & load-bearing at rest_length_mm.
        std::array<physics::RigidBodyMm, 1> load{};
        load[0].id = 0;
        load[0].shape = physics::RigidShapeKind::Sphere;
        load[0].pos_mm = Vec3Mm{0, 14'200, 0}; // 800 mm below anchor (slack)
        load[0].half_extents_mm = Vec3Mm{200, 200, 200};
        load[0].mass_g = 10'000;

        std::array<physics::XpbdDistanceConstraintMm, 1> rope{};
        rope[0].body_a = 0;
        rope[0].anchor_to_world = true;
        rope[0].world_anchor_mm = Vec3Mm{0, 15'000, 0};
        rope[0].rest_length_mm = 2'000;
        rope[0].compliance_mm_per_kN = 0;
        rope[0].unilateral_rope = true;

        physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        CHECK_MSG(rope[0].tension_mN == 0, "Slack unilateral rope reported non-zero tension!");

        // Now hang load directly at 2,000 mm below piton anchor under gravity -> XPBD rope arrests fall & holds T ~=
        // m*g (~98,100 mN).
        load[0].pos_mm = Vec3Mm{0, 13'000, 0};
        load[0].vel_mm_s = Vec3Mm{0, -600, 0};
        for (int s = 0; s < 20; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(load, rope, nullptr, 20);
        }
        const std::int64_t rdx = load[0].pos_mm.x - rope[0].world_anchor_mm.x;
        const std::int64_t rdy = load[0].pos_mm.y - rope[0].world_anchor_mm.y;
        const std::int64_t rdz = load[0].pos_mm.z - rope[0].world_anchor_mm.z;
        const std::int64_t rope_dist =
            static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(rdx * rdx + rdy * rdy + rdz * rdz)));
        CHECK_MSG(rope_dist <= 2'005LL && rope[0].tension_mN > 80'000LL,
                  "XPBD rope failed to arrest hanging load! dist=" + std::to_string(rope_dist) +
                      " tension_mN=" + std::to_string(rope[0].tension_mN));

        // C. Telegraphed CombatSwingState Windup -> ActiveArc -> Recovery -> Idle
        physics::CombatSwingState swing{};
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{100 * kTicksPerMillisecond}, true);
        CHECK(swing.phase == physics::CombatPhase::Windup);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{290 * kTicksPerMillisecond}, false);
        CHECK(swing.phase == physics::CombatPhase::ActiveArc);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{420 * kTicksPerMillisecond}, false);
        CHECK(swing.phase == physics::CombatPhase::Recovery);
        physics::PhysicsWorld::step_combat_swing(swing, WorldTime{670 * kTicksPerMillisecond}, false);
        CHECK(swing.phase == physics::CombatPhase::Idle);

        // D. Rotational 3D Rigid-Body Dynamics: Principal Inertia, Off-Center Torque, Q16.16 Quaternion & Rolling
        // Coupling (§12.1)
        std::array<physics::RigidBodyMm, 1> spin_box{};
        spin_box[0].id = 10;
        spin_box[0].shape = physics::RigidShapeKind::Box;
        spin_box[0].pos_mm = Vec3Mm{0, 15'000, 0};
        spin_box[0].half_extents_mm = Vec3Mm{300, 220, 260};
        spin_box[0].mass_g = 12'000;
        const Vec3Mm inertia_box = physics::PhysicsWorld::compute_principal_inertia_g_mm2(spin_box[0]);
        CHECK(inertia_box.x > 0 && inertia_box.y > 0 && inertia_box.z > 0);
        physics::PhysicsWorld::apply_impulse_at_offset_mm(spin_box[0], Vec3Mm{24'000, 0, 0}, Vec3Mm{0, 180, 120});
        CHECK(spin_box[0].vel_mm_s.x > 0);
        CHECK(spin_box[0].ang_vel_mrad_s.y != 0 || spin_box[0].ang_vel_mrad_s.z != 0);
        for (int s = 0; s < 30; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(spin_box, no_constraints, nullptr, 20);
        }
        const auto& q = spin_box[0].orient_q16;
        CHECK(q.x != 0 || q.y != 0 || q.z != 0);
        const std::uint64_t qn2 =
            static_cast<std::uint64_t>(static_cast<std::int64_t>(q.x) * q.x + static_cast<std::int64_t>(q.y) * q.y +
                                       static_cast<std::int64_t>(q.z) * q.z + static_cast<std::int64_t>(q.w) * q.w);
        const std::int64_t q_len = static_cast<std::int64_t>(isqrt64(qn2));
        CHECK_MSG(std::llabs(q_len - 65536LL) <= 8LL, "Quaternion norm drifted: " + std::to_string(q_len));
        const auto basis = physics::PhysicsWorld::quat_to_basis3(q);
        const float det = basis[0] * (basis[4] * basis[8] - basis[5] * basis[7]) -
                          basis[1] * (basis[3] * basis[8] - basis[5] * basis[6]) +
                          basis[2] * (basis[3] * basis[7] - basis[4] * basis[6]);
        CHECK(std::fabs(det - 1.0f) < 0.02f);

        // No-slip rolling sphere along flat SDF floor couples horizontal velocity into angular spin
        std::array<physics::RigidBodyMm, 1> roller{};
        roller[0].id = 11;
        roller[0].shape = physics::RigidShapeKind::Sphere;
        roller[0].pos_mm = Vec3Mm{0, 10'250, 0};
        roller[0].vel_mm_s = Vec3Mm{2'000, 0, 0};
        roller[0].half_extents_mm = Vec3Mm{250, 250, 250};
        roller[0].mass_g = 10'000;
        for (int s = 0; s < 15; ++s) {
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(roller, no_constraints, flat_floor_sdf, 20);
        }
        CHECK(roller[0].ang_vel_mrad_s.z != 0);
    }

    // 4.9 Spatial 3D Gas Advection-Diffusion Grid (16x3x16), Vertical Buoyancy & Exact 1 umol Conservation (§9.1)
    {
        const auto rules_g = *config::resolve_rule_stack("determinism_reference", seed);
        world::World wg = world::World::create(seed, rules_g);
        simulation::run_world_genesis(wg, 100u);
        auto& g0 = simulation::enable_spatial_gas_grid(wg, ChunkCoord3D{0, 0, 0}, 0u, 650, 0);
        auto& g1 = simulation::enable_spatial_gas_grid(wg, ChunkCoord3D{1, 0, 0}, 0u, 650, 0);
        (void)g1;
        // Inject concentrated CH4 in floor sump near East boundary + CO2 in ceiling dome
        g0.gas_umol[world::SpatialGasGrid::cell_index(15, 0, 8)][static_cast<std::size_t>(world::GasSpecies::CH4)] +=
            450'000LL;
        g0.gas_umol[world::SpatialGasGrid::cell_index(8, 2, 8)][static_cast<std::size_t>(world::GasSpecies::CO2)] +=
            450'000LL;

        const std::int64_t tot_ch4_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::CH4);
        const std::int64_t tot_co2_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::CO2);
        const std::int64_t tot_o2_0 = simulation::total_spatial_gas_umol(wg, world::GasSpecies::O2);

        for (int s = 0; s < 30; ++s) {
            simulation::step_spatial_gas_grids(wg, 6'000);
        }

        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::CH4) == tot_ch4_0);
        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::CO2) == tot_co2_0);
        CHECK(simulation::total_spatial_gas_umol(wg, world::GasSpecies::O2) == tot_o2_0);

        const auto& g0_after = wg.Hcal.gas_grids.at(ChunkCoord3D{0, 0, 0});
        const auto& g1_after = wg.Hcal.gas_grids.at(ChunkCoord3D{1, 0, 0});
        // Buoyancy lifted CH4 to ceiling zone 2 and sank CO2 to floor zone 0
        CHECK(g0_after.gas_umol[world::SpatialGasGrid::cell_index(15, 2, 8)]
                               [static_cast<std::size_t>(world::GasSpecies::CH4)] > 50'000LL);
        CHECK(g0_after.gas_umol[world::SpatialGasGrid::cell_index(8, 0, 8)]
                               [static_cast<std::size_t>(world::GasSpecies::CO2)] > 50'000LL);
        // Eastward draft advected CH4 across chunk boundary into (1,0,0)
        std::int64_t east_ch4 = 0;
        for (int y = 0; y < world::SpatialGasGrid::kDimY; ++y) {
            east_ch4 += g1_after.gas_umol[world::SpatialGasGrid::cell_index(0, y, 8)]
                                         [static_cast<std::size_t>(world::GasSpecies::CH4)];
        }
        CHECK_MSG(east_ch4 > 0, "SpatialGasGrid failed to advect CH4 eastward into neighbor chunk (1,0,0)");
        const auto lamp_ceil = simulation::sample_spatial_gas_lamp(g0_after, 31.0f, 2u, 16.5f);
        CHECK(lamp_ceil.ch4_permille > 0);
    }

    // 4.10 Commit E Physics & Simulation Conformance Verification (AP4-A1/A4/B2/B3/B4/B5/B6,
    // AP5-A1/A5/B6/B8/B11/B14/B16)
    {
        // A. Swim eye offset +280 mm above water & dt-proportional buoyancy (AP5-B6)
        {
            auto deep_floor = [](Vec3Mm p) -> std::int64_t { return p.y - 5'000LL; };
            physics::CharacterBody sw{};
            sw.pos = QuantizedWorldPoint{0, 8'200, 0};
            physics::EnvironmentProbe ep{};
            ep.water_y_mm = 10'000LL;
            physics::MoveInput in{};
            for (int i = 0; i < 60; ++i) {
                physics::PhysicsWorld::move_character(sw, in, ep, deep_floor, 50);
            }
            const std::int64_t eye_y = sw.pos.y_mm + sw.eye_offset_mm;
            CHECK_MSG(sw.mode == physics::LocomotionMode::Swim && std::llabs(eye_y - (ep.water_y_mm + 280LL)) <= 10LL,
                      "Swim mode must stabilize eyes at water_y + 280 mm; eye_y=" + std::to_string(eye_y));
        }

        // B. Rough-rock climb (Mohs >= 3.0 & slope in [65..92] deg), stamina drain/regen & exact 35.0 C hypothermia
        // penalty (AP5-A5, AP5-B14)
        {
            physics::CharacterBody cl{};
            cl.pos = QuantizedWorldPoint{0, 10'000, 0};
            cl.stamina_ticks = 5'000 * kTicksPerMillisecond;
            physics::EnvironmentProbe ep{};
            ep.rock_mohs_q16 = 327'680; // Mohs 5.0
            ep.wall_slope_deg = 80;
            ep.body_temp_mK = 310'150;
            physics::MoveInput in{};
            in.want_climb = true;
            in.wish_dir_y_q16 = 65536;
            physics::PhysicsWorld::move_character(cl, in, ep, flat_floor_sdf, 100);
            CHECK_MSG(cl.mode == physics::LocomotionMode::Climb && cl.stamina_ticks < 5'000 * kTicksPerMillisecond,
                      "Rough-rock climb should activate at Mohs>=3.0, slope 80 deg & drain stamina");
            // Smooth slope (45 deg) with no ladder/rope/hoist cannot climb
            ep.wall_slope_deg = 45;
            physics::PhysicsWorld::move_character(cl, in, ep, flat_floor_sdf, 100);
            CHECK_MSG(cl.mode != physics::LocomotionMode::Climb,
                      "Should not rough-rock climb on 45-degree slope without aid");
            // Hypothermia (< 35.0 C = 308,150 mK) reduces stamina recovery vs normothermia (35.0 C)
            physics::CharacterBody normo{}, hypo{};
            normo.pos = hypo.pos = QuantizedWorldPoint{0, 10'000, 0};
            normo.stamina_ticks = hypo.stamina_ticks = 4'000 * kTicksPerMillisecond;
            physics::EnvironmentProbe ep_n{}, ep_h{};
            ep_n.body_temp_mK = 308'150;
            ep_h.body_temp_mK = 307'950;
            physics::MoveInput idle{};
            physics::PhysicsWorld::move_character(normo, idle, ep_n, flat_floor_sdf, 500);
            physics::PhysicsWorld::move_character(hypo, idle, ep_h, flat_floor_sdf, 500);
            CHECK_MSG(normo.stamina_ticks > hypo.stamina_ticks,
                      "Hypothermia (< 35.0 C) must reduce stamina recovery vs 35.0 C");
        }

        // C. Multi-tick smooth Mantle requiring 1800 mm standing clearance (AP5-B16)
        {
            // Step/ledge at x >= 100 mm rising from y = 10,000 mm to y = 11,100 mm (1,100 mm <= 1,350 mm), open above
            auto ledge_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t fl = (p.x >= 100LL) ? 11'100LL : 10'000LL;
                return p.y - fl;
            };
            physics::CharacterBody mb{};
            mb.pos = QuantizedWorldPoint{50, 10'000, 0};
            physics::EnvironmentProbe ep{};
            ep.near_ladder = true;
            physics::MoveInput in{};
            in.want_climb = true;
            in.wish_dir_x_q16 = 65536; // Push toward +X ledge
            physics::PhysicsWorld::move_character(mb, in, ep, ledge_sdf, 50);
            CHECK_MSG(mb.mantling && mb.pos.y_mm < 11'100LL && mb.pos.y_mm > 10'000LL,
                      "Mantle must smoothly interpolate over multiple ticks rather than teleporting");
            in.want_climb = false;
            in.wish_dir_x_q16 = 0;
            for (int i = 0; i < 6; ++i)
                physics::PhysicsWorld::move_character(mb, in, ep, ledge_sdf, 50);
            CHECK_MSG(!mb.mantling && mb.pos.y_mm >= 11'090LL && mb.pos.y_mm <= 11'110LL,
                      "Mantle must complete smoothly at exact ledge top; y=" + std::to_string(mb.pos.y_mm));

            // Low ceiling (only 1200 mm above ledge < 1800 mm required) must block mantle
            auto low_ceil_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t fl = (p.x >= 100LL) ? 11'100LL : 10'000LL;
                const std::int64_t ceil_d = (p.x >= 100LL) ? (12'300LL - p.y) : 10'000LL;
                return std::min(p.y - fl, ceil_d);
            };
            physics::CharacterBody blocked{};
            blocked.pos = QuantizedWorldPoint{50, 10'000, 0};
            in.want_climb = true;
            in.wish_dir_x_q16 = 65536;
            physics::PhysicsWorld::move_character(blocked, in, ep, low_ceil_sdf, 50);
            CHECK_MSG(!blocked.mantling && blocked.pos.y_mm == 10'000LL,
                      "Mantle must be rejected when standing clearance above ledge is < 1800 mm");
        }

        // C2. The sideways push out of rock: at most 180 mm at a time, and only to a place with more room
        {
            using physics::PhysicsWorld;
            // A passage 300 mm wide between two rock faces, narrower than the body: a push by the whole missing
            // distance throws it from one rock into the other and back.
            auto slot_sdf = [](Vec3Mm p) -> std::int64_t { return std::min<std::int64_t>(p.x, 300LL - p.x); };
            auto clearance = [](const physics::CharacterBody& b, const auto& sdf) -> std::int64_t {
                return sdf(Vec3Mm{b.pos.x_mm, b.pos.y_mm + b.height_mm / 2LL, b.pos.z_mm});
            };
            physics::CharacterBody stuck{};
            stuck.pos = QuantizedWorldPoint{-410, 10'000, 0};
            std::int64_t longest_mm = 0LL;
            bool always_more_room = true;
            for (int i = 0; i < 12; ++i) {
                const auto before = stuck.pos;
                const std::int64_t room_before = clearance(stuck, slot_sdf);
                PhysicsWorld::push_sideways_out_of_rock(stuck, slot_sdf);
                const std::int64_t moved = std::llabs(stuck.pos.x_mm - before.x_mm);
                longest_mm = std::max(longest_mm, moved);
                if (moved != 0LL && clearance(stuck, slot_sdf) <= room_before) always_more_room = false;
            }
            CHECK_MSG(longest_mm == 180LL,
                      "One push out of rock must move the body at most 180 mm; got " + std::to_string(longest_mm));
            CHECK_MSG(always_more_room, "Every push must end in a place with more room");
            CHECK_MSG(clearance(stuck, slot_sdf) >= 100LL, "The body must end near the middle of the passage; room=" +
                                                               std::to_string(clearance(stuck, slot_sdf)));

            // A diagonal rock face: the limit holds for the whole push, not for each axis.
            auto diagonal_sdf = [](Vec3Mm p) -> std::int64_t { return ((p.x + p.z) * 46'341LL) / 65'536LL; };
            physics::CharacterBody diag{};
            diag.pos = QuantizedWorldPoint{-300, 10'000, -300};
            PhysicsWorld::push_sideways_out_of_rock(diag, diagonal_sdf);
            const std::int64_t ddx = diag.pos.x_mm + 300LL;
            const std::int64_t ddz = diag.pos.z_mm + 300LL;
            CHECK_MSG(ddx > 0LL && ddx == ddz && ddx * ddx + ddz * ddz <= 180LL * 180LL,
                      "A diagonal push must also move at most 180 mm; got " + std::to_string(ddx) + ", " +
                          std::to_string(ddz));

            // A body with enough room, and a body whose rock is below it, stay where they are.
            physics::CharacterBody clear_body{};
            clear_body.pos = QuantizedWorldPoint{320, 10'000, 0};
            PhysicsWorld::push_sideways_out_of_rock(clear_body, [](Vec3Mm p) -> std::int64_t { return p.x; });
            physics::CharacterBody low_body{};
            low_body.pos = QuantizedWorldPoint{0, 9'000, 0};
            PhysicsWorld::push_sideways_out_of_rock(low_body, flat_floor_sdf);
            CHECK(clear_body.pos.x_mm == 320 && clear_body.pos.z_mm == 0);
            CHECK(low_body.pos.x_mm == 0 && low_body.pos.z_mm == 0);
        }

        // D. Bisected survey hammer echolocation probe <= 1 mm accuracy (AP5-B11)
        {
            // Slab from x = 1234 mm to x = 2345 mm (thickness = 1111 mm < 1800 mm)
            auto slab_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t d_front = 1234LL - p.x;
                const std::int64_t d_back = p.x - 2345LL;
                return std::max(d_front, d_back);
            };
            const auto ep = physics::PhysicsWorld::survey_hammer_echolocation_probe(
                Vec3Mm{0, 0, 0}, Vec3Mm{65536, 0, 0}, slab_sdf, 10'000LL);
            CHECK_MSG(ep.hit_surface && std::llabs(ep.distance_mm - 1234LL) <= 1LL,
                      "Hammer probe front face distance must be bisected to <= 1 mm; got " +
                          std::to_string(ep.distance_mm));
            CHECK_MSG(ep.hollow_behind_wall && std::llabs(ep.wall_thickness_mm - 1111LL) <= 2LL,
                      "Hammer probe hollow wall thickness must be bisected to <= 2 mm; got " +
                          std::to_string(ep.wall_thickness_mm));
        }

        // E. Silt-out toggle & 25,000-tick settling + underwater fog density mapping (AP5-A1, AP5-B8)
        {
            auto silt_floor = [](Vec3Mm p) -> std::int64_t { return p.y - 9'000LL; };
            physics::CharacterBody sb{};
            sb.pos = QuantizedWorldPoint{0, 9'100, 0};
            physics::EnvironmentProbe ep{};
            ep.water_y_mm = 13'000LL;
            ep.over_sediment_floor = true;
            ep.enable_silt_out = false;
            physics::MoveInput in{};
            in.want_dive = true;
            in.sprint = true;
            in.wish_dir_x_q16 = 65536;
            physics::PhysicsWorld::move_character(sb, in, ep, silt_floor, 50);
            CHECK_MSG(sb.silt_turbidity_q16 == 0 && !sb.silt_plume_triggered,
                      "enable_silt_out=false must suppress silt turbidity");
            ep.enable_silt_out = true;
            physics::PhysicsWorld::move_character(sb, in, ep, silt_floor, 50);
            CHECK_MSG(sb.silt_turbidity_q16 == 121'242 && sb.silt_plume_triggered,
                      "enable_silt_out=true must trigger 1.85 Q16 silt plume near bottom");
            CHECK(physics::silt_turbidity_to_underwater_fog_density(0) >= 0.079f &&
                  physics::silt_turbidity_to_underwater_fog_density(0) <= 0.081f);
            CHECK(physics::silt_turbidity_to_underwater_fog_density(121'242) >= 1.84f &&
                  physics::silt_turbidity_to_underwater_fog_density(121'242) <= 1.86f);
        }

        // F. N2/O2 do NOT stratify under buoyancy; true Ideal Gas Boyle's Law; antisymmetric surface-only wind
        // (AP4-B2/B3/B6)
        {
            const auto rules_e = *config::resolve_rule_stack("determinism_reference", seed);
            world::World we = world::World::create(seed, rules_e);
            simulation::run_world_genesis(we, 100u);
            auto& ch_e0 = we.Hcal.chambers[0];
            const std::int64_t o2_z0_init = ch_e0.gas_umol[0][1];
            const std::int64_t o2_z2_init = ch_e0.gas_umol[2][1];
            const std::int64_t n2_z0_init = ch_e0.gas_umol[0][0];
            we.Hcal.conduits.clear(); // Isolate single chamber buoyancy
            for (int t = 0; t < 40; ++t)
                simulation::step_three_zone_gases_and_wind(we, 6'000);
            CHECK_MSG(ch_e0.gas_umol[0][1] == o2_z0_init && ch_e0.gas_umol[2][1] == o2_z2_init &&
                          ch_e0.gas_umol[0][0] == n2_z0_init,
                      "Bulk atmospheric N2 and O2 must NOT stratify vertically under buoyancy (AP4-B2)");

            // Boyle's Law / Ideal Gas Law responds to temperature AND total moles via step_hydrology
            ch_e0.sealed = true;
            ch_e0.vented = false;
            ch_e0.temperature_mK = 286'000;
            simulation::step_hydrology(we, 6'000);
            const std::int32_t p_cool = ch_e0.pressure_Pa;
            ch_e0.temperature_mK = 429'000; // 1.5x absolute T -> ~1.5x P
            simulation::step_hydrology(we, 6'000);
            const std::int32_t p_hot = ch_e0.pressure_Pa;
            CHECK_MSG(p_hot > (p_cool * 14) / 10 && p_hot < (p_cool * 16) / 10,
                      "Sealed air bell pressure must obey ideal gas law P ~ n*R*T/V (AP4-B3)");

            // Antisymmetric chimney & surface-only barometric forcing (AP4-B6)
            world::World wa = world::World::create(seed, rules_e);
            world::World wb = world::World::create(seed, rules_e);
            simulation::run_world_genesis(wa, 50u);
            simulation::run_world_genesis(wb, 50u);
            wa.Hcal.chambers.resize(2);
            wb.Hcal.chambers.resize(2);
            wa.Hcal.chambers[0].floor_y_mm = -400'000;
            wa.Hcal.chambers[0].ceil_y_mm = -390'000;
            wa.Hcal.chambers[0].vented = true;
            wa.Hcal.chambers[0].temperature_mK = 310'000;
            wa.Hcal.chambers[1].floor_y_mm = -360'000;
            wa.Hcal.chambers[1].ceil_y_mm = -350'000;
            wa.Hcal.chambers[1].vented = true;
            wa.Hcal.chambers[1].temperature_mK = 310'000;
            wb.Hcal.chambers[0] = wa.Hcal.chambers[1];
            wb.Hcal.chambers[1] = wa.Hcal.chambers[0];
            wa.Hcal.conduits = {
                world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 0, 0, 65535, 200, 0, 0}};
            wb.Hcal.conduits = {
                world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir, 0, 0, 65535, 200, 0, 0}};
            simulation::step_three_zone_gases_and_wind(wa, 6'000);
            simulation::step_three_zone_gases_and_wind(wb, 6'000);
            CHECK_MSG(wa.Hcal.conduits[0].last_air_flux_mL == -wb.Hcal.conduits[0].last_air_flux_mL,
                      "Wind forcing must be strictly antisymmetric under node swap (AP4-B6)");
        }

        // G. Unshielded fire degrades shoring -> Hoek-Brown collapse with paired CarveSphere + DepositTalus (AP4-A4,
        // AP4-B5)
        {
            const auto rules_f = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wf = world::World::create(seed, rules_f);
            simulation::run_world_genesis(wf, 100u);
            auto& sp = wf.Rho.spans[0];
            sp.gsi = 28;
            sp.sigma_ci_mpa = 22;
            sp.span_mm = 11'000;
            sp.arch_thickness_mm = 800;
            sp.shoring_support_mm = 600;
            sp.depth_m = 240;
            sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);

            world::ActiveFire f{};
            f.id = StableId{0xBAAD0001ull, 1u};
            f.chamber_index = 0u;
            f.gas_zone = 1u;
            f.fuel_g = 20'000;
            f.temperature_mK = 950'000;
            f.shielded_safety_lamp = false;
            f.active = true;
            wf.Rho.fires.push_back(f);

            const std::int32_t sh_before = sp.shoring_support_mm;
            for (int t = 0; t < 40; ++t) {
                (void)simulation::step_fire_and_deflagration(wf, 6'000);
                (void)simulation::structure::step_rock_mechanics(wf);
            }
            CHECK_MSG(wf.Rho.spans[0].shoring_support_mm < sh_before,
                      "Ordinary unshielded fire must burn away timber shoring (AP4-A4)");
            CHECK_MSG(wf.Rho.spans[0].collapsed,
                      "Burning timber shoring must drive marginal span to Hoek-Brown collapse");
            const auto it_ed = wf.Dcal.sdf_edits.find(wf.Rho.spans[0].chunk);
            bool has_carve = false, has_talus = false;
            if (it_ed != wf.Dcal.sdf_edits.end()) {
                for (const auto& ed : it_ed->second) {
                    if (ed.kind == geometry::SdfEditKind::CarveSphere) has_carve = true;
                    if (ed.kind == geometry::SdfEditKind::DepositTalus) has_talus = true;
                }
            }
            CHECK_MSG(has_carve && has_talus,
                      "Hoek-Brown collapse must emit paired CarveSphere + DepositTalus into Dcal (AP4-B5)");
        }

        // H. Aquifer flood trigger & virtual-pipe momentum surge conservation (AP4-A1, AP4-B4)
        {
            const auto rules_s = *config::resolve_rule_stack("determinism_reference", seed);
            world::World ws = world::World::create(seed, rules_s);
            simulation::run_world_genesis(ws, 100u);
            const std::int64_t total_w0 = simulation::total_hydro_water_mL(ws);
            const bool trig = simulation::trigger_aquifer_flood(ws, 0u, ChunkCoord3D{0, 0, 0}, 3'000'000LL, 0u);
            CHECK(trig && ws.Hcal.surge_grids.count(ChunkCoord3D{0, 0, 0}) == 1u);
            for (int t = 0; t < 20; ++t)
                simulation::step_flash_flood_grids(ws, 6'000);
            CHECK_MSG(simulation::total_hydro_water_mL(ws) == total_w0,
                      "Aquifer flash-flood surge must conserve world water to exact 1 mL");
            const auto& sg = ws.Hcal.surge_grids.at(ChunkCoord3D{0, 0, 0});
            std::int64_t spread_cells = 0;
            for (std::int64_t m : sg.water_mL) {
                if (m > 0) ++spread_cells;
            }
            CHECK_MSG(spread_cells >= 25, "Virtual-pipe surge wave must propagate outward across cells; spread_cells=" +
                                              std::to_string(spread_cells));
        }
    }

    // 4.11 Commit F Appendix 3 Conformance Suite (AP3-E1..E9, AP3-A1/A3..A6/A9, AP3-B1..B5/B7..B9, AP3-C1..C4)
    {
        // A. AP3-E1 & AP3-B4: Assert EVERY field of ALL 12 RockUnits against SPECIFICATION.md §5.2
        {
            struct ExpectedRock {
                std::uint8_t id;
                const char* logical_id;
                std::int32_t density, sigma_ci, gsi;
                std::int64_t mohs_q16;
                std::uint16_t porosity, solubility;
                bool is_intr, piezo, karst, strat, fossil, sed, mag, lava, comb, h2;
            };
            static constexpr std::array<ExpectedRock, 12> kExpected = {{
                {1, "rock.granite", 2700, 140, 78, 425984, 655, 150, true, true, false, false, false, false, false,
                 false, false, false},
                {2, "rock.limestone", 2600, 55, 68, 196608, 5243, 42000, false, false, true, true, true, false, false,
                 false, false, false},
                {3, "rock.shale", 2400, 28, 42, 196608, 8500, 800, false, false, false, false, false, false, false,
                 false, false, false},
                {4, "rock.sandstone", 2320, 48, 64, 262144, 16500, 1400, false, false, false, false, false, true, false,
                 false, false, false},
                {5, "rock.organic_mudstone", 2150, 20, 38, 131072, 12000, 400, false, false, false, true, false, false,
                 false, false, false, false},
                {6, "rock.hydrothermal_skarn", 2950, 110, 72, 360448, 7500, 2200, false, false, false, false, false,
                 false, true, false, false, false},
                {7, "rock.basalt", 2900, 130, 74, 393216, 3200, 300, false, false, false, false, false, false, false,
                 true, false, false},
                {8, "rock.dolostone", 2840, 75, 70, 245760, 6200, 26000, false, false, true, true, false, false, false,
                 false, false, false},
                {9, "rock.evaporite_gypsum", 2300, 18, 50, 131072, 4000, 62000, false, false, true, false, false, false,
                 false, false, false, false},
                {10, "rock.anthracite_coal", 1550, 16, 36, 147456, 9500, 200, false, false, false, false, false, false,
                 false, false, true, false},
                {11, "rock.marble_schist", 2750, 95, 75, 262144, 1400, 18000, false, false, true, false, false, false,
                 false, false, false, false},
                {12, "rock.peridotite_serpentinite", 3100, 115, 62, 327680, 2800, 500, false, false, false, false,
                 false, false, true, false, false, true},
            }};
            for (const auto& e : kExpected) {
                const auto& r = generation::geology::rock_unit_by_id(e.id);
                CHECK(r.id == e.id && r.logical_id == e.logical_id);
                CHECK(r.density_kg_m3 == e.density && r.mohs_q16 == e.mohs_q16 && r.sigma_ci_mpa == e.sigma_ci &&
                      r.base_gsi == e.gsi);
                CHECK(r.porosity_u16 == e.porosity && r.solubility_u16 == e.solubility);
                CHECK(r.is_intrusion == e.is_intr && r.piezo_quartz == e.piezo && r.soluble_for_karst == e.karst &&
                      r.stratiform_host == e.strat && r.fossil_bearing == e.fossil && r.sediment_host == e.sed &&
                      r.magnetic_suscept == e.mag && r.lava_tube_host == e.lava && r.combustible_seam == e.comb &&
                      r.h2_serpentinizing == e.h2);
            }
        }

        // B. AP3-E2: Exact DepthRegime boundary tests
        {
            using DR = generation::geology::DepthRegime;
            CHECK(generation::geology::depth_regime_from_y_mm(+200'000LL) == DR::EpikarstVadose);
            CHECK(generation::geology::depth_regime_from_y_mm(-180'000LL) == DR::EpikarstVadose);
            CHECK(generation::geology::depth_regime_from_y_mm(-180'001LL) == DR::EpiphreaticKarstCoal);
            CHECK(generation::geology::depth_regime_from_y_mm(-650'000LL) == DR::EpiphreaticKarstCoal);
            CHECK(generation::geology::depth_regime_from_y_mm(-650'001LL) == DR::DeepPhreaticHypogene);
            CHECK(generation::geology::depth_regime_from_y_mm(-1'800'000LL) == DR::DeepPhreaticHypogene);
            CHECK(generation::geology::depth_regime_from_y_mm(-1'800'001LL) == DR::MesothermalSkarn);
            CHECK(generation::geology::depth_regime_from_y_mm(-4'000'000LL) == DR::MesothermalSkarn);
            CHECK(generation::geology::depth_regime_from_y_mm(-4'000'001LL) == DR::CratonicRadiolytic);
            CHECK(generation::geology::depth_regime_from_y_mm(-7'500'000LL) == DR::CratonicRadiolytic);
            CHECK(generation::geology::depth_regime_from_y_mm(-7'500'001LL) == DR::AbyssalUltramafic);
        }

        // C. AP3-B1: Dipping faults exist across ALL 6 depth regimes & are continuous across fault-tile boundaries
        {
            static constexpr std::array<Vec3Mm, 6> kRegimeFaultPts = {
                Vec3Mm{-2'975'000LL, -50'000LL, -1'000'000LL},  Vec3Mm{-2'975'000LL, -400'000LL, -1'500'000LL},
                Vec3Mm{-3'000'000LL, -1'200'000LL, -850'000LL}, Vec3Mm{-3'000'000LL, -2'800'000LL, -750'000LL},
                Vec3Mm{-3'000'000LL, -5'500'000LL, -250'000LL}, Vec3Mm{-3'000'000LL, -8'500'000LL, 100'000LL},
            };
            for (std::size_t ri = 0; ri < kRegimeFaultPts.size(); ++ri) {
                const auto wp = *offset_world_position(WorldPosition{}, kRegimeFaultPts[ri]);
                const auto f = generation::geology::sample_fault(gctx, wp);
                CHECK_MSG(f.present && f.in_damage_zone,
                          "Dipping fault damage zone missing at pinned point in depth regime " + std::to_string(ri));
            }
            // Continuity across fault tile boundary x = 2,097,152 mm at pinned z = -3,000,000 mm (AP3-B1)
            constexpr std::int64_t kSeamZMm = -3'000'000LL;
            const auto wp_l = *offset_world_position(WorldPosition{}, Vec3Mm{2'097'151LL, -1'200'000LL, kSeamZMm});
            const auto wp_r = *offset_world_position(WorldPosition{}, Vec3Mm{2'097'153LL, -1'200'000LL, kSeamZMm});
            const auto fl = generation::geology::sample_fault(gctx, wp_l);
            const auto fr = generation::geology::sample_fault(gctx, wp_r);
            CHECK_MSG(fl.present && fr.present && fl.dist_to_fault_mm < 500'000LL &&
                          std::llabs(fl.dist_to_fault_mm - fr.dist_to_fault_mm) <= 4LL,
                      "Fault continuity failed at pinned tile boundary z=-3,000,000 mm! dl=" +
                          std::to_string(fl.dist_to_fault_mm) + " dr=" + std::to_string(fr.dist_to_fault_mm));
        }

        // D. AP3-A3 (25 km Macro Batholith Aureole), AP3-B2 (y_prov + dip unfaulting), AP3-B3 (exact r^-3 dipole)
        {
            constexpr MacroCoord kBatholithMacro{0, 0, 0};
            Vec3Mm b_center{};
            std::int64_t b_rad = 0;
            const bool has_batholith =
                generation::geology::sample_macro_batholith(gctx, kBatholithMacro, &b_center, &b_rad);
            CHECK_MSG(has_batholith, "Expected macro batholith core at pinned MacroCoord{0, 0, 0}");
            if (has_batholith) {
                const std::int64_t core_global_y =
                    (b_center.y > kMacroExtentMm / 2) ? (b_center.y - kMacroExtentMm) : b_center.y;
                WorldPosition base{};
                base.macro = kBatholithMacro;
                const auto wp_in =
                    *offset_world_position(base, Vec3Mm{b_center.x + b_rad + 20'000'000LL, core_global_y, b_center.z});
                const auto wp_out =
                    *offset_world_position(base, Vec3Mm{b_center.x + b_rad + 26'000'000LL, core_global_y, b_center.z});
                const auto intr_in = generation::geology::sample_intrusion(gctx, wp_in);
                const auto intr_out = generation::geology::sample_intrusion(gctx, wp_out);
                CHECK_MSG(intr_in.in_contact_aureole && intr_in.in_batholith_aureole,
                          "Expected batholith aureole at +20 km from core");
                CHECK_MSG(!intr_out.in_batholith_aureole, "Expected outside batholith aureole at +26 km from core");
            }

            // Province datum y_prov varies across provinces (AP3-B2)
            std::int64_t prov_min_y = 1'000'000'000LL, prov_max_y = -1'000'000'000LL;
            for (std::int64_t px = 0; px < 6; ++px) {
                WorldPosition base_p{};
                base_p.macro = MacroCoord{px, 0, 0};
                base_p.cell = CellCoord{8192, 0, 8192};
                const auto wp_p = *offset_world_position(base_p, Vec3Mm{0, -200'000LL, 0});
                const auto ps = generation::geology::sample_province(gctx, wp_p);
                prov_min_y = std::min(prov_min_y, ps.datum_y_mm);
                prov_max_y = std::max(prov_max_y, ps.datum_y_mm);
            }
            CHECK_MSG(prov_max_y > prov_min_y, "Province stratigraphic datum y_prov did not vary across provinces");

            // Exact r^-3 dipole falloff: deflection at 2r is exactly 1/8 of deflection at r (AP3-B3)
            const std::int64_t b_r =
                generation::geology::eval_magnetic_dipole_mdeg(Vec3Mm{50'000, 0, 0}, Vec3Mm{0, 0, 0}, 8'000'000'000LL);
            const std::int64_t b_2r =
                generation::geology::eval_magnetic_dipole_mdeg(Vec3Mm{100'000, 0, 0}, Vec3Mm{0, 0, 0}, 8'000'000'000LL);
            CHECK_MSG(b_r > 0 && b_2r > 0 && std::llabs(b_r - 8LL * b_2r) <= 8LL,
                      "Magnetic dipole failed exact r^-3 (1/8) falloff! b(r)=" + std::to_string(b_r) +
                          " b(2r)=" + std::to_string(b_2r));
        }

        // E. AP3-E3, AP3-A9, AP3-B8, AP3-B9: All 6 OreModels, preconditions, exact assemblages, macro-coord scope &
        // coal stratigraphy
        {
            using OM = generation::geology::OreModel;
            using DR = generation::geology::DepthRegime;
            std::array<bool, 7> seen_model{};
            // Construct exact geological contexts verifying all 6 models & preconditions
            generation::geology::IntrusionSample intr_aureole{};
            intr_aureole.in_contact_aureole = true;
            generation::geology::FaultRecord fault_dmg{};
            fault_dmg.present = true;
            fault_dmg.in_damage_zone = true;
            fault_dmg.dist_to_fault_mm = 200;
            fault_dmg.damage_half_width_mm = 1500;
            fault_dmg.aperture_mm = 250;
            fault_dmg.fracture_accepted = true;
            generation::geology::FaultRecord no_fault{};
            generation::geology::IntrusionSample no_intr{};

            for (int k = 0; k < 200; ++k) {
                const auto wp_k =
                    *offset_world_position(WorldPosition{}, Vec3Mm{k * 20'000LL, -384'000LL, k * 17'000LL});
                const auto wp_non_syn =
                    *offset_world_position(WorldPosition{}, Vec3Mm{k * 20'000LL, -408'000LL, k * 17'000LL});
                auto check_ore = [&](const generation::geology::OreSample& o, OM expect_m, const char* expect_assem,
                                     std::int32_t min_ppm, std::int32_t max_ppm) {
                    if (!o.present) return;
                    CHECK(o.model == expect_m);
                    CHECK(o.assemblage == expect_assem);
                    CHECK(o.grade_ppm >= min_ppm && o.grade_ppm <= max_ppm);
                    seen_model[static_cast<std::size_t>(o.model)] = true;
                };
                check_ore(generation::geology::dispatch_ore(gctx, wp_k, DR::EpiphreaticKarstCoal,
                                                            generation::geology::rock_unit_by_id(10), no_intr,
                                                            no_fault),
                          OM::CoalSeamMeasure, "Anthracite + Adsorbed CH4", 100'000, 650'000);
                check_ore(generation::geology::dispatch_ore(gctx, wp_k, DR::MesothermalSkarn,
                                                            generation::geology::rock_unit_by_id(6), intr_aureole,
                                                            no_fault),
                          OM::ContactSkarn, "Cu-W-Magnetite", 2'500, 24'000);
                check_ore(generation::geology::dispatch_ore(gctx, wp_k, DR::MesothermalSkarn,
                                                            generation::geology::rock_unit_by_id(1), no_intr,
                                                            fault_dmg),
                          OM::HydrothermalVein, "Au-Ag-Quartz-Chalcopyrite", 1'200, 18'000);
                check_ore(generation::geology::dispatch_ore(gctx, wp_k, DR::DeepPhreaticHypogene,
                                                            generation::geology::rock_unit_by_id(5), no_intr, no_fault),
                          OM::BeddedSulfide, "Pyrite-Sphalerite-Galena", 3'000, 16'000);
                check_ore(generation::geology::dispatch_ore(gctx, wp_non_syn, DR::DeepPhreaticHypogene,
                                                            generation::geology::rock_unit_by_id(2), no_intr, no_fault),
                          OM::KarstPrecipitate, "Fluorite-Barite-Amethyst", 1'500, 12'000);
                check_ore(generation::geology::dispatch_ore(gctx, wp_k, DR::EpikarstVadose,
                                                            generation::geology::rock_unit_by_id(4), no_intr, no_fault,
                                                            true),
                          OM::PlacerHeavy, "Cassiterite-NativeGold", 800, 6'500);
            }
            for (std::size_t m = 1; m <= 6; ++m) {
                CHECK_MSG(seen_model[m], "OreModel " + std::to_string(m) + " never fired in precondition scan");
            }

            // AP3-B9: Macro coordinate changes ore hash (does not repeat identically across macros)
            bool macro_ore_differs = false;
            WorldPosition wp_m0{};
            wp_m0.macro = MacroCoord{0, 0, 0};
            const auto o_m0 = generation::geology::dispatch_ore(
                gctx, wp_m0, DR::EpiphreaticKarstCoal, generation::geology::rock_unit_by_id(10), no_intr, no_fault);
            for (std::int64_t mx = 1; mx <= 8; ++mx) {
                WorldPosition wp_mx = wp_m0;
                wp_mx.macro.x = mx;
                const auto o_mx = generation::geology::dispatch_ore(
                    gctx, wp_mx, DR::EpiphreaticKarstCoal, generation::geology::rock_unit_by_id(10), no_intr, no_fault);
                if (o_mx.grade_ppm != o_m0.grade_ppm) {
                    macro_ore_differs = true;
                    break;
                }
            }
            CHECK_MSG(macro_ore_differs, "Ore dispatch repeated identically across MacroCoord boundaries (AP3-B9)");

            // AP3-B8: Coal seams in EvaporiteCoalRift always sit strictly between Shale (3) and Sandstone (4)
            generation::geology::ProvinceSample coal_prov{};
            coal_prov.lithology = generation::geology::LithologyClass::EvaporiteCoalRift;
            int coal_beds_checked = 0;
            for (std::int64_t bed_y = 0; bed_y < 12; ++bed_y) {
                const auto wp_c = *offset_world_position(WorldPosition{}, Vec3Mm{0, -300'000LL + bed_y * 24'000LL, 0});
                const std::uint8_t cur = generation::geology::sample_stratum(gctx, wp_c, coal_prov, no_intr, no_fault);
                if (cur == 10u) {
                    const auto wp_up = *offset_world_position(wp_c, Vec3Mm{0, +24'000LL, 0});
                    const auto wp_dn = *offset_world_position(wp_c, Vec3Mm{0, -24'000LL, 0});
                    const std::uint8_t up =
                        generation::geology::sample_stratum(gctx, wp_up, coal_prov, no_intr, no_fault);
                    const std::uint8_t dn =
                        generation::geology::sample_stratum(gctx, wp_dn, coal_prov, no_intr, no_fault);
                    CHECK_MSG((up == 3u && dn == 4u) || (up == 4u && dn == 3u),
                              "Coal seam not bounded by shale (3) and sandstone (4): up=" + std::to_string(up) +
                                  " dn=" + std::to_string(dn));
                    ++coal_beds_checked;
                }
            }
            CHECK(coal_beds_checked >= 1);
        }

        // F. AP3-E4 & AP3-B7: All 8 CaveProcesses, exact +-4m / -12m thresholds & non-soluble intact guard
        {
            using CP = generation::speleogenesis::CaveProcess;
            const std::int64_t wt = generation::speleogenesis::sample_water_table_y_mm(gctx, WorldPosition{});
            auto mk_geo = [](std::uint8_t rid, std::int32_t gsi, bool h2s, bool fault_dmg) {
                generation::geology::GeologySample g{};
                g.rock_id = rid;
                g.effective_gsi = gsi;
                g.h2s_upwelling = h2s;
                g.fault.present = fault_dmg;
                g.fault.in_damage_zone = fault_dmg;
                return g;
            };
            const auto wp_wt_p4001 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt + 4'001LL, 0});
            const auto wp_wt_p4000 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt + 4'000LL, 0});
            const auto wp_wt_m4000 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt - 4'000LL, 0});
            const auto wp_wt_m4001 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt - 4'001LL, 0});
            const auto wp_wt_m12000 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt - 12'000LL, 0});
            const auto wp_wt_m12001 = *offset_world_position(WorldPosition{}, Vec3Mm{0, wt - 12'001LL, 0});

            const auto lime = mk_geo(2, 68, false, false);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, lime).process == CP::VadoseKarst);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_p4000, lime).process == CP::EpiphreaticKeyhole);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_m4000, lime).process == CP::EpiphreaticKeyhole);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_m4001, lime).process == CP::PhreaticConduit);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_m12000, lime).process == CP::PhreaticConduit);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_m12001, lime).process == CP::PhreaticConduit);

            const auto hypo = generation::speleogenesis::sample_cave(gctx, wp_wt_m12001, mk_geo(2, 68, true, false));
            CHECK(hypo.process == CP::HypogeneSulfuric && hypo.profile == geometry::PassageProfile::MegaChamber &&
                  hypo.is_megachamber);
            auto g_geode = mk_geo(9, 50, false, false);
            g_geode.intrusion.thermal_plume_mK = 5'000;
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, g_geode).process == CP::EvaporiteGeode);
            CHECK(generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, mk_geo(7, 74, false, false)).process ==
                  CP::LavaTube);
            // §6.1 strict precedence (2.5): soluble karst (Limestone, id=2) beats TalusCollapse even when GSI < 45;
            // non-soluble weak rock (Shale, id=4) forms TalusCollapse (which beats TectonicFissure);
            // non-soluble intact faulted rock (Granite, id=1) forms TectonicFissure!
            const auto lime_weak =
                generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, mk_geo(2, 38, false, true));
            CHECK_MSG(lime_weak.process == CP::VadoseKarst,
                      "2.5: soluble karst must take precedence over TalusCollapse & TectonicFissure per §6.1");
            const auto talus = generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, mk_geo(4, 38, false, true));
            CHECK(talus.process == CP::TalusCollapse && talus.profile == geometry::PassageProfile::AngularFracture);
            const auto fiss = generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, mk_geo(1, 78, false, true));
            CHECK(fiss.process == CP::TectonicFissure && fiss.causal_cave_present);
            // Intact un-faulted non-soluble granite must NOT falsely assert a causal cave (AP3-B7)
            const auto intact = generation::speleogenesis::sample_cave(gctx, wp_wt_p4001, mk_geo(1, 78, false, false));
            CHECK(!intact.causal_cave_present);
        }

        // G. AP3-C4, AP3-D4, AP3-E5: CaveSkeleton B-splines + PitchShaft/MegaChamber SdfGraph + Zero-Floating
        // Speleothems
        {
            generation::speleogenesis::CaveSample cs_v{};
            cs_v.process = generation::speleogenesis::CaveProcess::VadoseKarst;
            cs_v.profile = geometry::PassageProfile::Canyon;
            const auto skel = generation::speleogenesis::generate_cave_skeleton(wk, ChunkCoord3D{2, -1, 3}, cs_v);
            CHECK(skel.nodes.size() >= 12u && skel.nodes.size() <= 36u && !skel.edges.empty());
            bool has_4pt_bspline = false, has_pitch_shaft = false;
            for (const auto& e : skel.edges) {
                if (e.control_points.size() == 4u) has_4pt_bspline = true;
                if (e.profile == geometry::PassageProfile::PitchShaft) has_pitch_shaft = true;
            }
            CHECK(has_4pt_bspline && has_pitch_shaft);

            // Verify MegaChamber and PitchShaft SdfGraph profiles carve open void
            geometry::SdfGraph g8;
            const std::array<Vec3Mm, 2> mc_pts = {Vec3Mm{10'000, 14'000, 16'000}, Vec3Mm{22'000, 14'000, 16'000}};
            const std::array<std::int32_t, 2> mc_r = {4'000, 4'000};
            const auto mc_n = g8.add_sweep(mc_pts, mc_r, geometry::PassageProfile::MegaChamber, false, 0LL);
            CHECK(g8.evaluate_mm(mc_n, Vec3Mm{16'000, 14'000, 16'000}) > 1'000LL);
            const std::array<Vec3Mm, 2> ps_pts = {Vec3Mm{16'000, 22'000, 16'000}, Vec3Mm{16'000, 6'000, 16'000}};
            const std::array<std::int32_t, 2> ps_r = {2'400, 2'400};
            const auto ps_n = g8.add_sweep(ps_pts, ps_r, geometry::PassageProfile::PitchShaft, false, 0LL);
            CHECK(g8.evaluate_mm(ps_n, Vec3Mm{16'000, 14'000, 16'000}) > 1'000LL);

            // AP3-E5: Zero floating geometry for generate_speleothems across 6 seeds on a real cavern box SDF
            auto cavern_sdf = [](Vec3Mm p) -> std::int64_t {
                // Hollow cavern interior: x,z in [4000, 28000], y in [8000, 22000]; solid < 0, void > 0
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            int total_speleo = 0;
            std::array<bool, 8> seen_speleo_cls{};
            for (int si = 0; si < 6; ++si) {
                const auto swk = derive_world_key(seed128_from_u64(9000ull + static_cast<std::uint64_t>(si), 42ull));
                generation::speleogenesis::CaveSample csi = cs_v;
                if (si == 5) csi.process = generation::speleogenesis::CaveProcess::EvaporiteGeode;
                const auto specs = generation::speleogenesis::generate_speleothems(swk, ChunkCoord3D{si, -1, 0},
                                                                                   Vec3Mm{0, 0, 0}, csi, cavern_sdf);
                for (const auto& sp : specs) {
                    ++total_speleo;
                    seen_speleo_cls[static_cast<std::size_t>(sp.kind)] = true;
                    // AP3-E5: Verify anchor directly against analytic box walls [4000,28000]x[8000,22000]x[4000,28000]
                    // (not merely re-probing the same lambda) so floating interior anchors cannot pass!
                    const bool on_x_wall = (sp.anchor_mm.x <= 4'250LL || sp.anchor_mm.x >= 27'750LL);
                    const bool on_y_surf = (sp.anchor_mm.y <= 8'250LL || sp.anchor_mm.y >= 21'750LL);
                    const bool on_z_wall = (sp.anchor_mm.z <= 4'250LL || sp.anchor_mm.z >= 27'750LL);
                    CHECK_MSG(on_x_wall || on_y_surf || on_z_wall,
                              "AP3-E5: speleothem anchor floats inside open box interior! pos=(" +
                                  std::to_string(sp.anchor_mm.x) + "," + std::to_string(sp.anchor_mm.y) + "," +
                                  std::to_string(sp.anchor_mm.z) + ")");
                    if (sp.kind == generation::speleogenesis::SpeleothemClass::Stalactite ||
                        sp.kind == generation::speleogenesis::SpeleothemClass::CeilingDrapery) {
                        CHECK_MSG(sp.anchor_mm.y >= 21'750LL && sp.root_burial_mm > 0,
                                  "AP3-E5: ceiling speleothem must anchor at analytic ceiling y>=21750 mm");
                    } else if (sp.kind == generation::speleogenesis::SpeleothemClass::Stalagmite) {
                        CHECK_MSG(sp.anchor_mm.y <= 8'250LL && sp.root_burial_mm < 0,
                                  "AP3-E5: stalagmite must anchor at analytic floor y<=8250 mm");
                    }
                    const std::int64_t d_anc = cavern_sdf(sp.anchor_mm);
                    CHECK_MSG(d_anc <= 250LL, "Floating speleothem anchor! d=" + std::to_string(d_anc));
                    if (sp.kind == generation::speleogenesis::SpeleothemClass::Helictite &&
                        std::llabs(sp.surface_normal_q16.y) < 32'768LL) {
                        CHECK(on_x_wall || on_z_wall);
                        CHECK(sp.root_burial_mm == 250);
                        CHECK(cavern_sdf(sp.anchor_mm) < 0);
                    } else if (sp.root_burial_mm > 0) {
                        // Ceiling overburden must be solid at +900 mm and at root burial depth
                        CHECK(sp.anchor_mm.y + 900LL > 22'000LL);
                        CHECK(sp.anchor_mm.y + sp.root_burial_mm > 22'000LL);
                    } else if (sp.root_burial_mm < 0) {
                        CHECK(sp.anchor_mm.y + sp.root_burial_mm < 8'000LL);
                    }
                }
            }
            CHECK(total_speleo >= 30);
            CHECK(seen_speleo_cls[static_cast<std::size_t>(
                generation::speleogenesis::SpeleothemClass::SeleniteMegacrystal)]);
        }

        // H. AP3-A4, AP3-A5, AP3-B5, AP3-E6: Dungeon extents, BSP face adjacency, dominator tree, no key in secret
        // vault
        {
            // Direct dominator tree test on branching diamond graph: 0->1, 0->2, 1->3, 2->3, 3->4
            std::vector<generation::constructed::DungeonEdge> diamond = {
                {0, 1, false, 0, false, false}, {0, 2, false, 0, false, false}, {1, 3, false, 0, false, false},
                {2, 3, false, 0, false, false}, {3, 4, false, 0, false, false},
            };
            const auto idom = generation::constructed::compute_dominator_tree(5u, 0u, diamond);
            CHECK(idom.size() == 5u && idom[0] == 0 && idom[1] == 0 && idom[2] == 0 && idom[3] == 0 && idom[4] == 3);

            // Multi-seed dungeon invariants
            for (int ds = 0; ds < 8; ++ds) {
                const auto dwk = derive_world_key(seed128_from_u64(5000ull + static_cast<std::uint64_t>(ds), 777ull));
                const auto dp = generation::constructed::generate_dungeon(dwk, ChunkCoord3D{ds, -1, ds},
                                                                          AabbMm{{0, 0, 0}, {32'768, 32'768, 32'768}});
                CHECK(dp.rooms.size() >= 8u && dp.rooms.size() <= 28u);
                int n_entry = 0, n_sanctum = 0, n_vault = 0;
                for (const auto& rm : dp.rooms) {
                    const std::int64_t dx = rm.bounds.max.x - rm.bounds.min.x;
                    const std::int64_t dy = rm.bounds.max.y - rm.bounds.min.y;
                    const std::int64_t dz = rm.bounds.max.z - rm.bounds.min.z;
                    CHECK_MSG(dx >= 6'000LL && dy >= 4'200LL && dz >= 6'000LL,
                              "Dungeon room smaller than 6.0x4.2x6.0 m minimum!");
                    if (rm.role == generation::constructed::DungeonRoomRole::EntryVestibule) ++n_entry;
                    if (rm.role == generation::constructed::DungeonRoomRole::SanctumAltar) ++n_sanctum;
                    if (rm.role == generation::constructed::DungeonRoomRole::SecretHollowVault) {
                        ++n_vault;
                        CHECK(rm.secret_wall_thickness_mm == 850);
                    }
                }
                CHECK(n_entry == 1 && n_sanctum == 1 && n_vault == 1);
                // Every mandatory key must NOT be placed inside SecretHollowVault
                for (const auto& lp : dp.lock_plan.placements) {
                    CHECK(lp.placed_in_room != dp.secret_vault_room);
                }
                CHECK(dp.verified_no_softlock && generation::constructed::verify_no_softlock_states(dp));
            }
        }

        // I. AP3-A6, AP3-C1, AP3-E7: Mine independent J verification from geology/hydrology + abandonment coverage
        {
            const ChunkCoord3D mine_chunk{1, -4, 2};
            const WorldPosition mine_center = *offset_world_position(WorldPosition{}, Vec3Mm{32'768, -140'000, 65'536});
            const auto mp =
                generation::constructed::plan_historical_mine_v3(gctx, mine_chunk, mine_center, 1u, 32'768u);
            CHECK(mp.base.blocks.size() == 18u && mp.estimated_blocks.size() == 18u);
            // Independently recompute each block's geology, Philox seam_dy/noise & J terms (AP3-E7)
            const auto base_prov = generation::geology::sample_province(gctx, mine_center);
            const auto base_intr = generation::geology::sample_intrusion(gctx, mine_center);
            const auto base_fault = generation::geology::sample_fault(gctx, mine_center);
            std::array<std::uint8_t, 24> mscope{};
            encode_i64_le(mscope.data() + 0, mine_chunk.x);
            encode_i64_le(mscope.data() + 8, mine_chunk.y);
            encode_i64_le(mscope.data() + 16, mine_chunk.z);
            auto mst = derive_philox_stream(gctx.world_key, "ISLWE/MINE/HISTORY", mscope, 0u);
            std::size_t bidx = 0u;
            for (int by = 0; by < 2; ++by) {
                for (int bz = 0; bz < 3; ++bz) {
                    for (int bx = 0; bx < 3; ++bx, ++bidx) {
                        const auto mw = philox4x32_10(mst.counter, mst.key);
                        increment_philox_counter(mst.counter);
                        const std::int64_t seam_dy = static_cast<std::int64_t>(mw[2] % 1'101u) - 550LL;
                        const auto& eb = mp.estimated_blocks[bidx];
                        const Vec3Mm off{static_cast<std::int64_t>((bx - 1) * 9'000),
                                         static_cast<std::int64_t>(-by * 8'000 - 4'000) + seam_dy,
                                         static_cast<std::int64_t>((bz - 1) * 9'000)};
                        const WorldPosition sp_pos = *offset_world_position(mine_center, off);
                        const auto gs = generation::geology::sample_geology_with_macro(gctx, sp_pos, base_prov,
                                                                                       base_intr, base_fault, false);
                        const auto& rk = generation::geology::rock_unit_by_id(gs.rock_id);
                        const auto cs = generation::speleogenesis::sample_cave(gctx, sp_pos, gs);
                        const auto hs = generation::hydrology::sample_hydrology(gctx, sp_pos, gs, cs);
                        const std::int32_t exp_true_grade = gs.ore.present ? gs.ore.grade_ppm : 0;
                        const std::int32_t exp_noise = static_cast<std::int32_t>(mw[0] % 3'001u) - 1'500;
                        const std::int32_t exp_est_grade = std::max<std::int32_t>(0, exp_true_grade + exp_noise);
                        const std::int64_t exp_val = static_cast<std::int64_t>(eb.refined_grade_ppm) * 4LL;
                        const std::int64_t exp_exc = (rk.mohs_q16 * 1200LL) >> 16;
                        const std::int64_t lift_m =
                            std::max<std::int64_t>(4LL, (24'000LL - (18'000LL + off.y)) / 1000LL);
                        const std::int64_t hdist_m =
                            std::max<std::int64_t>(2LL, (std::abs(off.x) + std::abs(off.z)) / 1000LL);
                        const std::int64_t exp_hoist = lift_m * 110LL + hdist_m * 45LL;
                        const std::int64_t exp_shore = std::max<std::int64_t>(
                            200LL,
                            (4LL + hdist_m / 6LL) * std::max<std::int64_t>(50LL, (90 - gs.effective_gsi) * 18LL));
                        const std::int64_t exp_drain =
                            (hs.has_standing_water ? 500LL : 0LL) + (hs.has_river_channel ? 650LL : 0LL) +
                            (hs.is_phreatic_siphon ? 1600LL : 0LL) + (gs.ore.amd_reactive ? 1400LL : 200LL) +
                            (gs.permeability_u16 / 16);
                        const std::int64_t exp_j = exp_val - exp_exc - exp_hoist - exp_shore - exp_drain;
                        CHECK(eb.estimated_grade_ppm == exp_est_grade && eb.true_grade_ppm == exp_true_grade);
                        CHECK(eb.block.mineral_value == exp_val && eb.block.excavate_cost == exp_exc &&
                              eb.block.hoist_cost == exp_hoist && eb.block.shoring_cost == exp_shore &&
                              eb.block.drainage_cost == exp_drain && eb.block.net_profit_j == exp_j &&
                              eb.block.mined == (exp_j > 0LL));
                    }
                }
            }
            // Fixed-coordinate abandonment coverage (AP3-E7, PR #50): ore_depletion + hazard-driven abandonment
            constexpr ChunkCoord3D kDepletedMineChunk{0, 0, 0};
            constexpr ChunkCoord3D kHazardMineChunk{0, -1, -1};
            const auto wp_depleted = *offset_world_position(WorldPosition{}, Vec3Mm{kDepletedMineChunk.x * 32'768LL,
                                                                                    kDepletedMineChunk.y * 32'768LL,
                                                                                    kDepletedMineChunk.z * 32'768LL});
            const auto wp_hazard = *offset_world_position(
                WorldPosition{},
                Vec3Mm{kHazardMineChunk.x * 32'768LL, kHazardMineChunk.y * 32'768LL, kHazardMineChunk.z * 32'768LL});
            const auto mp_depleted =
                generation::constructed::plan_historical_mine_v3(gctx, kDepletedMineChunk, wp_depleted, 1u, 32'768u);
            const auto mp_hazard =
                generation::constructed::plan_historical_mine_v3(gctx, kHazardMineChunk, wp_hazard, 1u, 32'768u);
            CHECK_MSG(mp_depleted.base.abandoned && mp_depleted.base.abandonment_reason == "ore_depletion" &&
                          mp_depleted.base.has_abandoned_remains,
                      "AP3-E7: pinned depleted mine chunk must abandon due to ore_depletion");
            CHECK_MSG(mp_hazard.base.abandoned && mp_hazard.base.has_abandoned_remains &&
                          (mp_hazard.base.abandonment_reason == "unpumpable_aquifer_breach" ||
                           mp_hazard.base.abandonment_reason == "firedamp_blast" ||
                           mp_hazard.base.abandonment_reason == "haulage_collapse"),
                      "AP3-E7: pinned hazard mine chunk must abandon due to geological/hydrological hazard");
        }

        // J. AP3-C2, AP3-C3, AP3-E8, AP3-E9: Settlement disjoint districts, perpendicular bridge check, siphon seed
        // invariance, portal symmetry & open rates
        {
            world::SpatialAnchorChannel sa1{}, sa2{};
            const auto wk_a = derive_world_key(seed128_from_u64(1111ull, 2222ull));
            const auto wk_b = derive_world_key(seed128_from_u64(3333ull, 4444ull));
            const auto wid_a = derive_stable_id(wk_a, "ISLWE/WORLD", {}, 0u);
            const auto wid_b = derive_stable_id(wk_b, "ISLWE/WORLD", {}, 0u);
            const auto sp1 = generation::constructed::grow_settlement_epochs(wk_a, wid_a, ChunkCoord3D{2, 0, 1},
                                                                             Vec3Mm{0, 0, 0}, world::CultureId::Delver,
                                                                             sa1, 8u, true, 4'200, Vec3Mm{65536, 0, 0});
            const auto sp2 = generation::constructed::grow_settlement_epochs(
                wk_b, wid_b, ChunkCoord3D{2, 0, 1}, Vec3Mm{0, 0, 0}, world::CultureId::Deepfolk, sa2, 8u, false, 0,
                Vec3Mm{65536, 0, 0});
            CHECK(sp1.districts.size() == 8u && sp2.districts.size() == 8u);
            CHECK(sp1.hydraulics.has_arched_bridge && sp1.hydraulics.bridge_perpendicular_to_river &&
                  sp1.hydraulics.has_inverted_u_siphon && sp1.hydraulics.has_sluice_gate &&
                  sp1.hydraulics.has_undershot_waterwheel);
            CHECK(!sp2.hydraulics.has_arched_bridge && !sp2.hydraulics.has_inverted_u_siphon &&
                  !sp2.hydraulics.has_sluice_gate && !sp2.hydraulics.has_undershot_waterwheel);
            // Wet settlement realizes all 8 CityDistrictKinds and all districts remain pairwise disjoint
            std::array<bool, 8> seen_pk{};
            bool pos_differs = false;
            for (std::size_t i = 0; i < sp1.districts.size(); ++i) {
                seen_pk[static_cast<std::size_t>(sp1.districts[i].kind)] = true;
                if (sp1.districts[i].bounds.min.x != sp2.districts[i].bounds.min.x ||
                    sp1.districts[i].bounds.min.z != sp2.districts[i].bounds.min.z) {
                    pos_differs = true;
                }
                for (std::size_t j = i + 1; j < sp1.districts.size(); ++j) {
                    CHECK_MSG(!sp1.districts[i].bounds.intersects(sp1.districts[j].bounds),
                              "Settlement districts overlapped!");
                    CHECK_MSG(!sp2.districts[i].bounds.intersects(sp2.districts[j].bounds),
                              "Dry settlement districts overlapped!");
                }
            }
            for (bool p : seen_pk)
                CHECK(p);
            CHECK_MSG(pos_differs, "Settlement organic districts did not vary across seeds!");

            // Bridge perpendicularity orient2d_mm test: perpendicular true, parallel false (AP3-C3)
            const auto hw_perp = generation::constructed::plan_hydraulic_works(
                wk_a, ChunkCoord3D{0, 0, 1}, true, 4'000, Vec3Mm{65536, 0, 0}, Vec3Mm{0, 0, 65536});
            const auto hw_par = generation::constructed::plan_hydraulic_works(wk_a, ChunkCoord3D{0, 0, 1}, true, 4'000,
                                                                              Vec3Mm{65536, 0, 0}, Vec3Mm{65536, 0, 0});
            CHECK(hw_perp.bridge_perpendicular_to_river && !hw_par.bridge_perpendicular_to_river);
            // Seed-independent siphon check across 5 seeds
            for (std::uint64_t sv = 1; sv <= 5; ++sv) {
                const auto sw = derive_world_key(seed128_from_u64(sv * 997ull, sv * 313ull));
                CHECK(generation::constructed::plan_hydraulic_works(sw, ChunkCoord3D{0, 0, 1}, true, 3'000)
                          .has_inverted_u_siphon);
                CHECK(!generation::constructed::plan_hydraulic_works(sw, ChunkCoord3D{0, 0, 1}, true, 2'000)
                           .has_inverted_u_siphon);
            }

            // AP3-E9: True cross-boundary portal symmetry between adjacent chunks (+X/-X, +Z/-Z, +Y/-Y) + open rates
            {
                runtime::InfiniteWorldStreamer sym_st(seed, 0u);
                int seam_pairs_checked = 0;
                for (std::int64_t cx = -2; cx <= 2; ++cx) {
                    for (std::int64_t cy = -2; cy <= 0; ++cy) {
                        for (std::int64_t cz = -2; cz <= 2; ++cz) {
                            const auto pa = sym_st.ensure_plan(cx, cy, cz);
                            const auto px_nb = sym_st.ensure_plan(cx + 1, cy, cz);
                            const auto pz_nb = sym_st.ensure_plan(cx, cy, cz + 1);
                            const auto py_nb = sym_st.ensure_plan(cx, cy + 1, cz);
                            CHECK_MSG(pa->portal_e == px_nb->portal_w &&
                                          std::fabs(pa->portal_e_u - px_nb->portal_w_u) < 1e-4f &&
                                          std::fabs(pa->portal_e_v - px_nb->portal_w_v) < 1e-4f &&
                                          std::fabs(pa->portal_e_r - px_nb->portal_w_r) < 1e-4f,
                                      "AP3-E9: +X/-X adjacent chunk portal mismatch!");
                            CHECK_MSG(pa->portal_s == pz_nb->portal_n &&
                                          std::fabs(pa->portal_s_u - pz_nb->portal_n_u) < 1e-4f &&
                                          std::fabs(pa->portal_s_v - pz_nb->portal_n_v) < 1e-4f &&
                                          std::fabs(pa->portal_s_r - pz_nb->portal_n_r) < 1e-4f,
                                      "AP3-E9: +Z/-Z adjacent chunk portal mismatch!");
                            CHECK_MSG(pa->portal_up == py_nb->portal_down &&
                                          std::fabs(pa->up_shaft_lx - py_nb->down_shaft_lx) < 1e-4f &&
                                          std::fabs(pa->up_shaft_lz - py_nb->down_shaft_lz) < 1e-4f &&
                                          std::fabs(pa->up_shaft_r - py_nb->down_shaft_r) < 1e-4f,
                                      "AP3-E9: +Y/-Y adjacent chunk vertical portal mismatch!");
                            seam_pairs_checked += 3;
                        }
                    }
                }
                CHECK(seam_pairs_checked == 225);
            }
            int nf_h_tot = 0, nf_h_open = 0, nf_v_tot = 0, nf_v_open = 0;
            for (std::int64_t x = 10; x < 30; ++x) {
                for (std::int64_t y = -5; y < 5; ++y) {
                    for (std::int64_t z = 10; z < 20; ++z) {
                        const auto px = generation::speleogenesis::compute_shared_portal_3d(wk, x, y, z, 0);
                        if (!px.forced_spanning) {
                            ++nf_h_tot;
                            if (px.open) ++nf_h_open;
                        }
                        const auto py = generation::speleogenesis::compute_shared_portal_3d(wk, x, y, z, 1);
                        if (!py.forced_spanning) {
                            ++nf_v_tot;
                            if (py.open) ++nf_v_open;
                        }
                    }
                }
            }
            const double rate_h = static_cast<double>(nf_h_open) / static_cast<double>(std::max(1, nf_h_tot));
            const double rate_v = static_cast<double>(nf_v_open) / static_cast<double>(std::max(1, nf_v_tot));
            CHECK_MSG(rate_h >= 0.34 && rate_h <= 0.46, "Non-forced horiz portal rate=" + std::to_string(rate_h));
            CHECK_MSG(rate_v >= 0.11 && rate_v <= 0.21, "Non-forced vert portal rate=" + std::to_string(rate_v));
        }

        // K. AP3-A1: Fault strain accumulation -> MicroTremor event, Psi rumble & marginal SF < 1.08 re-evaluation
        {
            const auto rules_t = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wt = world::World::create(seed, rules_t);
            simulation::run_world_genesis(wt, 50u);
            wt.Omega.rules.gameplay.seismic_rate_u16 = 32'768;
            const ChunkCoord3D c_tremor{0, 0, 0};
            world::FaultStrainState fs{};
            fs.fault_id = StableId{0xFA01ull, 1u};
            fs.chunk = c_tremor;
            fs.accumulated_strain_q16 = 63'500;
            fs.threshold_q16 = 65'536;
            wt.Rho.fault_strains.push_back(fs);
            // Set span 0 to marginal SF ~= 1.06 (strictly inside [1.00, 1.08)) so it stays intact until tremor fires
            // (A1)
            wt.Rho.spans[0].chunk = c_tremor;
            wt.Rho.spans[0].collapsed = false;
            wt.Rho.spans[0].gsi = 65;
            wt.Rho.spans[0].sigma_ci_mpa = 80;
            wt.Rho.spans[0].density_kg_m3 = 2600;
            wt.Rho.spans[0].span_mm = 10'000;
            wt.Rho.spans[0].arch_thickness_mm = 1'800;
            wt.Rho.spans[0].shoring_support_mm = 0;
            wt.Rho.spans[0].depth_m = 200;
            wt.Rho.spans[0].safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(wt.Rho.spans[0]);
            CHECK_MSG(wt.Rho.spans[0].safety_factor_q16 >= 65'536LL && wt.Rho.spans[0].safety_factor_q16 < 70'779LL,
                      "A1 setup: span 0 must start strictly marginal in [1.00, 1.08), got SF_q16=" +
                          std::to_string(wt.Rho.spans[0].safety_factor_q16));
            const std::int32_t gsi_before = wt.Rho.spans[0].gsi;
            const std::int32_t arch_before = wt.Rho.spans[0].arch_thickness_mm;

            std::size_t tremors = 0;
            std::size_t marginal_retested = 0;
            for (int t = 0; t < 60; ++t) {
                wt.Omega.now.ticks += 6'000;
                const auto rep = simulation::structure::step_rock_mechanics(wt);
                tremors += rep.micro_tremors;
                marginal_retested += rep.marginal_spans_retested;
            }
            CHECK_MSG(tremors >= 1u && marginal_retested >= 1u,
                      "Fault strain accumulation failed to emit MicroTremor and retest marginal span!");
            bool theta_has_tremor = false;
            for (const auto& ev : wt.Theta.events) {
                if (ev.type == world::WorldEventType::MicroTremor) theta_has_tremor = true;
            }
            CHECK(theta_has_tremor);
            CHECK(wt.Psi.chunks[c_tremor].last_tremor_active);
            CHECK_MSG(wt.Rho.spans[0].gsi < gsi_before && wt.Rho.spans[0].arch_thickness_mm < arch_before,
                      "A1: MicroTremor must strictly degrade marginal span GSI and arch thickness");
        }
    }

    // 4.12 Commit G: Known-Answer Hoek-Brown/Conduit/Lamp Tests, 1000-Tick Conservation, AMD Invariance, Corrosion,
    // Mixing, Scent & Proposals Covers AP1-C3, AP2-C20, AP4-B8, AP4-C4/C5/C6, AP4-E1/E2/E3/E4/E7/E9
    {
        // A. AP4-E1: Independent hand-computed literal known-answer checks for compute_hoek_brown_sf_q16
        {
            world::StructuralSpan sp{};
            sp.gsi = 72; // (72 - 100)/28 = -1.0 -> sigma_rm = 10 MPa * e^-1 = 3,678,794.4 Pa
            sp.sigma_ci_mpa = 100;
            sp.density_kg_m3 = 2500; // rho*g = 24,525 N/m^3
            sp.span_mm = 8000;
            sp.arch_thickness_mm = 2000;
            sp.shoring_support_mm =
                1000; // L_eff = 7 m -> q_tot = 109,136.25 Pa -> demand = 668,459.5 Pa -> SF = 5.50339 -> 360,670 Q16.16
            const std::int64_t actual_shored = simulation::structure::compute_hoek_brown_sf_q16(sp);
            CHECK_MSG(std::llabs(actual_shored - 360'670LL) <= 16LL,
                      "AP4-E1 hand-computed shored SF literal mismatch: actual=" + std::to_string(actual_shored) +
                          " expected=360670+-16");

            // Unshored case: L_eff = 8 m -> q_tot = 117,720 Pa -> demand = 941,760 Pa -> SF = 3.90630 -> 256,003 Q16.16
            sp.shoring_support_mm = 0;
            const std::int64_t actual_unshored = simulation::structure::compute_hoek_brown_sf_q16(sp);
            CHECK_MSG(std::llabs(actual_unshored - 256'003LL) <= 16LL && actual_unshored < actual_shored,
                      "AP4-E1 hand-computed unshored SF literal mismatch: actual=" + std::to_string(actual_unshored) +
                          " expected=256003+-16");
        }

        // B. AP4-E2: Exact hand-computed flow rates across ALL 4 HydraulicEdgeModelId models + Boyle's-law pressure
        {
            const auto r_h = *config::resolve_rule_stack("determinism_reference", seed);
            auto make_two_chambers = [&](world::HydraulicEdgeModelId model, std::uint16_t ap) -> std::int64_t {
                world::World wh = world::World::create(seed, r_h);
                world::HydroChamberNode a{}, b{};
                a.id = StableId{1, 1};
                a.chunk = ChunkCoord3D{0, 0, 0};
                a.floor_y_mm = 0;
                a.ceil_y_mm = 10'000;
                a.capacity_mL = 10'000'000;
                a.water_mL = 8'000'000; // level = 8000 mm
                b.id = StableId{1, 2};
                b.chunk = ChunkCoord3D{1, 0, 0};
                b.floor_y_mm = 0;
                b.ceil_y_mm = 10'000;
                b.capacity_mL = 10'000'000;
                b.water_mL = 4'000'000; // level = 4000 mm -> dh = 4000 mm
                wh.Hcal.chambers = {a, b};
                wh.Hcal.conduits.push_back(world::HydroConduitEdge{0, 1, model, 4'000, 100, ap, 100, 0, 0});
                simulation::step_hydrology(wh, 120'000);
                CHECK(simulation::total_hydro_water_mL(wh) == 12'000'000LL);
                return wh.Hcal.conduits[0].last_water_flux_mL;
            };
            // FreeSurfaceWeir: h_up = 8000 - 4000 = 4000, isqrt(4000) = 63 -> q = (100 * 4000 * 63) / 1000 = 25200 mL
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::FreeSurfaceWeir, 65535u) == 25'200LL);
            // SubmergedOrifice & PressurizedPipe: abs_dh = 4000, isqrt(4000) = 63 -> q = 100 * 63 = 6300 mL
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::SubmergedOrifice, 65535u) == 6'300LL);
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::PressurizedPipe, 65535u) == 6'300LL);
            // SluiceGate at half aperture (32768): eff_c = (100 * 32768) / 65535 = 50 -> q = 50 * 63 = 3150 mL
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::SluiceGate, 32768u) == 3'150LL);
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::SluiceGate, 0u) == 0LL);
            // DarcySeepage (linear in head): abs_dh = 4000, K = 100 -> q = (100 * 4000) / 1000 = 400 mL
            CHECK(make_two_chambers(world::HydraulicEdgeModelId::DarcySeepage, 65535u) == 400LL);

            // Sealed chamber Boyle's law: halving gas volume doubles pressure
            world::World wb = world::World::create(seed, r_h);
            world::HydroChamberNode sb{};
            sb.capacity_mL = 2'000'000;
            sb.water_mL = 1'000'000; // V_gas = 1,000,000 mL
            sb.temperature_mK = 300'000;
            sb.sealed = true;
            sb.vented = false;
            sb.gas_umol[1][0] = 40'000'000; // 40 mol -> P = 40e6 * 8314 * 300000 / 1e12 = 99768 Pa
            wb.Hcal.chambers = {sb};
            simulation::step_hydrology(wb, 6'000);
            const std::int32_t p1 = wb.Hcal.chambers[0].pressure_Pa;
            wb.Hcal.chambers[0].water_mL = 1'500'000; // V_gas = 500,000 mL (halved!)
            simulation::step_hydrology(wb, 6'000);
            const std::int32_t p2 = wb.Hcal.chambers[0].pressure_Pa;
            CHECK_MSG(p1 == 99'768 && p2 == 199'536, "Boyle's law exact pressure check failed! p1=" +
                                                         std::to_string(p1) + " p2=" + std::to_string(p2));
        }

        // C. AP4-E3: Exact safety lamp & LEL/UEL boundary thresholds
        {
            auto eval_mix = [](std::int64_t o2_pm, std::int64_t ch4_pm) {
                world::HydroChamberNode ch{};
                ch.gas_umol[1][0] = (1000LL - o2_pm - ch4_pm) * 1000LL;
                ch.gas_umol[1][1] = o2_pm * 1000LL;
                ch.gas_umol[1][3] = ch4_pm * 1000LL;
                return simulation::evaluate_safety_lamp(ch, 1u);
            };
            CHECK(eval_mix(164, 0).flame_dim_red && !eval_mix(165, 0).flame_dim_red);
            CHECK(eval_mix(124, 0).flame_extinguished && !eval_mix(125, 0).flame_extinguished);
            CHECK(eval_mix(200, 9).methane_halo_q16 == 0 && eval_mix(200, 10).methane_halo_q16 > 0);
            CHECK(!eval_mix(200, 49).explosive_envelope && eval_mix(200, 50).explosive_envelope);
            CHECK(eval_mix(200, 150).explosive_envelope && !eval_mix(200, 151).explosive_envelope);
            CHECK(!eval_mix(119, 80).explosive_envelope && eval_mix(120, 80).explosive_envelope);
        }

        // D. AP4-E9, AP4-C4, AP1-C3, AP4-B8, AP4-C6: AMD step-size invariance, 6x corrosion, gas scale, Re/Ri mixing &
        // scent
        {
            const auto r_a = *config::resolve_rule_stack("determinism_reference", seed);
            world::World w50 = world::World::create(seed, r_a);
            world::World w1000 = world::World::create(seed, r_a);
            simulation::run_world_genesis(w50, 100u);
            simulation::run_world_genesis(w1000, 100u);
            w50.Hcal.chambers[0].exposes_sulfide = true;
            w50.Hcal.chambers[0].water_mL = 500'000;
            w50.Hcal.chambers[0].pH_q8 = 1894;
            w1000.Hcal.chambers[0].exposes_sulfide = true;
            w1000.Hcal.chambers[0].water_mL = 500'000;
            w1000.Hcal.chambers[0].pH_q8 = 1894;
            const std::int32_t temp_before_amd = w50.Hcal.chambers[0].temperature_mK;
            w1000.Hcal.chambers[0].temperature_mK = temp_before_amd;
            for (int k = 0; k < 20; ++k)
                simulation::step_acid_mine_drainage(w50, 6'000);
            simulation::step_acid_mine_drainage(w1000, 120'000);
            CHECK_MSG(w50.Hcal.chambers[0].pH_q8 == w1000.Hcal.chambers[0].pH_q8 && w50.Hcal.chambers[0].pH_q8 == 1854,
                      "AMD pH rate failed exact 50ms vs 1000ms step-size invariance (AP4-E9)");
            CHECK_MSG(w50.Hcal.chambers[0].temperature_mK == w1000.Hcal.chambers[0].temperature_mK &&
                          w50.Hcal.chambers[0].temperature_mK == temp_before_amd + 20,
                      "AMD exothermic heat release failed step-size invariance or positivity (AP4-E9)");

            // Baseline moist corrosion (1x) vs acidic corrosion (6x) + seized portcullis at >= 49152 (AP4-C4)
            w50.Hcal.chambers[0].pH_q8 = 1800; // Neutral moist -> baseline 1x
            w50.Hcal.chambers[0].exposes_sulfide = false;
            w50.Rho.spans[0].iron_corrosion_u16 = 0;
            simulation::step_acid_mine_drainage(w50, 120'000);
            const std::int32_t c_base = w50.Rho.spans[0].iron_corrosion_u16;

            w50.Hcal.chambers[0].pH_q8 = 900; // Acidic < 4.5 -> 6x
            w50.Rho.spans[0].iron_corrosion_u16 = 0;
            simulation::step_acid_mine_drainage(w50, 120'000);
            const std::int32_t c_acid = w50.Rho.spans[0].iron_corrosion_u16;
            CHECK_MSG(c_base == 20 && c_acid == 120 && c_acid == 6 * c_base,
                      "Baseline (1x) vs Acidic (6x) iron corrosion ratio failed (AP4-C4)");

            w50.Rho.spans[0].iron_corrosion_u16 = 49'140;
            // Register a real portcullis Gamma edge & real door entity in span 0's chunk (2.9: never key by span.id!)
            const std::uint32_t gn0 = static_cast<std::uint32_t>(w50.Gamma.nodes.size());
            w50.Gamma.nodes.push_back(world::TopologyNode{StableId{0xD001ull, 1u}, w50.Rho.spans[0].chunk,
                                                          Vec3Mm{16'384, 12'000, 16'384}, 2400, 0u});
            w50.Gamma.nodes.push_back(world::TopologyNode{StableId{0xD001ull, 2u},
                                                          ChunkCoord3D{w50.Rho.spans[0].chunk.x + 1, 0, 0},
                                                          Vec3Mm{49'152, 12'000, 16'384}, 2400, 0u});
            const std::size_t door_edge_idx = w50.Gamma.edges.size();
            world::TopologyEdge de{};
            de.from = gn0;
            de.to = gn0 + 1u;
            de.has_door = true;
            de.door_open = true;
            de.blocked = false;
            w50.Gamma.edges.push_back(de);
            world::EntityRecord port_ent{};
            port_ent.id = StableId{0xC000ull, 999u};
            port_ent.kind = world::EntityKind::Item;
            port_ent.tag = "iron_portcullis_door";
            port_ent.pos = QuantizedWorldPoint{w50.Rho.spans[0].chunk.x * kChunkExtentMm + 16'000LL,
                                               w50.Rho.spans[0].chunk.y * kChunkExtentMm + 12'000LL,
                                               w50.Rho.spans[0].chunk.z * kChunkExtentMm + 16'000LL};
            w50.E.entities.push_back(port_ent);
            w50.Dcal.door_states[port_ent.id] = true;
            simulation::step_acid_mine_drainage(w50, 120'000);
            CHECK_MSG(w50.Rho.spans[0].iron_corrosion_u16 >= 49'152 && !w50.Gamma.edges[door_edge_idx].door_open &&
                          w50.Gamma.edges[door_edge_idx].blocked && !w50.Dcal.door_states.at(port_ent.id) &&
                          w50.Dcal.door_states.count(w50.Rho.spans[0].id) == 0u,
                      "2.9: severe iron corrosion must seize real chunk doors/portcullis edges, not span.id");

            // gas_emission_scale_u16 controls coal CH4 desorption (AP1-C3)
            simulation::transition_region_tier(w50, w50.Hcal.chambers[0].chunk, world::RealizationTier::R2);
            w50.Hcal.chambers[0].exposes_coal = true;
            w50.Hcal.conduits.clear();
            const std::int64_t ch4_0 = w50.Hcal.chambers[0].gas_umol[2][3];
            w50.Omega.rules.gameplay.gas_emission_scale_u16 = 0u;
            simulation::step_three_zone_gases_and_wind(w50, 100);
            CHECK(w50.Hcal.chambers[0].gas_umol[2][3] == ch4_0);
            w50.Omega.rules.gameplay.gas_emission_scale_u16 = 65535u;
            simulation::step_three_zone_gases_and_wind(w50, 100);
            CHECK(w50.Hcal.chambers[0].gas_umol[2][3] > ch4_0);

            // Reynolds/Richardson turbulent mixing & downwind conduit scent advection (AP4-B8, AP4-C6)
            world::World wm = world::World::create(seed, r_a);
            simulation::run_world_genesis(wm, 100u);
            simulation::transition_region_tier(wm, wm.Hcal.chambers[0].chunk, world::RealizationTier::R2);
            wm.Hcal.chambers[0].exposes_coal = false;
            wm.Hcal.chambers[1].exposes_coal = false;
            wm.Hcal.chambers[0].pressure_Pa = 102'400; // Strong downwind pressure from 0 -> 1
            wm.Hcal.chambers[1].pressure_Pa = 101'325;
            wm.Hcal.chambers[0].gas_umol[0][2] += 400'000; // Stratified CO2 in floor sump
            wm.Hcal.chambers[0].gas_umol[2][3] += 400'000; // Stratified CH4 in crown
            wm.Hcal.conduits.clear();
            wm.Hcal.conduits.push_back(world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::FreeSurfaceWeir,
                                                               11'000, 100, 65535, 120, 0, 0});
            const std::int64_t co2_sum_before =
                wm.Hcal.chambers[0].gas_umol[0][2] + wm.Hcal.chambers[0].gas_umol[1][2] +
                wm.Hcal.chambers[0].gas_umol[2][2] + wm.Hcal.chambers[1].gas_umol[0][2] +
                wm.Hcal.chambers[1].gas_umol[1][2] + wm.Hcal.chambers[1].gas_umol[2][2];
            const std::int64_t z2_co2_before = wm.Hcal.chambers[0].gas_umol[2][2];
            simulation::inject_chamber_scent(wm, wm.Hcal.chambers[0].chunk, 50'000);
            for (int t = 0; t < 10; ++t)
                simulation::step_three_zone_gases_and_wind(wm, 50);
            const std::int64_t co2_sum_after = wm.Hcal.chambers[0].gas_umol[0][2] + wm.Hcal.chambers[0].gas_umol[1][2] +
                                               wm.Hcal.chambers[0].gas_umol[2][2] + wm.Hcal.chambers[1].gas_umol[0][2] +
                                               wm.Hcal.chambers[1].gas_umol[1][2] + wm.Hcal.chambers[1].gas_umol[2][2];
            CHECK_MSG(co2_sum_after == co2_sum_before,
                      "Reynolds/Richardson turbulent mixing failed exact umol conservation!");
            CHECK_MSG(wm.Hcal.chambers[0].gas_umol[2][2] > z2_co2_before,
                      "High-Re turbulent draft failed to mix CO2 upward across zones (AP4-B8)");
            ChunkCoord3D src_c{};
            const std::int32_t downwind_scent =
                simulation::sample_advected_scent_q16(wm, wm.Hcal.chambers[1].chunk, &src_c);
            CHECK_MSG(downwind_scent > 0 && src_c == wm.Hcal.chambers[0].chunk,
                      "Olfaction scent failed to advect downwind along conduit air flux (AP4-C6)");
        }

        // E. AP4-E7, AP4-C5, AP2-C20: step_rock_mechanics precursor, exclusive proposal conflict, skip collapsed &
        // rockburst spall
        {
            const auto r_r = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wr = world::World::create(seed, r_r);
            // Span 0 & Span 1 overlap spatially and both collapse -> 1 accepted, 1 rejected via exclusive
            // conflict_aabb!
            world::StructuralSpan c0{}, c1{}, pre{}, burst{};
            c0.id = StableId{1, 10};
            c0.chunk = ChunkCoord3D{0, 0, 0};
            c0.center_mm = Vec3Mm{16'384, 15'000, 16'384};
            c0.gsi = 20;
            c0.sigma_ci_mpa = 20;
            c0.density_kg_m3 = 2600;
            c0.span_mm = 14'000;
            c0.arch_thickness_mm = 600;
            c1 = c0;
            c1.id = StableId{1, 11};
            c1.center_mm = Vec3Mm{16'800, 15'000, 16'384}; // Overlaps c0!

            pre.id = StableId{1, 12};
            pre.chunk = ChunkCoord3D{1, 0, 0};
            pre.center_mm = Vec3Mm{49'152, 15'000, 16'384};
            pre.gsi = 55;
            pre.sigma_ci_mpa = 55;
            pre.density_kg_m3 = 2600;
            pre.span_mm = 12'000;
            pre.arch_thickness_mm = 1'350;
            const std::int64_t pre_sf = simulation::structure::compute_hoek_brown_sf_q16(pre);
            // Tune span so SF lies strictly in [1.00, 1.25) -> precursor pop
            while (simulation::structure::compute_hoek_brown_sf_q16(pre) >= 81'920LL)
                pre.span_mm += 200;
            while (simulation::structure::compute_hoek_brown_sf_q16(pre) < 65'536LL)
                pre.span_mm -= 50;
            (void)pre_sf;

            burst.id = StableId{1, 13};
            burst.chunk = ChunkCoord3D{0, -90, 0};
            burst.center_mm = Vec3Mm{16'384, -2'949'120, 16'384};
            burst.rock_unit_id = 1u; // Brittle granite
            burst.gsi = 85;
            burst.sigma_ci_mpa = 140;
            burst.density_kg_m3 = 2700;
            burst.span_mm = 5'000;
            burst.arch_thickness_mm = 3'000;
            burst.shoring_support_mm = 0;
            burst.depth_m = 3'200; // > 2500 m & hoop stress > 0.45 * 140 MPa

            wr.Rho.spans = {c0, c1, pre, burst};
            const auto rep1 = simulation::structure::step_rock_mechanics(wr);
            CHECK_MSG(rep1.roof_collapses == 1u && rep1.rejected_proposals == 1u &&
                          wr.Rho.last_tick_accepted_proposals == 1u && wr.Rho.last_tick_rejected_proposals == 1u,
                      "Overlapping exclusive StateProposals must accept 1 and reject 1 (AP2-C20)");
            CHECK(rep1.precursor_pops == 1u && wr.Psi.chunks[pre.chunk].precursor_pop_this_tick);
            CHECK(rep1.rockbursts == 1u && wr.Psi.chunks[burst.chunk].rockburst_this_tick);
            CHECK(wr.Dcal.sdf_edits[burst.chunk].size() == 2u); // Paired spall carve + talus (AP4-C5)
            // Collapsed span c0 must be skipped on subsequent ticks; c1 collapses cleanly on tick 2
            const auto rep2 = simulation::structure::step_rock_mechanics(wr);
            CHECK(rep2.roof_collapses == 1u && wr.Rho.spans[0].collapsed && wr.Rho.spans[1].collapsed);
            const auto rep3 = simulation::structure::step_rock_mechanics(wr);
            CHECK(rep3.roof_collapses == 0u);
        }

        // F. AP4-E4: Long-horizon 10,000-tick exact water (1 mL) & 8-species gas (1 umol) conservation sweep
        // across R4 promotion, coupled conduit/spatial-grid advection, and R4->R2 demotion (2.1)
        {
            const auto r_c = *config::resolve_rule_stack("determinism_reference", seed);
            world::World wc = world::World::create(seed, r_c);
            simulation::run_world_genesis(wc, 100u);
            for (auto& ch : wc.Hcal.chambers)
                ch.exposes_coal = false;
            const std::int64_t water0 = simulation::total_hydro_water_mL(wc);
            std::array<std::int64_t, 8> world_gas0{};
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                world_gas0[sp] = simulation::total_world_gas_umol(wc, static_cast<world::GasSpecies>(sp));
            }
            (void)simulation::enable_coupled_surge_grid(wc, ChunkCoord3D{0, 0, 0}, 0u);
            (void)simulation::enable_spatial_gas_grid(wc, ChunkCoord3D{0, 0, 0}, 0u, 220, -110);
            (void)simulation::inject_flash_flood_surge(wc, 0u, ChunkCoord3D{0, 0, 0}, 16, 16, 400'000LL, 0u);
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                CHECK_MSG(simulation::total_world_gas_umol(wc, static_cast<world::GasSpecies>(sp)) == world_gas0[sp],
                          "enable_spatial_gas_grid duplicated or lost gas moles on R4 promotion (2.1)");
            }
            for (int t = 0; t < 10'000; ++t) {
                simulation::step_hydrology(wc, 6'000);
                simulation::step_flash_flood_grids(wc, 6'000);
                simulation::step_three_zone_gases_and_wind(wc, 6'000);
                simulation::step_spatial_gas_grids(wc, 6'000);
            }
            const std::int64_t water1 = simulation::total_hydro_water_mL(wc);
            CHECK_MSG(water1 == water0, "10,000-tick water conservation drift! before=" + std::to_string(water0) +
                                            " after=" + std::to_string(water1));
            bool all_gas_exact = true;
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                if (simulation::total_world_gas_umol(wc, static_cast<world::GasSpecies>(sp)) != world_gas0[sp]) {
                    all_gas_exact = false;
                }
            }
            CHECK_MSG(all_gas_exact, "10,000-tick 8-species coupled chamber+grid gas conservation drift!");
            simulation::transition_region_tier(wc, ChunkCoord3D{0, 0, 0}, world::RealizationTier::R2);
            CHECK_MSG(simulation::total_hydro_water_mL(wc) == water0, "R4->R2 demotion drifted water after 10k ticks");
            for (std::size_t sp = 0; sp < 8u; ++sp) {
                CHECK_MSG(simulation::total_world_gas_umol(wc, static_cast<world::GasSpecies>(sp)) == world_gas0[sp],
                          "R4->R2 demotion drifted gas moles after 10k ticks (2.1)");
            }
        }
    }

    // 4.13 Commit H Appendix 5 Conformance Suite (AP5-B10, AP5-B12, AP5-B13, AP5-D4, AP5-E4, AP5-E5)
    {
        // A. AP5-E4: Exhaustive 6-mode PhysicsWorld::move_character verification
        {
            auto flat0_sdf = [](Vec3Mm p) -> std::int64_t { return p.y; }; // Solid y <= 0, void y > 0
            // 1. Stand walk (3,200 mm/s), sprint (5,400 mm/s), clearance 1,800 mm, eye 1,720 mm, Zone 1
            physics::CharacterBody b{};
            b.pos = QuantizedWorldPoint{0, 0, 0};
            physics::MoveInput in{};
            in.wish_dir_x_q16 = 65536;
            physics::EnvironmentProbe ep{};
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(b, in, ep, flat0_sdf, 50);
            CHECK_MSG(b.mode == physics::LocomotionMode::Stand && b.height_mm == 1800 && b.eye_offset_mm == 1720 &&
                          b.breathing_gas_zone == 1u && b.footstep_db == 44,
                      "Stand constants mismatch");
            CHECK_MSG(std::llabs(b.pos.x_mm - 3'200LL) <= 80LL,
                      "Stand 1s walk displacement=" + std::to_string(b.pos.x_mm));

            b.pos = QuantizedWorldPoint{0, 0, 0};
            in.sprint = true;
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(b, in, ep, flat0_sdf, 50);
            CHECK_MSG(std::llabs(b.pos.x_mm - 5'400LL) <= 120LL,
                      "Stand 1s sprint displacement=" + std::to_string(b.pos.x_mm));

            // 2. Step-up succeeds at 450 mm and blocked at 451 mm
            auto make_step_sdf = [](std::int64_t step_h) {
                return [step_h](Vec3Mm p) -> std::int64_t {
                    const std::int64_t floor_y = (p.x >= 500LL) ? step_h : 0LL;
                    return p.y - floor_y;
                };
            };
            physics::CharacterBody bs1{};
            bs1.pos = QuantizedWorldPoint{100, 0, 0};
            physics::MoveInput ins{};
            ins.wish_dir_x_q16 = 65536;
            for (int t = 0; t < 12; ++t)
                physics::PhysicsWorld::move_character(bs1, ins, ep, make_step_sdf(450LL), 50);
            CHECK_MSG(bs1.pos.x_mm > 600LL && bs1.pos.y_mm >= 440LL,
                      "450 mm step-up failed: x=" + std::to_string(bs1.pos.x_mm) +
                          " y=" + std::to_string(bs1.pos.y_mm));

            physics::CharacterBody bs2{};
            bs2.pos = QuantizedWorldPoint{100, 0, 0};
            for (int t = 0; t < 12; ++t)
                physics::PhysicsWorld::move_character(bs2, ins, ep, make_step_sdf(451LL), 50);
            CHECK_MSG(bs2.pos.y_mm < 100LL, "451 mm step unexpectedly stepped up without Mantle!");

            // 3. Crouch (1,200 mm, 1,100 mm eye, 1,850 mm/s, -12 dB -> 32 dB) & uncrouch blocked under 1.5 m ceiling
            auto low_ceil_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.y <= 0LL) return p.y;
                if (p.y >= 1'500LL) return 1'500LL - p.y;
                return std::min<std::int64_t>(p.y, 1'500LL - p.y);
            };
            physics::CharacterBody bc{};
            bc.pos = QuantizedWorldPoint{0, 0, 0};
            physics::MoveInput inc{};
            inc.want_crouch = true;
            inc.wish_dir_x_q16 = 65536;
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(bc, inc, ep, low_ceil_sdf, 50);
            CHECK_MSG(bc.mode == physics::LocomotionMode::Crouch && bc.height_mm == 1200 && bc.eye_offset_mm == 1100 &&
                          bc.footstep_db == 32 && std::llabs(bc.pos.x_mm - 1'850LL) <= 80LL,
                      "Crouch constants/speed mismatch: x=" + std::to_string(bc.pos.x_mm));
            // Release crouch under 1.5 m ceiling -> must remain crouched (cannot stand into 1.5 m ceiling!)
            inc.want_crouch = false;
            inc.wish_dir_x_q16 = 0;
            physics::PhysicsWorld::move_character(bc, inc, ep, low_ceil_sdf, 50);
            CHECK_MSG(bc.mode == physics::LocomotionMode::Crouch, "Uncrouch succeeded under 1.5 m ceiling!");

            // 4. Crawl (680 mm, 520 mm eye, 950 mm/s, Zone 0)
            physics::CharacterBody bcr{};
            bcr.pos = QuantizedWorldPoint{0, 0, 0};
            physics::MoveInput incr{};
            incr.want_crawl = true;
            incr.wish_dir_x_q16 = 65536;
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(bcr, incr, ep, flat0_sdf, 50);
            CHECK_MSG(bcr.mode == physics::LocomotionMode::Crawl && bcr.height_mm == 680 && bcr.eye_offset_mm == 520 &&
                          bcr.breathing_gas_zone == 0u && std::llabs(bcr.pos.x_mm - 950LL) <= 60LL,
                      "Crawl constants/speed mismatch: x=" + std::to_string(bcr.pos.x_mm));

            // 5. Climb (1,400 mm/s), rough-rock slope boundaries (64/65/92/93 deg) & Mohs (2.9/3.0), stamina regen
            auto void_sdf = [](Vec3Mm) -> std::int64_t { return 10'000LL; };
            physics::CharacterBody bcl{};
            bcl.pos = QuantizedWorldPoint{0, 5'000, 0};
            physics::MoveInput incl{};
            incl.want_climb = true;
            incl.wish_dir_y_q16 = 65536;
            physics::EnvironmentProbe ep_lad{};
            ep_lad.near_ladder = true;
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(bcl, incl, ep_lad, void_sdf, 50);
            CHECK_MSG(bcl.mode == physics::LocomotionMode::Climb && std::llabs(bcl.pos.y_mm - 6'400LL) <= 80LL,
                      "Climb 1s ascent=" + std::to_string(bcl.pos.y_mm - 5'000LL));

            auto test_rough = [&](std::int32_t slope, std::int64_t mohs_q16) -> bool {
                physics::CharacterBody br{};
                br.pos = QuantizedWorldPoint{0, 5'000, 0};
                br.stamina_ticks = 5'000 * kTicksPerMillisecond;
                physics::EnvironmentProbe er{};
                er.wall_slope_deg = slope;
                er.rock_mohs_q16 = mohs_q16;
                physics::PhysicsWorld::move_character(br, incl, er, void_sdf, 50);
                return br.mode == physics::LocomotionMode::Climb;
            };
            CHECK(!test_rough(64, 196'608LL));
            CHECK(test_rough(65, 196'608LL));
            CHECK(test_rough(92, 196'608LL));
            CHECK(!test_rough(93, 196'608LL));
            CHECK(!test_rough(80, 190'054LL)); // 2.9 Mohs < 3.0
            CHECK(test_rough(80, 196'608LL));  // exact 3.0 Mohs

            // Smooth multi-tick Mantle at 1,350 mm vs rejected at 1,351 mm
            auto make_ledge_sdf = [](std::int64_t lh) {
                return [lh](Vec3Mm p) -> std::int64_t {
                    const std::int64_t fy = (p.x >= 400LL) ? lh : 0LL;
                    return p.y - fy;
                };
            };
            physics::CharacterBody bm1{};
            bm1.pos = QuantizedWorldPoint{100, 0, 0};
            physics::MoveInput inm{};
            inm.wish_dir_x_q16 = 65536;
            inm.want_climb = true;
            physics::EnvironmentProbe ep_mantle{};
            ep_mantle.near_ladder = true;
            bool saw_mantle = false;
            std::int64_t max_step_dy = 0;
            for (int t = 0; t < 16; ++t) {
                const std::int64_t py0 = bm1.pos.y_mm;
                physics::PhysicsWorld::move_character(bm1, inm, ep_mantle, make_ledge_sdf(1'350LL), 50);
                if (bm1.mantled_this_step) saw_mantle = true;
                max_step_dy =
                    std::max<std::int64_t>(max_step_dy, static_cast<std::int64_t>(std::llabs(bm1.pos.y_mm - py0)));
            }
            CHECK_MSG(saw_mantle && bm1.pos.y_mm >= 1'300LL && max_step_dy > 0LL && max_step_dy <= 600LL,
                      "Smooth 1,350 mm mantle failed: saw=" + std::to_string(saw_mantle) +
                          " y=" + std::to_string(bm1.pos.y_mm) + " max_dy=" + std::to_string(max_step_dy));
            physics::CharacterBody bm2{};
            bm2.pos = QuantizedWorldPoint{100, 0, 0};
            for (int t = 0; t < 16; ++t)
                physics::PhysicsWorld::move_character(bm2, inm, ep_mantle, make_ledge_sdf(1'351LL), 50);
            CHECK_MSG(bm2.pos.y_mm < 200LL, "1,351 mm wall unexpectedly mantled!");

            // 6. Swim 100-tick buoyancy stability (eye at water_y + 280 mm, zero chatter) + 2,200 mm/s + current drift
            physics::CharacterBody bsw{};
            bsw.pos = QuantizedWorldPoint{0, 6'000, 0};
            physics::EnvironmentProbe esw{};
            esw.water_y_mm = 8'000LL;
            physics::MoveInput insw{};
            bool all_swim = true;
            for (int t = 0; t < 100; ++t) {
                physics::PhysicsWorld::move_character(bsw, insw, esw, flat0_sdf, 50);
                if (bsw.mode != physics::LocomotionMode::Swim) all_swim = false;
            }
            const std::int64_t rest_eye = bsw.pos.y_mm + bsw.eye_offset_mm;
            CHECK_MSG(all_swim && std::llabs(rest_eye - (esw.water_y_mm + 280LL)) <= 15LL,
                      "Swim buoyancy stability failed: all_swim=" + std::to_string(all_swim) +
                          " rest_eye=" + std::to_string(rest_eye));
            esw.water_current_mm_s = Vec3Mm{1'200, 0, 0};
            const std::int64_t x_before_curr = bsw.pos.x_mm;
            for (int t = 0; t < 20; ++t)
                physics::PhysicsWorld::move_character(bsw, insw, esw, flat0_sdf, 50);
            CHECK_MSG(bsw.pos.x_mm > x_before_curr + 800LL, "Swim water_current_mm_s drift not applied!");

            // 7. SubmergedDive air-bell refill threshold (139 vs 140 permille) & missing-floor sentinel (does not snap
            // to 0)
            physics::CharacterBody bdv{};
            bdv.pos = QuantizedWorldPoint{0, 2'000, 0};
            bdv.pulmonary_o2_ticks = 20'000 * kTicksPerMillisecond;
            physics::EnvironmentProbe edv{};
            edv.water_y_mm = 8'000LL;
            edv.in_sealed_air_bell = true;
            edv.air_bell_o2_permille = 139;
            physics::MoveInput indv{};
            indv.want_dive = true;
            physics::PhysicsWorld::move_character(bdv, indv, edv, flat0_sdf, 50);
            CHECK(bdv.pulmonary_o2_ticks < 20'000 * kTicksPerMillisecond);
            edv.air_bell_o2_permille = 140;
            physics::PhysicsWorld::move_character(bdv, indv, edv, flat0_sdf, 50);
            CHECK(bdv.pulmonary_o2_ticks == 5'400'000);

            physics::CharacterBody bfall{};
            bfall.pos = QuantizedWorldPoint{0, -5'000, 0};
            physics::MoveInput infall{};
            physics::PhysicsWorld::move_character(bfall, infall, ep, void_sdf, 50);
            CHECK_MSG(bfall.pos.y_mm < -5'000LL && !bfall.grounded,
                      "Missing floor sentinel snapped body to y=0! y=" + std::to_string(bfall.pos.y_mm));
        }

        // B. AP5-B12, AP5-B13, AP5-E5: Sphere buoyancy, dry-air drag fix, Coulomb 20-deg slope, XPBD compliance & strut
        {
            // 1. Sphere density 0.5 floats half-submerged within 5% (AP5-B12)
            std::array<physics::RigidBodyMm, 1> buoy_sph{};
            buoy_sph[0].id = 100;
            buoy_sph[0].shape = physics::RigidShapeKind::Sphere;
            buoy_sph[0].pos_mm = Vec3Mm{0, 9'600, 0};
            buoy_sph[0].half_extents_mm = Vec3Mm{500, 500, 500}; // R = 0.5 m -> V = 523.6 L
            buoy_sph[0].mass_g = 261'800;                        // rho = 0.5 g/mL -> half-submerged at y = water_y
            buoy_sph[0].cross_section_cm2 = 7'854;
            std::span<physics::XpbdDistanceConstraintMm> no_c{};
            for (int t = 0; t < 240; ++t) {
                physics::PhysicsWorld::step_rigid_bodies_and_constraints(buoy_sph, no_c, nullptr, 50, Vec3Mm{},
                                                                         10'000LL);
            }
            CHECK_MSG(std::llabs(buoy_sph[0].pos_mm.y - 10'000LL) <= 25LL,
                      "Density-0.5 sphere failed to float half-submerged (AP5-B12): y=" +
                          std::to_string(buoy_sph[0].pos_mm.y));

            // 1b. Non-50% sphere density (0.25 g/mL) distinguishes exact spherical cap (y~=10,174 mm) from linear
            // (y=10,250 mm)!
            std::array<physics::RigidBodyMm, 1> buoy_q25{};
            buoy_q25[0].id = 1001;
            buoy_q25[0].shape = physics::RigidShapeKind::Sphere;
            buoy_q25[0].pos_mm = Vec3Mm{0, 10'050, 0};
            buoy_q25[0].half_extents_mm = Vec3Mm{500, 500, 500};
            buoy_q25[0].mass_g = 130'900; // rho = 0.25 -> cap depth h/R=0.6527 -> h=326.35 mm -> center y=10,174 mm
            buoy_q25[0].cross_section_cm2 = 7'854;
            for (int t = 0; t < 260; ++t) {
                physics::PhysicsWorld::step_rigid_bodies_and_constraints(buoy_q25, no_c, nullptr, 50, Vec3Mm{},
                                                                         10'000LL);
            }
            CHECK_MSG(std::llabs(buoy_q25[0].pos_mm.y - 10'174LL) <= 18LL,
                      "AP5-B12 spherical-cap buoyancy failed density-0.25 test (expected ~10174, linear=10250): y=" +
                          std::to_string(buoy_q25[0].pos_mm.y));

            // 2. Dry-air crate above water is NOT dragged horizontally by flood_vel_mm_s
            std::array<physics::RigidBodyMm, 1> dry_box{};
            dry_box[0].id = 101;
            dry_box[0].shape = physics::RigidShapeKind::Box;
            dry_box[0].pos_mm = Vec3Mm{0, 10'250, 0};
            dry_box[0].half_extents_mm = Vec3Mm{250, 250, 250};
            dry_box[0].mass_g = 10'000;
            dry_box[0].cross_section_cm2 = 2'500;
            for (int t = 0; t < 40; ++t) {
                physics::PhysicsWorld::step_rigid_bodies_and_constraints(dry_box, no_c, flat_floor_sdf, 25,
                                                                         Vec3Mm{2'000, 0, 0}, 5'000LL);
            }
            CHECK_MSG(dry_box[0].pos_mm.x == 0LL,
                      "Dry box in air was dragged by flood_vel_mm_s! x=" + std::to_string(dry_box[0].pos_mm.x));

            // 3. True Coulomb friction on 20-deg slope: mu=0.6 stays at rest, mu=0.2 slides (AP5-B13)
            // Normal of 20-deg slope facing (+X, +Y): n = (sin 20, cos 20) = (0.34202, 0.93969)
            // Exact Lipschitz-1 signed distance (solid below plane): sdf(x,y) = -(x*0.34202 + y*0.93969)
            auto slope20_sdf = [](Vec3Mm p) -> std::int64_t {
                return (p.x * 342'020LL + p.y * 939'693LL) / 1'000'000LL;
            };
            // Support radius of 250 mm cube along n=(0.34202, 0.93969) is 250*(0.34202+0.93969) = 320.4 mm
            // Place center at (0, 341 mm) -> resting right on slope surface
            std::array<physics::RigidBodyMm, 2> slope_boxes{};
            slope_boxes[0].id = 102;
            slope_boxes[0].shape = physics::RigidShapeKind::Box;
            slope_boxes[0].pos_mm = Vec3Mm{0, 342, 0};
            slope_boxes[0].half_extents_mm = Vec3Mm{250, 250, 250};
            slope_boxes[0].mass_g = 10'000;
            slope_boxes[0].friction_u16 = 39'322u; // mu = 0.60 > tan(20 deg) = 0.364 -> static hold!

            slope_boxes[1].id = 103;
            slope_boxes[1].shape = physics::RigidShapeKind::Box;
            slope_boxes[1].pos_mm = Vec3Mm{0, 342, 5'000};
            slope_boxes[1].half_extents_mm = Vec3Mm{250, 250, 250};
            slope_boxes[1].mass_g = 10'000;
            slope_boxes[1].friction_u16 = 13'107u; // mu = 0.20 < tan(20 deg) = 0.364 -> slides!

            for (int t = 0; t < 40; ++t) {
                physics::PhysicsWorld::step_rigid_bodies_and_constraints(slope_boxes, no_c, slope20_sdf, 25);
            }
            CHECK_MSG(std::llabs(slope_boxes[0].pos_mm.x) <= 3LL,
                      "High-friction box (mu=0.6) slid on 20-deg slope (AP5-B13): x=" +
                          std::to_string(slope_boxes[0].pos_mm.x));
            CHECK_MSG(slope_boxes[1].pos_mm.x >= 120LL,
                      "Low-friction box (mu=0.2) failed to slide on 20-deg slope (AP5-B13): x=" +
                          std::to_string(slope_boxes[1].pos_mm.x));

            // 4. True XPBD compliant rope stretch (~9.8 mm for 10 kg at 100 mm/kN), tension band ~98,100 mN & bilateral
            // strut
            std::array<physics::RigidBodyMm, 1> cr_body{};
            cr_body[0].id = 104;
            cr_body[0].shape = physics::RigidShapeKind::Sphere;
            cr_body[0].pos_mm = Vec3Mm{0, 12'990, 0};
            cr_body[0].half_extents_mm = Vec3Mm{150, 150, 150};
            cr_body[0].mass_g = 10'000; // 98.1 N = 0.0981 kN
            std::array<physics::XpbdDistanceConstraintMm, 1> cr_rope{};
            cr_rope[0].body_a = 0;
            cr_rope[0].anchor_to_world = true;
            cr_rope[0].world_anchor_mm = Vec3Mm{0, 15'000, 0};
            cr_rope[0].rest_length_mm = 2'000;
            cr_rope[0].compliance_mm_per_kN = 100; // Static equilibrium stretch = 9.81 mm -> y ~= 12,990 mm
            cr_rope[0].unilateral_rope = true;
            for (int t = 0; t < 60; ++t) {
                physics::PhysicsWorld::step_rigid_bodies_and_constraints(cr_body, cr_rope, nullptr, 25);
            }
            const std::int64_t stretch_mm = (15'000LL - cr_body[0].pos_mm.y) - 2'000LL;
            CHECK_MSG(stretch_mm >= 6LL && stretch_mm <= 14LL && cr_rope[0].tension_mN >= 90'000LL &&
                          cr_rope[0].tension_mN <= 106'000LL,
                      "XPBD compliant rope stretch/tension mismatch: stretch=" + std::to_string(stretch_mm) +
                          " T=" + std::to_string(cr_rope[0].tension_mN));

            // Bilateral strut resists compression
            std::array<physics::RigidBodyMm, 2> strut_bodies{};
            strut_bodies[0].id = 105;
            strut_bodies[0].kinematic = true;
            strut_bodies[0].pos_mm = Vec3Mm{0, 10'000, 0};
            strut_bodies[1].id = 106;
            strut_bodies[1].pos_mm = Vec3Mm{0, 10'800, 0}; // Compressed 200 mm inside 1,000 mm strut
            strut_bodies[1].mass_g = 5'000;
            std::array<physics::XpbdDistanceConstraintMm, 1> strut{};
            strut[0].body_a = 0;
            strut[0].body_b = 1;
            strut[0].anchor_to_world = false;
            strut[0].rest_length_mm = 1'000;
            strut[0].compliance_mm_per_kN = 0;
            strut[0].unilateral_rope = false;
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(strut_bodies, strut, nullptr, 25);
            CHECK_MSG(std::llabs((strut_bodies[1].pos_mm.y - strut_bodies[0].pos_mm.y) - 1'000LL) <= 15LL,
                      "Bilateral strut failed to resist compression: dy=" +
                          std::to_string(strut_bodies[1].pos_mm.y - strut_bodies[0].pos_mm.y));

            // 5. Restitution bounce, exact principal inertia & exact impulse angular velocity
            std::array<physics::RigidBodyMm, 1> bouncer{};
            bouncer[0].id = 107;
            bouncer[0].shape = physics::RigidShapeKind::Sphere;
            bouncer[0].pos_mm = Vec3Mm{0, 10'300, 0};
            bouncer[0].vel_mm_s = Vec3Mm{0, -4'000, 0};
            bouncer[0].half_extents_mm = Vec3Mm{200, 200, 200};
            bouncer[0].mass_g = 5'000;
            bouncer[0].restitution_u16 = 39'322u; // e = 0.6
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(bouncer, no_c, flat_floor_sdf, 50);
            CHECK_MSG(bouncer[0].vel_mm_s.y > 1'500LL,
                      "Elastic bounce failed: vy=" + std::to_string(bouncer[0].vel_mm_s.y));

            // Exact sphere inertia: I = (2/5) * m * r^2 = (2/5) * 5000 * 200^2 = 80,000,000 g*mm^2
            const Vec3Mm i_sph = physics::PhysicsWorld::compute_principal_inertia_g_mm2(bouncer[0]);
            CHECK(i_sph.x == 80'000'000LL && i_sph.y == 80'000'000LL && i_sph.z == 80'000'000LL);
            bouncer[0].ang_vel_mrad_s = Vec3Mm{};
            // Apply J = (0, 8000, 0) mN*s at r = (100, 0, 0) mm -> L_z = 800,000 mm*mN*s -> d_wz = 8e11 / 8e7 = 10,000
            // mrad/s
            physics::PhysicsWorld::apply_impulse_at_offset_mm(bouncer[0], Vec3Mm{0, 8'000, 0}, Vec3Mm{100, 0, 0});
            CHECK_MSG(bouncer[0].ang_vel_mrad_s.z == 10'000LL,
                      "Exact angular impulse mismatch: wz=" + std::to_string(bouncer[0].ang_vel_mrad_s.z));
        }

        // C. AP5-B10 & AP5-D4: Tier 2 navigation staircase, 2m chasm, 600mm crawl tube, resident predicate & Tier 1
        // corridor
        {
            const std::uint16_t c_walk = static_cast<std::uint16_t>(world::TraversalCapability::Walk);
            const std::uint16_t c_crawl = static_cast<std::uint16_t>(world::TraversalCapability::Crawl);
            const std::uint16_t c_fly = static_cast<std::uint16_t>(world::TraversalCapability::Fly);

            // 1. Staircase step-up parity with PhysicsWorld::move_character 450 mm limit (AP5-B10, 2.13):
            //    440 mm steps MUST succeed for Walk-only; 512 mm sheer steps MUST fail Walk-only and succeed for Climb!
            const std::uint16_t c_climb = static_cast<std::uint16_t>(world::TraversalCapability::Climb);
            auto stair_440_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.z < 0 || p.z > 2048 || p.x < 0 || p.x > 6144 || p.y > 5120) return -1000LL;
                const std::int64_t step_idx = std::clamp<std::int64_t>((p.x - 1024LL) / 512LL, 0LL, 4LL);
                const std::int64_t floor_y = (p.x >= 1024LL) ? (step_idx * 440LL) : 0LL;
                return (p.y <= floor_y) ? (p.y - floor_y - 500LL) : 500LL;
            };
            const auto stair_ok = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{4096, 1792, 1024}, c_walk, stair_440_sdf, -1'000'000LL, 2048u);
            CHECK_MSG(stair_ok.found && stair_ok.waypoints_mm.size() >= 6u,
                      "2.13: Walk-only agent failed to climb valid 440 mm staircase (<= 450 mm controller cap)!");

            auto stair_512_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.z < 0 || p.z > 2048 || p.x < 0 || p.x > 6144 || p.y > 5120) return -1000LL;
                const std::int64_t step_idx = std::clamp<std::int64_t>((p.x - 1024LL) / 512LL, 0LL, 4LL);
                const std::int64_t floor_y = (p.x >= 1024LL) ? (step_idx * 512LL) : 0LL;
                return (p.y <= floor_y) ? (p.y - floor_y - 500LL) : 500LL;
            };
            const auto stair_too_tall_walk = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{4096, 2304, 1024}, c_walk, stair_512_sdf, -1'000'000LL, 2048u);
            const auto stair_too_tall_climb = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{4096, 2304, 1024}, static_cast<std::uint8_t>(c_walk | c_climb),
                stair_512_sdf, -1'000'000LL, 2048u);
            CHECK_MSG(!stair_too_tall_walk.found && stair_too_tall_climb.found,
                      "2.13: Tier-2 nav must reject 512 mm (>450 mm) sheer steps for Walk-only and allow Climb!");

            // 2. 2 m wide chasm (pit floor at y = -3500 mm): Walk-only MUST FAIL, Fly MUST SUCCEED!
            auto chasm_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.z < 0 || p.z > 2048 || p.x < 0 || p.x > 6144 || p.y > 4096) return -1000LL;
                const bool in_gap = (p.x >= 1536 && p.x <= 3584);
                const std::int64_t floor_y = in_gap ? -3500LL : 0LL;
                return (p.y <= floor_y) ? (p.y - floor_y - 500LL) : 500LL;
            };
            const auto chasm_walk = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{4608, 256, 1024}, c_walk, chasm_sdf, -1'000'000LL, 2048u);
            const auto chasm_fly = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{4608, 256, 1024}, c_fly, chasm_sdf, -1'000'000LL, 2048u);
            CHECK_MSG(!chasm_walk.found && chasm_fly.found,
                      "2 m chasm check failed: walk=" + std::to_string(chasm_walk.found) +
                          " fly=" + std::to_string(chasm_fly.found));

            // 3. 680 mm tall crawl tube (floor y=0, ceiling y=680, §12.3.1): Walk-only FAILS, Crawl SUCCEEDS!
            auto tube_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.z < 0 || p.z > 2048 || p.x < 0 || p.x > 4096) return -1000LL;
                if (p.y <= 0LL) return p.y - 400LL;
                if (p.x >= 1024 && p.x <= 3072 && p.y >= 680LL) return -(p.y - 680LL + 400LL);
                if (p.y >= 3000LL) return -(p.y - 3000LL + 400LL);
                return 500LL;
            };
            const auto tube_walk = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{3584, 256, 1024}, c_walk, tube_sdf, -1'000'000LL, 2048u);
            const auto tube_crawl = navigation::NavigationRuntime::find_local_path_3d(
                Vec3Mm{512, 256, 1024}, Vec3Mm{3584, 256, 1024}, c_crawl, tube_sdf, -1'000'000LL, 2048u);
            CHECK_MSG(!tube_walk.found && tube_crawl.found,
                      "680 mm crawl tube check failed: walk=" + std::to_string(tube_walk.found) +
                          " crawl=" + std::to_string(tube_crawl.found));

            // 4. Resident-chunk predicate & Tier 1 macro corridor restriction (AP5-B10, AP5-D4)
            auto corridor_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.y <= 0LL) return p.y - 400LL;
                if (p.y >= 3000LL) return -(p.y - 3000LL + 400LL);
                return 500LL;
            };
            const Vec3Mm s_c0{31'744, 256, 16'384}; // chunk (0,0,0)
            const Vec3Mm g_c1{33'792, 256, 16'384}; // chunk (1,0,0)
            auto only_c0 = [](ChunkCoord3D cc) { return cc == ChunkCoord3D{0, 0, 0}; };
            auto c0_and_c1 = [](ChunkCoord3D cc) { return cc == ChunkCoord3D{0, 0, 0} || cc == ChunkCoord3D{1, 0, 0}; };
            CHECK(!navigation::NavigationRuntime::find_local_path_3d(s_c0, g_c1, c_walk, corridor_sdf, -1'000'000LL,
                                                                     1024u, only_c0)
                       .found);
            const std::vector<ChunkCoord3D> macro_corr = {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}};
            const auto corr_ok = navigation::NavigationRuntime::find_local_path_3d(
                s_c0, g_c1, c_walk, corridor_sdf, -1'000'000LL, 1024u, c0_and_c1, &macro_corr);
            CHECK_MSG(corr_ok.found, "Tier 1 macro-corridor guided Tier 2 path failed!");
        }

        // 4.18 Step-size invariance (2.19) & command-logged M ochre (2.20)
        {
            const Seed128 s_dt = seed128_from_u64(0x1517E2026ull, 4180ull);
            auto rules_dt = config::resolve_rule_stack("determinism_reference", s_dt);
            CHECK(rules_dt.has_value());
            if (rules_dt) {
                world::World w_small = world::World::create(s_dt, *rules_dt);
                world::World w_large = world::World::create(s_dt, *rules_dt);
                const ChunkCoord3D c_test{4, -2, 3};

                auto seed_dt_world = [&](world::World& w) {
                    world::FaultStrainState fs{};
                    fs.fault_id = StableId{0xFA017ull, 1ull};
                    fs.chunk = c_test;
                    fs.accumulated_strain_q16 = 0;
                    fs.threshold_q16 = 65536LL * 100LL; // avoid wrap during 1s comparison
                    w.Rho.fault_strains.push_back(fs);

                    world::HydroChamberNode ch{};
                    ch.chunk = c_test;
                    ch.capacity_mL = 500'000'000LL;
                    ch.water_mL = 40'000'000LL;
                    ch.pH_q8 = 1024; // pH 4.0 < 4.5 acidic
                    ch.exposes_sulfide = true;
                    ch.temperature_mK = 285'000;
                    ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] = 50'000'000LL;
                    w.Hcal.chambers.push_back(ch);

                    world::StructuralSpan sp{};
                    sp.id = StableId{0x5A01ull, 1ull};
                    sp.chunk = c_test;
                    sp.span_mm = 6000;
                    sp.arch_thickness_mm = 1200;
                    sp.gsi = 65;
                    sp.sigma_ci_mpa = 80;
                    sp.shoring_support_mm = 1200;
                    sp.iron_corrosion_u16 = 50'000; // >= 49152 triggers corroded bolt decay
                    w.Rho.spans.push_back(sp);
                };
                seed_dt_world(w_small);
                seed_dt_world(w_large);

                for (int i = 0; i < 20; ++i) {
                    (void)simulation::structure::step_rock_mechanics(w_small, nullptr, 6'000);
                    simulation::step_acid_mine_drainage(w_small, 6'000, nullptr);
                }
                (void)simulation::structure::step_rock_mechanics(w_large, nullptr, 120'000);
                simulation::step_acid_mine_drainage(w_large, 120'000, nullptr);

                CHECK_MSG(w_small.Rho.fault_strains[0].accumulated_strain_q16 > 0LL &&
                              w_small.Rho.fault_strains[0].accumulated_strain_q16 ==
                                  w_large.Rho.fault_strains[0].accumulated_strain_q16,
                          "2.19 fault strain not dt-invariant: 20x50ms=" +
                              std::to_string(w_small.Rho.fault_strains[0].accumulated_strain_q16) +
                              " vs 1x1000ms=" + std::to_string(w_large.Rho.fault_strains[0].accumulated_strain_q16));
                CHECK_MSG(w_small.M.chunks[c_test].yellowboy_ochre_u16 == 5120u &&
                              w_small.M.chunks[c_test].yellowboy_ochre_u16 ==
                                  w_large.M.chunks[c_test].yellowboy_ochre_u16,
                          "2.19 yellowboy ochre not dt-invariant: 20x50ms=" +
                              std::to_string(w_small.M.chunks[c_test].yellowboy_ochre_u16) +
                              " vs 1x1000ms=" + std::to_string(w_large.M.chunks[c_test].yellowboy_ochre_u16));
                CHECK_MSG(w_small.Rho.spans[0].shoring_support_mm == w_large.Rho.spans[0].shoring_support_mm &&
                              w_small.Rho.spans[0].shoring_support_mm == 1160,
                          "2.19 corroded bolt shoring decay not dt-invariant: 20x50ms=" +
                              std::to_string(w_small.Rho.spans[0].shoring_support_mm) +
                              " vs 1x1000ms=" + std::to_string(w_large.Rho.spans[0].shoring_support_mm));

                // 2.20 M yellowboy ochre disturbance routed through recorded "silt_disturb" command
                world::World w_rec = world::World::create(s_dt, *rules_dt);
                world::World w_rep = world::World::create(s_dt, *rules_dt);
                simulation::RecordedCommand scmd{};
                scmd.command_type = "silt_disturb";
                scmd.chunk = c_test;
                scmd.arg0 = 121'242LL;
                scmd.arg1 = 2048LL;
                simulation::apply_recorded_command(w_rec, scmd);
                simulation::apply_recorded_command(w_rep, scmd);
                CHECK_MSG(w_rec.M.chunks[c_test].yellowboy_ochre_u16 == 2048u &&
                              w_rec.compute_authoritative_hash() == w_rep.compute_authoritative_hash(),
                          "2.20 silt_disturb command must record M yellowboy ochre deterministically");
            }

            // 4.19 Part 2 Regression Guards: 2.3 (surge target sump), 2.7 (brazier vs blaze), 2.8 (precursor one-shot),
            // 2.11 (map author), 2.12 (non-tautological bridge perpendicular check), 2.16 (gate_bit bounds), 2.17
            // (SmokeSpores rises)
            {
                const auto rules_p2 = config::resolve_rule_stack("determinism_reference", seed);
                CHECK(rules_p2.has_value());

                // 2.3 "surge" command routes target_sump_node to cmd.chunk's chamber, NOT hardcoded chamber 0!
                world::World w_sg = world::World::create(seed, *rules_p2);
                simulation::run_world_genesis(w_sg, 100u);
                CHECK(w_sg.Hcal.chambers.size() >= 3u);
                const ChunkCoord3D c2 = w_sg.Hcal.chambers[2].chunk;
                w_sg.Hcal.chambers[2].water_mL = 500'000LL;
                w_sg.Hcal.chambers[2].capacity_mL = 5'000'000LL;
                const std::int64_t ch0_w_before = w_sg.Hcal.chambers[0].water_mL;
                const std::int64_t tot_w_before = simulation::total_hydro_water_mL(w_sg);
                simulation::apply_recorded_command(
                    w_sg, simulation::RecordedCommand{{}, "surge", 2LL, 31LL, 31LL, 200'000LL, c2, {}});
                CHECK_MSG(w_sg.Hcal.surge_grids.count(c2) == 1u && w_sg.Hcal.surge_grids.at(c2).target_sump_node == 2u,
                          "2.3: surge command hard-coded target_sump_node=0 instead of resolving cmd.chunk's chamber");
                for (int t = 0; t < 40; ++t)
                    simulation::step_flash_flood_grids(w_sg, 6'000);
                CHECK_MSG(w_sg.Hcal.chambers[0].water_mL == ch0_w_before &&
                              w_sg.Hcal.chambers[2].water_mL > 300'000LL &&
                              simulation::total_hydro_water_mL(w_sg) == tot_w_before,
                          "2.3: surge drained water into chamber 0 instead of chamber 2");

                // 2.7 Contained iron floor brazier (740,000 mK) does NOT strip roof shoring or suffocate room in 15s!
                world::World w_br = world::World::create(seed, *rules_p2);
                simulation::run_world_genesis(w_br, 100u);
                simulation::transition_region_tier(w_br, w_br.Hcal.chambers[0].chunk, world::RealizationTier::R2);
                w_br.Rho.spans[0].shoring_support_mm = 600;
                const std::int64_t o2_init = w_br.Hcal.chambers[0].gas_umol[1][1];
                world::ActiveFire braz{};
                braz.id = StableId{0xB4A20001ull, 1u};
                braz.chamber_index = 0u;
                braz.gas_zone = 1u;
                braz.fuel_g = 240'000;
                braz.temperature_mK = 740'000;
                braz.shielded_safety_lamp = false;
                braz.active = true;
                w_br.Rho.fires.push_back(braz);
                for (int t = 0; t < 300; ++t)
                    (void)simulation::step_fire_and_deflagration(w_br, 6'000);
                CHECK_MSG(w_br.Rho.spans[0].shoring_support_mm == 600,
                          "2.7: contained iron floor brazier stripped ceiling timber shoring");
                CHECK_MSG(w_br.Hcal.chambers[0].gas_umol[1][1] > o2_init / 2LL,
                          "2.7: contained iron floor brazier consumed excessive O2 (>50% in 15s)");

                // 2.8 Precursor pop is strictly one-shot in [1.0, 1.25) and re-arms only if shored back >= 1.25!
                world::World w_pp = world::World::create(seed, *rules_p2);
                world::StructuralSpan psp{};
                psp.id = StableId{0x7770ull, 1u};
                psp.chunk = ChunkCoord3D{0, 0, 0};
                psp.gsi = 35;
                psp.sigma_ci_mpa = 28;
                psp.density_kg_m3 = 2600;
                psp.span_mm = 7000;
                psp.arch_thickness_mm = 900;
                psp.shoring_support_mm = 0;
                while (simulation::structure::compute_hoek_brown_sf_q16(psp) >= 81920LL)
                    psp.span_mm += 500;
                while (simulation::structure::compute_hoek_brown_sf_q16(psp) < 65536LL)
                    psp.span_mm -= 200;
                w_pp.Rho.spans.push_back(psp);
                const auto p1 = simulation::structure::step_rock_mechanics(w_pp);
                const auto p2 = simulation::structure::step_rock_mechanics(w_pp);
                const auto p3 = simulation::structure::step_rock_mechanics(w_pp);
                CHECK_MSG(p1.precursor_pops == 1u && p2.precursor_pops == 0u && p3.precursor_pops == 0u,
                          "2.8: precursor pop spammed every tick instead of firing once in [1.0, 1.25)");
                w_pp.Rho.spans[0].shoring_support_mm = 3000; // Shore back >= 1.25 -> re-arms!
                (void)simulation::structure::step_rock_mechanics(w_pp);
                w_pp.Rho.spans[0].shoring_support_mm = 0; // Degrade again -> fires once again!
                const auto p4 = simulation::structure::step_rock_mechanics(w_pp);
                CHECK_MSG(p4.precursor_pops == 1u, "2.8: precursor pop failed to re-arm after shoring back >= 1.25");

                // 2.11 acquire_map honors explicit author ID AND chunk-matched NPC (not always first NPC)
                world::World w_mp = world::World::create(seed, *rules_p2);
                simulation::run_world_genesis(w_mp, 100u);
                const ObjectId npc_b_id{0xAABBCCDDull, 42u};
                const ChunkCoord3D c_nb{3, 0, 3};
                world::EntityRecord npc_b{};
                npc_b.id = npc_b_id;
                npc_b.kind = world::EntityKind::Npc;
                npc_b.tag = "cartographer_b";
                npc_b.pos = QuantizedWorldPoint{c_nb.x * kChunkExtentMm + 16'000LL, 12'000LL,
                                                c_nb.z * kChunkExtentMm + 16'000LL};
                w_mp.E.entities.push_back(npc_b);
                auto& kb = w_mp.Kappa.agent_knowledge[npc_b_id];
                kb.agent_id = npc_b_id;
                kb.visited_chunks.push_back(c_nb);
                kb.beliefs.push_back(
                    world::BeliefRecord{StableId{9, 9}, c_nb, "Unique_NPC_B_Belief", 65536, {}, false});
                simulation::apply_recorded_command(
                    w_mp, simulation::RecordedCommand{{}, "acquire_map", 0, 0, 0, 0, c_nb, "ChunkMap"});
                const ObjectId pid_m = w_mp.E.entities[0].id;
                CHECK_MSG(!w_mp.Kappa.agent_knowledge[pid_m].maps.empty() &&
                              w_mp.Kappa.agent_knowledge[pid_m].maps.back().author_id == npc_b_id,
                          "2.11: acquire_map defaulted to first NPC instead of chunk-matched NPC author");

                // 2.12 Non-tautological plan_hydraulic_works perpendicular test (parallel bridge MUST fail!)
                const auto h_perp = generation::constructed::plan_hydraulic_works(
                    wk, ChunkCoord3D{0, 0, 1}, true, 4000, Vec3Mm{65536, 0, 0}, Vec3Mm{0, 0, 65536});
                const auto h_par = generation::constructed::plan_hydraulic_works(
                    wk, ChunkCoord3D{0, 0, 1}, true, 4000, Vec3Mm{65536, 0, 0}, Vec3Mm{65536, 0, 0});
                CHECK_MSG(h_perp.bridge_perpendicular_to_river && !h_par.bridge_perpendicular_to_river &&
                              h_perp.bridge_dir_q16.z == 65536,
                          "2.12: plan_hydraulic_works must reject parallel bridge and preserve bridge_dir_q16");

                // 2.16 verify_dungeon_zero_softlock bounds-checks gate_bit without UB (e.g. gate_bit = 35)
                generation::constructed::DungeonPlan bad_dp{};
                bad_dp.entry_room = 0u;
                bad_dp.sanctum_room = 1u;
                bad_dp.rooms.resize(2u);
                bad_dp.edges.push_back(generation::constructed::DungeonEdge{0u, 1u, true, 35u, false, false});
                CHECK_MSG(!generation::constructed::verify_no_softlock_states(bad_dp),
                          "2.16: out-of-range gate_bit=35 must safely fail softlock check without UB");

                // 2.17 §9.1 (3.0.7): H2O_vapor (slot 6, 18.02 g/mol < 28.97) rises to Zone 2 ceiling dome,
                // while Radon_Spores (slot 7, 222.00 g/mol > 28.97) sinks to Zone 0 floor sump (exact 0 umol drift).
                world::World w_sm = world::World::create(seed, *rules_p2);
                world::HydroChamberNode sc{};
                sc.chunk = ChunkCoord3D{0, 0, 0};
                sc.gas_umol[0] = {780'000, 200'000, 10'000, 0, 0, 0, 100'000, 100'000};
                sc.gas_umol[1] = {780'000, 200'000, 10'000, 0, 0, 0, 100'000, 100'000};
                sc.gas_umol[2] = {780'000, 200'000, 10'000, 0, 0, 0, 100'000, 100'000};
                w_sm.Hcal.chambers.push_back(sc);
                for (int t = 0; t < 40; ++t)
                    simulation::step_three_zone_gases_and_wind(w_sm, 6'000);
                const std::int64_t h2o_tot = w_sm.Hcal.chambers[0].gas_umol[0][6] +
                                             w_sm.Hcal.chambers[0].gas_umol[1][6] +
                                             w_sm.Hcal.chambers[0].gas_umol[2][6];
                const std::int64_t rn_tot = w_sm.Hcal.chambers[0].gas_umol[0][7] +
                                            w_sm.Hcal.chambers[0].gas_umol[1][7] + w_sm.Hcal.chambers[0].gas_umol[2][7];
                CHECK_MSG(h2o_tot == 300'000LL && w_sm.Hcal.chambers[0].gas_umol[2][6] > 101'000LL &&
                              w_sm.Hcal.chambers[0].gas_umol[0][6] < 99'000LL,
                          "2.17: H2O_vapor must rise toward ceiling Zone 2 conserving exact umol");
                CHECK_MSG(rn_tot == 300'000LL && w_sm.Hcal.chambers[0].gas_umol[0][7] > 101'000LL &&
                              w_sm.Hcal.chambers[0].gas_umol[2][7] < 99'000LL,
                          "2.17: Radon_Spores must sink toward floor Zone 0 conserving exact umol");
            }
        }
    }

    // 4.20 Phase 4 (v3.2.0): §5.1-5.2 CryoGlacialShelf, surface_datum_temp_mK [263,150..286,150], stress tensor,
    // mat.glacial_ice constants & CaveProcess::IceCave precedence
    {
        std::array<bool, 5> seen_lith{};
        for (std::int64_t mx = 0; mx < 25; ++mx) {
            WorldPosition wp_p{};
            wp_p.macro = MacroCoord{mx, 0, mx * 3};
            wp_p.cell = CellCoord{8192, 0, 8192};
            const auto ps = generation::geology::sample_province(gctx, wp_p);
            seen_lith[static_cast<std::size_t>(ps.lithology)] = true;
            CHECK(ps.geothermal_grad_mK_per_m >= 18 && ps.geothermal_grad_mK_per_m <= 65);
            CHECK(ps.surface_datum_temp_mK >= 263'150 && ps.surface_datum_temp_mK <= 286'150);
            CHECK(ps.stress.sigma_1_q16 >= ps.stress.sigma_2_q16 && ps.stress.sigma_2_q16 >= ps.stress.sigma_3_q16 &&
                  ps.stress.sigma_3_q16 > 0);
            CHECK(ps.stress.azimuth_q16 >= 0 && ps.stress.azimuth_q16 < 411'775);
            if (ps.lithology == generation::geology::LithologyClass::CryoGlacialShelf) {
                CHECK(ps.surface_datum_temp_mK < 273'150);
            }
        }
        for (std::size_t i = 0; i < 5u; ++i) {
            CHECK_MSG(seen_lith[i], "LithologyClass " + std::to_string(i) + " missing from 25-province scan");
        }
        const auto ice = generation::geology::glacial_ice_constants();
        CHECK(ice.density_kg_m3 == 917 && ice.ior_milli == 1'310 && ice.latent_heat_fusion_mJ_kg == 334'000'000LL &&
              ice.friction_mu_q16 == 5'243 && ice.freezing_point_mK == 273'150);

        generation::geology::GeologySample cryo_geo{};
        cryo_geo.province.lithology = generation::geology::LithologyClass::CryoGlacialShelf;
        cryo_geo.regime = generation::geology::DepthRegime::EpikarstVadose;
        cryo_geo.temperature_mK = 268'150;
        cryo_geo.rock_id = 2u;
        const auto ice_cave = generation::speleogenesis::sample_cave(gctx, wp_ref, cryo_geo);
        CHECK(ice_cave.process == generation::speleogenesis::CaveProcess::IceCave &&
              ice_cave.suggested_radius_mm == 3'600 && std::string(ice_cave.component_id) == "ALG-CAVE-ICECAVE-v3");
        // Warming above 273,150 mK suppresses IceCave
        cryo_geo.temperature_mK = 275'000;
        CHECK(generation::speleogenesis::sample_cave(gctx, wp_ref, cryo_geo).process !=
              generation::speleogenesis::CaveProcess::IceCave);
    }

    // 4.21 Phase 4 (v3.2.0): §6.1-6.2 Regional 4.194 km Speleogenesis (ALG-CAVE-DISPATCH-v3), Mega-Caverns,
    // VerticalMorphologyProfile (1..5), ALG-ENCOUNTER-NWAY-v3, BoundaryContract & Region Z^3 spanning
    {
        for (std::uint32_t pid = 1u; pid <= 5u; ++pid) {
            const auto reg = generation::speleogenesis::generate_regional_cave_network(
                gctx, generation::speleogenesis::RegionCoord{static_cast<std::int64_t>(pid), 0, -1}, pid);
            CHECK_MSG(reg.has_value(), "Regional cave network failed for profile " + std::to_string(pid));
            if (reg) {
                CHECK(reg->nodes.size() >= 16u && !reg->edges.empty());
                CHECK(reg->pacing.void_volume_fraction_q16 > 0 && reg->pacing.traversable_network_density_q16 > 0 &&
                      reg->pacing.landmark_content_density_q16 > 0);
                // Check determinism
                const auto reg_rep = generation::speleogenesis::generate_regional_cave_network(
                    gctx, generation::speleogenesis::RegionCoord{static_cast<std::int64_t>(pid), 0, -1}, pid);
                CHECK(reg_rep.has_value() && reg_rep->edges.size() == reg->edges.size());
                // MegaCavernDescriptor constraints for profile 5
                if (pid == 5u) {
                    CHECK(!reg->mega_caverns.empty());
                    const auto& mc = reg->mega_caverns[0];
                    CHECK(mc.span_x_mm >= 350'000LL && mc.span_x_mm <= 2'400'000LL && mc.span_z_mm >= 350'000LL &&
                          mc.span_z_mm <= 2'400'000LL && mc.vault_height_mm >= 80'000LL &&
                          mc.vault_height_mm <= 320'000LL && mc.ceiling_overburden_mm >= 45'000LL &&
                          mc.arch_safety_factor_q16 >= 88'474);
                }
                // Three connectivity graphs Gamma_S, Gamma_G, Gamma_N
                const auto gs = generation::speleogenesis::extract_semantic_graph_gamma_s(*reg);
                const auto gg = generation::speleogenesis::extract_geometric_graph_gamma_g(*reg);
                const auto gn_walk = generation::speleogenesis::extract_nav_graph_gamma_n(
                    *reg, static_cast<std::uint16_t>(world::TraversalCapability::Walk));
                const auto gn_all = generation::speleogenesis::extract_nav_graph_gamma_n(
                    *reg, static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Climb) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Swim) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Dive));
                CHECK(gs.edges.size() >= gg.edges.size() && gn_all.edges.size() >= gn_walk.edges.size());
                static constexpr std::array<ChunkCoord3D, 5> kFixedSliceChunks = {{
                    {221, 48, -28},
                    {336, 84, -83},
                    {431, 86, -104},
                    {594, 86, -66},
                    {699, 43, -75},
                }};
                const ChunkCoord3D edge_chunk = kFixedSliceChunks[static_cast<std::size_t>(pid - 1u)];
                const ChunkCoord3D old_corner_chunk{static_cast<std::int64_t>(pid) * 128LL, 0LL, -128LL};
                const auto bc_old_corner = generation::speleogenesis::slice_boundary_contract(*reg, old_corner_chunk);
                CHECK(bc_old_corner.portals.empty());
                const auto bc = generation::speleogenesis::slice_boundary_contract(*reg, edge_chunk);
                CHECK(!bc.portals.empty());
            }
        }

        // Content pack floor-zeroing prevention + max_profile_retries failure
        generation::speleogenesis::VerticalMorphologyProfile zeroed{};
        zeroed.profile_id = 3u;
        zeroed.v_z_min_q16 = 0;
        zeroed.r_overlap_min_q16 = 0;
        zeroed.r_vcycle_min_q16 = 0;
        zeroed.min_septum_mm = 0;
        const auto clamped = generation::speleogenesis::clamp_profile_to_archetype_floors(zeroed);
        const auto& arch3 = generation::speleogenesis::canonical_vertical_profile(3u);
        CHECK(clamped.v_z_min_q16 == arch3.v_z_min_q16 && clamped.r_overlap_min_q16 == arch3.r_overlap_min_q16 &&
              clamped.r_vcycle_min_q16 == arch3.r_vcycle_min_q16 && clamped.min_septum_mm >= arch3.min_septum_mm);

        generation::speleogenesis::CaveSample cs_ok{};
        cs_ok.process = generation::speleogenesis::CaveProcess::VadoseKarst;
        cs_ok.profile = geometry::PassageProfile::Canyon;
        for (std::uint32_t pid = 1u; pid <= 5u; ++pid) {
            const auto sk_res = generation::speleogenesis::generate_cave_skeleton_with_profile(
                wk, ChunkCoord3D{static_cast<std::int64_t>(pid), -1, 0}, cs_ok,
                generation::speleogenesis::canonical_vertical_profile(pid));
            CHECK_MSG(sk_res.has_value(), "generate_cave_skeleton_with_profile failed for pid=" + std::to_string(pid));
        }
        auto impossible = generation::speleogenesis::canonical_vertical_profile(2u);
        impossible.r_overlap_min_q16 =
            65'536; // 100% overpass edges impossible with shaft/hub edges -> retries exhausted
        const auto fail_sk = generation::speleogenesis::generate_cave_skeleton_with_profile(wk, ChunkCoord3D{9, -2, 3},
                                                                                            cs_ok, impossible, 4u);
        CHECK(!fail_sk.has_value() && fail_sk.error().kind == FailureKind::UnsatisfiableConstraint);

        // N-Way Encounter Resolver (ALG-ENCOUNTER-NWAY-v3)
        std::vector<generation::speleogenesis::PassageFeature3D> feats = {
            {10u, 0u, Vec3Mm{2'500, 10'000, 10'000}, Vec3Mm{22'500, 10'000, 10'000}, 2'400, true, false, 1u, 100u,
             false, false, 70},
            {20u, 1u, Vec3Mm{10'000, 10'000, 2'500}, Vec3Mm{10'000, 10'000, 22'500}, 2'400, false, false, 1u, 200u,
             false, false, 42},
            {30u, 2u, Vec3Mm{5'000, 10'500, 5'000}, Vec3Mm{15'000, 10'500, 15'000}, 2'400, false, false, 1u, 300u,
             false, false, 70},
        };
        const auto nw = generation::speleogenesis::resolve_nway_encounters(
            wk, feats, AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{30'000, 30'000, 30'000}},
            generation::speleogenesis::canonical_vertical_profile(2u), 128, 10, 8u);
        CHECK(nw.converged && !nw.resolutions.empty());
        // Hard-locked winner feature 10u must remain unmoved, and all resolved features stay inside envelope
        CHECK(nw.resolved_features[0].feature_id == 10u && nw.resolved_features[0].p0_mm.y == 10'000LL);
        for (const auto& rf : nw.resolved_features) {
            CHECK(rf.p0_mm.x >= rf.radius_mm && rf.p0_mm.x <= 30'000LL - rf.radius_mm && rf.p0_mm.y >= rf.radius_mm &&
                  rf.p0_mm.y <= 30'000LL - rf.radius_mm && rf.p0_mm.z >= rf.radius_mm &&
                  rf.p0_mm.z <= 30'000LL - rf.radius_mm && rf.p1_mm.x >= rf.radius_mm &&
                  rf.p1_mm.x <= 30'000LL - rf.radius_mm && rf.p1_mm.y >= rf.radius_mm &&
                  rf.p1_mm.y <= 30'000LL - rf.radius_mm && rf.p1_mm.z >= rf.radius_mm &&
                  rf.p1_mm.z <= 30'000LL - rf.radius_mm);
        }
        // Verify clamp_to_env actively clamps a colliding non-hard_lock feature starting outside the Y envelope
        // boundary
        {
            std::vector<generation::speleogenesis::PassageFeature3D> near_top = {
                {10u, 0u, Vec3Mm{10'000, 26'500, 2'500}, Vec3Mm{10'000, 26'500, 22'500}, 2'400, true, false, 2u, 100u,
                 false, false, 70},
                {11u, 1u, Vec3Mm{5'000, 29'500, 10'000}, Vec3Mm{25'000, 29'500, 10'000}, 2'400, false, false, 1u, 200u,
                 false, false, 70},
            };
            const auto nw_top = generation::speleogenesis::resolve_nway_encounters(
                wk, near_top, AabbMm{Vec3Mm{0, 0, 0}, Vec3Mm{30'000, 30'000, 30'000}},
                generation::speleogenesis::canonical_vertical_profile(2u), 128, 0, 8u);
            CHECK_MSG(!nw_top.resolutions.empty() && nw_top.resolved_features.size() == 2u &&
                          nw_top.resolved_features[1].p0_mm.y <= 30'000LL - 2'400LL &&
                          nw_top.resolved_features[1].p1_mm.y <= 30'000LL - 2'400LL &&
                          nw_top.resolved_features[1].p0_mm.y >= 2'400LL,
                      "nw_top p0.y=" + std::to_string(nw_top.resolved_features[1].p0_mm.y) +
                          " res=" + std::to_string(nw_top.resolutions.size()));
        }
        CHECK(nw.resolutions[0].required_septum_mm ==
              generation::speleogenesis::compute_required_septum_mm(128, 42, 10));
        CHECK(nw.resolutions[0].disposition == generation::speleogenesis::EncounterDisposition::GradeSeparate);
        CHECK(nw.resolutions[0].resolved_clearance_mm >= nw.resolutions[0].required_septum_mm);

        // Region-scale Z^3 spanning backbone: 1,331/1,331 reachability on [-5..5]^3 (explored with [-6..6]^3 halo)
        std::vector<bool> vis(13u * 13u * 13u, false);
        auto idx3 = [](int x, int y, int z) -> std::size_t {
            const auto dx = static_cast<std::int64_t>(x) + 6LL;
            const auto dy = static_cast<std::int64_t>(y) + 6LL;
            const auto dz = static_cast<std::int64_t>(z) + 6LL;
            const auto ux = static_cast<std::size_t>(dx);
            const auto uy = static_cast<std::size_t>(dy);
            const auto uz = static_cast<std::size_t>(dz);
            return (uy * 13u + uz) * 13u + ux;
        };
        std::vector<std::array<int, 3>> bfs;
        bfs.push_back({0, 0, 0});
        vis[idx3(0, 0, 0)] = true;
        for (std::size_t qi = 0; qi < bfs.size(); ++qi) {
            const auto [x, y, z] = bfs[qi];
            auto try_step = [&](int nx, int ny, int nz, std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) {
                if (nx < -6 || nx > 6 || ny < -6 || ny > 6 || nz < -6 || nz > 6) return;
                if (vis[idx3(nx, ny, nz)]) return;
                if (generation::speleogenesis::is_forced_spanning_portal_3d(ix, iy, iz, axis)) {
                    vis[idx3(nx, ny, nz)] = true;
                    bfs.push_back({nx, ny, nz});
                }
            };
            try_step(x + 1, y, z, x + 1, y, z, 0);
            try_step(x - 1, y, z, x, y, z, 0);
            try_step(x, y + 1, z, x, y + 1, z, 1);
            try_step(x, y - 1, z, x, y, z, 1);
            try_step(x, y, z + 1, x, y, z + 1, 2);
            try_step(x, y, z - 1, x, y, z, 2);
        }
        int reached_5 = 0;
        for (int z = -5; z <= 5; ++z)
            for (int y = -5; y <= 5; ++y)
                for (int x = -5; x <= 5; ++x)
                    if (vis[idx3(x, y, z)]) ++reached_5;
        CHECK_MSG(reached_5 == 1331, "Region Z^3 spanning lattice reached " + std::to_string(reached_5) + "/1331");
    }

    // 4.22 Phase 4 (v3.2.0): §6.3 IceCave Speleothems + Dual-Socket 1,100 mm Selenite Verification
    {
        auto box_sdf = [](Vec3Mm p) -> std::int64_t {
            const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
            const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
            const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
            return -std::max({dx, dy, dz});
        };
        generation::speleogenesis::CaveSample ice_cs{};
        ice_cs.process = generation::speleogenesis::CaveProcess::IceCave;
        const auto ice_sp = generation::speleogenesis::generate_speleothems(wk, ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0},
                                                                            ice_cs, box_sdf);
        bool saw_glacial = false;
        for (const auto& s : ice_sp) {
            if (s.is_glacial_ice) {
                saw_glacial = true;
                CHECK(s.mat_id == 12u);
            }
            CHECK(box_sdf(s.anchor_mm) < 0);
        }
        CHECK(saw_glacial);

        generation::speleogenesis::CaveSample geode_cs{};
        geode_cs.process = generation::speleogenesis::CaveProcess::EvaporiteGeode;
        bool saw_dual_selenite = false;
        for (int si = 0; si < 4; ++si) {
            const auto gsp = generation::speleogenesis::generate_speleothems(
                derive_world_key(seed128_from_u64(8100ull + static_cast<std::uint64_t>(si), 11ull)),
                ChunkCoord3D{si, -2, 0}, Vec3Mm{0, 0, 0}, geode_cs, box_sdf);
            for (const auto& s : gsp) {
                if (s.kind == generation::speleogenesis::SpeleothemClass::SeleniteMegacrystal) {
                    saw_dual_selenite = true;
                    CHECK(s.dual_socket_grounded);
                    CHECK(s.root_burial_mm == -1'100 && s.far_burial_mm == 1'100);
                    CHECK_MSG(box_sdf(s.anchor_mm) < 0 && box_sdf(s.far_socket_mm) < 0,
                              "Selenite dual terminal sockets must both be buried < 0 in solid rock!");
                }
            }
        }
        CHECK(saw_dual_selenite);
    }

    // 4.23 Phase 4 (v3.2.0): §10.1 ConstraintCoordinator All 5 Outcomes, Hard-Lock Non-Relaxation, Motifs &
    // ALG-CONSTRUCT-GRAPH-GRAMMAR-v3 All 6 Cultural Programs
    {
        using namespace generation::constructed;
        world::LockChannel locks{};
        world::ConstraintLock lk{};
        lk.lock_id = StableId{1u, 1u};
        lk.scope_id = StableId{99u, 1u};
        lk.strength = world::LockStrength::Hard;
        lk.fact_key = "chamber.height";
        lk.canonical_value_json = "100";
        CHECK(locks.add_lock(lk));

        // Outcome 1: Converged + StateProposals pass barrier
        std::vector<ConstraintVar> cv_ok = {
            {1u, 100, 0, 1000, 10, false, 1u, StableId{99u, 1u}}, // Hard locked via LockChannel!
            {2u, 0, 0, 1000, 25, false, 1u, StableId{99u, 2u}},
        };
        std::vector<HardConstraint> hc_ok = {{10u, 2u, 1u, 2u, 50, 150, false}};
        std::vector<SoftObjective> so_ok = {{1u, 1u, 2u, 250}};
        const auto rep_ok = solve_constraints(cv_ok, hc_ok, so_ok, locks, 5u, 5u);
        CHECK(rep_ok.outcome == SolveOutcome::Converged);
        CHECK(rep_ok.solved_vars[0].value == 100);
        CHECK(rep_ok.solved_vars[1].value >= 150 && rep_ok.solved_vars[1].value <= 250);
        const auto barrier = world::resolve_proposals_deterministic(rep_ok.proposals);
        CHECK(barrier.accepted.size() == 2u);

        // Outcome 2: Unsatisfiable (conflicting hard lock — never relaxed!)
        std::vector<HardConstraint> hc_bad = {{11u, 2u, 1u, 1u, 500, 600, false}};
        const auto rep_unsat = solve_constraints(cv_ok, hc_bad, {}, locks, 5u, 5u);
        CHECK(rep_unsat.outcome == SolveOutcome::Unsatisfiable && !rep_unsat.violated_hard_constraints.empty());

        // Outcome 3: StaleSnapshot
        const auto rep_stale = solve_constraints(cv_ok, hc_ok, so_ok, locks, 4u, 5u);
        CHECK(rep_stale.outcome == SolveOutcome::StaleSnapshot);

        // Outcome 4: BudgetExceeded
        SolveBudget tiny_b{2u, 1u, 4u};
        const auto rep_budget = solve_constraints(cv_ok, hc_ok, so_ok, {}, 5u, 5u, tiny_b);
        CHECK(rep_budget.outcome == SolveOutcome::BudgetExceeded);

        // Outcome 5: CycleDetected (oscillating soft preferences caught via per-sweep BLAKE3 digest)
        std::vector<ConstraintVar> cv_cyc = {{1u, 50, 0, 100, 10, false, 1u, StableId{}}};
        std::vector<SoftObjective> so_cyc = {{1u, 1u, 1u, 80}, {2u, 1u, 1u, 20}};
        const auto rep_cyc = solve_constraints(cv_cyc, {}, so_cyc, {}, 5u, 5u);
        CHECK(rep_cyc.outcome == SolveOutcome::CycleDetected);

        // Attributed graph grammar: all 6 CulturalProgramKinds + precondition rejection + transform provenance
        world::SpatialAnchorChannel g_anchors{};
        const auto wid = derive_stable_id(wk, "ISLWE/WORLD", {}, 0u);
        for (int p = 0; p < 6; ++p) {
            GrammarSiteContext ctx{};
            ctx.world_key = wk;
            ctx.world_id = wid;
            ctx.chunk = ChunkCoord3D{p * 4, 0, 0};
            ctx.origin_mm = Vec3Mm{p * 64'000LL, 0LL, 0LL};
            ctx.rock_gsi = 70;
            ctx.slope_q16 = 12'000;
            ctx.water_state = 0x02u; // Damp
            ctx.has_ventilation = true;
            ctx.tech_tier = 3u;
            const auto gr = expand_attributed_grammar(ctx, static_cast<CulturalProgramKind>(p), g_anchors);
            CHECK_MSG(gr.has_value(), "Grammar failed for program " + std::to_string(p));
            if (gr) {
                CHECK(gr->nodes.size() == 4u && gr->edges.size() == 3u && !gr->deliberate_maze_tag);
            }
        }
        // Unmet hard precondition (weak GSI = 18) must fail cleanly
        GrammarSiteContext weak_site{};
        weak_site.world_key = wk;
        weak_site.rock_gsi = 18;
        CHECK(!expand_attributed_grammar(weak_site, CulturalProgramKind::WardenFortress, g_anchors).has_value());

        // Transform preserves MotifId & provenance
        const auto& def0 = builtin_motif_catalog()[0];
        MotifInstance mi{};
        mi.motif_id = def0.id;
        mi.provenance_epoch = 10u;
        CHECK(apply_motif_transform(mi, def0, MotifTransformBit::Reoccupied, 42u));
        CHECK(mi.motif_id == def0.id && mi.provenance_epoch == 42u &&
              (mi.applied_transform_mask & static_cast<std::uint32_t>(MotifTransformBit::Reoccupied)) != 0u);
    }

    // 4.24 Phase 4 (v3.2.0): §10.3 ALG-MINE-HISTORICAL-OPT-v3 & ALG-SETTLEMENT-GROWTH-v3
    {
        using namespace generation::constructed;
        const WorldPosition mc_wp = *offset_world_position(WorldPosition{}, Vec3Mm{32'768, -140'000, 65'536});
        const auto mp3 = plan_historical_mine_v3(gctx, ChunkCoord3D{1, -4, 2}, mc_wp);
        CHECK(mp3.estimated_blocks.size() == 18u && mp3.canonical_extraction_order.size() == 18u);
        for (std::size_t k = 1u; k < mp3.canonical_extraction_order.size(); ++k) {
            const auto& prev_b = mp3.estimated_blocks[mp3.canonical_extraction_order[k - 1u]].block;
            const auto& cur_b = mp3.estimated_blocks[mp3.canonical_extraction_order[k]].block;
            CHECK(prev_b.net_profit_j >= cur_b.net_profit_j);
        }
        for (const auto& eb : mp3.estimated_blocks) {
            CHECK(eb.haulage_grade_q16 <= 5'243);
        }

        world::SpatialAnchorChannel c_anchors{};
        const auto wid = derive_stable_id(wk, "ISLWE/WORLD", {}, 0u);
        auto city = grow_settlement_epochs(wk, wid, ChunkCoord3D{0, 0, 1}, Vec3Mm{0, 0, 0}, world::CultureId::Delver,
                                           c_anchors, 8u, true, 4'200, Vec3Mm{65536, 0, 0});
        CHECK(city.districts.size() == 8u && city.epochs_completed == 8u && city.bridson_candidates_generated >= 8u);
        CHECK(city.hydraulics.has_arched_bridge && city.hydraulics.bridge_perpendicular_to_river &&
              city.hydraulics.has_sluice_gate && city.hydraulics.has_inverted_u_siphon &&
              city.hydraulics.has_undershot_waterwheel);
        std::array<bool, 8> seen_dist{};
        for (std::size_t i = 0; i < city.districts.size(); ++i) {
            seen_dist[static_cast<std::size_t>(city.districts[i].kind)] = true;
            for (std::size_t j = i + 1u; j < city.districts.size(); ++j) {
                CHECK(!city.districts[i].bounds.intersects(city.districts[j].bounds));
            }
        }
        for (bool ok : seen_dist)
            CHECK(ok);
        const std::uint32_t orig_motif = city.districts[0].motif.motif_id;
        CHECK(reoccupy_settlement_epoch(city, wk, world::CultureId::Deepfolk, 99u));
        CHECK(city.districts[0].motif.motif_id == orig_motif &&
              city.districts[0].motif.culture == world::CultureId::Deepfolk &&
              (city.districts[0].motif.applied_transform_mask &
               static_cast<std::uint32_t>(MotifTransformBit::Reoccupied)) != 0u);
    }

    // 4.25 Phase 4 (v3.2.0): §16.3 Seeded Verification Scenes S02 WEAVE (seed 21002) & S03 KARST (seed 21003)
    {
        // --- S02 WEAVE (seed 21002) ---
        // Three 3 m (r = 1,500 mm) tunnels at elevations 0 m, +5 m, +10 m; 2 grade-separated crossings,
        // vertical shaft, ramp, genuine 1 m arched bridge via SdfGraph::add_subtract, crossing the
        // negative-coordinate x = 0 Macro/Region seam with 0 ULP SurfaceNet continuity.
        const Seed128 s02_seed = seed128_from_u64(21002ull, 0ull);
        const auto s02_wk = derive_world_key(s02_seed);
        {
            generation::geology::GeologyContext s02_gctx{};
            s02_gctx.world_key = s02_wk;
            const auto s02_rneg = generation::speleogenesis::generate_regional_cave_network(
                s02_gctx, generation::speleogenesis::RegionCoord{-1, -1, 0}, 2u);
            const auto s02_rpos = generation::speleogenesis::generate_regional_cave_network(
                s02_gctx, generation::speleogenesis::RegionCoord{0, -1, 0}, 2u);
            CHECK_MSG(s02_rneg.has_value() && s02_rpos.has_value(),
                      "S02: adjacent Regions (-1,-1,0) and (0,-1,0) must generate under seed 21002");
            if (s02_rneg && s02_rpos) {
                const auto& p_neg = s02_rneg->region_face_portals[1];
                const auto& p_pos = s02_rpos->region_face_portals[0];
                CHECK_MSG(p_neg.center == p_pos.center && p_neg.radius_mm == p_pos.radius_mm &&
                              p_neg.flow_contract.water_flow_mL_s == p_pos.flow_contract.water_flow_mL_s &&
                              p_neg.flow_contract.air_flow_mL_s == p_pos.flow_contract.air_flow_mL_s,
                          "S02: x=0 Region(-1,-1,0)+X vs Region(0,-1,0)-X portals and flow contracts must match");
            }
        }
        {
            std::vector<generation::speleogenesis::PassageFeature3D> s02_nway_in(2);
            s02_nway_in[0].feature_id = 1u;
            s02_nway_in[0].p0_mm = Vec3Mm{0, 0, 12'000};
            s02_nway_in[0].p1_mm = Vec3Mm{20'000, 0, 12'000};
            s02_nway_in[0].radius_mm = 1'500;
            s02_nway_in[0].res_priority = 2u;
            s02_nway_in[1].feature_id = 2u;
            s02_nway_in[1].p0_mm = Vec3Mm{10'000, 1'000, 2'000};
            s02_nway_in[1].p1_mm = Vec3Mm{10'000, 1'000, 22'000};
            s02_nway_in[1].radius_mm = 1'500;
            s02_nway_in[1].res_priority = 1u;
            const auto s02_nw = generation::speleogenesis::resolve_nway_encounters(
                s02_wk, s02_nway_in, AabbMm{Vec3Mm{-10'000, -4'000, 0}, Vec3Mm{26'000, 14'000, 24'000}},
                generation::speleogenesis::canonical_vertical_profile(2u), 128, 0, 8u);
            CHECK_MSG(s02_nw.converged && !s02_nw.resolutions.empty() &&
                          s02_nw.resolutions[0].disposition ==
                              generation::speleogenesis::EncounterDisposition::GradeSeparate &&
                          s02_nw.resolutions[0].resolved_clearance_mm >= 2'400LL,
                      "S02: ALG-05 must enforce >= 2,400 mm grade separation on crossing");
        }

        geometry::SdfGraph g_s02;
        std::vector<std::uint32_t> voids;
        auto add_cyl = [&](Vec3Mm a, Vec3Mm b, std::int32_t rad_mm) {
            voids.push_back(g_s02.add_capsule(a, b, rad_mm, rad_mm));
        };
        // Level 0 m (y = 0 mm): E-W tunnel crossing negative seam x = 0 (-8,000 .. +24,000 mm)
        add_cyl(Vec3Mm{-8'000, 0, 12'000}, Vec3Mm{24'000, 0, 12'000}, 1'500);
        // Level +5 m (y = 5,000 mm -> septum 5000 - 3000 = 2000 mm solid): N-S tunnel crossing above Level 0 m
        add_cyl(Vec3Mm{10'000, 5'000, 2'000}, Vec3Mm{10'000, 5'000, 22'000}, 1'500);
        // Level +10 m (y = 10,000 mm -> septum 5000 - 3000 = 2000 mm solid): E-W tunnel crossing above Level +5 m
        add_cyl(Vec3Mm{2'000, 10'000, 12'000}, Vec3Mm{24'000, 10'000, 12'000}, 1'500);
        // Vertical PitchShaft connecting all three elevations cleanly at x=22,000, z=12,000 (radius 1,500 mm)
        add_cyl(Vec3Mm{22'000, 0, 12'000}, Vec3Mm{22'000, 10'000, 12'000}, 1'500);
        // Sloped ramp connecting Level 0 m (4,000, 0, 12,000) to Level +5 m (10,000, 5,000, 19,000)
        add_cyl(Vec3Mm{4'000, 0, 12'000}, Vec3Mm{10'000, 5'000, 19'000}, 1'500);
        // Side chamber housing genuine 1 m-wide arched bridge connected to Level +5 m at (10,000, 5,000, 4,000)
        {
            const std::uint32_t bridge_chamber =
                g_s02.add_box(Vec3Mm{6'800, 4'850, 4'000}, Vec3Mm{3'600, 2'350, 2'200});
            const std::uint32_t bridge_block =
                g_s02.add_box(Vec3Mm{6'500, 3'400, 4'000}, Vec3Mm{3'200, 900, 500}); // 1,000 mm wide (z in 3500..4500)
            const std::uint32_t arch_under =
                g_s02.add_ellipsoid(Vec3Mm{6'500, 2'500, 4'000}, Vec3Mm{2'300, 1'100, 800});
            const std::uint32_t bridge_solid = g_s02.add_subtract(bridge_block, arch_under);
            voids.push_back(g_s02.add_subtract(bridge_chamber, bridge_solid));
        }

        std::uint32_t root_s02 = voids[0];
        for (std::size_t vi = 1u; vi < voids.size(); ++vi) {
            root_s02 = g_s02.add_union(root_s02, voids[vi]);
        }
        auto s02_sdf_mm = [&](Vec3Mm p) -> std::int64_t {
            // Domain outer walls at x in [-8000, 24000], y in [-2500, 12500], z in [0, 24000]
            if (p.x < -8'000LL || p.x > 24'000LL || p.y < -2'500LL || p.y > 12'500LL || p.z < 1'000LL ||
                p.z > 23'000LL) {
                return -2'000LL;
            }
            return g_s02.evaluate_mm(root_s02, p);
        };

        // 1) Verify N-way separation septa, 1 m arched bridge geometry, & zero accidental SDF leaks!
        CHECK_MSG(s02_sdf_mm(Vec3Mm{10'000, 2'500, 12'000}) < -800LL, "S02: 0m/5m crossing septum breached!");
        CHECK_MSG(s02_sdf_mm(Vec3Mm{10'000, 7'500, 12'000}) < -800LL, "S02: 5m/10m crossing septum breached!");
        CHECK_MSG(s02_sdf_mm(Vec3Mm{6'500, 3'950, 4'000}) < -200LL, "S02: 1 m arched bridge deck must be solid (<0)!");
        CHECK_MSG(s02_sdf_mm(Vec3Mm{6'500, 5'200, 4'000}) > 500LL, "S02: walkway above 1 m bridge must be open void!");
        CHECK_MSG(s02_sdf_mm(Vec3Mm{6'500, 3'950, 5'200}) > 500LL, "S02: side chamber beside 1 m bridge must be void!");
        CHECK_MSG(s02_sdf_mm(Vec3Mm{6'500, 2'900, 4'000}) > 200LL,
                  "S02: arch opening underneath 1 m bridge must be open void!");
        // Negative-coordinate Region/Macro seam rebasing continuity check
        WorldPosition wp_neg{};
        wp_neg.macro = MacroCoord{-1, -1, -1};
        wp_neg.cell = CellCoord{kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1, kCellsPerMacroAxis - 1};
        wp_neg.local_mm = LocalMillimeters{kCellExtentMm - 1'000, kCellExtentMm - 1'000, kCellExtentMm - 1'000};
        const auto wp_pos_cross = *offset_world_position(wp_neg, Vec3Mm{2'000, 2'000, 2'000});
        CHECK(wp_pos_cross.macro == (MacroCoord{0, 0, 0}));

        // Integrated x = 0 seam SurfaceNet extraction across Chunk(-1,0,0) and Chunk(0,0,0) + full-domain enclosure
        auto s02_field_m = [&](Vec3Mm p) -> float { return static_cast<float>(s02_sdf_mm(p)) * 0.001f; };
        const AabbMm s02_dom{Vec3Mm{-10'240, -4'096, -2'048}, Vec3Mm{26'624, 14'336, 26'624}};
        const auto s02_mesh_neg = geometry::extract_surface_grid(
            ChunkCoord3D{-1, 0, 0}, Vec3Mm{-32'768, -4'096, -4'096}, 32, 1'024LL, 0u, s02_field_m);
        const auto s02_mesh_pos = geometry::extract_surface_grid(ChunkCoord3D{0, 0, 0}, Vec3Mm{0, -4'096, -4'096}, 32,
                                                                 1'024LL, 0u, s02_field_m);
        CHECK(!s02_mesh_neg.vertices.empty() && !s02_mesh_pos.vertices.empty());
        {
            using SeamVertKey = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>;
            std::vector<SeamVertKey> b_neg, b_pos;
            for (const auto& v : s02_mesh_neg.vertices) {
                if (v.x >= 31.743f && v.x <= 32.769f) {
                    b_neg.emplace_back(std::bit_cast<std::uint32_t>(v.x), std::bit_cast<std::uint32_t>(v.y),
                                       std::bit_cast<std::uint32_t>(v.z));
                }
            }
            for (const auto& v : s02_mesh_pos.vertices) {
                if (v.x >= -1.025f && v.x <= 0.001f) {
                    b_pos.emplace_back(std::bit_cast<std::uint32_t>(v.x + 32.768f), std::bit_cast<std::uint32_t>(v.y),
                                       std::bit_cast<std::uint32_t>(v.z));
                }
            }
            std::sort(b_neg.begin(), b_neg.end());
            std::sort(b_pos.begin(), b_pos.end());
            CHECK_MSG(!b_neg.empty() && b_neg == b_pos,
                      "S02: x=0 negative-coordinate seam vertices must match with 0 ULP");
        }
        const auto s02_mesh_full = geometry::extract_surface_grid(
            ChunkCoord3D{0, 0, 0}, Vec3Mm{-10'240, -4'096, -2'048}, 36, 1'024LL, 0u, s02_field_m);
        const auto s02_rep = geometry::verify_mesh_manifold_and_enclosure(s02_mesh_full, s02_dom, {}, true);
        CHECK_MSG(s02_rep.ok() && s02_rep.unexpected_leaks == 0u, "S02 WEAVE mesh enclosure reported unexpected leak!");

        // 2) Exhaustive multi-pair 3D nav vs conservative 512 mm BFS flood-fill parity matrix
        const std::uint8_t s02_caps = cap_walk | cap_climb;
        auto flood_reaches = [&](Vec3Mm start_mm, Vec3Mm goal_mm) -> bool {
            constexpr std::int64_t kCell = 512LL;
            constexpr std::int64_t kBaseX = -10'240LL; // -20 * 512
            constexpr std::int64_t kBaseY = -4'096LL;  //  -8 * 512
            auto to_idx = [](Vec3Mm p) -> std::array<int, 3> {
                return {static_cast<int>(floor_div(p.x - kBaseX, kCell)),
                        static_cast<int>(floor_div(p.y - kBaseY, kCell)), static_cast<int>(floor_div(p.z, kCell))};
            };
            const int nx = 72, ny = 36, nz = 48;
            const auto unx = static_cast<std::size_t>(nx);
            const auto uny = static_cast<std::size_t>(ny);
            const auto unz = static_cast<std::size_t>(nz);
            auto lin = [&](int x, int y, int z) -> std::size_t {
                return (static_cast<std::size_t>(y) * unz + static_cast<std::size_t>(z)) * unx +
                       static_cast<std::size_t>(x);
            };
            std::vector<bool> seen(unx * uny * unz, false);
            const auto st_i = to_idx(start_mm);
            const auto gl_i = to_idx(goal_mm);
            if (st_i[0] < 0 || st_i[0] >= nx || st_i[1] < 0 || st_i[1] >= ny || st_i[2] < 0 || st_i[2] >= nz ||
                gl_i[0] < 0 || gl_i[0] >= nx || gl_i[1] < 0 || gl_i[1] >= ny || gl_i[2] < 0 || gl_i[2] >= nz) {
                return false;
            }
            const Vec3Mm st_c{kBaseX + st_i[0] * kCell + kCell / 2, kBaseY + st_i[1] * kCell + kCell / 2,
                              st_i[2] * kCell + kCell / 2};
            const Vec3Mm gl_c{kBaseX + gl_i[0] * kCell + kCell / 2, kBaseY + gl_i[1] * kCell + kCell / 2,
                              gl_i[2] * kCell + kCell / 2};
            if (s02_sdf_mm(st_c) <= 200LL || s02_sdf_mm(gl_c) <= 200LL) return false;
            std::vector<std::array<int, 3>> q;
            q.push_back(st_i);
            seen[lin(st_i[0], st_i[1], st_i[2])] = true;
            static constexpr std::array<std::array<int, 3>, 6> kD = {
                {{{1, 0, 0}}, {{-1, 0, 0}}, {{0, 1, 0}}, {{0, -1, 0}}, {{0, 0, 1}}, {{0, 0, -1}}}};
            for (std::size_t qi = 0; qi < q.size(); ++qi) {
                const auto c = q[qi];
                if (c == gl_i) return true;
                for (const auto& d : kD) {
                    const int cx = c[0] + d[0], cy = c[1] + d[1], cz = c[2] + d[2];
                    if (cx < 0 || cx >= nx || cy < 0 || cy >= ny || cz < 0 || cz >= nz) continue;
                    if (seen[lin(cx, cy, cz)]) continue;
                    const Vec3Mm wp{kBaseX + cx * kCell + kCell / 2, kBaseY + cy * kCell + kCell / 2,
                                    cz * kCell + kCell / 2};
                    if (s02_sdf_mm(wp) > 200LL) {
                        seen[lin(cx, cy, cz)] = true;
                        q.push_back({cx, cy, cz});
                    }
                }
            }
            return false;
        };
        const std::array<Vec3Mm, 6> s02_open_pts = {
            Vec3Mm{-4'000, 0, 12'000},      Vec3Mm{4'000, 0, 12'000},      Vec3Mm{10'000, 5'000, 12'000},
            Vec3Mm{12'000, 10'000, 12'000}, Vec3Mm{22'000, 5'000, 12'000}, Vec3Mm{6'500, 5'200, 4'000},
        };
        for (std::size_t ia = 0; ia < s02_open_pts.size(); ++ia) {
            for (std::size_t ib = ia + 1; ib < s02_open_pts.size(); ++ib) {
                const auto np = navigation::NavigationRuntime::find_local_path_3d(
                    s02_open_pts[ia], s02_open_pts[ib], s02_caps, s02_sdf_mm, -1'000'000LL, 4096u);
                const bool fl = flood_reaches(s02_open_pts[ia], s02_open_pts[ib]);
                CHECK_MSG(np.found && fl && np.found == fl,
                          "S02: 3D nav and flood-fill disagree on reachable weave pair");
            }
        }
        const std::array<Vec3Mm, 3> s02_sealed_pts = {
            Vec3Mm{-2'000, 10'000, 4'000},
            Vec3Mm{10'000, 2'500, 12'000},
            Vec3Mm{6'500, 3'950, 4'000},
        };
        for (const auto& sp_pt : s02_sealed_pts) {
            const auto np = navigation::NavigationRuntime::find_local_path_3d(s02_open_pts[1], sp_pt, s02_caps,
                                                                              s02_sdf_mm, -1'000'000LL, 512u);
            const bool fl = flood_reaches(s02_open_pts[1], sp_pt);
            CHECK_MSG(!np.found && !fl, "S02: sealed exterior/septum/solid-deck point must be unreachable");
        }

        // --- S03 KARST (seed 21003) ---
        // Real 300 m piezometric karst network (vadose -> keyhole -> phreatic) + all 8 speleothem classes
        // realized through runtime InfiniteWorldStreamer SDF + extracted chunk meshes (0 floating geometry)
        const Seed128 s03_seed = seed128_from_u64(21003ull, 0ull);
        const auto s03_wk = derive_world_key(s03_seed);
        generation::geology::GeologyContext s03_gctx{};
        s03_gctx.world_key = s03_wk;
        constexpr generation::speleogenesis::RegionCoord kS03KarstRegion{0, -1, 1};
        constexpr std::size_t kS03VadosePhreaticEdgeIdx = 66u;
        const auto s03_rnet = generation::speleogenesis::generate_regional_cave_network(s03_gctx, kS03KarstRegion, 2u);
        CHECK_MSG(s03_rnet.has_value() && s03_rnet->edges.size() > kS03VadosePhreaticEdgeIdx,
                  "S03: expected regional piezometric karst network at pinned Region(0,-1,1)");
        bool saw_vadose = false, saw_keyhole = false, saw_phreatic = false;
        if (s03_rnet && s03_rnet->edges.size() > kS03VadosePhreaticEdgeIdx) {
            std::int64_t min_x = 1LL << 60, max_x = -(1LL << 60);
            std::int64_t min_z = 1LL << 60, max_z = -(1LL << 60);
            for (const auto& nd : s03_rnet->nodes) {
                min_x = std::min(min_x, nd.region_local_mm.x);
                max_x = std::max(max_x, nd.region_local_mm.x);
                min_z = std::min(min_z, nd.region_local_mm.z);
                max_z = std::max(max_z, nd.region_local_mm.z);
            }
            CHECK_MSG((max_x - min_x) >= 300'000LL || (max_z - min_z) >= 300'000LL,
                      "S03: regional karst network must span >= 300 m");
            const auto& ed = s03_rnet->edges[kS03VadosePhreaticEdgeIdx];
            const Vec3Mm pa = s03_rnet->nodes[ed.a].region_local_mm;
            const Vec3Mm pb = s03_rnet->nodes[ed.b].region_local_mm;
            for (int s = 0; s <= 16; ++s) {
                const Vec3Mm delta{((pb.x - pa.x) * s) / 16, ((pb.y - pa.y) * s) / 16, ((pb.z - pa.z) * s) / 16};
                const WorldPosition wp = *offset_world_position(s03_rnet->nodes[ed.a].pos, delta);
                const auto gs = generation::geology::sample_geology(s03_gctx, wp, false);
                const auto kcs = generation::speleogenesis::sample_cave(s03_gctx, wp, gs);
                if (kcs.process == generation::speleogenesis::CaveProcess::VadoseKarst) saw_vadose = true;
                if (kcs.process == generation::speleogenesis::CaveProcess::EpiphreaticKeyhole) saw_keyhole = true;
                if (kcs.process == generation::speleogenesis::CaveProcess::PhreaticConduit) saw_phreatic = true;
            }
        }
        CHECK_MSG(saw_vadose && saw_keyhole && saw_phreatic,
                  "S03: real s03_rnet corridor sampled with sample_geology must traverse Vadose->Keyhole->Phreatic");

        runtime::InfiniteWorldStreamer s03_streamer(s03_seed, 1u, 16u, 320u);
        std::array<bool, 8> seen_s03_speleo{};
        std::array<bool, 4> seen_s03_mats{}; // 0:mat4, 1:mat7, 2:mat10, 3:mat12
        std::size_t checked_s03_roots = 0u;
        std::size_t verified_s03_meshes = 0u;
        auto inspect_s03_chunk = [&](runtime::InfiniteWorldStreamer& st_ref, const ChunkCoord3D& cc) {
            const auto sp_plan = st_ref.ensure_plan(cc.x, cc.y, cc.z);
            if (!sp_plan || sp_plan->speleothems.empty()) return;
            for (const auto& sp : sp_plan->speleothems) {
                ++checked_s03_roots;
                const float d_anchor_host = st_ref.eval_world_sdf_global_mm(sp.anchor_mm, nullptr, false);
                CHECK_MSG(d_anchor_host < 0.0f, "S03: speleothem anchor_mm floats outside host rock (no-speleo SDF=" +
                                                    std::to_string(d_anchor_host) + ")!");
                if (sp.dual_socket_grounded) {
                    const float d_far_host = st_ref.eval_world_sdf_global_mm(sp.far_socket_mm, nullptr, false);
                    CHECK_MSG(d_far_host < 0.0f,
                              "S03: dual-socket speleothem far_socket_mm floats outside host rock (no-speleo SDF=" +
                                  std::to_string(d_far_host) + ")!");
                }
                seen_s03_speleo[static_cast<std::size_t>(sp.kind)] = true;
            }
            if (sp_plan->solid_speleothems.empty()) return;
            {
                const auto mesh = st_ref.build_chunk_mesh(cc.x, cc.y, cc.z, 0u);
                CHECK_MSG(!mesh.vertices.empty() && !mesh.indices.empty(), "S03: speleothem chunk produced empty mesh");
                for (const auto& v : mesh.vertices) {
                    CHECK(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z));
                }
                ++verified_s03_meshes;
            }
            for (const auto& cap : sp_plan->solid_speleothems) {
                const Vec3Mm p_a{cc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(cap.ax * 1000.0)),
                                 cc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(cap.ay * 1000.0)),
                                 cc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(cap.az * 1000.0))};
                const Vec3Mm p_m{
                    cc.x * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (cap.ax + cap.bx) * 1000.0)),
                    cc.y * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (cap.ay + cap.by) * 1000.0)),
                    cc.z * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (cap.az + cap.bz) * 1000.0))};
                const double t_exp = (cap.mat_id == 4u) ? 0.50 : 0.80;
                const Vec3Mm p_body{
                    cc.x * kChunkExtentMm +
                        static_cast<std::int64_t>(std::llround((cap.ax + (cap.bx - cap.ax) * t_exp) * 1000.0)),
                    cc.y * kChunkExtentMm +
                        static_cast<std::int64_t>(std::llround((cap.ay + (cap.by - cap.ay) * t_exp) * 1000.0)),
                    cc.z * kChunkExtentMm +
                        static_cast<std::int64_t>(std::llround((cap.az + (cap.bz - cap.az) * t_exp) * 1000.0))};
                std::uint16_t body_mat = 0u;
                CHECK_MSG(st_ref.eval_world_sdf_global_mm(p_a, nullptr, false) < 0.0f,
                          "S03: runtime speleothem anchor floats above host-rock SDF!");
                CHECK_MSG(st_ref.eval_world_sdf_global_mm(p_m) < 0.0f,
                          "S03: runtime speleothem midpoint must be solid (<0)!");
                CHECK_MSG(st_ref.eval_world_sdf_global_mm(p_body, &body_mat) < 0.0f,
                          "S03: runtime speleothem exposed body must be solid (<0)!");
                if (body_mat == cap.mat_id) {
                    if (body_mat == 4u) seen_s03_mats[0] = true;
                    if (body_mat == 7u) seen_s03_mats[1] = true;
                    if (body_mat == 10u) seen_s03_mats[2] = true;
                    if (body_mat == 12u) seen_s03_mats[3] = true;
                }
            }
        };
        static constexpr std::array<ChunkCoord3D, 8> kS03KarstChunks = {
            ChunkCoord3D{-1, -1, -1}, ChunkCoord3D{0, -1, -1}, ChunkCoord3D{1, -1, -1}, ChunkCoord3D{-1, -1, 0},
            ChunkCoord3D{0, -1, 0},   ChunkCoord3D{1, -1, 0},  ChunkCoord3D{0, -1, 1},  ChunkCoord3D{0, -2, 1},
        };
        for (const auto& cc : kS03KarstChunks) {
            inspect_s03_chunk(s03_streamer, cc);
        }
        static constexpr MacroCoord kS03IceMacro{-12, 0, 0};
        static constexpr ChunkCoord3D kS03IceChunk{-4, 0, -4};
        {
            WorldPosition wp_ice{};
            wp_ice.macro = kS03IceMacro;
            wp_ice.cell = CellCoord{0, 0, 0};
            CHECK_MSG(generation::geology::sample_province(s03_gctx, wp_ice).lithology ==
                          generation::geology::LithologyClass::CryoGlacialShelf,
                      "S03: pinned CryoGlacialShelf macro (-12,0,0) must classify as CryoGlacialShelf");
            runtime::InfiniteWorldStreamer ice_st(s03_seed, 1u, 16u, 320u);
            ice_st.shift_macro(kS03IceMacro.x, kS03IceMacro.y, kS03IceMacro.z, false);
            inspect_s03_chunk(ice_st, kS03IceChunk);
        }
        for (std::size_t c = 0; c < 8u; ++c) {
            CHECK_MSG(seen_s03_speleo[c], "S03 KARST missing speleothem class " + std::to_string(c));
        }
        CHECK_MSG(seen_s03_mats[0] && seen_s03_mats[1] && seen_s03_mats[2] && seen_s03_mats[3],
                  "S03: expected all 4 speleothem material IDs (4,7,10,12) on exposed world SDF: m4=" +
                      std::to_string(seen_s03_mats[0]) + " m7=" + std::to_string(seen_s03_mats[1]) +
                      " m10=" + std::to_string(seen_s03_mats[2]) + " m12=" + std::to_string(seen_s03_mats[3]));
        CHECK(checked_s03_roots >= 40u && verified_s03_meshes >= 4u);
    }

    // 4.24 Phase 4 Catch-Up (v3.2.1): Part 5 Complete Conformance Suite (5.1-R1..R3, ALG-01..03, Stress Consumers,
    // Glacial Ice mu = 0.08 Physics & Runtime Wiring)
    {
        using namespace generation::geology;
        using namespace generation::speleogenesis;

        // A. 5.1-R3 & 5.1-R2a: Exact 6 DepthRegime canonical names, GeologicAgeYears & T(Y) geothermal law
        CHECK(std::string(depth_regime_name(DepthRegime::EpikarstVadose)) ==
              "Epikarst, Cryo-Permafrost & Vadose Threshold");
        CHECK(std::string(depth_regime_name(DepthRegime::EpiphreaticKarstCoal)) == "Epiphreatic Karst & Coal Measures");
        CHECK(std::string(depth_regime_name(DepthRegime::DeepPhreaticHypogene)) ==
              "Deep Phreatic & Hypogene Sulfuric Belt");
        CHECK(std::string(depth_regime_name(DepthRegime::MesothermalSkarn)) ==
              "Mesothermal Metamorphic & Skarn Aureole");
        CHECK(std::string(depth_regime_name(DepthRegime::CratonicRadiolytic)) ==
              "Cratonic High-Stress & Radiolytic Basement");
        CHECK(std::string(depth_regime_name(DepthRegime::AbyssalUltramafic)) == "Abyssal Ultramafic & Magmatic Root");
        static_assert(std::is_same_v<decltype(ProvinceSample::age), GeologicAgeYears>);

        const auto prov0 = sample_province(gctx, WorldPosition{});
        for (const std::int64_t y_probe : {+50'000LL, 0LL, -200'000LL, -1'200'000LL, -5'000'000LL}) {
            const auto wp_t = *offset_world_position(WorldPosition{}, Vec3Mm{0LL, y_probe, 0LL});
            const auto g_t = sample_geology(gctx, wp_t, false);
            const std::int64_t depth_m = std::max<std::int64_t>(0LL, -y_probe / 1000LL);
            const std::int64_t expected_mK =
                static_cast<std::int64_t>(g_t.province.surface_datum_temp_mK) +
                depth_m * static_cast<std::int64_t>(g_t.province.geothermal_grad_mK_per_m) +
                static_cast<std::int64_t>(g_t.intrusion.thermal_plume_mK);
            CHECK(static_cast<std::int64_t>(g_t.temperature_mK) == expected_mK);
        }

        // Fractional-meter floor(-Y_mm / 1000), explicit nonzero plume / multi-pluton max, & extreme-depth clamp
        // (5.1-R3b)
        {
            const std::array<IntrusionSample, 0> no_pl{};
            const std::array<FaultRecord, 0> no_fl{};
            for (const auto& [y_mm, exp_dm] : std::array<std::pair<std::int64_t, std::int64_t>, 4>{
                     {{+999LL, 0LL}, {-999LL, 0LL}, {-1'000LL, 1LL}, {-1'001LL, 1LL}}}) {
                const auto wp_f = *offset_world_position(WorldPosition{}, Vec3Mm{0LL, y_mm, 0LL});
                const auto gf = sample_geology_with_macro(gctx, wp_f, prov0, no_pl, no_fl, false);
                const std::int64_t exp_t = static_cast<std::int64_t>(prov0.surface_datum_temp_mK) +
                                           exp_dm * static_cast<std::int64_t>(prov0.geothermal_grad_mK_per_m);
                CHECK(static_cast<std::int64_t>(gf.temperature_mK) == exp_t);
            }
            const auto wp_1k = *offset_world_position(WorldPosition{}, Vec3Mm{0LL, -10'000LL, 0LL});
            const auto g_base = sample_geology_with_macro(gctx, wp_1k, prov0, no_pl, no_fl, false);
            IntrusionSample p1{}, p2{}, p3{};
            p1.present = p2.present = p3.present = true;
            p1.thermal_plume_mK = 3'000;
            p2.thermal_plume_mK = 18'000;
            p3.thermal_plume_mK = 9'000;
            const std::array<IntrusionSample, 3> pls{{p1, p2, p3}};
            const auto g_pl = sample_geology_with_macro(gctx, wp_1k, prov0, pls, no_fl, false);
            CHECK(g_pl.temperature_mK == g_base.temperature_mK + 18'000);

            const WorldPosition wp_deep{MacroCoord{0, -40, 0}, CellCoord{0, 0, 0}, LocalMillimeters{0, 0, 0}};
            const auto g_deep = sample_geology_with_macro(gctx, wp_deep, prov0, no_pl, no_fl, false);
            CHECK(g_deep.temperature_mK == std::numeric_limits<std::int32_t>::max());
        }

        // B. 5.1-R1 / ALG-01: "ISLWE/GEO/VORONOI", topological Voronoi neighbor_edges, dominant_crustal_regime,
        // reciprocal adjacency, runtime propagation & (dist_sq_mm ASC, site_id ASC) tie-break
        {
            CHECK(prov0.neighbor_edge_count >= 6u &&
                  prov0.neighbor_edge_count <= ProvinceSample::kMaxProvinceNeighbors);
            for (std::size_t i = 0; i < prov0.neighbor_edge_count; ++i) {
                CHECK(prov0.neighbor_edges[i].neighbor_id != prov0.id);
                CHECK(prov0.neighbor_edges[i].boundary_dist_mm >= 0);
                CHECK(prov0.neighbor_edges[i].face_midpoint_dist_mm > 0);
                if (i > 0u) {
                    CHECK(prov0.neighbor_edges[i].boundary_dist_mm >= prov0.neighbor_edges[i - 1u].boundary_dist_mm);
                }
                for (std::size_t j = i + 1u; j < prov0.neighbor_edge_count; ++j) {
                    CHECK(prov0.neighbor_edges[i].neighbor_id != prov0.neighbor_edges[j].neighbor_id);
                }
            }

            // Reciprocal topological Voronoi face adjacency: nearest Voronoi face neighbor lists prov0.id back
            const auto nb_macro = prov0.neighbor_edges[0].neighbor_macro;
            const Vec3Mm nb_site = sample_province_site_local_mm(gctx, nb_macro, nullptr);
            const WorldPosition wp_nb{nb_macro,
                                      CellCoord{static_cast<std::int32_t>(nb_site.x / kCellExtentMm),
                                                static_cast<std::int32_t>(nb_site.y / kCellExtentMm),
                                                static_cast<std::int32_t>(nb_site.z / kCellExtentMm)},
                                      LocalMillimeters{static_cast<std::int32_t>(nb_site.x % kCellExtentMm),
                                                       static_cast<std::int32_t>(nb_site.y % kCellExtentMm),
                                                       static_cast<std::int32_t>(nb_site.z % kCellExtentMm)}};
            const auto prov_nb = sample_province(gctx, wp_nb);
            CHECK(prov_nb.id == prov0.neighbor_edges[0].neighbor_id);
            bool recip_found = false;
            for (std::size_t i = 0; i < prov_nb.neighbor_edge_count; ++i) {
                if (prov_nb.neighbor_edges[i].neighbor_id == prov0.id) {
                    recip_found = true;
                    break;
                }
            }
            CHECK_MSG(recip_found, "Topological Voronoi adjacency must be reciprocal across shared face");

            // Full reciprocity across ALL neighbor_edges (not just [0]) & neighbor_id ASC tie-break on equal dist
            // (5.1-R1b)
            bool all_recip = true;
            for (std::size_t ei = 1u; ei < prov0.neighbor_edge_count; ++ei) {
                const auto& nb_edge = prov0.neighbor_edges[ei];
                if (nb_edge.boundary_dist_mm == prov0.neighbor_edges[ei - 1u].boundary_dist_mm) {
                    CHECK(prov0.neighbor_edges[ei - 1u].neighbor_id < nb_edge.neighbor_id);
                }
                const Vec3Mm ns = sample_province_site_local_mm(gctx, nb_edge.neighbor_macro, nullptr);
                const WorldPosition wpn{nb_edge.neighbor_macro,
                                        CellCoord{static_cast<std::int32_t>(ns.x / kCellExtentMm),
                                                  static_cast<std::int32_t>(ns.y / kCellExtentMm),
                                                  static_cast<std::int32_t>(ns.z / kCellExtentMm)},
                                        LocalMillimeters{static_cast<std::int32_t>(ns.x % kCellExtentMm),
                                                         static_cast<std::int32_t>(ns.y % kCellExtentMm),
                                                         static_cast<std::int32_t>(ns.z % kCellExtentMm)}};
                const auto pn = sample_province(gctx, wpn);
                bool back = false;
                for (std::size_t j = 0u; j < pn.neighbor_edge_count; ++j) {
                    if (pn.neighbor_edges[j].neighbor_id == prov0.id) {
                        back = true;
                        break;
                    }
                }
                if (!back) all_recip = false;
            }
            CHECK_MSG(all_recip, "Every Voronoi neighbor_edge must be reciprocal");

            // Province-level invariance inside a single Voronoi cell (dominant_crustal_regime & neighbor topology)
            const Vec3Mm s0_site = sample_province_site_local_mm(gctx, MacroCoord{0, 0, 0}, nullptr);
            const WorldPosition wp_s0{MacroCoord{},
                                      CellCoord{static_cast<std::int32_t>(s0_site.x / kCellExtentMm),
                                                static_cast<std::int32_t>(s0_site.y / kCellExtentMm),
                                                static_cast<std::int32_t>(s0_site.z / kCellExtentMm)},
                                      LocalMillimeters{static_cast<std::int32_t>(s0_site.x % kCellExtentMm),
                                                       static_cast<std::int32_t>(s0_site.y % kCellExtentMm),
                                                       static_cast<std::int32_t>(s0_site.z % kCellExtentMm)}};
            const auto prov_c = sample_province(gctx, wp_s0);
            const auto wp_c2 = *offset_world_position(wp_s0, Vec3Mm{32'000LL, -45'000LL, 21'000LL});
            const auto prov_c2 = sample_province(gctx, wp_c2);
            CHECK(prov_c.id == prov_c2.id);
            CHECK(prov_c.dominant_crustal_regime == prov_c2.dominant_crustal_regime);
            CHECK(prov_c.neighbor_edge_count == prov_c2.neighbor_edge_count);
            for (std::size_t i = 0; i < prov_c.neighbor_edge_count; ++i) {
                bool matched = false;
                for (std::size_t j = 0; j < prov_c2.neighbor_edge_count; ++j) {
                    if (prov_c.neighbor_edges[i].neighbor_id == prov_c2.neighbor_edges[j].neighbor_id &&
                        prov_c.neighbor_edges[i].face_midpoint_dist_mm ==
                            prov_c2.neighbor_edges[j].face_midpoint_dist_mm) {
                        matched = true;
                        break;
                    }
                }
                CHECK(matched);
            }

            // Cover all 6 DepthRegimes as dominant_crustal_regime across a macro scan & check runtime ChunkPlan/Gcal
            std::array<bool, 6u> seen_dom_regimes{};
            for (std::int64_t mx = 0; mx < 10; ++mx) {
                for (std::int64_t mz = 0; mz < 10; ++mz) {
                    const auto ps = sample_province(
                        gctx, WorldPosition{MacroCoord{mx, 0, mz}, CellCoord{8192, 0, 8192}, LocalMillimeters{}});
                    seen_dom_regimes[static_cast<std::size_t>(ps.dominant_crustal_regime)] = true;
                }
            }
            for (std::size_t ri = 0; ri < 6u; ++ri) {
                CHECK_MSG(seen_dom_regimes[ri], "dominant_crustal_regime missing DepthRegime " + std::to_string(ri));
            }
            {
                runtime::InfiniteWorldStreamer rt_st(seed, 0u);
                world::World rt_w{};
                rt_w.Omega.world_key = gctx.world_key;
                const auto rt_cp = rt_st.ensure_plan(0, 0, 0);
                CHECK(rt_cp && rt_cp->province_neighbor_count >= 6u);
                CHECK(rt_cp->nearest_province_boundary_mm >= 0 && rt_cp->stratum_thickness_mm >= 512);
                rt_st.sync_chunk_to_world(rt_w, ChunkCoord3D{0, 0, 0});
                const auto& rt_gc = rt_w.Gcal.chunk_cache.at(ChunkCoord3D{0, 0, 0});
                CHECK(rt_gc.dominant_crustal_regime == static_cast<std::uint8_t>(rt_cp->province_dominant_regime));
                CHECK(rt_gc.province_neighbor_count == rt_cp->province_neighbor_count);
                CHECK(rt_gc.nearest_province_boundary_mm == rt_cp->nearest_province_boundary_mm);
                CHECK(rt_gc.stratum_thickness_mm == rt_cp->stratum_thickness_mm);
                CHECK(rt_gc.stratum_layer_rank == rt_cp->stratum_layer_rank);
            }

            // Recompute exact "ISLWE/GEO/VORONOI" site jitter and verify bit-identical site placement
            ProvinceId derived_id{};
            const Vec3Mm site_rel = sample_province_site_local_mm(gctx, MacroCoord{2, -1, 3}, &derived_id);
            std::array<std::uint8_t, 24> sc_v{};
            encode_i64_le(sc_v.data() + 0, 2LL);
            encode_i64_le(sc_v.data() + 8, -1LL);
            encode_i64_le(sc_v.data() + 16, 3LL);
            const auto vst = derive_philox_stream(gctx.world_key, "ISLWE/GEO/VORONOI", sc_v, 0u);
            const auto vw = philox4x32_10(vst.counter, vst.key);
            const std::int64_t half_e = kMacroExtentMm / 2LL;
            const std::int64_t qtr_e = kMacroExtentMm / 4LL;
            CHECK(site_rel.x == qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(vw[0]) * half_e) >> 32));
            CHECK(site_rel.y == qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(vw[1]) * half_e) >> 32));
            CHECK(site_rel.z == qtr_e + static_cast<std::int64_t>((static_cast<std::uint64_t>(vw[2]) * half_e) >> 32));
            CHECK(site_rel.x >= qtr_e && site_rel.x <= kMacroExtentMm - qtr_e);
            CHECK(derived_id == derive_stable_id(gctx.world_key, "ISLWE/GEO/PROVINCE-ID", sc_v, 0u));

            // Canonical tie-break (dist_sq_mm ASC, site_id ASC)
            const ProvinceId id_lo{0ull, 10ull};
            const ProvinceId id_mid{0ull, 20ull};
            const ProvinceId id_hi{0ull, 30ull};
            const std::array<VoronoiCandidate, 3> vc_fwd = {{
                {id_hi, MacroCoord{1, 0, 0}, Vec3Mm{}, WideInt128{5000ull, 0ull}},
                {id_lo, MacroCoord{0, 0, 0}, Vec3Mm{}, WideInt128{5000ull, 0ull}},
                {id_mid, MacroCoord{2, 0, 0}, Vec3Mm{}, WideInt128{5000ull, 0ull}},
            }};
            const std::array<VoronoiCandidate, 3> vc_rev = {{vc_fwd[1], vc_fwd[2], vc_fwd[0]}};
            CHECK(vc_fwd[select_nearest_voronoi_site(vc_fwd)].site_id == id_lo);
            CHECK(vc_rev[select_nearest_voronoi_site(vc_rev)].site_id == id_lo);

            // Primary dist_sq_mm precedence, WideInt128.hi limb (d2 > INT64_MAX), & site_id.hi tie-break (5.1-R1a)
            {
                const std::array<VoronoiCandidate, 2> vc_dist = {{
                    {ProvinceId{0ull, 1ull}, MacroCoord{0, 0, 0}, Vec3Mm{}, WideInt128{200ull, 0ull}},
                    {ProvinceId{99ull, 99ull}, MacroCoord{1, 0, 0}, Vec3Mm{}, WideInt128{100ull, 0ull}},
                }};
                CHECK(vc_dist[select_nearest_voronoi_site(vc_dist)].site_id == (ProvinceId{99ull, 99ull}));

                const std::array<VoronoiCandidate, 2> vc_w128_hi = {{
                    {ProvinceId{0ull, 1ull}, MacroCoord{0, 0, 0}, Vec3Mm{}, WideInt128{0ull, 2ull}},
                    {ProvinceId{0ull, 2ull}, MacroCoord{1, 0, 0}, Vec3Mm{},
                     WideInt128{std::numeric_limits<std::uint64_t>::max(), 1ull}},
                }};
                CHECK(vc_w128_hi[select_nearest_voronoi_site(vc_w128_hi)].site_id == (ProvinceId{0ull, 2ull}));

                const std::array<VoronoiCandidate, 2> vc_id_hi = {{
                    {ProvinceId{10ull, 1ull}, MacroCoord{0, 0, 0}, Vec3Mm{}, WideInt128{500ull, 3ull}},
                    {ProvinceId{2ull, 999ull}, MacroCoord{1, 0, 0}, Vec3Mm{}, WideInt128{500ull, 3ull}},
                }};
                CHECK(vc_id_hi[select_nearest_voronoi_site(vc_id_hi)].site_id == (ProvinceId{2ull, 999ull}));
            }

            // Real world equidistant bisector probe in sample_province between macro (0,0,0) and (1,0,0)
            // using pinned seed (0x9001, 13) whose midpoint sums are even so integer mm hits exact bisector.
            {
                constexpr std::uint64_t kMidpointSeedLo = 13ull;
                GeologyContext tc{};
                tc.world_key = derive_world_key(seed128_from_u64(0x9001ull, kMidpointSeedLo));
                ProvinceId id0{}, id1{};
                const Vec3Mm s0 = sample_province_site_local_mm(tc, MacroCoord{0, 0, 0}, &id0);
                const Vec3Mm s1_local = sample_province_site_local_mm(tc, MacroCoord{1, 0, 0}, &id1);
                const Vec3Mm s1{s1_local.x + kMacroExtentMm, s1_local.y, s1_local.z};
                const bool even_sums =
                    ((s0.x + s1.x) & 1LL) == 0 && ((s0.y + s1.y) & 1LL) == 0 && ((s0.z + s1.z) & 1LL) == 0;
                const Vec3Mm mid{(s0.x + s1.x) / 2LL, (s0.y + s1.y) / 2LL, (s0.z + s1.z) / 2LL};
                const auto wp_mid = *offset_world_position(WorldPosition{}, mid);
                const auto p_mid = sample_province(tc, wp_mid);
                const ProvinceId expected_min = (id0 < id1) ? id0 : id1;
                CHECK_MSG(even_sums && (p_mid.id == id0 || p_mid.id == id1),
                          "Pinned seed (0x9001, 13) must hit exact equidistant Voronoi bisector in sample_province");
                CHECK(p_mid.id == expected_min);
            }

            // Verify sample_province lets a neighboring macro win over the containing macro's own site (5.1-R1a)
            // using pinned seed (0x9002, 1).
            {
                constexpr std::uint64_t kCornerNeighborSeedLo = 1ull;
                GeologyContext tc{};
                tc.world_key = derive_world_key(seed128_from_u64(0x9002ull, kCornerNeighborSeedLo));
                ProvinceId home_id{};
                (void)sample_province_site_local_mm(tc, MacroCoord{0, 0, 0}, &home_id);
                const WorldPosition corner_wp{MacroCoord{0, 0, 0}, CellCoord{0, 0, 0}, LocalMillimeters{1, 1, 1}};
                const auto pc = sample_province(tc, corner_wp);
                CHECK_MSG(pc.id != home_id, "3x3x3 Voronoi neighbor must beat containing macro site near corner");
            }
        }

        // C. 5.1-R2: PrincipalStressTensorQ16 (s1, s2, s3, azimuth_q16) consumers in Hoek-Brown, Rockburst, &
        // Speleogenesis
        {
            world::StructuralSpan sp_lo{};
            sp_lo.rock_unit_id = 1u;
            sp_lo.gsi = 74;
            sp_lo.sigma_ci_mpa = 140;
            sp_lo.density_kg_m3 = 2700;
            sp_lo.span_mm = 10'000;
            sp_lo.arch_thickness_mm = 1'600;
            sp_lo.depth_m =
                2'600; // Borderline rockburst depth: base sigma_theta = 165.25 MPa vs 0.45*sigma_ci = 63 MPa
            sp_lo.principal_stress_s1_q16 = 52'000;
            sp_lo.principal_stress_s2_q16 = 51'000;
            sp_lo.principal_stress_s3_q16 = 50'000;

            world::StructuralSpan sp_hi = sp_lo;
            sp_hi.principal_stress_s1_q16 = 95'000;
            sp_hi.principal_stress_s2_q16 = 56'000;
            sp_hi.principal_stress_s3_q16 = 28'000;

            const std::int64_t sf_lo = simulation::structure::compute_hoek_brown_sf_q16(sp_lo);
            const std::int64_t sf_hi = simulation::structure::compute_hoek_brown_sf_q16(sp_hi);
            CHECK_MSG(sf_hi < sf_lo, "High deviatoric principal stress must reduce Hoek-Brown SF");

            // Tune sigma_ci near exact threshold where high stress bursts and low stress remains safe
            sp_lo.sigma_ci_mpa = 380; // 0.45 * 380 = 171 MPa; base theta = 165.25 MPa
            sp_hi.sigma_ci_mpa = 380;
            CHECK(!simulation::structure::check_deep_rockburst_risk(sp_lo));
            CHECK(simulation::structure::check_deep_rockburst_risk(sp_hi));

            // Dedicated sigma_2_q16 and principal_stress_azimuth_q16 sensitivity in Rock Mechanics
            world::StructuralSpan sp_s2_low = sp_hi;
            sp_s2_low.principal_stress_s1_q16 = 90'000;
            sp_s2_low.principal_stress_s2_q16 = 26'000;
            sp_s2_low.principal_stress_s3_q16 = 24'000;
            sp_s2_low.span_azimuth_q16 = 0;
            world::StructuralSpan sp_s2_high = sp_s2_low;
            sp_s2_high.principal_stress_s2_q16 = 88'000;
            CHECK_MSG(simulation::structure::compute_hoek_brown_sf_q16(sp_s2_high) >
                          simulation::structure::compute_hoek_brown_sf_q16(sp_s2_low),
                      "sigma_2_q16 intermediate confinement must strengthen Hoek-Brown SF");

            world::StructuralSpan sp_perp = sp_s2_low;
            sp_perp.principal_stress_s2_q16 = 56'000;
            world::StructuralSpan sp_aligned = sp_perp;
            sp_perp.principal_stress_azimuth_q16 = math::kHalfPiQ16;
            CHECK_MSG(simulation::structure::compute_hoek_brown_sf_q16(sp_perp) <
                          simulation::structure::compute_hoek_brown_sf_q16(sp_aligned),
                      "Transverse principal_stress_azimuth_q16 must reduce Hoek-Brown roof SF");

            sp_aligned.sigma_ci_mpa = 590; // 0.45 * 590 = 265.5 MPa (sits strictly between aligned and perp)
            sp_perp.sigma_ci_mpa = 590;
            CHECK(!simulation::structure::check_deep_rockburst_risk(sp_aligned));
            CHECK(simulation::structure::check_deep_rockburst_risk(sp_perp));

            // Speleogenesis joint penalty (s1, s2, s3, azimuth) & CaveSkeleton azimuth bias
            PrincipalStressTensorQ16 st_east{96'000, 56'000, 26'000, 0}; // Aligned along +X
            PrincipalStressTensorQ16 st_east_low_s2{96'000, 28'000, 26'000, 0};
            const std::int64_t pen_aligned = compute_stress_joint_penalty_q16(st_east, 100'000LL, 0LL);
            const std::int64_t pen_perp = compute_stress_joint_penalty_q16(st_east, 0LL, 100'000LL);
            const std::int64_t pen_perp_low_s2 = compute_stress_joint_penalty_q16(st_east_low_s2, 0LL, 100'000LL);
            CHECK(pen_aligned < pen_perp);
            CHECK_MSG(pen_perp_low_s2 > pen_perp,
                      "sigma_2_q16 must modulate compute_stress_joint_penalty_q16 anisotropy");

            CaveSample cs_east{};
            cs_east.stress = st_east;
            CaveSample cs_north = cs_east;
            cs_north.stress.azimuth_q16 = math::kHalfPiQ16;
            const auto sk_e = generate_cave_skeleton(wk, ChunkCoord3D{0, -1, 0}, cs_east);
            const auto sk_n = generate_cave_skeleton(wk, ChunkCoord3D{0, -1, 0}, cs_north);
            bool skeleton_shifted = false;
            for (std::size_t ei = 0; ei < sk_e.edges.size() && ei < sk_n.edges.size(); ++ei) {
                if (sk_e.edges[ei].control_points != sk_n.edges[ei].control_points) {
                    skeleton_shifted = true;
                    break;
                }
            }
            CHECK_MSG(skeleton_shifted, "PrincipalStressTensorQ16 azimuth must steer CaveSkeleton geometry");
        }

        // D. 5.3-R1a, 5.3-R1c, ALG-02: Intrusions (120-420m stocks, 1-3 dikes 1.8-6.0m, 85m aureole, Skarn/Marble),
        // "ISLWE/GEO/STRATA" Philox stream, macro-seam continuity, dip_faults[], & GeologicAgeYears ordering
        {
            ProvinceSample p_young{};
            p_young.lithology = LithologyClass::CarbonateKarstBasin;
            p_young.age = GeologicAgeYears{80'000'000LL}; // 80 Ma
            ProvinceSample p_old = p_young;
            p_old.age = GeologicAgeYears{880'000'000LL}; // 880 Ma
            IntrusionSample no_i{};
            FaultRecord no_f{};

            const auto wp_s = *offset_world_position(WorldPosition{}, Vec3Mm{120'000LL, -120'000LL, 80'000LL});
            const auto s_young = sample_stratum_detailed(gctx, wp_s, p_young, no_i, no_f);
            const auto s_old = sample_stratum_detailed(gctx, wp_s, p_old, no_i, no_f);
            CHECK(s_young.thickness_mm >= 512 && s_old.thickness_mm >= 512);
            CHECK(s_young.thickness_mm > s_old.thickness_mm);

            bool age_changed_rock = false;
            for (int k = 0; k < 24; ++k) {
                const auto wp_k =
                    *offset_world_position(WorldPosition{}, Vec3Mm{k * 12'000LL, -200'000LL - k * 9'000LL, 0LL});
                if (sample_stratum_detailed(gctx, wp_k, p_young, no_i, no_f).rock_id !=
                    sample_stratum_detailed(gctx, wp_k, p_old, no_i, no_f).rock_id) {
                    age_changed_rock = true;
                    break;
                }
            }
            CHECK_MSG(age_changed_rock, "GeologicAgeYears must modulate stratigraphic horizon ordering");

            // Canonical (layer_rank ASC, unit_id ASC) tie-break
            const std::array<StratumLayerCandidate, 3> sc_a = {{{2u, 11u, 400}, {2u, 6u, 24'000}, {3u, 2u, 24'000}}};
            const std::array<StratumLayerCandidate, 3> sc_b = {{{3u, 2u, 24'000}, {2u, 11u, 400}, {2u, 6u, 24'000}}};
            const auto win_a = select_stratum_layer(sc_a);
            const auto win_b = select_stratum_layer(sc_b);
            CHECK(win_a.layer_rank == 2u && win_a.unit_id == 6u && win_a.thickness_mm >= 512);
            CHECK(win_b.layer_rank == 2u && win_b.unit_id == 6u && win_b.thickness_mm >= 512);

            // Unmasked >= 512 mm clamp when thin candidate actually wins tie-break (5.3-R1c / ALG-02)
            {
                const std::array<StratumLayerCandidate, 2> sc_thin = {{{1u, 11u, 400}, {2u, 6u, 24'000}}};
                const auto win_thin = select_stratum_layer(sc_thin);
                CHECK(win_thin.layer_rank == 1u && win_thin.unit_id == 11u && win_thin.thickness_mm == 512);
            }

            // Direct "ISLWE/GEO/STRATA" Philox stream verification (ALG-02)
            {
                const MacroCoord test_m{2, 0, -1};
                const Vec3Mm test_l{512'000LL, 0LL, 786'432LL};
                const std::int64_t got_fbm = sample_strata_fbm_q16(gctx.world_key, test_m, test_l);
                std::int64_t sum = 0, norm = 0, amp = math::kOneQ16, wave = 262'144LL;
                for (int oct = 0; oct < 3; ++oct) {
                    const PhiloxKey pk =
                        derive_philox_stream(gctx.world_key, "ISLWE/GEO/STRATA", {}, static_cast<std::uint64_t>(oct))
                            .key;
                    const std::int64_t cells_m = kMacroExtentMm / wave;
                    const std::int64_t ix = test_m.x * cells_m + floor_div(test_l.x, wave);
                    const std::int64_t iz = test_m.z * cells_m + floor_div(test_l.z, wave);
                    const auto uwave = static_cast<std::uint64_t>(wave);
                    const std::int64_t ux = static_cast<std::int64_t>(
                        (static_cast<std::uint64_t>(floor_mod(test_l.x, wave)) << 16) / uwave);
                    const std::int64_t uz = static_cast<std::int64_t>(
                        (static_cast<std::uint64_t>(floor_mod(test_l.z, wave)) << 16) / uwave);
                    std::array<std::array<std::int64_t, 3>, 8> g{};
                    for (int dz = 0; dz < 2; ++dz) {
                        for (int dy = 0; dy < 2; ++dy) {
                            for (int dx = 0; dx < 2; ++dx) {
                                const auto uidx = static_cast<std::size_t>((dz << 2) | (dy << 1) | dx);
                                const auto ux_c = static_cast<std::uint64_t>(ix + dx);
                                const auto uy_c = static_cast<std::uint64_t>(dy);
                                const auto uz_c = static_cast<std::uint64_t>(iz + dz);
                                const PhiloxCounter ctr{
                                    static_cast<std::uint32_t>(ux_c), static_cast<std::uint32_t>(uy_c),
                                    static_cast<std::uint32_t>(uz_c),
                                    static_cast<std::uint32_t>((ux_c >> 32) ^ ((uy_c >> 32) * 0x85EBCA6Bu) ^
                                                               ((uz_c >> 32) * 0xC2B2AE35u))};
                                g[uidx] = math::detail::kGrad12[philox4x32_10(ctr, pk)[0] % 12u];
                            }
                        }
                    }
                    const std::int64_t nv = math::detail::eval_grad_noise3_corners(g, ux, 0LL, uz).value_q16;
                    sum += math::mul_q16(nv, amp);
                    norm += amp;
                    amp = math::mul_q16(amp, 32'768LL);
                    wave >>= 1;
                }
                const std::int64_t exp_fbm = math::div_q16(sum, norm);
                CHECK_MSG(got_fbm == exp_fbm, "Strata fBm must derive octaves from ISLWE/GEO/STRATA Philox stream");
            }

            // Macro-boundary continuity across x = 0 and x = 1,073,741,824 mm
            {
                const WorldPosition wp_xm1{MacroCoord{-1, -1, 0}, CellCoord{16383, 14000, 500},
                                           LocalMillimeters{65'535, 32'000, 12'000}};
                const WorldPosition wp_xp0{MacroCoord{0, -1, 0}, CellCoord{0, 14000, 500},
                                           LocalMillimeters{0, 32'000, 12'000}};
                const std::int64_t f_xm1 = sample_strata_fbm_q16(gctx.world_key, MacroCoord{-1, 0, 0},
                                                                 Vec3Mm{kMacroExtentMm - 1LL, 0LL, 100LL});
                const std::int64_t f_xp0 =
                    sample_strata_fbm_q16(gctx.world_key, MacroCoord{0, 0, 0}, Vec3Mm{0LL, 0LL, 100LL});
                CHECK_MSG(std::llabs(f_xm1 - f_xp0) <= 8LL, "Strata fBm discontinuous at MacroCoord boundary!");
                const auto st_xm1 = sample_stratum_detailed(gctx, wp_xm1, p_young, no_i, no_f);
                const auto st_xp0 = sample_stratum_detailed(gctx, wp_xp0, p_young, no_i, no_f);
                CHECK_MSG(st_xm1.rock_id == st_xp0.rock_id && st_xm1.thickness_mm == st_xp0.thickness_mm,
                          "Stratigraphy jumped at MacroCoord boundary!");
            }

            // Multi-fault dip_faults[] order-invariance and cumulative unfaulting (ALG-02)
            {
                FaultRecord f1{};
                f1.present = true;
                f1.hanging_wall = true;
                f1.strike_nx_q16 = 65'536;
                f1.strike_nz_q16 = 0;
                f1.dip_q16 = 60LL * math::kPiQ16 / 180LL;
                f1.slip_mm = 16'000LL;
                FaultRecord f2{};
                f2.present = true;
                f2.hanging_wall = true;
                f2.strike_nx_q16 = 0;
                f2.strike_nz_q16 = 65'536;
                f2.dip_q16 = 52LL * math::kPiQ16 / 180LL;
                f2.slip_mm = 22'000LL;

                bool saw_multi_fault_diff = false;
                for (int i = 0; i < 16; ++i) {
                    const auto wp_mf =
                        *offset_world_position(WorldPosition{}, Vec3Mm{20'000LL + i * 7'000LL, -210'000LL - i * 4'000LL,
                                                                       10'000LL + i * 5'000LL});
                    const std::array<FaultRecord, 2> ord_a = {{f1, f2}};
                    const std::array<FaultRecord, 2> ord_b = {{f2, f1}};
                    const std::array<FaultRecord, 1> ord_1 = {{f1}};
                    const auto s_a = sample_stratum_detailed(gctx, wp_mf, p_young, no_i, ord_a);
                    const auto s_b = sample_stratum_detailed(gctx, wp_mf, p_young, no_i, ord_b);
                    const auto s_1 = sample_stratum_detailed(gctx, wp_mf, p_young, no_i, ord_1);
                    CHECK(s_a.rock_id == s_b.rock_id && s_a.thickness_mm == s_b.thickness_mm &&
                          s_a.layer_rank == s_b.layer_rank);
                    if (s_a.rock_id != s_1.rock_id) {
                        saw_multi_fault_diff = true;
                    }
                }
                CHECK_MSG(saw_multi_fault_diff, "Second dip_fault in dip_faults[] must contribute to unfaulting");
            }

            // 5.3-R1a: Verify pluton Granite/Basalt stock radii [120..420 m], 1..3 dikes [1.8..6.0 m],
            // 85 m aureole boundary, and Limestone/Dolostone -> Skarn (6) / Marble (11) metamorphism
            {
                // Pinned pluton blocks (GATE-2-R1): Granite (0,-1,0), isolated geometry/dike (1,-1,0), Basalt (2,-1,0)
                auto check_pluton_bounds = [](const PlutonBlockDescriptor& d) {
                    CHECK(d.present);
                    CHECK(d.radii_mm.x >= 120'000LL && d.radii_mm.x <= 420'000LL);
                    CHECK(d.radii_mm.y >= 120'000LL && d.radii_mm.y <= 420'000LL);
                    CHECK(d.radii_mm.z >= 120'000LL && d.radii_mm.z <= 420'000LL);
                    CHECK(d.dike_count >= 1u && d.dike_count <= 3u);
                    for (std::uint8_t dk = 0u; dk < d.dike_count; ++dk) {
                        CHECK(d.dikes[dk].half_thickness_mm >= 900LL && d.dikes[dk].half_thickness_mm <= 3'000LL);
                    }
                };
                const auto d_gran = sample_pluton_block(gctx, 0LL, -1LL, 0LL);
                check_pluton_bounds(d_gran);
                CHECK(d_gran.rock_id == 1u);
                const auto d_bas = sample_pluton_block(gctx, 2LL, -1LL, 0LL);
                check_pluton_bounds(d_bas);
                CHECK(d_bas.rock_id == 7u);
                const auto d = sample_pluton_block(gctx, 1LL, -1LL, 0LL);
                check_pluton_bounds(d);
                const Vec3Mm c_mm{1'048'576LL + d.center_in_block_mm.x, -1'048'576LL + d.center_in_block_mm.y,
                                  d.center_in_block_mm.z};
                const auto ic = sample_intrusion(gctx, *offset_world_position(WorldPosition{}, c_mm));
                CHECK(ic.intrusion_id == d.intrusion_id && ic.is_intrusion && !ic.is_dike);
                const auto& dk0 = d.dikes[0];
                constexpr std::int64_t kDikeProbeMm = 190'000LL;
                const auto id_s = sample_intrusion(
                    gctx, *offset_world_position(WorldPosition{},
                                                 Vec3Mm{c_mm.x + math::mul_q16(kDikeProbeMm, -dk0.nz_q16), c_mm.y,
                                                        c_mm.z + math::mul_q16(kDikeProbeMm, dk0.nx_q16)}));
                CHECK(id_s.intrusion_id == d.intrusion_id && id_s.is_intrusion && id_s.is_dike);
                Vec3Mm r_axis{0LL, 0LL, 0LL};
                if (d.radii_mm.x <= d.radii_mm.y && d.radii_mm.x <= d.radii_mm.z) {
                    r_axis.x = 1LL;
                } else if (d.radii_mm.z <= d.radii_mm.y) {
                    r_axis.z = 1LL;
                } else {
                    r_axis.y = 1LL;
                }
                const std::int64_t r_min = std::min({d.radii_mm.x, d.radii_mm.y, d.radii_mm.z});
                auto wp_rad = [&](std::int64_t delta) {
                    const std::int64_t step = r_min + delta;
                    return *offset_world_position(
                        WorldPosition{},
                        Vec3Mm{c_mm.x + r_axis.x * step, c_mm.y + r_axis.y * step, c_mm.z + r_axis.z * step});
                };
                const auto i_sk = sample_intrusion(gctx, wp_rad(25'000LL));
                const auto i_mb = sample_intrusion(gctx, wp_rad(65'000LL));
                const auto i_out = sample_intrusion(gctx, wp_rad(110'000LL));
                const auto i_in84 = sample_intrusion(gctx, wp_rad(84'000LL));
                const auto i_out86 = sample_intrusion(gctx, wp_rad(86'000LL));
                CHECK(i_sk.intrusion_id == d.intrusion_id && !i_sk.is_intrusion && i_sk.in_contact_aureole &&
                      i_sk.dist_to_contact_mm < 42'500LL);
                CHECK(i_mb.intrusion_id == d.intrusion_id && !i_mb.is_intrusion && i_mb.in_contact_aureole &&
                      i_mb.dist_to_contact_mm > 42'500LL);
                CHECK(!i_out.in_contact_aureole && i_in84.in_contact_aureole && !i_out86.in_contact_aureole);
                const WorldPosition wp_carb = wp_rad(25'000LL);
                const auto base_r = sample_stratum_detailed(gctx, wp_carb, p_young, no_i, no_f).rock_id;
                CHECK(base_r == 2u || base_r == 8u);
                CHECK(sample_stratum_detailed(gctx, wp_carb, p_young, i_sk, no_f).rock_id == 6u);
                CHECK(sample_stratum_detailed(gctx, wp_carb, p_young, i_mb, no_f).rock_id == 11u);
            }

            // Fault damage GSI -25 & 10x permeability + [48..78 deg] dip + damage_half_width at pinned x=550,000 mm
            {
                const auto wp_f = *offset_world_position(WorldPosition{}, Vec3Mm{550'000LL, -300'000LL, 400'000LL});
                const auto gf = sample_geology(gctx, wp_f, false);
                CHECK(gf.fault.present && gf.fault.in_damage_zone && !gf.intrusion.is_intrusion);
                const auto& ru = rock_unit_by_id(gf.rock_id);
                const std::int64_t min_dip_q16 = (48LL * math::kPiQ16) / 180LL;
                const std::int64_t max_dip_q16 = (78LL * math::kPiQ16) / 180LL;
                CHECK(gf.fault.dip_q16 >= min_dip_q16 && gf.fault.dip_q16 <= max_dip_q16);
                CHECK(gf.fault.slip_mm >= 8'000LL && gf.fault.slip_mm <= 32'000LL);
                CHECK(gf.fault.damage_half_width_mm ==
                      std::max<std::int64_t>(1'500LL, (gf.fault.slip_mm * 8LL) / 100LL));
                CHECK(gf.effective_gsi <= std::clamp<std::int32_t>(ru.base_gsi - 25, 15, 90));
                CHECK(gf.permeability_u16 == static_cast<std::int32_t>(std::min<std::int64_t>(
                                                 65'535LL, static_cast<std::int64_t>(ru.porosity_u16) * 10LL)));
            }
        }

        // E. 5.3-R2b: Magnetite/Peridotite host-gated magnetic dipole anomaly, +/-65,000 mdeg clamp, &
        // gyroscopic inspect_survey_transit immunity
        {
            // Pinned non-magnetic shallow carbonate baseline at MacroCoord{3,-1,-4} (GATE-2-R1)
            {
                const WorldPosition wp_nm{MacroCoord{3, -1, -4}, CellCoord{8192, 16382, 8192},
                                          LocalMillimeters{0, 20'000, 0}};
                const auto g_nm = sample_geology(gctx, wp_nm, false);
                const auto& ru_nm = rock_unit_by_id(g_nm.rock_id);
                CHECK(g_nm.province.lithology == LithologyClass::CarbonateKarstBasin && !ru_nm.magnetic_suscept &&
                      (!g_nm.intrusion.present || g_nm.intrusion.dist_to_contact_mm > 500'000LL));
                CHECK_MSG(g_nm.magnetic_deflection_mdeg == 0,
                          "Pure non-magnetic shallow carbonate must have zero magnetic anomaly");
            }

            // Non-magnetic rock inside a contact aureole MUST NOT produce magnetic anomaly; Skarn (6) MUST;
            // eval_magnetic_dipole_mdeg negative moment & both +65,000 / -65,000 clamps verified (5.3-R2b)
            {
                ProvinceSample karst_p = prov0;
                karst_p.lithology = LithologyClass::CarbonateKarstBasin;
                IntrusionSample fake_aur{};
                fake_aur.present = false;
                fake_aur.in_contact_aureole = true;
                const WorldPosition wp_shal{MacroCoord{0, 0, 0}, CellCoord{16, 0, 16},
                                            LocalMillimeters{32'768, 0, 32'768}};
                const auto& r_sand = rock_unit_by_id(4);  // magnetic_suscept == false
                const auto& r_skarn = rock_unit_by_id(6); // magnetic_suscept == true
                CHECK(!r_sand.magnetic_suscept && r_skarn.magnetic_suscept);
                CHECK(sample_magnetic_anomaly_mdeg(gctx, wp_shal, karst_p, r_sand, fake_aur) == 0);
                CHECK(sample_magnetic_anomaly_mdeg(gctx, wp_shal, karst_p, r_skarn, fake_aur) != 0);

                const std::int64_t pos_dip =
                    eval_magnetic_dipole_mdeg(Vec3Mm{0, 0, 0}, Vec3Mm{10'000, 0, 0}, 380'000'000LL);
                const std::int64_t neg_dip =
                    eval_magnetic_dipole_mdeg(Vec3Mm{0, 0, 0}, Vec3Mm{10'000, 0, 0}, -380'000'000LL);
                CHECK(pos_dip > 0 && neg_dip == -pos_dip);
            }

            // Exact +65,000 and -65,000 mdeg clamps at pinned Abyssal Peridotite points (5.3-R2b, GATE-2-R1)
            {
                constexpr std::int64_t kMagBlockMm = 131'072LL;
                const std::int64_t nby = floor_div(-8'000'000LL, kMagBlockMm);
                const auto wp_65 = *offset_world_position(
                    WorldPosition{}, Vec3Mm{40'000LL, nby * kMagBlockMm + 64'000LL, 3LL * kMagBlockMm + 32'000LL});
                CHECK(sample_geology(gctx, wp_65, false).magnetic_deflection_mdeg == 65'000);
                const auto wp_pos = *offset_world_position(
                    WorldPosition{}, Vec3Mm{5LL * kMagBlockMm + 88'000LL, nby * kMagBlockMm + 64'000LL, 80'000LL});
                const auto wp_neg = *offset_world_position(
                    WorldPosition{}, Vec3Mm{10LL * kMagBlockMm + 16'000LL, nby * kMagBlockMm + 64'000LL, 64'000LL});
                CHECK(sample_geology(gctx, wp_pos, false).magnetic_deflection_mdeg == 65'000);
                CHECK(sample_geology(gctx, wp_neg, false).magnetic_deflection_mdeg == -65'000);
            }

            // Gyroscopic inspect_survey_transit immunity under strong nonzero magnetic anomaly in fixed chunk
            runtime::InfiniteWorldStreamer mag_st(seed, 0u);
            constexpr ChunkCoord3D kMagTransitChunk{0, -245, 0}; // AbyssalUltramafic (~-8.0 km)
            const auto cp_m = mag_st.ensure_plan(kMagTransitChunk.x, kMagTransitChunk.y, kMagTransitChunk.z);
            CHECK_MSG(cp_m && std::abs(cp_m->geo.magnetic_deflection_mdeg) >= 5'000,
                      "Expected strong magnetic anomaly (>= 5000 mdeg) at fixed chunk {0,-245,0}");
            float lx = 16.384f, ly = 12.0f, lz = 16.384f;
            mag_st.teleport_to_chunk(kMagTransitChunk.x, kMagTransitChunk.y, kMagTransitChunk.z, lx, ly, lz, false);
            const runtime::FpsControllerState dummy_ctrl{};
            const auto env_m = mag_st.sample_local_environment(lx, ly, lz, dummy_ctrl, 1.234f);
            CHECK(std::fabs(env_m.compass_dev_deg) >= 5.0f);
            const std::string t_str = mag_st.inspect_survey_transit(lx, ly, lz, 1.234f, -0.15f);
            const float exp_az_deg = 1.234f * (180.0f / 3.14159265f);
            char exp_buf[32];
            std::snprintf(exp_buf, sizeof(exp_buf), "Gyro Az %.1f deg", exp_az_deg);
            CHECK_MSG(t_str.find(exp_buf) != std::string::npos,
                      "inspect_survey_transit must stay immune to compass deviation: " + t_str);
        }

        // F. 5.3-R3 / ALG-03: Strict 1 > 2 > 3 > 4 > 5 > 6 precedence, all §5.3.1 flags/logical_ids,
        // ore_richness_u16 scaled_prob, & real world >1-pluton / >1-fault dispatch_ore_multi runtime calls
        {
            // Pinned ore block bx=7 where models 1..6 all clear nominal threshold (GATE-2-R1)
            constexpr std::int64_t kAllPassBx = 7LL;
            const WorldPosition wp_all =
                *offset_world_position(WorldPosition{}, Vec3Mm{kAllPassBx * 16'384LL, -288'000LL, 0LL});
            {
                std::array<std::uint8_t, 24> sc_o{};
                encode_i64_le(sc_o.data() + 0, kAllPassBx);
                encode_i64_le(sc_o.data() + 8, floor_div(-288'000LL, 16'384LL));
                encode_i64_le(sc_o.data() + 16, 0LL);
                const auto ost = derive_philox_stream(gctx.world_key, "ISLWE/GEO/ORE", sc_o, 0u);
                const auto ow = philox4x32_10(ost.counter, ost.key);
                CHECK(floor_mod(floor_div(-288'000LL, 24'000LL), 4LL) == 0 && (ow[0] % 100u) < 68u &&
                      (ow[2] % 100u) < 36u && (ow[3] % 100u) < 28u && ((ow[2] >> 8) % 100u) < 32u);
            }
            {
                IntrusionSample ia_hi{};
                ia_hi.present = true;
                ia_hi.in_contact_aureole = true;
                ia_hi.thermal_plume_mK = 6'000;
                ia_hi.intrusion_id = StableId{0ull, 200ull};
                IntrusionSample ia_lo = ia_hi;
                ia_lo.intrusion_id = StableId{0ull, 100ull};

                FaultRecord fd_hi{};
                fd_hi.present = true;
                fd_hi.fault_id = StableId{0ull, 500ull};
                fd_hi.dist_to_fault_mm = 100;
                fd_hi.damage_half_width_mm = 1500;
                fd_hi.aperture_mm = 200;
                fd_hi.fracture_accepted = true;
                FaultRecord fd_lo = fd_hi;
                fd_lo.fault_id = StableId{0ull, 300ull};

                const std::array<IntrusionSample, 2> plutons_rev = {{ia_hi, ia_lo}};
                const std::array<FaultRecord, 2> faults_rev = {{fd_hi, fd_lo}};

                const auto o1 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(10),
                                                   plutons_rev, faults_rev, true);
                CHECK(o1.present && o1.model == OreModel::CoalSeamMeasure && o1.model_precedence == 1u &&
                      o1.logical_id == "mineral.coal_seam_measure" && o1.amd_reactive && o1.emits_ch4);

                const auto o2 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(2),
                                                   plutons_rev, faults_rev, true);
                CHECK(o2.present && o2.model == OreModel::ContactSkarn && o2.model_precedence == 2u &&
                      o2.source_id == ia_lo.intrusion_id && o2.logical_id == "mineral.contact_skarn" &&
                      !o2.amd_reactive && !o2.emits_ch4);

                const std::array<IntrusionSample, 1> no_aur{};
                const auto o3 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(2),
                                                   no_aur, faults_rev, true);
                CHECK(o3.present && o3.model == OreModel::HydrothermalVein && o3.model_precedence == 3u &&
                      o3.source_id == fd_lo.fault_id && o3.logical_id == "mineral.hydrothermal_vein" &&
                      !o3.amd_reactive && !o3.emits_ch4);

                const std::array<FaultRecord, 1> no_flts{};
                const auto o4 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(2),
                                                   no_aur, no_flts, true);
                CHECK(o4.present && o4.model == OreModel::BeddedSulfide && o4.model_precedence == 4u &&
                      o4.logical_id == "mineral.bedded_sulfide" && o4.amd_reactive && !o4.emits_ch4);

                const auto o5 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(11),
                                                   no_aur, no_flts, true);
                CHECK(o5.present && o5.model == OreModel::KarstPrecipitate && o5.model_precedence == 5u &&
                      o5.logical_id == "mineral.karst_precipitate" && !o5.amd_reactive && !o5.emits_ch4);

                const auto o6 = dispatch_ore_multi(gctx, wp_all, DepthRegime::EpiphreaticKarstCoal, rock_unit_by_id(4),
                                                   no_aur, no_flts, true);
                CHECK(o6.present && o6.model == OreModel::PlacerHeavy && o6.model_precedence == 6u &&
                      o6.logical_id == "mineral.placer_heavy" && !o6.amd_reactive && !o6.emits_ch4);
            }

            // ore_richness_u16 scaled_prob = clamp((base_pct * ore_richness_u16) / 32768, 1, 95)
            // Use ContactSkarn (base_pct = 70%, roll = ow[0] % 100) so scaled_prob(65535) == 95% exactly.
            {
                bool saw_r0 = false, saw_r1 = false, saw_r94 = false, saw_r95 = false;
                GeologyContext r_lo = gctx;
                r_lo.ore_richness_u16 = 0u;
                GeologyContext r_mid = gctx;
                r_mid.ore_richness_u16 = 16384u;
                GeologyContext r_hi = gctx;
                r_hi.ore_richness_u16 = 65535u;
                int hits_lo = 0, hits_mid = 0, hits_hi = 0;
                const auto& r_skarn = rock_unit_by_id(6);
                IntrusionSample active_aur{};
                active_aur.present = true;
                active_aur.in_contact_aureole = true;
                active_aur.intrusion_id = StableId{0ull, 42ull};
                const std::array<IntrusionSample, 1> aur_arr = {{active_aur}};
                const std::array<FaultRecord, 1> no_f_arr{};
                for (std::int64_t bx = 0; bx < 600; ++bx) {
                    const auto wp_r = *offset_world_position(WorldPosition{}, Vec3Mm{bx * 16'384LL, -288'000LL, 0LL});
                    std::array<std::uint8_t, 24> sc_r{};
                    encode_i64_le(sc_r.data() + 0, bx);
                    encode_i64_le(sc_r.data() + 8, floor_div(-288'000LL, 16'384LL));
                    encode_i64_le(sc_r.data() + 16, 0LL);
                    const auto ost = derive_philox_stream(gctx.world_key, "ISLWE/GEO/ORE", sc_r, 0u);
                    const auto ow = philox4x32_10(ost.counter, ost.key);
                    const std::uint32_t roll = ow[0] % 100u;

                    const auto o_lo =
                        dispatch_ore_multi(r_lo, wp_r, DepthRegime::EpikarstVadose, r_skarn, aur_arr, no_f_arr, false);
                    const auto o_mid =
                        dispatch_ore_multi(r_mid, wp_r, DepthRegime::EpikarstVadose, r_skarn, aur_arr, no_f_arr, false);
                    const auto o_hi =
                        dispatch_ore_multi(r_hi, wp_r, DepthRegime::EpikarstVadose, r_skarn, aur_arr, no_f_arr, false);
                    if (o_lo.present) ++hits_lo;
                    if (o_mid.present) ++hits_mid;
                    if (o_hi.present) ++hits_hi;
                    if (roll == 0u) {
                        CHECK(o_lo.present);
                        saw_r0 = true;
                    }
                    if (roll == 1u) {
                        CHECK(!o_lo.present);
                        saw_r1 = true;
                    }
                    if (roll == 94u) {
                        CHECK(o_hi.present);
                        saw_r94 = true;
                    }
                    if (roll == 95u) {
                        CHECK(!o_hi.present);
                        saw_r95 = true;
                    }
                }
                CHECK(saw_r0 && saw_r1 && saw_r94 && saw_r95);
                CHECK(hits_lo < hits_mid && hits_mid < hits_hi);

                // Exact base_pct cutoffs (70/68/36/28/32) at nominal ore_richness_u16 = 32768 + exact grade_ppm
                // formulas + negative/boundary preconditions for Models 1..6 (5.3-R3 / ALG-03)
                GeologyContext r_nom = gctx;
                r_nom.ore_richness_u16 = 32768u;
                const auto& r_coal = rock_unit_by_id(10);
                const auto& r_gran = rock_unit_by_id(1);
                const auto& r_lime = rock_unit_by_id(2);
                const auto& r_dolo = rock_unit_by_id(8);
                const auto& r_sand = rock_unit_by_id(4);
                const auto& r_shale = rock_unit_by_id(3);
                const std::array<IntrusionSample, 0> empty_pl{};
                const std::array<FaultRecord, 0> empty_fl{};
                const auto wp_h0 = *offset_world_position(WorldPosition{}, Vec3Mm{0LL, -288'000LL, 0LL}); // h_idx=0
                const auto wp_h1 = *offset_world_position(WorldPosition{}, Vec3Mm{0LL, -264'000LL, 0LL}); // h_idx=1
                // Model 1: Coal only in Regime 1, 100% even at ore_richness_u16 = 0
                CHECK(!dispatch_ore_multi(r_nom, wp_h0, DepthRegime::EpikarstVadose, r_coal, empty_pl, empty_fl, false)
                           .present);
                const auto c_r0 = dispatch_ore_multi(r_lo, wp_h0, DepthRegime::EpiphreaticKarstCoal, r_coal, empty_pl,
                                                     empty_fl, false);
                CHECK(c_r0.present && c_r0.model == OreModel::CoalSeamMeasure);
                // Model 2: Granite (!is_intrusion) rejected even in aureole
                CHECK(!dispatch_ore_multi(r_nom, wp_h0, DepthRegime::EpikarstVadose, r_gran, aur_arr, empty_fl, false)
                           .present);
                // Model 3: aperture == 120, !fracture_accepted, dist > damage_half_width rejected
                FaultRecord f_bad{};
                f_bad.present = true;
                f_bad.damage_half_width_mm = 2'000;
                f_bad.dist_to_fault_mm = 1'000;
                f_bad.aperture_mm = 120;
                f_bad.fracture_accepted = true;
                const std::array<FaultRecord, 1> fb_arr1{{f_bad}};
                CHECK(!dispatch_ore_multi(r_nom, wp_h0, DepthRegime::EpikarstVadose, r_shale, empty_pl, fb_arr1, false)
                           .present);
                f_bad.aperture_mm = 121;
                f_bad.fracture_accepted = false;
                const std::array<FaultRecord, 1> fb_arr2{{f_bad}};
                CHECK(!dispatch_ore_multi(r_nom, wp_h0, DepthRegime::EpikarstVadose, r_shale, empty_pl, fb_arr2, false)
                           .present);
                f_bad.fracture_accepted = true;
                f_bad.dist_to_fault_mm = 2'001;
                const std::array<FaultRecord, 1> fb_arr3{{f_bad}};
                CHECK(!dispatch_ore_multi(r_nom, wp_h0, DepthRegime::EpikarstVadose, r_shale, empty_pl, fb_arr3, false)
                           .present);
                // Model 5: Limestone in Regime 0, horizon 1, no plume/river -> not present
                CHECK(!dispatch_ore_multi(r_nom, wp_h1, DepthRegime::EpikarstVadose, r_lime, empty_pl, empty_fl, false)
                           .present);
                // Exact nominal base_pct boundaries & grade_ppm across deterministic block stream
                FaultRecord f_ok{};
                f_ok.present = true;
                f_ok.damage_half_width_mm = 2'000;
                f_ok.dist_to_fault_mm = 1'000;
                f_ok.aperture_mm = 121;
                f_ok.fracture_accepted = true;
                f_ok.fault_id = StableId{0ull, 77ull};
                const std::array<FaultRecord, 1> fok_arr{{f_ok}};
                IntrusionSample plume_only{};
                plume_only.present = true;
                plume_only.thermal_plume_mK = 100;
                const std::array<IntrusionSample, 1> po_arr{{plume_only}};
                bool b2_lo = false, b2_hi = false, b3_lo = false, b3_hi = false;
                bool b4_lo = false, b4_hi = false, b5_lo = false, b5_hi = false;
                bool b6_lo = false, b6_hi = false, b5_river = false, b6_river_only = false;
                for (std::int64_t bx = 0; bx < 1200; ++bx) {
                    const auto wp_0 = *offset_world_position(WorldPosition{}, Vec3Mm{bx * 16'384LL, -288'000LL, 0LL});
                    const auto wp_1 = *offset_world_position(WorldPosition{}, Vec3Mm{bx * 16'384LL, -264'000LL, 0LL});
                    std::array<std::uint8_t, 24> sc_0{};
                    encode_i64_le(sc_0.data() + 0, bx);
                    encode_i64_le(sc_0.data() + 8, floor_div(-288'000LL, 16'384LL));
                    encode_i64_le(sc_0.data() + 16, 0LL);
                    const auto s0_st = derive_philox_stream(r_nom.world_key, "ISLWE/GEO/ORE", sc_0, 0u);
                    const auto w0 = philox4x32_10(s0_st.counter, s0_st.key);
                    const std::uint32_t rw0 = w0[0] % 100u;
                    const std::uint32_t rw2 = w0[2] % 100u;
                    const std::uint32_t rwp = (w0[2] >> 8) % 100u;
                    if (rw0 == 69u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_dolo, aur_arr,
                                                          empty_fl, false);
                        CHECK(o.present && o.model == OreModel::ContactSkarn &&
                              o.grade_ppm == 2'500 + static_cast<std::int32_t>(w0[1] % 21'501u));
                        b2_lo = true;
                    }
                    if (rw0 == 70u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_skarn, aur_arr,
                                                          empty_fl, false);
                        CHECK(!o.present);
                        b2_hi = true;
                    }
                    if (rw0 == 67u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_shale, empty_pl,
                                                          fok_arr, false);
                        CHECK(o.present && o.model == OreModel::HydrothermalVein &&
                              o.grade_ppm == 1'200 + static_cast<std::int32_t>(w0[1] % 16'801u));
                        b3_lo = true;
                    }
                    if (rw0 == 68u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_shale, empty_pl,
                                                          fok_arr, false);
                        CHECK(!o.present);
                        b3_hi = true;
                    }
                    if (rw2 == 35u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_lime, empty_pl,
                                                          empty_fl, false);
                        CHECK(o.present && o.model == OreModel::BeddedSulfide &&
                              o.grade_ppm == 3'000 + static_cast<std::int32_t>(w0[1] % 13'001u));
                        b4_lo = true;
                    }
                    if (rw2 == 36u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_lime, empty_pl,
                                                          empty_fl, false);
                        CHECK(!o.present);
                        b4_hi = true;
                    }
                    if (rwp == 31u) {
                        // Model 6: Sandstone alone (in_river = false)
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_sand, empty_pl,
                                                          empty_fl, false);
                        CHECK(o.present && o.model == OreModel::PlacerHeavy &&
                              o.grade_ppm == 800 + static_cast<std::int32_t>(w0[1] % 5'701u));
                        // Model 6: in_river = true alone (non-sandstone, non-soluble shale)
                        const auto orv = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_shale, empty_pl,
                                                            empty_fl, true);
                        CHECK(orv.present && orv.model == OreModel::PlacerHeavy);
                        b6_lo = true;
                        b6_river_only = true;
                    }
                    if (rwp == 32u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_0, DepthRegime::EpikarstVadose, r_sand, empty_pl,
                                                          empty_fl, false);
                        CHECK(!o.present);
                        b6_hi = true;
                    }
                    std::array<std::uint8_t, 24> sc_1{};
                    encode_i64_le(sc_1.data() + 0, bx);
                    encode_i64_le(sc_1.data() + 8, floor_div(-264'000LL, 16'384LL));
                    encode_i64_le(sc_1.data() + 16, 0LL);
                    const auto s1_st = derive_philox_stream(r_nom.world_key, "ISLWE/GEO/ORE", sc_1, 0u);
                    const auto w1 = philox4x32_10(s1_st.counter, s1_st.key);
                    const std::uint32_t rk = w1[3] % 100u;
                    if (rk == 27u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_1, DepthRegime::EpikarstVadose, r_lime, po_arr,
                                                          empty_fl, false);
                        CHECK(o.present && o.model == OreModel::KarstPrecipitate &&
                              o.grade_ppm == 1'500 + static_cast<std::int32_t>(w1[1] % 10'501u));
                        const auto orv = dispatch_ore_multi(r_nom, wp_1, DepthRegime::EpikarstVadose, r_lime, empty_pl,
                                                            empty_fl, true);
                        CHECK(orv.present && orv.model == OreModel::KarstPrecipitate);
                        b5_lo = true;
                        b5_river = true;
                    }
                    if (rk == 28u) {
                        const auto o = dispatch_ore_multi(r_nom, wp_1, DepthRegime::EpikarstVadose, r_lime, po_arr,
                                                          empty_fl, false);
                        CHECK(!o.present);
                        b5_hi = true;
                    }
                }
                CHECK(b2_lo && b2_hi && b3_lo && b3_hi && b4_lo && b4_hi && b5_lo && b5_hi && b5_river && b6_lo &&
                      b6_hi && b6_river_only);
            }

            // Pinned real-world multi-pluton & multi-fault dispatch_ore_multi tie-break points (GATE-2-R1)
            {
                const auto wp_mp = *offset_world_position(WorldPosition{MacroCoord{0, 0, 0}, {}, {}},
                                                          Vec3Mm{380'299'579LL, -3'861'117LL, 277'405'404LL});
                const auto pl_set = sample_intrusions_multi(gctx, wp_mp);
                const auto g_mp = sample_geology(gctx, wp_mp, false);
                CHECK(g_mp.active_intrusion_count >= 2u && g_mp.ore.present &&
                      g_mp.ore.model == OreModel::ContactSkarn);
                StableId min_id{};
                bool have_id = false;
                for (std::size_t i = 0u; i < pl_set.count; ++i) {
                    if (pl_set.items[i].in_contact_aureole && (!have_id || pl_set.items[i].intrusion_id < min_id)) {
                        min_id = pl_set.items[i].intrusion_id;
                        have_id = true;
                    }
                }
                CHECK(have_id && g_mp.ore.source_id == min_id);

                const auto wp_mf =
                    *offset_world_position(WorldPosition{}, Vec3Mm{-3'757'122LL, -2'200'000LL, -434'023LL});
                const auto fs_mf = sample_faults_multi(gctx, wp_mf);
                const auto g_mf = sample_geology(gctx, wp_mf, false);
                CHECK(fs_mf.count >= 2u && fs_mf.items[0].in_damage_zone && fs_mf.items[1].in_damage_zone &&
                      fs_mf.items[0].fracture_accepted && fs_mf.items[1].fracture_accepted &&
                      g_mf.active_fault_count >= 2u && g_mf.ore.present &&
                      g_mf.ore.model == OreModel::HydrothermalVein);
                StableId min_fid{};
                bool have_fid = false;
                for (std::size_t i = 0u; i < fs_mf.count; ++i) {
                    if (fs_mf.items[i].in_damage_zone && fs_mf.items[i].fracture_accepted &&
                        (!have_fid || fs_mf.items[i].fault_id < min_fid)) {
                        min_fid = fs_mf.items[i].fault_id;
                        have_fid = true;
                    }
                }
                CHECK(have_fid && g_mf.ore.source_id == min_fid);
            }
        }

        // G. 5.2-R2 (3.2.1 subset): mu = 0.08 ice sliding physics & CryoGlacialShelf IceCave mat_id == 12 runtime
        // wiring
        {
            auto flat_ice_floor = [](Vec3Mm p_mm) -> std::int64_t { return p_mm.y; };

            physics::CharacterBody rock_body{};
            rock_body.pos = QuantizedWorldPoint{0LL, 0LL, 0LL};
            rock_body.grounded = true;
            physics::EnvironmentProbe rock_env{};
            rock_env.surface_friction_mu_q16 = 45'875;

            physics::CharacterBody ice_body = rock_body;
            physics::EnvironmentProbe ice_env{};
            ice_env.surface_friction_mu_q16 = glacial_ice_constants().friction_mu_q16; // 5,243 (~0.08)

            physics::MoveInput sprint_fwd{};
            sprint_fwd.wish_dir_x_q16 = 65'536;
            sprint_fwd.sprint = true;
            for (int t = 0; t < 80; ++t) { // Accelerate 4.0 s at mu=0.08 (a = 0.785 m/s^2 -> v ~ 3.14 m/s)
                physics::PhysicsWorld::move_character(rock_body, sprint_fwd, rock_env, flat_ice_floor, 50);
                physics::PhysicsWorld::move_character(ice_body, sprint_fwd, ice_env, flat_ice_floor, 50);
            }
            const std::int64_t ice_x_release = ice_body.pos.x_mm;
            physics::MoveInput release_inp{};
            physics::PhysicsWorld::move_character(rock_body, release_inp, rock_env, flat_ice_floor, 50);
            physics::PhysicsWorld::move_character(ice_body, release_inp, ice_env, flat_ice_floor, 50);
            CHECK(rock_body.vel_mm_s.x == 0LL);
            CHECK(ice_body.vel_mm_s.x > 2'000LL);
            for (int t = 0; t < 80; ++t) {
                physics::PhysicsWorld::move_character(ice_body, release_inp, ice_env, flat_ice_floor, 50);
            }
            const std::int64_t ice_slide_mm = ice_body.pos.x_mm - ice_x_release;
            CHECK_MSG(ice_slide_mm > 2'500LL,
                      "Expected > 2.5 m mu=0.08 ice glide after releasing input, got " + std::to_string(ice_slide_mm));

            // Runtime CryoGlacialShelf IceCave fixed chunk + mat_id = 12 + player ice sliding
            constexpr MacroCoord ice_macro{-12, 0, -11};
            {
                WorldPosition wp_m{};
                wp_m.macro = ice_macro;
                wp_m.cell = CellCoord{8192, 0, 8192};
                CHECK_MSG(sample_province(gctx, wp_m).lithology == LithologyClass::CryoGlacialShelf,
                          "Expected CryoGlacialShelf at fixed macro {-12,0,-11}");
            }
            {
                runtime::InfiniteWorldStreamer ice_streamer(seed, 0u);
                ice_streamer.shift_macro(ice_macro.x, ice_macro.y, ice_macro.z, false);
                constexpr ChunkCoord3D ice_chunk{-4LL, 0LL, -4LL};
                const auto p_cand = ice_streamer.ensure_plan(ice_chunk.x, ice_chunk.y, ice_chunk.z);
                const bool found_dry_ice_chunk =
                    (p_cand && p_cand->cave.process == CaveProcess::IceCave && p_cand->primary_mat_id == 12u &&
                     !p_cand->has_water && !p_cand->portal_down);
                CHECK_MSG(found_dry_ice_chunk,
                          "Expected dry IceCave primary_mat_id=12 at fixed chunk {-4,0,-4} in macro {-12,0,-11}");
                if (found_dry_ice_chunk) {
                    float px = 16.384f, py = 12.0f, pz = 16.384f;
                    ice_streamer.teleport_to_chunk(ice_chunk.x, ice_chunk.y, ice_chunk.z, px, py, pz, true);
                    const auto ice_plan = ice_streamer.ensure_plan(ice_chunk.x, ice_chunk.y, ice_chunk.z);
                    CHECK(ice_plan && ice_plan->cave.process == CaveProcess::IceCave);
                    CHECK(ice_plan->primary_mat_id == 12u);

                    runtime::FpsControllerState ice_ctrl{};
                    for (int k = 0; k < 25; ++k) {
                        ice_streamer.step_fps_controller(px, py, pz, ice_ctrl, 0.0f, 0.0f, 0.0f, false, false, false,
                                                         false, 0.02f);
                    }
                    const float wish_dx = (ice_streamer.eval_local_sdf(px + 2.4f, py, pz) > 0.5f) ? 1.0f : -1.0f;
                    for (int k = 0; k < 60; ++k) {
                        ice_streamer.step_fps_controller(px, py, pz, ice_ctrl, wish_dx, 0.0f, 0.0f, true, false, false,
                                                         false, 0.02f);
                    }
                    ice_streamer.step_fps_controller(px, py, pz, ice_ctrl, 0.0f, 0.0f, 0.0f, false, false, false, false,
                                                     0.02f);
                    CHECK_MSG(ice_ctrl.footstep_mat_id == 12u && std::fabs(ice_ctrl.vx) > 0.35f,
                              "Player on IceCave floor must retain momentum on mat_id=12 mu=0.08 ice (mat=" +
                                  std::to_string(ice_ctrl.footstep_mat_id) + " vx=" + std::to_string(ice_ctrl.vx) +
                                  ")");
                }
            }
        }

        // H. 12.1-R2: the push of a bite (4,800 mm/s) comes on top of the walk, and friction brakes it
        {
            using physics::CharacterBody;
            using physics::LocomotionMode;
            using physics::PhysicsWorld;
            const PhysicsWorld::SdfMmFn level = [](Vec3Mm p_mm) -> std::int64_t { return p_mm.y; };
            const PhysicsWorld::SdfMmFn wall_at_500 = [](Vec3Mm p_mm) -> std::int64_t {
                return std::min<std::int64_t>(p_mm.y, 500LL - p_mm.x);
            };
            physics::EnvironmentProbe rock{};
            physics::EnvironmentProbe ice{};
            ice.surface_friction_mu_q16 = 5'243;
            const auto standing = [] {
                CharacterBody b{};
                b.grounded = true;
                return b;
            };
            const auto move = [](CharacterBody& b, const physics::MoveInput& in, const physics::EnvironmentProbe& env,
                                 const PhysicsWorld::SdfMmFn& sdf, int steps) {
                for (int t = 0; t < steps; ++t)
                    PhysicsWorld::move_character(b, in, env, sdf, 17);
            };
            const auto at_rest = [](const CharacterBody& b) {
                return b.push_mm_s == Vec3Mm{} && b.vel_mm_s == Vec3Mm{};
            };

            // Dry rock (mu = 0.70) takes 116 mm/s per step of 17 ms: the body comes to rest 1,626 mm away
            CharacterBody thrown = standing();
            PhysicsWorld::push_character(thrown, 4'800LL, 0LL);
            move(thrown, {}, rock, level, 41);
            CHECK(thrown.push_mm_s.x == 44LL);
            move(thrown, {}, rock, level, 1);
            CHECK_MSG(at_rest(thrown) && thrown.pos.x_mm == 1'626LL && thrown.pos.y_mm == 0LL && thrown.pos.z_mm == 0LL,
                      "12.1-R2: thrown to x=" + std::to_string(thrown.pos.x_mm) + " mm");

            // Walking against it does not end it: both movements add up
            physics::MoveInput against{};
            against.wish_dir_x_q16 = -65'536;
            CharacterBody walked = standing();
            CharacterBody both = standing();
            PhysicsWorld::push_character(both, 4'800LL, 0LL);
            move(walked, against, rock, level, 60);
            move(both, against, rock, level, 60);
            CHECK_MSG(std::llabs(both.pos.x_mm - walked.pos.x_mm - thrown.pos.x_mm) <= 60LL,
                      "12.1-R2: against the walk, x=" + std::to_string(both.pos.x_mm) + " mm");

            // A wall ends it, and only in its own direction
            CharacterBody at_wall = standing();
            PhysicsWorld::push_character(at_wall, 3'840LL, 2'880LL);
            move(at_wall, {}, rock, wall_at_500, 8);
            CHECK_MSG(at_wall.pos.x_mm > 200LL && at_wall.pos.x_mm <= 340LL && at_wall.push_mm_s.x == 0LL &&
                          at_wall.push_mm_s.z > 0LL,
                      "12.1-R2: at the wall, x=" + std::to_string(at_wall.pos.x_mm) + " mm");

            // Ice carries the body on as after a run of the same speed
            CharacterBody pushed_on_ice = standing();
            CharacterBody ran_onto_ice = standing();
            PhysicsWorld::push_character(pushed_on_ice, 4'800LL, 0LL);
            ran_onto_ice.vel_mm_s.x = 4'800LL;
            move(pushed_on_ice, {}, ice, level, 120);
            move(ran_onto_ice, {}, ice, level, 120);
            CHECK_MSG(pushed_on_ice.pos.x_mm == ran_onto_ice.pos.x_mm && pushed_on_ice.pos.x_mm > 5'000LL,
                      "12.1-R2: on ice, x=" + std::to_string(pushed_on_ice.pos.x_mm) + " mm");

            // Pulling up onto a ledge and flying end it
            CharacterBody mantling = standing();
            mantling.mantling = true;
            PhysicsWorld::push_character(mantling, 4'800LL, 0LL);
            move(mantling, {}, rock, level, 1);
            CHECK(mantling.push_mm_s == Vec3Mm{} && mantling.pos.x_mm == 0LL);
            CharacterBody flying = standing();
            physics::MoveInput fly{};
            fly.want_fly = true;
            PhysicsWorld::push_character(flying, 4'800LL, 0LL);
            move(flying, fly, rock, level, 1);
            CHECK(flying.mode == LocomotionMode::Fly && at_rest(flying) && flying.pos.x_mm == 0LL);
        }
    }

    // 4.26 Part 6.1 Conformance Verification: Water-table Formula, Bridson 2*r Halo, SoS Bowyer-Watson Delaunay,
    // Reversed Dijkstra Cost/Tie-Break, Monotonic Flow Sizing, 9-Process Precedence, MegaCavern & Pacing (§6.1)
    {
        using namespace islwe::generation;
        WorldKey s61_key{};
        s61_key[0] = 0x61u;
        s61_key[7] = 0xC4u;
        geology::GeologyContext s61_ctx{};
        s61_ctx.world_key = s61_key;

        // (a) 6.1-R2: sample_water_table_y_mm exact Q16.16 formula, Y-invariance, and macro-seam continuity
        {
            const WorldPosition p_ref{MacroCoord{0, 0, 0}, CellCoord{3, -2, 5},
                                      LocalMillimeters{12'345, 7'890, 44'321}};
            const WorldPosition p_y_shift{MacroCoord{0, -4, 0}, CellCoord{3, 19, 5},
                                          LocalMillimeters{12'345, -18'110, 44'321}};
            const std::int64_t gx = p_ref.macro.x * kMacroExtentMm +
                                    static_cast<std::int64_t>(p_ref.cell.x) * kCellExtentMm + p_ref.local_mm.x;
            const std::int64_t gz = p_ref.macro.z * kMacroExtentMm +
                                    static_cast<std::int64_t>(p_ref.cell.z) * kCellExtentMm + p_ref.local_mm.z;
            const std::int64_t exp_wt =
                -185'000LL +
                math::mul_q16(math::fbm_gradient_noise3(s61_key, 0xA901u, Vec3Mm{gx, 0LL, gz}, 524'288LL, 3),
                              120'000LL) +
                math::mul_q16(math::grad_noise3_q16(s61_key, 0xA902u, Vec3Mm{gx, 0LL, gz}, 131'072LL).value_q16,
                              24'000LL);
            const std::int64_t got_wt = speleogenesis::sample_water_table_y_mm(s61_ctx, p_ref);
            CHECK(got_wt == exp_wt);
            CHECK(speleogenesis::sample_water_table_y_mm(s61_ctx, p_y_shift) == got_wt);

            // Macro seam continuity across macro boundary X = kMacroExtentMm
            const WorldPosition p_seam_a{MacroCoord{0, 0, 0}, CellCoord{kCellsPerMacroAxis - 1, 0, 4},
                                         LocalMillimeters{kCellExtentMm - 10, 0, 2'000}};
            const WorldPosition p_seam_b{MacroCoord{1, 0, 0}, CellCoord{0, 0, 4}, LocalMillimeters{10, 0, 2'000}};
            CHECK(std::llabs(speleogenesis::sample_water_table_y_mm(s61_ctx, p_seam_a) -
                             speleogenesis::sample_water_table_y_mm(s61_ctx, p_seam_b)) < 50LL);
        }

        // (b) 6.1-R3, 6.1-R4, 6.1-R5, 6.1-R6: Regional network pipeline invariants
        {
            const speleogenesis::RegionCoord r0{1, -1, 0};
            const speleogenesis::RegionCoord r1{2, -1, 0};
            const auto net0_res = speleogenesis::generate_regional_cave_network(s61_ctx, r0, 2u);
            const auto net0_rep = speleogenesis::generate_regional_cave_network(s61_ctx, r0, 2u);
            const auto net1_res = speleogenesis::generate_regional_cave_network(s61_ctx, r1, 2u);
            CHECK(net0_res.has_value() && net0_rep.has_value() && net1_res.has_value());
            if (net0_res && net0_rep && net1_res) {
                const auto& net0 = *net0_res;
                const auto& rep = *net0_rep;
                const auto& net1 = *net1_res;

                // 6.1-R3: Untruncated Bridson (k=30, full 2*r halo, 5x5x5 stencil) & strict r_min separation
                CHECK(speleogenesis::kRegionalBridsonK == 30u);
                CHECK(net0.bridson_r_min_mm == speleogenesis::kRegionalPoissonRMinMm);
                CHECK(net0.bridson_r_min_mm == 1'048'576LL);
                CHECK(net0.bridson_cell_mm == (1'048'576LL * 37'837LL) / 65'536LL);
                CHECK(net0.bridson_halo_mm == 2'097'152LL);
                CHECK(net0.bridson_k_attempts == 30u);
                CHECK(net0.bridson_exhausted_active_list);
                CHECK(net0.halo_face_coverage_mask == 0x3Fu);
                CHECK(net0.halo_anchor_count >= 100u);
                CHECK(net0.nodes.size() >= 16u);
                const WideInt128 rmin_sq = wide_mul_i64(1'048'576LL, 1'048'576LL);
                bool all_pairs_ok = true;
                for (std::size_t i = 0; i < net0.nodes.size(); ++i) {
                    CHECK(!net0.nodes[i].is_halo_anchor);
                    for (std::size_t j = i + 1u; j < net0.nodes.size(); ++j) {
                        const std::int64_t dx = net0.nodes[j].region_local_mm.x - net0.nodes[i].region_local_mm.x;
                        const std::int64_t dy = net0.nodes[j].region_local_mm.y - net0.nodes[i].region_local_mm.y;
                        const std::int64_t dz = net0.nodes[j].region_local_mm.z - net0.nodes[i].region_local_mm.z;
                        const WideInt128 d2 =
                            wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
                        if (wide_cmp_u(d2, rmin_sq) < 0) all_pairs_ok = false;
                    }
                }
                CHECK(all_pairs_ok);

                // Direct Bridson k=30 vs k=1 saturation & full core+halo pairwise spacing + 2*r Euclidean halo proof
                const auto& prof2_ref = speleogenesis::canonical_vertical_profile(2u);
                const auto b30 = speleogenesis::sample_regional_bridson_3d(s61_key, r0, prof2_ref, 0u, 30u);
                const auto b1 = speleogenesis::sample_regional_bridson_3d(s61_key, r0, prof2_ref, 0u, 1u);
                CHECK(b30.exhausted_active_list && b30.halo_face_coverage_mask == 0x3Fu);
                CHECK(b30.core_pts.size() + b30.halo_pts.size() > b1.core_pts.size() + b1.halo_pts.size());
                std::vector<Vec3Mm> combined_pts = b30.core_pts;
                combined_pts.insert(combined_pts.end(), b30.halo_pts.begin(), b30.halo_pts.end());
                const WideInt128 halo_sq =
                    wide_mul_i64(speleogenesis::kRegionalPoissonHaloMm, speleogenesis::kRegionalPoissonHaloMm);
                bool full_bridson_ok = true;
                for (std::size_t i = 0; i < b30.halo_pts.size(); ++i) {
                    const Vec3Mm hp = b30.halo_pts[i];
                    const std::int64_t ox =
                        (hp.x < 0)
                            ? -hp.x
                            : ((hp.x > speleogenesis::kRegionExtentMm) ? (hp.x - speleogenesis::kRegionExtentMm) : 0LL);
                    const std::int64_t oy =
                        (hp.y < 0)
                            ? -hp.y
                            : ((hp.y > speleogenesis::kRegionExtentMm) ? (hp.y - speleogenesis::kRegionExtentMm) : 0LL);
                    const std::int64_t oz =
                        (hp.z < 0)
                            ? -hp.z
                            : ((hp.z > speleogenesis::kRegionExtentMm) ? (hp.z - speleogenesis::kRegionExtentMm) : 0LL);
                    const WideInt128 hd2 =
                        wide_add(wide_add(wide_mul_i64(ox, ox), wide_mul_i64(oy, oy)), wide_mul_i64(oz, oz));
                    if (wide_cmp_u(hd2, halo_sq) > 0) full_bridson_ok = false;
                }
                for (std::size_t i = 0; i < combined_pts.size() && full_bridson_ok; ++i) {
                    for (std::size_t j = i + 1u; j < combined_pts.size(); ++j) {
                        const std::int64_t dx = combined_pts[j].x - combined_pts[i].x;
                        const std::int64_t dy = combined_pts[j].y - combined_pts[i].y;
                        const std::int64_t dz = combined_pts[j].z - combined_pts[i].z;
                        const WideInt128 d2 =
                            wide_add(wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz));
                        if (wide_cmp_u(d2, rmin_sq) < 0) {
                            full_bridson_ok = false;
                            break;
                        }
                    }
                }
                CHECK(full_bridson_ok);

                // 6.1-R4: SoS Bowyer-Watson 3D Delaunay tetrahedra + connected graph + adjacent region distinctness
                CHECK(net0.delaunay_tet_count > 0u);
                CHECK(net0.edges.size() == rep.edges.size());
                CHECK(net0.delaunay_tet_count == rep.delaunay_tet_count);
                CHECK(!net0.edges.empty() && !net1.edges.empty());
                if (!net0.nodes.empty() && !net1.nodes.empty()) {
                    CHECK(net0.nodes[0].pos != net1.nodes[0].pos);
                }
                const auto g_sem = speleogenesis::extract_semantic_graph_gamma_s(net0);
                std::vector<bool> vis(net0.nodes.size(), false);
                std::vector<std::vector<std::uint32_t>> adj_u(net0.nodes.size());
                for (const auto& [u, v] : g_sem.edges) {
                    if (u < net0.nodes.size() && v < net0.nodes.size()) {
                        adj_u[u].push_back(v);
                        adj_u[v].push_back(u);
                    }
                }
                std::vector<std::uint32_t> bfs{0u};
                vis[0] = true;
                for (std::size_t q = 0; q < bfs.size(); ++q) {
                    for (const std::uint32_t nb : adj_u[bfs[q]]) {
                        if (!vis[nb]) {
                            vis[nb] = true;
                            bfs.push_back(nb);
                        }
                    }
                }
                CHECK(bfs.size() == net0.nodes.size());

                // 6.1-R6: Downstream topological Q_e accumulation & monotonic conduit radius sizing
                CHECK(speleogenesis::size_conduit_radius_mm(0LL) == 2'000);
                CHECK(speleogenesis::size_conduit_radius_mm(40'000LL) <
                      speleogenesis::size_conduit_radius_mm(400'000LL));
                CHECK(speleogenesis::size_conduit_radius_mm(400'000LL) <= 14'000);
                std::int64_t total_source_q = 0;
                std::int64_t max_sink_q = 0;
                for (const auto& rn : net0.nodes) {
                    if (rn.is_infiltration_source) total_source_q += rn.flow_q_mL_s;
                    if (rn.is_spring_or_sump) max_sink_q = std::max(max_sink_q, rn.flow_q_mL_s);
                }
                CHECK(total_source_q > 0 && max_sink_q >= total_source_q / 8LL);
                bool trunks_monotonic = true;
                for (const auto& e : net0.edges) {
                    if (e.is_drainage_trunk && e.a < net0.nodes.size() && e.b < net0.nodes.size()) {
                        if (net0.nodes[e.b].flow_q_mL_s < net0.nodes[e.a].flow_q_mL_s) {
                            trunks_monotonic = false;
                        }
                        CHECK(e.radius_mm == speleogenesis::size_conduit_radius_mm(e.flow_q_mL_s));
                    }
                }
                CHECK(trunks_monotonic);

                // 6.1-R10: Decoupled non-zero pacing metrics
                CHECK(net0.pacing.void_volume_fraction_q16 > 0);
                CHECK(net0.pacing.traversable_network_density_q16 > 0);
                CHECK(net0.pacing.landmark_content_density_q16 > 0);
            }
        }

        // (c) 6.1-R5: Explicit §6.1.1 conduit cost weights in Q16.16 (22938, 16384, 19661, 9830, 65536)
        {
            speleogenesis::ConduitCostInputs base{};
            base.length_mm = 100'000LL;
            base.dy_mm = 0LL;
            base.solubility_u16 = 65'536LL;
            base.permeability_u16 = 65'536LL;
            base.joint_misalign_q16 = 0LL;
            base.aquiclude_barrier = false;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(base) == math::mul_q16(100'000LL, 1LL));

            auto c_lith = base;
            c_lith.solubility_u16 = 0LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_lith) == math::mul_q16(100'000LL, 22'938LL));

            auto c_perm = base;
            c_perm.permeability_u16 = 0LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_perm) == math::mul_q16(100'000LL, 16'384LL));

            auto c_up = base;
            c_up.dy_mm = 100'000LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_up) == math::mul_q16(100'000LL, 19'661LL));
            auto c_down = base;
            c_down.dy_mm = -100'000LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_down) == math::mul_q16(100'000LL, 1LL));

            auto c_joint = base;
            c_joint.joint_misalign_q16 = 65'536LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_joint) == math::mul_q16(100'000LL, 9'830LL));

            auto c_bar = base;
            c_bar.aquiclude_barrier = true;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_bar) == math::mul_q16(100'000LL, 65'536LL));

            auto c_double = c_lith;
            c_double.length_mm = 200'000LL;
            CHECK(speleogenesis::compute_regional_conduit_cost_q16(c_double) == math::mul_q16(200'000LL, 22'938LL));

            // Canonical ALG-CAVE-DISPATCH-v3 4-key tie-break permutation invariance:
            // (process_priority ASC, f_cost_q16 ASC, g_cost_q16 ASC, dst_node_id ASC)
            const std::array<speleogenesis::CaveDispatchCandidate, 5> expected_disp = {{
                {1u, 1'000'000LL, 200'000LL, 99u},
                {2u, 500'000LL, 300'000LL, 50u},
                {2u, 700'000LL, 100'000LL, 20u},
                {2u, 700'000LL, 150'000LL, 5u},
                {2u, 700'000LL, 150'000LL, 12u},
            }};
            auto check_disp_perm = [&](std::vector<speleogenesis::CaveDispatchCandidate> v) {
                speleogenesis::sort_cave_dispatch_candidates(v);
                CHECK(v.size() == expected_disp.size());
                for (std::size_t i = 0u; i < expected_disp.size(); ++i) {
                    CHECK(v[i].process_priority == expected_disp[i].process_priority &&
                          v[i].f_cost_q16 == expected_disp[i].f_cost_q16 &&
                          v[i].g_cost_q16 == expected_disp[i].g_cost_q16 &&
                          v[i].dst_node_id == expected_disp[i].dst_node_id);
                }
            };
            check_disp_perm({expected_disp[0], expected_disp[1], expected_disp[2], expected_disp[3], expected_disp[4]});
            check_disp_perm({expected_disp[4], expected_disp[3], expected_disp[2], expected_disp[1], expected_disp[0]});
            check_disp_perm({expected_disp[2], expected_disp[4], expected_disp[0], expected_disp[3], expected_disp[1]});
        }

        // (d) 6.1-R7: Complete §6.1.1 9-process precedence table, boundary conditions & karst scaling
        {
            const WorldPosition p_wt{MacroCoord{0, 0, 0}, CellCoord{2, -3, 2}, LocalMillimeters{4'000, 0, 4'000}};
            const std::int64_t wt = speleogenesis::sample_water_table_y_mm(s61_ctx, p_wt);
            auto wp_at_dy = [&](std::int64_t desired_dy_mm) -> WorldPosition {
                const std::int64_t gy = wt + desired_dy_mm;
                const std::int64_t base_y = static_cast<std::int64_t>(p_wt.cell.y) * kCellExtentMm + p_wt.local_mm.y;
                return *offset_world_position(p_wt, Vec3Mm{0LL, gy - base_y, 0LL});
            };

            geology::GeologySample g{};
            g.province.lithology = geology::LithologyClass::CryoGlacialShelf;
            g.regime = geology::DepthRegime::EpikarstVadose;
            g.temperature_mK = 273'149;
            g.rock_id = 9u;
            g.intrusion.thermal_plume_mK = 5'000;
            g.h2s_upwelling = true;
            g.fault.in_damage_zone = true;
            // Overlap 1 > 2/4/5/7 -> IceCave
            auto cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-20'000), g);
            CHECK(cs.process == speleogenesis::CaveProcess::IceCave && cs.suggested_radius_mm == 3'600);
            // T == 273,150 mK does NOT trigger IceCave -> falls through to EvaporiteGeode (#2)
            g.temperature_mK = 273'150;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-20'000), g);
            CHECK(cs.process == speleogenesis::CaveProcess::EvaporiteGeode && cs.suggested_radius_mm == 7'800);
            // regime != EpikarstVadose does NOT trigger IceCave even with T < 273,150
            g.temperature_mK = 260'000;
            g.regime = geology::DepthRegime::EpiphreaticKarstCoal;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-20'000), g);
            CHECK(cs.process == speleogenesis::CaveProcess::EvaporiteGeode);

            // thermal_plume == 2000 boundary -> falls through to #3 LavaTube when rock=7 (basalt)
            g.rock_id = 7u;
            g.intrusion.thermal_plume_mK = 2'000;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-20'000), g);
            CHECK(cs.process == speleogenesis::CaveProcess::LavaTube && cs.suggested_radius_mm == 4'200);

            // #2 > #3 priority when rock=9 + plume=2001 vs #4 Hypogene at dy == -12001 vs -12000
            g.rock_id = 1u;
            g.effective_gsi = 78;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-12'001), g);
            CHECK(cs.process == speleogenesis::CaveProcess::HypogeneSulfuric && cs.suggested_radius_mm == 16'000 &&
                  cs.is_megachamber);
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(-12'000), g);
            CHECK(cs.process != speleogenesis::CaveProcess::HypogeneSulfuric);

            // #5 Soluble Karst (limestone id=2) bands + karst_solubility_scale_u16 clamp [0.70, 1.30]
            g.h2s_upwelling = false;
            g.rock_id = 2u;
            auto k_low = s61_ctx;
            k_low.karst_solubility_scale_u16 = 0u; // clamp 45875
            auto k_mid = s61_ctx;
            k_mid.karst_solubility_scale_u16 = 32'768u; // exact 65536
            auto k_hi = s61_ctx;
            k_hi.karst_solubility_scale_u16 = 65'535u; // clamp 85196
            CHECK(speleogenesis::sample_cave(k_mid, wp_at_dy(4'001), g).process ==
                      speleogenesis::CaveProcess::VadoseKarst &&
                  speleogenesis::sample_cave(k_mid, wp_at_dy(4'001), g).suggested_radius_mm == 3'400);
            CHECK(speleogenesis::sample_cave(k_mid, wp_at_dy(4'000), g).process ==
                      speleogenesis::CaveProcess::EpiphreaticKeyhole &&
                  speleogenesis::sample_cave(k_mid, wp_at_dy(-4'000), g).suggested_radius_mm == 3'800);
            CHECK(speleogenesis::sample_cave(k_mid, wp_at_dy(-4'001), g).process ==
                      speleogenesis::CaveProcess::PhreaticConduit &&
                  speleogenesis::sample_cave(k_mid, wp_at_dy(-4'001), g).suggested_radius_mm == 3'600);
            CHECK(speleogenesis::sample_cave(k_low, wp_at_dy(5'000), g).suggested_radius_mm ==
                  static_cast<std::int32_t>(math::mul_q16(3'400LL, 45'875LL)));
            CHECK(speleogenesis::sample_cave(k_hi, wp_at_dy(5'000), g).suggested_radius_mm ==
                  static_cast<std::int32_t>(math::mul_q16(3'400LL, 85'196LL)));

            // #6 TalusCollapse (base_gsi < 45 & effective_gsi < 45), #7 TectonicFissure, #8 Intact
            g.rock_id = 3u; // shale base_gsi=42
            g.effective_gsi = 68;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(0), g);
            CHECK(cs.process == speleogenesis::CaveProcess::TalusCollapse && cs.suggested_radius_mm == 4'800);
            g.rock_id = 1u; // granite base_gsi=78
            g.effective_gsi = 44;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(0), g);
            CHECK(cs.process == speleogenesis::CaveProcess::TalusCollapse && cs.suggested_radius_mm == 4'800);
            g.effective_gsi = 78;
            g.fault.in_damage_zone = false;
            g.fault.fracture_accepted = true;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(0), g);
            CHECK(cs.process == speleogenesis::CaveProcess::TectonicFissure && cs.suggested_radius_mm == 2'600 &&
                  cs.causal_cave_present);
            g.fault.fracture_accepted = false;
            cs = speleogenesis::sample_cave(s61_ctx, wp_at_dy(0), g);
            CHECK(!cs.causal_cave_present && cs.suggested_radius_mm == 1'900);
        }

        // (e) 6.1-R9 & 6.1-R10: Runtime connection via InfiniteWorldStreamer (multi-chunk MegaCavern + Quiet Transit)
        {
            Seed128 rt_seed{};
            rt_seed[0] = 0x5Au;
            runtime::InfiniteWorldStreamer rt_streamer(rt_seed, 0u);

            constexpr speleogenesis::RegionCoord kMegaRegion{-4, -1, -1};
            const auto probe_plan =
                rt_streamer.ensure_plan(kMegaRegion.x * (kRegionExtentMm / kChunkExtentMm) + 64LL, -64LL,
                                        kMegaRegion.z * (kRegionExtentMm / kChunkExtentMm) + 64LL);
            const std::shared_ptr<const speleogenesis::RegionCaveNetwork> mega_net =
                rt_streamer.ensure_region_network(kMegaRegion, probe_plan->region_profile_id);
            CHECK(mega_net && !mega_net->mega_caverns.empty());
            if (mega_net && !mega_net->mega_caverns.empty()) {
                const auto& mc = mega_net->mega_caverns[0];
                CHECK(mc.span_x_mm >= 350'000LL && mc.span_x_mm <= 2'400'000LL);
                CHECK(mc.span_z_mm >= 350'000LL && mc.span_z_mm <= 2'400'000LL);
                CHECK(mc.vault_height_mm >= 80'000LL && mc.vault_height_mm <= 320'000LL);
                CHECK(mc.ceiling_overburden_mm >= 45'000LL);
                CHECK(mc.arch_safety_factor_q16 >= 98'304);
                CHECK(mc.arch_support_envelope_mm >= 3'600 && mc.watershed_discharge_mL_s > 0 &&
                      mc.mist_layer_top_y_mm > mc.lake_level_mm && mc.mist_density_u16 > 0u);

                // Pinned MegaCavern chunks & lake chunk (GATE-2-R1)
                static constexpr std::array<ChunkCoord3D, 4> kMegaChunks = {
                    ChunkCoord3D{-411, -63, -121},
                    ChunkCoord3D{-411, -63, -120},
                    ChunkCoord3D{-411, -63, -118},
                    ChunkCoord3D{-410, -63, -120},
                };
                for (const auto& cc : kMegaChunks) {
                    CHECK(rt_streamer.ensure_plan(cc.x, cc.y, cc.z)->in_mega_cavern);
                }
                constexpr ChunkCoord3D kMegaLakeChunk{-410, -67, -119};
                const auto wp_lake = rt_streamer.ensure_plan(kMegaLakeChunk.x, kMegaLakeChunk.y, kMegaLakeChunk.z);
                CHECK(wp_lake->in_mega_cavern && wp_lake->has_water);
                const ChunkCoord3D hit_chunk = kMegaChunks[0];
                const auto hit_plan = rt_streamer.ensure_plan(hit_chunk.x, hit_chunk.y, hit_chunk.z);
                {
                    CHECK(hit_plan->mega_vault.arch_support_envelope_mm == mc.arch_support_envelope_mm &&
                          hit_plan->mega_vault.watershed_discharge_mL_s == mc.watershed_discharge_mL_s &&
                          hit_plan->mega_vault.mist_layer_top_y_mm == mc.mist_layer_top_y_mm &&
                          hit_plan->mega_vault.mist_density_u16 == mc.mist_density_u16);
                    const float d_inside = rt_streamer.eval_world_sdf_global_mm(hit_plan->mega_vault.center_mm);
                    const float d_above_ceil = rt_streamer.eval_world_sdf_global_mm(
                        Vec3Mm{hit_plan->mega_vault.center_mm.x, hit_plan->mega_vault.ceiling_y_mm + 24'000LL,
                               hit_plan->mega_vault.center_mm.z});
                    CHECK(d_inside > 15.0f);
                    CHECK(d_above_ceil < d_inside);

                    const auto mega_rules = config::resolve_rule_stack("determinism_reference", rt_seed);
                    CHECK(mega_rules.has_value());
                    if (mega_rules) {
                        world::World w_mega = world::World::create(rt_seed, *mega_rules);
                        rt_streamer.sync_chunk_to_world(w_mega, hit_chunk);
                        bool saw_arch_support = false;
                        for (const auto& sp : w_mega.Rho.spans) {
                            if (sp.chunk == hit_chunk && sp.column_support_mm > 0 && sp.safety_factor_q16 > 0) {
                                saw_arch_support = true;
                            }
                        }
                        CHECK_MSG(saw_arch_support,
                                  "6.1-R9: MegaCavern chunk sync must couple arch_support_envelope_mm into Rho");
                    }
                }
            }

            // 6.1-R10: Quiet transit vs populated NaturalCavern at pinned chunks (GATE-2-R1)
            constexpr ChunkCoord3D kQuietChunk{0, -4, 5};
            constexpr ChunkCoord3D kLandmarkChunk{6, -4, 4};
            const auto np_q = rt_streamer.ensure_plan(kQuietChunk.x, kQuietChunk.y, kQuietChunk.z);
            const auto np_l = rt_streamer.ensure_plan(kLandmarkChunk.x, kLandmarkChunk.y, kLandmarkChunk.z);
            CHECK(np_q->archetype == runtime::ChunkArchetype::NaturalCavern && !np_q->in_mega_cavern &&
                  np_q->is_quiet_transit && np_q->secondary_lobes.empty());
            CHECK(np_l->archetype == runtime::ChunkArchetype::NaturalCavern && !np_l->in_mega_cavern &&
                  !np_l->is_quiet_transit);
        }
    }

    // 4.27 Phase 4 Catch-Up (v3.2.1 PR #38): §6.2 N-Way 3D Weaving, District/BoundaryContract Slicing,
    // 4.194 km Spanning Lattice, VerticalMorphologyProfile (1..5), CaveSkeleton & Gamma_{S,G,N}
    {
        using namespace islwe::generation;

        // (a) 6.2-R1: ALG-ENCOUNTER-NWAY-v3 all 4 dispositions, envelope clamping, hard_lock conflict & resolved edges
        {
            const AabbMm env_62{Vec3Mm{0, 8'000, 0}, Vec3Mm{40'000, 16'000, 40'000}};
            const auto prof2 = speleogenesis::canonical_vertical_profile(2u);
            const std::vector<speleogenesis::PassageFeature3D> nway_cases = {
                {101u, 0u, Vec3Mm{10'000, 12'000, 5'000}, Vec3Mm{10'000, 12'000, 15'000}, 2'000, true, true, 5u, 10u,
                 true, false, 70},
                {102u, 1u, Vec3Mm{5'000, 12'000, 10'000}, Vec3Mm{15'000, 12'000, 10'000}, 2'000, false, false, 4u, 20u,
                 true, false, 70},
                {103u, 2u, Vec3Mm{25'000, 12'000, 20'000}, Vec3Mm{25'000, 12'000, 32'000}, 2'000, false, false, 3u, 30u,
                 false, true, 65},
            };
            const auto res_ir = speleogenesis::resolve_nway_encounters(wk, nway_cases, env_62, prof2, 128, 8, 8u);
            CHECK(res_ir.converged && res_ir.resolutions.size() >= 1u);
            bool saw_intersect = false;
            bool saw_breach = false;
            for (const auto& er : res_ir.resolutions) {
                if (er.disposition == speleogenesis::EncounterDisposition::Intersect) saw_intersect = true;
                if (er.disposition == speleogenesis::EncounterDisposition::ReserveForHistoricalBreach)
                    saw_breach = true;
            }
            CHECK(saw_intersect && !saw_breach);

            const std::vector<speleogenesis::PassageFeature3D> breach_pair = {
                {201u, 0u, Vec3Mm{10'000, 12'000, 10'000}, Vec3Mm{20'000, 12'000, 10'000}, 2'000, true, false, 2u, 5u,
                 false, false, 70},
                {202u, 1u, Vec3Mm{15'000, 12'000, 5'000}, Vec3Mm{15'000, 12'000, 15'000}, 2'000, false, false, 1u, 9u,
                 false, true, 70},
            };
            const auto res_br = speleogenesis::resolve_nway_encounters(wk, breach_pair, env_62, prof2, 128, 0, 8u);
            CHECK(res_br.converged && res_br.resolutions.size() == 1u &&
                  res_br.resolutions[0].disposition == speleogenesis::EncounterDisposition::ReserveForHistoricalBreach);

            // Converging GradeSeparate inside vertical envelope bounds (ALG-ENCOUNTER-NWAY-v3)
            const std::vector<speleogenesis::PassageFeature3D> gs_pair = {
                {251u, 0u, Vec3Mm{10'000, 9'500, 10'000}, Vec3Mm{20'000, 9'500, 10'000}, 1'000, true, false, 2u, 5u,
                 false, false, 70},
                {252u, 1u, Vec3Mm{15'000, 9'500, 5'000}, Vec3Mm{15'000, 9'500, 15'000}, 1'000, false, false, 1u, 9u,
                 false, false, 70},
            };
            const auto res_gs = speleogenesis::resolve_nway_encounters(wk, gs_pair, env_62, prof2, 128, 0, 8u);
            CHECK(res_gs.converged && res_gs.resolutions.size() == 1u &&
                  res_gs.resolutions[0].disposition == speleogenesis::EncounterDisposition::GradeSeparate &&
                  res_gs.resolutions[0].resolved_clearance_mm >= res_gs.resolutions[0].required_septum_mm);
            CHECK(res_gs.resolved_features.size() == 2u && res_gs.resolved_features[1].p0_mm.x == 15'000LL &&
                  res_gs.resolved_features[1].p0_mm.y != 9'500LL);

            // Reroute under tight vertical ceiling so Y GradeSeparate cannot fit inside envelope
            const AabbMm flat_env{Vec3Mm{0, 9'500, 0}, Vec3Mm{60'000, 14'500, 60'000}};
            const std::vector<speleogenesis::PassageFeature3D> reroute_pair = {
                {301u, 0u, Vec3Mm{15'000, 12'000, 20'000}, Vec3Mm{35'000, 12'000, 20'000}, 2'000, true, false, 3u, 10u,
                 false, false, 70},
                {302u, 1u, Vec3Mm{25'000, 12'000, 15'000}, Vec3Mm{25'000, 12'000, 25'000}, 2'000, false, false, 1u, 20u,
                 false, false, 70},
            };
            const auto res_rr = speleogenesis::resolve_nway_encounters(wk, reroute_pair, flat_env, prof2, 128, 0, 8u);
            CHECK(res_rr.converged && !res_rr.resolutions.empty() &&
                  res_rr.resolutions[0].disposition == speleogenesis::EncounterDisposition::Reroute &&
                  res_rr.resolutions[0].resolved_clearance_mm >= res_rr.resolutions[0].required_septum_mm);

            // Overlapping hard-locked pair must return converged == false rather than silent pass
            const std::vector<speleogenesis::PassageFeature3D> hl_pair = {
                {401u, 0u, Vec3Mm{10'000, 12'000, 10'000}, Vec3Mm{20'000, 12'000, 10'000}, 2'000, true, false, 2u, 10u,
                 false, false, 70},
                {402u, 1u, Vec3Mm{15'000, 12'000, 5'000}, Vec3Mm{15'000, 12'000, 15'000}, 2'000, true, false, 1u, 20u,
                 false, false, 70},
            };
            const auto res_hl = speleogenesis::resolve_nway_encounters(wk, hl_pair, env_62, prof2, 128, 0, 8u);
            CHECK(!res_hl.converged);

            // All 6 ALG-ENCOUNTER-NWAY-v3 tie-break keys with colliding 3D segments & 128-bit StableId:
            // (hard_lock DESC, hydro_committed DESC, res_priority DESC, history_age ASC, FeatureId ASC, ordinal ASC)
            auto check_tie_winner = [&](speleogenesis::PassageFeature3D loser_first,
                                        speleogenesis::PassageFeature3D winner_second) {
                const auto tr =
                    speleogenesis::resolve_nway_encounters(wk, {loser_first, winner_second}, env_62, prof2, 128, 0, 8u);
                CHECK(tr.converged && !tr.resolutions.empty() && tr.resolved_features.size() == 2u &&
                      tr.resolved_features[0].feature_id == winner_second.feature_id &&
                      tr.resolved_features[0].local_ordinal == winner_second.local_ordinal &&
                      tr.resolved_features[0].p0_mm == winner_second.p0_mm &&
                      tr.resolved_features[0].p1_mm == winner_second.p1_mm &&
                      tr.resolved_features[1].p0_mm != loser_first.p0_mm &&
                      tr.resolutions[0].winner_feature_id == winner_second.feature_id &&
                      tr.resolutions[0].loser_feature_id == loser_first.feature_id);
            };
            using PF = speleogenesis::PassageFeature3D;
            const Vec3Mm ca0{10'000, 11'500, 10'000}, ca1{20'000, 11'500, 10'000};
            const Vec3Mm cb0{15'000, 11'500, 5'000}, cb1{15'000, 11'500, 15'000};
            check_tie_winner(PF{1u, 0u, ca0, ca1, 1'000, false, true, 9u, 1u},
                             PF{2u, 1u, cb0, cb1, 1'000, true, false, 1u, 99u});
            check_tie_winner(PF{1u, 0u, ca0, ca1, 1'000, false, false, 9u, 1u},
                             PF{2u, 1u, cb0, cb1, 1'000, false, true, 1u, 99u});
            check_tie_winner(PF{1u, 0u, ca0, ca1, 1'000, false, false, 4u, 1u},
                             PF{2u, 1u, cb0, cb1, 1'000, false, false, 7u, 99u});
            check_tie_winner(PF{1u, 0u, ca0, ca1, 1'000, false, false, 4u, 50u},
                             PF{2u, 1u, cb0, cb1, 1'000, false, false, 4u, 10u});
            check_tie_winner(PF{20u, 0u, ca0, ca1, 1'000, false, false, 4u, 10u},
                             PF{10u, 9u, cb0, cb1, 1'000, false, false, 4u, 10u});
            check_tie_winner(PF{10u, 2u, ca0, ca1, 1'000, false, false, 4u, 10u},
                             PF{10u, 1u, cb0, cb1, 1'000, false, false, 4u, 10u});
            {
                // 128-bit StableId hi/lo comparison
                PF hi_lose{10u, 0u, ca0, ca1, 1'000, false, false, 4u, 10u};
                hi_lose.stable_feature_id = StableId{2ull, 1ull};
                PF hi_win{20u, 1u, cb0, cb1, 1'000, false, false, 4u, 10u};
                hi_win.stable_feature_id = StableId{1ull, 999ull};
                const auto tr128 =
                    speleogenesis::resolve_nway_encounters(wk, {hi_lose, hi_win}, env_62, prof2, 128, 0, 8u);
                const StableId exp_win_sid{1ull, 999ull};
                const StableId exp_lose_sid{2ull, 1ull};
                CHECK(tr128.converged && !tr128.resolutions.empty() &&
                      tr128.resolutions[0].winner_stable_id == exp_win_sid &&
                      tr128.resolutions[0].loser_stable_id == exp_lose_sid);
            }

            // Isolate all 5 terms of required_septum_mm (base, d_sampling, d_structural, d_hydraulic, min_septum_mm)
            CHECK(speleogenesis::compute_required_septum_mm(128, 70, 0) == 2'400LL);
            CHECK(speleogenesis::compute_required_septum_mm(256, 70, 0) == 4'096LL);
            CHECK(speleogenesis::compute_required_septum_mm(128, 40, 0) == 3'200LL);
            CHECK(speleogenesis::compute_required_septum_mm(128, 70, 20) == 4'800LL);
            {
                const auto prof5 = speleogenesis::canonical_vertical_profile(5u);
                const auto rs5 = speleogenesis::resolve_nway_encounters(wk, gs_pair, env_62, prof5, 128, 0, 8u);
                CHECK(!rs5.resolutions.empty() && rs5.resolutions[0].required_septum_mm == 3'200LL);
            }

            // Isolate needed_shift > 18,000 mm triggering Reroute inside a tall vertical envelope
            {
                const AabbMm tall_env{Vec3Mm{0, 0, 0}, Vec3Mm{120'000, 120'000, 120'000}};
                const std::vector<speleogenesis::PassageFeature3D> huge_pair = {
                    {501u, 0u, Vec3Mm{40'000, 60'000, 50'000}, Vec3Mm{80'000, 60'000, 50'000}, 10'000, true, false, 3u,
                     1u, false, false, 70},
                    {502u, 1u, Vec3Mm{60'000, 60'000, 40'000}, Vec3Mm{60'000, 60'000, 60'000}, 10'000, false, false, 1u,
                     2u, false, false, 70},
                };
                const auto res_huge =
                    speleogenesis::resolve_nway_encounters(wk, huge_pair, tall_env, prof2, 128, 0, 8u);
                CHECK(!res_huge.resolutions.empty() &&
                      res_huge.resolutions[0].disposition == speleogenesis::EncounterDisposition::Reroute);
            }

            // Isolate Philox "ISLWE/CAVE/SKELETON" vertical-segment Reroute (dx==0 && dz==0) & retry_ordinal
            // sensitivity
            {
                const AabbMm vflat_env{Vec3Mm{0, 8'000, 0}, Vec3Mm{40'000, 16'000, 40'000}};
                const std::vector<speleogenesis::PassageFeature3D> vert_pair = {
                    {601u, 0u, Vec3Mm{20'000, 10'000, 20'000}, Vec3Mm{20'000, 14'000, 20'000}, 1'500, true, false, 3u,
                     1u, false, false, 70},
                    {602u, 1u, Vec3Mm{20'000, 10'000, 20'000}, Vec3Mm{20'000, 14'000, 20'000}, 1'500, false, false, 1u,
                     2u, false, false, 70},
                };
                const auto vr_a =
                    speleogenesis::resolve_nway_encounters(wk, vert_pair, vflat_env, prof2, 128, 0, 8u, 0u);
                const auto vr_b =
                    speleogenesis::resolve_nway_encounters(wk, vert_pair, vflat_env, prof2, 128, 0, 8u, 0u);
                CHECK(
                    vr_a.converged && !vr_a.resolutions.empty() &&
                    vr_a.resolutions[0].disposition == speleogenesis::EncounterDisposition::Reroute &&
                    vr_a.resolutions[0].applied_offset_mm == vr_b.resolutions[0].applied_offset_mm &&
                    (vr_a.resolutions[0].applied_offset_mm.x != 0LL || vr_a.resolutions[0].applied_offset_mm.z != 0LL));
                bool differs_by_key_or_retry = false;
                const WorldKey wk_alt = derive_world_key(seed128_from_u64(99999ull, 7ull));
                const auto vr_k =
                    speleogenesis::resolve_nway_encounters(wk_alt, vert_pair, vflat_env, prof2, 128, 0, 8u, 0u);
                const auto vr_r =
                    speleogenesis::resolve_nway_encounters(wk, vert_pair, vflat_env, prof2, 128, 0, 8u, 1u);
                if (vr_k.resolutions[0].applied_offset_mm != vr_a.resolutions[0].applied_offset_mm ||
                    vr_r.resolutions[0].applied_offset_mm != vr_a.resolutions[0].applied_offset_mm) {
                    differs_by_key_or_retry = true;
                }
                CHECK(differs_by_key_or_retry);
            }

            // 3D cubic B-spline sweep collision (endpoints far apart > req_sep, mid-spline bows into collision)
            {
                PF sp_w{701u,
                        0u,
                        Vec3Mm{5'000, 12'000, 10'000},
                        Vec3Mm{35'000, 12'000, 10'000},
                        1'000,
                        true,
                        false,
                        3u,
                        1u,
                        false,
                        false,
                        70};
                sp_w.has_spline = true;
                sp_w.spline_cps = {sp_w.p0_mm, Vec3Mm{15'000, 12'000, 10'000}, Vec3Mm{25'000, 12'000, 10'000},
                                   sp_w.p1_mm};
                PF sp_l{702u,
                        1u,
                        Vec3Mm{5'000, 12'000, 22'000},
                        Vec3Mm{35'000, 12'000, 22'000},
                        1'000,
                        false,
                        false,
                        1u,
                        2u,
                        false,
                        false,
                        70};
                sp_l.has_spline = true;
                sp_l.spline_cps = {sp_l.p0_mm, Vec3Mm{15'000, 12'000, 6'000}, Vec3Mm{25'000, 12'000, 6'000},
                                   sp_l.p1_mm};
                const auto sp_res = speleogenesis::resolve_nway_encounters(wk, {sp_w, sp_l}, env_62, prof2, 128, 0, 8u);
                CHECK_MSG(
                    sp_res.converged && !sp_res.resolutions.empty() &&
                        sp_res.resolutions.back().resolved_clearance_mm >= sp_res.resolutions.back().required_septum_mm,
                    "sp_res conv=" + std::to_string(sp_res.converged) +
                        " n=" + std::to_string(sp_res.resolutions.size()) + " last_clr=" +
                        (sp_res.resolutions.empty() ? std::string("none")
                                                    : std::to_string(sp_res.resolutions.back().resolved_clearance_mm)) +
                        " req=" +
                        (sp_res.resolutions.empty() ? std::string("none")
                                                    : std::to_string(sp_res.resolutions.back().required_septum_mm)));
                for (const auto& cp : sp_res.resolved_features[1].spline_cps) {
                    CHECK(cp.y >= env_62.min.y + 1'000LL && cp.y <= env_62.max.y - 1'000LL);
                }
            }

            // Adjacent vertex-sharing edges must be skipped (unmoved); non-adjacent 3rd edge still resolves
            {
                PF adj0{801u,
                        0u,
                        Vec3Mm{10'000, 11'000, 10'000},
                        Vec3Mm{20'000, 11'000, 10'000},
                        1'000,
                        true,
                        false,
                        3u,
                        1u,
                        false,
                        false,
                        70};
                adj0.node_a = 1u;
                adj0.node_b = 2u;
                PF adj1{802u,
                        1u,
                        Vec3Mm{20'000, 11'000, 10'000},
                        Vec3Mm{20'000, 11'000, 20'000},
                        1'000,
                        false,
                        false,
                        2u,
                        2u,
                        false,
                        false,
                        70};
                adj1.node_a = 2u;
                adj1.node_b = 3u;
                PF nonadj{803u,
                          2u,
                          Vec3Mm{15'000, 11'000, 5'000},
                          Vec3Mm{15'000, 11'000, 15'000},
                          1'000,
                          false,
                          false,
                          1u,
                          3u,
                          false,
                          false,
                          70};
                nonadj.node_a = 4u;
                nonadj.node_b = 5u;
                const auto adj_res =
                    speleogenesis::resolve_nway_encounters(wk, {adj0, adj1, nonadj}, env_62, prof2, 128, 0, 8u);
                CHECK(adj_res.converged && adj_res.resolved_features[1].p0_mm == adj1.p0_mm &&
                      adj_res.resolved_features[1].p1_mm == adj1.p1_mm &&
                      adj_res.resolved_features[2].p0_mm != nonadj.p0_mm);
            }
        }

        // (b) 6.2-R2 & 6.2-R8: VerticalMorphologyProfile bounds, clamping & unsatisfiable rejection
        {
            speleogenesis::VerticalMorphologyProfile rogue = speleogenesis::canonical_vertical_profile(2u);
            rogue.v_z_min_q16 = 0;
            rogue.v_z_max_q16 = 65'536; // Attempted ceiling raise above archetype upper bound
            rogue.chamber_aspect_min_q16 = 0;
            rogue.chamber_aspect_max_q16 = 300'000;
            rogue.r_overlap_min_q16 = 0;
            rogue.r_vcycle_min_q16 = 0;
            rogue.stacked_route_prob_u16 = 0u;
            rogue.non_intersecting_cross_u16 = 0u;
            rogue.reascending_prob_u16 = 0u;
            rogue.shaft_freq_per_km_q16 = 0;
            rogue.chimney_pit_ramp_weights_u16[0] = 0u;
            rogue.chimney_pit_ramp_weights_u16[1] = 0u;
            rogue.chimney_pit_ramp_weights_u16[2] = 0u;
            rogue.min_septum_mm = 0;
            rogue.layer_correlation_q16 = 99'999;
            rogue.local_planar_allowed = true; // Disallowed for mixed_karst (pid=2)
            const auto& arch2 = speleogenesis::canonical_vertical_profile(2u);
            const auto clamped = speleogenesis::clamp_profile_to_archetype_floors(rogue);
            CHECK(clamped.v_z_min_q16 == arch2.v_z_min_q16 && clamped.v_z_max_q16 == arch2.v_z_max_q16 &&
                  clamped.r_overlap_min_q16 == arch2.r_overlap_min_q16 &&
                  clamped.r_vcycle_min_q16 == arch2.r_vcycle_min_q16 &&
                  clamped.stacked_route_prob_u16 == arch2.stacked_route_prob_u16 &&
                  clamped.non_intersecting_cross_u16 == arch2.non_intersecting_cross_u16 &&
                  clamped.reascending_prob_u16 == arch2.reascending_prob_u16 &&
                  clamped.chamber_aspect_min_q16 == arch2.chamber_aspect_min_q16 &&
                  clamped.chamber_aspect_max_q16 == arch2.chamber_aspect_max_q16 &&
                  clamped.shaft_freq_per_km_q16 == arch2.shaft_freq_per_km_q16 &&
                  clamped.layer_correlation_q16 == 65'536 && !clamped.local_planar_allowed &&
                  clamped.min_septum_mm >= arch2.min_septum_mm);
            const std::uint32_t wsum = static_cast<std::uint32_t>(clamped.chimney_pit_ramp_weights_u16[0]) +
                                       static_cast<std::uint32_t>(clamped.chimney_pit_ramp_weights_u16[1]) +
                                       static_cast<std::uint32_t>(clamped.chimney_pit_ramp_weights_u16[2]);
            CHECK(wsum > 0u);

            // Verify verbatim §6.2.2 canonical constants for all 5 archetypes (1..5) and kMaxProfileRetries == 4
            CHECK(speleogenesis::kMaxProfileRetries == 4u);
            const auto p1 = speleogenesis::canonical_vertical_profile(1u);
            const auto p3 = speleogenesis::canonical_vertical_profile(3u);
            const auto p4 = speleogenesis::canonical_vertical_profile(4u);
            const auto p5 = speleogenesis::canonical_vertical_profile(5u);
            CHECK(p1.v_z_min_q16 == 3'277 && p1.v_z_max_q16 == 16'384 && p1.r_overlap_min_q16 == 0 &&
                  p1.shaft_freq_per_km_q16 == 39'322 && p1.min_septum_mm == 2'400 && p1.local_planar_allowed);
            CHECK(p3.v_z_min_q16 == 36'045 && p3.v_z_max_q16 == 58'982 && p3.r_overlap_min_q16 == 9'830 &&
                  p3.r_vcycle_min_q16 == 9'830 && p3.shaft_freq_per_km_q16 == 209'715 && p3.min_septum_mm == 2'800 &&
                  !p3.local_planar_allowed);
            CHECK(p4.v_z_min_q16 == 29'491 && p4.v_z_max_q16 == 51'118 && p4.r_overlap_min_q16 == 16'384 &&
                  p4.r_vcycle_min_q16 == 13'107 && p4.shaft_freq_per_km_q16 == 157'286 && p4.min_septum_mm == 2'400 &&
                  p4.local_planar_allowed);
            CHECK(p5.v_z_min_q16 == 26'214 && p5.v_z_max_q16 == 49'152 && p5.r_overlap_min_q16 == 13'107 &&
                  p5.r_vcycle_min_q16 == 9'830 && p5.shaft_freq_per_km_q16 == 117'965 && p5.min_septum_mm == 3'200 &&
                  !p5.local_planar_allowed);

            // All 5 archetypes satisfy RegionCaveNetwork morphology + resolve edges + honour encounters_converged
            for (std::uint32_t pid = 1u; pid <= 5u; ++pid) {
                const auto rn = speleogenesis::generate_regional_cave_network(
                    gctx, speleogenesis::RegionCoord{0, -1, static_cast<std::int64_t>(pid)}, pid);
                CHECK_MSG(rn.has_value(), "RegionCaveNetwork morphology failed pid=" + std::to_string(pid));
                if (rn) {
                    CHECK(rn->morphology.passes_profile && rn->encounters_converged &&
                          rn->morphology.chamber_aspect_q16 > 0 && !rn->edges.empty() &&
                          rn->edges[0].resolved_p0_mm != rn->edges[0].resolved_p1_mm &&
                          rn->edges[0].has_resolved_spline);
                }
            }

            // eval_morph_generic must reflect resolved edge coordinates (not raw node coordinates)
            {
                auto rn_ok =
                    speleogenesis::generate_regional_cave_network(gctx, speleogenesis::RegionCoord{0, -1, 0}, 2u);
                CHECK(rn_ok.has_value());
                if (rn_ok) {
                    // Pick the edge with maximum Y (if non-drainage/non-breach) and shift it upward via a hard_lock
                    // obstacle so resolved max_vertical_span_mm strictly differs from raw node span.
                    std::size_t best_ei = 0u;
                    std::int64_t best_max_y = std::numeric_limits<std::int64_t>::min();
                    for (std::size_t ei = 0; ei < rn_ok->edges.size(); ++ei) {
                        const auto& e = rn_ok->edges[ei];
                        if (e.is_drainage_trunk || e.a >= rn_ok->nodes.size() || e.b >= rn_ok->nodes.size()) continue;
                        const std::int64_t emy =
                            std::max(rn_ok->nodes[e.a].region_local_mm.y, rn_ok->nodes[e.b].region_local_mm.y);
                        if (emy > best_max_y) {
                            best_max_y = emy;
                            best_ei = ei;
                        }
                    }
                    const auto& te = rn_ok->edges[best_ei];
                    const Vec3Mm mid{(te.resolved_p0_mm.x + te.resolved_p1_mm.x) / 2,
                                     (te.resolved_p0_mm.y + te.resolved_p1_mm.y) / 2 - 500LL,
                                     (te.resolved_p0_mm.z + te.resolved_p1_mm.z) / 2};
                    const std::vector<speleogenesis::PassageFeature3D> shift_obs = {
                        {0xCAFE0001ull, 9500u, Vec3Mm{mid.x - 10'000LL, mid.y, mid.z},
                         Vec3Mm{mid.x + 10'000LL, mid.y, mid.z}, 10'000, true, true, 9u, 1u, false, false, 70},
                    };
                    const auto rn_shifted = speleogenesis::generate_regional_cave_network(
                        gctx, speleogenesis::RegionCoord{0, -1, 0}, 2u, nullptr, speleogenesis::kMaxProfileRetries,
                        &shift_obs);
                    CHECK(rn_shifted.has_value());
                    if (rn_shifted) {
                        std::int64_t sum_dy = 0, sum_len = 0;
                        std::int64_t res_min_y = std::numeric_limits<std::int64_t>::max();
                        std::int64_t res_max_y = std::numeric_limits<std::int64_t>::min();
                        std::int64_t raw_min_y = std::numeric_limits<std::int64_t>::max();
                        std::int64_t raw_max_y = std::numeric_limits<std::int64_t>::min();
                        for (const auto& nd : rn_shifted->nodes) {
                            raw_min_y = std::min(raw_min_y, nd.region_local_mm.y);
                            raw_max_y = std::max(raw_max_y, nd.region_local_mm.y);
                        }
                        for (const auto& e : rn_shifted->edges) {
                            res_min_y = std::min({res_min_y, e.resolved_p0_mm.y, e.resolved_p1_mm.y});
                            res_max_y = std::max({res_max_y, e.resolved_p0_mm.y, e.resolved_p1_mm.y});
                            const std::int64_t dx = e.resolved_p1_mm.x - e.resolved_p0_mm.x;
                            const std::int64_t dy = e.resolved_p1_mm.y - e.resolved_p0_mm.y;
                            const std::int64_t dz = e.resolved_p1_mm.z - e.resolved_p0_mm.z;
                            sum_dy += std::abs(dy);
                            sum_len += std::max<std::int64_t>(
                                1LL, static_cast<std::int64_t>(isqrt128(wide_add(
                                         wide_add(wide_mul_i64(dx, dx), wide_mul_i64(dy, dy)), wide_mul_i64(dz, dz)))));
                        }
                        const auto exp_vz =
                            static_cast<std::int32_t>((sum_dy << 16) / std::max<std::int64_t>(1LL, sum_len));
                        const auto exp_span = static_cast<std::int32_t>(
                            std::clamp<std::int64_t>(res_max_y - res_min_y, 0LL, 2'000'000'000LL));
                        const auto raw_span = static_cast<std::int32_t>(
                            std::clamp<std::int64_t>(raw_max_y - raw_min_y, 0LL, 2'000'000'000LL));
                        CHECK(rn_shifted->morphology.verticality_ratio_q16 == exp_vz);
                        CHECK(rn_shifted->morphology.max_vertical_span_mm == exp_span);
                        CHECK(exp_span != raw_span);
                    }
                }
            }

            // generate_regional_cave_network must honour nway.converged == false (reject overlapping hard_lock pair)
            {
                const std::vector<speleogenesis::PassageFeature3D> hl_extra = {
                    {0xDEAD0001ull, 9000u, Vec3Mm{200'000, 200'000, 200'000}, Vec3Mm{220'000, 200'000, 200'000}, 2'000,
                     true, false, 9u, 1u, false, false, 70},
                    {0xDEAD0002ull, 9001u, Vec3Mm{210'000, 200'000, 190'000}, Vec3Mm{210'000, 200'000, 210'000}, 2'000,
                     true, false, 8u, 2u, false, false, 70},
                };
                const auto fail_conv = speleogenesis::generate_regional_cave_network(
                    gctx, speleogenesis::RegionCoord{0, -1, 0}, 2u, nullptr, speleogenesis::kMaxProfileRetries,
                    &hl_extra);
                CHECK(!fail_conv.has_value() && fail_conv.error().kind == FailureKind::UnsatisfiableConstraint &&
                      fail_conv.error().code == "GENERATION_PROFILE_UNSATISFIED");
            }

            // Unsatisfiable override returns UnsatisfiableConstraint + GENERATION_PROFILE_UNSATISFIED
            auto bad_prof = speleogenesis::canonical_vertical_profile(2u);
            bad_prof.r_overlap_min_q16 = 65'536;
            const auto fail_reg = speleogenesis::generate_regional_cave_network(
                gctx, speleogenesis::RegionCoord{2, -1, 0}, 2u, &bad_prof, speleogenesis::kMaxProfileRetries);
            CHECK(!fail_reg.has_value() && fail_reg.error().kind == FailureKind::UnsatisfiableConstraint &&
                  fail_reg.error().code == "GENERATION_PROFILE_UNSATISFIED");

            speleogenesis::CaveSample cs2{};
            cs2.process = speleogenesis::CaveProcess::VadoseKarst;
            cs2.profile = geometry::PassageProfile::Canyon;
            const auto fail_sk = speleogenesis::generate_cave_skeleton_with_profile(
                wk, ChunkCoord3D{11, -2, 7}, cs2, bad_prof, speleogenesis::kMaxProfileRetries);
            CHECK(!fail_sk.has_value() && fail_sk.error().kind == FailureKind::UnsatisfiableConstraint &&
                  fail_sk.error().code == "GENERATION_PROFILE_UNSATISFIED");
        }

        // (c)-(e) 6.1-R1, 6.2-R3, 6.2-R5, 6.2-R6, 6.2-R7: Region->District->BoundaryContract, 4.194 km Lattice,
        // Gamma_{S,G,N}, CaveSkeleton B-splines & overpass/jumpable-chasm invariants
        {
            const auto rn0 =
                speleogenesis::generate_regional_cave_network(gctx, speleogenesis::RegionCoord{0, 0, 0}, 2u);
            const auto rnx =
                speleogenesis::generate_regional_cave_network(gctx, speleogenesis::RegionCoord{1, 0, 0}, 2u);
            CHECK(rn0.has_value() && rnx.has_value());
            if (rn0 && rnx) {
                for (int axis = 0; axis < 3; ++axis) {
                    const auto rfp =
                        speleogenesis::compute_region_face_portal_3d(wk, speleogenesis::RegionCoord{1, 0, 0}, axis);
                    if (speleogenesis::is_forced_spanning_portal_3d(1LL, 0LL, 0LL, axis)) {
                        CHECK(rfp.open && rfp.forced_spanning);
                    }
                }
                // Shared +X face of Region (0,0,0) and -X face of Region (1,0,0) share identical forced portal center
                CHECK(rn0->region_face_portals[1].source_feature_id != 0ull &&
                      rnx->region_face_portals[0].source_feature_id != 0ull &&
                      rn0->region_face_portals[1].center == rnx->region_face_portals[0].center);

                // Face portal attaches only to its intersecting chunk, never off-portal corner chunk
                const ChunkCoord3D face_hit = world_position_to_chunk(rn0->region_face_portals[1].center);
                const ChunkCoord3D left_face_chunk{127LL, face_hit.y, face_hit.z};
                const auto bc_hit = speleogenesis::slice_boundary_contract(*rn0, left_face_chunk);
                const auto bc_miss = speleogenesis::slice_boundary_contract(*rn0, ChunkCoord3D{127LL, 127LL, 127LL});
                auto has_rface = [](const speleogenesis::BoundaryContract& bc) {
                    return std::any_of(bc.portals.begin(), bc.portals.end(),
                                       [](const auto& p) { return (p.source_feature_id >> 32) == 0x52464143ull; });
                };
                CHECK(has_rface(bc_hit) && !has_rface(bc_miss));

                // 6.2-R3: District & Chunk BoundaryPortal slicing strictly from committed parent Region skeleton
                auto verify_parent_portal_slice = [&](const speleogenesis::RegionCaveNetwork& parent,
                                                      ChunkCoord3D chunk_c, const speleogenesis::BoundaryPortal& bp) {
                    CHECK(bp.rock_id >= 1u && bp.rock_id <= 12u);
                    CHECK(bp.radius_mm >= 2'000 && bp.radius_mm <= 14'000);
                    CHECK((bp.required_capabilities & static_cast<std::uint16_t>(world::TraversalCapability::Fluid)) !=
                          0u);
                    CHECK(bp.flow_contract.water_flow_mL_s == bp.flow_q_mL_s && bp.flow_contract.water_flow_mL_s > 0LL);
                    const bool sub_only =
                        ((bp.required_capabilities & static_cast<std::uint16_t>(world::TraversalCapability::Swim)) !=
                         0u) &&
                        ((bp.required_capabilities & static_cast<std::uint16_t>(world::TraversalCapability::Walk)) ==
                         0u) &&
                        ((bp.required_capabilities & static_cast<std::uint16_t>(world::TraversalCapability::Climb)) ==
                         0u);
                    if (sub_only) {
                        CHECK(bp.flow_contract.air_flow_mL_s == 0LL && bp.flow_contract.draft_velocity_mm_s == 0);
                    } else {
                        CHECK(bp.flow_contract.air_flow_mL_s > 0LL && bp.flow_contract.draft_velocity_mm_s > 0);
                    }
                    const std::int64_t t_sq = bp.tangent_q16.x * bp.tangent_q16.x +
                                              bp.tangent_q16.y * bp.tangent_q16.y + bp.tangent_q16.z * bp.tangent_q16.z;
                    const std::int64_t dot = (bp.tangent_q16.x * bp.up_q16.x + bp.tangent_q16.y * bp.up_q16.y +
                                              bp.tangent_q16.z * bp.up_q16.z) >>
                                             16;
                    CHECK(t_sq >= (60'000LL * 60'000LL) && t_sq <= (69'000LL * 69'000LL) && std::abs(dot) <= 128LL);
                    const std::int64_t pad = static_cast<std::int64_t>(bp.radius_mm);
                    const std::int64_t gx = bp.center.macro.x * kMacroExtentMm +
                                            static_cast<std::int64_t>(bp.center.cell.x) * kCellExtentMm +
                                            bp.center.local_mm.x;
                    const std::int64_t gy = bp.center.macro.y * kMacroExtentMm +
                                            static_cast<std::int64_t>(bp.center.cell.y) * kCellExtentMm +
                                            bp.center.local_mm.y;
                    const std::int64_t gz = bp.center.macro.z * kMacroExtentMm +
                                            static_cast<std::int64_t>(bp.center.cell.z) * kCellExtentMm +
                                            bp.center.local_mm.z;
                    CHECK(gx >= chunk_c.x * kChunkExtentMm - pad && gx <= (chunk_c.x + 1LL) * kChunkExtentMm + pad);
                    CHECK(gy >= chunk_c.y * kChunkExtentMm - pad && gy <= (chunk_c.y + 1LL) * kChunkExtentMm + pad);
                    CHECK(gz >= chunk_c.z * kChunkExtentMm - pad && gz <= (chunk_c.z + 1LL) * kChunkExtentMm + pad);
                    bool from_parent = false;
                    for (const auto& pe : parent.edges) {
                        if (pe.feature_id == bp.source_feature_id) {
                            from_parent = true;
                            break;
                        }
                    }
                    for (const auto& rfp : parent.region_face_portals) {
                        if (rfp.source_feature_id != 0ull && rfp.source_feature_id == bp.source_feature_id) {
                            from_parent = true;
                            break;
                        }
                    }
                    CHECK_MSG(from_parent, "6.2-R3: BoundaryPortal source_feature_id must come from parent Region");
                };

                constexpr ChunkCoord3D reg_chunk{13, 19, 11};
                const DistrictCoord3D dist_c = chunk_to_district(reg_chunk);
                const auto dnet = speleogenesis::synthesize_district_network(wk, *rn0, dist_c);
                CHECK(!dnet.nodes.empty() && !dnet.edges.empty());
                const auto d_bc = speleogenesis::slice_boundary_contract(dnet, reg_chunk);
                CHECK(!d_bc.portals.empty());
                for (const auto& bp : d_bc.portals) {
                    verify_parent_portal_slice(*rn0, reg_chunk, bp);
                }
                const auto dnet_quiet = speleogenesis::synthesize_district_network(wk, *rn0, DistrictCoord3D{7, 7, 7});
                CHECK_MSG(dnet_quiet.edges.empty(),
                          "6.2-R3: District with zero intersecting parent edges must not fabricate anchors");

                // 6.2-R6: Minecart/Hoist bits & distinct Gamma_S/Gamma_G/Gamma_N filtering
                CHECK(static_cast<std::uint16_t>(world::TraversalCapability::Minecart) == (1u << 7) &&
                      static_cast<std::uint16_t>(world::TraversalCapability::Hoist) == (1u << 8));
                const auto gs = speleogenesis::extract_semantic_graph_gamma_s(*rn0);
                const auto gg = speleogenesis::extract_geometric_graph_gamma_g(*rn0);
                const auto gn_walk = speleogenesis::extract_nav_graph_gamma_n(
                    *rn0, static_cast<std::uint16_t>(world::TraversalCapability::Walk));
                const auto gn_full = speleogenesis::extract_nav_graph_gamma_n(
                    *rn0, static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Climb) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Swim) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Dive) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Minecart) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Hoist));
                CHECK(gs.edges.size() >= gg.edges.size() && gg.edges.size() >= gn_full.edges.size() &&
                      gn_full.edges.size() >= gn_walk.edges.size());

                // 6.2-R7: CaveSkeleton 12..36 nodes, bounds, 4-pt B-splines, overpass & jumpable chasm <= 3.2 m
                speleogenesis::CaveSample cs_ok{};
                cs_ok.process = speleogenesis::CaveProcess::VadoseKarst;
                cs_ok.profile = geometry::PassageProfile::Canyon;
                cs_ok.suggested_radius_mm = 2'600;
                const auto sk_ok = speleogenesis::generate_cave_skeleton_with_profile(
                    wk, reg_chunk, cs_ok, speleogenesis::canonical_vertical_profile(2u),
                    speleogenesis::kMaxProfileRetries, &d_bc);
                CHECK(sk_ok.has_value());
                if (sk_ok) {
                    const Vec3Mm expected_hub{16'384LL, 14'000LL, 16'384LL};
                    CHECK(sk_ok->nodes.size() >= 12u && sk_ok->nodes.size() <= 36u &&
                          sk_ok->nodes[0].pos_mm == expected_hub && sk_ok->jumpable_chasm_edges >= 1u);
                    bool saw_overpass = false;
                    bool saw_chasm = false;
                    for (const auto& ed : sk_ok->edges) {
                        CHECK(ed.control_points.size() == 4u);
                        if (ed.grade_separated_overpass) saw_overpass = true;
                        if (ed.is_jumpable_chasm) {
                            saw_chasm = true;
                            CHECK(ed.chasm_gap_mm > 0 && ed.chasm_gap_mm <= speleogenesis::kMaxJumpableChasmMm);
                        }
                    }
                    CHECK(saw_overpass && saw_chasm);
                    const auto morph = speleogenesis::evaluate_vertical_morphology(
                        *sk_ok, speleogenesis::canonical_vertical_profile(2u));
                    CHECK(morph.passes_profile && morph.shaft_freq_per_km_q16 > 0 &&
                          (morph.chimney_count + morph.pit_count + morph.ramp_count) > 0u);
                }

                // Runtime InfiniteWorldStreamer wiring check (DistrictCache, BoundaryContract, Gamma metrics)
                Seed128 rt62_seed{};
                rt62_seed[0] = 0x62u;
                runtime::InfiniteWorldStreamer rt62(rt62_seed, 0u);
                const auto p_probe = rt62.ensure_plan(10, -20, 10);
                const auto rnet_rt =
                    rt62.ensure_region_network(speleogenesis::RegionCoord{0, -1, 0}, p_probe->region_profile_id);
                CHECK(rnet_rt != nullptr);
                if (rnet_rt) {
                    constexpr ChunkCoord3D rt_chunk{8, -41, 124};
                    const auto cp = rt62.ensure_plan(rt_chunk.x, rt_chunk.y, rt_chunk.z);
                    CHECK(cp != nullptr && cp->gamma_s_edges > 0u && cp->gamma_s_edges >= cp->gamma_g_edges &&
                          cp->gamma_g_edges >= cp->gamma_n_walk_edges && cp->has_cave_skeleton &&
                          cp->has_boundary_contract && !cp->boundary_contract.portals.empty());
                    for (const auto& bp : cp->boundary_contract.portals) {
                        verify_parent_portal_slice(*rnet_rt, rt_chunk, bp);
                    }
                    const auto dnet_rt = rt62.ensure_district_network(chunk_to_district(rt_chunk), *rnet_rt);
                    CHECK(dnet_rt != nullptr && !dnet_rt->edges.empty());
                }
            }
        }

        // (f) ALG-05 runtime integration: District preserves parent edges & streamer reads encounter_resolutions
        {
            const auto rnet_f =
                speleogenesis::generate_regional_cave_network(gctx, speleogenesis::RegionCoord{0, 0, 0}, 2u);
            CHECK(rnet_f.has_value() && rnet_f->encounters_converged);
            if (rnet_f) {
                constexpr ChunkCoord3D kAlg05Chunk{13, 19, 11};
                const auto dnet_f =
                    speleogenesis::synthesize_district_network(wk, *rnet_f, chunk_to_district(kAlg05Chunk));
                CHECK(dnet_f.encounters_converged == rnet_f->encounters_converged && !dnet_f.edges.empty());
                for (const auto& de : dnet_f.edges) {
                    const auto rit = std::find_if(rnet_f->edges.begin(), rnet_f->edges.end(),
                                                  [&](const auto& re) { return re.feature_id == de.feature_id; });
                    CHECK(rit != rnet_f->edges.end());
                    if (rit != rnet_f->edges.end()) {
                        // Clipped district edge endpoints must lie collinearly on parent Region resolved segment
                        const Vec3Mm pa = rit->resolved_p0_mm;
                        const Vec3Mm pb = rit->resolved_p1_mm;
                        const Vec3Mm dx_p{pb.x - pa.x, pb.y - pa.y, pb.z - pa.z};
                        auto on_parent = [&](Vec3Mm pt) -> bool {
                            const Vec3Mm dp{pt.x - pa.x, pt.y - pa.y, pt.z - pa.z};
                            const WideInt128 cx = wide_sub(wide_mul_i64(dp.y, dx_p.z), wide_mul_i64(dp.z, dx_p.y));
                            const WideInt128 cy = wide_sub(wide_mul_i64(dp.z, dx_p.x), wide_mul_i64(dp.x, dx_p.z));
                            const WideInt128 cz = wide_sub(wide_mul_i64(dp.x, dx_p.y), wide_mul_i64(dp.y, dx_p.x));
                            const std::int64_t plen = std::max<std::int64_t>(
                                1LL, static_cast<std::int64_t>(isqrt128(
                                         wide_add(wide_add(wide_mul_i64(dx_p.x, dx_p.x), wide_mul_i64(dx_p.y, dx_p.y)),
                                                  wide_mul_i64(dx_p.z, dx_p.z)))));
                            const auto tol = wide_mul_i64(plen, 128LL);
                            auto abs_le = [&](WideInt128 v) {
                                const WideInt128 av = wide_is_neg(v) ? wide_neg(v) : v;
                                return wide_cmp_u(av, tol) <= 0;
                            };
                            return abs_le(cx) && abs_le(cy) && abs_le(cz);
                        };
                        CHECK(on_parent(de.resolved_p0_mm) && on_parent(de.resolved_p1_mm));
                    }
                }

                // Deterministic District non-overwrite fixture: 2 close non-adjacent parent edges must NOT be moved
                {
                    speleogenesis::RegionCaveNetwork synth{};
                    synth.region = speleogenesis::RegionCoord{0, 0, 0};
                    synth.profile_id = 2u;
                    synth.encounters_converged = true;
                    auto add_nd = [&](std::uint32_t id, Vec3Mm loc) {
                        speleogenesis::RegionalCaveNode n{};
                        n.id = id;
                        n.region_local_mm = loc;
                        n.rock_id = 2u;
                        synth.nodes.push_back(n);
                    };
                    add_nd(0u, Vec3Mm{100'000, 100'000, 120'000});
                    add_nd(1u, Vec3Mm{200'000, 100'000, 120'000});
                    add_nd(2u, Vec3Mm{150'000, 102'000, 70'000});
                    add_nd(3u, Vec3Mm{150'000, 102'000, 170'000});
                    speleogenesis::RegionalCaveEdge e0{};
                    e0.a = 0u;
                    e0.b = 1u;
                    e0.feature_id = 0xAA01ull;
                    e0.radius_mm = 2'000;
                    e0.resolved_p0_mm = synth.nodes[0].region_local_mm;
                    e0.resolved_p1_mm = synth.nodes[1].region_local_mm;
                    speleogenesis::RegionalCaveEdge e1{};
                    e1.a = 2u;
                    e1.b = 3u;
                    e1.feature_id = 0xAA02ull;
                    e1.radius_mm = 2'000;
                    e1.resolved_p0_mm = synth.nodes[2].region_local_mm;
                    e1.resolved_p1_mm = synth.nodes[3].region_local_mm;
                    synth.edges = {e0, e1};
                    speleogenesis::EncounterResolution parent_er{};
                    parent_er.winner_feature_id = 0xAA01ull;
                    parent_er.loser_feature_id = 0xAA02ull;
                    parent_er.disposition = speleogenesis::EncounterDisposition::ReserveForHistoricalBreach;
                    parent_er.encounter_pos_mm = Vec3Mm{150'000, 101'000, 120'000};
                    synth.encounter_resolutions = {parent_er};

                    const auto dsynth = speleogenesis::synthesize_district_network(wk, synth, DistrictCoord3D{0, 0, 0});
                    CHECK(dsynth.edges.size() == 2u && dsynth.encounter_resolutions.size() == 1u &&
                          dsynth.edges[0].resolved_p0_mm == e0.resolved_p0_mm &&
                          dsynth.edges[0].resolved_p1_mm == e0.resolved_p1_mm &&
                          dsynth.edges[1].resolved_p0_mm == e1.resolved_p0_mm &&
                          dsynth.edges[1].resolved_p1_mm == e1.resolved_p1_mm &&
                          dsynth.encounter_resolutions[0].disposition ==
                              speleogenesis::EncounterDisposition::ReserveForHistoricalBreach &&
                          dsynth.encounter_resolutions[0].winner_feature_id == 0xAA01ull &&
                          dsynth.encounter_resolutions[0].loser_feature_id == 0xAA02ull);
                }

                // Streamer consumes ALG-05 encounter resolutions in ensure_plan + sync_chunk_to_world (idempotent)
                Seed128 rt62_seed{};
                rt62_seed[0] = 0x62u;
                runtime::InfiniteWorldStreamer rt_alg05(rt62_seed, 0u);
                world::World w_alg05{};
                w_alg05.Omega.world_key = derive_world_key(rt62_seed);
                constexpr ChunkCoord3D kRtAlg05Chunk{8, -41, 124};
                const auto p_a5 = rt_alg05.ensure_plan(kRtAlg05Chunk.x, kRtAlg05Chunk.y, kRtAlg05Chunk.z);
                CHECK_MSG(p_a5 != nullptr && p_a5->encounters_converged && !p_a5->encounter_resolutions.empty(),
                          "p_a5 conv=" + std::to_string(p_a5 ? p_a5->encounters_converged : false) +
                              " res=" + std::to_string(p_a5 ? p_a5->encounter_resolutions.size() : 0u));
                rt_alg05.sync_chunk_to_world(w_alg05, kRtAlg05Chunk);
                const std::size_t ev_after_1 = w_alg05.Theta.events.size();
                const std::size_t gn_after_1 = w_alg05.Gamma.nodes.size();
                const std::size_t ge_after_1 = w_alg05.Gamma.edges.size();
                // Idempotent re-sync must not duplicate Gamma nodes/edges or Theta events
                rt_alg05.sync_chunk_to_world(w_alg05, kRtAlg05Chunk);
                CHECK(w_alg05.Theta.events.size() == ev_after_1 && w_alg05.Gamma.nodes.size() == gn_after_1 &&
                      w_alg05.Gamma.edges.size() == ge_after_1);

                // Pinned wet SubterraneanSettlement chunk (same coordinate as Gate 3 c_settle0): Road x River Intersect
                const Seed128 g3_seed = seed128_from_u64(0xCAFEBABE12345678ull, 0xDEADBEEF87654321ull);
                runtime::InfiniteWorldStreamer rt_set(g3_seed, 0u);
                world::World w_set{};
                w_set.Omega.world_key = derive_world_key(g3_seed);
                constexpr ChunkCoord3D kSettleAlg05Chunk{1, 0, -1};
                const auto p_set = rt_set.ensure_plan(kSettleAlg05Chunk.x, kSettleAlg05Chunk.y, kSettleAlg05Chunk.z);
                CHECK_MSG(p_set != nullptr && p_set->encounters_converged && !p_set->encounter_resolutions.empty(),
                          "p_set conv=" + std::to_string(p_set ? p_set->encounters_converged : false) +
                              " res=" + std::to_string(p_set ? p_set->encounter_resolutions.size() : 0u));
                std::size_t expected_intersects = 0u;
                std::size_t expected_breaches = 0u;
                if (p_set) {
                    for (const auto& er : p_set->encounter_resolutions) {
                        if (er.disposition == speleogenesis::EncounterDisposition::Intersect) ++expected_intersects;
                        if (er.disposition == speleogenesis::EncounterDisposition::ReserveForHistoricalBreach)
                            ++expected_breaches;
                    }
                    CHECK(expected_intersects > 0u);
                    CHECK(p_set->encounter_junction_lobes_mm.size() >= expected_intersects);
                    CHECK(p_set->reserved_breach_loci_mm.size() >= expected_breaches);
                }
                rt_set.sync_chunk_to_world(w_set, kSettleAlg05Chunk);
                const std::size_t set_ev_1 = w_set.Theta.events.size();
                const std::size_t set_gn_1 = w_set.Gamma.nodes.size();
                const std::size_t set_ge_1 = w_set.Gamma.edges.size();
                CHECK(set_ev_1 > 0u);
                bool saw_alg05_ev = false;
                for (const auto& ev : w_set.Theta.events) {
                    if (ev.summary == "ALG-ENCOUNTER-NWAY-v3 Intersect junction" &&
                        ev.type == world::WorldEventType::AquiferFlood) {
                        saw_alg05_ev = true;
                    }
                }
                CHECK(saw_alg05_ev);
                bool saw_kind3 = false;
                for (const auto& gn : w_set.Gamma.nodes) {
                    if (gn.kind == 3u) saw_kind3 = true;
                }
                CHECK(saw_kind3 && set_ge_1 > 0u);
                // Idempotent re-sync must not duplicate Gamma nodes/edges or Theta events
                rt_set.sync_chunk_to_world(w_set, kSettleAlg05Chunk);
                CHECK(w_set.Theta.events.size() == set_ev_1 && w_set.Gamma.nodes.size() == set_gn_1 &&
                      w_set.Gamma.edges.size() == set_ge_1);

                // Deterministic ReplaySession round-trip regression check: sync_chunk_to_world ALG-05 Theta events
                // must travel through dispatch_world_command("encounter_event") so --replay-file matches exactly.
                const auto rep_rules = config::resolve_rule_stack("default", g3_seed);
                CHECK(rep_rules.has_value());
                if (rep_rules.has_value()) {
                    world::World w_rec = world::World::create(g3_seed, *rep_rules);
                    simulation::run_world_genesis(w_rec, rep_rules->identity.history_years);
                    simulation::ReplaySession rep_sess{};
                    rep_sess.master_seed = g3_seed;
                    rep_sess.preset_id = "default";
                    rep_sess.history_years = rep_rules->identity.history_years;
                    rep_sess.fixed_step_ticks = static_cast<std::int32_t>(kEnvStepTicks20Hz);
                    rep_sess.identity_hash = rep_rules->identity_hash;
                    rep_sess.gameplay_hash = rep_rules->gameplay_hash;

                    runtime::InfiniteWorldStreamer rt_rep(g3_seed, 0u);
                    rt_rep.set_world_command_sink(
                        [&](const simulation::RecordedCommand& cmd) { rep_sess.commands.push_back(cmd); });
                    rt_rep.sync_chunk_to_world(w_rec, kSettleAlg05Chunk);
                    simulation::step_world_tick(w_rec, kEnvStepTicks20Hz, nullptr);
                    rep_sess.checkpoints.push_back(
                        simulation::ReplayCheckpoint{w_rec.Omega.now, w_rec.compute_authoritative_hash()});
                    simulation::step_world_tick(w_rec, kEnvStepTicks20Hz, nullptr);
                    rep_sess.end_tick = w_rec.Omega.now;
                    rep_sess.expected_final_hash = w_rec.compute_authoritative_hash();

                    bool saw_enc_cmd = false;
                    for (const auto& cmd : rep_sess.commands) {
                        if (cmd.command_type == "encounter_event") saw_enc_cmd = true;
                    }
                    CHECK(saw_enc_cmd);

                    const std::string rep_json = rep_sess.to_canonical_json_checksummed();
                    const auto rep_parsed = simulation::ReplaySession::from_json_verified(rep_json);
                    CHECK(rep_parsed.has_value());
                    if (rep_parsed.has_value()) {
                        const auto vr = simulation::run_verified_replay(*rep_parsed);
                        CHECK_MSG(vr.ok && vr.checkpoints_verified == 1u &&
                                      vr.actual_final_hash == rep_sess.expected_final_hash,
                                  "ALG-05 replay mismatch: " + vr.error);
                        bool saw_rep_alg05_ev = false;
                        for (const auto& ev : vr.final_world.Theta.events) {
                            if (ev.summary == "ALG-ENCOUNTER-NWAY-v3 Intersect junction" &&
                                ev.type == world::WorldEventType::AquiferFlood) {
                                saw_rep_alg05_ev = true;
                            }
                        }
                        CHECK(saw_rep_alg05_ev);
                    }
                }
            }
        }
    }

    // 4.28 Phase 4 Catch-Up (v3.2.1): §6.3 Eight-Class Causally Grounded Speleothems & 6.1-R8 Hoarfrost
    {
        using namespace generation::speleogenesis;

        auto verify_closed_manifold_detail = [&](const std::vector<render::GpuPresentationVertex>& verts,
                                                 const std::vector<std::uint32_t>& idx, const char* label) {
            CHECK_MSG(!verts.empty() && !idx.empty() && (idx.size() % 3u) == 0u,
                      std::string(label) + ": empty or non-triangle mesh");
            using QPos = std::array<std::int64_t, 3>;
            using QEdge = std::pair<QPos, QPos>;
            auto qpt = [](const render::GpuPresentationVertex& v) -> QPos {
                return {static_cast<std::int64_t>(std::llround(v.x * 1000.0)),
                        static_cast<std::int64_t>(std::llround(v.y * 1000.0)),
                        static_cast<std::int64_t>(std::llround(v.z * 1000.0))};
            };
            std::map<QEdge, int> edge_deg;
            for (std::size_t ti = 0; ti + 2u < idx.size(); ti += 3u) {
                const QPos p0 = qpt(verts[idx[ti + 0]]);
                const QPos p1 = qpt(verts[idx[ti + 1]]);
                const QPos p2 = qpt(verts[idx[ti + 2]]);
                CHECK_MSG(p0 != p1 && p1 != p2 && p2 != p0, std::string(label) + ": degenerate triangle");
                auto add_e = [&](const QPos& a, const QPos& b) { edge_deg[(a < b) ? QEdge{a, b} : QEdge{b, a}] += 1; };
                add_e(p0, p1);
                add_e(p1, p2);
                add_e(p2, p0);
            }
            int boundary = 0, non_manifold = 0;
            for (const auto& [e, deg] : edge_deg) {
                if (deg == 1)
                    ++boundary;
                else if (deg != 2)
                    ++non_manifold;
            }
            CHECK_MSG(boundary == 0 && non_manifold == 0,
                      std::string(label) + ": not closed 2-manifold (boundary=" + std::to_string(boundary) +
                          ", non_manifold=" + std::to_string(non_manifold) + ")");
        };

        // 4.28(a) 6.3-R1: dm/dt = A * k * max(S_sat - 1, 0) & IceCave freeze-drip accretion
        {
            const std::int32_t m_base = integrate_speleothem_mass_g(400, 16'384, 98'304, 12, false, 284'150);
            const std::int32_t m_2a = integrate_speleothem_mass_g(800, 16'384, 98'304, 12, false, 284'150);
            const std::int32_t m_2t = integrate_speleothem_mass_g(400, 16'384, 98'304, 24, false, 284'150);
            const std::int32_t m_2s = integrate_speleothem_mass_g(400, 16'384, 131'072, 12, false, 284'150);
            const std::int32_t m_dry = integrate_speleothem_mass_g(400, 16'384, 65'536, 12, false, 284'150);
            const std::int32_t m_ice_cold = integrate_speleothem_mass_g(400, 16'384, 65'536, 12, true, 268'150);
            const std::int32_t m_ice_warm = integrate_speleothem_mass_g(400, 16'384, 65'536, 12, true, 275'150);
            CHECK(m_base > 0 && m_2a == m_base * 2 && m_2t == m_base * 2 && m_2s == m_base * 2);
            CHECK(m_dry == 0 && m_ice_cold > 0 && m_ice_warm == 0);

            auto box_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            CaveSample cs_k{};
            cs_k.process = CaveProcess::VadoseKarst;
            SpeleothemGrowthContext dry_ctx{};
            dry_ctx.saturation_ratio_q16 = 65'536;
            CHECK(generate_speleothems(wk, ChunkCoord3D{0, -1, 0}, Vec3Mm{0, 0, 0}, cs_k, box_sdf, &dry_ctx).empty());

            CaveSample cs_ice{};
            cs_ice.process = CaveProcess::IceCave;
            SpeleothemGrowthContext warm_ctx{};
            warm_ctx.temperature_mK = 275'150;
            CHECK(generate_speleothems(wk, ChunkCoord3D{0, 0, 0}, Vec3Mm{0, 0, 0}, cs_ice, box_sdf, &warm_ctx).empty());
        }

        // 4.28(b) 6.3-R2 & 6.3-R6/R8/R9 runtime SDF union & material IDs + zero fake CylinderY calcite prop_colliders
        // & 6.3-R7 runtime RimstoneDam pool impoundment mesh check
        {
            const Seed128 rt_seed = seed128_from_u64(21003ull, 0ull);
            runtime::InfiniteWorldStreamer rt(rt_seed, 1u, 16u, 320u);
            std::array<bool, 4> saw_mats{}; // 0:mat4, 1:mat7, 2:mat10, 3:mat12
            bool verified_rimstone_pool_mesh = false;
            auto check_rt_chunk = [&](runtime::InfiniteWorldStreamer& st_r, std::int64_t dx, std::int64_t cy,
                                      std::int64_t dz) {
                const auto cp = st_r.ensure_plan(dx, cy, dz);
                if (!cp || cp->archetype == runtime::ChunkArchetype::AncientDungeon ||
                    cp->archetype == runtime::ChunkArchetype::SubterraneanSettlement) {
                    return;
                }
                for (const auto& pc : cp->prop_colliders) {
                    CHECK_MSG(!(pc.shape == runtime::ColliderShape::CylinderY && pc.mat_id == 7u),
                              "6.3-R2: fake CylinderY stalagmite prop_collider must not exist");
                }
                if (!verified_rimstone_pool_mesh) {
                    for (const auto& sp : cp->speleothems) {
                        if (sp.kind == SpeleothemClass::RimstoneDam && sp.impounds_rimstone_pool) {
                            const auto rmesh = st_r.build_chunk_mesh(dx, cy, dz, 0u);
                            if (!rmesh.water_vertices.empty()) verified_rimstone_pool_mesh = true;
                            break;
                        }
                    }
                }
                for (const auto& sc : cp->solid_speleothems) {
                    const Vec3Mm mid_mm{
                        dx * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (sc.ax + sc.bx) * 1000.0)),
                        cy * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (sc.ay + sc.by) * 1000.0)),
                        dz * kChunkExtentMm + static_cast<std::int64_t>(std::llround(0.5 * (sc.az + sc.bz) * 1000.0))};
                    const double t_exp = (sc.mat_id == 4u) ? 0.50 : 0.80;
                    const Vec3Mm body_mm{
                        dx * kChunkExtentMm +
                            static_cast<std::int64_t>(std::llround((sc.ax + (sc.bx - sc.ax) * t_exp) * 1000.0)),
                        cy * kChunkExtentMm +
                            static_cast<std::int64_t>(std::llround((sc.ay + (sc.by - sc.ay) * t_exp) * 1000.0)),
                        dz * kChunkExtentMm +
                            static_cast<std::int64_t>(std::llround((sc.az + (sc.bz - sc.az) * t_exp) * 1000.0))};
                    CHECK(st_r.eval_world_sdf_global_mm(mid_mm) < 0.0f);
                    std::uint16_t body_mat = 0u;
                    CHECK(st_r.eval_world_sdf_global_mm(body_mm, &body_mat) < 0.0f);
                    if (body_mat == sc.mat_id) {
                        if (body_mat == 4u) saw_mats[0] = true;
                        if (body_mat == 7u) saw_mats[1] = true;
                        if (body_mat == 10u) saw_mats[2] = true;
                        if (body_mat == 12u) saw_mats[3] = true;
                    }
                }
            };
            constexpr std::array<ChunkCoord3D, 2> kSpeleoRtChunks = {{{0, -1, 0}, {0, -2, 1}}};
            for (const auto& sc : kSpeleoRtChunks) {
                check_rt_chunk(rt, sc.x, sc.y, sc.z);
            }
            {
                generation::geology::GeologyContext rt_gctx{};
                rt_gctx.world_key = derive_world_key(rt_seed);
                constexpr MacroCoord ice_m{-12, 0, 0};
                WorldPosition wp_m{};
                wp_m.macro = ice_m;
                wp_m.cell = CellCoord{0, 0, 0};
                CHECK(generation::geology::sample_province(rt_gctx, wp_m).lithology ==
                      generation::geology::LithologyClass::CryoGlacialShelf);
                rt.shift_macro(ice_m.x, 0, ice_m.z, false);
                constexpr ChunkCoord3D ice_sc{-4, 0, -4};
                check_rt_chunk(rt, ice_sc.x, ice_sc.y, ice_sc.z);
            }
            CHECK_MSG(saw_mats[0] && saw_mats[1] && saw_mats[2] && saw_mats[3],
                      "6.3-R2: expected all 4 speleothem shader materials (4,7,10,12) in world SDF: m4=" +
                          std::to_string(saw_mats[0]) + " m7=" + std::to_string(saw_mats[1]) +
                          " m10=" + std::to_string(saw_mats[2]) + " m12=" + std::to_string(saw_mats[3]));
            CHECK_MSG(verified_rimstone_pool_mesh,
                      "6.3-R7: runtime RimstoneDam chunk must emit calm impounded micro-pool water geometry");
        }

        // 4.28(c) 6.3-R3 & 6.3-R4: Bisection <= 2 mm, thin ceiling rejection, Walk clearance, & Psi/Hcal drips
        {
            auto ellipsoid_sdf = [](Vec3Mm p) -> std::int64_t {
                const double dx = static_cast<double>(p.x - 16'000LL);
                const double dy = static_cast<double>(p.y - 16'000LL);
                const double dz = static_cast<double>(p.z - 16'000LL);
                return static_cast<std::int64_t>(std::llround(9'500.0 - std::sqrt(dx * dx + dy * dy * 1.6 + dz * dz)));
            };
            CaveSample cs_v{};
            cs_v.process = CaveProcess::VadoseKarst;
            SpeleothemGrowthContext wctx{};
            wctx.walk_corridor_segments_mm.emplace_back(Vec3Mm{16'000, 10'000, 6'000}, Vec3Mm{16'000, 10'000, 26'000});
            const auto ell_sp =
                generate_speleothems(wk, ChunkCoord3D{1, -1, 1}, Vec3Mm{0, 0, 0}, cs_v, ellipsoid_sdf, &wctx);
            bool checked_bisection = false;
            for (const auto& sp : ell_sp) {
                if (sp.kind == SpeleothemClass::Stalactite) {
                    CHECK_MSG(sp.root_burial_mm == 1450, "6.3-R3: Stalactite root_burial_mm must equal +1,450 mm");
                    const Vec3Mm surf{sp.anchor_mm.x, sp.anchor_mm.y - sp.root_burial_mm, sp.anchor_mm.z};
                    CHECK_MSG(std::llabs(ellipsoid_sdf(surf)) <= 4LL,
                              "6.3-R3: bisected ceiling surface must lie within <= 2-4 mm of D=0");
                    CHECK(ellipsoid_sdf(Vec3Mm{surf.x, surf.y + 900LL, surf.z}) < 0);
                    CHECK(ellipsoid_sdf(sp.anchor_mm) < 0);
                    checked_bisection = true;
                } else if (sp.kind == SpeleothemClass::Stalagmite || sp.kind == SpeleothemClass::CalciteColumn) {
                    if (sp.kind == SpeleothemClass::Stalagmite) {
                        CHECK_MSG(sp.root_burial_mm == -650, "6.3-R4: Stalagmite root_burial_mm must equal -650 mm");
                    }
                    CHECK_MSG(std::llabs(sp.anchor_mm.x - 16'000LL) >= wctx.walk_clearance_mm + sp.base_radius_mm - 5LL,
                              "6.3-R4: Stalagmite/CalciteColumn must remain clear of Walk corridor");
                }
            }
            CHECK(checked_bisection);

            // Thin ceiling (< 0.90 m overburden) must reject Stalactite placement
            auto thin_roof_sdf = [](Vec3Mm p) -> std::int64_t {
                if (p.y > 22'500LL) return 2'000LL; // Second void only 500 mm above ceiling
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            const auto thin_sp = generate_speleothems(wk, ChunkCoord3D{2, -1, 0}, Vec3Mm{0, 0, 0}, cs_v, thin_roof_sdf);
            for (const auto& sp : thin_sp) {
                CHECK_MSG(sp.kind != SpeleothemClass::Stalactite && sp.kind != SpeleothemClass::CalciteColumn &&
                              sp.kind != SpeleothemClass::Stalagmite,
                          "6.3-R3/R4: thin < 0.90 m ceiling must reject stalactites/columns/stalagmites");
            }

            // 1,100 mm roof passes +900 mm overburden gate but must still fail +1,450 mm Stalactite root burial
            // (contrast with a 2,000 mm roof on the same chunk so the rejection cannot be vacuous)
            auto make_slab_roof_sdf = [](std::int64_t roof_thickness_mm) {
                return [roof_thickness_mm](Vec3Mm p) -> std::int64_t {
                    if (p.y > 22'000LL + roof_thickness_mm) return 2'000LL;
                    const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                    const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                    const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                    return -std::max({dx, dy, dz});
                };
            };
            const auto thick_sp =
                generate_speleothems(wk, ChunkCoord3D{2, -1, 0}, Vec3Mm{0, 0, 0}, cs_v, make_slab_roof_sdf(2'000LL));
            bool saw_thick_stalactite = false;
            for (const auto& sp : thick_sp) {
                if (sp.kind == SpeleothemClass::Stalactite) saw_thick_stalactite = true;
            }
            CHECK_MSG(saw_thick_stalactite,
                      "6.3-R3: 2,000 mm control roof must place >= 1 Stalactite so the 1,100 mm check is non-vacuous");
            const auto mid_sp =
                generate_speleothems(wk, ChunkCoord3D{2, -1, 0}, Vec3Mm{0, 0, 0}, cs_v, make_slab_roof_sdf(1'100LL));
            bool saw_mid_stalactite = false;
            for (const auto& sp : mid_sp) {
                if (sp.kind == SpeleothemClass::Stalactite) saw_mid_stalactite = true;
            }
            CHECK_MSG(
                !saw_mid_stalactite,
                "6.3-R3: 1,100 mm roof (> 900 mm overburden, < 1,450 mm burial) must reject Stalactite placement");

            // Frozen IceCave (T < 273,150 mK) glacial icicles must never emit liquid water drips
            CaveSample cs_ice{};
            cs_ice.process = CaveProcess::IceCave;
            SpeleothemGrowthContext ictx = wctx;
            ictx.temperature_mK = 268'150;
            const auto ice_sp =
                generate_speleothems(wk, ChunkCoord3D{1, -1, 1}, Vec3Mm{0, 0, 0}, cs_ice, ellipsoid_sdf, &ictx);
            int ice_stalactites = 0;
            int ice_dripping = 0;
            for (const auto& sp : ice_sp) {
                if (sp.kind == SpeleothemClass::Stalactite) {
                    ++ice_stalactites;
                    CHECK(sp.is_glacial_ice);
                    if (sp.emits_drips) ++ice_dripping;
                }
            }
            CHECK_MSG(ice_stalactites > 0, "6.3-R3: IceCave ellipsoid must generate >= 1 glacial icicle");
            CHECK_MSG(ice_dripping == 0,
                      "6.3-R3: frozen IceCave glacial icicles must not emit liquid water drips (dripping=" +
                          std::to_string(ice_dripping) + "/" + std::to_string(ice_stalactites) + ")");
        }

        // 4.28(d) 6.3-R5: column_support_mm -> Hoek-Brown SF, separate from shoring_support_mm, WLD5 round-trip
        {
            world::StructuralSpan span{};
            span.id = StableId{0x6305ull, 1ull};
            span.chunk = ChunkCoord3D{0, -1, 0};
            span.rock_unit_id = 1; // Brittle Granite for rockburst test
            span.gsi = 55;
            span.sigma_ci_mpa = 85;
            span.density_kg_m3 = 2700;
            span.span_mm = 7000;
            span.arch_thickness_mm = 1500;
            span.depth_m = 3200;
            const std::int64_t sf_base = simulation::structure::compute_hoek_brown_sf_q16(span);

            const auto rs63 = *config::resolve_rule_stack("default", seed);
            world::World rw = world::World::create(seed, rs63);
            rw.Rho.spans.clear();
            rw.Rho.spans.push_back(span);
            simulation::RecordedCommand cmd{};
            cmd.command_type = "speleothem_sync";
            cmd.chunk = span.chunk;
            cmd.arg0 = 1800; // column_support_mm >= 1500
            cmd.arg1 = 3;
            rw.Hcal.conserved_vapor_sink_mL = 10'000LL;
            rw.Hcal.chambers.clear();
            rw.Hcal.chambers.push_back(world::HydroChamberNode{StableId{0x6305ull, 2ull}, span.chunk, -20'000, -10'000,
                                                               1'000'000LL, 50'000LL, true});
            simulation::apply_recorded_command(rw, cmd);
            CHECK_MSG(rw.Rho.spans[0].column_support_mm == 1800 && rw.Rho.spans[0].shoring_support_mm == 0,
                      "6.3-R5: speleothem_sync must write column_support_mm without touching shoring_support_mm");
            CHECK(rw.Rho.spans[0].safety_factor_q16 > sf_base);
            CHECK_MSG(simulation::structure::check_deep_rockburst_risk(rw.Rho.spans[0]),
                      "6.3-R5: natural column must not replace yielding iron rockbolts on deep rockbursts");
            CHECK(rw.Psi.chunks.at(span.chunk).last_drip_rate_hz == 0.75f);
            CHECK_MSG(rw.Hcal.chambers[0].water_mL == 50'015LL && rw.Hcal.conserved_vapor_sink_mL == 9'985LL,
                      "6.3-R3: speleothem_sync must conserve 3 * 5 mL drip transfer into Hcal");

            // 6.3-R6: The drip is booked, also a second one in the same tick, as after loading a save. Otherwise a
            // chamber holds more water than its balance, and the step in which all of it freezes is refused.
            {
                world::World dw = world::World::create(seed, rs63);
                const ChunkCoord3D over{span.chunk.x, span.chunk.y + 1, span.chunk.z};
                dw.Hcal.conserved_vapor_sink_mL = 0LL;
                dw.Hcal.chambers.clear();
                dw.Hcal.chambers.push_back(world::HydroChamberNode{StableId{0x6306ull, 1ull}, over, -8'000, 2'000,
                                                                   1'000'000LL, 50'000LL, true});
                dw.Hcal.chambers.push_back(world::HydroChamberNode{StableId{0x6306ull, 2ull}, span.chunk, -20'000,
                                                                   -10'000, 1'000'000LL, 50'000LL, true});
                simulation::sync_world_flux_gate(dw);
                const auto hash_ordinal = dw.next_flux_tx_ordinal;
                simulation::apply_recorded_command(dw, cmd);
                simulation::apply_recorded_command(dw, cmd);
                const auto booked = [&dw](std::size_t ci) {
                    return dw.flux_gate.balance(dw.Hcal.chambers[ci].id, tx::ConservedQuantity::WaterMilliliters, 0u);
                };
                CHECK(dw.Hcal.chambers[0].water_mL == 49'970LL && dw.Hcal.chambers[1].water_mL == 50'030LL);
                CHECK_MSG(booked(0) == 49'970LL && booked(1) == 50'030LL,
                          "6.3-R6: a drip must change the balances of both chambers");
                CHECK_MSG(dw.next_flux_tx_ordinal == hash_ordinal,
                          "6.3-R6: a drip must not change the hash of a recorded replay");
                dw.Hcal.chambers[1].temperature_mK = 173'150;
                std::vector<tx::FluxReceipt> frozen;
                simulation::step_freeze_thaw_phase_coupling(dw, static_cast<std::int32_t>(kWorldTicksPerSecond),
                                                            nullptr, &frozen);
                CHECK(dw.Hcal.chambers[1].water_mL == 0LL);
                CHECK_MSG(dw.flux_gate.commit_batch(frozen, dw.flux_gate.revision(), 0u).has_value(),
                          "6.3-R6: a chamber with dripped water must be able to freeze completely");
            }

            // 6.3-R3: Minnaert bubble drip consumer (Psi.last_drip_rate_hz, tip selection, dry silence, fallback)
            {
                runtime::ChunkPlan drip_plan{};
                generation::speleogenesis::SpeleothemInstance tip_sp{};
                tip_sp.kind = generation::speleogenesis::SpeleothemClass::Stalactite;
                tip_sp.emits_drips = true;
                tip_sp.tip_mm = Vec3Mm{12'000, -14'000, 18'000};
                drip_plan.speleothems.push_back(tip_sp);

                const auto drip_active =
                    runtime::compute_stalactite_drip_audio(rw, span.chunk, &drip_plan, 2u, 0.5f, 0);
                CHECK_MSG(drip_active.active && drip_active.rate_hz == 0.75f && drip_active.has_tip_pos &&
                              drip_active.tip_pos_mm == tip_sp.tip_mm && drip_active.bubble_clip_index == 2u &&
                              drip_active.gain > 0.16f,
                          "6.3-R3: Minnaert drip consumer must read Psi.last_drip_rate_hz and tip coordinates");

                const ChunkCoord3D slow_chunk{0, -2, 0};
                rw.Psi.chunks[slow_chunk].chunk = slow_chunk;
                rw.Psi.chunks[slow_chunk].last_drip_rate_hz = 0.25f;
                const auto drip_slow = runtime::compute_stalactite_drip_audio(rw, slow_chunk, nullptr, 1u, 0.5f, 0);
                CHECK_MSG(drip_slow.active && drip_active.next_interval_s < drip_slow.next_interval_s,
                          "6.3-R3: higher Psi.last_drip_rate_hz must shorten Minnaert drip intervals");

                const auto drip_dry =
                    runtime::compute_stalactite_drip_audio(rw, ChunkCoord3D{99, 0, 99}, nullptr, 0u, 0.5f, 0);
                CHECK_MSG(!drip_dry.active, "6.3-R3: dry chunk without Psi drip rate must stay silent");

                const auto drip_fb =
                    runtime::compute_stalactite_drip_audio(rw, ChunkCoord3D{99, 0, 99}, nullptr, 3u, 0.5f, 4);
                CHECK_MSG(drip_fb.active && drip_fb.rate_hz == 1.0f && drip_fb.bubble_clip_index == 3u,
                          "6.3-R3: stalactite_drip_tips fallback must drive 0.25 Hz/tip Minnaert drips");
            }

            const auto tmp_wld = std::filesystem::temp_directory_path() / "islwe_63_r5_col.islwe";
            std::filesystem::remove(tmp_wld);
            {
                auto sc = persistence::SaveContainer::create_new(tmp_wld, rw.Omega.world_id, seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(rw, true).has_value());
            }
            {
                auto op = persistence::SaveContainer::open_existing(tmp_wld);
                CHECK(op.has_value());
                auto ld = op->load_world_snapshot();
                CHECK(ld.has_value() && ld->Rho.spans[0].column_support_mm == 1800 &&
                      ld->Rho.spans[0].shoring_support_mm == 0);
            }
            std::filesystem::remove(tmp_wld);
        }

        // 4.28(e) 6.3-R6: 15-65 deg CeilingDrapery gating, +450 mm seam, mat_id=10, closed 2-manifold geometry
        {
            auto sloped_ceiling_sdf = [](Vec3Mm p) -> std::int64_t {
                // Ceiling y = 22,000 - (x - 16,000) * 0.70 (~35 deg inclined slope); floor y = 8,000
                const std::int64_t ceil_y = 22'000LL - ((p.x - 16'000LL) * 7LL) / 10LL;
                const std::int64_t d_ceil = ceil_y - p.y;
                const std::int64_t d_floor = p.y - 8'000LL;
                const std::int64_t d_walls = std::min({p.x - 4'000LL, 28'000LL - p.x, p.z - 4'000LL, 28'000LL - p.z});
                return std::min({d_ceil, d_floor, d_walls});
            };
            CaveSample cs_k{};
            cs_k.process = CaveProcess::VadoseKarst;
            int drapery_count = 0;
            for (int si = 0; si < 4; ++si) {
                const auto sp_l = generate_speleothems(
                    derive_world_key(seed128_from_u64(6306ull + static_cast<std::uint64_t>(si), 1ull)),
                    ChunkCoord3D{si, -1, 0}, Vec3Mm{0, 0, 0}, cs_k, sloped_ceiling_sdf);
                for (const auto& sp : sp_l) {
                    if (sp.kind == SpeleothemClass::CeilingDrapery) {
                        ++drapery_count;
                        CHECK(sp.surface_slope_deg >= 15 && sp.surface_slope_deg <= 65);
                        CHECK(sp.root_burial_mm == 450 && sp.mat_id == 10u);
                        CHECK(sloped_ceiling_sdf(sp.anchor_mm) < 0);
                    }
                }
            }
            CHECK_MSG(drapery_count >= 1, "6.3-R6: expected CeilingDrapery on 35 deg inclined ceiling");

            auto flat_box_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            for (int si = 0; si < 4; ++si) {
                const auto sp_f = generate_speleothems(
                    derive_world_key(seed128_from_u64(6306ull + static_cast<std::uint64_t>(si), 1ull)),
                    ChunkCoord3D{si, -1, 0}, Vec3Mm{0, 0, 0}, cs_k, flat_box_sdf);
                for (const auto& sp : sp_f) {
                    CHECK_MSG(sp.kind != SpeleothemClass::CeilingDrapery,
                              "6.3-R6: flat 0 deg box ceiling must not spawn CeilingDrapery");
                }
            }

            std::vector<render::GpuPresentationVertex> dv;
            std::vector<std::uint32_t> di;
            runtime::detail::append_ceiling_drapery(dv, di, 16.0f, 20.0f, 16.0f, 0.45f, 1.55f, 2.0f, 0.8f, 0.7f, 0.6f);
            verify_closed_manifold_detail(dv, di, "6.3-R6 CeilingDrapery");
            float max_y = -1e9f;
            for (const auto& v : dv) {
                max_y = std::max(max_y, v.y);
                CHECK(static_cast<int>(std::llround(v.u)) == 110); // mat_id = 10u
            }
            CHECK(std::fabs(max_y - 20.45f) < 1e-4f);
        }

        // 4.28(f) 6.3-R7: FlowstoneCascade (mat_id=7) & RimstoneDam (-350 mm + calm micro-pool)
        {
            auto box_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            CaveSample cs_k{};
            cs_k.process = CaveProcess::VadoseKarst;
            SpeleothemGrowthContext stream_off{};
            stream_off.has_gentle_stream = false;
            int rim_on = 0, flow_on = 0;
            for (int si = 0; si < 4; ++si) {
                const auto on = generate_speleothems(
                    derive_world_key(seed128_from_u64(6307ull + static_cast<std::uint64_t>(si), 2ull)),
                    ChunkCoord3D{si, -1, 0}, Vec3Mm{0, 0, 0}, cs_k, box_sdf);
                for (const auto& sp : on) {
                    if (sp.kind == SpeleothemClass::RimstoneDam) {
                        ++rim_on;
                        CHECK(sp.root_burial_mm == -350 && sp.impounds_rimstone_pool && sp.mat_id == 7u);
                    } else if (sp.kind == SpeleothemClass::FlowstoneCascade) {
                        ++flow_on;
                        CHECK(sp.mat_id == 7u);
                    }
                }
                const auto off = generate_speleothems(
                    derive_world_key(seed128_from_u64(6307ull + static_cast<std::uint64_t>(si), 2ull)),
                    ChunkCoord3D{si, -1, 0}, Vec3Mm{0, 0, 0}, cs_k, box_sdf, &stream_off);
                for (const auto& sp : off) {
                    CHECK(sp.kind != SpeleothemClass::RimstoneDam);
                }
            }
            CHECK(rim_on >= 1 && flow_on >= 1);
        }

        // 4.28(g) 6.3-R8 & 6.1-R8: Wall/ceiling normal-rooted Helictites & IceCave Hoarfrost + low-draft gate
        {
            auto box_sdf = [](Vec3Mm p) -> std::int64_t {
                const std::int64_t dx = std::max(4'000LL - p.x, p.x - 28'000LL);
                const std::int64_t dy = std::max(8'000LL - p.y, p.y - 22'000LL);
                const std::int64_t dz = std::max(4'000LL - p.z, p.z - 28'000LL);
                return -std::max({dx, dy, dz});
            };
            CaveSample cs_ice{};
            cs_ice.process = CaveProcess::IceCave;
            SpeleothemGrowthContext windy{};
            windy.temperature_mK = 268'150;
            windy.draft_speed_mm_s = 900;
            int wall_hoarfrost = 0, ceil_hoarfrost = 0;
            for (int si = 0; si < 6; ++si) {
                const auto low = generate_speleothems(
                    derive_world_key(seed128_from_u64(6308ull + static_cast<std::uint64_t>(si), 3ull)),
                    ChunkCoord3D{si, 0, 0}, Vec3Mm{0, 0, 0}, cs_ice, box_sdf);
                for (const auto& sp : low) {
                    CHECK(sp.is_glacial_ice && sp.mat_id == 12u);
                    if (sp.kind == SpeleothemClass::Helictite) {
                        CHECK(sp.root_burial_mm == 250 && box_sdf(sp.anchor_mm) < 0);
                        if (std::llabs(sp.surface_normal_q16.y) < 32'768LL)
                            ++wall_hoarfrost;
                        else
                            ++ceil_hoarfrost;
                    }
                }
                const auto hi = generate_speleothems(
                    derive_world_key(seed128_from_u64(6308ull + static_cast<std::uint64_t>(si), 3ull)),
                    ChunkCoord3D{si, 0, 0}, Vec3Mm{0, 0, 0}, cs_ice, box_sdf, &windy);
                for (const auto& sp : hi) {
                    CHECK(sp.kind != SpeleothemClass::Helictite);
                }
            }
            CHECK_MSG(wall_hoarfrost >= 1 && ceil_hoarfrost >= 1,
                      "6.3-R8/6.1-R8: IceCave low-draft must spawn wall and ceiling hoarfrost");

            std::vector<render::GpuPresentationVertex> hv;
            std::vector<std::uint32_t> hi;
            runtime::detail::append_helictite(hv, hi, 4.0f, 14.0f, 12.0f, 1.0f, 0.0f, 0.0f, 12u, 0.7f, 0.9f, 1.0f);
            verify_closed_manifold_detail(hv, hi, "6.3-R8 Hoarfrost");
            float min_x = 1e9f;
            for (const auto& v : hv) {
                min_x = std::min(min_x, v.x);
                CHECK(static_cast<int>(std::llround(v.u)) == 112); // mat_id = 12u glacial ice
            }
            CHECK(std::fabs(min_x - 3.75f) < 1e-4f); // +0.25 m buried inward along -wall_normal
        }

        // 4.28(h) 6.3-R9: SeleniteMegacrystal closed 2-manifold hex prism between anchor & far_socket
        {
            std::vector<render::GpuPresentationVertex> sv;
            std::vector<std::uint32_t> si;
            runtime::detail::append_selenite_hex_beam(sv, si, 4.0f, 8.0f, 12.0f, 10.0f, 14.0f, 12.0f, 0.40f, 0.88f,
                                                      0.94f, 1.18f);
            verify_closed_manifold_detail(sv, si, "6.3-R9 SeleniteHexBeam");
            for (const auto& v : sv) {
                CHECK(static_cast<int>(std::llround(v.u)) == 104); // mat_id = 4u (sss = 0.65)
            }
        }
    }

    // 4.29 Phase 4 Gen 4 (v3.2.1): §10.1 & ALG-CONSTRUCT-GRAPH-GRAMMAR-v3 Attributed Grammars, Motifs &
    // ConstraintCoordinator
    {
        using namespace generation::constructed;
        const WorldKey gwk = derive_world_key(seed128_from_u64(42901ull, 7ull));
        const WorldId wid_a = derive_stable_id(gwk, "ISLWE/WORLD", {}, 0u);
        const WorldId wid_b = derive_stable_id(gwk, "ISLWE/WORLD", {}, 1u);

        // 4.29(a) 10.1-R1 / ALG-07: Precondition bounds, distinct 6 cultural programs, atomic rollback,
        // socket clearances, ventilation gate & DeliberateMaze opt-in rule
        {
            const MotifPreconditions base_pre{0x3Fu, 0xFFFu, 32'768, 0x07u, 35, 1u};
            CHECK(!check_motif_preconditions(base_pre, static_cast<generation::geology::DepthRegime>(6u), 2u, 10'000,
                                             0x02u, 60, 2u));
            CHECK(!check_motif_preconditions(base_pre, generation::geology::DepthRegime::EpiphreaticKarstCoal, 0u,
                                             10'000, 0x02u, 60, 2u));
            CHECK(!check_motif_preconditions(base_pre, generation::geology::DepthRegime::EpiphreaticKarstCoal, 13u,
                                             10'000, 0x02u, 60, 2u));
            CHECK(!check_motif_preconditions(base_pre, generation::geology::DepthRegime::EpiphreaticKarstCoal, 2u,
                                             10'000, 0u, 60, 2u));
            CHECK(!check_motif_preconditions(base_pre, generation::geology::DepthRegime::EpiphreaticKarstCoal, 2u, -1,
                                             0x02u, 60, 2u));

            world::SpatialAnchorChannel anc{};
            std::vector<std::string> child1_roles;
            for (int p = 0; p < 6; ++p) {
                GrammarSiteContext ctx{};
                ctx.world_key = gwk;
                ctx.world_id = wid_a;
                ctx.chunk = ChunkCoord3D{p * 4, 0, 0};
                ctx.origin_mm = Vec3Mm{p * 64'000LL, 0LL, 0LL};
                ctx.rock_gsi = 72;
                ctx.slope_q16 = 12'000;
                ctx.water_state = 0x02u;
                ctx.has_ventilation = true;
                ctx.tech_tier = 3u;
                const auto gr = expand_attributed_grammar(ctx, static_cast<CulturalProgramKind>(p), anc);
                CHECK(gr.has_value() && gr->all_preconditions_met && !gr->deliberate_maze_tag);
                CHECK(gr->nodes.size() == 4u && gr->edges.size() == 3u);
                child1_roles.push_back(gr->nodes[1].role);
            }
            CHECK(child1_roles[0] == "haulage_gallery" && child1_roles[1] == "cistern_vault" &&
                  child1_roles[2] == "cloister_arcade" && child1_roles[3] == "casemate_gallery" &&
                  child1_roles[4] == "ossuary_apse" && child1_roles[5] == "cistern_basin");

            // Child precondition failure must fail cleanly and leave anchors unmodified
            std::vector<MotifDefinition> tight_catalog = builtin_motif_catalog();
            for (auto& m : tight_catalog) {
                if (m.id == 107u) m.preconditions.min_gsi = 88;
            }
            const std::size_t anchors_before = anc.anchors.size();
            GrammarSiteContext fail_ctx{};
            fail_ctx.world_key = gwk;
            fail_ctx.world_id = wid_a;
            fail_ctx.chunk = ChunkCoord3D{40, 0, 0};
            fail_ctx.origin_mm = Vec3Mm{640'000LL, 0LL, 0LL};
            fail_ctx.rock_gsi = 70;
            const auto child_fail =
                expand_attributed_grammar(fail_ctx, CulturalProgramKind::MiningColony, tight_catalog, {}, anc, 1u, 1u);
            CHECK(!child_fail.has_value() && anc.anchors.size() == anchors_before);

            // Mandatory socket clearance failure must also reject atomically
            std::vector<MotifDefinition> narrow_catalog = builtin_motif_catalog();
            for (auto& m : narrow_catalog) {
                if (m.id == 101u) m.sockets[0].width_mm = 700; // below Walk 900 mm & root min_clearance 1600 mm
            }
            CHECK(
                !expand_attributed_grammar(fail_ctx, CulturalProgramKind::MiningColony, narrow_catalog, {}, anc, 1u, 1u)
                     .has_value());
            CHECK(anc.anchors.size() == anchors_before);

            // Ventilation hard gate & DeliberateMaze explicit opt-in
            fail_ctx.has_ventilation = false;
            CHECK(!expand_attributed_grammar(fail_ctx, CulturalProgramKind::MiningColony, anc).has_value());
            CHECK(!expand_attributed_grammar(fail_ctx, CulturalProgramKind::SubterraneanHold, anc).has_value());
            fail_ctx.has_ventilation = true;
            fail_ctx.allow_deliberate_maze = true;
            fail_ctx.chunk = ChunkCoord3D{44, 0, 0};
            fail_ctx.origin_mm = Vec3Mm{704'000LL, 0LL, 0LL};
            const auto maze_gr = expand_attributed_grammar(fail_ctx, CulturalProgramKind::BurialCatacomb, anc);
            CHECK(maze_gr.has_value() && maze_gr->deliberate_maze_tag && maze_gr->nodes[1].motif.motif_id == 118u);
        }

        // 4.29(b) 10.1-R2: Inverted bounds UB guards, multi-hop hard chain, Soft vs Hard locks & lexicographic
        // soft objectives
        {
            const auto ub_var = solve_constraints({{1u, 50, 200, 100, 10, false, 1u, {}}}, {}, {}, {}, 1u, 1u);
            CHECK(ub_var.outcome == SolveOutcome::Unsatisfiable);
            const auto ub_hc = solve_constraints({{1u, 50, 0, 100, 10, false, 1u, {}}},
                                                 {{1u, 1u, 1u, 1u, 80, 20, false}}, {}, {}, 1u, 1u);
            CHECK(ub_hc.outcome == SolveOutcome::Unsatisfiable);

            // 3-variable multi-hop hard chain with Hard LockChannel JSON object " { \"value\": 100 }"
            world::LockChannel lk_ch{};
            CHECK(lk_ch.add_lock(world::ConstraintLock{
                StableId{10u, 1u}, StableId{50u, 1u}, world::LockStrength::Hard, "pin.v1", " { \"value\": 100 }", {}}));
            CHECK(lk_ch.add_lock(world::ConstraintLock{
                StableId{10u, 2u}, StableId{50u, 3u}, world::LockStrength::Soft, "pref.v3", "320", {}}));

            std::vector<ConstraintVar> chain_vars = {
                {1u, 0, 0, 1000, 10, false, 1u, StableId{50u, 1u}}, // Pinned to 100 via Hard JSON lock
                {2u, 0, 0, 1000, 10, false, 1u, StableId{50u, 2u}},
                {3u, 0, 0, 260, 10, false, 1u, StableId{50u, 3u}}, // Capped at 260 despite Soft lock wanting 320!
            };
            std::vector<HardConstraint> chain_hc = {
                {1u, 2u, 1u, 2u, 100, 100, true},
                {2u, 2u, 2u, 3u, 50, 150, false},
            };
            const auto chain_rep = solve_constraints(chain_vars, chain_hc, {}, lk_ch, 2u, 2u);
            CHECK(chain_rep.outcome == SolveOutcome::Converged);
            CHECK(chain_rep.solved_vars[0].value == 100 && chain_rep.solved_vars[1].value == 200 &&
                  chain_rep.solved_vars[2].value == 260);

            // Soft lock steers freely when compatible with hard bounds
            std::vector<ConstraintVar> soft_free_vars = {
                {1u, 100, 0, 1000, 10, true, 1u, StableId{50u, 1u}},
                {2u, 200, 0, 1000, 10, true, 1u, StableId{50u, 2u}},
                {3u, 250, 0, 500, 10, false, 1u, StableId{50u, 3u}},
            };
            const auto free_rep = solve_constraints(soft_free_vars, chain_hc, {}, lk_ch, 2u, 2u);
            CHECK(free_rep.outcome == SolveOutcome::Converged && free_rep.solved_vars[2].value == 320);

            // Quantized lexicographic dominance: high priority_class=5 holds 180 over low priority_class=1
            std::vector<ConstraintVar> lex_vars = {{1u, 150, 0, 1000, 10, false, 1u, {}}};
            std::vector<SoftObjective> lex_so = {
                {2u, 1u, 1u, 900},
                {1u, 5u, 1u, 180},
            };
            const auto lex_rep = solve_constraints(lex_vars, {}, lex_so, {}, 3u, 3u);
            CHECK(lex_rep.outcome == SolveOutcome::Converged && lex_rep.solved_vars[0].value == 180);
        }

        // 4.29(c) 10.1-R3: Non-commuting secondary sort tuple (channel_id, target_id, algorithm_id, edge_id),
        // SolveBudget::max_candidates BudgetExceeded, & Part 4 barrier commit
        {
            const StableId ta{1u, 10u};
            const StableId tb{1u, 20u};

            // 1. Non-commuting HardConstraint tie-breaks across all 4 secondary keys
            for (int key_idx = 0; key_idx < 4; ++key_idx) {
                std::vector<ConstraintVar> vars = {{1u, 0, 0, 100, 10, false, 1u, ta},
                                                   {2u, 100, 0, 100, 10, false, 1u, tb}};
                HardConstraint hc_a{1u, 2u, 1u, 2u, 0, 0, true, 1u, ta, 100u, 1u};
                HardConstraint hc_b{1u, 2u, 2u, 1u, 0, 0, true, 1u, ta, 100u, 1u};
                if (key_idx == 0) hc_b.channel_id = 2u;
                if (key_idx == 1) hc_b.target_id = tb;
                if (key_idx == 2) hc_b.algorithm_id = 200u;
                if (key_idx == 3) hc_b.edge_id = 2u;

                const auto ra = solve_constraints(vars, {hc_a, hc_b}, {}, {}, 1u, 1u);
                const auto rb = solve_constraints(vars, {hc_b, hc_a}, {}, {}, 1u, 1u);
                CHECK(ra.outcome == SolveOutcome::Converged && rb.outcome == SolveOutcome::Converged);
                CHECK(ra.final_state_digest == rb.final_state_digest);
                CHECK(ra.solved_vars[0].value == 0 && ra.solved_vars[1].value == 0);
                CHECK(rb.solved_vars[0].value == 0 && rb.solved_vars[1].value == 0);
            }

            // 2. Non-commuting SoftObjective tie-breaks across all 4 secondary keys (v2 - v1 in [-5, 5])
            for (int key_idx = 0; key_idx < 4; ++key_idx) {
                std::vector<ConstraintVar> svars = {{1u, 5, 0, 10, 5, false, 1u, ta}, {2u, 5, 0, 10, 5, false, 1u, tb}};
                const std::vector<HardConstraint> shc = {{10u, 2u, 1u, 2u, -5, 5, false, 1u, ta, 100u, 1u}};
                SoftObjective so_a{1u, 2u, 1u, 0, 1u, ta, 100u, 1u};
                SoftObjective so_b{1u, 2u, 2u, 10, 1u, ta, 100u, 1u};
                if (key_idx == 0) so_b.channel_id = 2u;
                if (key_idx == 1) so_b.target_id = tb;
                if (key_idx == 2) so_b.algorithm_id = 200u;
                if (key_idx == 3) so_b.edge_id = 2u;

                const auto sa = solve_constraints(svars, shc, {so_a, so_b}, {}, 1u, 1u);
                const auto sb = solve_constraints(svars, shc, {so_b, so_a}, {}, 1u, 1u);
                CHECK(sa.outcome == SolveOutcome::Converged && sb.outcome == SolveOutcome::Converged);
                CHECK(sa.final_state_digest == sb.final_state_digest);
                CHECK(sa.solved_vars[0].value == 0 && sa.solved_vars[1].value == 5);
                CHECK(sb.solved_vars[0].value == 0 && sb.solved_vars[1].value == 5);
            }

            // 3. SolveBudget::max_candidates returns BudgetExceeded cleanly
            {
                const std::vector<ConstraintVar> bvars = {{1u, 0, 0, 100, 5, false, 1u, ta}};
                const std::vector<SoftObjective> bsoft = {{1u, 2u, 1u, 20, 1u, ta, 100u, 1u}};
                const auto rb_ex = solve_constraints(bvars, {}, bsoft, {}, 1u, 1u, SolveBudget{4096u, 64u, 1u});
                CHECK(rb_ex.outcome == SolveOutcome::BudgetExceeded && rb_ex.candidates_used == 1u);
                const auto rb_ok = solve_constraints(bvars, {}, bsoft, {}, 1u, 1u, SolveBudget{4096u, 64u, 8u});
                CHECK(rb_ok.outcome == SolveOutcome::Converged && rb_ok.solved_vars[0].value == 20 &&
                      rb_ok.candidates_used == 4u);
            }

            // 4. Part 4 resolve_proposals_deterministic + commit_constraint_proposals lock commit
            world::World barrier_w = world::World::create(seed128_from_u64(42902ull, 1ull), config::RuleStack{});
            auto ra = solve_constraints({{1u, 50, 0, 100, 10, false, 1u, ta}},
                                        {{1u, 2u, 1u, 1u, 40, 80, false, 1u, ta, 100u, 1u}}, {}, {}, 1u, 1u);
            CHECK(commit_constraint_proposals(ra, barrier_w, false) && ra.barrier_committed &&
                  barrier_w.H.locks.size() == 1u && barrier_w.H.locks[0].fact_key == "constraint_solver_var" &&
                  barrier_w.H.locks[0].canonical_value_json == "50");
            auto rc = solve_constraints({{1u, 60, 0, 100, 10, false, 1u, tb}},
                                        {{1u, 2u, 1u, 1u, 50, 60, false, 2u, tb, 200u, 2u}}, {}, {}, 1u, 1u);
            CHECK(commit_constraint_proposals(rc, barrier_w, false) && barrier_w.H.locks.size() == 2u);
        }

        // 4.29(d) 10.1-R4: All 6 HistoricalMotifEvents mutate sockets/recipe/M/Dcal preserving MotifId & ReservationId
        {
            const auto& cat = builtin_motif_catalog();
            const MotifDefinition& def = cat[0];
            world::World mw = world::World::create(seed128_from_u64(42903ull, 1ull), config::RuleStack{});
            const ChunkCoord3D mc{2, -1, 3};
            MotifInstance mi{};
            mi.instance_id = StableId{42u, 1u};
            mi.motif_id = def.id;
            mi.reservation_id = 987654321ull;
            mi.effective_recipe_id = def.geometry_recipe_id;

            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::Fire, 10u, &mw, mc));
            CHECK(mi.soot_deposit_u16 >= 40'960u && mw.M.chunks[mc].soot_u16 >= 40'960u);
            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::RoofCollapse, 20u, &mw, mc));
            CHECK(mi.sockets.size() == 2u && !mi.sockets[0].blocked && mi.sockets[1].blocked &&
                  mi.sockets[1].effective_capability_mask == 0u);
            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::Flood, 30u, &mw, mc));
            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::Freeze, 40u, &mw, mc));
            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::Abandonment, 50u, &mw, mc));
            CHECK(apply_historical_motif_event(mi, def, HistoricalMotifEvent::SettlementGrowth, 60u, &mw, mc));
            CHECK(mi.motif_id == def.id && mi.reservation_id == 987654321ull && mi.provenance_epoch == 60u &&
                  mi.effective_recipe_id != def.geometry_recipe_id && !mw.Dcal.sdf_edits[mc].empty() &&
                  mw.Dcal.shoring_posts.empty());
        }

        // 4.29(e) 10.1-R5: max_global_count == 1 (WorldId, ReservationId) uniqueness across chunks & WLD5 reload
        {
            const Seed128 uniq_seed = seed128_from_u64(42904ull, 5ull);
            world::World uw = world::World::create(uniq_seed, config::RuleStack{});
            GrammarSiteContext uctx{};
            uctx.world_key = uw.Omega.world_key;
            uctx.world_id = uw.Omega.world_id;
            uctx.chunk = ChunkCoord3D{10, -1, 10};
            uctx.origin_mm = Vec3Mm{327'680LL, -32'768LL, 327'680LL};
            uctx.rock_gsi = 70;
            uctx.water_state = 0x02u;
            uctx.tech_tier = 3u;

            const auto u1 = expand_attributed_grammar(uctx, CulturalProgramKind::SunkenSanctuary, uw.A);
            CHECK(u1.has_value() && is_unique_motif_reserved(uw.A, uw.Omega.world_id, 103u));

            // Second SunkenSanctuary in DIFFERENT chunk of SAME WorldId must fail without leaking anchors
            const std::size_t anc_before_dup = uw.A.anchors.size();
            uctx.chunk = ChunkCoord3D{18, -1, 18};
            uctx.origin_mm = Vec3Mm{589'824LL, -32'768LL, 589'824LL};
            const auto u2 = expand_attributed_grammar(uctx, CulturalProgramKind::SunkenSanctuary, uw.A);
            CHECK(!u2.has_value() && uw.A.anchors.size() == anc_before_dup);

            // Persist & reload WLD5 snapshot: reloaded world preserves unique reservation for same WorldId
            const auto tmp_dir = std::filesystem::temp_directory_path() / "islwe_pr40_unique_motif_test";
            std::filesystem::create_directories(tmp_dir);
            const auto save_path = tmp_dir / "uniq_motif.islwe";
            std::error_code ec;
            std::filesystem::remove(save_path, ec);
            {
                auto sc = persistence::SaveContainer::create_new(save_path, uw.Omega.world_id, uniq_seed);
                CHECK(sc.has_value() && sc->save_world_snapshot(uw, false).has_value());
            }
            const auto sc_load = persistence::SaveContainer::open_existing(save_path);
            CHECK(sc_load.has_value());
            const auto uw_reloaded = sc_load->load_world_snapshot();
            CHECK(uw_reloaded.has_value() && is_unique_motif_reserved(uw_reloaded->A, uw.Omega.world_id, 103u));
            world::SpatialAnchorChannel reloaded_a = uw_reloaded->A;
            CHECK(!expand_attributed_grammar(uctx, CulturalProgramKind::SunkenSanctuary, reloaded_a).has_value());

            // Different WorldId succeeds cleanly even on cloned anchor set
            uctx.world_id = wid_b;
            CHECK(expand_attributed_grammar(uctx, CulturalProgramKind::SunkenSanctuary, reloaded_a).has_value());
            std::filesystem::remove_all(tmp_dir, ec);
        }

        // 4.29(f) Runtime InfiniteWorldStreamer::ensure_plan & simulation::run_world_genesis reachability
        // World-observable terrain SDF & extracted SurfaceNetMesh checks run FIRST (before plan-record assertions)
        // so discarding grammar_plan or passing a null world fails on the world itself, not on a plan record.
        {
            const Seed128 gseed = seed128_from_u64(42905ull, 3ull);
            constexpr ChunkCoord3D kFixedGrammarSettlement0{0, 0, 0};
            constexpr ChunkCoord3D kFixedGrammarSettlementSync{-6, -1, -5};
            constexpr ChunkCoord3D kFixedGrammarDungeon{-4, -1, -6};
            constexpr ChunkCoord3D kFixedGrammarAbandonedMine{0, -1, 0};

            auto surface_meshes_equal = [](const geometry::SurfaceNetMesh& a,
                                           const geometry::SurfaceNetMesh& b) -> bool {
                if (a.vertices.size() != b.vertices.size() || a.indices != b.indices) return false;
                for (std::size_t i = 0; i < a.vertices.size(); ++i) {
                    const auto& va = a.vertices[i];
                    const auto& vb = b.vertices[i];
                    if (va.x != vb.x || va.y != vb.y || va.z != vb.z || va.nx != vb.nx || va.ny != vb.ny ||
                        va.nz != vb.nz || va.mat_id != vb.mat_id) {
                        return false;
                    }
                }
                return true;
            };
            auto measure_world_delta = [&](runtime::InfiniteWorldStreamer& s_without,
                                           runtime::InfiniteWorldStreamer& s_with, ChunkCoord3D c,
                                           std::size_t& sdf_diffs_out, std::size_t& coll_diffs_out, bool& mesh_diff_out,
                                           std::size_t& v0_out, std::size_t& v1_out) {
                sdf_diffs_out = 0u;
                coll_diffs_out = 0u;
                const std::int64_t ox = c.x * kChunkExtentMm;
                const std::int64_t oy = c.y * kChunkExtentMm;
                const std::int64_t oz = c.z * kChunkExtentMm;
                for (std::int64_t dy = -2'048LL; dy <= 2'048LL; dy += 512LL) {
                    for (std::int64_t dz = -2'048LL; dz <= 2'048LL; dz += 512LL) {
                        for (std::int64_t dx = -2'048LL; dx <= 2'048LL; dx += 512LL) {
                            const Vec3Mm p{ox + 16'384LL + dx, oy + 22'000LL + dy, oz + 16'384LL + dz};
                            const float f0 = s_without.eval_world_sdf_global_mm(p);
                            const float f1 = s_with.eval_world_sdf_global_mm(p);
                            if (f0 != f1) ++sdf_diffs_out;
                            if (s_without.eval_collision_sdf_mm(p) != s_with.eval_collision_sdf_mm(p)) {
                                ++coll_diffs_out;
                            }
                        }
                    }
                }
                const auto m0 = s_without.extract_chunk_raw_surface(c, 0u);
                const auto m1 = s_with.extract_chunk_raw_surface(c, 0u);
                v0_out = m0.vertices.size();
                v1_out = m1.vertices.size();
                mesh_diff_out = !surface_meshes_equal(m0, m1);
            };

            world::World gw = world::World::create(gseed, config::RuleStack{});
            simulation::run_world_genesis(gw, 120u);

            runtime::InfiniteWorldStreamer streamer_raw(gseed, 0u);
            runtime::InfiniteWorldStreamer streamer_terrain(gseed, 0u);
            world::World gw_terrain = gw;

            // 1. Live sync_chunk_to_world grammar_plan -> terrain SDF & mesh delta on fixed settlement & mine chunks
            // (checked before genesis anchor/plan-record assertions so discarding grammar_plan fails on terrain first)
            streamer_terrain.sync_chunk_to_world(gw_terrain, kFixedGrammarSettlementSync);
            {
                std::size_t sd = 0u, cd = 0u, v0 = 0u, v1 = 0u;
                bool md = false;
                measure_world_delta(streamer_raw, streamer_terrain, kFixedGrammarSettlementSync, sd, cd, md, v0, v1);
                CHECK_MSG(sd > 0u && cd > 0u && md,
                          "4.29(f) world terrain: SettlementSync grammar_plan edit must alter terrain SDF, collision "
                          "SDF, and extracted LOD0 SurfaceNetMesh (sdf_diffs=" +
                              std::to_string(sd) + ", coll_diffs=" + std::to_string(cd) +
                              ", verts=" + std::to_string(v0) + "->" + std::to_string(v1) + ")");
            }
            streamer_terrain.sync_chunk_to_world(gw_terrain, kFixedGrammarAbandonedMine);
            {
                std::size_t sd = 0u, cd = 0u, v0 = 0u, v1 = 0u;
                bool md = false;
                measure_world_delta(streamer_raw, streamer_terrain, kFixedGrammarAbandonedMine, sd, cd, md, v0, v1);
                CHECK_MSG(sd > 0u && cd > 0u && md,
                          "4.29(f) world terrain: AbandonedMine grammar_plan edit must alter terrain SDF, collision "
                          "SDF, and extracted LOD0 SurfaceNetMesh (sdf_diffs=" +
                              std::to_string(sd) + ", coll_diffs=" + std::to_string(cd) +
                              ", verts=" + std::to_string(v0) + "->" + std::to_string(v1) + ")");
            }
            // 2. Genesis i==0u SettlementGrowth -> terrain SDF & mesh delta on fixed hold chunk (0,0,0)
            // (isolate against a world with only SettlementGrowth edits on (0,0,0) applied via normal Dcal sync)
            {
                runtime::InfiniteWorldStreamer streamer_gen(gseed, 0u);
                world::World gw_no_gen_masonry = gw;
                if (auto it = gw_no_gen_masonry.Dcal.sdf_edits.find(kFixedGrammarSettlement0);
                    it != gw_no_gen_masonry.Dcal.sdf_edits.end()) {
                    std::erase_if(it->second, [](const geometry::SdfEditDelta& e) {
                        return e.kind == geometry::SdfEditKind::PlaceMasonry;
                    });
                }
                runtime::InfiniteWorldStreamer streamer_gen_base(gseed, 0u);
                streamer_gen_base.sync_world_edits_from_dcal(gw_no_gen_masonry, false);
                streamer_gen.sync_world_edits_from_dcal(gw, false);
                std::size_t sd = 0u, cd = 0u, v0 = 0u, v1 = 0u;
                bool md = false;
                measure_world_delta(streamer_gen_base, streamer_gen, kFixedGrammarSettlement0, sd, cd, md, v0, v1);
                CHECK_MSG(sd > 0u && cd > 0u && md,
                          "4.29(f) world terrain: run_world_genesis i==0u SettlementGrowth edit must alter terrain "
                          "SDF, collision SDF, and extracted LOD0 SurfaceNetMesh (sdf_diffs=" +
                              std::to_string(sd) + ", coll_diffs=" + std::to_string(cd) +
                              ", verts=" + std::to_string(v0) + "->" + std::to_string(v1) + ")");
            }

            bool saw_grammar_anchor = false;
            bool saw_solver_lock = false;
            for (const auto& a : gw.A.anchors) {
                if (a.kind.rfind("grammar:", 0) == 0u) {
                    saw_grammar_anchor = true;
                    break;
                }
            }
            for (const auto& lk : gw.H.locks) {
                if (lk.fact_key == "constraint_solver_var") {
                    saw_solver_lock = true;
                    break;
                }
            }
            CHECK(saw_grammar_anchor && saw_solver_lock && gw.Dcal.shoring_posts.empty());

            runtime::InfiniteWorldStreamer streamer(gseed, 0u);
            const auto cp0 = streamer.ensure_plan(kFixedGrammarSettlement0.x, kFixedGrammarSettlement0.y,
                                                  kFixedGrammarSettlement0.z);
            CHECK(cp0 && cp0->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
                  cp0->has_grammar_expansion && cp0->grammar_plan.nodes.size() == 4u &&
                  cp0->grammar_plan.edges.size() == 3u && cp0->grammar_plan.nodes[0].motif.provenance_epoch > 1u &&
                  cp0->grammar_plan.nodes[0].motif.applied_transform_mask != 0u);

            const auto cp_set_sync = streamer.ensure_plan(kFixedGrammarSettlementSync.x, kFixedGrammarSettlementSync.y,
                                                          kFixedGrammarSettlementSync.z);
            CHECK(cp_set_sync && cp_set_sync->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
                  cp_set_sync->has_grammar_expansion && cp_set_sync->grammar_plan.nodes.size() == 4u &&
                  cp_set_sync->grammar_plan.edges.size() == 3u);

            const auto cp_dng =
                streamer.ensure_plan(kFixedGrammarDungeon.x, kFixedGrammarDungeon.y, kFixedGrammarDungeon.z);
            CHECK(cp_dng && cp_dng->archetype == runtime::ChunkArchetype::AncientDungeon && cp_dng->has_dungeon_plan &&
                  cp_dng->has_grammar_expansion && cp_dng->grammar_plan.nodes.size() == 4u &&
                  cp_dng->grammar_plan.edges.size() == 3u &&
                  cp_dng->grammar_plan.nodes[0].motif.provenance_epoch > 1u &&
                  cp_dng->grammar_plan.nodes[0].motif.applied_transform_mask != 0u &&
                  cp_dng->grammar_plan.nodes[0].motif.culture == cp_dng->dungeon_plan.builder_culture);

            // Authoritative RecordedCommand("sync_chunk") barrier commit on un-synced SubterraneanHold & AncientDungeon
            // (using real chunk geology rather than hardcoded synthetic placeholder geology)
            auto count_solver_locks = [](const world::World& w) -> std::size_t {
                std::size_t n = 0u;
                for (const auto& lk : w.H.locks) {
                    if (lk.fact_key == "constraint_solver_var") ++n;
                }
                return n;
            };
            auto count_grammar_anchors = [](const world::World& w) -> std::size_t {
                std::size_t n = 0u;
                for (const auto& a : w.A.anchors) {
                    if (a.kind.rfind("grammar:", 0) == 0u) ++n;
                }
                return n;
            };
            const std::size_t locks_before = count_solver_locks(gw);
            const std::size_t anchors_before = count_grammar_anchors(gw);
            // run_world_genesis i==0u applies SettlementGrowth onto kFixedGrammarSettlement0 (no longer nullptr)
            {
                const auto it0 = gw.Dcal.sdf_edits.find(kFixedGrammarSettlement0);
                std::size_t masonry0 = 0u;
                if (it0 != gw.Dcal.sdf_edits.end()) {
                    for (const auto& ed : it0->second) {
                        if (ed.kind == geometry::SdfEditKind::PlaceMasonry && ed.mat_id == 5u) ++masonry0;
                    }
                }
                CHECK_MSG(masonry0 >= 2u, "4.29(f): run_world_genesis discarded i==0u SettlementGrowth Dcal edits");
            }
            auto check_grammar_world_effects = [&](const world::World& w, ChunkCoord3D cc, const runtime::ChunkPlan& cp,
                                                   const char* tag) {
                CHECK_MSG(cp.has_grammar_expansion && !cp.grammar_plan.nodes.empty(),
                          std::string("4.29(f) ") + tag + ": missing grammar_plan");
                // Every grammar node committed to World::A (exact bounds) & World::Gamma (kind==3u, exact pos)
                for (const auto& gn : cp.grammar_plan.nodes) {
                    bool found_a = false;
                    for (const auto& a : w.A.anchors) {
                        if (a.id == gn.motif.instance_id) {
                            found_a = (a.bounds.min.x == gn.motif.world_bounds.min.x &&
                                       a.bounds.min.y == gn.motif.world_bounds.min.y &&
                                       a.bounds.min.z == gn.motif.world_bounds.min.z &&
                                       a.bounds.max.x == gn.motif.world_bounds.max.x &&
                                       a.bounds.max.y == gn.motif.world_bounds.max.y &&
                                       a.bounds.max.z == gn.motif.world_bounds.max.z);
                            break;
                        }
                    }
                    CHECK_MSG(found_a, std::string("4.29(f) ") + tag + ": missing/mismatched grammar World::A anchor");
                    bool found_g = false;
                    for (const auto& tn : w.Gamma.nodes) {
                        if (tn.id == gn.motif.instance_id && tn.kind == 3u) {
                            found_g = (tn.chunk == cc && tn.pos_mm.x == gn.motif.origin_mm.x &&
                                       tn.pos_mm.y == gn.motif.origin_mm.y && tn.pos_mm.z == gn.motif.origin_mm.z);
                            break;
                        }
                    }
                    CHECK_MSG(found_g,
                              std::string("4.29(f) ") + tag + ": missing/mismatched grammar World::Gamma node");
                }
                // Every grammar edge committed to World::Gamma
                for (const auto& ge : cp.grammar_plan.edges) {
                    const StableId uid = cp.grammar_plan.nodes[ge.from].motif.instance_id;
                    const StableId vid = cp.grammar_plan.nodes[ge.to].motif.instance_id;
                    bool found_e = false;
                    for (const auto& ed : w.Gamma.edges) {
                        if (ed.from < w.Gamma.nodes.size() && ed.to < w.Gamma.nodes.size()) {
                            const StableId a = w.Gamma.nodes[ed.from].id;
                            const StableId b = w.Gamma.nodes[ed.to].id;
                            if ((a == uid && b == vid) || (a == vid && b == uid)) {
                                found_e = true;
                                break;
                            }
                        }
                    }
                    CHECK_MSG(found_e, std::string("4.29(f) ") + tag + ": missing grammar World::Gamma edge");
                }
                CHECK(w.N.cached_portal_edges == w.Gamma.edges.size());
                // Every solved constraint proposal committed as World::H lock (decoding encoded
                // "constraint_solver_var:<var_id>:<value>" payloads into fact_key + canonical_value_json, 4.2-R3b)
                for (const auto& p : cp.grammar_plan.constraint_report.proposals) {
                    const StableId want{p.proposer_id.hi ^ p.scope_id.hi, p.proposer_id.lo ^ p.scope_id.lo};
                    std::string_view want_key = p.payload;
                    std::string_view want_val = "{}";
                    constexpr std::string_view kSolverPrefix = "constraint_solver_var:";
                    if (std::string_view(p.payload).starts_with(kSolverPrefix)) {
                        const std::size_t sep = p.payload.find(':', kSolverPrefix.size());
                        if (sep != std::string::npos) {
                            want_key = "constraint_solver_var";
                            want_val = std::string_view(p.payload).substr(sep + 1u);
                        }
                    }
                    bool found_l = false;
                    for (const auto& lk : w.H.locks) {
                        if (lk.lock_id == want && lk.fact_key == want_key && lk.canonical_value_json == want_val) {
                            found_l = true;
                            break;
                        }
                    }
                    CHECK_MSG(found_l, std::string("4.29(f) ") + tag + ": missing grammar World::H lock");
                }
                // World::M holds at least each node's motif deposits, and World::S matches root culture
                CHECK(w.M.chunks.contains(cc) && w.S.chunks.contains(cc));
                const auto& mc = w.M.chunks.at(cc);
                for (const auto& gn : cp.grammar_plan.nodes) {
                    CHECK(mc.wetness_u16 >= gn.motif.wetness_deposit_u16);
                    CHECK(mc.soot_u16 >= gn.motif.soot_deposit_u16);
                    CHECK(mc.oxidation_u16 >= gn.motif.corrosion_deposit_u16);
                    CHECK(mc.flowstone_sheen_u16 >= static_cast<std::uint16_t>(gn.motif.overgrowth_u16 / 2u));
                }
                CHECK(w.S.chunks.at(cc).culture == cp.grammar_plan.nodes[0].motif.culture);
            };
            streamer.sync_chunk_to_world(gw, kFixedGrammarSettlementSync);
            const std::size_t locks_after_settle = count_solver_locks(gw);
            const std::size_t anchors_after_settle = count_grammar_anchors(gw);
            CHECK(locks_after_settle > locks_before && anchors_after_settle > anchors_before);
            check_grammar_world_effects(gw, kFixedGrammarSettlementSync, *cp_set_sync, "settlement");
            {
                const auto its = gw.Dcal.sdf_edits.find(kFixedGrammarSettlementSync);
                std::size_t masonry_s = 0u;
                bool saw_reocc = false, saw_fort = false;
                if (its != gw.Dcal.sdf_edits.end()) {
                    for (const auto& ed : its->second) {
                        if (ed.kind == geometry::SdfEditKind::PlaceMasonry && ed.mat_id == 5u && ed.tick == 2 &&
                            ed.local_center_mm.y == 22'000LL) {
                            ++masonry_s;
                            if (ed.flags == static_cast<std::uint32_t>(MotifTransformBit::Reoccupied)) saw_reocc = true;
                            if (ed.flags == static_cast<std::uint32_t>(MotifTransformBit::Fortified)) saw_fort = true;
                        }
                    }
                }
                CHECK_MSG(masonry_s == 2u && saw_reocc && saw_fort,
                          "4.29(f): SettlementGrowth historical PlaceMasonry Dcal edits not applied");
            }
            // Idempotent re-sync + drop_derivable_caches rebuild parity
            const std::size_t gn_n = gw.Gamma.nodes.size();
            const std::size_t ge_n = gw.Gamma.edges.size();
            const std::size_t dc_n = gw.Dcal.sdf_edits.at(kFixedGrammarSettlementSync).size();
            const Blake3Hash auth_before_resync = gw.compute_authoritative_hash();
            streamer.sync_chunk_to_world(gw, kFixedGrammarSettlementSync);
            CHECK(gw.Gamma.nodes.size() == gn_n && gw.Gamma.edges.size() == ge_n &&
                  gw.Dcal.sdf_edits.at(kFixedGrammarSettlementSync).size() == dc_n &&
                  count_solver_locks(gw) == locks_after_settle && count_grammar_anchors(gw) == anchors_after_settle &&
                  gw.compute_authoritative_hash() == auth_before_resync);
            gw.drop_derivable_caches();
            streamer.sync_chunk_to_world(gw, kFixedGrammarSettlementSync);
            CHECK(gw.compute_authoritative_hash() == auth_before_resync);
            check_grammar_world_effects(gw, kFixedGrammarSettlementSync, *cp_set_sync, "settlement_post_drop");

            streamer.sync_chunk_to_world(gw, kFixedGrammarDungeon);
            CHECK(count_solver_locks(gw) > locks_after_settle && count_grammar_anchors(gw) > anchors_after_settle);
            check_grammar_world_effects(gw, kFixedGrammarDungeon, *cp_dng, "dungeon");
            CHECK(gw.S.chunks.contains(kFixedGrammarDungeon) &&
                  gw.S.chunks.at(kFixedGrammarDungeon).culture == cp_dng->dungeon_plan.builder_culture);
            // Fixed abandoned DelverMine: RoofCollapse applies DepositTalus Dcal edits & blocks secondary socket edges
            const auto cp_mine = streamer.ensure_plan(kFixedGrammarAbandonedMine.x, kFixedGrammarAbandonedMine.y,
                                                      kFixedGrammarAbandonedMine.z);
            CHECK(cp_mine && cp_mine->archetype == runtime::ChunkArchetype::DelverMine && cp_mine->has_mine_plan &&
                  cp_mine->mine_plan_v3.base.abandoned && cp_mine->has_grammar_expansion &&
                  cp_mine->grammar_historical_event == HistoricalMotifEvent::RoofCollapse &&
                  cp_mine->grammar_historical_epoch == 2u);
            streamer.sync_chunk_to_world(gw, kFixedGrammarAbandonedMine);
            check_grammar_world_effects(gw, kFixedGrammarAbandonedMine, *cp_mine, "abandoned_mine");
            {
                const auto itm = gw.Dcal.sdf_edits.find(kFixedGrammarAbandonedMine);
                std::size_t talus_m = 0u;
                bool saw_coll = false, saw_buried = false;
                if (itm != gw.Dcal.sdf_edits.end()) {
                    for (const auto& ed : itm->second) {
                        if (ed.kind == geometry::SdfEditKind::DepositTalus && ed.mat_id == 2u && ed.tick == 2 &&
                            ed.local_center_mm.y == 22'000LL) {
                            ++talus_m;
                            if (ed.flags == static_cast<std::uint32_t>(MotifTransformBit::Collapsed)) saw_coll = true;
                            if (ed.flags == static_cast<std::uint32_t>(MotifTransformBit::PartiallyBuried))
                                saw_buried = true;
                        }
                    }
                }
                CHECK_MSG(talus_m == 2u && saw_coll && saw_buried,
                          "4.29(f): RoofCollapse historical DepositTalus Dcal edits not applied");
                bool saw_open_primary = false, saw_blocked_secondary = false;
                for (const auto& ge : cp_mine->grammar_plan.edges) {
                    const StableId uid = cp_mine->grammar_plan.nodes[ge.from].motif.instance_id;
                    const StableId vid = cp_mine->grammar_plan.nodes[ge.to].motif.instance_id;
                    for (const auto& ed : gw.Gamma.edges) {
                        const StableId a = gw.Gamma.nodes[ed.from].id;
                        const StableId b = gw.Gamma.nodes[ed.to].id;
                        if ((a == uid && b == vid) || (a == vid && b == uid)) {
                            if (ge.socket_id == 1u && !ed.has_door && ed.door_open && ed.capabilities != 0u)
                                saw_open_primary = true;
                            if (ge.socket_id >= 2u && ed.has_door && !ed.door_open && ed.capabilities == 0u)
                                saw_blocked_secondary = true;
                        }
                    }
                }
                CHECK_MSG(saw_open_primary && saw_blocked_secondary,
                          "4.29(f): RoofCollapse must keep primary socket open and block secondary socket edge");
            }
        }
    }

    // 4.30 Phase 4 Gen 5 (v3.2.1): §10.2 & ALG-DUNGEON-GRAMMAR-v3 Multi-Story Non-Softlockable Dungeons
    {
        using namespace generation::constructed;
        const WorldKey dwk = derive_world_key(seed128_from_u64(43001ull, 9ull));

        // 4.30(a) 10.2-R1 / ALG-08: builder_culture variation, ChasmBridge role, §10.2.1 constants,
        // canonical (bsp_node_id ASC, room_id ASC, edge_id ASC) sorting & sealed 850 mm SecretHollowVault
        {
            const AabbMm bounds{{0, 0, 0}, {32'768, 32'768, 32'768}};
            const auto dp_delver = generate_dungeon(dwk, ChunkCoord3D{1, -1, 2}, bounds, world::CultureId::Delver, 4u);
            const auto dp_deep = generate_dungeon(dwk, ChunkCoord3D{1, -1, 2}, bounds, world::CultureId::Deepfolk, 4u);
            const auto dp_ward = generate_dungeon(dwk, ChunkCoord3D{1, -1, 2}, bounds, world::CultureId::Wardens, 4u);
            CHECK(dp_delver.builder_culture == world::CultureId::Delver &&
                  dp_deep.builder_culture == world::CultureId::Deepfolk &&
                  dp_ward.builder_culture == world::CultureId::Wardens);
            CHECK(dp_delver.dungeon_id != dp_deep.dungeon_id && dp_delver.dungeon_id != dp_ward.dungeon_id);
            // Canonical 28-byte scope includes builder_culture for Wardens (no 2.x 24-byte compat shim)
            std::array<std::uint8_t, 28> ward_scope{};
            encode_i64_le(ward_scope.data() + 0, 1LL);
            encode_i64_le(ward_scope.data() + 8, -1LL);
            encode_i64_le(ward_scope.data() + 16, 2LL);
            encode_u32_le(ward_scope.data() + 24, static_cast<std::uint32_t>(world::CultureId::Wardens));
            const StableId expected_ward_id = derive_stable_id(dwk, "ISLWE/DUNGEON/ID", ward_scope, 0u);
            const StableId legacy_ward_id =
                derive_stable_id(dwk, "ISLWE/DUNGEON/ID", std::span<const std::uint8_t>(ward_scope.data(), 24u), 0u);
            CHECK(dp_ward.dungeon_id == expected_ward_id && dp_ward.dungeon_id != legacy_ward_id);

            auto spec_role_bit = [](DungeonRoomRole r) -> std::uint32_t {
                switch (r) {
                case DungeonRoomRole::EntryVestibule:
                    return 1u << 0;
                case DungeonRoomRole::PillaredNave:
                    return 1u << 1;
                case DungeonRoomRole::SpiralStepwellShaft:
                    return 1u << 2;
                case DungeonRoomRole::ChasmBridge:
                    return 1u << 3;
                case DungeonRoomRole::HydraulicSluiceChamber:
                    return 1u << 4;
                case DungeonRoomRole::CatacombCrypt:
                    return 1u << 5;
                case DungeonRoomRole::SanctumAltar:
                    return 1u << 6;
                case DungeonRoomRole::SecretHollowVault:
                    return 1u << 7;
                default:
                    return 0u;
                }
            };
            auto check_bsp_invariants = [&](const DungeonPlan& dp, std::uint32_t& seen_roles_mask) {
                CHECK(dp.rooms.size() >= 8u && dp.rooms.size() <= 28u);
                std::int32_t min_story = dp.rooms[0].story_level;
                std::int32_t max_story = dp.rooms[0].story_level;
                std::uint32_t kraft_sum = 0u;
                for (std::size_t ri = 0; ri < dp.rooms.size(); ++ri) {
                    const auto& rm = dp.rooms[ri];
                    CHECK(rm.bsp_node_id >= 1u && rm.bsp_node_id < 64u); // depth <= 5
                    if (rm.bsp_node_id >= 1u && rm.bsp_node_id < 64u) {
                        unsigned d = 0u;
                        for (std::uint32_t tmp = rm.bsp_node_id; tmp > 1u; tmp >>= 1u) {
                            ++d;
                        }
                        kraft_sum += (32u >> d);
                    }
                    const std::uint32_t rbit = spec_role_bit(rm.role);
                    CHECK_MSG(rbit != 0u, "Unexpected non-spec DungeonRoomRole");
                    seen_roles_mask |= rbit;
                    min_story = std::min(min_story, rm.story_level);
                    max_story = std::max(max_story, rm.story_level);
                    for (std::size_t rj = ri + 1u; rj < dp.rooms.size(); ++rj) {
                        const auto& a = rm.bounds;
                        const auto& b = dp.rooms[rj].bounds;
                        const std::int64_t gx = std::max(b.min.x - a.max.x, a.min.x - b.max.x);
                        const std::int64_t gy = std::max(b.min.y - a.max.y, a.min.y - b.max.y);
                        const std::int64_t gz = std::max(b.min.z - a.max.z, a.min.z - b.max.z);
                        CHECK(gx >= 800LL || gz >= 800LL || gy >= 600LL);
                    }
                }
                CHECK_MSG(kraft_sum == 32u,
                          "10.2-R1: BSP leaves must form a complete binary tree without resize truncation");
                CHECK(max_story > min_story); // multi-elevation (>= 2 story levels)
                for (const auto& ed : dp.edges) {
                    const auto& a = dp.rooms[ed.from].bounds;
                    const auto& b = dp.rooms[ed.to].bounds;
                    const std::int64_t ox = std::min(a.max.x, b.max.x) - std::max(a.min.x, b.min.x);
                    const std::int64_t oy = std::min(a.max.y, b.max.y) - std::max(a.min.y, b.min.y);
                    const std::int64_t oz = std::min(a.max.z, b.max.z) - std::max(a.min.z, b.min.z);
                    const std::int64_t gx = std::min(std::llabs(a.max.x - b.min.x), std::llabs(b.max.x - a.min.x));
                    const std::int64_t gy = std::min(std::llabs(a.max.y - b.min.y), std::llabs(b.max.y - a.min.y));
                    const std::int64_t gz = std::min(std::llabs(a.max.z - b.min.z), std::llabs(b.max.z - a.min.z));
                    const bool horiz_ok = (gx <= 900LL && oy >= 2'200LL && oz >= 1'600LL) ||
                                          (gz <= 900LL && oy >= 2'200LL && ox >= 1'600LL);
                    const bool vert_ok = (gy <= 700LL && ox >= 2'000LL && oz >= 2'000LL);
                    CHECK(horiz_ok || vert_ok);
                }
            };

            std::uint32_t seen_roles_mask = 0u;
            for (int c = 0; c < 6; ++c) {
                const auto dp =
                    generate_dungeon(dwk, ChunkCoord3D{c, -1, c * 2}, bounds, static_cast<world::CultureId>(c % 3), 4u);
                check_bsp_invariants(dp, seen_roles_mask);
                for (std::size_t ri = 0; ri < dp.rooms.size(); ++ri) {
                    const auto& rm = dp.rooms[ri];
                    CHECK(rm.id == ri);
                    if (ri > 0u) {
                        CHECK(dp.rooms[ri - 1u].bsp_node_id <= rm.bsp_node_id);
                    }
                    CHECK(rm.bounds.max.x - rm.bounds.min.x >= 6'000LL &&
                          rm.bounds.max.y - rm.bounds.min.y >= 4'200LL && rm.bounds.max.z - rm.bounds.min.z >= 6'000LL);
                }
                for (std::size_t ei = 0; ei < dp.edges.size(); ++ei) {
                    CHECK(dp.edges[ei].edge_id == ei);
                    const bool touches_vault =
                        (dp.edges[ei].from == dp.secret_vault_room || dp.edges[ei].to == dp.secret_vault_room);
                    CHECK(dp.edges[ei].concealed_secret_wall == touches_vault);
                    if (touches_vault) CHECK(dp.edges[ei].secret_wall_thickness_mm == 850);
                }

                // Open-edge BFS from entry_room must NOT reach SecretHollowVault without wall breach
                std::vector<bool> vis(dp.rooms.size(), false);
                std::queue<std::uint32_t> q;
                vis[dp.entry_room] = true;
                q.push(dp.entry_room);
                while (!q.empty()) {
                    const std::uint32_t u = q.front();
                    q.pop();
                    for (const auto& ed : dp.edges) {
                        if (ed.concealed_secret_wall) continue;
                        if (ed.from == u && !vis[ed.to]) {
                            vis[ed.to] = true;
                            q.push(ed.to);
                        }
                        if (!ed.one_way_shortcut && ed.to == u && !vis[ed.from]) {
                            vis[ed.from] = true;
                            q.push(ed.from);
                        }
                    }
                }
                CHECK(!vis[dp.secret_vault_room] && vis[dp.sanctum_room]);
            }
            // Large envelope that triggers the <= 28 BSP leaf & depth <= 5 caps (§10.2.1)
            const AabbMm huge_bounds{{0, 0, 0}, {262'144, 131'072, 262'144}};
            for (int c = 0; c < 4; ++c) {
                const auto dp_big = generate_dungeon(dwk, ChunkCoord3D{10 + c, -2, c}, huge_bounds,
                                                     static_cast<world::CultureId>(c % 3), 4u);
                check_bsp_invariants(dp_big, seen_roles_mask);
            }
            CHECK_MSG(seen_roles_mask == 0xFFu, "Expected all 8 §10.2 DungeonRoomRoles across test seeds");
        }

        // 4.30(b) 10.2-R2: gate_count <= 4 across bits 0..3, sluice puzzle, & negative n*16*2 state proofs
        {
            const AabbMm large_env{{0, 0, 0}, {65'536, 28'000, 65'536}};
            std::size_t max_found_gates = 0u;
            bool saw_multi_gate_seed = false;
            bool saw_water_seed = false;
            bool saw_lever = false;
            bool saw_emblem = false;
            for (int si = 0; si < 16; ++si) {
                const auto lwk = derive_world_key(seed128_from_u64(43020ull + static_cast<std::uint64_t>(si), 5ull));
                auto dp = generate_dungeon(lwk, ChunkCoord3D{si, -2, si}, large_env, world::CultureId::Wardens, 4u);
                CHECK(dp.max_gate_count == 4u && dp.verified_no_softlock && verify_no_softlock_states(dp));
                CHECK(dp.lock_plan.placements.size() <= 4u);
                max_found_gates = std::max(max_found_gates, dp.lock_plan.placements.size());
                if (dp.lock_plan.placements.size() >= 3u) {
                    saw_multi_gate_seed = true;
                    // Deleting any single LockKeyPlacement on a gated cut edge must fail verify_no_softlock_states
                    DungeonPlan broken = dp;
                    broken.lock_plan.placements.pop_back();
                    CHECK(!verify_no_softlock_states(broken));
                }
                if (dp.lock_plan.has_water_puzzle) {
                    saw_water_seed = true;
                    CHECK(dp.lock_plan.sluice_wheel_room != dp.secret_vault_room);
                }
                for (const auto& lkp : dp.lock_plan.placements) {
                    if (lkp.mechanism == GateMechanismKind::CounterweightLever) saw_lever = true;
                    if (lkp.mechanism == GateMechanismKind::KeyRingEmblem) saw_emblem = true;
                    CHECK(lkp.gate_bit < 4u && lkp.placed_in_room != dp.secret_vault_room &&
                          lkp.placed_in_room != dp.sanctum_room);
                }
            }
            CHECK(saw_multi_gate_seed && max_found_gates >= 3u && saw_water_seed && saw_lever && saw_emblem);

            const auto dp_cap1 = generate_dungeon(dwk, ChunkCoord3D{0, -2, 0}, large_env, world::CultureId::Delver, 1u);
            CHECK(dp_cap1.max_gate_count == 1u && dp_cap1.lock_plan.placements.size() <= 1u &&
                  dp_cap1.verified_no_softlock);
            const auto dp_cap7 = generate_dungeon(dwk, ChunkCoord3D{1, -2, 1}, large_env, world::CultureId::Delver, 7u);
            CHECK(dp_cap7.max_gate_count == 4u && dp_cap7.lock_plan.placements.size() <= 4u &&
                  dp_cap7.verified_no_softlock);
        }

        // 4.30(c) 10.2-R3: Trap builder provenance/age/decay/35 mm telegraph & good.climb_piton guard
        {
            const AabbMm bounds{{0, 0, 0}, {32'768, 32'768, 32'768}};
            const auto dp = generate_dungeon(dwk, ChunkCoord3D{2, -1, 3}, bounds, world::CultureId::Deepfolk, 4u);
            bool saw_trap_prov = false;
            for (const auto& rm : dp.rooms) {
                if (!rm.has_fair_trap) continue;
                CHECK(rm.trap_builder_culture == world::CultureId::Deepfolk && rm.trap_age_years > 0u &&
                      rm.trap_maintenance_decay_q16 > 0u && rm.trap_plate_protrusion_mm == 35 && rm.trap_crouch_safe &&
                      rm.trap_wedgeable_with_piton);
                saw_trap_prov = true;
            }
            CHECK(saw_trap_prov);

            // Runtime PressureTrap must reject wedging when piton_count == 0, and succeed when piton_count > 0
            runtime::InfiniteWorldStreamer trap_st(seed128_from_u64(42ull, 0ull), 0u);
            constexpr ChunkCoord3D tc{5, 0, -4};
            const auto cp_tr = trap_st.ensure_plan(tc.x, tc.y, tc.z);
            CHECK(cp_tr && cp_tr->archetype == runtime::ChunkArchetype::AncientDungeon);
            float px = 16.0f, py = cp_tr->floor_ly + 1.0f, pz = 16.0f;
            trap_st.teleport_to_chunk(tc.x, tc.y, tc.z, px, py, pz, false);
            trap_st.flush_streaming();
            Vec3Mm tpos{};
            bool found_t = false;
            for (const auto& e : trap_st.snapshot_entities()) {
                if (e.active && e.home_chunk == tc && e.kind == runtime::InteractiveKind::PressureTrap) {
                    tpos = e.pos_mm;
                    found_t = true;
                    break;
                }
            }
            CHECK(found_t);
            const float lx = static_cast<float>(tpos.x - tc.x * kChunkExtentMm) * 0.001f;
            const float ly = static_cast<float>(tpos.y - tc.y * kChunkExtentMm) * 0.001f;
            const float lz = static_cast<float>(tpos.z - tc.z * kChunkExtentMm) * 0.001f;
            auto is_trap_toggled = [&]() -> bool {
                for (const auto& e : trap_st.snapshot_entities()) {
                    if (e.active && e.home_chunk == tc && e.kind == runtime::InteractiveKind::PressureTrap &&
                        e.pos_mm.x == tpos.x && e.pos_mm.y == tpos.y && e.pos_mm.z == tpos.z) {
                        return e.toggled;
                    }
                }
                return false;
            };
            const auto r_null = trap_st.try_interact(lx, ly + 1.6f, lz - 1.0f, 0.0f, -0.6f, 0.8f, nullptr);
            CHECK_MSG(!r_null.item_collected && !is_trap_toggled(),
                      "10.2-R3: PressureTrap wedging must fail closed when ctrl == nullptr (no piton inventory)");

            runtime::FpsControllerState zero_pitons{};
            zero_pitons.piton_count = 0u;
            const auto r_fail = trap_st.try_interact(lx, ly + 1.6f, lz - 1.0f, 0.0f, -0.6f, 0.8f, &zero_pitons);
            CHECK(!r_fail.item_collected && zero_pitons.piton_count == 0u && !is_trap_toggled());

            runtime::FpsControllerState has_pitons{};
            has_pitons.piton_count = 2u;
            const auto r_ok = trap_st.try_interact(lx, ly + 1.6f, lz - 1.0f, 0.0f, -0.6f, 0.8f, &has_pitons);
            CHECK(r_ok.item_collected && has_pitons.piton_count == 1u && is_trap_toggled());
        }

        // 4.30(d) 10.2-R4: Runtime realizes > 6 rooms at planned bounds, spawns KeyRingEmblem/Lever/SluiceWheel
        // in placed_in_room, & unlocks chunk gate on KeyRingEmblem collection
        {
            runtime::InfiniteWorldStreamer dng_st(seed128_from_u64(43040ull, 3ull), 0u);
            constexpr ChunkCoord3D dc{5, 0, -8};
            const auto dp_rt = dng_st.ensure_plan(dc.x, dc.y, dc.z);
            bool has_emblem = false;
            bool has_lever = false;
            if (dp_rt && dp_rt->has_dungeon_plan) {
                for (const auto& lkp : dp_rt->dungeon_plan.lock_plan.placements) {
                    if (lkp.mechanism == GateMechanismKind::KeyRingEmblem) has_emblem = true;
                    if (lkp.mechanism == GateMechanismKind::CounterweightLever) has_lever = true;
                }
            }
            CHECK(dp_rt != nullptr && dp_rt->archetype == runtime::ChunkArchetype::AncientDungeon &&
                  dp_rt->has_dungeon_plan && dp_rt->dungeon_plan.rooms.size() >= 8u && has_emblem && has_lever &&
                  dp_rt->csg_graph != nullptr);
            if (dp_rt) {
                dng_st.set_portcullis_open_state(dc, false);
                float dpx = dp_rt->hub_lx, dpy = dp_rt->floor_ly + 1.0f, dpz = dp_rt->hub_lz;
                dng_st.teleport_to_chunk(dc.x, dc.y, dc.z, dpx, dpy, dpz, false);
                dng_st.flush_streaming();
                // Room index >= 7 (beyond old cap of 6) must carve open void if away from hub/secret-vault/shaft
                int void_rooms_past6 = 0;
                for (std::size_t ri = 6u; ri < dp_rt->dungeon_plan.rooms.size(); ++ri) {
                    const auto& rm = dp_rt->dungeon_plan.rooms[ri];
                    if (rm.id == dp_rt->dungeon_plan.secret_vault_room) continue;
                    const std::int64_t mid_x = (rm.bounds.min.x + rm.bounds.max.x) / 2;
                    const std::int64_t mid_y = (rm.bounds.min.y + rm.bounds.max.y) / 2;
                    const std::int64_t mid_z = (rm.bounds.min.z + rm.bounds.max.z) / 2;
                    const float rx = std::clamp(static_cast<float>(mid_x - dc.x * kChunkExtentMm) * 0.001f, 5.8f,
                                                kChunkExtentMm * 0.001f - 5.8f);
                    const float ry = std::clamp(static_cast<float>(mid_y - dc.y * kChunkExtentMm) * 0.001f, 4.2f,
                                                kChunkExtentMm * 0.001f - 4.2f);
                    const float rz = std::clamp(static_cast<float>(mid_z - dc.z * kChunkExtentMm) * 0.001f, 5.8f,
                                                kChunkExtentMm * 0.001f - 5.8f);
                    if (dng_st.eval_local_sdf(rx, ry, rz) > 0.05f) ++void_rooms_past6;
                }
                CHECK(void_rooms_past6 >= 1);

                Vec3Mm emb_pos{};
                std::uint8_t emb_subtype = 0u;
                bool found_emb = false;
                Vec3Mm lev_pos{};
                std::uint8_t lev_subtype = 0u;
                bool found_lev = false;
                for (const auto& e : dng_st.snapshot_entities()) {
                    if (!e.active || !(e.home_chunk == dc)) continue;
                    if (!found_emb && e.kind == runtime::InteractiveKind::CollectibleArtifact && e.id.hi == 0xD0C0ull) {
                        emb_pos = e.pos_mm;
                        emb_subtype = e.subtype;
                        found_emb = true;
                    } else if (!found_lev && e.kind == runtime::InteractiveKind::PortcullisLever &&
                               e.id.hi == 0xC0C0ull) {
                        lev_pos = e.pos_mm;
                        lev_subtype = e.subtype;
                        found_lev = true;
                    }
                }
                CHECK(found_emb && found_lev && dng_st.dungeon_unlocked_gate_mask(dc) == 0u);
                const float ex = static_cast<float>(emb_pos.x - dc.x * kChunkExtentMm) * 0.001f;
                const float ey = static_cast<float>(emb_pos.y - dc.y * kChunkExtentMm) * 0.001f;
                const float ez = static_cast<float>(emb_pos.z - dc.z * kChunkExtentMm) * 0.001f;
                runtime::FpsControllerState pctrl{};
                const auto r_emb = dng_st.try_interact(ex, ey + 0.8f, ez - 0.8f, 0.0f, -0.5f, 0.86f, &pctrl);
                const std::uint8_t emb_bit = static_cast<std::uint8_t>(1u << (emb_subtype & 3u));
                CHECK(r_emb.item_collected && r_emb.gate_toggled &&
                      (dng_st.dungeon_unlocked_gate_mask(dc) & emb_bit) == emb_bit);

                const float lx = static_cast<float>(lev_pos.x - dc.x * kChunkExtentMm) * 0.001f;
                const float ly = static_cast<float>(lev_pos.y - dc.y * kChunkExtentMm) * 0.001f;
                const float lz = static_cast<float>(lev_pos.z - dc.z * kChunkExtentMm) * 0.001f;
                const auto r_lev = dng_st.try_interact(lx, ly + 1.0f, lz - 0.9f, 0.0f, -0.4f, 0.9f, &pctrl);
                const std::uint8_t lev_bit = static_cast<std::uint8_t>(1u << (lev_subtype & 3u));
                CHECK(r_lev.gate_toggled && (dng_st.dungeon_unlocked_gate_mask(dc) & lev_bit) == lev_bit);

                // Also verify runtime HydraulicSluiceWheel spawn on an AncientDungeon chunk with has_water_puzzle
                constexpr ChunkCoord3D wc{0, 0, -10};
                const auto wp_rt = dng_st.ensure_plan(wc.x, wc.y, wc.z);
                CHECK(wp_rt != nullptr && wp_rt->archetype == runtime::ChunkArchetype::AncientDungeon &&
                      wp_rt->has_dungeon_plan && wp_rt->dungeon_plan.lock_plan.has_water_puzzle);
                if (wp_rt) {
                    if (!(wc == dc)) {
                        float wpx = wp_rt->hub_lx, wpy = wp_rt->floor_ly + 1.0f, wpz = wp_rt->hub_lz;
                        dng_st.teleport_to_chunk(wc.x, wc.y, wc.z, wpx, wpy, wpz, false);
                        dng_st.flush_streaming();
                    }
                    bool found_sluice = false;
                    for (const auto& e : dng_st.snapshot_entities()) {
                        if (e.active && e.home_chunk == wc && e.kind == runtime::InteractiveKind::SluiceWheel &&
                            e.id.hi == 0xC0D0ull) {
                            found_sluice = true;
                            break;
                        }
                    }
                    CHECK(found_sluice);
                }
            }
        }
    }

    // 4.31 Phase 4 Gen 6 (v3.2.1): §10.3 Historical Mine Optimization & Infrastructure (10.3-R1, 10.3-R2, ALG-09)
    {
        using namespace generation::constructed;
        const WorldPosition mc_wp = *offset_world_position(WorldPosition{}, Vec3Mm{32'768, -140'000, 65'536});

        // 4.31(a) 10.3-R1 / ALG-09: Imperfect OreEstimate -> prospecting refinement, exact J(b_k) accounting,
        // tech_tier & hydro_risk sensitivity, & canonical (j_profit_q16 DESC, level_y DESC, block_coord ASC) tie-break
        {
            const auto mp_t0 = plan_historical_mine_v3(gctx, ChunkCoord3D{1, -4, 2}, mc_wp, 0u, 32'768u);
            const auto mp_t2 = plan_historical_mine_v3(gctx, ChunkCoord3D{1, -4, 2}, mc_wp, 2u, 32'768u);
            const auto mp_hlo = plan_historical_mine_v3(gctx, ChunkCoord3D{1, -4, 2}, mc_wp, 1u, 8'000u);
            const auto mp_hhi = plan_historical_mine_v3(gctx, ChunkCoord3D{1, -4, 2}, mc_wp, 1u, 60'000u);
            CHECK(mp_t0.tech_tier == 0u && mp_t0.hydro_risk_u16 == 32'768u);
            CHECK(mp_t2.tech_tier == 2u && mp_t2.hydro_risk_u16 == 32'768u);
            CHECK(mp_hlo.tech_tier == 1u && mp_hlo.hydro_risk_u16 == 8'000u && mp_hhi.hydro_risk_u16 == 60'000u);
            CHECK(mp_t2.prospected_count >= 1u && !mp_t2.base.exploratory_crosscuts.empty());

            bool saw_imperfect_est = false;
            bool saw_prospected_refined = false;
            std::int64_t sum_dig_hoist_t0 = 0, sum_dig_hoist_t2 = 0;
            std::int64_t sum_drain_lo = 0, sum_drain_hi = 0;
            for (std::size_t i = 0u; i < 18u; ++i) {
                const auto& eb0 = mp_t0.estimated_blocks[i];
                const auto& eb2 = mp_t2.estimated_blocks[i];
                if (eb2.estimated_grade_ppm != eb2.true_grade_ppm) saw_imperfect_est = true;
                if (eb2.prospected) {
                    CHECK(eb2.refined_grade_ppm == eb2.true_grade_ppm);
                    saw_prospected_refined = true;
                }
                const std::int64_t j_check = eb2.block.mineral_value - eb2.block.excavate_cost - eb2.block.hoist_cost -
                                             eb2.block.shoring_cost - eb2.block.drainage_cost;
                CHECK(eb2.block.net_profit_j == j_check && eb2.j_profit_q16 == j_check * 65'536LL);
                CHECK(eb2.block.mined == (j_check > 0LL));
                sum_dig_hoist_t0 += eb0.block.excavate_cost + eb0.block.hoist_cost;
                sum_dig_hoist_t2 += eb2.block.excavate_cost + eb2.block.hoist_cost;
                sum_drain_lo += mp_hlo.estimated_blocks[i].block.drainage_cost;
                sum_drain_hi += mp_hhi.estimated_blocks[i].block.drainage_cost;
            }
            CHECK(saw_imperfect_est && saw_prospected_refined && sum_dig_hoist_t0 > sum_dig_hoist_t2 &&
                  sum_drain_hi > sum_drain_lo);

            for (std::size_t k = 1u; k < mp_t2.canonical_extraction_order.size(); ++k) {
                const auto& a = mp_t2.estimated_blocks[mp_t2.canonical_extraction_order[k - 1u]];
                const auto& b = mp_t2.estimated_blocks[mp_t2.canonical_extraction_order[k]];
                CHECK(a.j_profit_q16 >= b.j_profit_q16);
                if (a.j_profit_q16 == b.j_profit_q16) {
                    const bool tie_ok =
                        (a.block.center_mm.y > b.block.center_mm.y) ||
                        (a.block.center_mm.y == b.block.center_mm.y &&
                         (a.block.center_mm.x < b.block.center_mm.x ||
                          (a.block.center_mm.x == b.block.center_mm.x && a.block.center_mm.z <= b.block.center_mm.z)));
                    CHECK(tie_ok);
                }
            }
            CHECK(mp_t2.canonical_extraction_order == sort_mine_extraction_order(mp_t2.estimated_blocks));

            // Synthetic non-trivial tie-break permutation invariance across all 4 sort keys:
            // (j_profit_q16 DESC, center_mm.y DESC, center_mm.x ASC, center_mm.z ASC)
            {
                auto mk_est = [](std::int64_t j_q16, Vec3Mm c) {
                    MineBlockEstimate e{};
                    e.j_profit_q16 = j_q16;
                    e.block.center_mm = c;
                    return e;
                };
                const std::array<MineBlockEstimate, 5> expected_seq = {
                    mk_est(200LL * 65'536LL, Vec3Mm{8'000, 10'000, 6'000}),
                    mk_est(100LL * 65'536LL, Vec3Mm{9'000, 15'000, 9'000}),
                    mk_est(100LL * 65'536LL, Vec3Mm{5'000, 10'000, 9'000}),
                    mk_est(100LL * 65'536LL, Vec3Mm{8'000, 10'000, 2'000}),
                    mk_est(100LL * 65'536LL, Vec3Mm{8'000, 10'000, 6'000}),
                };
                const std::vector<MineBlockEstimate> fwd(expected_seq.begin(), expected_seq.end());
                const std::vector<MineBlockEstimate> rev(expected_seq.rbegin(), expected_seq.rend());
                const std::vector<MineBlockEstimate> mix = {expected_seq[2], expected_seq[4], expected_seq[0],
                                                            expected_seq[3], expected_seq[1]};
                const auto ord_fwd = sort_mine_extraction_order(fwd);
                const auto ord_rev = sort_mine_extraction_order(rev);
                const auto ord_mix = sort_mine_extraction_order(mix);
                CHECK(ord_fwd.size() == 5u && ord_rev.size() == 5u && ord_mix.size() == 5u);
                for (std::size_t k = 0u; k < 5u; ++k) {
                    CHECK(fwd[ord_fwd[k]].j_profit_q16 == expected_seq[k].j_profit_q16 &&
                          fwd[ord_fwd[k]].block.center_mm == expected_seq[k].block.center_mm);
                    CHECK(rev[ord_rev[k]].j_profit_q16 == expected_seq[k].j_profit_q16 &&
                          rev[ord_rev[k]].block.center_mm == expected_seq[k].block.center_mm);
                    CHECK(mix[ord_mix[k]].j_profit_q16 == expected_seq[k].j_profit_q16 &&
                          mix[ord_mix[k]].block.center_mm == expected_seq[k].block.center_mm);
                }
            }

            // Fixed-coordinate proofs that plan_historical_mine_v3 delegates to sample_geology_with_macro:
            // (1) Worley fracture -4 GSI delta on faulted damage-zone block raises shoring_cost;
            // (2) CryoGlacialShelf uses province surface_datum_temp_mK (< 273,150 mK, not hardcoded 284,000 mK).
            {
                constexpr MacroCoord kWorleyMacro{11, 0, 0};
                constexpr ChunkCoord3D kWorleyChunk{360'454, -3, 6};
                const WorldPosition wwp = *offset_world_position(
                    WorldPosition{kWorleyMacro, CellCoord{0, 0, 0}, {}},
                    Vec3Mm{6LL * 32'768LL + 16'384LL, -3LL * 32'768LL + 16'384LL, 6LL * 32'768LL + 16'384LL});
                const auto mp_w = plan_historical_mine_v3(gctx, kWorleyChunk, wwp, 1u, 32'768u);
                const auto wprov = generation::geology::sample_province(gctx, wwp);
                const auto wintr = generation::geology::sample_intrusion(gctx, wwp);
                const auto wfault = generation::geology::sample_fault(gctx, wwp);
                std::array<std::uint8_t, 24> wscope{};
                encode_i64_le(wscope.data() + 0, kWorleyChunk.x);
                encode_i64_le(wscope.data() + 8, kWorleyChunk.y);
                encode_i64_le(wscope.data() + 16, kWorleyChunk.z);
                auto wst = derive_philox_stream(gctx.world_key, "ISLWE/MINE/HISTORY", wscope, 0u);
                const auto ww0 = philox4x32_10(wst.counter, wst.key);
                const std::int64_t seam_dy0 = static_cast<std::int64_t>(ww0[2] % 1'101u) - 550LL;
                const Vec3Mm off0{-9'000LL, -4'000LL + seam_dy0, -9'000LL};
                const WorldPosition swp0 = *offset_world_position(wwp, off0);
                const auto wgs0 =
                    generation::geology::sample_geology_with_macro(gctx, swp0, wprov, wintr, wfault, false);
                const auto& wrk0 = generation::geology::rock_unit_by_id(wgs0.rock_id);
                const std::int32_t gsi_no_wor =
                    std::clamp<std::int32_t>(wrk0.base_gsi - (wgs0.fault.in_damage_zone ? 25 : 0), 15, 90);
                CHECK(wgs0.effective_gsi == 39 && gsi_no_wor == 43 && wgs0.effective_gsi == gsi_no_wor - 4);
                const std::int64_t hdist_m =
                    std::max<std::int64_t>(2LL, (std::abs(off0.x) + std::abs(off0.z)) / 1000LL);
                const std::int64_t span_m = 4LL + (hdist_m / 6LL);
                const std::int64_t exp_shore_wor = std::max<std::int64_t>(
                    200LL, span_m * std::max<std::int64_t>(50LL, (90 - wgs0.effective_gsi) * 18LL));
                const std::int64_t exp_shore_no_wor =
                    std::max<std::int64_t>(200LL, span_m * std::max<std::int64_t>(50LL, (90 - gsi_no_wor) * 18LL));
                CHECK(mp_w.estimated_blocks[0].block.shoring_cost == exp_shore_wor &&
                      mp_w.estimated_blocks[0].block.shoring_cost > exp_shore_no_wor);

                constexpr MacroCoord kCryoMacro{1, 0, 3};
                constexpr ChunkCoord3D kCryoChunk{32'768, 0, 98'304};
                const WorldPosition cwp = *offset_world_position(WorldPosition{kCryoMacro, CellCoord{0, 0, 0}, {}},
                                                                 Vec3Mm{16'384LL, 16'384LL, 16'384LL});
                const auto mp_c = plan_historical_mine_v3(gctx, kCryoChunk, cwp, 1u, 32'768u);
                const auto cprov = generation::geology::sample_province(gctx, cwp);
                const auto cintr = generation::geology::sample_intrusion(gctx, cwp);
                const auto cfault = generation::geology::sample_fault(gctx, cwp);
                CHECK(cprov.lithology == generation::geology::LithologyClass::CryoGlacialShelf &&
                      cprov.surface_datum_temp_mK < 273'150 && cprov.surface_datum_temp_mK != 284'000);
                std::array<std::uint8_t, 24> cscope{};
                encode_i64_le(cscope.data() + 0, kCryoChunk.x);
                encode_i64_le(cscope.data() + 8, kCryoChunk.y);
                encode_i64_le(cscope.data() + 16, kCryoChunk.z);
                auto cst = derive_philox_stream(gctx.world_key, "ISLWE/MINE/HISTORY", cscope, 0u);
                const auto cw0 = philox4x32_10(cst.counter, cst.key);
                const std::int64_t cseam0 = static_cast<std::int64_t>(cw0[2] % 1'101u) - 550LL;
                const Vec3Mm coff0{-9'000LL, -4'000LL + cseam0, -9'000LL};
                const WorldPosition cswp0 = *offset_world_position(cwp, coff0);
                const auto cgs0 =
                    generation::geology::sample_geology_with_macro(gctx, cswp0, cprov, cintr, cfault, false);
                const auto ccave0 = generation::speleogenesis::sample_cave(gctx, cswp0, cgs0);
                const auto chydro0 = generation::hydrology::sample_hydrology(gctx, cswp0, cgs0, ccave0);
                const std::int64_t cbase_drain0 =
                    (chydro0.has_standing_water ? 500LL : 0LL) + (chydro0.has_river_channel ? 650LL : 0LL) +
                    (chydro0.is_phreatic_siphon ? 1600LL : 0LL) + (cgs0.ore.amd_reactive ? 1400LL : 200LL) +
                    (cgs0.permeability_u16 / 16);
                CHECK(cgs0.temperature_mK < 273'150 &&
                      mp_c.estimated_blocks[0].block.drainage_cost == ((cbase_drain0 * 65'536LL) >> 16));
            }
        }

        // 4.31(b) 10.3-R2: Grade-constrained 3D A* (<= 8% = 5243 Q16.16) around hazards + hoist/rails/soughs/brattices/
        // shoring & historical abandonment transitions
        {
            const std::vector<AabbMm> hazards{AabbMm{Vec3Mm{20'000, 13'500, 14'500}, Vec3Mm{24'000, 16'000, 18'500}}};
            const Vec3Mm a_start{16'384, 14'000, 16'384};
            const Vec3Mm a_goal{26'400, 15'440, 16'384}; // +1,440 mm climb -> > 8% if straight, forces switchback
            const auto path = route_mine_haulage_astar(a_start, a_goal, hazards);
            CHECK(path.size() >= 3u && path.front() == a_start && path.back() == a_goal);
            std::int32_t peak_grade = 0;
            for (std::size_t si = 1u; si < path.size(); ++si) {
                const std::int64_t dx = path[si].x - path[si - 1u].x;
                const std::int64_t dz = path[si].z - path[si - 1u].z;
                const std::int64_t h =
                    static_cast<std::int64_t>(isqrt64(static_cast<std::uint64_t>(dx * dx + dz * dz)));
                if (h == 0LL) {
                    CHECK(path[si].y == path[si - 1u].y);
                } else {
                    const std::int32_t g_q16 =
                        static_cast<std::int32_t>((std::llabs(path[si].y - path[si - 1u].y) * 65'536LL) / h);
                    CHECK(g_q16 <= 5'243);
                    peak_grade = std::max(peak_grade, g_q16);
                }
            }
            CHECK(peak_grade > 0);

            bool saw_hoist = false, saw_sough = false, saw_brattice = false, saw_shoring = false, saw_abandoned = false;
            bool saw_nonzero_mine_grade = false;
            for (int c = 0; c < 18; ++c) {
                const WorldPosition cwp = *offset_world_position(
                    WorldPosition{}, Vec3Mm{c * 32'768LL, -(4 + (c % 5)) * 32'768LL, c * 32'768LL});
                const auto mp3 = plan_historical_mine_v3(gctx, ChunkCoord3D{c, -(4 + (c % 5)), c}, cwp,
                                                         static_cast<std::uint8_t>(c % 3), 48'000u);
                int prof = 0;
                for (const auto& eb : mp3.estimated_blocks) {
                    if (eb.block.mined) {
                        ++prof;
                        CHECK(eb.haulage_path_mm.size() >= 2u && eb.haulage_grade_q16 <= 5'243);
                        if (eb.haulage_grade_q16 > 0) saw_nonzero_mine_grade = true;
                    }
                }
                CHECK(mp3.base.has_counterweight_hoist == (prof > 0 && mp3.base.hoist_shaft_stations.size() >= 2u));
                if (mp3.base.has_counterweight_hoist) saw_hoist = true;
                if (mp3.base.has_gravity_sough && !mp3.base.drainage_soughs.empty()) saw_sough = true;
                if (mp3.base.has_ventilation_brattices && !mp3.base.brattice_positions_mm.empty()) saw_brattice = true;
                if (mp3.base.has_oak_shoring) saw_shoring = true;
                if (mp3.base.abandoned && mp3.base.has_abandoned_remains && !mp3.base.abandonment_reason.empty()) {
                    saw_abandoned = true;
                }
            }
            CHECK(saw_hoist && saw_sough && saw_brattice && saw_shoring && saw_abandoned && saw_nonzero_mine_grade);
        }

        // 4.31(c) 10.3-R1 / 10.3-R2 Runtime: DelverMine calls plan_historical_mine_v3, builds mesh, brakes minecart,
        // & reduces standalone CH4 with active ventilation brattices (fixed ChunkCoord3D literals, PR #50)
        {
            runtime::InfiniteWorldStreamer mine_st(seed128_from_u64(43100ull, 7ull), 0u);
            constexpr ChunkCoord3D kMineRailChunk{0, -7, 0};
            const ChunkCoord3D mc = kMineRailChunk;
            const auto mp_rt = mine_st.ensure_plan(mc.x, mc.y, mc.z);
            CHECK(mp_rt != nullptr && mp_rt->archetype == runtime::ChunkArchetype::DelverMine && mp_rt->has_mine_plan &&
                  mp_rt->mine_plan_v3.estimated_blocks.size() == 18u && mp_rt->mine_plan_v3.base.has_minecart_rails &&
                  mp_rt->mine_plan_v3.prospected_count >= 1u);
            if (mp_rt) {
                float px = mp_rt->hub_lx, py = mp_rt->floor_ly + 1.0f, pz = mp_rt->hub_lz;
                mine_st.teleport_to_chunk(mc.x, mc.y, mc.z, px, py, pz, false);
                mine_st.flush_streaming();
                const auto mesh = mine_st.build_chunk_mesh(mc.x, mc.y, mc.z, 0u);
                CHECK(!mesh.vertices.empty() && !mesh.indices.empty());

                Vec3Mm cart_pos{};
                bool found_cart = false;
                for (const auto& e : mine_st.snapshot_entities()) {
                    if (e.active && e.home_chunk == mc && e.kind == runtime::InteractiveKind::Minecart) {
                        cart_pos = e.pos_mm;
                        found_cart = true;
                        break;
                    }
                }
                CHECK(found_cart);
                if (found_cart) {
                    const float cx_l = static_cast<float>(cart_pos.x - mc.x * kChunkExtentMm) * 0.001f;
                    const float cy_l = static_cast<float>(cart_pos.y - mc.y * kChunkExtentMm) * 0.001f;
                    const float cz_l = static_cast<float>(cart_pos.z - mc.z * kChunkExtentMm) * 0.001f;
                    runtime::FpsControllerState pctrl{};
                    const auto r_push =
                        mine_st.try_interact(cx_l, cy_l + 0.9f, cz_l - 0.9f, 0.0f, -0.3f, 0.95f, &pctrl);
                    CHECK(r_push.minecart_pushed);
                    mine_st.step_living_entities(cx_l, cy_l + 0.9f, cz_l, pctrl, 0.2f);
                    Vec3Mm rolled_pos{};
                    for (const auto& e : mine_st.snapshot_entities()) {
                        if (e.active && e.home_chunk == mc && e.kind == runtime::InteractiveKind::Minecart) {
                            rolled_pos = e.pos_mm;
                            break;
                        }
                    }
                    CHECK(rolled_pos.z > cart_pos.z);

                    // Engaging mechanical brake while moving stops & locks minecart
                    const float r_x = static_cast<float>(rolled_pos.x - mc.x * kChunkExtentMm) * 0.001f;
                    const float r_y = static_cast<float>(rolled_pos.y - mc.y * kChunkExtentMm) * 0.001f;
                    const float r_z = static_cast<float>(rolled_pos.z - mc.z * kChunkExtentMm) * 0.001f;
                    const auto r_brake = mine_st.try_interact(r_x, r_y + 0.9f, r_z - 0.9f, 0.0f, -0.3f, 0.95f, &pctrl);
                    CHECK(!r_brake.minecart_pushed);
                    mine_st.step_living_entities(r_x, r_y + 0.9f, r_z, pctrl, 0.25f);
                    for (const auto& e : mine_st.snapshot_entities()) {
                        if (e.active && e.home_chunk == mc && e.kind == runtime::InteractiveKind::Minecart) {
                            CHECK(e.toggled && std::fabs(e.vz) < 1e-4f && e.pos_mm.z == rolled_pos.z);
                            break;
                        }
                    }

                    // Crouching on stationary braked minecart keeps mechanical brake locked
                    pctrl.crouching = true;
                    const auto r_cb = mine_st.try_interact(r_x, r_y + 0.9f, r_z - 0.9f, 0.0f, -0.3f, 0.95f, &pctrl);
                    CHECK(!r_cb.minecart_pushed);
                }
            }

            // Active brattices suppress Zone 1 standalone CH4 & boost ventilation airflow (DeepPhreaticHypogene depth)
            constexpr ChunkCoord3D kMineBratticeChunk{-12, -27, -12};
            const ChunkCoord3D vc = kMineBratticeChunk;
            const auto vb_rt = mine_st.ensure_plan(vc.x, vc.y, vc.z);
            CHECK(vb_rt != nullptr && vb_rt->archetype == runtime::ChunkArchetype::DelverMine && vb_rt->has_mine_plan &&
                  vb_rt->mine_plan_v3.base.has_ventilation_brattices && !vb_rt->mine_plan_v3.base.abandoned);
            if (vb_rt) {
                CHECK(vb_rt->mine_plan_v3.tech_tier == 2u);
                float vx = vb_rt->hub_lx, vy = vb_rt->floor_ly + 1.0f, vz = vb_rt->hub_lz;
                mine_st.teleport_to_chunk(vc.x, vc.y, vc.z, vx, vy, vz, false);
                mine_st.flush_streaming();
                runtime::FpsControllerState env_ctrl{};
                const auto lenv =
                    mine_st.sample_local_environment(vb_rt->hub_lx, vb_rt->floor_ly + 1.4f, vb_rt->hub_lz, env_ctrl);
                CHECK(lenv.gas_zone == 1 && lenv.ch4_pct > 0.5f && lenv.ch4_pct <= (vb_rt->gas_hazard ? 1.4f : 0.7f));
            }
        }
    }

    // 4.32 Phase 4 (v3.2.1): §10.3 / ALG-SETTLEMENT-GROWTH-v3 (ALG-10) Conformance, Terracing, Utility & Runtime
    {
        using namespace generation::constructed;
        const auto wk_s = derive_world_key(seed128_from_u64(0x5E771E30ULL, 0ULL));
        const auto wid_s = derive_stable_id(wk_s, "ISLWE/WORLD", {}, 0u);
        const ChunkCoord3D chk{2, -1, -3};
        const Vec3Mm origin_mm{chk.x * kChunkExtentMm, chk.y * kChunkExtentMm, chk.z * kChunkExtentMm};

        // (a) Exact enum-indexed footprints, 3D terracing, utility-driven selection & exact motif reoccupation
        SettlementGrowthContext ctx{};
        ctx.district_envelope_mm =
            AabbMm{Vec3Mm{origin_mm.x + 4'000LL, origin_mm.y + 8'000LL, origin_mm.z + 4'000LL},
                   Vec3Mm{origin_mm.x + 56'000LL, origin_mm.y + 20'000LL, origin_mm.z + 56'000LL}};
        ctx.walk_nodes_mm = {Vec3Mm{origin_mm.x + 30'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL},
                             Vec3Mm{origin_mm.x + 12'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL},
                             Vec3Mm{origin_mm.x + 48'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL}};
        ctx.river_arcs_mm = {Vec3Mm{origin_mm.x + 10'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL},
                             Vec3Mm{origin_mm.x + 30'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL},
                             Vec3Mm{origin_mm.x + 50'000LL, origin_mm.y + 8'000LL, origin_mm.z + 30'000LL}};
        ctx.enable_terracing = true;

        world::SpatialAnchorChannel a_delver1{}, a_delver2{}, a_deep{}, a_dry{};
        auto c_delver = grow_settlement_epochs(wk_s, wid_s, chk, origin_mm, world::CultureId::Delver, a_delver1, 10u,
                                               true, 4'200, Vec3Mm{65536, 0, 0}, &ctx);
        const auto c_delver_repeat = grow_settlement_epochs(wk_s, wid_s, chk, origin_mm, world::CultureId::Delver,
                                                            a_delver2, 10u, true, 4'200, Vec3Mm{65536, 0, 0}, &ctx);
        const auto c_deep = grow_settlement_epochs(wk_s, wid_s, chk, origin_mm, world::CultureId::Deepfolk, a_deep, 10u,
                                                   true, 4'200, Vec3Mm{65536, 0, 0}, &ctx);
        const auto c_dry = grow_settlement_epochs(wk_s, wid_s, chk, origin_mm, world::CultureId::Wardens, a_dry, 10u,
                                                  false, 0, Vec3Mm{65536, 0, 0}, &ctx);

        CHECK(c_delver.hold_id == c_delver_repeat.hold_id && c_delver.districts.size() == 10u &&
              c_delver_repeat.districts.size() == 10u);
        CHECK(c_delver.epochs_completed == 10u && c_delver.growth_events.size() == 10u);
        CHECK(c_delver.bridson_candidates_generated >= 8u);
        CHECK(c_delver.growth_events[0].action == "founded");
        for (std::size_t i = 1u; i < c_delver.growth_events.size(); ++i) {
            CHECK(c_delver.growth_events[i].action == "expanded");
            CHECK(c_delver.growth_events[i].epoch_index == static_cast<std::uint32_t>(i + 1u));
        }

        // Exact enum-indexed kDistrictSizes check & repeatable catalog ID lookup + 3D terracing check
        static constexpr std::array<std::array<std::int64_t, 3>, 8> kExpectedSizes = {{
            {4'800LL, 4'400LL, 4'400LL}, // ResidentialTerraces
            {5'200LL, 4'800LL, 4'800LL}, // CommonsHall
            {4'600LL, 4'600LL, 4'200LL}, // HydraulicForge
            {4'800LL, 3'600LL, 4'400LL}, // MushroomFarms
            {4'000LL, 4'200LL, 4'000LL}, // CisternWaterworks
            {4'400LL, 4'000LL, 4'400LL}, // MarketQuay
            {3'800LL, 5'200LL, 3'800LL}, // WatchBastion
            {4'200LL, 6'400LL, 4'200LL}, // LiftHeadframe
        }};
        const auto& catalog = builtin_motif_catalog();
        std::vector<std::int64_t> distinct_y;
        std::vector<std::uint32_t> orig_motifs;
        for (std::size_t i = 0; i < c_delver.districts.size(); ++i) {
            const auto& d = c_delver.districts[i];
            CHECK(d.kind == c_delver_repeat.districts[i].kind &&
                  d.bounds.min == c_delver_repeat.districts[i].bounds.min &&
                  d.bounds.max == c_delver_repeat.districts[i].bounds.max);
            const auto& exp_sz = kExpectedSizes[static_cast<std::size_t>(d.kind)];
            CHECK(d.bounds.max.x - d.bounds.min.x == exp_sz[0]);
            CHECK(d.bounds.max.y - d.bounds.min.y == exp_sz[1]);
            CHECK(d.bounds.max.z - d.bounds.min.z == exp_sz[2]);
            CHECK(d.bounds.min.x >= ctx.district_envelope_mm.min.x && d.bounds.max.x <= ctx.district_envelope_mm.max.x);
            CHECK(d.bounds.min.y >= ctx.district_envelope_mm.min.y && d.bounds.max.y <= ctx.district_envelope_mm.max.y);
            CHECK(d.bounds.min.z >= ctx.district_envelope_mm.min.z && d.bounds.max.z <= ctx.district_envelope_mm.max.z);
            for (std::size_t j = i + 1u; j < c_delver.districts.size(); ++j) {
                CHECK(!d.bounds.intersects(c_delver.districts[j].bounds));
            }
            if (std::find(distinct_y.begin(), distinct_y.end(), d.bounds.min.y) == distinct_y.end()) {
                distinct_y.push_back(d.bounds.min.y);
            }
            const MotifDefinition* matched_def = nullptr;
            for (const auto& def : catalog) {
                if (def.id == d.motif.motif_id) {
                    matched_def = &def;
                    break;
                }
            }
            CHECK(matched_def != nullptr);
            if (matched_def != nullptr) {
                CHECK(matched_def->max_global_count == 0u);
            }
            orig_motifs.push_back(d.motif.motif_id);
        }
        CHECK_MSG(distinct_y.size() >= 2u, "4.32(a): expected multi-elevation 3D terraced district placement");

        // Culture- and hydrology-driven utility must pick different district sequences (never fixed round-robin)
        bool culture_differs = false;
        for (std::size_t i = 0; i < 4u; ++i) {
            if (c_delver.districts[i].kind != c_deep.districts[i].kind) {
                culture_differs = true;
                break;
            }
        }
        CHECK_MSG(culture_differs, "4.32(a): utility solver must vary district build order by culture");
        CHECK(c_delver.districts[0].kind != c_dry.districts[0].kind);

        // Exact epoch-count honoring (epochs = 3u -> 3 districts, never clamped up to 8) + non-hard-gated dry growth
        {
            world::SpatialAnchorChannel a_short{};
            const auto c_short = grow_settlement_epochs(wk_s, wid_s, chk, origin_mm, world::CultureId::Delver, a_short,
                                                        3u, true, 4'200, Vec3Mm{65536, 0, 0}, &ctx);
            CHECK(c_short.epochs_completed == 3u && c_short.districts.size() == 3u &&
                  c_short.growth_events.size() == 3u);

            std::array<std::uint32_t, 8> dry_early_counts{};
            bool dry_repeated_early = false;
            for (std::size_t i = 0u; i < 8u && i < c_dry.districts.size(); ++i) {
                const auto kidx = static_cast<std::size_t>(c_dry.districts[i].kind) % 8u;
                if (++dry_early_counts[kidx] >= 2u) dry_repeated_early = true;
            }
            CHECK_MSG(
                dry_repeated_early &&
                    dry_early_counts[static_cast<std::size_t>(CityDistrictKind::CisternWaterworks)] == 0u &&
                    dry_early_counts[static_cast<std::size_t>(CityDistrictKind::MarketQuay)] == 0u,
                "4.32(a): dry settlement must grow organically without hard-gating wet CisternWaterworks/MarketQuay");
        }

        // Canonical ALG-SETTLEMENT-GROWTH-v3 tie-break permutation invariance:
        // (utility_q16 DESC, candidate_id ASC, epoch_idx ASC)
        {
            const std::array<SettlementGrowthCandidate, 4> expected_ord = {{
                SettlementGrowthCandidate{200, 5u, 3u, CityDistrictKind::CommonsHall, AabbMm{}},
                SettlementGrowthCandidate{100, 2u, 4u, CityDistrictKind::WatchBastion, AabbMm{}},
                SettlementGrowthCandidate{100, 4u, 1u, CityDistrictKind::MushroomFarms, AabbMm{}},
                SettlementGrowthCandidate{100, 4u, 6u, CityDistrictKind::ResidentialTerraces, AabbMm{}},
            }};
            auto same_ord = [&](std::vector<SettlementGrowthCandidate> v) {
                sort_settlement_candidates(v);
                CHECK(v.size() == 4u);
                for (std::size_t i = 0u; i < 4u; ++i) {
                    CHECK(v[i].utility_q16 == expected_ord[i].utility_q16 &&
                          v[i].candidate_id == expected_ord[i].candidate_id &&
                          v[i].epoch_idx == expected_ord[i].epoch_idx);
                }
            };
            same_ord({expected_ord[0], expected_ord[1], expected_ord[2], expected_ord[3]});
            same_ord({expected_ord[3], expected_ord[2], expected_ord[1], expected_ord[0]});
            same_ord({expected_ord[2], expected_ord[0], expected_ord[3], expected_ord[1]});
        }

        // Exact motif reoccupation transform & reoccupation event history
        CHECK(reoccupy_settlement_epoch(c_delver, wk_s, world::CultureId::Wardens, 120u));
        CHECK(c_delver.reoccupation_count == 1u);
        CHECK(c_delver.culture == world::CultureId::Wardens);
        CHECK(c_delver.growth_events.size() == 20u);
        for (std::size_t i = 0; i < c_delver.districts.size(); ++i) {
            CHECK(c_delver.districts[i].motif.motif_id == orig_motifs[i]);
            CHECK(c_delver.districts[i].motif.culture == world::CultureId::Wardens);
            CHECK((c_delver.districts[i].motif.applied_transform_mask &
                   static_cast<std::uint32_t>(MotifTransformBit::Reoccupied)) != 0u);
            CHECK(c_delver.growth_events[10u + i].action == "reoccupied");
            CHECK(c_delver.growth_events[10u + i].epoch_index == 120u);
        }

        // (b) run_world_genesis() + sync_chunk_to_world() authoritative wiring into World::A & World::Theta
        const Seed128 gen_seed = seed128_from_u64(0xCAFE4300ULL, 0ULL);
        const auto gen_rules = config::resolve_rule_stack("determinism_reference", gen_seed);
        CHECK(gen_rules.has_value());
        world::World w_gen = world::World::create(gen_seed, *gen_rules);
        simulation::run_world_genesis(w_gen, 120u);

        std::vector<world::SpatialAnchor> v3_anchors;
        for (const auto& anc : w_gen.A.anchors) {
            if (anc.kind == "settlement_v3") v3_anchors.push_back(anc);
        }
        CHECK_MSG(v3_anchors.size() >= 24u,
                  "4.32(b): expected >= 24 settlement_v3 anchors from 3 founding holds, got " +
                      std::to_string(v3_anchors.size()));
        for (std::size_t i = 0; i < v3_anchors.size(); ++i) {
            for (std::size_t j = i + 1u; j < v3_anchors.size(); ++j) {
                CHECK(!v3_anchors[i].bounds.intersects(v3_anchors[j].bounds));
            }
        }
        std::size_t v3_theta_events = 0u;
        std::size_t reocc_theta_events = 0u;
        WorldTime prev_t{std::numeric_limits<std::int64_t>::min()};
        bool theta_monotonic_pre_zero = true;
        for (const auto& ev : w_gen.Theta.events) {
            if (ev.type == world::WorldEventType::SettlementFounded &&
                ev.summary.find(" district ") != std::string::npos) {
                ++v3_theta_events;
                if (ev.timestamp.ticks >= 0 || ev.timestamp.ticks <= prev_t.ticks) {
                    theta_monotonic_pre_zero = false;
                }
                prev_t = ev.timestamp;
            }
            if (ev.type == world::WorldEventType::SettlementFounded &&
                ev.summary.find("district reoccupied") != std::string::npos) {
                ++reocc_theta_events;
            }
        }
        CHECK_MSG(v3_theta_events >= 24u && theta_monotonic_pre_zero && reocc_theta_events >= 1u,
                  "4.32(b): expected >= 24 monotonic SettlementFounded epoch events + >= 1 district reoccupied event");

        // (c) Runtime InfiniteWorldStreamer SubterraneanSettlement (role == 2u) + sync_chunk idempotency (pinned
        // coordinates, PR #51)
        const Seed128 rt_seed = seed128_from_u64(21004ULL, 0ULL);
        runtime::InfiniteWorldStreamer st_city(rt_seed, 0u);
        constexpr ChunkCoord3D kWetRole2Chunk{16, -4, -16};
        constexpr ChunkCoord3D kDryRole2Chunk{12, -4, -12};
        constexpr ChunkCoord3D kReoccRole2Chunk{13, -4, -14};

        {
            const auto sp_rt = st_city.ensure_plan(kWetRole2Chunk.x, kWetRole2Chunk.y, kWetRole2Chunk.z);
            CHECK(sp_rt != nullptr && sp_rt->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
                  sp_rt->settlement_district_role == 2u && sp_rt->has_settlement && sp_rt->has_water &&
                  sp_rt->city_plan_v3.hydraulics.has_sluice_gate &&
                  sp_rt->city_plan_v3.hydraulics.has_undershot_waterwheel &&
                  sp_rt->city_plan_v3.reoccupation_count == 0u);
            CHECK(sp_rt->city_plan_v3.districts.size() == 8u);
            CHECK(sp_rt->city_plan_v3.growth_events.size() == 8u);
            CHECK(sp_rt->city_plan_v3.bridson_candidates_generated >= 8u);

            std::array<bool, 8> seen_rt_kinds{};
            for (std::size_t i = 0; i < sp_rt->city_plan_v3.districts.size(); ++i) {
                const auto& d = sp_rt->city_plan_v3.districts[i];
                seen_rt_kinds[static_cast<std::size_t>(d.kind) % 8u] = true;
                for (std::size_t j = i + 1u; j < sp_rt->city_plan_v3.districts.size(); ++j) {
                    CHECK(!d.bounds.intersects(sp_rt->city_plan_v3.districts[j].bounds));
                }
            }
            for (const bool k_ok : seen_rt_kinds)
                CHECK(k_ok);

            float wlx = sp_rt->hub_lx, wly = sp_rt->floor_ly + 1.6f, wlz = sp_rt->hub_lz;
            st_city.teleport_to_chunk(kWetRole2Chunk.x, kWetRole2Chunk.y, kWetRole2Chunk.z, wlx, wly, wlz, false);
            st_city.flush_streaming();
            bool found_wet_sluice = false;
            for (const auto& e : st_city.snapshot_entities()) {
                if (e.active && e.home_chunk == kWetRole2Chunk && e.kind == runtime::InteractiveKind::SluiceWheel) {
                    found_wet_sluice = true;
                    break;
                }
            }
            CHECK_MSG(found_wet_sluice, "4.32(c): wet role==2 settlement must spawn SluiceWheel capstan");

            const auto city_mesh = st_city.build_chunk_mesh(kWetRole2Chunk.x, kWetRole2Chunk.y, kWetRole2Chunk.z, 0u);
            CHECK(!city_mesh.vertices.empty() && !city_mesh.indices.empty() && city_mesh.indices.size() % 3u == 0u);

            std::vector<render::GpuPresentationVertex> scene_v0, scene_v1;
            std::vector<std::uint32_t> scene_i0, scene_i1;
            render::SceneLightsUbo lights0{}, lights1{};
            st_city.build_render_scene(0.0f, wlx, wly, wlz, 0.0f, 0.0f, 0.0f, 0.0f, scene_v0, scene_i0, lights0);
            st_city.build_render_scene(1.0f, wlx, wly, wlz, 0.0f, 0.0f, 0.0f, 0.0f, scene_v1, scene_i1, lights1);
            CHECK(!scene_v0.empty() && scene_v0.size() == scene_v1.size());
            bool animated_waterwheel_moved = false;
            for (std::size_t vi = 0u; vi < scene_v0.size(); ++vi) {
                if (std::fabs(scene_v0[vi].x - scene_v1[vi].x) > 1e-4f ||
                    std::fabs(scene_v0[vi].y - scene_v1[vi].y) > 1e-4f ||
                    std::fabs(scene_v0[vi].z - scene_v1[vi].z) > 1e-4f) {
                    animated_waterwheel_moved = true;
                    break;
                }
            }
            CHECK_MSG(animated_waterwheel_moved,
                      "4.32(c): wet role==2 dynamic render scene must animate undershot waterwheel across time_s");

            world::World w_sync = world::World::create(rt_seed, *gen_rules);
            st_city.set_attached_world(&w_sync);
            st_city.sync_chunk_to_world(w_sync, kWetRole2Chunk);
            std::size_t count_after_first = 0u;
            for (const auto& anc : w_sync.A.anchors) {
                if (anc.kind == "settlement_v3") ++count_after_first;
            }
            st_city.sync_chunk_to_world(w_sync, kWetRole2Chunk);
            std::size_t count_after_second = 0u;
            for (const auto& anc : w_sync.A.anchors) {
                if (anc.kind == "settlement_v3") ++count_after_second;
            }
            CHECK(count_after_first >= 8u && count_after_second == count_after_first);
        }

        {
            runtime::InfiniteWorldStreamer st_dry(rt_seed, 0u);
            const auto sp_dry = st_dry.ensure_plan(kDryRole2Chunk.x, kDryRole2Chunk.y, kDryRole2Chunk.z);
            CHECK(sp_dry != nullptr && sp_dry->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
                  sp_dry->settlement_district_role == 2u && sp_dry->has_settlement && !sp_dry->has_water &&
                  !sp_dry->city_plan_v3.hydraulics.has_sluice_gate &&
                  !sp_dry->city_plan_v3.hydraulics.has_undershot_waterwheel &&
                  sp_dry->city_plan_v3.districts.size() == 8u);
            for (std::size_t i = 0; i < sp_dry->city_plan_v3.districts.size(); ++i) {
                for (std::size_t j = i + 1u; j < sp_dry->city_plan_v3.districts.size(); ++j) {
                    CHECK(
                        !sp_dry->city_plan_v3.districts[i].bounds.intersects(sp_dry->city_plan_v3.districts[j].bounds));
                }
            }
            float dlx = sp_dry->hub_lx, dly = sp_dry->floor_ly + 1.6f, dlz = sp_dry->hub_lz;
            st_dry.teleport_to_chunk(kDryRole2Chunk.x, kDryRole2Chunk.y, kDryRole2Chunk.z, dlx, dly, dlz, false);
            st_dry.flush_streaming();
            std::size_t dry_sluice_count = 0u;
            for (const auto& e : st_dry.snapshot_entities()) {
                if (e.active && e.home_chunk == kDryRole2Chunk && e.kind == runtime::InteractiveKind::SluiceWheel) {
                    ++dry_sluice_count;
                }
            }
            CHECK_MSG(dry_sluice_count == 0u,
                      "4.32(c): dry role==2 settlement without sluice gate must spawn zero SluiceWheel capstans");
        }

        {
            const auto sp_reocc = st_city.ensure_plan(kReoccRole2Chunk.x, kReoccRole2Chunk.y, kReoccRole2Chunk.z);
            CHECK(sp_reocc != nullptr && sp_reocc->archetype == runtime::ChunkArchetype::SubterraneanSettlement &&
                  sp_reocc->settlement_district_role == 2u && sp_reocc->has_settlement &&
                  sp_reocc->city_plan_v3.reoccupation_count == 1u &&
                  sp_reocc->city_plan_v3.growth_events.size() == 16u);
            for (const auto& d : sp_reocc->city_plan_v3.districts) {
                CHECK((d.motif.applied_transform_mask & static_cast<std::uint32_t>(MotifTransformBit::Reoccupied)) !=
                      0u);
            }
        }
    }

    // 2.1-R3c: PhysicsWorld::move_character, step_rigid_bodies_and_constraints, & step_hydrology
    // must enforce ScopedDeterministicFp at entry and restore caller FP control state on exit.
    {
        const int orig_round = std::fegetround();
#if defined(_M_X64) || defined(__x86_64__)
        const unsigned int orig_mxcsr = _mm_getcsr();
#elif defined(__aarch64__)
        std::uint64_t orig_fpcr = 0;
        __asm__ volatile("mrs %0, fpcr" : "=r"(orig_fpcr));
#endif
        auto poison_fp = [&]() {
            (void)std::fesetround(FE_UPWARD);
#if defined(_M_X64) || defined(__x86_64__)
            _mm_setcsr(_mm_getcsr() | (1u << 15) | (1u << 6));
#elif defined(__aarch64__)
            std::uint64_t cur_fpcr = 0;
            __asm__ volatile("mrs %0, fpcr" : "=r"(cur_fpcr));
            cur_fpcr |= (1ull << 24);
            __asm__ volatile("msr fpcr, %0" ::"r"(cur_fpcr));
#endif
        };
        auto restore_fp = [&]() {
#if defined(_M_X64) || defined(__x86_64__)
            _mm_setcsr(orig_mxcsr);
#elif defined(__aarch64__)
            __asm__ volatile("msr fpcr, %0" ::"r"(orig_fpcr));
#endif
            (void)std::fesetround(orig_round);
        };

        poison_fp();
        CHECK(!is_deterministic_fp_env_active());

        physics::CharacterBody fp_body{};
        fp_body.pos = QuantizedWorldPoint{16'000, 2'000, 16'000};
        physics::MoveInput fp_inp{};
        fp_inp.wish_dir_x_q16 = 65536;
        physics::EnvironmentProbe fp_env{};
        bool move_sdf_called = false;
        bool move_fp_ok = true;
        physics::PhysicsWorld::move_character(
            fp_body, fp_inp, fp_env,
            [&](Vec3Mm p) -> std::int64_t {
                move_sdf_called = true;
                if (!is_deterministic_fp_env_active()) move_fp_ok = false;
                return p.y;
            },
            16);
        CHECK_MSG(move_sdf_called && move_fp_ok, "2.1-R3c: move_character did not enforce ScopedDeterministicFp");
        CHECK(!is_deterministic_fp_env_active() && std::fegetround() == FE_UPWARD);

        std::array<physics::RigidBodyMm, 1> fp_rbs{};
        fp_rbs[0].id = 1u;
        fp_rbs[0].pos_mm = Vec3Mm{0, 500, 0};
        fp_rbs[0].prev_pos_mm = fp_rbs[0].pos_mm;
        std::array<physics::XpbdDistanceConstraintMm, 0> fp_no_c{};
        bool rb_sdf_called = false;
        bool rb_fp_ok = true;
        physics::PhysicsWorld::step_rigid_bodies_and_constraints(
            fp_rbs, fp_no_c,
            [&](Vec3Mm p) -> std::int64_t {
                rb_sdf_called = true;
                if (!is_deterministic_fp_env_active()) rb_fp_ok = false;
                return p.y;
            },
            16);
        CHECK_MSG(rb_sdf_called && rb_fp_ok,
                  "2.1-R3c: step_rigid_bodies_and_constraints did not enforce ScopedDeterministicFp");
        CHECK(!is_deterministic_fp_env_active() && std::fegetround() == FE_UPWARD);

        restore_fp();
        const auto h_rules = config::resolve_rule_stack("default", seed128_from_u64(4201ull, 7ull));
        CHECK(h_rules.has_value());
        world::World w_poison = world::World::create(seed128_from_u64(4201ull, 7ull), *h_rules);
        simulation::run_world_genesis(w_poison, 40u);
        world::World w_clean = world::World::create(seed128_from_u64(4201ull, 7ull), *h_rules);
        simulation::run_world_genesis(w_clean, 40u);
        poison_fp();
        simulation::step_hydrology(w_poison, kEnvStepTicks20Hz, nullptr);
        CHECK(!is_deterministic_fp_env_active() && std::fegetround() == FE_UPWARD);
        restore_fp();
        simulation::step_hydrology(w_clean, kEnvStepTicks20Hz, nullptr);
        CHECK(w_poison.compute_authoritative_hash() == w_clean.compute_authoritative_hash());
    }

    // 4.34 Phase 5B (§8.1 F0-F2): DarcySeepage linearity, snapshot-simultaneous proportional scaling,
    // sealed Boyle's-law siphon equilibrium, Audusse lake-at-rest, HLL dam-break + Manning friction,
    // 1T == 4T cross-chunk spill/drain FluxReceipts, floor-fire steam hiss, and Jolt surge drag.
    {
        const Seed128 s5b = seed128_from_u64(0x5B810001ull, 0x20261219ull);
        const auto r5b = *config::resolve_rule_stack("determinism_reference", s5b);

        // (a) WideInt128 sphere_capacity_mL boundary & cap + cell depth/volume exact round-trip
        CHECK(generation::hydrology::sphere_capacity_mL(0) == 1LL);
        CHECK(generation::hydrology::sphere_capacity_mL(1'000'000LL) == generation::hydrology::kMaxChamberCapacityMl);
        CHECK(generation::hydrology::sphere_capacity_mL(10'000'000LL) == generation::hydrology::kMaxChamberCapacityMl);
        CHECK(simulation::surge_volume_mL_to_h_um(simulation::surge_depth_mm_to_mL(1LL)) == 1'000LL);
        CHECK(simulation::surge_volume_mL_to_h_um(simulation::surge_depth_mm_to_mL(1'500LL)) == 1'500'000LL);

        // (b) DarcySeepage scales linearly with head difference (doubling dH doubles Q)
        {
            auto eval_darcy = [&](std::int64_t b_water) -> std::int64_t {
                world::World wd = world::World::create(s5b, r5b);
                world::HydroChamberNode a{}, b{};
                a.id = StableId{0xD001ull, 1u};
                a.chunk = ChunkCoord3D{0, 0, 0};
                a.ceil_y_mm = 10'000;
                a.capacity_mL = 10'000'000;
                a.water_mL = 8'000'000;
                b.id = StableId{0xD001ull, 2u};
                b.chunk = ChunkCoord3D{1, 0, 0};
                b.ceil_y_mm = 10'000;
                b.capacity_mL = 10'000'000;
                b.water_mL = b_water;
                wd.Hcal.chambers = {a, b};
                wd.Hcal.conduits.push_back(
                    world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::DarcySeepage, 0, 100, 65535, 0, 0, 0});
                simulation::step_hydrology(wd, 120'000);
                return wd.Hcal.conduits[0].last_water_flux_mL;
            };
            const std::int64_t q1 = eval_darcy(6'000'000LL); // dH = 2000 mm -> 200 mL
            const std::int64_t q2 = eval_darcy(4'000'000LL); // dH = 4000 mm -> 400 mL
            CHECK_MSG(q1 == 200LL && q2 == 400LL, "DarcySeepage must scale linearly with head: q1=" +
                                                      std::to_string(q1) + " q2=" + std::to_string(q2));
        }

        // (c) Snapshot-simultaneous proportional outflow scaling + ascending ConnectionId remainder
        {
            world::World wp = world::World::create(s5b, r5b);
            world::HydroChamberNode d{}, r0{}, r1{};
            d.id = StableId{0x5C01ull, 1u};
            d.chunk = ChunkCoord3D{0, 0, 0};
            d.floor_y_mm = 10'000;
            d.ceil_y_mm = 20'000;
            d.capacity_mL = 1'000'000;
            d.water_mL = 1'001; // Odd donor inventory so ascending ConnectionId gets +1 mL remainder
            r0.id = StableId{0x5C01ull, 2u};
            r0.chunk = ChunkCoord3D{1, 0, 0};
            r0.ceil_y_mm = 10'000;
            r0.capacity_mL = 1'000'000;
            r1.id = StableId{0x5C01ull, 3u};
            r1.chunk = ChunkCoord3D{-1, 0, 0};
            r1.ceil_y_mm = 10'000;
            r1.capacity_mL = 1'000'000;
            wp.Hcal.chambers = {d, r0, r1};
            wp.Hcal.conduits.push_back(
                world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::PressurizedPipe, 0, 1000, 65535, 0, 0, 0});
            wp.Hcal.conduits.push_back(
                world::HydroConduitEdge{0, 2, world::HydraulicEdgeModelId::PressurizedPipe, 0, 1000, 65535, 0, 0, 0});
            std::vector<tx::FluxReceipt> rcs;
            simulation::step_hydrology(wp, 120'000, &rcs);
            CHECK_MSG(
                wp.Hcal.chambers[0].water_mL == 0LL && wp.Hcal.chambers[1].water_mL == 501LL &&
                    wp.Hcal.chambers[2].water_mL == 500LL && rcs.size() == 2u &&
                    simulation::total_hydro_water_mL(wp) == 1'001LL,
                "Snapshot-simultaneous proportional scaling failed: d=" + std::to_string(wp.Hcal.chambers[0].water_mL) +
                    " r0=" + std::to_string(wp.Hcal.chambers[1].water_mL) +
                    " r1=" + std::to_string(wp.Hcal.chambers[2].water_mL));
        }

        // (d) Sealed Boyle's-law siphon air-bell halts water rise strictly below capacity with 0 oscillation
        {
            world::World wbell = world::World::create(s5b, r5b);
            world::HydroChamberNode src{}, bell{};
            src.id = StableId{0xBE11ull, 1u};
            src.chunk = ChunkCoord3D{0, 0, 0};
            src.floor_y_mm = 0;
            src.ceil_y_mm = 10'000;
            src.capacity_mL = 100'000'000;
            src.water_mL = 80'000'000;
            src.vented = true;
            bell.id = StableId{0xBE11ull, 2u};
            bell.chunk = ChunkCoord3D{1, 0, 0};
            bell.floor_y_mm = 0;
            bell.ceil_y_mm = 10'000;
            bell.capacity_mL = 10'000'000;
            bell.water_mL = 2'000'000;
            bell.sealed = true;
            bell.vented = false;
            bell.temperature_mK = 286'000;
            bell.gas_umol[1][0] = 340'000'000LL; // ~101.3 kPa at V_gas = 8 m^3
            wbell.Hcal.chambers = {src, bell};
            wbell.Hcal.conduits.push_back(
                world::HydroConduitEdge{0, 1, world::HydraulicEdgeModelId::PressurizedPipe, 0, 5'000, 65535, 0, 0, 0});
            const std::int64_t w0 = simulation::total_hydro_water_mL(wbell);
            for (int i = 0; i < 40; ++i)
                simulation::step_hydrology(wbell, 120'000);
            const std::int64_t w_eq = wbell.Hcal.chambers[1].water_mL;
            const std::int32_t p_eq = wbell.Hcal.chambers[1].pressure_Pa;
            CHECK_MSG(w_eq > 2'000'000LL && w_eq < 8'000'000LL && p_eq > 120'000 &&
                          simulation::total_hydro_water_mL(wbell) == w0,
                      "Sealed air-bell failed to hold pressurized pocket: w_eq=" + std::to_string(w_eq) +
                          " p_eq=" + std::to_string(p_eq));
            // Stability: additional 20 steps at equilibrium must halt with zero oscillation
            bool exact_halt = true;
            for (int i = 0; i < 20; ++i) {
                simulation::step_hydrology(wbell, 120'000);
                if (std::llabs(wbell.Hcal.chambers[1].water_mL - w_eq) > 10'000LL) exact_halt = false;
            }
            CHECK_MSG(exact_halt,
                      "Sealed air-bell oscillated or drifted after reaching equilibrium: w_eq=" + std::to_string(w_eq) +
                          " w_post=" + std::to_string(wbell.Hcal.chambers[1].water_mL));
            // Unseal (vent): water rises further
            wbell.Hcal.chambers[1].vented = true;
            wbell.Hcal.chambers[1].sealed = false;
            for (int i = 0; i < 20; ++i)
                simulation::step_hydrology(wbell, 120'000);
            CHECK_MSG(wbell.Hcal.chambers[1].water_mL > w_eq, "Venting sealed air-bell must allow further flooding");
        }

        // (e) Well-balanced Audusse lake-at-rest over jagged uneven bed + dry bank (0-bit drift!)
        {
            world::World wlake = world::World::create(s5b, r5b);
            auto& sg = simulation::enable_coupled_surge_grid(wlake, ChunkCoord3D{0, 0, 0}, 99u);
            const std::int64_t eta_mm = 2'500LL;
            for (int z = 0; z < 32; ++z) {
                for (int x = 0; x < 32; ++x) {
                    const std::size_t idx = static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x);
                    const std::int32_t bed =
                        (x >= 24) ? 3'200 : (500 + ((x * 3 + z * 5) % 4) * 350); // Uneven bed + dry high bank
                    sg.floor_mm[idx] = bed;
                    const std::int64_t d_mm = std::max<std::int64_t>(0LL, eta_mm - bed);
                    sg.water_mL[idx] = simulation::surge_depth_mm_to_mL(d_mm);
                    sg.hu_mm2_s[idx] = 0LL;
                    sg.hv_mm2_s[idx] = 0LL;
                }
            }
            const auto water_init = sg.water_mL;
            for (int t = 0; t < 20; ++t)
                simulation::step_flash_flood_grids(wlake, 6'000);
            bool exact_rest = true;
            for (std::size_t i = 0u; i < 32u * 32u; ++i) {
                if (sg.water_mL[i] != water_init[i] || sg.hu_mm2_s[i] != 0LL || sg.hv_mm2_s[i] != 0LL) {
                    exact_rest = false;
                    break;
                }
            }
            CHECK_MSG(exact_rest, "Audusse lake-at-rest produced spurious motion over uneven bed + dry bank");
        }

        // (f) HLL dam-break positivity, Manning friction decay, high-head CFL <= 0.45, and 1T == 4T cross-chunk spill
        {
            auto make_dam = [&]() {
                world::World wd = world::World::create(s5b, r5b);
                auto& g0 = simulation::enable_coupled_surge_grid(wd, ChunkCoord3D{0, 0, 0}, 99u);
                auto& g1 = simulation::enable_coupled_surge_grid(wd, ChunkCoord3D{1, 0, 0}, 99u);
                g0.floor_mm.fill(0);
                g1.floor_mm.fill(0);
                for (int z = 0; z < 32; ++z) {
                    for (int x = 16; x < 32; ++x) {
                        g0.water_mL[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] =
                            simulation::surge_depth_mm_to_mL(3'000LL);
                    }
                }
                return wd;
            };
            world::World w1t = make_dam();
            world::World w4t = make_dam();
            const std::int64_t total_mL = simulation::total_hydro_water_mL(w1t);
            JobSystem pool4(4u);
            std::vector<tx::FluxReceipt> rc1, rc4;
            for (int t = 0; t < 10; ++t) {
                simulation::step_flash_flood_grids(w1t, 12'000, nullptr, &rc1);
                simulation::step_flash_flood_grids(w4t, 12'000, &pool4, &rc4);
            }
            bool all_nonneg = true;
            for (const auto& [cc, sg] : w1t.Hcal.surge_grids) {
                (void)cc;
                for (std::int64_t v : sg.water_mL) {
                    if (v < 0) all_nonneg = false;
                }
            }
            CHECK_MSG(all_nonneg && simulation::total_hydro_water_mL(w1t) == total_mL,
                      "HLL dam-break must remain strictly non-negative and conserve exact 1 mL");
            CHECK_MSG((w1t.Hcal.surge_grids.at(ChunkCoord3D{1, 0, 0}).water_mL[16u * 32u + 0u] > 0) && !rc1.empty(),
                      "HLL dam-break must spill across +X chunk boundary and emit F2-SPILL FluxReceipt");
            CHECK_MSG(w1t.compute_authoritative_hash() == w4t.compute_authoritative_hash() && rc1.size() == rc4.size(),
                      "Multi-chunk FlashFloodGrid Audusse/HLL step must be bit-identical across 1T == 4T");

            // Manning bed friction decays free uniform momentum over flat bed
            world::World wfric = world::World::create(s5b, r5b);
            auto& gf = simulation::enable_coupled_surge_grid(wfric, ChunkCoord3D{0, 0, 0}, 99u);
            for (std::size_t i = 0u; i < 32u * 32u; ++i) {
                gf.water_mL[i] = simulation::surge_depth_mm_to_mL(500LL);
                gf.hu_mm2_s[i] = 500LL * 3'000LL; // 3.0 m/s uniform flow
            }
            const std::int64_t q0 = gf.hu_mm2_s[16u * 32u + 16u];
            for (int t = 0; t < 20; ++t)
                simulation::step_flash_flood_grids(wfric, 6'000);
            CHECK_MSG(gf.hu_mm2_s[16u * 32u + 16u] > 0 && gf.hu_mm2_s[16u * 32u + 16u] < q0,
                      "Manning bed friction must damp uniform shallow-water momentum");
        }

        // (g) Floor-fire extinguishment triggers Psi steam_hiss_this_tick + M wetness_u16 == 65535
        {
            world::World wfire = world::World::create(s5b, r5b);
            world::HydroChamberNode ch{};
            ch.chunk = ChunkCoord3D{0, 0, 0};
            ch.capacity_mL = 10'000'000;
            wfire.Hcal.chambers = {ch};
            auto& gf = simulation::enable_coupled_surge_grid(wfire, ChunkCoord3D{0, 0, 0}, 0u);
            gf.water_mL[10u * 32u + 10u] = 200'000LL;
            world::ActiveFire fl{};
            fl.id = StableId{0xF12E0001ull, 1u};
            fl.chamber_index = 0u;
            fl.gas_zone = 0u;
            fl.active = true;
            wfire.Rho.fires.push_back(fl);
            simulation::step_flash_flood_grids(wfire, 6'000);
            const ChunkCoord3D fc{0, 0, 0};
            CHECK_MSG(!wfire.Rho.fires[0].active && wfire.Psi.chunks[fc].steam_hiss_this_tick &&
                          wfire.M.chunks[fc].wetness_u16 == 65535u,
                      "Flooding active floor fire must extinguish it and raise Psi steam_hiss + M wetness");
        }

        // (h) Hydrodynamic drag accelerates submerged Jolt debris shard downstream vs dry control
        {
            auto run_jolt_drag_case = [&](bool wet) -> std::pair<Vec3Mm, Blake3Hash> {
                world::World wj = world::World::create(s5b, r5b);
                if (wet) {
                    auto& gj = simulation::enable_coupled_surge_grid(wj, ChunkCoord3D{0, 0, 0}, 99u);
                    gj.floor_mm.fill(0);
                    const std::size_t idx = 8u * 32u + 8u;
                    gj.water_mL[idx] = simulation::surge_depth_mm_to_mL(1'200LL);
                    gj.hu_mm2_s[idx] = 1'200LL * 5'000LL; // 5.0 m/s +X surge
                }
                physics::JoltDebrisWorld debris;
                debris.add_static_box_mm(StableId{0x10170001ull, 1u},
                                         AabbMm{Vec3Mm{-10'000, -1'000, -10'000}, Vec3Mm{32'768, 0, 32'768}});
                physics::JoltShardDesc sd{};
                sd.object_id = StableId{0x10170002ull, 1u};
                sd.mesh = geometry::manifold_make_box_mm(AabbMm{Vec3Mm{8'200, 100, 8'200}, Vec3Mm{8'700, 600, 8'700}});
                sd.density_kg_m3 = 2'000;
                (void)debris.add_dynamic_shard(sd);
                std::vector<physics::PhysicsSemanticCommit> commits;
                for (int t = 0; t < 10; ++t) {
                    (void)simulation::apply_surge_drag_to_jolt_bodies(wj, debris, 6'000);
                    debris.step(WorldTime{static_cast<std::int64_t>(t + 1) * 6'000LL}, 2u, 6'000, commits);
                }
                const auto snaps = debris.snapshot_shards();
                return {snaps.empty() ? Vec3Mm{} : snaps[0].pos_mm, debris.compute_state_hash()};
            };
            const auto [dry_pos, dry_h] = run_jolt_drag_case(false);
            const auto [wet_pos1, wet_h1] = run_jolt_drag_case(true);
            const auto [wet_pos2, wet_h2] = run_jolt_drag_case(true);
            (void)dry_h;
            CHECK_MSG(wet_pos1.x > dry_pos.x + 20LL && wet_h1 == wet_h2 && wet_pos1 == wet_pos2,
                      "Surge drag must push submerged Jolt shard downstream deterministically: dry_x=" +
                          std::to_string(dry_pos.x) + " wet_x=" + std::to_string(wet_pos1.x));
        }
    }

    // 4.35 Phase 5C (§8.2): Stoichiometric AMD (pH -> 563, O2, mg advection) & 334 kJ/kg Freeze-Thaw Phase Coupling
    {
        const Seed128 s5c = seed128_from_u64(0x5C820001ull, 503ull);
        const auto r5c = *config::resolve_rule_stack("determinism_reference", s5c);

        // (a) Stoichiometric pyrite AMD reaches pH_q8 == 563, consumes O2, emits MassMg+EnergyMilliJ FluxReceipts,
        //     halts on O2 exhaustion, and keeps exact 20x6,000 == 1x120,000 step-size invariance.
        {
            world::World wa = world::World::create(s5c, r5c);
            world::HydroChamberNode ch{};
            ch.id = StableId{0xA4D00001ull, 1u};
            ch.chunk = ChunkCoord3D{0, 0, 0};
            ch.capacity_mL = 1'000'000LL;
            ch.water_mL = 500'000LL;
            ch.pH_q8 = 1894;
            ch.temperature_mK = 286'000;
            ch.exposes_sulfide = true;
            ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] = 500'000LL;
            wa.Hcal.chambers.push_back(ch);

            for (int i = 0; i < 40; ++i) {
                simulation::step_acid_mine_drainage(wa, 120'000);
            }
            CHECK_MSG(wa.Hcal.chambers[0].pH_q8 == 563, "§8.2 pyrite AMD must floor pH_q8 at 563 (pH 2.20), got " +
                                                            std::to_string(wa.Hcal.chambers[0].pH_q8));
            CHECK_MSG(wa.Hcal.chambers[0].dissolved_mass_mg == 40LL * 20LL * 12LL &&
                          wa.Hcal.chambers[0].gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] ==
                              500'000LL - 40LL * 20LL * 15LL &&
                          wa.Hcal.chambers[0].temperature_mK == 286'000 + 800,
                      "§8.2 pyrite AMD stoichiometry mismatch for dissolved_mass_mg / O2 / temperature_mK");
            bool saw_amd_mass_rc = false;
            bool saw_amd_energy_rc = false;
            for (const auto& rc : wa.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::MassMg &&
                    rc.subtype_id == simulation::kMassSubtypeDissolvedAmd && rc.amount > 0LL) {
                    saw_amd_mass_rc = true;
                }
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeAmdExotherm && rc.amount > 0LL) {
                    saw_amd_energy_rc = true;
                }
            }
            CHECK_MSG(saw_amd_mass_rc && saw_amd_energy_rc,
                      "§8.2 AMD must emit MassMg(1) and EnergyMilliJ(1) FluxReceipts");

            // O2-starved chamber executes exactly 2 units (30 umol O2) then halts cleanly
            world::World w_starved = world::World::create(s5c, r5c);
            world::HydroChamberNode chs = ch;
            chs.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] = 30LL;
            w_starved.Hcal.chambers.push_back(chs);
            simulation::step_acid_mine_drainage(w_starved, 120'000);
            const std::int32_t ph_after_1 = w_starved.Hcal.chambers[0].pH_q8;
            const std::int64_t mg_after_1 = w_starved.Hcal.chambers[0].dissolved_mass_mg;
            simulation::step_acid_mine_drainage(w_starved, 120'000);
            CHECK_MSG(w_starved.Hcal.chambers[0].gas_umol[0][static_cast<std::size_t>(world::GasSpecies::O2)] == 0LL &&
                          ph_after_1 == 1890 && mg_after_1 == 24LL && w_starved.Hcal.chambers[0].pH_q8 == ph_after_1 &&
                          w_starved.Hcal.chambers[0].dissolved_mass_mg == mg_after_1,
                      "§8.2 AMD must stop strictly when Zone-0 O2 is exhausted");

            // Exact 20x6,000 == 1x120,000 step-size invariance for pH, temp, O2, dissolved mg, and ochre
            world::World ws = world::World::create(s5c, r5c);
            world::World wl = world::World::create(s5c, r5c);
            ws.Hcal.chambers.push_back(ch);
            wl.Hcal.chambers.push_back(ch);
            for (int k = 0; k < 20; ++k)
                simulation::step_acid_mine_drainage(ws, 6'000);
            simulation::step_acid_mine_drainage(wl, 120'000);
            const ChunkCoord3D c0{0, 0, 0};
            CHECK_MSG(ws.Hcal.chambers[0].pH_q8 == wl.Hcal.chambers[0].pH_q8 &&
                          ws.Hcal.chambers[0].temperature_mK == wl.Hcal.chambers[0].temperature_mK &&
                          ws.Hcal.chambers[0].dissolved_mass_mg == wl.Hcal.chambers[0].dissolved_mass_mg &&
                          ws.Hcal.chambers[0].gas_umol[0][1] == wl.Hcal.chambers[0].gas_umol[0][1] &&
                          ws.M.chunks[c0].yellowboy_ochre_u16 == wl.M.chunks[c0].yellowboy_ochre_u16,
                      "§8.2 AMD failed exact 20x6,000 vs 1x120,000 step-size invariance");
        }

        // (b) Proportional dissolved mg advection across unequal conduits (0 mg drift + MassMg FluxReceipts + pH drop)
        {
            world::World wadv = world::World::create(s5c, r5c);
            world::HydroChamberNode d{};
            d.id = StableId{0xAD700001ull, 1u};
            d.chunk = ChunkCoord3D{0, 0, 0};
            d.floor_y_mm = 10'000LL;
            d.ceil_y_mm = 20'000LL;
            d.capacity_mL = 1'000'000LL;
            d.water_mL = 200'000LL;
            d.dissolved_mass_mg = 100'000LL;
            d.pH_q8 = 563;
            world::HydroChamberNode r1{};
            r1.id = StableId{0xAD700002ull, 1u};
            r1.chunk = ChunkCoord3D{1, 0, 0};
            r1.floor_y_mm = 0LL;
            r1.ceil_y_mm = 10'000LL;
            r1.capacity_mL = 1'000'000LL;
            r1.water_mL = 10'000LL;
            r1.pH_q8 = 1894;
            world::HydroChamberNode r2 = r1;
            r2.id = StableId{0xAD700003ull, 1u};
            r2.chunk = ChunkCoord3D{2, 0, 0};
            wadv.Hcal.chambers = {d, r1, r2};
            wadv.Hcal.conduits.push_back(
                world::HydroConduitEdge{0u, 1u, world::HydraulicEdgeModelId::DarcySeepage, 0LL, 200LL, 65535u, 0LL});
            wadv.Hcal.conduits.push_back(
                world::HydroConduitEdge{0u, 2u, world::HydraulicEdgeModelId::DarcySeepage, 0LL, 600LL, 65535u, 0LL});

            const std::int64_t mg_before = simulation::total_hydro_dissolved_mass_mg(wadv);
            simulation::step_hydrology(wadv, 120'000);
            const std::int64_t f1 = wadv.Hcal.conduits[0].last_water_flux_mL;
            const std::int64_t f2 = wadv.Hcal.conduits[1].last_water_flux_mL;
            const std::int64_t exp_mg1 = (100'000LL * f1) / 200'000LL;
            const std::int64_t exp_mg2 = (100'000LL * f2) / 200'000LL;
            std::int64_t adv_rc_sum = 0LL;
            for (const auto& rc : wadv.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::MassMg &&
                    rc.subtype_id == simulation::kMassSubtypeDissolvedAmd) {
                    adv_rc_sum += rc.amount;
                }
            }
            CHECK_MSG(
                f1 > 0LL && f2 > f1 && wadv.Hcal.chambers[1].dissolved_mass_mg == exp_mg1 &&
                    wadv.Hcal.chambers[2].dissolved_mass_mg == exp_mg2 &&
                    simulation::total_hydro_dissolved_mass_mg(wadv) == mg_before && adv_rc_sum == exp_mg1 + exp_mg2 &&
                    wadv.Hcal.chambers[2].pH_q8 < wadv.Hcal.chambers[1].pH_q8 && wadv.Hcal.chambers[1].pH_q8 < 1894,
                "§8.2 proportional dissolved mg advection/pH mixing failed exact conservation or flux split");
        }

        // (c) 334 kJ/kg (334,000 mJ/mL) freeze-thaw phase coupling + make_hydro_chamber + Stage-8 step_world_tick
        {
            generation::geology::GeologySample cryo_geo{};
            cryo_geo.province.lithology = generation::geology::LithologyClass::CryoGlacialShelf;
            cryo_geo.regime = generation::geology::DepthRegime::EpikarstVadose;
            cryo_geo.temperature_mK = 268'150;
            const auto cryo_ch = generation::hydrology::make_hydro_chamber(
                derive_world_key(s5c), ChunkCoord3D{0, 0, 0}, 0LL, 10'000LL, 5'000LL, 32'768LL, false, cryo_geo);
            const std::int64_t cryo_total_mg = cryo_ch.water_mL * 1'000LL + cryo_ch.ice_mass_mg;
            CHECK_MSG(cryo_ch.ice_mass_mg > 0LL && cryo_ch.freeze_thaw_was_frozen &&
                          cryo_total_mg == (cryo_ch.water_mL + cryo_ch.ice_mass_mg / 1'000LL) * 1'000LL,
                      "§8.2 make_hydro_chamber must initialize conserved ice_mass_mg for CryoGlacialShelf IceCave");

            // Freeze test (exact 1 mL <-> 1,000 mg and 334,000 mJ/mL latent heat)
            world::World wfr = world::World::create(s5c, r5c);
            world::HydroChamberNode chf{};
            chf.id = StableId{0x1CE00001ull, 1u};
            chf.chunk = ChunkCoord3D{0, 0, 0};
            chf.capacity_mL = 1'000'000LL;
            chf.water_mL = 100'000LL;
            chf.ice_mass_mg = 0LL;
            chf.temperature_mK = 265'150; // -8.0 C
            wfr.Hcal.chambers.push_back(chf);
            const std::int64_t mass_f0 = simulation::total_hydro_water_and_ice_mass_mg(wfr);
            simulation::step_freeze_thaw_phase_coupling(wfr, 120'000);
            const std::int64_t dm_fr = 100'000LL - wfr.Hcal.chambers[0].water_mL;
            std::int64_t rc_w_fr = 0LL, rc_i_fr = 0LL, rc_q_fr = 0LL;
            for (const auto& rc : wfr.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::WaterMilliliters) rc_w_fr += rc.amount;
                if (rc.quantity == tx::ConservedQuantity::MassMg && rc.subtype_id == simulation::kMassSubtypeGlacialIce)
                    rc_i_fr += rc.amount;
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeLatentFusion)
                    rc_q_fr += rc.amount;
            }
            CHECK_MSG(dm_fr > 0LL && wfr.Hcal.chambers[0].ice_mass_mg == dm_fr * 1'000LL &&
                          simulation::total_hydro_water_and_ice_mass_mg(wfr) == mass_f0 &&
                          wfr.Hcal.chambers[0].temperature_mK > 265'150 &&
                          wfr.Hcal.chambers[0].temperature_mK <= 273'150 && rc_w_fr == dm_fr &&
                          rc_i_fr == dm_fr * 1'000LL && rc_q_fr == dm_fr * 334'000LL,
                      "§8.2 freezing violated exact 1 mL <-> 1,000 mg or 334,000 mJ/mL latent heat conservation");

            // Thaw test (exact reverse 1,000 mg -> 1 mL and cooling toward 273,150 mK)
            world::World wth = world::World::create(s5c, r5c);
            world::HydroChamberNode cht{};
            cht.id = StableId{0x1CE00002ull, 1u};
            cht.chunk = ChunkCoord3D{0, 0, 0};
            cht.capacity_mL = 1'000'000LL;
            cht.water_mL = 0LL;
            cht.ice_mass_mg = 50'000'000LL;
            cht.temperature_mK = 281'150; // +8.0 C
            cht.freeze_thaw_was_frozen = true;
            wth.Hcal.chambers.push_back(cht);
            const std::int64_t mass_t0 = simulation::total_hydro_water_and_ice_mass_mg(wth);
            simulation::step_freeze_thaw_phase_coupling(wth, 120'000);
            const std::int64_t dm_th = wth.Hcal.chambers[0].water_mL;
            std::int64_t rc_w_th = 0LL, rc_i_th = 0LL, rc_q_th = 0LL;
            for (const auto& rc : wth.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::WaterMilliliters) rc_w_th += rc.amount;
                if (rc.quantity == tx::ConservedQuantity::MassMg && rc.subtype_id == simulation::kMassSubtypeGlacialIce)
                    rc_i_th += rc.amount;
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeLatentFusion)
                    rc_q_th += rc.amount;
            }
            CHECK_MSG(dm_th > 0LL && wth.Hcal.chambers[0].ice_mass_mg == 50'000'000LL - dm_th * 1'000LL &&
                          simulation::total_hydro_water_and_ice_mass_mg(wth) == mass_t0 &&
                          wth.Hcal.chambers[0].temperature_mK < 281'150 &&
                          wth.Hcal.chambers[0].temperature_mK >= 273'150 && rc_w_th == dm_th &&
                          rc_i_th == dm_th * 1'000LL && rc_q_th == dm_th * 334'000LL,
                      "§8.2 thawing violated exact 1,000 mg -> 1 mL or 334,000 mJ/mL latent heat conservation");

            // End-to-end Stage-6 + Stage-8 step_world_tick integration with sub-freezing chamber
            world::World wtick = world::World::create(s5c, r5c);
            simulation::run_world_genesis(wtick, 40u);
            wtick.Hcal.chambers[0].temperature_mK = 265'150;
            wtick.Hcal.chambers[0].water_mL = std::max<std::int64_t>(wtick.Hcal.chambers[0].water_mL, 200'000LL);
            CHECK(wtick.flux_gate
                      .set_balance(simulation::hydro_chamber_flux_owner(wtick, 0u),
                                   tx::ConservedQuantity::WaterMilliliters, 0u, wtick.Hcal.chambers[0].water_mL)
                      .has_value());
            const std::int64_t tick_mass0 = simulation::total_hydro_water_and_ice_mass_mg(wtick);
            simulation::step_world_tick(wtick, 6'000);
            CHECK_MSG(wtick.Hcal.chambers[0].ice_mass_mg > 0LL &&
                          simulation::total_hydro_water_and_ice_mass_mg(wtick) == tick_mass0,
                      "§8.2 step_world_tick must conserve water+ice mass across Stage 6 & Stage 8");
        }

        // (d) Cyclic freeze-thaw degrades Rho joint GSI (-2 per cycle), lowering SF_q16 and clamping at GSI >= 15
        {
            world::World wcyc = world::World::create(s5c, r5c);
            world::HydroChamberNode chc{};
            chc.id = StableId{0x1CE00003ull, 1u};
            chc.chunk = ChunkCoord3D{3, 0, 0};
            chc.capacity_mL = 1'000'000LL;
            chc.water_mL = 100'000LL;
            chc.temperature_mK = 265'150;
            wcyc.Hcal.chambers.push_back(chc);
            world::StructuralSpan sp{};
            sp.id = StableId{0x5A1C0001ull, 1u};
            sp.chunk = ChunkCoord3D{3, 0, 0};
            sp.span_mm = 8'000;
            sp.arch_thickness_mm = 1'200;
            sp.gsi = 60;
            sp.sigma_ci_mpa = 80;
            sp.density_kg_m3 = 2'600;
            sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
            const std::int64_t sf0 = sp.safety_factor_q16;
            wcyc.Rho.spans.push_back(sp);

            for (int cyc = 0; cyc < 3; ++cyc) {
                wcyc.Hcal.chambers[0].temperature_mK = 265'150;
                simulation::step_freeze_thaw_phase_coupling(wcyc, 120'000);
                wcyc.Hcal.chambers[0].temperature_mK = 283'150;
                simulation::step_freeze_thaw_phase_coupling(wcyc, 120'000);
            }
            CHECK_MSG(wcyc.Hcal.chambers[0].freeze_thaw_cycles == 3 && wcyc.Rho.spans[0].gsi == 54 &&
                          wcyc.Rho.spans[0].safety_factor_q16 < sf0,
                      "§8.2 3 freeze-thaw cycles must drop GSI 60->54 and reduce Hoek-Brown SF_q16");

            wcyc.Rho.spans[0].gsi = 16;
            wcyc.Hcal.chambers[0].water_mL = 100'000LL;
            wcyc.Hcal.chambers[0].ice_mass_mg = 0LL;
            CHECK(wcyc.flux_gate
                      .set_balance(wcyc.Hcal.chambers[0].id, tx::ConservedQuantity::WaterMilliliters, 0u, 100'000LL)
                      .has_value());
            CHECK(wcyc.flux_gate
                      .set_balance(wcyc.Hcal.chambers[0].id, tx::ConservedQuantity::MassMg,
                                   simulation::kMassSubtypeGlacialIce, 0LL)
                      .has_value());
            wcyc.Hcal.chambers[0].temperature_mK = 265'150;
            simulation::step_freeze_thaw_phase_coupling(wcyc, 120'000);
            wcyc.Hcal.chambers[0].temperature_mK = 283'150;
            simulation::step_freeze_thaw_phase_coupling(wcyc, 120'000);
            CHECK_MSG(wcyc.Rho.spans[0].gsi == 15, "§8.2 cyclic freeze-thaw must clamp GSI >= 15");
        }
    }

    // 4.36 Phase 5D (§8.1, §9.1, §9.2): 1,000-tick all-faces/corners water conservation, 6-face gas/heat balance,
    //      Psi Helmholtz wind whistle, exact Davy lamp matrix, fire/wall conduction, Gamma_G shockwave & Jolt blast
    {
        const Seed128 s5d = seed128_from_u64(0x5D910001ull, 504ull);
        const auto r5d = *config::resolve_rule_stack("determinism_reference", s5d);

        // (a) 1,000-tick exact water conservation across all 6 faces (+-X, +-Y, +-Z) & all 8 3D corners (1T == 4T)
        {
            auto ch_idx = [](int x, int y, int z) noexcept -> std::uint32_t {
                return static_cast<std::uint32_t>((y + 1) * 9 + (z + 1) * 3 + (x + 1));
            };
            auto make_3x3x3 = [&]() {
                world::World wd = world::World::create(s5d, r5d);
                wd.Hcal.chambers.resize(27u);
                for (int y = -1; y <= 1; ++y) {
                    for (int z = -1; z <= 1; ++z) {
                        for (int x = -1; x <= 1; ++x) {
                            const std::uint32_t ci = ch_idx(x, y, z);
                            auto& ch = wd.Hcal.chambers[ci];
                            ch.id = StableId{0x5D000001ull, static_cast<std::uint64_t>(ci) + 1ull};
                            ch.chunk = ChunkCoord3D{x, y, z};
                            ch.floor_y_mm = static_cast<std::int64_t>(y) * 10'000LL;
                            ch.ceil_y_mm = ch.floor_y_mm + 8'000LL;
                            ch.capacity_mL = 400'000'000LL;
                            ch.water_mL = 0LL;
                            ch.temperature_mK = 286'000;
                            ch.wall_temperature_mK = 286'000;
                            ch.sealed = (x == -1 && y == -1 && z == -1);
                            ch.vented = !ch.sealed;
                            if (ch.sealed) {
                                ch.gas_umol[1][0] = 10'000'000LL;
                            }
                        }
                    }
                }
                // Upper +Y source chamber feeds center (0,0,0) via SluiceGate (+Y -> F2 surge) and DarcySeepage
                wd.Hcal.chambers[ch_idx(0, 1, 0)].water_mL = 200'000'000LL;
                wd.Hcal.chambers[ch_idx(0, 0, 0)].water_mL = 50'000'000LL;
                // Gentle downward drainage gradient across y = -1 so -Y sump distributes to all 3D corners
                for (int cz = -1; cz <= 1; ++cz) {
                    for (int cx = -1; cx <= 1; ++cx) {
                        if (cx == 0 && cz == 0) {
                            wd.Hcal.chambers[ch_idx(cx, -1, cz)].floor_y_mm = -9'500LL;
                        } else if (cx == 0 || cz == 0) {
                            wd.Hcal.chambers[ch_idx(cx, -1, cz)].floor_y_mm = -10'500LL;
                        } else {
                            wd.Hcal.chambers[ch_idx(cx, -1, cz)].floor_y_mm = -11'500LL;
                        }
                    }
                }
                // Gentle outward slope on y = 0 and y = +1 corners too
                for (int sx = -1; sx <= 1; sx += 2) {
                    for (int sz = -1; sz <= 1; sz += 2) {
                        wd.Hcal.chambers[ch_idx(sx, 1, sz)].floor_y_mm = 8'500LL;
                    }
                }

                const std::uint32_t c_up = ch_idx(0, 1, 0);
                const std::uint32_t c_mid = ch_idx(0, 0, 0);
                const std::uint32_t c_dn = ch_idx(0, -1, 0);

                // Couple all 9 horizontal F2 surge grids on y = 0, draining center (31,31) into lower (0,-1,0) (-Y)
                for (int z = -1; z <= 1; ++z) {
                    for (int x = -1; x <= 1; ++x) {
                        const std::uint32_t sump = (x == 0 && z == 0) ? c_dn : ch_idx(x, 0, z);
                        auto& g = simulation::enable_coupled_surge_grid(wd, ChunkCoord3D{x, 0, z}, sump);
                        g.floor_mm.fill(0);
                    }
                }
                // Seed water in center F2 grid near all 4 faces and corners (1.2 m depth -> single CFL substep)
                auto& g0 = wd.Hcal.surge_grids.at(ChunkCoord3D{0, 0, 0});
                const std::int64_t seed_mL = simulation::surge_depth_mm_to_mL(1'200LL);
                for (int z = 0; z < 32; ++z) {
                    for (int x = 0; x < 32; ++x) {
                        if (x <= 1 || x >= 30 || z <= 1 || z >= 30) {
                            g0.water_mL[static_cast<std::size_t>(z) * 32u + static_cast<std::size_t>(x)] = seed_mL;
                        }
                    }
                }

                // Vertical +Y sluice surge into center F2 grid + seepage
                wd.Hcal.conduits.push_back(world::HydroConduitEdge{c_up, c_mid, world::HydraulicEdgeModelId::SluiceGate,
                                                                   0LL, 25'000LL, 65535u, 0LL});
                wd.Hcal.conduits.push_back(world::HydroConduitEdge{
                    c_mid, c_dn, world::HydraulicEdgeModelId::FreeSurfaceWeir, -2'000LL, 12'000LL, 65535u, 0LL});
                // Spread from +Y source and center to upper/mid/lower faces & all 8 3D corners
                const std::array<std::pair<std::uint32_t, std::uint32_t>, 12> face_edges = {{
                    {c_up, ch_idx(1, 1, 0)},
                    {c_up, ch_idx(-1, 1, 0)},
                    {c_up, ch_idx(0, 1, 1)},
                    {c_up, ch_idx(0, 1, -1)},
                    {c_mid, ch_idx(1, 0, 0)},
                    {c_mid, ch_idx(-1, 0, 0)},
                    {c_mid, ch_idx(0, 0, 1)},
                    {c_mid, ch_idx(0, 0, -1)},
                    {c_dn, ch_idx(1, -1, 0)},
                    {c_dn, ch_idx(-1, -1, 0)},
                    {c_dn, ch_idx(0, -1, 1)},
                    {c_dn, ch_idx(0, -1, -1)},
                }};
                for (std::size_t k = 0; k < face_edges.size(); ++k) {
                    const auto m = static_cast<world::HydraulicEdgeModelId>((k % 4u == 0u) ? 4u : (k % 3u));
                    wd.Hcal.conduits.push_back(world::HydroConduitEdge{face_edges[k].first, face_edges[k].second, m,
                                                                       -15'000LL, 30'000LL, 65535u, 0LL});
                }
                for (int sy = -1; sy <= 1; sy += 2) {
                    for (int sx = -1; sx <= 1; sx += 2) {
                        for (int sz = -1; sz <= 1; sz += 2) {
                            wd.Hcal.conduits.push_back(world::HydroConduitEdge{
                                ch_idx(sx, sy, 0), ch_idx(sx, sy, sz), world::HydraulicEdgeModelId::DarcySeepage,
                                -15'000LL, 40'000LL, 65535u, 0LL});
                        }
                    }
                }
                return wd;
            };

            world::World w1t = make_3x3x3();
            world::World w4t = make_3x3x3();
            const std::int64_t init_mL = simulation::total_hydro_water_mL(w1t);
            JobSystem pool4(4u);
            bool all_ok = true;
            for (int tick = 0; tick < 1000; ++tick) {
                std::vector<tx::FluxReceipt> f1, f4;
                simulation::step_hydrology(w1t, 6'000, &f1);
                simulation::step_flash_flood_grids(w1t, 6'000, nullptr, &f1);
                simulation::step_hydrology(w4t, 6'000, &f4);
                simulation::step_flash_flood_grids(w4t, 6'000, &pool4, &f4);
                if (!w1t.flux_gate.commit_batch(f1, w1t.flux_gate.revision(), 0u).has_value() ||
                    !w4t.flux_gate.commit_batch(f4, w4t.flux_gate.revision(), 0u).has_value()) {
                    all_ok = false;
                    break;
                }
                if (simulation::total_hydro_water_mL(w1t) != init_mL) {
                    all_ok = false;
                    break;
                }
            }
            bool all_nonneg = true;
            for (const auto& ch : w1t.Hcal.chambers) {
                if (ch.water_mL < 0LL) all_nonneg = false;
            }
            for (const auto& [cc, sg] : w1t.Hcal.surge_grids) {
                (void)cc;
                for (std::int64_t v : sg.water_mL) {
                    if (v < 0LL) all_nonneg = false;
                }
            }
            auto grid_sum = [](const world::FlashFloodGrid& g) -> std::int64_t {
                std::int64_t s = 0LL;
                for (std::int64_t v : g.water_mL)
                    s += v;
                return s;
            };
            bool all_faces_wet = true;
            std::string dry_report;
            const std::array<ChunkCoord3D, 6> faces = {{ChunkCoord3D{1, 0, 0}, ChunkCoord3D{-1, 0, 0},
                                                        ChunkCoord3D{0, 1, 0}, ChunkCoord3D{0, -1, 0},
                                                        ChunkCoord3D{0, 0, 1}, ChunkCoord3D{0, 0, -1}}};
            for (const auto& f : faces) {
                const bool ch_wet =
                    w1t.Hcal.chambers[ch_idx(static_cast<int>(f.x), static_cast<int>(f.y), static_cast<int>(f.z))]
                        .water_mL > 0LL;
                const bool sg_wet = (f.y == 0) && (grid_sum(w1t.Hcal.surge_grids.at(f)) > 0LL);
                if (!ch_wet && !sg_wet) {
                    all_faces_wet = false;
                    dry_report +=
                        " face(" + std::to_string(f.x) + "," + std::to_string(f.y) + "," + std::to_string(f.z) + ")";
                }
            }
            bool all_h_corners_wet = true;
            for (int sx = -1; sx <= 1; sx += 2) {
                for (int sz = -1; sz <= 1; sz += 2) {
                    if (grid_sum(w1t.Hcal.surge_grids.at(ChunkCoord3D{sx, 0, sz})) <= 0LL) {
                        all_h_corners_wet = false;
                        dry_report += " hcorner(" + std::to_string(sx) + ",0," + std::to_string(sz) + ")";
                    }
                }
            }
            bool all_3d_corners_wet = true;
            for (int sy = -1; sy <= 1; sy += 2) {
                for (int sx = -1; sx <= 1; sx += 2) {
                    for (int sz = -1; sz <= 1; sz += 2) {
                        if (w1t.Hcal.chambers[ch_idx(sx, sy, sz)].water_mL <= 0LL) {
                            all_3d_corners_wet = false;
                            dry_report += " corner(" + std::to_string(sx) + "," + std::to_string(sy) + "," +
                                          std::to_string(sz) + ")";
                        }
                    }
                }
            }
            CHECK_MSG(
                all_ok && all_nonneg && simulation::total_hydro_water_mL(w1t) == init_mL,
                "4.36(a): 1,000-tick 3x3x3 water conservation failed (must be 0 mL drift, non-negative, gate ok)");
            CHECK_MSG(all_faces_wet && all_h_corners_wet && all_3d_corners_wet,
                      "4.36(a): 1,000-tick water must reach all 6 faces, 4 horizontal F2 corners, and 8 3D corners:" +
                          dry_report);
            CHECK_MSG(w1t.compute_authoritative_hash() == w4t.compute_authoritative_hash() &&
                          w1t.flux_gate.committed_receipts() == w4t.flux_gate.committed_receipts(),
                      "4.36(a): 1,000-tick 3x3x3 water simulation must be bit-identical across 1T == 4T");
        }

        // (b) §9.1 6-face cross-chunk SpatialGasGrid + conduit gas moles & thermal energy exact balance (1T == 4T)
        {
            auto make_gas_lattice = [&]() {
                world::World wg = world::World::create(s5d, r5d);
                const std::array<ChunkCoord3D, 7> ccs = {
                    {ChunkCoord3D{0, 0, 0}, ChunkCoord3D{1, 0, 0}, ChunkCoord3D{-1, 0, 0}, ChunkCoord3D{0, 0, 1},
                     ChunkCoord3D{0, 0, -1}, ChunkCoord3D{0, 1, 0}, ChunkCoord3D{0, -1, 0}}};
                for (std::size_t i = 0; i < ccs.size(); ++i) {
                    world::HydroChamberNode ch{};
                    ch.id = StableId{0x5D6A0001ull, static_cast<std::uint64_t>(i) + 1ull};
                    ch.chunk = ccs[i];
                    ch.floor_y_mm = ccs[i].y * 10'000LL;
                    ch.ceil_y_mm = ch.floor_y_mm + 8'000LL;
                    ch.capacity_mL = 5'000'000LL;
                    ch.temperature_mK = (i == 0u) ? 520'000 : 286'000;
                    ch.wall_temperature_mK = 286'000;
                    ch.pressure_Pa = (i == 0u) ? 104'000 : 101'325;
                    ch.gas_umol[1][0] = 780'000LL;
                    ch.gas_umol[1][1] = 209'000LL;
                    if (i == 0u) {
                        ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::CO2)] = 180'000LL;
                        ch.gas_umol[0][static_cast<std::size_t>(world::GasSpecies::Radon_Spores)] = 180'000LL;
                        ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::CH4)] = 180'000LL;
                        ch.gas_umol[2][static_cast<std::size_t>(world::GasSpecies::H2O_vapor)] = 180'000LL;
                    }
                    wg.Hcal.chambers.push_back(ch);
                    auto& gg = simulation::enable_spatial_gas_grid(wg, ccs[i], static_cast<std::uint32_t>(i),
                                                                   (i == 0u) ? 500 : 0, (i == 0u) ? 500 : 0);
                    (void)gg;
                    if (i > 0u) {
                        wg.Hcal.conduits.push_back(world::HydroConduitEdge{0u, static_cast<std::uint32_t>(i),
                                                                           world::HydraulicEdgeModelId::FreeSurfaceWeir,
                                                                           0LL, 0LL, 65535u, 400LL});
                    }
                }
                return wg;
            };
            world::World w1t = make_gas_lattice();
            world::World w4t = make_gas_lattice();
            std::array<std::int64_t, 8> init_gas{};
            for (std::size_t s = 0; s < 8u; ++s) {
                init_gas[s] = simulation::total_world_gas_umol(w1t, static_cast<world::GasSpecies>(s));
            }
            const std::int64_t init_heat = simulation::total_hydro_thermal_energy_mJ(w1t);
            JobSystem pool4(4u);
            bool ok = true;
            for (int t = 0; t < 60; ++t) {
                std::vector<tx::FluxReceipt> f1, f4;
                simulation::step_three_zone_gases_and_wind(w1t, 6'000, nullptr, &f1);
                simulation::step_spatial_gas_grids(w1t, 6'000, nullptr, &f1);
                simulation::step_thermal_conduction(w1t, 6'000, nullptr, &f1);
                simulation::step_three_zone_gases_and_wind(w4t, 6'000, &pool4, &f4);
                simulation::step_spatial_gas_grids(w4t, 6'000, &pool4, &f4);
                simulation::step_thermal_conduction(w4t, 6'000, &pool4, &f4);
                if (!w1t.flux_gate.commit_batch(f1, w1t.flux_gate.revision(), 0u).has_value() ||
                    !w4t.flux_gate.commit_batch(f4, w4t.flux_gate.revision(), 0u).has_value()) {
                    ok = false;
                    break;
                }
            }
            bool gas_exact = true;
            for (std::size_t s = 0; s < 8u; ++s) {
                if (simulation::total_world_gas_umol(w1t, static_cast<world::GasSpecies>(s)) != init_gas[s]) {
                    gas_exact = false;
                }
            }
            const std::int64_t end_heat = simulation::total_hydro_thermal_energy_mJ(w1t);
            auto gg_sp_sum = [](const world::SpatialGasGrid& g, world::GasSpecies sp) -> std::int64_t {
                std::int64_t sum = 0LL;
                const std::size_t si = static_cast<std::size_t>(sp);
                for (const auto& cell : g.gas_umol)
                    sum += cell[si];
                return sum;
            };
            const auto& g_up = w1t.Hcal.gas_grids.at(ChunkCoord3D{0, 1, 0});
            const auto& g_dn = w1t.Hcal.gas_grids.at(ChunkCoord3D{0, -1, 0});
            const auto& g_px = w1t.Hcal.gas_grids.at(ChunkCoord3D{1, 0, 0});
            const auto& g_nx = w1t.Hcal.gas_grids.at(ChunkCoord3D{-1, 0, 0});
            const auto& g_pz = w1t.Hcal.gas_grids.at(ChunkCoord3D{0, 0, 1});
            const auto& g_nz = w1t.Hcal.gas_grids.at(ChunkCoord3D{0, 0, -1});
            const bool saw_up =
                gg_sp_sum(g_up, world::GasSpecies::CH4) > 0LL && gg_sp_sum(g_up, world::GasSpecies::H2O_vapor) > 0LL;
            const bool saw_dn =
                gg_sp_sum(g_dn, world::GasSpecies::CO2) > 0LL && gg_sp_sum(g_dn, world::GasSpecies::Radon_Spores) > 0LL;
            const bool saw_horiz =
                gg_sp_sum(g_px, world::GasSpecies::CH4) > 0LL && gg_sp_sum(g_nx, world::GasSpecies::CH4) > 0LL &&
                gg_sp_sum(g_pz, world::GasSpecies::CH4) > 0LL && gg_sp_sum(g_nz, world::GasSpecies::CH4) > 0LL;
            bool saw_gas_rc = false, saw_heat_rc = false;
            for (const auto& rc : w1t.flux_gate.committed_receipts()) {
                if (rc.quantity == tx::ConservedQuantity::GasMicromoles) saw_gas_rc = true;
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeThermal)
                    saw_heat_rc = true;
            }
            CHECK_MSG(ok && gas_exact && end_heat == init_heat && saw_gas_rc && saw_heat_rc,
                      "4.36(b): 6-face gas moles & thermal energy must conserve exactly with FluxReceipts");
            CHECK_MSG(saw_up && saw_dn && saw_horiz,
                      "4.36(b): gases must cross +Y (CH4/H2O), -Y (CO2/Radon_Spores), and all horizontal faces");
            CHECK_MSG(w1t.compute_authoritative_hash() == w4t.compute_authoritative_hash() &&
                          w1t.flux_gate.committed_receipts() == w4t.flux_gate.committed_receipts(),
                      "4.36(b): 6-face gas & thermal step must be bit-identical across 1T == 4T");
        }

        // (c) §9.1 Psi Helmholtz wind whistle & downwind scent plume advection
        {
            world::World ww = world::World::create(s5d, r5d);
            world::HydroChamberNode surf{};
            surf.id = StableId{0x5D090001ull, 1u};
            surf.chunk = ChunkCoord3D{0, 0, 0};
            surf.floor_y_mm = -120'000LL;
            surf.ceil_y_mm = -100'000LL;
            surf.vented = true;
            surf.sealed = false;
            surf.temperature_mK = 286'000;
            surf.pressure_Pa = 101'325;
            world::HydroChamberNode deep{};
            deep.id = StableId{0x5D090002ull, 2u};
            deep.chunk = ChunkCoord3D{1, 0, 0};
            deep.floor_y_mm = -400'000LL;
            deep.ceil_y_mm = -390'000LL;
            deep.vented = true;
            deep.sealed = false;
            deep.temperature_mK = 340'000;
            deep.pressure_Pa = 102'000;
            ww.Hcal.chambers = {surf, deep};
            ww.Hcal.conduits.push_back(world::HydroConduitEdge{1u, 0u, world::HydraulicEdgeModelId::FreeSurfaceWeir,
                                                               0LL, 0LL, 32'768u, 120LL});
            simulation::inject_chamber_scent(ww, ChunkCoord3D{1, 0, 0}, 50'000);
            for (int t = 0; t < 10; ++t)
                simulation::step_three_zone_gases_and_wind(ww, 6'000);
            const auto& psi0 = ww.Psi.chunks.at(ChunkCoord3D{0, 0, 0});
            CHECK_MSG(psi0.wind_speed_mps >= 1.5f && psi0.wind_whistle_hz >= 60.0f && psi0.wind_whistle_hz <= 1200.0f &&
                          psi0.wind_whistle_gain > 0.0f,
                      "4.36(c): narrow cave throat airflow must excite Psi Helmholtz wind whistle");
            CHECK_MSG(simulation::sample_advected_scent_q16(ww, ChunkCoord3D{0, 0, 0}) > 0,
                      "4.36(c): scent plume must advect strictly downwind");
        }

        // (d) §9.2 Davy safety lamp exact matrix & shielded lamp non-ignition
        {
            using FS = simulation::SafetyLampFlameState;
            auto eval_mix = [](std::int64_t o2_pm, std::int64_t ch4_pm) {
                world::HydroChamberNode ch{};
                ch.gas_umol[1][0] = (1000LL - o2_pm - ch4_pm) * 1000LL;
                ch.gas_umol[1][1] = o2_pm * 1000LL;
                ch.gas_umol[1][3] = ch4_pm * 1000LL;
                return simulation::evaluate_safety_lamp(ch, 1u);
            };
            const auto r_norm = eval_mix(209, 0);
            CHECK(r_norm.flame_state == FS::Normal && r_norm.methane_halo_q16 == 0 && !r_norm.flame_dim_red &&
                  !r_norm.flame_extinguished && !r_norm.gauze_blue_flame && !r_norm.audible_hiss &&
                  !r_norm.explosive_envelope);
            CHECK(eval_mix(165, 0).flame_state == FS::Normal && !eval_mix(165, 0).flame_dim_red);
            CHECK(eval_mix(164, 0).flame_state == FS::DimRed && eval_mix(164, 0).flame_dim_red &&
                  !eval_mix(164, 0).flame_extinguished);
            CHECK(eval_mix(125, 0).flame_state == FS::DimRed && !eval_mix(125, 0).flame_extinguished);
            const auto r_ext = eval_mix(124, 0);
            CHECK(r_ext.flame_state == FS::Extinguished && r_ext.flame_extinguished && r_ext.flame_dim_red &&
                  r_ext.methane_halo_q16 == 0 && !r_ext.gauze_blue_flame && !r_ext.audible_hiss);
            CHECK(eval_mix(200, 9).flame_state == FS::Normal && eval_mix(200, 9).methane_halo_q16 == 0);
            const auto r_10 = eval_mix(200, 10);
            const auto r_25 = eval_mix(200, 25);
            const auto r_49 = eval_mix(200, 49);
            CHECK(r_10.flame_state == FS::CyanHalo && r_10.methane_halo_q16 == 1638);
            CHECK(r_25.flame_state == FS::CyanHalo && r_25.methane_halo_q16 == 26214);
            CHECK(r_49.flame_state == FS::CyanHalo && r_49.methane_halo_q16 == 65536 && !r_49.gauze_blue_flame &&
                  !r_49.explosive_envelope);
            const auto r_50 = eval_mix(200, 50);
            const auto r_150 = eval_mix(200, 150);
            const auto r_180 = eval_mix(200, 180);
            CHECK(r_50.flame_state == FS::GauzeBlueFlameHiss && r_50.gauze_blue_flame && r_50.audible_hiss &&
                  r_50.methane_halo_q16 == 65536 && r_50.explosive_envelope);
            CHECK(r_150.flame_state == FS::GauzeBlueFlameHiss && r_150.explosive_envelope);
            CHECK(r_180.flame_state == FS::GauzeBlueFlameHiss && r_180.gauze_blue_flame && r_180.audible_hiss &&
                  r_180.methane_halo_q16 == 65536 && !r_180.explosive_envelope);
            const auto r_low_o2_lel = eval_mix(120, 80);
            CHECK(r_low_o2_lel.flame_state == FS::Extinguished && !r_low_o2_lel.gauze_blue_flame &&
                  !r_low_o2_lel.audible_hiss && r_low_o2_lel.explosive_envelope);

            // Shielded Davy lamp inside 7.5% CH4 / 19% O2 must NEVER ignite firedamp
            world::World wlamp = world::World::create(s5d, r5d);
            world::HydroChamberNode lc{};
            lc.id = StableId{0xDA710001ull, 1u};
            lc.chunk = ChunkCoord3D{0, 0, 0};
            lc.gas_umol[1] = {735'000LL, 190'000LL, 0LL, 75'000LL, 0LL, 0LL, 0LL, 0LL};
            wlamp.Hcal.chambers.push_back(lc);
            wlamp.Rho.fires.push_back(
                world::ActiveFire{StableId{0xDA710002ull, 2u}, 0u, 1u, 100LL, 900'000, true, true});
            const auto frep = simulation::step_fire_and_deflagration(wlamp, 6'000);
            CHECK_MSG(frep.firedamp_deflagrations == 0u && frep.fires_burned == 1u,
                      "4.36(d): shielded Davy lamp must never trigger firedamp deflagration");
        }

        // (e) §9.2 Stoichiometric fire, rock/ice wall conduction PDE, Gamma_G shockwave & Jolt blast impulse
        {
            world::World wf = world::World::create(s5d, r5d);
            world::HydroChamberNode fc{};
            fc.id = StableId{0xF12E5D01ull, 1u};
            fc.chunk = ChunkCoord3D{0, 0, 0};
            fc.capacity_mL = 1'000'000LL;
            fc.temperature_mK = 286'000;
            fc.wall_temperature_mK = 286'000;
            fc.gas_umol[1] = {780'000LL, 210'000LL, 10'000LL, 0LL, 0LL, 0LL, 0LL, 0LL};
            wf.Hcal.chambers.push_back(fc);
            wf.Rho.fires.push_back(world::ActiveFire{StableId{0xF12E5D02ull, 2u}, 0u, 1u, 500LL, 950'000, false, true});
            const std::int64_t m0 = wf.Hcal.chambers[0].gas_umol[1][1] + wf.Hcal.chambers[0].gas_umol[1][2] +
                                    wf.Hcal.chambers[0].gas_umol[1][4] + wf.Hcal.chambers[0].gas_umol[1][6];
            const std::int64_t e0 = simulation::total_hydro_thermal_energy_mJ(wf);
            std::vector<tx::FluxReceipt> ff;
            (void)simulation::step_fire_and_deflagration(wf, 6'000, &ff);
            CHECK(wf.flux_gate.commit_batch(ff, wf.flux_gate.revision(), 0u).has_value());
            const std::int64_t m1 = wf.Hcal.chambers[0].gas_umol[1][1] + wf.Hcal.chambers[0].gas_umol[1][2] +
                                    wf.Hcal.chambers[0].gas_umol[1][4] + wf.Hcal.chambers[0].gas_umol[1][6];
            std::int64_t fire_q = 0LL;
            for (const auto& rc : ff) {
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeThermal) {
                    fire_q += rc.amount;
                }
            }
            CHECK_MSG(m1 == m0 && simulation::total_hydro_thermal_energy_mJ(wf) - e0 == fire_q && fire_q > 0LL,
                      "4.36(e): standard fire must keep exact 0-umol and 0-mJ energy balance");

            // Rock wall conduction cools hot air and warms wall with 0 mJ drift
            const std::int64_t e_pre_cond = simulation::total_hydro_thermal_energy_mJ(wf);
            const std::int32_t t_gas_pre = wf.Hcal.chambers[0].temperature_mK;
            for (int c = 0; c < 40; ++c)
                simulation::step_thermal_conduction(wf, 120'000);
            CHECK_MSG(simulation::total_hydro_thermal_energy_mJ(wf) == e_pre_cond &&
                          wf.Hcal.chambers[0].temperature_mK < t_gas_pre &&
                          wf.Hcal.chambers[0].wall_temperature_mK > 286'000,
                      "4.36(e): wall conduction must transfer heat from hot air to rock wall with 0 mJ drift");

            // Fire heating an IceCave chamber above 273,150 mK melts ice cleanly
            world::World wi = world::World::create(s5d, r5d);
            world::HydroChamberNode ic{};
            ic.id = StableId{0x1CE5D001ull, 1u};
            ic.chunk = ChunkCoord3D{0, 0, 0};
            ic.capacity_mL = 10'000'000LL;
            ic.water_mL = 0LL;
            ic.ice_mass_mg = 50'000'000LL;
            ic.temperature_mK = 272'500;
            ic.wall_temperature_mK = 272'500;
            ic.gas_umol[1] = {7'800'000LL, 2'100'000LL, 100'000LL, 0LL, 0LL, 0LL, 0LL, 0LL};
            wi.Hcal.chambers.push_back(ic);
            wi.Rho.fires.push_back(
                world::ActiveFire{StableId{0x1CE5D002ull, 2u}, 0u, 1u, 1000LL, 950'000, false, true});
            const std::int64_t ice_tot0 = simulation::total_hydro_water_and_ice_mass_mg(wi);
            for (int k = 0; k < 20; ++k)
                (void)simulation::step_fire_and_deflagration(wi, 6'000);
            simulation::step_freeze_thaw_phase_coupling(wi, 120'000);
            CHECK_MSG(wi.Hcal.chambers[0].water_mL > 0LL &&
                          simulation::total_hydro_water_and_ice_mass_mg(wi) == ice_tot0,
                      "4.36(e): fire heating IceCave above 273,150 mK must melt ice conserving exact mass");

            // Firedamp deflagration: CH4 + 2 O2 -> CO2 + 2 H2O_vapor, Gamma_G multi-hop shockwave & Jolt blast impulse
            auto make_blast = [&]() {
                world::World wb = world::World::create(s5d, r5d);
                world::HydroChamberNode bc{};
                bc.id = StableId{0xB1A57001ull, 1u};
                bc.chunk = ChunkCoord3D{0, 0, 0};
                bc.capacity_mL = 1'000'000LL;
                bc.temperature_mK = 286'000;
                bc.wall_temperature_mK = 286'000;
                bc.gas_umol[1] = {735'000LL, 190'000LL, 0LL, 75'000LL, 0LL, 0LL, 0LL, 0LL};
                wb.Hcal.chambers.push_back(bc);
                wb.Rho.fires.push_back(
                    world::ActiveFire{StableId{0xB1A57002ull, 2u}, 0u, 1u, 500LL, 950'000, false, true});
                wb.Gamma.nodes = {
                    world::TopologyNode{StableId{1, 1}, ChunkCoord3D{0, 0, 0}, Vec3Mm{}, 2400, 0u},
                    world::TopologyNode{StableId{1, 2}, ChunkCoord3D{1, 0, 0}, Vec3Mm{}, 2400, 0u},
                    world::TopologyNode{StableId{1, 3}, ChunkCoord3D{2, 0, 0}, Vec3Mm{}, 2400, 0u},
                    world::TopologyNode{StableId{1, 4}, ChunkCoord3D{-1, 0, 0}, Vec3Mm{}, 2400, 0u},
                };
                wb.Gamma.edges = {
                    world::TopologyEdge{0u, 1u, 32'000, 2400, 2400, 1u, false, false, true}, // open hop 1
                    world::TopologyEdge{1u, 2u, 32'000, 2400, 2400, 1u, false, false, true}, // open hop 2
                    world::TopologyEdge{0u, 3u, 32'000, 2400, 2400, 1u, false, true, false}, // CLOSED door blocks blast
                };
                return wb;
            };
            world::World wb = make_blast();
            const std::int64_t be0 = simulation::total_hydro_thermal_energy_mJ(wb);
            std::vector<tx::FluxReceipt> bflux;
            const auto brep = simulation::step_fire_and_deflagration(wb, 6'000, &bflux);
            CHECK(wb.flux_gate.commit_batch(bflux, wb.flux_gate.revision(), 0u).has_value());
            std::int64_t blast_q = 0LL;
            for (const auto& rc : bflux) {
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeThermal) {
                    blast_q += rc.amount;
                }
            }
            const auto& g1 = wb.Hcal.chambers[0].gas_umol[1];
            CHECK_MSG(brep.firedamp_deflagrations == 1u && g1[3] == 0LL && g1[1] == 40'000LL && g1[2] == 75'000LL &&
                          g1[6] == 150'000LL && simulation::total_hydro_thermal_energy_mJ(wb) - be0 == blast_q,
                      "4.36(e): deflagration must satisfy exact CH4 + 2 O2 -> CO2 + 2 H2O_vapor & energy balance");
            CHECK_MSG(wb.Psi.chunks.at(ChunkCoord3D{1, 0, 0}).blast_shockwave_this_tick &&
                          wb.Psi.chunks.at(ChunkCoord3D{1, 0, 0}).blast_overpressure_Pa == 120'000 &&
                          wb.Psi.chunks.at(ChunkCoord3D{2, 0, 0}).blast_shockwave_this_tick &&
                          wb.Psi.chunks.at(ChunkCoord3D{2, 0, 0}).blast_overpressure_Pa == 60'000 &&
                          wb.Psi.chunks.count(ChunkCoord3D{-1, 0, 0}) == 0u,
                      "4.36(e): Gamma_G shockwave must propagate 120kPa->60kPa and stop at closed door");

            // Jolt blast impulse moves shard deterministically vs dry/no-blast control
            auto run_blast_jolt = [&](bool apply_blast) -> std::pair<Vec3Mm, Blake3Hash> {
                physics::JoltDebrisWorld jw;
                jw.add_static_box_mm(StableId{0x5D100001ull, 1u},
                                     AabbMm{Vec3Mm{-10'000, -1'000, -10'000}, Vec3Mm{40'000, 0, 40'000}});
                physics::JoltShardDesc sd{};
                sd.object_id = StableId{0x5D100002ull, 2u};
                sd.mesh = geometry::manifold_make_box_mm(
                    AabbMm{Vec3Mm{18'000, 2'100, 16'200}, Vec3Mm{18'300, 2'400, 16'500}});
                sd.density_kg_m3 = 2'200;
                (void)jw.add_dynamic_shard(sd);
                if (apply_blast) {
                    CHECK(simulation::apply_firedamp_blasts_to_jolt_bodies(brep, jw) == 1u);
                }
                std::vector<physics::PhysicsSemanticCommit> commits;
                for (int t = 0; t < 10; ++t)
                    jw.step(WorldTime{static_cast<std::int64_t>(t + 1) * 6'000LL}, 2u, 6'000, commits);
                const auto snaps = jw.snapshot_shards();
                return {snaps.empty() ? Vec3Mm{} : snaps[0].pos_mm, jw.compute_state_hash()};
            };
            const auto [p_dry, h_dry] = run_blast_jolt(false);
            const auto [p_b1, h_b1] = run_blast_jolt(true);
            const auto [p_b2, h_b2] = run_blast_jolt(true);
            (void)h_dry;
            CHECK_MSG(p_b1.x > p_dry.x + 50LL && h_b1 == h_b2 && p_b1 == p_b2,
                      "4.36(e): Jolt blast impulse must displace shard radially and deterministically");
        }
    }

    // 4.37 Phase 5E (§9.3, §9.3.1, §9.3.2): Exact analytical Hoek-Brown SF_q16, pore-water GSI degradation,
    // deep-crustal rockburst boundaries, Manifold+Jolt Voronoi fracture-to-talus, volume-conserved Dcal bake,
    // PhysicsSemanticCommit application, single-epoch cache invalidation & 1T == 4T determinism
    {
        const Seed128 s5e = seed128_from_u64(0x5E000001ull, 0x5E000002ull);
        const auto r5e = *config::resolve_rule_stack("determinism_reference", s5e);

        // (a) Exact analytical Hoek-Brown SF_q16, clamping, timber shoring (+0.60) & pore-water GSI degradation
        {
            world::StructuralSpan sp{};
            sp.rock_unit_id = 1u;
            sp.gsi = 72;
            sp.sigma_ci_mpa = 80;
            sp.density_kg_m3 = 2'600;
            sp.span_mm = 8'000;
            sp.arch_thickness_mm = 1'500;
            const std::int64_t sf_72 = simulation::structure::compute_hoek_brown_sf_q16(sp);
            CHECK_MSG(sf_72 == 123'649LL, "4.37(a): exact Hoek-Brown SF_q16 mismatch for gsi=72, ci=80, rho=2600, "
                                          "L=8000, t=1500 (got " +
                                              std::to_string(sf_72) + ")");

            world::StructuralSpan sp_col = sp;
            sp_col.gsi = 44;
            const std::int64_t sf_44 = simulation::structure::compute_hoek_brown_sf_q16(sp_col);
            CHECK_MSG(sf_44 == 45'487LL && sf_44 < 65'536LL,
                      "4.37(a): exact Hoek-Brown SF_q16 mismatch for gsi=44 (got " + std::to_string(sf_44) + ")");

            // Clamping bounds (GSI [15, 90], L_eff >= 500 mm, t_arch >= 250 mm)
            world::StructuralSpan sp_hi = sp, sp_hi_c = sp;
            sp_hi.gsi = 90;
            sp_hi_c.gsi = 100;
            CHECK(simulation::structure::compute_hoek_brown_sf_q16(sp_hi) ==
                  simulation::structure::compute_hoek_brown_sf_q16(sp_hi_c));
            world::StructuralSpan sp_lo = sp, sp_lo_c = sp;
            sp_lo.gsi = 15;
            sp_lo_c.gsi = 5;
            CHECK(simulation::structure::compute_hoek_brown_sf_q16(sp_lo) ==
                  simulation::structure::compute_hoek_brown_sf_q16(sp_lo_c));
            world::StructuralSpan sp_l1 = sp, sp_l2 = sp;
            sp_l1.span_mm = 500;
            sp_l2.span_mm = 100;
            CHECK(simulation::structure::compute_hoek_brown_sf_q16(sp_l1) ==
                  simulation::structure::compute_hoek_brown_sf_q16(sp_l2));
            world::StructuralSpan sp_t1 = sp, sp_t2 = sp;
            sp_t1.arch_thickness_mm = 250;
            sp_t2.arch_thickness_mm = 50;
            CHECK(simulation::structure::compute_hoek_brown_sf_q16(sp_t1) ==
                  simulation::structure::compute_hoek_brown_sf_q16(sp_t2));

            // Timber shoring adds >= +0.60 SF (+39,322 Q16.16) and re-arms precursor_pop_emitted above SF 1.25
            world::World wsh = world::World::create(s5e, r5e);
            world::StructuralSpan marginal = sp;
            marginal.id = StableId{0x5E010001ull, 1u};
            marginal.chunk = ChunkCoord3D{0, 0, 0};
            marginal.center_mm = Vec3Mm{16'384, 16'000, 16'384};
            marginal.gsi = 55;
            marginal.sigma_ci_mpa = 55;
            marginal.span_mm = 12'000;
            marginal.arch_thickness_mm = 3'900;
            marginal.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(marginal);
            CHECK(marginal.safety_factor_q16 >= 65'536LL && marginal.safety_factor_q16 < 81'920LL);
            wsh.Rho.spans.push_back(marginal);
            const auto rep_pre = simulation::structure::step_rock_mechanics(wsh);
            CHECK(rep_pre.precursor_pops == 1u && wsh.Rho.spans[0].precursor_pop_emitted);
            const std::int64_t sf_before_shore = wsh.Rho.spans[0].safety_factor_q16;
            simulation::RecordedCommand shcmd{};
            shcmd.command_type = "shore";
            shcmd.chunk = ChunkCoord3D{0, 0, 0};
            shcmd.arg0 = 1'200LL;
            simulation::apply_recorded_command(wsh, shcmd);
            CHECK_MSG(wsh.Rho.spans[0].safety_factor_q16 >= sf_before_shore + 39'322LL,
                      "4.37(a): timber shoring must add >= +0.60 SF");
            (void)simulation::structure::step_rock_mechanics(wsh);
            CHECK_MSG(!wsh.Rho.spans[0].precursor_pop_emitted,
                      "4.37(a): shoring above SF 1.25 must re-arm precursor_pop_emitted");

            // Pore-water saturation degrades GSI -= 6 once per cycle with [75%, 85%) hysteresis
            world::World wsat = world::World::create(s5e, r5e);
            world::HydroChamberNode ch{};
            ch.id = StableId{0x5E020001ull, 1u};
            ch.chunk = ChunkCoord3D{2, 0, 0};
            ch.capacity_mL = 1'000'000LL;
            ch.water_mL = 900'000LL; // 90% >= 85%
            wsat.Hcal.chambers.push_back(ch);
            world::StructuralSpan sat_sp = sp;
            sat_sp.id = StableId{0x5E020002ull, 2u};
            sat_sp.chunk = ChunkCoord3D{2, 0, 0};
            sat_sp.center_mm = Vec3Mm{81'920, 16'000, 16'384};
            sat_sp.gsi = 72;
            wsat.Rho.spans.push_back(sat_sp);
            const auto rep_sat1 = simulation::structure::step_rock_mechanics(wsat);
            CHECK_MSG(rep_sat1.pore_water_degraded_spans == 1u && wsat.Rho.spans[0].pore_water_saturated &&
                          wsat.Rho.spans[0].gsi == 66 && wsat.Rho.spans[0].safety_factor_q16 < sf_72,
                      "4.37(a): >=85% pore-water saturation must degrade GSI by 6 and lower SF_q16");
            const auto rep_sat2 = simulation::structure::step_rock_mechanics(wsat);
            CHECK(rep_sat2.pore_water_degraded_spans == 0u && wsat.Rho.spans[0].gsi == 66);
            wsat.Hcal.chambers[0].water_mL = 800'000LL; // 80% hysteresis band
            (void)simulation::structure::step_rock_mechanics(wsat);
            CHECK(wsat.Rho.spans[0].pore_water_saturated);
            wsat.Hcal.chambers[0].water_mL = 700'000LL; // 70% < 75% drains & re-arms
            (void)simulation::structure::step_rock_mechanics(wsat);
            CHECK(!wsat.Rho.spans[0].pore_water_saturated);
            wsat.Hcal.chambers[0].water_mL = 900'000LL;
            const auto rep_sat3 = simulation::structure::step_rock_mechanics(wsat);
            CHECK(rep_sat3.pore_water_degraded_spans == 1u && wsat.Rho.spans[0].gsi == 60);
        }

        // (b) Exact analytical deep-crustal rockburst boundaries & Voronoi rockburst execution
        {
            world::StructuralSpan rb{};
            rb.rock_unit_id = 1u; // Granite
            rb.density_kg_m3 = 2'700;
            rb.sigma_ci_mpa = 150;
            rb.shoring_support_mm = 0;
            rb.depth_m = 2'500;
            CHECK(!simulation::structure::check_deep_rockburst_risk(rb));
            rb.depth_m = 2'501;
            CHECK(simulation::structure::check_deep_rockburst_risk(rb));

            rb.sigma_ci_mpa = 400;
            rb.depth_m = 2'831;
            CHECK(!simulation::structure::check_deep_rockburst_risk(rb));
            rb.depth_m = 2'832;
            CHECK(simulation::structure::check_deep_rockburst_risk(rb));

            for (std::uint8_t uid = 1u; uid <= 12u; ++uid) {
                world::StructuralSpan rbu = rb;
                rbu.rock_unit_id = uid;
                const bool expect_brittle = (uid == 1u || uid == 7u || uid == 12u);
                CHECK_MSG(simulation::structure::check_deep_rockburst_risk(rbu) == expect_brittle,
                          "4.37(b): rockburst lithology filter mismatch for rock_unit_id=" + std::to_string(uid));
            }

            rb.shoring_support_mm = 1'499;
            CHECK(simulation::structure::check_deep_rockburst_risk(rb));
            rb.shoring_support_mm = 1'500;
            CHECK(!simulation::structure::check_deep_rockburst_risk(rb));

            world::World wrb = world::World::create(s5e, r5e);
            rb.id = StableId{0x5E030001ull, 1u};
            rb.chunk = ChunkCoord3D{0, -90, 0};
            rb.center_mm = Vec3Mm{16'384, -2'933'120, 16'384};
            rb.gsi = 85;
            rb.span_mm = 5'000;
            rb.arch_thickness_mm = 3'000;
            rb.shoring_support_mm = 0;
            wrb.Rho.spans.push_back(rb);
            const auto rep_rb = simulation::structure::step_rock_mechanics(wrb);
            CHECK_MSG(rep_rb.rockbursts == 1u && rep_rb.voronoi_shards_generated >= 2u &&
                          rep_rb.voronoi_shards_generated <= 24u && rep_rb.semantic_commits_applied >= 1u &&
                          wrb.Dcal.sdf_edits[rb.chunk].size() == 2u && wrb.Psi.chunks[rb.chunk].rockburst_this_tick,
                      "4.37(b): rockburst must generate <=24 Voronoi shards & emit paired Carve+Talus edits");
        }

        // (c) End-to-end Manifold Voronoi fracture -> Jolt fall -> PhysicsSemanticCommit -> volume-conserved Dcal
        //     talus bake, voxelized SparseChunkVolume check, single-epoch cache invalidation & 1T == 4T
        {
            const WorldKey wk_5e = derive_world_key(s5e);
            simulation::structure::ActiveFractureEvent ev{};
            ev.span_id = StableId{0x5E040001ull, 1u};
            ev.chunk = ChunkCoord3D{0, 0, 0};
            ev.detached_slab_mm = AabbMm{Vec3Mm{15'384, 14'500, 15'384}, Vec3Mm{17'384, 15'400, 17'384}};
            ev.floor_target_mm = Vec3Mm{16'384, 10'000, 16'384};
            ev.density_kg_m3 = 2'600;
            ev.requested_shards = 32u; // Must clamp strictly to <= 24

            const auto sim1 = simulation::structure::run_voronoi_collapse_to_talus(wk_5e, ev, WorldTime{6'000LL}, 2u);
            const auto sim2 = simulation::structure::run_voronoi_collapse_to_talus(wk_5e, ev, WorldTime{6'000LL}, 2u);
            CHECK_MSG(sim1.fracture.all_watertight && sim1.fracture.shards.size() >= 2u &&
                          sim1.fracture.shards.size() <= 24u,
                      "4.37(c): Manifold Voronoi fracture must clamp to <=24 watertight shards");
            CHECK_MSG(std::llabs(sim1.fracture.shard_volume_sum_mm3 - sim1.fracture.source_volume_mm3) <= 24LL,
                      "4.37(c): Voronoi shard volume sum must match source slab volume");
            CHECK_MSG(sim1.settled_and_baked && sim1.final_jolt_state_hash == sim2.final_jolt_state_hash &&
                          sim1.talus_radius_mm == sim2.talus_radius_mm &&
                          sim1.semantic_commits.size() == sim2.semantic_commits.size(),
                      "4.37(c): Voronoi Jolt collapse-to-talus must settle and be bit-identical across runs");
            const std::int64_t v_dome = simulation::structure::dome_volume_mm3(sim1.talus_radius_mm);
            const std::int64_t v_src = sim1.fracture.source_volume_mm3;
            CHECK_MSG(std::llabs(v_dome - v_src) * 1'000LL <= v_src * 5LL,
                      "4.37(c): baked talus dome volume must conserve slab volume within 0.5% (§9.3.2)");

            // Voxelized SparseChunkVolume volume conservation check (flat floor at y = 10,000 mm)
            geometry::SparseChunkVolume vol;
            const auto flat_floor = [](Vec3Mm p) noexcept -> std::int64_t { return p.y - 10'000LL; };
            geometry::SdfEditDelta talus_ed{};
            talus_ed.kind = geometry::SdfEditKind::DepositTalus;
            talus_ed.local_center_mm = Vec3Mm{16'384, 10'000, 16'384};
            talus_ed.radius_mm = sim1.talus_radius_mm;
            vol.apply_edit(talus_ed, flat_floor);
            std::int64_t added_voxels = 0;
            const std::int64_t r_bound = static_cast<std::int64_t>(sim1.talus_radius_mm) + 256LL;
            for (std::int64_t z = 16'384 - r_bound; z <= 16'384 + r_bound; z += 128LL) {
                for (std::int64_t y = 10'000; y <= 10'000 + r_bound; y += 128LL) {
                    for (std::int64_t x = 16'384 - r_bound; x <= 16'384 + r_bound; x += 128LL) {
                        const Vec3Mm vp{x + 64LL, y + 64LL, z + 64LL};
                        if (flat_floor(vp) > 0LL && vol.sample_mm(vp, flat_floor(vp)) <= 0LL) {
                            ++added_voxels;
                        }
                    }
                }
            }
            const std::int64_t vox_vol_mm3 = added_voxels * (128LL * 128LL * 128LL);
            CHECK_MSG(std::llabs(vox_vol_mm3 - v_src) * 100LL <= v_src * 8LL,
                      "4.37(c): voxelized SparseChunkVolume talus must conserve slab volume within 8% (§9.3.2)");

            // Verify derived 5h/(4R) bound across fixed radii [1,000, 3,000] mm, all 128 floor heights,
            // and both horizontal voxel alignments (voxel corner and voxel center).
            auto measure_vox_dome = [](std::int64_t r_mm, std::int64_t cx_mm, std::int64_t cz_mm,
                                       std::int64_t y0_mm) -> std::int64_t {
                geometry::SparseChunkVolume dv;
                const auto fl = [y0_mm](Vec3Mm p) noexcept -> std::int64_t { return p.y - y0_mm; };
                geometry::SdfEditDelta ed{};
                ed.kind = geometry::SdfEditKind::DepositTalus;
                ed.local_center_mm = Vec3Mm{cx_mm, y0_mm, cz_mm};
                ed.radius_mm = static_cast<std::int32_t>(r_mm);
                dv.apply_edit(ed, fl);
                std::int64_t count = 0;
                const std::int64_t rb = r_mm + 256LL;
                const std::int64_t ix0 = floor_div(cx_mm - rb, 128LL);
                const std::int64_t ix1 = floor_div(cx_mm + rb, 128LL);
                const std::int64_t iy0 = floor_div(y0_mm - 128LL, 128LL);
                const std::int64_t iy1 = floor_div(y0_mm + rb, 128LL);
                const std::int64_t iz0 = floor_div(cz_mm - rb, 128LL);
                const std::int64_t iz1 = floor_div(cz_mm + rb, 128LL);
                for (std::int64_t iz = iz0; iz <= iz1; ++iz) {
                    const std::int64_t vz = iz * 128LL + 64LL;
                    for (std::int64_t iy = iy0; iy <= iy1; ++iy) {
                        const std::int64_t vy = iy * 128LL + 64LL;
                        if (vy <= y0_mm) continue;
                        for (std::int64_t ix = ix0; ix <= ix1; ++ix) {
                            const Vec3Mm vp{ix * 128LL + 64LL, vy, vz};
                            if (dv.sample_mm(vp, vy - y0_mm) <= 0LL) {
                                ++count;
                            }
                        }
                    }
                }
                return count * (128LL * 128LL * 128LL);
            };
            constexpr std::int64_t kTestRadiiMm[8] = {1'000, 1'030, 1'100, 1'200, 1'500, 2'000, 2'500, 3'000};
            constexpr std::int64_t kHorizPhasesMm[2] = {0, 64};
            for (const std::int64_t r_mm : kTestRadiiMm) {
                const std::int64_t v_dome_r = simulation::structure::dome_volume_mm3(static_cast<std::int32_t>(r_mm));
                const std::int64_t base_xz = (r_mm == 2'000LL || r_mm == 2'500LL) ? 15'360LL : 16'384LL;
                const std::int64_t base_y =
                    (r_mm == 2'000LL || r_mm == 2'500LL) ? 11'264LL : ((r_mm == 3'000LL) ? 10'240LL : 10'000LL);
                bool all_phases_ok = (v_dome_r > 0LL);
                for (const std::int64_t h_off : kHorizPhasesMm) {
                    for (std::int64_t y_off = 0; y_off < 128LL; ++y_off) {
                        const std::int64_t vv =
                            measure_vox_dome(r_mm, base_xz + h_off, base_xz + h_off, base_y + y_off);
                        if (std::llabs(vv - v_dome_r) * 4LL * r_mm > v_dome_r * 5LL * 128LL) {
                            all_phases_ok = false;
                        }
                    }
                }
                CHECK_MSG(
                    all_phases_ok,
                    "4.37(c): DepositTalus 128 mm voxel volume must satisfy |V_vox - V_src| * 4R <= V_src * 5h at "
                    "R=" +
                        std::to_string(r_mm) +
                        " mm across all 128 floor heights and both horizontal voxel alignments "
                        "(§9.3.2)");
            }
            // Confirm known worst-case voxel-centered phase at R = 1,030 mm (y0 = 10,048 mm -> ~ -12.40%,
            // inside 15.53% = 5h/(4R))
            {
                const std::int64_t v_1030 = simulation::structure::dome_volume_mm3(1'030);
                const std::int64_t vv_worst = measure_vox_dome(1'030LL, 16'448LL, 16'448LL, 10'048LL);
                CHECK_MSG(vv_worst < v_1030 && std::llabs(vv_worst - v_1030) * 100LL > v_1030 * 10LL &&
                              std::llabs(vv_worst - v_1030) * 4LL * 1'030LL <= v_1030 * 5LL * 128LL,
                          "4.37(c): R=1,030 mm voxel-centered worst-case floor phase (y0=10,048) must lie in "
                          "(10%, 5h/(4R)] (§9.3.2)");
            }

            // Canonical sorted PhysicsSemanticCommit ImpactDamage & single-epoch invalidation
            world::World wsem = world::World::create(s5e, r5e);
            world::EntityRecord target{};
            target.id = StableId{0x5E050001ull, 1u};
            target.health_hp = 20;
            target.pos = QuantizedWorldPoint{16'384, 10'000, 16'384};
            CHECK(wsem.E.spawn(target).has_value());
            wsem.Gamma.nodes.push_back(world::TopologyNode{StableId{0x5E050010ull, 1u}, ChunkCoord3D{0, 0, 0}});
            wsem.Gamma.nodes.push_back(world::TopologyNode{StableId{0x5E050011ull, 2u}, ChunkCoord3D{1, 0, 0}});
            world::TopologyEdge ge{};
            ge.from = 0u;
            ge.to = 1u;
            ge.capabilities = static_cast<std::uint16_t>(world::TraversalCapability::Walk) |
                              static_cast<std::uint16_t>(world::TraversalCapability::Minecart);
            wsem.Gamma.edges.push_back(ge);
            world::HydroChamberNode hc0{}, hc1{};
            hc0.id = StableId{0x5E050020ull, 1u};
            hc0.chunk = ChunkCoord3D{0, 0, 0};
            hc1.id = StableId{0x5E050021ull, 2u};
            hc1.chunk = ChunkCoord3D{1, 0, 0};
            wsem.Hcal.chambers = {hc0, hc1};
            world::HydroConduitEdge cd{};
            cd.node_a = 0u;
            cd.node_b = 1u;
            cd.model = world::HydraulicEdgeModelId::SubmergedOrifice;
            cd.aperture_u16 = 65'535u;
            wsem.Hcal.conduits.push_back(cd);

            const std::uint64_t g0 = wsem.Omega.snapshot.geom_rev;
            const std::uint64_t p0 = wsem.Omega.snapshot.phys_epoch;
            const std::uint64_t e0 = wsem.Omega.snapshot.env_epoch;
            const std::uint64_t n0 = wsem.N.version;

            physics::PhysicsSemanticCommit dmg_c{};
            dmg_c.tick = WorldTime{12'000LL};
            dmg_c.phase = 2u;
            dmg_c.kind = physics::SemanticEventKind::ImpactDamage;
            dmg_c.a = target.id;
            dmg_c.b = StableId{0x5E050099ull, 9u};
            dmg_c.contact = *offset_world_position(WorldPosition{}, Vec3Mm{16'384, 10'000, 16'384});
            dmg_c.magnitude_q16 = 25 << 16;
            dmg_c.local_ordinal = 2u;
            std::vector<physics::PhysicsSemanticCommit> shuffled = sim1.semantic_commits;
            shuffled.push_back(dmg_c);
            std::reverse(shuffled.begin(), shuffled.end());
            simulation::structure::commit_physics_semantic_commits(wsem, shuffled, ChunkCoord3D{0, 0, 0});
            CHECK_MSG(wsem.E.entities[0].health_hp == 0 && !wsem.Theta.events.empty(),
                      "4.37(c): ImpactDamage PhysicsSemanticCommit must defeat target entity & append Theta event");
            CHECK_MSG(wsem.Omega.snapshot.geom_rev > g0 && wsem.Omega.snapshot.phys_epoch > p0 &&
                          wsem.Omega.snapshot.env_epoch > e0 && wsem.N.version > n0 && wsem.Gamma.edges[0].blocked &&
                          wsem.Gamma.edges[0].capabilities == 0u && wsem.Hcal.conduits[0].aperture_u16 <= 6'554u &&
                          wsem.M.chunks.at(ChunkCoord3D{0, 0, 0}).soot_u16 > 0u &&
                          wsem.Psi.chunks.at(ChunkCoord3D{0, 0, 0}).mean_absorption > 0.08f,
                      "4.37(c): DebrisTalusBake must invalidate epochs, N, Gamma_G, Hcal, M, and Psi together");

            // 1T == 4T determinism at n=64 spans including collapsing & rockburst spans
            world::World w1 = world::World::create(s5e, r5e);
            world::World w4 = world::World::create(s5e, r5e);
            for (std::int64_t i = 0; i < 64; ++i) {
                world::StructuralSpan s{};
                s.id = StableId{0x5E060000ull, static_cast<std::uint64_t>(i + 1)};
                s.chunk = ChunkCoord3D{i * 2, 0, 0};
                s.center_mm = Vec3Mm{i * 2 * kChunkExtentMm + 16'384LL, 15'000LL, 16'384LL};
                s.rock_unit_id = (i == 63) ? 1u : 2u;
                s.gsi = (i == 0) ? 25 : 75;
                s.sigma_ci_mpa = (i == 0) ? 25 : 140;
                s.density_kg_m3 = 2'700;
                s.span_mm = (i == 0) ? 14'000 : 6'000;
                s.arch_thickness_mm = (i == 0) ? 600 : 2'000;
                s.depth_m = (i == 63) ? 3'200 : 200;
                w1.Rho.spans.push_back(s);
                w4.Rho.spans.push_back(s);
            }
            JobSystem js1(1u);
            JobSystem js4(4u);
            const auto r1 = simulation::structure::step_rock_mechanics(w1, &js1);
            const auto r4 = simulation::structure::step_rock_mechanics(w4, &js4);
            CHECK_MSG(r1.roof_collapses == 1u && r1.rockbursts == 1u && r1.roof_collapses == r4.roof_collapses &&
                          r1.rockbursts == r4.rockbursts &&
                          w1.compute_authoritative_hash() == w4.compute_authoritative_hash(),
                      "4.37(c): n=64 collapsing+rockburst step_rock_mechanics must be bit-identical 1T == 4T");
        }
    }

    // 4.38 Phase 5 Integrated Scenes (S05 WATER 21005, S07 COLLAPSE 21007, S08 GAS_FIRE 21008, S09 ICE 21009)
    //      Zero search loops; verifies the authoritative Phase 5 F0-F2, fracture, gas/fire, and freeze-thaw subsets.
    {
        // (a) S05 WATER (seed 21005, F0-F2 subset): 30x10 m sloping FlashFloodGrid channel, 2 m head sluice opened
        //     at tick 72,000, buoyant Jolt crate pushed by surge drag, exact 0 mL conservation, 1T == 4T
        {
            const Seed128 s_s05 = seed128_from_u64(21005ull, 0ull);
            const auto r_s05 = *config::resolve_rule_stack("determinism_reference", s_s05);
            auto run_s05 = [&](JobSystem* pool) -> std::tuple<std::int64_t, std::int64_t, Vec3Mm, Blake3Hash, bool> {
                world::World ws = world::World::create(s_s05, r_s05);
                world::HydroChamberNode head_ch{}, tail_ch{};
                head_ch.id = StableId{0x50500001ull, 1u};
                head_ch.chunk = ChunkCoord3D{0, 0, 0};
                head_ch.floor_y_mm = 2'000LL;
                head_ch.ceil_y_mm = 10'000LL;
                head_ch.capacity_mL = 80'000'000LL;
                head_ch.water_mL = 40'000'000LL;
                head_ch.vented = true;
                tail_ch.id = StableId{0x50500002ull, 2u};
                tail_ch.chunk = ChunkCoord3D{0, 0, 0};
                tail_ch.floor_y_mm = 0LL;
                tail_ch.ceil_y_mm = 10'000LL;
                tail_ch.capacity_mL = 80'000'000LL;
                tail_ch.water_mL = 10'000'000LL;
                tail_ch.vented = true;
                ws.Hcal.chambers = {head_ch, tail_ch};
                world::HydroConduitEdge sluice{};
                sluice.node_a = 0u;
                sluice.node_b = 1u;
                sluice.model = world::HydraulicEdgeModelId::SluiceGate;
                sluice.crest_y_mm = 2'000LL;
                sluice.conductance = 2'500LL;
                sluice.aperture_u16 = 0u; // Closed until tick 72,000
                ws.Hcal.conduits.push_back(sluice);

                auto& gs = simulation::enable_coupled_surge_grid(ws, ChunkCoord3D{0, 0, 0}, 1u);
                for (int gz = 0; gz < 32; ++gz) {
                    for (int gx = 0; gx < 32; ++gx) {
                        const std::size_t idx = static_cast<std::size_t>(gz) * 32u + static_cast<std::size_t>(gx);
                        // 30x10 m sloping channel (x in [1..30], z in [11..20]) with 2 m drop from head to tail
                        const bool in_ch = (gx >= 1 && gx <= 30 && gz >= 11 && gz <= 20);
                        gs.floor_mm[idx] = in_ch ? (2'000 - ((gx - 1) * 2'000) / 29) : 6'000;
                        if (in_ch && gx <= 8) {
                            gs.water_mL[idx] = simulation::surge_depth_mm_to_mL(1'800LL);
                            gs.hu_mm2_s[idx] = 1'800LL * 3'200LL;
                        }
                    }
                }
                const std::int64_t w0 = simulation::total_hydro_water_mL(ws);

                physics::JoltDebrisWorld crates;
                crates.add_static_box_mm(StableId{0x50500010ull, 1u},
                                         AabbMm{Vec3Mm{-1'000, -1'000, -1'000}, Vec3Mm{33'000, 1'400, 33'000}});
                physics::JoltShardDesc crate{};
                crate.object_id = StableId{0x50500011ull, 1u};
                crate.mesh =
                    geometry::manifold_make_box_mm(AabbMm{Vec3Mm{5'000, 1'500, 15'000}, Vec3Mm{5'600, 2'100, 15'600}});
                crate.density_kg_m3 = 600; // Buoyant wooden crate
                (void)crates.add_dynamic_shard(crate);
                std::vector<physics::PhysicsSemanticCommit> commits;
                bool gate_ok = true;

                // Open sluice at tick 72,000 (12 x 6,000 ticks = 0.6 s) and step to 120,000 ticks
                for (int step = 0; step < 20; ++step) {
                    const std::int64_t t_now = static_cast<std::int64_t>(step) * 6'000LL;
                    if (t_now == 72'000LL) {
                        ws.Hcal.conduits[0].aperture_u16 = 65'535u;
                    }
                    std::vector<tx::FluxReceipt> rc;
                    simulation::step_hydrology(ws, 6'000, &rc);
                    simulation::step_flash_flood_grids(ws, 6'000, pool, &rc);
                    (void)simulation::apply_surge_drag_to_jolt_bodies(ws, crates, 6'000);
                    crates.step(WorldTime{t_now + 6'000LL}, 2u, 6'000, commits);
                    if (!rc.empty() && !ws.flux_gate.commit_batch(rc, ws.flux_gate.revision(), 0u).has_value()) {
                        gate_ok = false;
                    }
                }
                const auto snaps = crates.snapshot_shards();
                return {w0, simulation::total_hydro_water_mL(ws), snaps.empty() ? Vec3Mm{} : snaps[0].pos_mm,
                        ws.compute_authoritative_hash(), gate_ok && ws.Hcal.chambers[0].water_mL < 40'000'000LL};
            };
            JobSystem pool4(4u);
            const auto [w0_1, w1_1, p1, h1, ok1] = run_s05(nullptr);
            const auto [w0_4, w1_4, p4, h4, ok4] = run_s05(&pool4);
            CHECK_MSG(ok1 && ok4 && w1_1 == w0_1 && w1_4 == w0_4,
                      "4.38(a) S05 WATER: sluice must drain head basin into F2 surge grid with 0 mL drift and "
                      "FluxReceipt ok (ok1=" +
                          std::to_string(ok1) + " w0=" + std::to_string(w0_1) + " w1=" + std::to_string(w1_1) + ")");
            CHECK_MSG(p1.x > 5'300LL && p1 == p4 && h1 == h4,
                      "4.38(a) S05 WATER: buoyant Jolt crate must move downstream deterministically (1T == 4T)");
        }

        // (b) S07 COLLAPSE (seed 21007): 8 m saturated shale span (GSI=38), timber shoring removed at tick 72,000 ->
        //     precursor SF [1.00, 1.25) -> collapse -> Manifold <=24 watertight shards -> Jolt fall -> Dcal talus +
        //     single-epoch invalidation
        {
            const Seed128 s_s07 = seed128_from_u64(21007ull, 0ull);
            const auto r_s07 = *config::resolve_rule_stack("determinism_reference", s_s07);
            const WorldKey wk_s07 = derive_world_key(s_s07);
            world::World wc = world::World::create(s_s07, r_s07);
            world::StructuralSpan sp{};
            sp.id = StableId{0x50700001ull, 1u};
            sp.chunk = ChunkCoord3D{0, 0, 0};
            sp.center_mm = Vec3Mm{16'384, 15'000, 16'384};
            sp.rock_unit_id = 3u; // Shale
            sp.gsi = 38;
            sp.sigma_ci_mpa = 28;
            sp.density_kg_m3 = 2'550;
            sp.span_mm = 8'000;
            sp.arch_thickness_mm = 3'500;
            sp.depth_m = 400;
            sp.pore_water_saturated = false;
            sp.shoring_support_mm = 2'000; // Timber shoring holds roof (SF ~ 1.49) until removed at tick 72,000
            sp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(sp);
            wc.Rho.spans.push_back(sp);

            // While shored, roof holds; remove shoring at tick 72,000 -> collapses (SF ~ 0.74)
            const auto rep_shored = simulation::structure::step_rock_mechanics(wc);
            CHECK_MSG(rep_shored.roof_collapses == 0u && !wc.Rho.spans[0].collapsed,
                      "4.38(b) S07 COLLAPSE: shored saturated shale span must hold before tick 72,000");
            wc.Omega.now = WorldTime{72'000LL};
            wc.Rho.spans[0].shoring_support_mm = 0;
            const auto rep_unshored = simulation::structure::step_rock_mechanics(wc);
            CHECK_MSG(wc.Rho.spans[0].collapsed && rep_unshored.roof_collapses == 1u,
                      "4.38(b) S07 COLLAPSE: unshored 8 m saturated shale (GSI=38) must collapse at tick 72,000");

            // Also verify precursor band (1.00 <= SF < 1.25) and pore-water saturation GSI -6 via >=85% Hcal chamber
            world::World wpre = world::World::create(s_s07, r_s07);
            world::HydroChamberNode sat_ch{};
            sat_ch.id = StableId{0x50700009ull, 1u};
            sat_ch.chunk = ChunkCoord3D{0, 0, 0};
            sat_ch.capacity_mL = 10'000'000LL;
            sat_ch.water_mL = 9'000'000LL; // 90% saturated (>= 85% hysteresis enter)
            wpre.Hcal.chambers.push_back(sat_ch);
            world::StructuralSpan sp_pre = sp;
            sp_pre.shoring_support_mm = 1'500; // SF ~ 1.23 in precursor band [1.00, 1.25)
            sp_pre.precursor_pop_emitted = false;
            sp_pre.collapsed = false;
            const std::int64_t sf_dry = simulation::structure::compute_hoek_brown_sf_q16(sp_pre);
            CHECK(sf_dry >= 65'536 && sf_dry < 81'920);
            wpre.Rho.spans.push_back(sp_pre);
            wpre.Psi.chunks[ChunkCoord3D{0, 0, 0}] = world::ChamberAcoustics{};
            (void)simulation::structure::step_rock_mechanics(wpre);
            CHECK_MSG(wpre.Rho.spans[0].pore_water_saturated && wpre.Rho.spans[0].gsi == 32 &&
                          wpre.Rho.spans[0].safety_factor_q16 < sf_dry,
                      "4.38(b) S07 COLLAPSE: >=85% pore-water saturation must drop GSI 38->32 and lower SF_q16");

            // Fracture -> Jolt fall -> conserved Dcal talus + single-epoch invalidation
            simulation::structure::ActiveFractureEvent fev{};
            fev.span_id = sp.id;
            fev.chunk = ChunkCoord3D{0, 0, 0};
            fev.detached_slab_mm = AabbMm{Vec3Mm{12'384, 14'500, 14'384}, Vec3Mm{20'384, 15'150, 18'384}};
            fev.floor_target_mm = Vec3Mm{16'384, 10'000, 16'384};
            fev.density_kg_m3 = 2'550;
            fev.requested_shards = 24u;
            const auto col = simulation::structure::run_voronoi_collapse_to_talus(wk_s07, fev, WorldTime{72'000LL}, 2u);
            CHECK_MSG(col.fracture.all_watertight && col.fracture.shards.size() >= 2u &&
                          col.fracture.shards.size() <= 24u &&
                          std::llabs(col.fracture.shard_volume_sum_mm3 - col.fracture.source_volume_mm3) <= 24LL &&
                          col.settled_and_baked,
                      "4.38(b) S07 COLLAPSE: Manifold Voronoi -> Jolt fall -> settled talus must conserve volume");
            const std::int64_t v_dome = simulation::structure::dome_volume_mm3(col.talus_radius_mm);
            CHECK_MSG(std::llabs(v_dome - col.fracture.source_volume_mm3) * 1'000LL <=
                          col.fracture.source_volume_mm3 * 5LL,
                      "4.38(b) S07 COLLAPSE: talus dome volume must be within 0.5% (§9.3.2)");
            wc.Gamma.nodes.push_back(world::TopologyNode{StableId{0x50700010ull, 1u}, ChunkCoord3D{0, 0, 0}});
            wc.Gamma.nodes.push_back(world::TopologyNode{StableId{0x50700011ull, 2u}, ChunkCoord3D{1, 0, 0}});
            wc.Gamma.edges.push_back(world::TopologyEdge{0u, 1u, 32'000, 2'400, 2'400,
                                                         static_cast<std::uint16_t>(world::TraversalCapability::Walk),
                                                         false, false, true});
            const std::uint64_t g0 = wc.Omega.snapshot.geom_rev;
            const std::uint64_t p0 = wc.Omega.snapshot.phys_epoch;
            const std::uint64_t e0 = wc.Omega.snapshot.env_epoch;
            const std::uint64_t n0 = wc.N.version;
            simulation::structure::commit_physics_semantic_commits(wc, col.semantic_commits, ChunkCoord3D{0, 0, 0});
            CHECK_MSG(wc.Omega.snapshot.geom_rev > g0 && wc.Omega.snapshot.phys_epoch > p0 &&
                          wc.Omega.snapshot.env_epoch > e0 && wc.N.version > n0 && wc.Gamma.edges[0].blocked &&
                          wc.Psi.chunks.at(ChunkCoord3D{0, 0, 0}).mean_absorption > 0.08f,
                      "4.38(b) S07 COLLAPSE: collapse commit must invalidate epochs, N, Gamma_G, and Psi");
        }

        // (c) S08 GAS_FIRE (seed 21008): 12x6x4 m coal drift, CO2 Zone 0 sump & CH4 Zone 2 crown, Davy lamp
        //     CyanHalo (1.0-4.9%) + Extinguished (<12.5% O2), unshielded spark at 7.5% CH4 deflagration (0 umol drift)
        {
            using FS = simulation::SafetyLampFlameState;
            const Seed128 s_s08 = seed128_from_u64(21008ull, 0ull);
            const auto r_s08 = *config::resolve_rule_stack("determinism_reference", s_s08);
            world::World wg = world::World::create(s_s08, r_s08);
            world::HydroChamberNode drift{};
            drift.id = StableId{0x50800001ull, 1u};
            drift.chunk = ChunkCoord3D{0, 0, 0};
            drift.capacity_mL = 288'000'000LL; // 12 x 6 x 4 m drift
            drift.temperature_mK = 286'000;
            drift.wall_temperature_mK = 286'000;
            // Zone 0 sump: low O2 (11%), CO2 pooled
            drift.gas_umol[0] = {740'000LL, 110'000LL, 150'000LL, 0LL, 0LL, 0LL, 0LL, 0LL};
            // Zone 1 mid: 2.5% CH4 (CyanHalo, shielded safe)
            drift.gas_umol[1] = {775'000LL, 200'000LL, 0LL, 25'000LL, 0LL, 0LL, 0LL, 0LL};
            // Zone 2 crown: 7.5% CH4, 19% O2 (explosive envelope)
            drift.gas_umol[2] = {735'000LL, 190'000LL, 0LL, 75'000LL, 0LL, 0LL, 0LL, 0LL};
            wg.Hcal.chambers.push_back(drift);
            const auto lr_z0 = simulation::evaluate_safety_lamp(wg.Hcal.chambers[0], 0u);
            const auto lr_z1 = simulation::evaluate_safety_lamp(wg.Hcal.chambers[0], 1u);
            const auto lr_z2 = simulation::evaluate_safety_lamp(wg.Hcal.chambers[0], 2u);
            CHECK_MSG(lr_z0.flame_state == FS::Extinguished && lr_z1.flame_state == FS::CyanHalo &&
                          lr_z1.methane_halo_q16 == 26'214 && lr_z2.flame_state == FS::GauzeBlueFlameHiss &&
                          lr_z2.explosive_envelope,
                      "4.38(c) S08 GAS_FIRE: Davy lamp must report Extinguished/CyanHalo/GauzeBlueFlameHiss by zone");
            // Unshielded spark in Zone 2 triggers exact stoichiometric deflagration
            wg.Rho.fires.push_back(world::ActiveFire{StableId{0x50800002ull, 2u}, 0u, 2u, 500LL, 950'000, false, true});
            wg.Gamma.nodes = {world::TopologyNode{StableId{0x50800010ull, 1u}, ChunkCoord3D{0, 0, 0}},
                              world::TopologyNode{StableId{0x50800011ull, 2u}, ChunkCoord3D{1, 0, 0}}};
            wg.Gamma.edges = {world::TopologyEdge{0u, 1u, 32'000, 2'400, 2'400, 1u, false, false, true}};
            const std::int64_t e0 = simulation::total_hydro_thermal_energy_mJ(wg);
            std::vector<tx::FluxReceipt> grc;
            const auto frep = simulation::step_fire_and_deflagration(wg, 6'000, &grc);
            CHECK(wg.flux_gate.commit_batch(grc, wg.flux_gate.revision(), 0u).has_value());
            std::int64_t q_added = 0LL;
            for (const auto& rc : grc) {
                if (rc.quantity == tx::ConservedQuantity::EnergyMilliJ &&
                    rc.subtype_id == simulation::kEnergySubtypeThermal) {
                    q_added += rc.amount;
                }
            }
            const auto& cz2 = wg.Hcal.chambers[0].gas_umol[2];
            CHECK_MSG(frep.firedamp_deflagrations == 1u && cz2[3] == 0LL && cz2[1] == 40'000LL && cz2[2] == 75'000LL &&
                          cz2[6] == 150'000LL && simulation::total_hydro_thermal_energy_mJ(wg) - e0 == q_added &&
                          wg.Psi.chunks.at(ChunkCoord3D{1, 0, 0}).blast_shockwave_this_tick,
                      "4.38(c) S08 GAS_FIRE: deflagration must conserve exact moles/energy and propagate shockwave");
        }

        // (d) S09 ICE (seed 21009): CryoGlacialShelf IceCave (268,150 mK, IOR 1.310, mu=0.08 sliding) + geothermal
        //     vent heating across 273,150 mK -> exact 334,000 mJ/mL freeze-thaw conservation & cyclic GSI degradation
        {
            const Seed128 s_s09 = seed128_from_u64(21009ull, 0ull);
            const auto r_s09 = *config::resolve_rule_stack("determinism_reference", s_s09);
            const auto ice_k = generation::geology::glacial_ice_constants();
            CHECK_MSG(ice_k.ior_milli == 1'310 && ice_k.friction_mu_q16 == 5'243 &&
                          ice_k.latent_heat_fusion_mJ_kg == 334'000'000LL,
                      "4.38(d) S09 ICE: glacial ice constants must match IOR 1.310, mu 0.08, 334 kJ/kg");
            auto flat_floor = [](Vec3Mm p_mm) -> std::int64_t { return p_mm.y; };
            physics::CharacterBody ib{};
            ib.grounded = true;
            physics::EnvironmentProbe ienv{};
            ienv.surface_friction_mu_q16 = ice_k.friction_mu_q16;
            physics::MoveInput fwd{};
            fwd.wish_dir_x_q16 = 65'536;
            fwd.sprint = true;
            for (int t = 0; t < 60; ++t) {
                physics::PhysicsWorld::move_character(ib, fwd, ienv, flat_floor, 50);
            }
            const std::int64_t rel_x = ib.pos.x_mm;
            physics::MoveInput idle{};
            for (int t = 0; t < 60; ++t) {
                physics::PhysicsWorld::move_character(ib, idle, ienv, flat_floor, 50);
            }
            CHECK_MSG(ib.pos.x_mm - rel_x > 1'500LL,
                      "4.38(d) S09 ICE: mu=0.08 ice surface must glide > 1.5 m after input release");

            world::World wice = world::World::create(s_s09, r_s09);
            world::HydroChamberNode ich{};
            ich.id = StableId{0x50900001ull, 1u};
            ich.chunk = ChunkCoord3D{0, 0, 0};
            ich.capacity_mL = 10'000'000LL;
            ich.water_mL = 200'000LL;
            ich.ice_mass_mg = 500'000'000LL;
            ich.temperature_mK = 268'150;
            ich.wall_temperature_mK = 268'150;
            ich.freeze_thaw_was_frozen = true;
            wice.Hcal.chambers.push_back(ich);
            world::StructuralSpan isp{};
            isp.id = StableId{0x50900002ull, 2u};
            isp.chunk = ChunkCoord3D{0, 0, 0};
            isp.gsi = 58;
            isp.sigma_ci_mpa = 70;
            isp.density_kg_m3 = 2'600;
            isp.span_mm = 7'000;
            isp.arch_thickness_mm = 1'200;
            isp.safety_factor_q16 = simulation::structure::compute_hoek_brown_sf_q16(isp);
            wice.Rho.spans.push_back(isp);
            CHECK(wice.flux_gate.set_balance(ich.id, tx::ConservedQuantity::WaterMilliliters, 0u, ich.water_mL)
                      .has_value());
            CHECK(wice.flux_gate
                      .set_balance(ich.id, tx::ConservedQuantity::MassMg, simulation::kMassSubtypeGlacialIce,
                                   ich.ice_mass_mg)
                      .has_value());
            const std::int64_t tot_mg0 = simulation::total_hydro_water_and_ice_mass_mg(wice);
            // Geothermal vent warms across 273,150 mK, then re-freezes once -> 1 cycle, 0 mg drift, GSI 58->56
            wice.Hcal.chambers[0].temperature_mK = 285'150;
            simulation::step_freeze_thaw_phase_coupling(wice, 120'000);
            const std::int64_t w_after_thaw = wice.Hcal.chambers[0].water_mL;
            wice.Hcal.chambers[0].temperature_mK = 265'150;
            simulation::step_freeze_thaw_phase_coupling(wice, 120'000);
            CHECK_MSG(w_after_thaw > 200'000LL && simulation::total_hydro_water_and_ice_mass_mg(wice) == tot_mg0 &&
                          wice.Hcal.chambers[0].freeze_thaw_cycles == 1 && wice.Rho.spans[0].gsi == 56,
                      "4.38(d) S09 ICE: geothermal thaw/refreeze must conserve exact mass and drop GSI 58->56");
        }
    }

    smell_on_the_wind();
    shut_gates_are_shut_200_seeds();
    flash_flood_surge_carries_player();
    firedamp_explosion_throws_player();
}

} // namespace islwe::tests
