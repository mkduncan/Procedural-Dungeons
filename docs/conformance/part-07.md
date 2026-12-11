# Part 07 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §7.1 Sparse Volumetric Page Table & Certified SDF Bricks (`L2_geometry`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `7.1-R1` | `§7.1` | Solid-negative `SdfGraph` (`D < 0` solid), 7 analytic primitives, zero-alloc Bishop-frame `SweepOp`, `WarpOp` Lipschitz step factor | `libs/L2_geometry/include/islwe/geometry/sdf_graph.hpp`, `src/sdf_graph.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `gate_3` (`3.1–3.14, 3.29`) in 11/11 CI, reached in `islwe_game`/`islwe_headless` | `verified` |
| `7.1-R2` | `§7.1` | Conservative AABB pruning across all binary/smooth CSG ops (`Subtract`, `SmoothMax`, `ChamferMin`) and `SmoothMax`/`WarpOp` runtime reach | `libs/L2_geometry/src/sdf_graph.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `gate_3` (`3.32.A`: bit-identical pruned vs unpruned `Subtract`/`SmoothMax`/`ChamferMin`/`SmoothMin` + live `ChunkPlan::csg_graph` `SmoothMax`/`Warp` reachability) | `verified` |
| `7.1-R3` | `§7.1` | Sparse `16×16×16` (`128 mm`) bricks: interval/Lipschitz `ConstantSolid`/`ConstantVoid` certification & compacted `VoxelBrick` persistence for `> 64` `Dcal` edits | `libs/L2_geometry/src/sparse_volume.cpp`, `libs/L8_runtime/src/infinite_world_meshing.cpp`, `libs/L4_persistence/src/container_v2.cpp` | Certified bricks in `build_chunk_mesh`/`extract_chunk_raw_surface`/`extract_hero_lod_region`, `compact_chunk_deltas` + `"SBK3"` V3 `DeltaArchive` persistence (`gate_3` `3.32.B` + `gate_6` `SBK3` round-trip) | `verified` |

## §7.2 6-Face Haloed Asymptotic-Decider QEF Dual-Feature Surface Extraction (`ALG-MESH-DUAL-CONTOUR-v3`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `7.2-R1` | `§7.2` | 2-cell halo (`256 mm` `HeroLOD`, `1,024 mm` `LOD0`, `2,048 mm` `LOD1`), `0 ULP` seams, no uncertified interior skipping | `libs/L2_geometry/src/surface_nets.cpp`, `libs/L8_runtime/src/infinite_world_meshing.cpp`, `libs/L8_runtime/include/infinite_world_internal.hpp` | `extract_hero_lod_region` wired in runtime & `islwe_headless audit`, certified brick skipping (`0` ULP drift vs unskipped), `120×` seam check across all 6 faces, & `ChunkEvalAccelerator::brick_interval_mm()` soundness (`gate_3` `3.32.C`) | `verified` |
| `7.2-R2` | `§7.2` | `CanonicalEdgeKey` 12-step bisection, central-diff outward normal, 12-sweep Jacobi QEF (`rank_eps`, Tikhonov `0.08`), `[2 mm, Delta_mm - 2 mm]³` snap, `orient3d_mm` diagonal tie-break | `libs/L2_geometry/include/islwe/geometry/surface_nets.hpp`, `src/surface_nets.cpp` | `gate_3` (`3.30`) in 11/11 CI, reached via `extract_chunk_surface` in `islwe_game`/`islwe_headless` | `verified` |
| `7.2-R3` | `§7.2` | Exact bilinear Asymptotic Decider (`d00*d11` vs `d10*d01`) and saddle-through-saddle 2-manifold fan | `libs/L2_geometry/src/surface_nets.cpp`, `tests/islwe_tests/gate_3_sdf_surfacenets.cpp` | `gate_3` (`3.32.D`) guards both Asymptotic Decider branches (`checkerboard_faces > 0`, `multi_component_cells > 0`), `saddle_pinch_fans > 0`, & `0` manifold/self-intersection faults | `verified` |
| `7.2-R4` | `§7.2` | Conservative Enclosure & Portal Leak Verifier (`UNI-MESH-001..004`) active in runtime/audit & guarding thin walls and self-intersections | `libs/L2_geometry/src/mesh_verifier.cpp`, `libs/L7_tools_common/src/tools_common.cpp`, `apps/islwe_headless/main.cpp`, `tests/islwe_tests/gate_3_sdf_surfacenets.cpp` | Active in `islwe_headless audit` (`LOD0` + `HeroLOD`), `HeroLOD` `512 mm` thin-wall `2`-shell check, `UNI-MESH-003` piercing/coplanar/`>100k`-tri negative checks, & `300`-voxel enclosure (`gate_3` `3.32.E`) | `verified` |

## §7.3 Hierarchical GPU Cluster DAG Virtual Geometry (`L2_geometry` + `meshoptimizer`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `7.3-R1` | `§7.3` | Ring-1 `meshoptimizer v1.3` vendored, built with strict FP, strictly isolated to `L2_geometry` | `third_party/third_party.lock.toml`, `third_party/CMakeLists.txt`, `cmake/VerifyLayering.cmake` | `VerifyLayering.cmake` + `VerifyDependencyLock.cmake` in 11/11 CI (`third_party/CMakeLists.txt` FP flag parity tracked in `2.1-R2`) | `verified` |
| `7.3-R2` | `§7.3` | `<=64v/<=124t` meshlets, `meshopt_partitionClusters` grouping, monotone QEM Cluster DAG, Region merge up to `4.194 km`, crack-free cut, 64-bit VisBuffer packing | `libs/L2_geometry/include/islwe/geometry/cluster_dag.hpp`, `src/cluster_dag.cpp` | **0 references outside `L2_geometry` and `gate_3`**; `merge_chunk_dags_to_region_dag` rebuilds from leaf tris (won't scale to `128³` chunks); `PortalBulkheadCap` still active in `L8_runtime` (Phase 10) | `open` |
| `7.3-R3` | `§7.3` | Separate conservative collision proxy (`LOD0` collision mesh / `128 mm` SDF + conservative frontier barrier) fed to `R4` `JoltPhysics` | `libs/L4_physics/`, `libs/L8_runtime/src/infinite_world_physics.cpp` | `JoltPhysics` not vendored; runtime collision calls synchronous `eval_collision_sdf_mm` rather than `LOD0` Jolt static proxy + frontier solid barriers (Phase 5 / Phase 7) | `open` |

## §7.4 Asynchronous 3D Volumetric Streamer, Residency Shells & `ChunkPlan` (`L8_runtime`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `7.4-R1` | `§7.4` | Residency shells (`3×3×3` `LOD0`, `5×5×5` `LOD1` sightline-filtered, `7×7×7` `LOD2`), `A0–A3` budgets (`48/256..256/768`), strict `LOD2 -> LOD1 -> LOD0` eviction, async `ChunkPlan` off main thread, `commit_barrier <= 2.0 ms p99` | `libs/L3_world/src/stream_director.cpp`, `libs/L8_runtime/src/infinite_world_meshing.cpp`, `libs/L1_config/src/config.cpp`, `apps/islwe_game/game_cli_modes.cpp` | `gate_3` (`3.32.F`: `A0–A3` budgets, portal-BFS `LOD1`, `7×7×7` `LOD2`, `LOD2->LOD1->LOD0` eviction order, `0` main-thread plan/mesh stalls, `commit_barrier <= 2.0 ms`) & `islwe_game --verify-budgets` | `verified` |
| `7.4-R2` | `§7.4` | `ChunkPlan` causal SDF composition (`1250/1150/850 mm` `smax`, `+3.2 m` halo, `[-2400, +3200] mm` early-out, `Dcal` edits before early-out/relief, speleothem union, no hardcoded origin archetypes) | `libs/L8_runtime/src/infinite_world_planning.cpp`, `include/infinite_world_internal.hpp`, `src/infinite_world_meshing.cpp` | `gate_3` (`3.32.G`: all 9 causal `ChunkArchetype`s, pre-relief edit composition, solid speleothem SDF union, `1250/1150/850 mm` `smax` & `[-2.4, +3.2] m` early-out) | `verified` |
