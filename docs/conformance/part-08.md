# Part 08 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`).

## §8.1 Four-Tier Hydrology Architecture (`F0`–`F2` Conserved Authoritative `Hcal`, `F3` Presentation Only)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `8.1-R1` | `§8.1` | `F0`/`F1` `HydroGraph` (`WideInt128` chamber capacity, weir/orifice/pipe/sluice/Darcy fluxes via `isqrt64`, sealed Boyle's-law siphon air-bells, proportional scaling, `0 mL` drift + `FluxReceipt`) | `libs/L4_generation/include/islwe/generation/hydrology.hpp`, `libs/L5_simulation/src/hydro_gas_fire.cpp`, `libs/L4_persistence/src/container_v2.cpp` | `gate_4` (`AP4-E2`, `4.34(a)-(d)`), `gate_5` (all 5 `HydraulicEdgeModelId` models), & `gate_6` (`6.Y` `DarcySeepage` `WLD5` round-trip & `mid=5` rejection): 4-pass snapshot-simultaneous `step_hydrology`, `WideInt128` capacity clamp, linear `DarcySeepage`, Boyle's-law air-bell equilibrium back-pressure halt, ascending `ConnectionId` proportional scaling, `0 mL` drift + `FluxReceipt`s | `verified` |
| `8.1-R2` | `§8.1` | `F2` local well-balanced HLL shallow-water surge grid (`32×32`, `1.024 m` cells, Audusse reconstruction, Manning friction, CFL `<= 0.45`, quadratic drag on Jolt bodies, `FluxReceipt` boundary reconciliation) | `libs/L5_simulation/src/hydro_gas_fire.cpp`, `libs/L4_physics/src/jolt_adapter.cpp`, `libs/L4_persistence/src/container_v2.cpp`, `libs/L8_runtime/src/infinite_world_physics.cpp`, `apps/islwe_headless/main.cpp` | `gate_4` (`4.34(e)-(h)`) & `gate_6` (`6.Y` `W5EX` `hu_mm2_s`/`hv_mm2_s` round-trip): Audusse lake-at-rest (`0`-bit drift over uneven bed + dry bank), positivity-preserving HLL dam-break, Manning friction, CFL `<= 0.45` substepping, `1T == 4T` cross-chunk `F2-SPILL`/`F2-DRAIN` `FluxReceipt`s, floor-fire extinguishment + `Psi` `steam_hiss_this_tick`, and `apply_surge_drag_to_jolt_bodies` | `verified` |
| `8.1-R3` | `§8.1` | `F3` local 3D APIC/FLIP (`LocalPhysical` presentation only on `A2`/`A3`/enabled, `32³–96³` MAC grid, `<=262,144` particles, MGPCG projection, one-way read, zero `Hcal`/`FluxReceipt`/hash impact) | None (absent from repository) | None; scheduled for Phase 11 (after Phase 10 `A1` hardware gate) | `open` |

## §8.2 Exothermic Pyrite Acid Mine Drainage (`AMD`) & Freeze-Thaw Phase Coupling

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `8.2-R1` | `§8.2` | Proportional dissolved/suspended contaminant (`mg`) advection (`mass_mg / volume_mL`), stoichiometric pyrite oxidation (`pH_q8` `1894 -> 563`, `yellowboy` `M`, exothermic heat, `6x` corrosion) | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4` tests baseline AMD; proportional `mg` contaminant ledger & `FluxReceipt` transfers open (Phase 5) | `open` |
| `8.2-R2` | `§8.2` | Ice-cave freeze-thaw latent heat (`334 J/g = 334,000 mJ/mL` across `273,150 mK`), exact `mL <-> mg` ice mass transfer via `FluxReceipt`s, and cyclic `GSI` freeze-thaw degradation | `libs/L5_simulation/src/hydro_gas_fire.cpp` | Zero freeze-thaw mass/latent-heat phase coupling or `GSI` cyclic damage implemented (Phase 5) | `open` |
