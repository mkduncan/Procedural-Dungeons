# Part 09 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.6`).

## §9.1 Three-Zone Molar Gas Buoyancy, `16×3×16` Spatial Gas Grid & Cave Winds (`Hcal`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `9.1-R1` | `§9.1` | Conserved 8-species molar inventory (`N2`, `O2`, `CO2`, `CH4`, `CO`, `H2S`, `H2O_vapor`, `Radon_Spores`) across 3 vertical zones and `16×3×16` `SpatialGasGrid`s with cross-chunk `FluxReceipt` exchange | `libs/L3_world/include/islwe/world/channels.hpp`, `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4`, `gate_5`; `Radon_Spores` species & cross-chunk `FluxReceipt` boundary exchange open (Phase 5) | `open` |
| `9.1-R2` | `§9.1` | Physical buoyancy (exempting bulk `N2`/`O2`), `Re > 2,300` / `Ri > 0.25` shear mixing, `±180 Pa` barometric tide (`120 kHz`) & chimney ventilation driving `Psi` winds | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4`; `Psi` Helmholtz/waveguide wind coupling & scent plume advection open (Phase 5 / Phase 6) | `open` |

## §9.2 Stoichiometric Fire, `5%–15% CH4` Deflagration & Davy Safety-Lamp Diagnostics

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `9.2-R1` | `§9.2` | `120 kHz` stoichiometric combustion, rock/ice wall heat conduction, `5.0%–15.0% CH4` deflagration with `Gamma_G` shockwave, Jolt blast impulse & `FiredampBlast` event, Davy lamp cyan halo & `< 12.5% O2` extinguishment | `libs/L5_simulation/src/hydro_gas_fire.cpp` | `gate_4`, `gate_5`; `FiredampBlast` event emission implemented (`4.2-R4`), while rock/ice wall thermal PDE, `Gamma_G` shockwave propagation & Jolt blast impulse remain open (Phase 5) | `open` |

## §9.3 Hoek-Brown / Voussoir Rock Mechanics, Rockbursts & `Manifold` + `Jolt` Voronoi Fracture (`Rho`, `L4_physics`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `9.3-R1` | `§9.3` | Exact integer Hoek-Brown/Voussoir `SF_q16`, `1.00 <= SF < 1.25` precursors, `Z > 2,500 m` rockbursts, seismic strain & `MicroTremor` | `libs/L5_simulation/src/rock_mechanics.cpp` | `gate_4` (`4.24C` `PrincipalStressTensorQ16` coupling verified in `CI-29`); pore-water/freeze-thaw `GSI` degradation and full deep rockburst mechanics remain open (Phase 5) | `open` |
| `9.3-R2` | `§9.3` | Watertight `Manifold` (`MANIFOLD_PAR=OFF`) 3D Voronoi fracture shards (`<=24`) -> `Jolt` dynamic fall & `PhysicsSemanticCommit` (`tick/phase/kind/a/b/contact/impulse_mNs/magnitude_q16/local_ordinal` sort, hysteresis) -> volume-conserved `Dcal` talus & epoch cache invalidation | `libs/L2_geometry/src/manifold_adapter.cpp`, `libs/L4_physics/src/jolt_adapter.cpp`, `libs/L5_simulation/src/rock_mechanics.cpp` | Ring-1 `Manifold 4.0.0` & `JoltPhysics 5.7.0` adapters + `PhysicsSemanticCommit` sort/hysteresis tested in `gate_3`/`gate_5`; runtime wiring into `rock_mechanics.cpp` & volume-conserved `Dcal` talus bake remain open (Phase 5 PR 5F) | `open` |
