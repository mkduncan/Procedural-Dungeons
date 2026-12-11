# Part 05 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §5.1 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`L4_generation::geology`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.1-R1` | `§5.1` | `3×3×3` `MacroCoord` Voronoi stencil (`±1/4` central jitter, `WideInt128` squared distance, `(dist_sq_mm ASC, site_id ASC)` tie-break, `"ISLWE/GEO/VORONOI"`, neighbor edges) | `libs/L4_generation/src/geology.cpp` | `gate_4` (`2516–2554`); uses `fast_geo_hash3(..., 0x50524F56u)` instead of `"ISLWE/GEO/VORONOI"`, no neighbor edges output, `(dist_sq_mm ASC, site_id ASC)` tie-break untested (`3.2.1` catch-up) | `open` |
| `5.1-R2` | `§5.1` | Province parameters (`LithologyClass` incl. `CryoGlacialShelf`, `PrincipalStressTensorQ16`, `geothermal_grad_mK_per_m [18..65]`, `surface_datum_temp_mK [263,150..286,150]`, `GeologicAgeYears`) | `libs/L4_generation/include/islwe/generation/geology.hpp`, `src/geology.cpp` | `gate_4`; `PrincipalStressTensorQ16` is computed in `geology.cpp` with **zero runtime consumers** (`rock_mechanics.cpp` / `speleogenesis.cpp`) (`3.2.1` catch-up) | `open` |
| `5.1-R3` | `§5.1` | 6 vertical crustal depth regimes (`Epikarst, Cryo-Permafrost & Vadose Threshold` .. `Abyssal Ultramafic & Magmatic Root`) and temperature law `T(Y)` | `libs/L4_generation/src/geology.cpp` | `gate_4` (`936–949`); `depth_regime_name(EpikarstVadose)` omits `"/ Cryo-Permafrost"` (`3.2.1` catch-up) | `open` |

## §5.2 Canonical 12-Unit Lithology Catalog

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.2-R1` | `§5.2` | All 12 `RockUnit` catalog entries (`id`, `logical_id`, density, Mohs `Q16.16`, `sigma_ci`, `base_gsi`, porosity, solubility, all 10 causal property flags) | `libs/L4_generation/src/geology.cpp` | `gate_4` (`886–933` verifies all 18 fields of all 12 rows) + `verify_doc_counts.py`, reached in `islwe_game`/`islwe_headless` | `verified` |
| `5.2-R2` | `§5.2` | Phase-coupled `mat.glacial_ice` (`density = 917 kg/m^3`, `IOR = 1.310`, `latent_heat_fusion = 334,000,000 mJ/kg`, `friction_mu = 0.08`) coupled across material/shader/physics/`Hcal` | `libs/L4_generation/include/islwe/generation/geology.hpp`, `libs/L5_media/include/islwe/media/materials.hpp`, `libs/L7_render_vk/shaders/presentation.frag`, `libs/L4_physics/`, `libs/L5_simulation/` | Only `geology.hpp` constants exist; no `mat.glacial_ice` class in `L5_media`, no `mat_id == 12` shader branch / `IOR = 1.310` transmission (IceCave uses `mat_id = 7`), no `mu = 0.08` physics friction, no `334 kJ/kg` freeze-thaw `Hcal` coupling (`3.2.1` for material/friction/shader; Phase 5 for `Hcal` freeze-thaw) | `open` |

## §5.3 Magmatic Intrusions, Dipping Faults, Geophysical Anomalies & 6-Model Ore Dispatch

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.3-R1` | `§5.3` | Magmatic intrusions (`1,048.576 m` lattice, `85 m` contact aureole, batholiths) & dipping faults (`2,097.152 m` lattice, `[48..78 deg]`, unfaulted folded horizons ordered by `GeologicAgeYears`, `GSI -25`, `10x` perm) | `libs/L4_generation/src/geology.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `gate_4` (`965–1007`); `sample_stratum()` never uses `GeologicAgeYears`, uses `0x51A7u` noise hash instead of `"ISLWE/GEO/STRATA"`, lacks `(layer_rank ASC, unit_id ASC)` tie-break (`3.2.1` catch-up) | `open` |
| `5.3-R2` | `§5.3` | Micro-seismicity (`MicroTremor`, piezo flashes) & `r^-3` magnetite dipole anomalies (`±65°` compass vs unaffected gyro transit) | `libs/L4_generation/src/geology.cpp`, `libs/L5_simulation/src/rock_mechanics.cpp`, `libs/L8_runtime/src/infinite_world_interactions.cpp`, `apps/islwe_game/` | `gate_4` (`1496–1565`) & `islwe_game` runtime | `verified` |
| `5.3-R3` | `§5.3` | `§5.3`, `§5.3.1`: Closed 6-model ore & coal dispatcher (`16,384 mm` lattice, `"ISLWE/GEO/ORE"`, strict `1 > 2 > 3 > 4 > 5 > 6` precedence, `§5.3.1` table) | `libs/L4_generation/src/geology.cpp` | `gate_4` (`1066–1088`); `gate_4` never tests strict precedence `1 > 2 > 3 > 4 > 5 > 6` on overlapping conditions or `(model_precedence ASC, pluton_or_fault_id ASC)` tie-break (`3.2.1` catch-up) | `open` |
