# Mandatory Pre-Release Phase-Exit Audit — `v3.3.0` (Phase 5)

- **Audit ID:** `AUD-EXIT-P5`
- **Scope:** Requirement-by-requirement read-only audit of every Phase 5 normative clause in `SPECIFICATION.md` (`ISLWE-MONO-SPEC-3.0`, version `3.0.9`, Appendix B `Open items: 0`), `docs/conformance/part-08.md` (`20` rows), `docs/conformance/part-09.md` (`31` rows), and the 4 Phase 5 scenes (`S05`, `S07`, `S08`, `S09` in `part-16.md`), cross-checked against shipping entry points (`islwe_game`, `islwe_headless`), source files, and CI tests.
- **Date:** `2026-12-22 UTC`
- **Automated checks:** `python scripts/verify_doc_counts.py`, `python scripts/sync_spec.py --check`, `python scripts/check_test_search_loops.py`, and Gate 4 `4.37(c)` voxel-sampling revert proof.

## Headline Verdict
- **`1` previously-`verified` parent row reverted (`§9.2` -> `open`); `4` honest splits/rows added (`8.1-R2e2` `open` Ph 9 audio consumer, `9.2-R1f2` `open` Ph 6–7/9 Jolt blast & `Psi` shockwave consumers, `9.2-R1i` `open` Ph 7 pick-on-pyrite ignition, and `9.3-R2e` `open` Ph 6–7 no-op `SemanticEventKind` consumers in `rock_mechanics.cpp:371-376`).**
- **Ledger rollup (`121` parent units):** **`6` `verified`** (`§3.3`, `§8.2`, `§9.1`, `§14.5`, `GATE-1`, `ALG-ENCOUNTER-NWAY-v3`), **`0` `implemented`**, **`109` `open`**, **`3` `hardware-gated`**, **`3` `deferred`**.
- **Requirement-line counts (`452` total across `part-01.md`..`part-16.md`):** **`243` `verified`**, **`197` `open`**, **`9` `deferred`**, **`3` `hardware-gated`**, with **`0` unassigned `open` lines**.
- **Spec-vs-code note:** `libs/L5_simulation/src/hydro_gas_fire.cpp:2909` carries an outdated comment `1/(1 + 4*Ri)`, while line `2910` implements the exact `§9.1` formula `1/(1 + 4*max(0, Ri - 0.25))`.

## Part 8 Walk (`§8.1`–`§8.2`, `20` lines: `18` `verified`, `2` `open`)

