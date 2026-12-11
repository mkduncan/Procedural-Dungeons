# Part 05 Conformance Requirements (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`)

> Audited against [`SPECIFICATION.md`](../../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version `3.0.5`).

## §5.1 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`L4_generation::geology`)

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.1-R1` | `§5.1` | `3×3×3` `MacroCoord` Voronoi stencil (`±1/4` central jitter, `WideInt128` squared distance, `(dist_sq_mm ASC, site_id ASC)` tie-break, `"ISLWE/GEO/VORONOI"`, neighbor edges) | `libs/L4_generation/include/islwe/generation/geology.hpp`, `src/geology.cpp` | `gate_4` `4.24B` verifies `"ISLWE/GEO/VORONOI"`, 6 distinct sorted `neighbor_edges`, `select_nearest_voronoi_site`, & exact equidistant bisector `(dist_sq_mm ASC, site_id ASC)` tie-break in `sample_province` | `verified` |
| `5.1-R2` | `§5.1` | Province parameters (`LithologyClass` incl. `CryoGlacialShelf`, `PrincipalStressTensorQ16`, `geothermal_grad_mK_per_m [18..65]`, `surface_datum_temp_mK [263,150..286,150]`, `GeologicAgeYears`) | `libs/L4_generation/src/{geology,speleogenesis}.cpp`, `libs/L3_world/src/channels.cpp`, `libs/L4_persistence/src/container_v2.cpp`, `libs/L5_simulation/src/{rock_mechanics,living_world}.cpp` | `gate_4` `4.24C` & `gate_6` verify `PrincipalStressTensorQ16` consumers across `StructuralSpan` (`118B` WLD5 round-trip + world hash), `compute_hoek_brown_sf_q16`, `check_deep_rockburst_risk`, `compute_stress_joint_penalty_q16`, & `generate_cave_skeleton` | `verified` |
| `5.1-R3` | `§5.1` | 6 vertical crustal depth regimes (`Epikarst, Cryo-Permafrost & Vadose Threshold` .. `Abyssal Ultramafic & Magmatic Root`) and temperature law `T(Y)` | `libs/L4_generation/src/geology.cpp` | `gate_4` (`4.24A`, `936–949`) verifies all 6 exact regime names (`"Epikarst, Cryo-Permafrost & Vadose Threshold"`) & `T(Y)` law across depths | `verified` |

## §5.2 Canonical 12-Unit Lithology Catalog

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.2-R1` | `§5.2` | All 12 `RockUnit` catalog entries (`id`, `logical_id`, density, Mohs `Q16.16`, `sigma_ci`, `base_gsi`, porosity, solubility, all 10 causal property flags) | `libs/L4_generation/src/geology.cpp` | `gate_4` (`886–933` verifies all 18 fields of all 12 rows) + `verify_doc_counts.py`, reached in `islwe_game`/`islwe_headless` | `verified` |
| `5.2-R2` | `§5.2` | Phase-coupled `mat.glacial_ice` (`density = 917 kg/m^3`, `IOR = 1.310`, `latent_heat_fusion = 334,000,000 mJ/kg`, `friction_mu = 0.08`) coupled across material/shader/physics/`Hcal` | `libs/L4_generation/include/islwe/generation/geology.hpp`, `libs/L5_media/src/materials.cpp`, `libs/L7_render_vk/shaders/presentation.frag`, `libs/L4_physics/src/physics.cpp`, `libs/L8_runtime/src/infinite_world_{planning,physics}.cpp` | `3.2.1` material (`glacial_ice_pbr_spec`, `synthesize_glacial_ice_material`, `gate_7` `7.3B`), Vulkan `mat_id == 12` `IOR = 1.310` Beer-Lambert/Fresnel shader (`gate_8`), `IceCave` `primary_mat_id = 12u`, & `mu = 0.08` ice sliding physics (`gate_4` `4.24F`) **verified**; Phase 5 `334 kJ/kg` `Hcal` freeze-thaw phase accounting remains open | `open` |

## §5.3 Magmatic Intrusions, Dipping Faults, Geophysical Anomalies & 6-Model Ore Dispatch

| Req ID | Ledger ID | Clause / Normative Requirement | Code Location | Guarding Test / CI Check | Status |
|---|---|---|---|---|---|
| `5.3-R1` | `§5.3` | Magmatic intrusions (`1,048.576 m` lattice, `85 m` contact aureole, batholiths) & dipping faults (`2,097.152 m` lattice, `[48..78 deg]`, unfaulted folded horizons ordered by `GeologicAgeYears`, `GSI -25`, `10x` perm) | `libs/L4_generation/src/geology.cpp`, `libs/L8_runtime/src/infinite_world_planning.cpp` | `gate_4` (`965–1007`, `4.24D`) verifies `"ISLWE/GEO/STRATA"`, `GeologicAgeYears` bed thickness (`>= 512 mm`) & ordering, `select_stratum_layer` `(layer_rank ASC, unit_id ASC)`, intrusion/fault ID tie-breaks, `[48..78 deg]` dip, `GSI -25`, & `10x` permeability | `verified` |
| `5.3-R2` | `§5.3` | Micro-seismicity (`MicroTremor`, piezo flashes) & `r^-3` magnetite dipole anomalies (`±65°` compass vs unaffected gyro transit) | `libs/L4_generation/src/geology.cpp`, `libs/L5_simulation/src/rock_mechanics.cpp`, `libs/L8_runtime/src/infinite_world_interactions.cpp`, `apps/islwe_game/` | `gate_4` (`1496–1565`) & `islwe_game` runtime | `verified` |
| `5.3-R3` | `§5.3` | `§5.3`, `§5.3.1`: Closed 6-model ore & coal dispatcher (`16,384 mm` lattice, `"ISLWE/GEO/ORE"`, strict `1 > 2 > 3 > 4 > 5 > 6` precedence, `§5.3.1` table) | `libs/L4_generation/include/islwe/generation/geology.hpp`, `src/geology.cpp` | `gate_4` (`1066–1088`, `4.24E`) verifies `dispatch_ore_multi` strict `1 > 2 > 3 > 4 > 5 > 6` overlapping precedence, `scaled_prob`, `grade_ppm`, & `(model_precedence ASC, pluton_or_fault_id ASC)` tie-break | `verified` |
