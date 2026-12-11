# Part 08 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`).

## §8.1 Four-Tier Hydrology Architecture (`F0`–`F2` Conserved Authoritative `Hcal`, `F3` Presentation Only)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `8.1-R1` | `§8.1` | `F0`/`F1` `HydroGraph` (`WideInt128` chamber capacity, weir/orifice/pipe/sluice/Darcy fluxes via `isqrt64`, sealed Boyle's-law siphon air-bells, proportional scaling, `0 mL` drift + `FluxReceipt`) | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4`, `gate_5`; `step_hydrology` emits `WaterMilliliters` `FluxReceipt`s (`CI-27`/`CI-29`), while `WideInt128` capacity curve, full Boyle's-law siphon air-bell headspace pressure backstop, and sluice/orifice fluxes remain open (Phase 5) | `open` |
| `8.1-R2` | `§8.1` | `F2` local well-balanced HLL shallow-water surge grid (`32×32`, `1.024 m` cells, Audusse reconstruction, Manning friction, CFL `<= 0.45`, quadratic drag on Jolt bodies, `FluxReceipt` boundary reconciliation) | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `step_flash_flood_grids` emits `WaterMilliliters` `FluxReceipt`s (`gate_5`), but still uses the v2 virtual-pipe solver without Audusse/HLL positivity or Jolt drag (Phase 5) | `open` |
| `8.1-R3` | `§8.1` | `F3` local 3D APIC/FLIP (`LocalPhysical` presentation only on `A2`/`A3`/enabled, `32³–96³` MAC grid, `<=262,144` particles, MGPCG projection, one-way read, zero `Hcal`/`FluxReceipt`/hash impact) | None (absent from repository) | None; scheduled for Phase 11 (after Phase 10 `A1` hardware gate) | `open` |

## §8.2 Exothermic Pyrite Acid Mine Drainage (`AMD`) & Freeze-Thaw Phase Coupling

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `8.2-R1` | `§8.2` | Proportional dissolved/suspended contaminant (`mg`) advection (`mass_mg / volume_mL`), stoichiometric pyrite oxidation (`pH_q8` `1894 -> 563`, `yellowboy` `M`, exothermic heat, `6x` corrosion) | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4` tests baseline AMD; proportional `mg` contaminant ledger & `FluxReceipt` transfers open (Phase 5) | `open` |
| `8.2-R2` | `§8.2` | Ice-cave freeze-thaw latent heat (`334 J/g = 334,000 mJ/mL` across `273,150 mK`), exact `mL <-> mg` ice mass transfer via `FluxReceipt`s, and cyclic `GSI` freeze-thaw degradation | `libs/L5_simulation/src/hydro_gas_fire.cpp` | Zero freeze-thaw mass/latent-heat phase coupling or `GSI` cyclic damage implemented (Phase 5) | `open` |
