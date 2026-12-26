# Part 12 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.10`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.10`).

## §12.1 Six-Mode Millimetre Character Controller, Siphon Diving & Thermoregulation (`L4_physics`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.1-R1` | `§12.1` | 6-mode mm controller (`Stand`, `Crouch`, `Crawl` `680 mm` breathing `Zone 0`, `Climb`/`Mantle` `250 ms`, `Swim`, `SubmergedDive` air-bell `O2` & `< 0.6 m` silt-out), `IceCave` `mu = 0.08` sliding, `mK` thermoregulation | `libs/L4_physics/src/physics.cpp`, `libs/L8_runtime/src/infinite_world_physics.cpp` | Baseline 6-mode controller, `body_temp_mK`, & Coulomb `surface_friction_mu_q16` (`5,243 = 0.08`) ice sliding exist (`gate_4` `4.24F`), while Jolt character controller integration, full siphon air-bell/silt-out coupling, and remaining Phase 5/7 mechanics remain open (`Phase 5` / `Phase 7`) | `open` |
| `12.1-R2a` | `§12.1` | Item 8: a bite that the player survives adds `4,800 mm/s`, horizontally away from the predator, to the player's own movement | `libs/L8_runtime/src/infinite_world_entities.cpp`, `libs/L4_physics/src/physics.cpp` (`push_character`) | `gate_3` `3.32g` (a spider's bite moves the player at least `0.3 m` on level ground), `gate_4` `4.25 H` (adds up with walking) | `verified` |
| `12.1-R2b` | `§12.1` | Item 8: friction brakes the push by `mu * g` (`mu = 0.70` dry rock, `mu = 0.08` ice) | `libs/L4_physics/src/physics.cpp` (`move_character`) | `gate_4` `4.25 H` (exactly `1,626 mm` on rock; on ice exactly as far as a body that ran at the same speed) | `verified` |
| `12.1-R2c` | `§12.1` | Item 8: a wall ends the push on the axis it blocks and is never passed; `Mantle`, free flight, respawn, placement and loading end it | `libs/L4_physics/src/physics.cpp`, `libs/L8_runtime/src/infinite_world_{physics,meshing}.cpp` | `gate_3` `3.32g` (`0.2 m` wall `0.6 m` behind the player; loading, travel, respawn), `gate_4` `4.25 H` (wall, `Mantle`, free flight) | `verified` |

## §12.2 Living `R4` Character & Creature Animation (Skeletal Skinning, Terrain IK, Motion Blending & Jolt Ragdoll)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.2-R1` | `§12.2` | 4-bone LBS/dual-quat skinning (`sum == 65535`) with pose LOD (`60/20 Hz`) & TAAU prev-frame motion vectors, 2-bone terrain IK vs `LOD0` collider, locomotion blending & Jolt ragdoll transitions (`PhysicsSemanticCommit`) | `libs/L5_media/src/geometry_assets.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `gate_7` verifies bone weight sums on static rigs; runtime poses remain mostly rigid, no terrain IK, no prev-frame skinned motion vectors, no Jolt ragdoll (Phase 7) | `open` |

## §12.3 Diegetic Surveying, Echolocation, Non-Cheating Return Beacon & 4-Tier `Recast/Detour` + 3D Navigation

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `12.3-R1` | `§12.3` | Diegetic tools (survey hammer `<= 1 mm` echo tap & `< 1.8 m` hollow-wall drumminess, chalk blazes, `100 m` XPBD piton reel, gyro transit, explored-only return beacon) | `libs/L8_runtime/src/infinite_world_interactions.cpp`, `libs/L5_simulation/src/living_world.cpp`, `apps/islwe_game/` | Baseline tools + `"hammer_tap"` / `"toggle_beacon"` in `ISLWE-REPLAY-V3` pass `gate_5` (PR #28); XPBD reel/echo refinement remain open (Phase 7) | `open` |
| `12.3-R2` | `§12.3` | `§12.3`, `§12.3.1`: 4-tier navigation (`ALG-NAV-HIER-ASTAR-v3` 3-tier `Macro->Region->District` over `Gamma_N`, vendored `Recast/Detour` `RecastReferenceProfileV3` multi-layer tiles, `ALG-NAV-VOLUME-SPARSE3D-v3` `512 mm` octree 14/26-move + `680 mm` crawl + no underwater `Fly`, `ALG-CROWD-ORCA-v3`) | `libs/L4_navigation/include/islwe/navigation/navigation.hpp`, `src/navigation.cpp`, `libs/L8_runtime/src/infinite_world_entities.cpp` | `Recast/Detour`, `RecastReferenceProfileV3`, `ORCA`, 3-tier macro/region/district graph, `Gamma_N` wiring, sparse octree, and `26`-neighbor volume mode unimplemented; runtime never pathfinds swim/fly creatures; `Fly` allowed underwater; `gate_4` tests `600 mm` crawl (< `680 mm`); tie-breaks untested (Phase 6–7) | `open` |
