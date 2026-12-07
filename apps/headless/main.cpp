#include "islwe/config/config.hpp"
#include "islwe/generation/constructed_spaces.hpp"
#include "islwe/generation/geology.hpp"
#include "islwe/generation/hydrology.hpp"
#include "islwe/generation/speleogenesis.hpp"
#include "islwe/geometry/sdf_graph.hpp"
#include "islwe/geometry/surface_nets.hpp"
#include "islwe/math/fixed_point.hpp"
#include "islwe/math/noise.hpp"
#include "islwe/persistence/container_v2.hpp"
#include "islwe/physics/physics.hpp"
#include "islwe/simulation/hydro_gas_fire.hpp"
#include "islwe/simulation/living_world.hpp"
#include "islwe/simulation/rock_mechanics.hpp"
#include "islwe/tools/tools_common.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

// Zero-GPU / Zero-Window Headless Simulation & World Tool:
// genesis, simulate, stats, region, audit, replay (§2.2, §18.3)
int main(int argc, char** argv) try {
    using namespace islwe;
    ScopedDeterministicFp fp;
    const auto args = tools::CliArgs::parse(argc, argv);
    if (args.has("version")) {
        std::cout << "islwe_headless " << kEngineVersion << "\n";
        return 0;
    }
    if (args.has("help") || args.command == "help") {
        std::cout
            << "islwe_headless " << kEngineVersion << "\n"
            << "Usage: islwe_headless <genesis|simulate|simulate-heavy|hash-geometry|stats|region|audit|record|replay> "
               "[--seed <u64|hex128>] [--preset <name>]\n"
            << "                      [--world <file.islwe>] [--file <session.replay.json>] [--out "
               "<session.replay.json>]\n"
            << "                      [--config <overrides.toml>] [--years <n>] [--ticks <n>] [--threads <n>]\n"
            << "                      [--turn-based] [--turn-ms <n>]\n"
            << "                      [--chunk <x> <z> | --chunk3 <x> <y> <z> | --cx <i64> --cy <i64> --cz <i64>] "
               "[--version]\n";
        return 0;
    }
    const std::string cmd = args.command.empty() ? "genesis" : args.command;

    auto emit_cli_error = [](const std::string& msg) -> int {
        JsonValue err = JsonValue::object();
        err["ok"] = false;
        err["error"] = msg;
        std::cout << err.to_canonical_json() << "\n";
        return 2;
    };

    const auto seed_res = args.try_get_seed128("seed", 0x1517E2026ull, 42ull);
    if (!seed_res) return emit_cli_error(seed_res.error().message);
    const Seed128 seed = *seed_res;

    const std::string preset = args.get("preset", "determinism_reference");
    auto rules = config::resolve_rule_stack(preset, seed);
    if (!rules) return emit_cli_error(rules.error().message);

    // Optional deterministic TOML rule overrides (--config <file.toml>, AP1-D4)
    const std::string cfg_path = args.get("config", "");
    if (!cfg_path.empty()) {
        std::ifstream cf(cfg_path, std::ios::binary);
        if (!cf) return emit_cli_error("failed to open config file: " + cfg_path);
        std::ostringstream ss;
        ss << cf.rdbuf();
        auto ov = config::apply_rule_overrides_toml(*rules, ss.str());
        if (!ov) return emit_cli_error(ov.error().message);
    }

    const std::string world_path = args.get("world", "");

    if (cmd == "genesis") {
        const auto years_res = args.try_get_i64("years", 200);
        if (!years_res || *years_res < 1 || *years_res > 100'000) {
            return emit_cli_error(!years_res ? years_res.error().message : "years must be in 1..100000");
        }
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, static_cast<std::uint32_t>(*years_res));
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, seed);
            if (!sc || !sc->save_world_snapshot(w, true)) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "save failed";
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
        }
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "genesis";
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "simulate") {
        const auto ticks_res = args.try_get_i64("ticks", 20);
        if (!ticks_res || *ticks_res < 1 || *ticks_res > 1'000'000) {
            return emit_cli_error(!ticks_res ? ticks_res.error().message : "ticks must be in 1..1000000");
        }
        const auto threads_res = args.try_get_i64("threads", 1);
        if (!threads_res || *threads_res < 0 || *threads_res > 64) {
            return emit_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
        }
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        const std::int64_t ticks = *ticks_res;
        const std::uint32_t threads = static_cast<std::uint32_t>(std::max<std::int64_t>(1, *threads_res));
        const bool turn_based = args.has("turn-based");
        const auto turn_ms_res = args.try_get_i64("turn-ms", 1000);
        if (!turn_ms_res || *turn_ms_res < 50 || *turn_ms_res > 600'000) {
            return emit_cli_error(!turn_ms_res ? turn_ms_res.error().message : "turn-ms must be in 50..600000");
        }
        JobSystem sim_jobs(threads);
        JobSystem* sim_pool = (threads > 1u) ? &sim_jobs : nullptr;
        if (turn_based) {
            // Turn-based clock driver via ClockSession::advance_turn (§10.5, AP4-D4)
            simulation::ClockSession turn_clock(simulation::ClockDriverKind::TurnBased,
                                                static_cast<std::int32_t>(rules->gameplay.fixed_step_ms));
            for (std::int64_t i = 0; i < ticks; ++i) {
                turn_clock.advance_turn(w, static_cast<std::int32_t>(*turn_ms_res), sim_pool);
            }
        } else {
            for (std::int64_t i = 0; i < ticks; ++i)
                simulation::step_world_tick(w, static_cast<std::int64_t>(rules->gameplay.fixed_step_ms), sim_pool);
        }
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::create_new(world_path, w.Omega.world_id, seed);
            if (!sc || !sc->save_world_snapshot(w, true)) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to write world snapshot: " + world_path;
                std::cout << err.to_canonical_json() << "\n";
                return 2;
            }
        }
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "simulate";
        out["clock_driver"] = turn_based ? "turn_based" : "real_time";
        out["steps_run"] = ticks;
        out["threads_used"] = static_cast<std::int64_t>(threads);
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "simulate-heavy") {
        const auto ticks_res = args.try_get_i64("ticks", 80);
        if (!ticks_res || *ticks_res < 1 || *ticks_res > 1'000'000) {
            return emit_cli_error(!ticks_res ? ticks_res.error().message : "ticks must be in 1..1000000");
        }
        const auto threads_res = args.try_get_i64("threads", 1);
        if (!threads_res || *threads_res < 0 || *threads_res > 64) {
            return emit_cli_error(!threads_res ? threads_res.error().message : "threads must be in 0..64");
        }
        // Heavier deterministic multi-subsystem scenario: 18 chambers/spans/ecology regions,
        // active fire, 4 coupled FlashFloodGrids with spillover surge, 4 coupled SpatialGasGrids
        // with CH4/CO2 buoyancy + wind, Hoek-Brown collapses, and 6-DOF rotational rigid bodies.
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        const std::int64_t ticks = *ticks_res;
        const std::uint32_t threads = static_cast<std::uint32_t>(std::max<std::int64_t>(1, *threads_res));

        while (w.Hcal.chambers.size() < 18u) {
            const std::uint32_t cid = static_cast<std::uint32_t>(w.Hcal.chambers.size());
            world::HydroChamberNode ch = w.Hcal.chambers[cid % 3u];
            ch.id = StableId{ch.id.hi ^ (static_cast<std::uint64_t>(cid) * 0x9E3779B97F4A7C15ull),
                             ch.id.lo + static_cast<std::uint64_t>(cid) + 1ull};
            ch.chunk = ChunkCoord3D{static_cast<std::int64_t>(cid % 4u), 0, static_cast<std::int64_t>(cid / 4u)};
            ch.exposes_sulfide = ((cid & 1u) == 0u);
            ch.exposes_coal = ((cid % 3u) == 0u);
            ch.temperature_mK = (cid % 3u == 0u) ? 340'000 : 289'000;
            ch.gas_umol[0][2] += 180'000LL; // Dense CO2 floor sump
            ch.gas_umol[2][3] += 140'000LL; // Buoyant CH4 dome
            w.Hcal.chambers.push_back(ch);
        }
        // Add active unshielded combustion fire in chamber 3 (standard combustion + heat/CO2/smoke)
        {
            world::ActiveFire fire{};
            fire.id = StableId{0xF1AE0001ull, 1ull};
            fire.chamber_index = 3u;
            fire.gas_zone = 1u;
            fire.fuel_g = 4800;
            fire.temperature_mK = 920'000;
            fire.shielded_safety_lamp = false;
            fire.active = true;
            w.Rho.fires.push_back(fire);
        }
        while (w.Rho.spans.size() < 18u) {
            const std::uint32_t sid = static_cast<std::uint32_t>(w.Rho.spans.size());
            world::StructuralSpan sp = w.Rho.spans[sid % 3u];
            sp.id = StableId{sp.id.hi ^ (static_cast<std::uint64_t>(sid) * 0xBF58476D1CE4E5B9ull),
                             sp.id.lo + static_cast<std::uint64_t>(sid) + 1ull};
            sp.chunk = ChunkCoord3D{static_cast<std::int64_t>(sid % 4u), 0, static_cast<std::int64_t>(sid / 4u)};
            if (sid == 5u || sid == 11u) {
                sp.gsi = 24;
                sp.span_mm = 11'500;
                sp.arch_thickness_mm = 700;
                sp.shoring_support_mm = 0;
            }
            w.Rho.spans.push_back(sp);
        }
        while (w.Lambda.regions.size() < 18u) {
            const std::uint32_t rid = static_cast<std::uint32_t>(w.Lambda.regions.size());
            world::RegionEcology reg = w.Lambda.regions.begin()->second;
            reg.region_chunk =
                ChunkCoord3D{static_cast<std::int64_t>(rid % 6u), 0, static_cast<std::int64_t>(rid / 6u) + 10LL};
            w.Lambda.regions[reg.region_chunk] = reg;
        }

        const std::array<ChunkCoord3D, 4> grid_chunks = {{{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {1, 0, 1}}};
        for (std::size_t gi = 0; gi < grid_chunks.size(); ++gi) {
            (void)simulation::enable_coupled_surge_grid(w, grid_chunks[gi], static_cast<std::uint32_t>(gi));
            (void)simulation::enable_spatial_gas_grid(w, grid_chunks[gi], static_cast<std::uint32_t>(gi), 420, -210);
            if (auto it = w.Hcal.gas_grids.find(grid_chunks[gi]); it != w.Hcal.gas_grids.end()) {
                it->second.gas_umol[world::SpatialGasGrid::cell_index(8, 0, 8)][3] += 260'000LL;
                it->second.gas_umol[world::SpatialGasGrid::cell_index(8, 2, 8)][2] += 320'000LL;
            }
        }
        (void)simulation::inject_flash_flood_surge(w, 0u, {0, 0, 0}, 30, 16, 6'500'000LL, 0u);

        // Coupled 6-DOF rotational rigid bodies (crates, rolling boulder, XPBD tethered lantern)
        std::vector<physics::RigidBodyMm> bodies;
        std::vector<physics::XpbdDistanceConstraintMm> tethers;
        {
            physics::RigidBodyMm crate{};
            crate.id = 1u;
            crate.shape = physics::RigidShapeKind::Box;
            crate.pos_mm = {2000, 1800, 2000};
            crate.half_extents_mm = {350, 350, 350};
            crate.mass_g = 24'000;
            crate.inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(crate);
            bodies.push_back(crate);

            physics::RigidBodyMm boulder{};
            boulder.id = 2u;
            boulder.shape = physics::RigidShapeKind::Sphere;
            boulder.pos_mm = {3500, 320, 2000};
            boulder.vel_mm_s = {2400, 0, -600};
            boulder.half_extents_mm = {320, 320, 320};
            boulder.mass_g = 38'000;
            boulder.inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(boulder);
            bodies.push_back(boulder);

            physics::RigidBodyMm lantern{};
            lantern.id = 3u;
            lantern.shape = physics::RigidShapeKind::Box;
            lantern.pos_mm = {5000, 2400, 2200};
            lantern.half_extents_mm = {140, 220, 140};
            lantern.mass_g = 3'200;
            lantern.inertia_g_mm2 = physics::PhysicsWorld::compute_principal_inertia_g_mm2(lantern);
            bodies.push_back(lantern);

            physics::XpbdDistanceConstraintMm chain{};
            chain.body_a = 2u;
            chain.anchor_to_world = true;
            chain.world_anchor_mm = {5000, 3750, 2000};
            chain.rest_length_mm = 1350;
            chain.unilateral_rope = true;
            tethers.push_back(chain);
        }
        physics::PhysicsWorld::apply_impulse_at_offset_mm(bodies[0], Vec3Mm{42'000, 12'000, -18'000},
                                                          Vec3Mm{180, 220, -140});

        // Floor plane SDF at y == 0 mm (d < 0 open air above y=0, d > 0 solid rock below y=0)
        auto flat_floor_sdf = [](Vec3Mm p) -> std::int64_t { return -p.y; };

        JobSystem sim_jobs(threads);
        JobSystem* sim_pool = (threads > 1u) ? &sim_jobs : nullptr;
        for (std::int64_t i = 0; i < ticks; ++i) {
            simulation::step_world_tick(w, 50, sim_pool);
            physics::PhysicsWorld::step_rigid_bodies_and_constraints(bodies, tethers, flat_floor_sdf, 50,
                                                                     Vec3Mm{120, 0, -40}, -500LL);
        }

        std::vector<std::uint8_t> phys_bytes;
        for (const auto& b : bodies) {
            append_u32_le(phys_bytes, b.id);
            append_i64_le(phys_bytes, b.pos_mm.x);
            append_i64_le(phys_bytes, b.pos_mm.y);
            append_i64_le(phys_bytes, b.pos_mm.z);
            append_i64_le(phys_bytes, b.vel_mm_s.x);
            append_i64_le(phys_bytes, b.vel_mm_s.y);
            append_i64_le(phys_bytes, b.vel_mm_s.z);
            append_i32_le(phys_bytes, b.orient_q16.w);
            append_i32_le(phys_bytes, b.orient_q16.x);
            append_i32_le(phys_bytes, b.orient_q16.y);
            append_i32_le(phys_bytes, b.orient_q16.z);
            append_i64_le(phys_bytes, b.ang_vel_mrad_s.x);
            append_i64_le(phys_bytes, b.ang_vel_mrad_s.y);
            append_i64_le(phys_bytes, b.ang_vel_mrad_s.z);
        }

        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "simulate-heavy";
        out["steps_run"] = ticks;
        out["threads_used"] = static_cast<std::int64_t>(threads);
        out["surge_grids"] = static_cast<std::int64_t>(w.Hcal.surge_grids.size());
        out["spatial_gas_grids"] = static_cast<std::int64_t>(w.Hcal.gas_grids.size());
        out["physics_bodies"] = static_cast<std::int64_t>(bodies.size());
        out["physics_6dof_hash"] = hex_encode(blake3_hash(phys_bytes));
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "hash-geometry") {
        // Deterministically hashes causal geology/speleogenesis/hydrology + real SdfGraph world geometry
        // (CaveSkeleton sweeps + DungeonPlan rooms + MinePlan drifts + Q16.16 grad_noise3 wall relief)
        // + QEF-regularized Surface Nets meshes across 3 chunks at LOD 0, 1, and 2 using exact IEEE-754 float bits
        // (zero platform libm trig; A-04, AP8-D4).
        auto canonical_f32_bits = [](float v) noexcept -> std::uint32_t {
            return std::bit_cast<std::uint32_t>(v == 0.0f ? 0.0f : v);
        };
        generation::geology::GeologyContext gctx{};
        gctx.world_key = derive_world_key(seed);
        const std::array<ChunkCoord3D, 3> chunks = {{{0, 0, 0}, {1, 0, 0}, {0, -1, 0}}};
        std::vector<std::uint8_t> sdf_buf;
        std::array<std::vector<std::uint8_t>, 3> lod_bufs{};
        std::array<std::int64_t, 3> lod_verts{0, 0, 0};
        std::array<std::int64_t, 3> lod_tris{0, 0, 0};

        for (std::size_t ci = 0; ci < chunks.size(); ++ci) {
            const auto& cc = chunks[ci];
            auto wp = chunk_to_world_center(MacroCoord{}, cc);
            const WorldPosition center_wp = wp ? *wp : WorldPosition{};
            const auto geo = generation::geology::sample_geology(gctx, center_wp);
            const auto cave = generation::speleogenesis::sample_cave(gctx, center_wp, geo);
            const auto hydro = generation::hydrology::sample_hydrology(gctx, center_wp, geo, cave);
            const auto skel = generation::speleogenesis::generate_cave_skeleton(gctx.world_key, cc, cave);

            append_u32_le(sdf_buf, static_cast<std::uint32_t>(geo.rock_id));
            append_u32_le(sdf_buf, static_cast<std::uint32_t>(geo.regime));
            append_i64_le(sdf_buf, geo.magnetic_deflection_mdeg);
            append_u32_le(sdf_buf, static_cast<std::uint32_t>(cave.process));
            append_i64_le(sdf_buf, hydro.water_surface_y_mm);
            append_u32_le(sdf_buf, static_cast<std::uint32_t>(skel.nodes.size()));
            append_u32_le(sdf_buf, static_cast<std::uint32_t>(skel.edges.size()));

            const Vec3Mm origin_mm{cc.x * kChunkExtentMm, cc.y * kChunkExtentMm, cc.z * kChunkExtentMm};
            geometry::SdfGraph graph;
            geometry::SdfGraph::NodeId root = geometry::SdfGraph::kInvalidNode;
            auto merge_void = [&](geometry::SdfGraph::NodeId nid, std::int64_t blend_mm) {
                if (nid == geometry::SdfGraph::kInvalidNode) return;
                root = (root == geometry::SdfGraph::kInvalidNode)
                           ? nid
                           : (blend_mm > 0 ? graph.add_smooth_min(root, nid, blend_mm) : graph.add_union(root, nid));
            };

            // Add real speleogenesis CaveSkeleton nodes and swept passages
            for (const auto& cn : skel.nodes) {
                merge_void(graph.add_sphere(cn.pos_mm, std::max<std::int64_t>(2600LL, cn.radius_mm)), 900LL);
            }
            for (const auto& ce : skel.edges) {
                if (ce.control_points.size() >= 2u) {
                    std::vector<std::int32_t> radii(ce.control_points.size(), std::max<std::int32_t>(2000, ce.radius_mm));
                    merge_void(graph.add_sweep(ce.control_points, radii, ce.profile, true, -1400LL), 750LL);
                }
            }

            // Add real constructed space geometry: DungeonPlan in chunk 0, MinePlan in chunk 1
            if (ci == 0u) {
                const AabbMm dvol{Vec3Mm{origin_mm.x + 2500LL, origin_mm.y + 6000LL, origin_mm.z + 2500LL},
                                  Vec3Mm{origin_mm.x + 30268LL, origin_mm.y + 24000LL, origin_mm.z + 30268LL}};
                const auto dplan = generation::constructed::generate_dungeon(gctx.world_key, cc, dvol);
                append_u32_le(sdf_buf, static_cast<std::uint32_t>(dplan.rooms.size()));
                for (const auto& rm : dplan.rooms) {
                    const Vec3Mm rc{(rm.bounds.min.x + rm.bounds.max.x) / 2LL,
                                    (rm.bounds.min.y + rm.bounds.max.y) / 2LL,
                                    (rm.bounds.min.z + rm.bounds.max.z) / 2LL};
                    const Vec3Mm rh{std::max<std::int64_t>(1200LL, (rm.bounds.max.x - rm.bounds.min.x) / 2LL),
                                    std::max<std::int64_t>(1200LL, (rm.bounds.max.y - rm.bounds.min.y) / 2LL),
                                    std::max<std::int64_t>(1200LL, (rm.bounds.max.z - rm.bounds.min.z) / 2LL)};
                    merge_void(graph.add_box(rc, rh), 0LL);
                }
            } else if (ci == 1u) {
                const auto mplan = generation::constructed::plan_mine(gctx, cc, center_wp);
                append_u32_le(sdf_buf, static_cast<std::uint32_t>(mplan.haulage_drifts.size()));
                for (const auto& dr : mplan.haulage_drifts) {
                    merge_void(graph.add_capsule(dr.first, dr.second, 2400LL, 2400LL, true, dr.first.y - 1600LL,
                                                 dr.second.y - 1600LL),
                               300LL);
                }
            }

            if (root == geometry::SdfGraph::kInvalidNode) {
                root = graph.add_sphere(Vec3Mm{origin_mm.x + 16'384LL, origin_mm.y + 16'384LL, origin_mm.z + 16'384LL},
                                        5200LL);
            }

            auto chunk_sdf = [&](Vec3Mm p) noexcept -> float {
                const std::int64_t d_void_mm = graph.evaluate_mm(root, p, &gctx.world_key);
                const auto gnoise = math::grad_noise3_q16(gctx.world_key, 0xA170u, p, 4096LL);
                const std::int64_t relief_mm = (gnoise.value_q16 * 320LL) >> 16;
                const std::int64_t strata_mm = (math::sin_q16((p.y * 65536LL) / 1000LL) * 180LL) >> 16;
                // Surface Nets convention: negative = open air/void, positive = solid rock; d_void_mm < 0 inside void
                return static_cast<float>(d_void_mm + relief_mm + strata_mm) * 0.001f;
            };

            // Sample fixed 5x5x5 SDF probe lattice per chunk at exact 1 mm integer coordinates (exact IEEE-754 bits)
            for (int iz = 0; iz < 5; ++iz) {
                for (int iy = 0; iy < 5; ++iy) {
                    for (int ix = 0; ix < 5; ++ix) {
                        const Vec3Mm pt{origin_mm.x + ix * 8192LL, origin_mm.y + iy * 8192LL,
                                        origin_mm.z + iz * 8192LL};
                        append_u32_le(sdf_buf, canonical_f32_bits(chunk_sdf(pt)));
                    }
                }
            }

            for (std::uint8_t lod = 0; lod < 3u; ++lod) {
                const auto mesh = geometry::extract_chunk_surface(cc, origin_mm, lod, chunk_sdf);
                auto& b = lod_bufs[lod];
                append_u32_le(b, static_cast<std::uint32_t>(mesh.vertices.size()));
                append_u32_le(b, static_cast<std::uint32_t>(mesh.indices.size()));
                lod_verts[lod] += static_cast<std::int64_t>(mesh.vertices.size());
                lod_tris[lod] += static_cast<std::int64_t>(mesh.indices.size() / 3u);
                for (const auto& v : mesh.vertices) {
                    append_u32_le(b, canonical_f32_bits(v.x));
                    append_u32_le(b, canonical_f32_bits(v.y));
                    append_u32_le(b, canonical_f32_bits(v.z));
                    append_u32_le(b, canonical_f32_bits(v.nx));
                    append_u32_le(b, canonical_f32_bits(v.ny));
                    append_u32_le(b, canonical_f32_bits(v.nz));
                }
                for (const auto idx : mesh.indices)
                    append_u32_le(b, idx);
            }
        }

        JsonValue out = JsonValue::object();
        out["ok"] = true;
        out["command"] = "hash-geometry";
        out["chunks"] = static_cast<std::int64_t>(chunks.size());
        out["sdf_geology_hash"] = hex_encode(blake3_hash(sdf_buf));
        out["lod0_mesh_hash"] = hex_encode(blake3_hash(lod_bufs[0]));
        out["lod1_mesh_hash"] = hex_encode(blake3_hash(lod_bufs[1]));
        out["lod2_mesh_hash"] = hex_encode(blake3_hash(lod_bufs[2]));
        out["lod0_verts"] = lod_verts[0];
        out["lod1_verts"] = lod_verts[1];
        out["lod2_verts"] = lod_verts[2];
        out["lod0_tris"] = lod_tris[0];
        out["lod1_tris"] = lod_tris[1];
        out["lod2_tris"] = lod_tris[2];
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "stats") {
        if (!world_path.empty()) {
            auto sc = persistence::SaveContainer::open_existing(world_path);
            if (!sc) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = sc.error().message;
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
            auto lw = sc->load_world_snapshot();
            if (!lw) return 1;
            JsonValue out = lw->summarize_canonical();
            out["ok"] = true;
            out["command"] = "stats";
            out["checkpoint_hash"] = hex_encode(sc->world_checkpoint_hash());
            std::cout << out.to_canonical_json() << "\n";
            return 0;
        }
        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "stats";
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "region") {
        const auto chunk_res = args.try_get_chunk({0, 0, 0});
        if (!chunk_res) return emit_cli_error(chunk_res.error().message);
        const std::int64_t cx = chunk_res->x;
        const std::int64_t cy = chunk_res->y;
        const std::int64_t cz = chunk_res->z;
        generation::geology::GeologyContext gctx{};
        gctx.world_key = derive_world_key(seed);
        auto wp = chunk_to_world_center(MacroCoord{}, ChunkCoord3D{cx, cy, cz});
        const auto geo = generation::geology::sample_geology(gctx, wp ? *wp : WorldPosition{});
        const auto cave = generation::speleogenesis::sample_cave(gctx, wp ? *wp : WorldPosition{}, geo);
        JsonValue out = JsonValue::object();
        out["ok"] = true;
        out["command"] = "region";
        out["cx"] = cx;
        out["cy"] = cy;
        out["cz"] = cz;
        out["rock"] = std::string(generation::geology::rock_unit_by_id(geo.rock_id).logical_id);
        out["regime"] = generation::geology::depth_regime_name(geo.regime);
        out["cave_process"] = cave.component_id;
        out["ore"] = std::string(geo.ore.logical_id);
        out["mag_deflection_mdeg"] = static_cast<std::int64_t>(geo.magnetic_deflection_mdeg);
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "audit") {
        JsonValue out = tools::run_conformance_audit();
        out["command"] = "audit";
        std::cout << out.to_canonical_json() << "\n";
        return out["ok"].as_bool() ? 0 : 1;
    }

    if (cmd == "record") {
        const auto years_res = args.try_get_i64("years", 200);
        if (!years_res || *years_res < 1 || *years_res > 100'000) {
            return emit_cli_error(!years_res ? years_res.error().message : "years must be in 1..100000");
        }
        const auto ticks_res = args.try_get_i64("ticks", 20);
        if (!ticks_res || *ticks_res < 4 || *ticks_res > 1'000'000) {
            return emit_cli_error(!ticks_res ? ticks_res.error().message : "ticks must be in 4..1000000");
        }
        const std::uint32_t years = static_cast<std::uint32_t>(*years_res);
        const std::int64_t ticks = *ticks_res;
        const std::string out_path = args.get("out", args.get("file", ""));

        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, years);

        simulation::ClockSession clock(simulation::ClockDriverKind::RealTime, 50);
        std::vector<simulation::ReplayCheckpoint> cps;
        for (std::int64_t step = 0; step < ticks; ++step) {
            if (step == 1) {
                clock.record_and_apply(w, {w.Omega.now, "craft", 0, 0, 0, 0, {}, ""});
                clock.record_and_apply(
                    w, {w.Omega.now, "player_state", 16384, 12320, 15200, (95LL << 16) | (1LL << 8) | 0LL, {}, ""});
            } else if (step == ticks / 2) {
                clock.record_and_apply(w, {w.Omega.now, "craft", 0, 2, 0, 0, {}, ""});
                clock.record_and_apply(w, {w.Omega.now, "blaze", 14800, 12600, 16000, 0, {0, 0, 0}, "ARROW_N"});
                clock.record_and_apply(w, {w.Omega.now, "excavate", 18000, 12400, 15000, 1100, {0, 0, 0}, ""});
            } else if (step + 1 == ticks) {
                clock.record_and_apply(w, {w.Omega.now, "sluice", 0, 32768, 0, 0, {}, ""});
                clock.record_and_apply(
                    w, {w.Omega.now, "player_state", 16384, 12320, 12100, (92LL << 16) | (1LL << 8) | 1LL, {}, ""});
            }
            if (step > 0 && (step % 5) == 0) {
                cps.push_back(simulation::ReplayCheckpoint{w.Omega.now, w.compute_authoritative_hash()});
            }
            simulation::step_world_tick(w, 50);
        }

        simulation::ReplaySession sess{};
        sess.master_seed = seed;
        sess.preset_id = preset;
        sess.history_years = years;
        sess.fixed_step_ms = 50;
        sess.end_tick = w.Omega.now;
        sess.identity_hash = w.Omega.rules.identity_hash;
        sess.gameplay_hash = w.Omega.rules.gameplay_hash;
        sess.expected_final_hash = w.compute_authoritative_hash();
        sess.commands = clock.recorded_log();
        sess.checkpoints = std::move(cps);

        Blake3Hash checksum{};
        if (!out_path.empty()) {
            if (!sess.save_to_file(out_path, &checksum)) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = "failed to write replay session file: " + out_path;
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
        } else {
            (void)sess.to_canonical_json_checksummed(&checksum);
        }

        JsonValue out = w.summarize_canonical();
        out["ok"] = true;
        out["command"] = "record";
        out["commands_recorded"] = static_cast<std::int64_t>(sess.commands.size());
        out["checkpoints_recorded"] = static_cast<std::int64_t>(sess.checkpoints.size());
        out["session_blake3"] = hex_encode(checksum);
        if (!out_path.empty()) out["file"] = out_path;
        std::cout << out.to_canonical_json() << "\n";
        return 0;
    }

    if (cmd == "replay") {
        const std::string replay_file = args.get("file", "");
        if (!replay_file.empty()) {
            auto loaded = simulation::ReplaySession::load_from_file(replay_file);
            if (!loaded) {
                JsonValue err = JsonValue::object();
                err["ok"] = false;
                err["error"] = loaded.error().message;
                std::cout << err.to_canonical_json() << "\n";
                return 1;
            }
            auto ver = simulation::run_verified_replay(*loaded);
            JsonValue out = ver.final_world.summarize_canonical();
            out["ok"] = ver.ok;
            out["command"] = "replay";
            out["verified_hash_match"] = ver.ok;
            out["expected_final_hash"] = hex_encode(ver.expected_final_hash);
            out["commands_applied"] = static_cast<std::int64_t>(ver.commands_applied);
            out["checkpoints_verified"] = static_cast<std::int64_t>(ver.checkpoints_verified);
            out["steps_executed"] = static_cast<std::int64_t>(ver.steps_executed);
            if (!ver.ok) out["error"] = ver.error;
            std::cout << out.to_canonical_json() << "\n";
            return ver.ok ? 0 : 1;
        }

        world::World w = world::World::create(seed, *rules);
        simulation::run_world_genesis(w, 200u);
        simulation::ClockSession clock(simulation::ClockDriverKind::Replay, 50);
        clock.set_replay_log({
            {WorldTime{100}, "craft", 0, 0, 0, 0, {}, ""},
            {WorldTime{250}, "craft", 0, 2, 0, 0, {}, ""},
        });
        clock.advance_replay_to(w, WorldTime{500});

        // Verify checksummed canonical JSON round-trip determinism inline
        simulation::ReplaySession sess{};
        sess.master_seed = seed;
        sess.preset_id = preset;
        sess.history_years = 200u;
        sess.fixed_step_ms = 50;
        sess.end_tick = WorldTime{500};
        sess.identity_hash = w.Omega.rules.identity_hash;
        sess.gameplay_hash = w.Omega.rules.gameplay_hash;
        sess.expected_final_hash = w.compute_authoritative_hash();
        sess.commands = clock.recorded_log();
        const auto rt = simulation::ReplaySession::from_json_verified(sess.to_canonical_json_checksummed());
        const bool rt_ok = rt.has_value() && simulation::run_verified_replay(*rt).ok;

        JsonValue out = w.summarize_canonical();
        out["ok"] = rt_ok;
        out["command"] = "replay";
        out["crafted"] = w.Xi.total_crafted_recipes;
        out["verified_hash_match"] = rt_ok;
        std::cout << out.to_canonical_json() << "\n";
        return rt_ok ? 0 : 1;
    }

    JsonValue err = JsonValue::object();
    err["ok"] = false;
    err["error"] = "unknown command: " + cmd;
    std::cout << err.to_canonical_json() << "\n";
    return 2;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return 1;
} catch (...) {
    std::fputs("fatal: unknown exception\n", stderr);
    return 1;
}