| Req ID | Requirement Summary | Source (`file:line`) | Guarding Test | Shipping Reachability | Verdict |
|---|---|---|---|---|---|
| `8.1-R1a` | `sphere_capacity_mL` `WideInt128` (`>= 1,000,000 mm` clamp) | `hydrology.cpp:47` | `gate_4` `AP4-E2`, `4.34(a)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R1b` | 4-pass snapshot-simultaneous `step_hydrology`, 5 edge models, `isqrt64` | `hydro_gas_fire.cpp:575-700` | `gate_4` `4.34(a)-(d)`, `gate_5`, `gate_6` `6.Y` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R1c` | Sealed Boyle's-law air-bell pressure & back-pressure halt | `hydro_gas_fire.cpp:214-256,602,705,886` | `gate_4` `AP4-B3`, `4.34(c)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R1d` | Proportional donor scaling in ascending `ConnectionId` order | `hydro_gas_fire.cpp:575-890` | `gate_4` `4.34(b)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R1e` | `0 mL` closed-basin drift + `UPGX`/`FluxReceipt` (`1T == 4T`) | `hydro_gas_fire.cpp:575-890` | `gate_4` `4.34(d)`, `4.36(a)`, `4.38(a)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2a` | `F2` `32×32` `FlashFloodGrid` `W5EX` tag `1` (`hu_mm2_s`, `hv_mm2_s`) | `hydro_gas_fire.cpp:1230`, `container_v2.cpp` | `gate_4` `4.34(e)`, `gate_6` `6.Y` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2b` | Audusse hydrostatic lake-at-rest reconstruction | `hydro_gas_fire.cpp:1128-1162,1488` | `gate_4` `4.34(e)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2c` | HLL Riemann fluxes, Manning `n=0.035`, CFL `<= 0.45` | `hydro_gas_fire.cpp:1266,1544` | `gate_4` `4.34(e)-(f)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2d` | Cross-chunk `F2-SPILL`/`F2-DRAIN` `FluxReceipt`s (`1T == 4T`) | `hydro_gas_fire.cpp:1230-1660` | `gate_4` `4.34(f)`, `4.36(a)`, `4.38(a)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2e1` | Surge extinguishes floor flames + `Psi::steam_hiss_this_tick` flag emission | `hydro_gas_fire.cpp:1254,1664` | `gate_4` `4.34(g)` | `step_world_tick` Stage 5 | `verified` |
| `8.1-R2e2` | Shipped audio playback reading `Psi::steam_hiss_this_tick` | *(absent)* | *(none)* | `0` readers in `apps/` or `L6_audio` | `open` (**Phase 9**) |
| `8.1-R2f` | Quadratic hydrodynamic drag on Jolt rigid bodies | `hydro_gas_fire.cpp:1052`, `jolt_adapter.cpp` | `gate_4` `4.34(h)`, `4.38(a)` | `islwe_headless simulate-heavy` | `verified` |
| `8.1-R3` | `F3` local 3D APIC/FLIP (`LocalPhysical` presentation only) | *(absent)* | *(none)* | — | `open` (**Phase 11**) |
| `8.2-R1a` | Pyrite oxidation `O2` (`15 µmol/unit`), `pH_q8` floor `563` | `hydro_gas_fire.cpp:2211-2284` | `gate_4` `4.35(a)` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R1b` | Proportional `mg` advection (`0 mg` drift) + `W5EX` tag `2` | `hydro_gas_fire.cpp:872,2211-2360`, `container_v2.cpp` | `gate_4` `4.35(b)`, `gate_6` `6.Y` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R1c` | Exothermic heat, `yellowboy` `M`, `6x` `Rho` corrosion | `hydro_gas_fire.cpp:2365-2369`, `living_world.cpp` | `gate_4` `AP4-E9`, `2.19`, `4.35(a)` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R2a` | `334,000 mJ/mL` latent heat across `273,150 mK` | `hydro_gas_fire.cpp:2418` | `gate_4` `4.35(c)`, `4.38(d)` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R2b` | Exact `1 mL <-> 1,000 mg` mass transfer (`0 mg` drift) | `hydro_gas_fire.cpp:2418`, `container_v2.cpp` | `gate_4` `4.35(c)-(d)`, `gate_6` `6.Y` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R2c` | Cyclic `Rho` freeze-thaw `GSI -2` (floor `>= 15`) | `hydro_gas_fire.cpp:2418`, `rock_mechanics.cpp` | `gate_4` `4.35(d)`, `4.38(d)` | `step_world_tick` Stage 6 | `verified` |
| `8.2-R2d` | `1T == 4T` parallel dispatch (`n >= 64`) freeze-thaw | `hydro_gas_fire.cpp:2418` | `gate_5` `5.15` | `islwe_headless simulate-heavy` | `verified` |

## Part 9 Walk (`§9.1`–`§9.3`, `31` lines: `25` `verified`, `6` `open`)

| Req ID | Requirement Summary | Source (`file:line`) | Guarding Test | Shipping Reachability | Verdict |
|---|---|---|---|---|---|
| `9.1-R1a` | Fixed 8-species slot order & centi-molar mass table | `hydro_gas_fire.cpp:16-25`, `hydrology.cpp:85-86` | `gate_4` `2.17`, `4.36(b)` | `step_world_tick` Stage 6 | `verified` |
| `9.1-R1b` | `16×3×16` `SpatialGasGrid` 6-face `FluxReceipt`s (`W5EX` tag `3`) | `hydro_gas_fire.cpp:1769`, `container_v2.cpp`, `living_world.cpp` | `gate_4` `4.36(b)`, `gate_5` `5.15`, `5.18`, `gate_6` `6.Y` | `step_world_tick` Stage 6 | `verified` |

> **Post-Item-4 note on `9.1-R1b` (`5a99842`):** A 60-second packaged moving walk across 3 chunks exposed a real `R0 <-> R4` `SpatialGasGrid` `ConservationGate` abort (`E_GATE_NEG_BAL`) on chunk demotion/re-promotion. Fixed with real `gas_grid_flux_owner` / `hydro_chamber_flux_owner`, 3-zone sums, conserved `grid_heat`, and post-genesis `R4-GAS-IN`/`R4-HEAT-IN`/`R4-HEAT-EXO` receipts (`0/70` golden hash drift); verified by `gate_5` `5.18A`/`5.18B` (`526/526`) and revert-proof `ACCEPT-143` (`51039223448`, `3/3` kills).
| `9.1-R2a` | Buoyancy (`N2`/`O2` exempt; `H2O_vapor` up, `Radon_Spores` down) | `hydro_gas_fire.cpp:1821,2665,2897` | `gate_4` `2.17`, `4.36(b)` | `step_world_tick` Stage 6 | `verified` |
| `9.1-R2b` | `Re > 2,300` shear mixing, `1/(1 + 4*max(0, Ri - 0.25))` damping | `hydro_gas_fire.cpp:2909-2910` | `gate_4` `4.36(c)` | `step_world_tick` Stage 6 | `verified` |
| `9.1-R2c` | `±180 Pa` barometric tide (`mod 411,775`) | `hydro_gas_fire.cpp` | `gate_4` `4.36(c)` | `step_world_tick` Stage 6 | `verified` |
| `9.1-R2d` | Chimney buoyancy `floor((T_K - 286)*dz_m/25)` | `hydro_gas_fire.cpp` | `gate_4` `4.36(c)` | `step_world_tick` Stage 6 | `verified` |
| `9.1-R2e` | `Psi` Helmholtz whistle (`v >= 1.5 m/s`) & scent advection | `hydro_gas_fire.cpp`, `apps/islwe_game/main.cpp` | `gate_4` `4.36(c)` | `islwe_game` audio | `verified` |
| `9.2-R1a` | Ignition/extinguishment (`520 K`, `900 K`, `< 12.0% O2`) | `hydro_gas_fire.cpp:3127` | `gate_4` `4.36(e)` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1b` | `0-µmol`/`0-mJ` standard combustion (`90/8/rem`) | `hydro_gas_fire.cpp:3127` | `gate_4` `4.36(e)` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1c` | Exact thermal energy `E = C*T_mK + rem_mJ` (`W5EX` tag `3`) | `hydro_gas_fire.cpp:2953`, `container_v2.cpp` | `gate_4` `4.36(e)`, `gate_6` `6.Y` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1d` | Wall conduction PDE (`k_rock=2,800`, `k_ice=2,200`, `1T == 4T`) | `hydro_gas_fire.cpp:2953-3055` | `gate_4` `4.36(e)`, `gate_5` `5.15` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1e` | `5.0%–15.0% CH4` deflagration (`+240 kPa`, `+850 K`, `GSI -10`) | `hydro_gas_fire.cpp:3232-3262` | `gate_4` `4.36(e)`, `4.38(c)` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1f1` | Multi-hop `Gamma_G` shockwave (`<= 4` hops, closed-door block, `Psi` flag) | `hydro_gas_fire.cpp:3250,3333` | `gate_4` `4.36(e)`, `4.38(c)` | `step_world_tick` Stage 6 | `verified` |
| `9.2-R1f2` | Runtime wiring of `apply_firedamp_blasts_to_jolt_bodies` & `Psi::blast_shockwave_this_tick` consumer | `hydro_gas_fire.cpp:3358,3425` | `gate_4` `4.36(e)` (unit only) | `0` callers in `apps/`/`libs/` | `open` (**Phases 6–7/9**) |
| `9.2-R1g` | Davy lamp wire-gauze shielded non-ignition | `hydro_gas_fire.cpp:3079,3127` | `gate_4` `4.36(d)`, `4.38(c)` | `islwe_game` | `verified` |
| `9.2-R1h` | Davy lamp flame-state matrix (`Normal`..`GauzeBlueFlameHiss`) | `hydro_gas_fire.cpp:3079-3115`, `game_hud.cpp` | `gate_4` `4.36(d)`, `4.38(c)` | `islwe_game` HUD/audio (`LAMP:HISS[!!]`) | `verified` |
| `9.2-R1i` | Pick-on-pyrite flint spark ignition in `5.0%–15.0% CH4` | `infinite_world_interactions.cpp:1258-1287` | *(none)* | visual sparks only | `open` (**Phase 7**) |
| `9.3-R1a` | Hoek-Brown `SF_q16`, `WideInt128`, pore-water `GSI -6` (`WLD5` bit `8u`) | `rock_mechanics.cpp:381-420,635-664` | `gate_4` `4.5`, `4.24C`, `4.37(a)`, `gate_6` | `step_world_tick` Stage 3 | `verified` |
| `9.3-R1b` | Precursors (`[65536, 81920)`), timber shoring `+0.60` & re-arm | `rock_mechanics.cpp:644,664` | `gate_4` `4.37(a)`, `4.38(b)` | `step_world_tick` Stage 3 | `verified` |
| `9.3-R1c` | Excavation coupling & fault seismic strain (`MicroTremor`, `70,779`) | `rock_mechanics.cpp:535-590` | `gate_4` `4.37(a)`, `gate_5` `5.15` | `step_world_tick` Stage 3 | `verified` |
| `9.3-R1d` | Deep rockburst (`Z > 2,500`, `{1,7,12}`, `shoring < 1,500`) | `rock_mechanics.cpp:440-446,717-728` | `gate_4` `4.37(b)` | `step_world_tick` Stage 3 | `verified` |
| `9.3-R2a1` | `Manifold 4.0.0` `<= 24` watertight Voronoi shards (`<= 24 mm^3`) | `manifold_adapter.cpp`, `rock_mechanics.cpp:275-299` | `gate_3` `3.33`/`3.34`, `gate_4` `4.37(c)` | `islwe_game` hammer/collapse | `verified` |
| `9.3-R2a2` | `JoltPhysics 5.7.0` fall & canonical `PhysicsSemanticCommit` sort | `jolt_adapter.cpp:173,511`, `rock_mechanics.cpp:304` | `gate_4` `4.37(c)`, `gate_5` `5.16` | `step_world_tick` Stage 3/8 | `verified` |
| `9.3-R2a3` | `ImpactDamage` (`18k`/`2k mN·s`) & `DebrisTalusBake` (`<50 mJ`/`60k` ticks) | `jolt_adapter.cpp:430-496` | `gate_4` `4.37(c)`, `gate_5` `5.16` | `step_world_tick` Stage 3/8 | `verified` |
| `9.3-R2a4` | Mid-fall collapse persistence (`W5EX` tag `4`, `shift_macro` bake) | `container_v2.cpp`, `infinite_world_*.cpp` | `gate_6` `6.Z` | `islwe_game` save/reload | `verified` |
| `9.3-R2a5` | `<= 0.5%` dome, `<= 8%` real collapse, `<= 5h/(4R)` 128-height sweep | `rock_mechanics.cpp:84-110,359`, `sparse_volume.cpp:362-366` | `gate_4` `4.37(c)` + voxel-revert proof | `islwe_game` collapse | `verified` |
| `9.3-R2a6` | Single-epoch invalidation (`geom_rev`/`phys`/`env`/`N`/`Gamma_G`/`Hcal`/`M`/`Psi`) | `rock_mechanics.cpp:42,368` | `gate_4` `4.37(c)`, `4.38(b)` | `step_world_tick` Stage 3/8 | `verified` |
| `9.3-R2b` | Settled-talus collapse dust plume | *(absent)* | *(none)* | — | `open` (**Phase 10**) |
| `9.3-R2c` | Single-epoch `Recast` nav-tile invalidation | *(absent)* | *(none)* | — | `open` (**Phase 6**) |
| `9.3-R2d` | Single-epoch GI probe cache invalidation | *(absent)* | *(none)* | — | `open` (**Phase 10**) |
| `9.3-R2e` | `EntityDeath`/`ItemTransfer`/`TriggerActivated`/`StructuralFailure`/`FluidZoneCrossing` commit consumers | `rock_mechanics.cpp:371-376` (no-ops) | *(none)* | — | `open` (**Phases 6–7**) |

