# Part 06 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §6.1 Top-Down Regional 9-Process Speleogenesis & Mega-Cavern Architecture (`L4_generation::caves`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `6.1-R1` | `§6.1` | `§6.1`, `§6.1.1`: Piezometric water-table `W(x, z)` and 9-process precedence (`IceCave` #1 .. intact #8) | `libs/L4_generation/src/speleogenesis.cpp` | `gate_4` (`1203–1228, 2681–2701`) & runtime `infinite_world_planning.cpp` | `verified` |
| `6.1-R2` | `§6.1` | `§6.1`, `§6.1.1`: Region (`4.194 km`) & District (`524.288 m`) cave network authored before chunk realization: Bridson `k=30` + `2r` halo + `5×5×5` hash, SoS Bowyer-Watson 3D Delaunay, Dijkstra routing (`IceCave` #1 priority, downstream flow, `Q16.16` weights), `MegaCavernDescriptor` | `libs/L4_generation/src/speleogenesis.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `generate_regional_cave_network()` & `MegaCavernDescriptor` have **0 runtime callers**; uses k=4 NN not Delaunay, no `2r` halo, Dijkstra sorts by priority before `best_g` with inverted `IceCave` priority, backward flow accumulation, discards N-way output, ignores profile failure, `MegaCavern` is metadata-only (`3.2.1` catch-up) | `open` |

## §6.2 N-Way 3D Topological Weaving, `BoundaryContract` Slicing & Verbatim $\mathbb{Z}^3$ Spanning Backbone

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `6.2-R1` | `§6.2` | Verbatim $\mathbb{Z}^3$ spanning backbone (`is_forced_spanning_portal_3d`) and Region-scale portal connectivity (`compute_shared_portal_3d`) | `libs/L4_generation/include/islwe/generation/speleogenesis.hpp`, `src/speleogenesis.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `gate_4` (`2643–2678`); runtime evaluates `compute_shared_portal_3d` at 32.768 m chunk scale instead of 4.194 km Region scale (`3.2.1` catch-up) | `open` |
| `6.2-R2` | `§6.2` | Three graphs $\Gamma_S$, $\Gamma_G$, $\Gamma_N$ (`TraversalCapability` incl. `Minecart` & `Hoist`) and per-chunk `BoundaryContract` slicing | `libs/L4_generation/src/speleogenesis.cpp`, `libs/L3_world/include/islwe/world/channels.hpp` | **0 runtime callers** (`infinite_world_planning.cpp` still calls legacy `generate_cave_skeleton` capped at `<= 2` edges); `TraversalCapability` lacks `Minecart` & `Hoist`; `slice_boundary_contract` places portals at regional midpoints & hardcodes `rock_id = 2` (`3.2.1` catch-up) | `open` |
| `6.2-R3` | `§6.2` | N-way encounter resolver (`resolve_nway_encounters`, `min_septum_mm >= 2,400`, 6-key tie-break, `Intersect \| GradeSeparate \| Reroute \| Reserve`) | `libs/L4_generation/src/speleogenesis.cpp` | **0 runtime callers**; hard-locked overlap marks `converged = true` without separating, arbitrary diagonal `Reroute`, `gate_4` tests only `GradeSeparate` (`3.2.1` catch-up) | `open` |
| `6.2-R4` | `§6.2` | `§6.2.1`, `§6.2.2`: `CaveSkeleton` B-spline geometry + overpass separation + jumpable chasm `<= 3.2 m` + `VerticalMorphologyProfile` (5 archetypes + `kMaxProfileRetries = 4`) | `libs/L4_generation/src/speleogenesis.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `VerticalMorphologyProfile` has **0 runtime callers**; `generate_cave_skeleton_with_profile` fabricates a 10-node X-frame instead of B-spline generation, omits `shaft_freq`/`chimney`/`aspect` checks, allows raising `v_z_max` above ceiling; jumpable chasm `<= 3.2 m` absent (`3.2.1` catch-up) | `open` |

## §6.3 Eight-Class Causally Grounded Speleothems (Zero Floating Geometry)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `6.3-R1` | `§6.3` | All 8 speleothem classes united into world SDF (`D_world <- min(D_world, D_spel)`), `dm/dt` hydro-history integration, exact burial depths, material IDs (`mat.glacial_ice`, calcite), and dual-socket `±1,100 mm` `SeleniteMegacrystal` | `libs/L4_generation/src/speleogenesis.cpp`, `libs/L8_runtime/src/infinite_world_{sdf,meshing,planning}.cpp`, `include/infinite_world_geom_helpers.hpp` | Not united into world SDF (`infinite_world_sdf.cpp` ignores speleothems; fake unrelated colliders in `planning.cpp`); meshing ignores `sp.mat_id`/`is_glacial_ice`, renders `CalciteColumn` as `mat_id=1` ashlar pillar, ignores `SeleniteMegacrystal` `far_socket_mm` & 45° vector, uses wrong drapery/rimstone/helictite burial depths; generator lacks root bisection & `dm/dt` (`3.2.1` catch-up) | `open` |
