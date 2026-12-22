# Mandatory Pre-Release Phase-Exit Audit — `v3.3.0` (Phase 5)

- **Audit ID:** `AUD-EXIT-P5`
- **Scope:** Read-only pre-release phase-exit audit of `SPECIFICATION.md` (`ISLWE-MONO-SPEC-3.0`, version `3.0.9`, Appendix B `Open items: 0`), `docs/CONFORMANCE.md`, `docs/conformance/part-08.md`, `part-09.md`, `part-16.md`, PRs #92 (`2604f70`), #93 (`b79df8c`), #94 (`ce44ed7`), #107 (`a995a91`), #108 (`50f384a`), #118 (`f275e29`), #120 (`e003dd4`), and #126 (`b6aff65`), plus runtime and test sources:
  - `libs/L5_simulation/src/hydro_gas_fire.cpp`, `libs/L5_simulation/src/rock_mechanics.cpp`, `libs/L5_simulation/src/living_world.cpp`
  - `libs/L2_geometry/src/manifold_adapter.cpp`, `libs/L4_physics/src/jolt_adapter.cpp`
  - `libs/L8_runtime/src/infinite_world_physics.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp`
  - `tests/islwe_tests/gate_3_sdf_surfacenets.cpp`, `tests/islwe_tests/gate_4_geology_hydro_dungeons.cpp`, `tests/islwe_tests/gate_5_ecology_economy_epistemic.cpp`, `tests/islwe_tests/gate_6_persistence_crash_recovery.cpp`
- **Date:** `2026-12-22 UTC`
- **Automated checks:** `python scripts/verify_doc_counts.py` and `python scripts/sync_spec.py --check` recorded on the Item 4 PR run; `SPECIFICATION.md` Appendix B confirmed `Open items: 0`.

## Headline Verdict
- **`0` rows reverted.**
- **Ledger rollup (`121` parent units):** **`7` `verified`** (`§3.3`, `§8.2`, `§9.1`, `§9.2`, `§14.5`, `GATE-1`, `ALG-ENCOUNTER-NWAY-v3`), **`0` `implemented`**, **`108` `open`**, **`3` `hardware-gated`**, **`3` `deferred`**.
- **Requirement-line counts (`414` total):** **`209` `verified`**, **`193` `open`**, **`9` `deferred`**, **`3` `hardware-gated`**, with **`0` unassigned `open` lines**.

## Six Phase 5 Exit Confirmations Verified

1. **Exact Water, Gas, Heat, AMD & Freeze-Thaw Conservation Across Chunk Borders:**
   - `gate_4` `4.34`: `F0`–`F2` hydrology, `DarcySeepage`, proportional scaling, Boyle's-law air-bell equilibrium, well-balanced Audusse/HLL surge grid, and `1T == 4T` spill/drain `FluxReceipt`s.
   - `gate_4` `4.35`: exothermic pyrite AMD `O2` stoichiometry, `pH_q8 == 563` floor, proportional `mg` advection (`0 mg` drift), and `334,000 mJ/mL` freeze-thaw phase coupling (`0 mg` drift, cyclic `Rho` `GSI -2 >= 15`).
   - `gate_4` `4.36(a)` & `4.38(a)`: `1,000`-tick `3×3×3` all 6 faces and 8 3D corners `0 mL` water drift.
   - `gate_4` `4.36(b)`, `4.36(e)` & `4.38(c)`: 6-face cross-chunk `0 µmol` gas drift across all 8 species (including `H2O_vapor` Zone 2 and `Radon_Spores` Zone 0) and `0 mJ` heat drift (`k_rock = 2,800`, `k_ice = 2,200`).
   - `gate_4` `4.38(d)`: `S09 ICE` (`seed 21009`) geothermal thaw/refreeze `0 mg` drift and cyclic `GSI 58 -> 56`.

2. **`1T == 4T` Across All 4 Determinism Targets:**
   - Verified in `gate_4` (`4.34(f)`, `4.36(a)`, `4.36(b)`, `4.37(c)` `n = 64`, `4.38(a)`), `gate_5` (`5.15`), and `islwe_headless` (`ALL_FOUR_TARGETS_BIT_IDENTICAL` across Windows MSVC x64, Linux GCC 14 x64, Linux Clang 18 x64, and Linux GCC 14 ARM64).

3. **Davy Safety Lamp Flame States:**
   - `gate_4` `4.36(d)` & `4.38(c)` confirm `Normal`, `DimRed`, `Extinguished`, `CyanHalo`, and `GauzeBlueFlameHiss` plus shielded non-ignition.
   - Reached in shipped `islwe_game` (`LAMP:HISS[!!]` HUD/audio warning).

4. **Hoek-Brown & Rockburst Known Answers:**
   - `gate_4` `4.37(a)`–`4.37(b)` confirm analytical Hoek-Brown `SF_q16` (`123,649` / `45,487`), clamping, shoring `+0.60`, pore-water `GSI -6` `[75%, 85%)` hysteresis, and rockburst boundaries (`Z > 2,500 m`: `2,500` vs `2,501`; `2,831` vs `2,832`; `{1, 7, 12}`; `1,499` vs `1,500`).

5. **Fracture Shard Count, Mid-Fall Persistence & Derived Volume Conservation:**
   - `gate_3` `3.33` & `3.34`, `gate_4` `4.37(c)`, and `gate_6` `6.Z` confirm `Manifold 4.0.0` `<= 24` watertight Voronoi shards (`<= 1 mm^3`/shard, `<= 24 mm^3` total) -> `JoltPhysics 5.7.0` fall -> canonical `PhysicsSemanticCommit` (`< 50 mJ` for `60,000` ticks, `<= 1 mL` semantic commit) -> mid-fall persistence (`W5EX` tag `4`, `"collapse_breakout"` / `"collapse_talus"`, `6.Z`) + volume-conserved `Dcal` `DepositTalus` dome (`<= 0.5%` for `R >= 300 mm`) & `128 mm` voxel deposit (`<= 5h/(4R)`, exact integer check `|V_vox - V_src| * 4R <= V_src * 5h` across `R = 1,000..3,000 mm` × 3 sub-voxel floor phases per `SPECIFICATION.md` `3.0.9`).

6. **Ledger Honesty & Open Rows Carried Downstream:**
   - `§8.2`, `§9.1`, and `§9.2` are `verified`.
   - `§8.1` stays `open` for `8.1-R3` (`F3` APIC presentation fluid, Phase 11).
   - `§9.3` stays `open` for `9.3-R2b` (dust plume, Phase 10), `9.3-R2c` (`Recast` nav-tile invalidation, Phase 6), and `9.3-R2d` (GI probe cache invalidation, Phase 10).
   - Phase 5 scenes remain `open` with exact downstream phases: `S05` (`F3` Phase 11 & `A1` Phase 10), `S07` (`Recast` Phase 6 & dust/GI Phase 10), `S08` (volumetric/audio Phases 9–10), and `S09` (SVT/optics Phases 8–10).