## Phase 5 Scene Walk (`S05`, `S07`, `S08`, `S09`)

| Scene | Seed | Verified Part | Remaining Gap (Closing Phase) | Verdict |
|---|---|---|---|---|
| `S05 WATER` | `21005` | `gate_4` `4.38(a)`: `F0`–`F2` sluice at tick `72,000`, buoyant Jolt crate drag, `0 mL` drift, `1T == 4T` | `F3` APIC & cross-tier invariance (**Phase 11**) | `open` |
| `S07 COLLAPSE` | `21007` | `gate_4` `4.38(b)`: shoring removed at `72,000`, `GSI 38->32`, `Manifold` `<= 24` shards -> Jolt fall -> `<= 0.5%` dome + epoch/acoustic invalidation | `Recast` nav-tile (**Phase 6**), dust plume & GI probe cache (**Phase 10**) | `open` |
| `S08 GAS_FIRE` | `21008` | `gate_4` `4.38(c)`: Zone 0/1/2 Davy matrix, `7.5% CH4` deflagration, `Gamma_G` shockwave | Optical Davy halo witness (**Phase 10**) | `open` |
| `S09 ICE` | `21009` | `gate_4` `4.24F`/`4.38(d)` & `gate_8`: `IOR 1.310`, `mu=0.08`, `334 kJ/kg` thaw/refreeze `0 mg` drift, `GSI 58->56` | `synthesize_glacial_ice_material` runtime wiring (**Phase 8**), thickness transmission (**Phase 10**) | `open` |

## Cross-Target `1T == 4T` & Proof Notes
- `1T == 4T` verified across Windows MSVC x64, Linux GCC 14 x64, Linux Clang 18 x64, and Linux GCC 14 ARM64 (`ALL_FOUR_TARGETS_BIT_IDENTICAL`) in `gate_4` (`4.34(f)`, `4.36(a)–(b)`, `4.37(c)` `n=64`, `4.38(a)`), `gate_5` (`5.15`), and `islwe_headless`.
- Real collapse `4.37(c)` keeps the strict **`8%`** check intact; the separate derived **`5h/(4R)`** sweep (`SPECIFICATION.md` `3.0.9`) covers all `128` floor heights × `2` horizontal alignments across `R = 1,000..3,000 mm` (including `-12.40%` at `R = 1,030 mm` voxel-centered) and is verified killed when voxel-center sampling is reverted.
