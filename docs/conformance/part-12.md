# Part 12 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.13`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.13`).

## §12.1 Six-Mode Millimetre Character Controller, Siphon Diving & Thermoregulation (`L4_physics`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.1-R1` | `§12.1` | 6-mode mm controller (`Stand`, `Crouch`, `Crawl` `680 mm` breathing `Zone 0`, `Climb`/`Mantle` `250 ms`, `Swim`, `SubmergedDive` air-bell `O2` & `< 0.6 m` silt-out), `IceCave` `mu = 0.08` sliding, `mK` thermoregulation | `libs/L4_physics/src/physics.cpp`, `libs/L8_runtime/src/infinite_world_physics.cpp` | Baseline 6-mode controller, `body_temp_mK`, & Coulomb `surface_friction_mu_q16` (`5,243 = 0.08`) ice sliding exist (`gate_4` `4.24F`), while Jolt character controller integration, full siphon air-bell/silt-out coupling, and remaining Phase 5/7 mechanics remain open (`Phase 5` / `Phase 7`) | `open` |
| `12.1-R2a` | `§12.1` | Item 8: a bite that the player survives adds `4,800 mm/s`, horizontally away from the predator, to the player's own movement | `libs/L8_runtime/src/infinite_world_entities.cpp`, `libs/L4_physics/src/physics.cpp` (`push_character`) | `gate_3` `3.32g` (a spider's bite moves the player at least `0.3 m` on level ground), `gate_4` `4.25 H` (adds up with walking) | `verified` |
| `12.1-R2b` | `§12.1` | Item 8: friction brakes the push by `mu * g` (`mu = 0.70` dry rock, `mu = 0.08` ice) | `libs/L4_physics/src/physics.cpp` (`move_character`) | `gate_4` `4.25 H` (exactly `1,626 mm` on rock; on ice exactly as far as a body that ran at the same speed) | `verified` |
| `12.1-R2c` | `§12.1` | Item 8: a wall ends the push on the axis it blocks and is never passed; `Mantle`, free flight, respawn, placement and loading end it | `libs/L4_physics/src/physics.cpp`, `libs/L8_runtime/src/infinite_world_{physics,meshing}.cpp` | `gate_3` `3.32g` (`0.2 m` wall `0.6 m` behind the player; loading, respawn), `gate_4` `4.25 H` (wall, `Mantle`, free flight) | `verified` |
| `12.1-R2d` | `§12.1` | Item 8: firedamp deflagration within `10 m` on a clear line throws a surviving player at `min(6,000, 12,000 / d) mm/s` via `push_character` (blocked by walls), and an active sluice surge adds a water current in `step_fps_controller` | `libs/L8_runtime/src/infinite_world_{entities,physics}.cpp`, `libs/L4_physics/src/physics.cpp` | `gate_4` `4.41` (sluice surge current) & `4.42` (firedamp 6 m/s cap, dry-rock slide, wall block, back wall) — awaiting CI pass on this commit | `open` |

## §12.2 Living `R4` Character & Creature Animation (Skeletal Skinning, Terrain IK, Motion Blending & Jolt Ragdoll)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.2-R1` | `§12.2` | 4-bone LBS/dual-quat skinning (`sum == 65535`) with pose LOD (`60/20 Hz`) & TAAU prev-frame motion vectors, 2-bone terrain IK vs `LOD0` collider, locomotion blending & Jolt ragdoll transitions (`PhysicsSemanticCommit`) | `libs/L5_media/src/geometry_assets.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_7` verifies bone weight sums on static rigs; runtime poses remain mostly rigid, no terrain IK, no prev-frame skinned motion vectors, no Jolt ragdoll (Phase 7) | `open` |

## §12.3 Diegetic Surveying, Echolocation, Non-Cheating Return Beacon & 4-Tier `Recast/Detour` + 3D Navigation

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.3-R1` | `§12.3` | Diegetic tools (survey hammer `<= 1 mm` echo tap & `< 1.8 m` hollow-wall drumminess, chalk blazes, `100 m` XPBD piton reel, gyro transit, explored-only return beacon) | `libs/L8_runtime/src/infinite_world_interactions.cpp`, `libs/L5_simulation/src/living_world.cpp`, `apps/islwe_game/` | Baseline tools + `"hammer_tap"` / `"toggle_beacon"` in `ISLWE-REPLAY-V3` pass `gate_5` (PR #28); XPBD reel/echo refinement remain open (Phase 7) | `open` |
| `12.3-R2a` | `§12.3` | Tiers 0–2 (`ALG-NAV-HIER-ASTAR-v3`): macro, region and district graph over the passages of `Gamma_N`, cost `10`/`14`, ties `(f, g, ChunkCoord3D)`, for creatures and the return beacon | `libs/L4_navigation/src/hier_graph.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | All three levels against a flood over the same passages in `gate_4` `4.25`; creatures (`gate_3` `3.32i`) and the beacon use it. No way that the game asks for is long enough for the two upper levels (Phase 6) | `open` |
| `12.3-R2b` | `§12.3` | Caravans and rescue parties travel by routes of `ALG-NAV-HIER-ASTAR-v3` | `libs/L5_simulation/src/living_world.cpp` | They move from chunk to chunk of a fixed list, whether or not a way leads there (Phase 6) | `open` |
| `12.3-R2c` | `§12.3` | `§12.3.1`: Tier 3 multi-layer walking tiles by vendored `Recast/Detour` under `RecastReferenceProfileV3` (`ALG-NAV-WALK-RECAST-v3`) | None | Not vendored (Phase 6) | `open` |
| `12.3-R2d` | `§12.3` | Tier 3 through water and air (`ALG-NAV-VOLUME-SPARSE3D-v3`): octree with leaves of `512 mm`, `14` moves on the ground, `26` neighbours in the volume, crawling at `680 mm`; used by fish, bats and divers | `libs/L4_navigation/src/sparse_volume_tree.cpp`, `src/navigation.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_4` `4.25` against a flood over the same moves; fish, salamanders and bats use it (`gate_5` `5.1b`). Nobody in the game dives through a siphon yet (Phase 6) | `open` |
| `12.3-R2e` | `§12.3` | Deterministic avoidance between creatures (`ALG-CROWD-ORCA-v3`) | None | Unimplemented (Phase 7) | `open` |
