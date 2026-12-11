# Conformance Ledger (`ISLWE-MONO-SPEC-3.0`, version `3.0.4`)

This ledger tracks implementation and verification conformance of the repository against [SPECIFICATION.md](../SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0 (version 3.0.4)`, `SpecificationClosed` — Appendix B has `0` open items). Updated whenever a section, automated gate, seeded scene, canonical algorithm (`ALG-*-v3`), or human QA panel changes status, and machine-checked by [`scripts/verify_doc_counts.py`](../scripts/verify_doc_counts.py).

> **Claim Discipline (`§1.1`):** Reaching `SpecificationClosed` certifies that `SPECIFICATION.md` has `0` unresolved open items. Release `3.2.0` (Phases 1–4: Ring-0 kernel, `23`-channel world store + `UPGX` ledger, V3 `.islwe` `zstd` persistence, Phase 3 Geometry Kernel, and Phase 4 Regional Speleogenesis / `ConstraintCoordinator` / Mines & Cities) targets `ISLWE-MONO-SPEC-3.0 (version 3.0.4)` (`11/11` green CI run [`48724060401`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48724060401) on `6cc2380`, `8` CMake gates passing `117,206` assertions across `1,875` check sites; see [`docs/VERIFICATION.md`](VERIFICATION.md)) and does **not** claim `ConformancePassing` or `CommercialAccepted`.

## Status Taxonomy

- `verified` — Specification requirement survives unchanged from `v2.3.3` (or implements `3.0` verbatim) and is actively guarded by automated CI tests on `main`.
- `implemented` — Code is implemented locally in-tree on the active branch, but the full `3.0` automated gate or witness check is not yet enabled in CI.
- `open` — Pending M3 implementation and/or `3.0` automated KAT/scene verification.
- `hardware-gated` — Cannot be self-certified in headless/software-Vulkan CI; requires target physical GPU/audio/display hardware and/or independent human review panels (`§16.4`).
- `deferred` — Explicitly deferred optional extension (`§15.4`, `§16.4` `ProductionVoice` `.islwevox` unit-selection voice packs; diagnostic `ALG-TTS-KLATT-v3` remains active).

## Rollup Summary

| Category | Scope | Total | verified | implemented | open | hardware-gated | deferred |
|---|---|---|---|---|---|---|---|
| Category 1: Specification Sections (§1.1–§16.6) | All 59 level-2 normative sections | 59 | 22 | 0 | 37 | 0 | 0 |
| Category 2: Automated Gates & Human Panels | 4 Automated KAT Gates + 4 Human QA Panels | 8 | 0 | 0 | 4 | 3 | 1 |
| Category 3: Benchmark & Adversarial Scenes (`S01`–`S18`) | 18 seeded verification scenes (`21001`–`21018`) | 18 | 1 | 0 | 17 | 0 | 0 |
| Category 4: Canonical Algorithms (`ALG-*-v3`) | All 36 canonical algorithm contracts | 36 | 12 | 0 | 23 | 0 | 1 |
| **Total** | **All tracked `ISLWE-MONO-SPEC-3.0` (`3.0.4`) conformance units** | **121** | **35** | **0** | **81** | **3** | **2** |

## Category 1: Specification Sections (§1.1–§16.6)

| ID | Spec Ref | Subject / Contract | Evidence & Notes | Status |
|---|---|---|---|---|
| `§1.1` | §1.1 | Product Definition, Flat-Authority Governance & Claim-Honesty Safeguards | Pending M2–M3 implementation; `SpecificationClosed` (`0` Appendix B items), not `ConformancePassing` | `open` |
| `§1.2` | §1.2 | Master Reconciliation Table (Unified Mathematical & Binary Conventions) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§1.3` | §1.3 | Determinism Classes, Operating Profiles, and Hardware Capability Tiers | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§1.4` | §1.4 | Two-Ring Dependency Architecture & Pinned 11-Library Lock Policy | Ring-0 complete; `third_party/third_party.lock.toml` + `VerifyDependencyLock.cmake` active for `zstd 1.5.7`, `meshoptimizer v1.3`, & `glslang 16.7.0`; remaining 9 Ring-1 libs open for Phases 4–10 | `open` |
| `§2.1` | §2.1 | Compiler, Floating-Point, and Sanitizer Discipline | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§2.2` | §2.2 | Required 18-Target Acyclic Library & Application DAG | Directory layout `libs/L0_core`–`libs/L8_runtime` & `apps/islwe_*` + `#include` `VerifyLayering.cmake` landed in M2; `18`-target merge & `L6_audio_sofa`/`third_party/` open for M3 | `open` |
| `§2.3` | §2.3 | Build Configurations, Offline SPIR-V Compilation & Deterministic Table Codegen | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§3.1` | §3.1 | Core Status, Error, Identity, and `120 kHz` Chronology (`namespace islwe`) | Guarded in `gate_1` (`FailureKind` 14 values, `120 kHz` `WorldTime`, `mK` temps, `StableIdRegistry`, PR #21 CI `48655313251` 11/11) | `verified` |
| `§3.2` | §3.2 | Checked 64/128/256-Bit Arithmetic, Exact Integer Roots & Floor Division | Guarded in `gate_1`/`gate_2` (`WideInt256`, `orient3d_mm`, `isqrt64`/`isqrt128`, `checked_*`, CI `48655313251` 11/11) | `verified` |
| `§3.3` | §3.3 | Fixed-Point `Q16.16` and Overflow-Free Deterministic Transcendentals (`L1_math`) | `Q16.16` transcendentals verified in `gate_1`; `§3.3.1` full KAT expansion open | `open` |
| `§3.4` | §3.4 | Verbatim First-Party Cryptographic & Counter-PRNG Primitives (`L0_core`) | Guarded in `gate_1` (`CRC-32C`, `BLAKE3-256`, `Philox` `u64`/`u32`, `bernoulli`, CI `48655313251` 11/11) | `verified` |
| `§3.5` | §3.5 | Exact Power-of-Two Unbounded 3D Spatial Hierarchy & Origin Rebasing | Guarded in `gate_2`/`gate_3` (`L0_core/spatial.hpp`, overflow-safe origin rebasing & solid-negative conventions, CI `48655313251` 11/11) | `verified` |
| `§3.6` | §3.6 | Multi-Scale 3D Lattice Noise, Worley Fields, Exact Predicates & Config Stack | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§4.1` | §4.1 | Single-Owner 23-Channel World Store (`L3_world`) | Guarded in `gate_5` (`23` channels, `BranchId`, `H`/`L`/`T`, `EventStub`, `FrontierContract`, `ActiveEntityIndex`, `FiredampBlast`, CI `48655313251` 11/11) | `verified` |
| `§4.2` | §4.2 | Deterministic Tick Barrier, Operator Splitting & 56-Byte-Header `UPGX` / 86-Byte `FluxReceipt` Ledger | Guarded in `gate_5` (`UPGX` 56B, `FluxReceipt` 86B, 128-bit `ConservationGate`, CI `48655313251` 11/11) | `verified` |
| `§5.1` | §5.1 | 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`L4_generation::geology`) | Guarded in `gate_4` (`islwe_geology.cpp` 3D Voronoi provinces & 6 crustal depth regimes) | `verified` |
| `§5.2` | §5.2 | Canonical 12-Unit Lithology Catalog | Guarded in `gate_4` + `verify_doc_counts.py` (12/12 `RockUnit` catalog entries) | `verified` |
| `§5.3` | §5.3 | Magmatic Intrusions, Dipping Faults, Geophysical Anomalies & 6-Model Ore Dispatch | Guarded in `gate_4` (`§5.3.1` verbatim parameters & 6-model ore dispatch) | `verified` |
| `§6.1` | §6.1 | Top-Down Regional 9-Process Speleogenesis & Mega-Cavern Architecture (`L4_generation::caves`) | Guarded in `gate_4` `4.21` (`IceCave` #1 precedence, Bridson 3D Poisson, Dijkstra drainage, `4.194 km` `RegionCoord` & `MegaCavernDescriptor`, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `§6.2` | §6.2 | N-Way 3D Topological Weaving, `BoundaryContract` Slicing & Verbatim $\mathbb{Z}^3$ Spanning Backbone | Guarded in `gate_4` `4.21` (`BoundaryContract`, $\Gamma_S/\Gamma_G/\Gamma_N$, verbatim `VerticalMorphologyProfile` + retry, N-way encounters, `1,331/1,331` $\mathbb{Z}^3$ backbone, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `§6.3` | §6.3 | Eight-Class Causally Grounded Speleothems (Zero Floating Geometry) | Guarded in `gate_4` `4.22` (`0` floating roots across all 8 classes, dual-socket `±1,100 mm` selenite, `IceCave` glacial speleothems, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `§7.1` | §7.1 | Sparse Volumetric Page Table & Certified SDF Bricks (`L2_geometry`) | Guarded in `gate_3` `3.29` (`128 mm` interval/Lipschitz SDF bricks, `SmoothMax`, `Warp` step-factor, edit-delta compaction, PR #22 CI `48703268501` 11/11 `003986f`) | `verified` |
| `§7.2` | §7.2 | 6-Face Haloed Asymptotic-Decider QEF Dual-Feature Surface Extraction (`ALG-MESH-DUAL-CONTOUR-v3`) | Guarded in `gate_3` `3.30` (`ALG-MESH-DUAL-CONTOUR-v3` 12-step canonical-edge bisection + Jacobi QEF, `UNI-MESH-001..004`, PR #22 CI `48703268501` 11/11 `003986f`) | `verified` |
| `§7.3` | §7.3 | Hierarchical GPU Cluster DAG Virtual Geometry (`L2_geometry` + `meshoptimizer`) | Guarded in `gate_3` `3.31` (Ring-1 `meshoptimizer v1.3` Cluster DAGs `<=64v/<=124t`, crack-free cuts, Region merge, 64-bit VisBuffer bit-packing, PR #22 CI `48703268501` 11/11 `003986f`) | `verified` |
| `§7.4` | §7.4 | Asynchronous 3D Volumetric Streamer, Residency Shells & `ChunkPlan` (`L8_runtime`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§8.1` | §8.1 | Four-Tier Hydrology Architecture (`F0`–`F2` Conserved Authoritative `Hcal`, `F3` Presentation Only) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§8.2` | §8.2 | Exothermic Pyrite Acid Mine Drainage (`AMD`) & Freeze-Thaw Phase Coupling | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§9.1` | §9.1 | Three-Zone Molar Gas Buoyancy, `16×3×16` Spatial Gas Grid & Cave Winds (`Hcal`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§9.2` | §9.2 | Stoichiometric Fire, `5%–15% CH4` Deflagration & Davy Safety-Lamp Diagnostics | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§9.3` | §9.3 | Hoek-Brown / Voussoir Rock Mechanics, Rockbursts & `Manifold` + `Jolt` Voronoi Fracture (`Rho`, `L4_physics`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§10.1` | §10.1 | Attributed Architectural Grammars & Bounded Bidirectional Constraint Solver | Guarded in `gate_4` `4.23` (`MotifDefinition`, `SemanticSocket`, `expand_attributed_grammar` 6 cultures, `ConstraintCoordinator` 5 outcomes + hard-lock/cycle/stale/proposal guards, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `§10.2` | §10.2 | Multi-Story Non-Softlockable Dungeons (`ALG-DUNGEON-GRAMMAR-v3`) | Guarded in `gate_4` (`islwe_dungeon_grammar.cpp` 3D BSP + dominator tree non-softlock proof) | `verified` |
| `§10.3` | §10.3 | Historical Mines, Hydraulic Works & Multi-District Subterranean Cities | Guarded in `gate_4` `4.24` (`plan_historical_mine_v3` `<= 8%` rail grade + `grow_settlement_epochs` all 8 districts & epochal reoccupation, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `§11.1` | §11.1 | Finite Genesis Envelope & Lazy `HistoricalFrontier` Civilizations (`Theta`, `Sigma`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§11.2` | §11.2 | Sunlight-Free 12-Species Troglomorphic Biosphere (`Lambda`) | Guarded in `gate_5` + `verify_doc_counts.py` (12/12 aphotic troglomorphic species) | `verified` |
| `§11.3` | §11.3 | Strictly Gram-Conserved 18-Good / 12-Recipe Economy (`Xi`) & Provenance | Guarded in `gate_5` + `verify_doc_counts.py` (18/18 goods & 12/12 gram-conserved recipes) | `verified` |
| `§11.4` | §11.4 | Tri-Modal Sensory AI, Epistemic Cartography, Rescue Charters & `R0`–`R4` Realization | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§12.1` | §12.1 | Six-Mode Millimetre Character Controller, Siphon Diving & Thermoregulation (`L4_physics`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§12.2` | §12.2 | Living `R4` Character & Creature Animation (Skeletal Skinning, Terrain IK, Motion Blending & Jolt Ragdoll) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§12.3` | §12.3 | Diegetic Surveying, Echolocation, Non-Cheating Return Beacon & 4-Tier `Recast/Detour` + 3D Navigation | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§13.1` | §13.1 | Deterministic Non-ML 3D Asset Synthesis Pipeline (`L5_media::geometry` + `Manifold`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§13.2` | §13.2 | Twelve Coupled Causal PBR Material Classes & Sparse Virtual Texturing (`SVT`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§14.1` | §14.1 | Explicit-Hazard Render Graph & Descriptor ABI (`L7_render_vk`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§14.2` | §14.2 | Frame Pipeline & 64-Bit Visibility-Buffer Bit Packing | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§14.3` | §14.3 | Subterranean Surface Shading, True Darkness, GI & Optical Water | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§14.4` | §14.4 | Verbatim GLSL 460 Visibility-Buffer Material-Resolve & Subterranean Lighting Compute Shader (`visbuffer_shade.comp`) | Forward GGX `presentation.frag` passes `gate_8`; VisBuffer `visbuffer_shade.comp` opens in M3 Phase 10 | `open` |
| `§14.5` | §14.5 | Optional 64-Bit Vendor Backend C11 / C++23 ABI (`UPG_BACKEND_V1_H`) | Guarded in `gate_1` (`upg_backend_v1.h` + strict `-std=c11` `islwe_upg_c11_abi`, CI `48655313251` 11/11) | `verified` |
| `§15.1` | §15.1 | Physical Foley, Echolocation, Hollow-Wall Drumminess & NHPP Ambience (`L5_media::audio`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§15.2` | §15.2 | 3D Portal Diffraction, Sabine 8-Line Hadamard FDN, Echolocation & HRTF Binaural Mixer (`L6_audio`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§15.3` | §15.3 | Adaptive Cultural Music (`ALG-MUSIC-DP-v3`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§15.4` | §15.4 | Dual-Tier Non-ML Speech Stack & Optional `CommittedSurface` Edge-LLM Prose | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§15.5` | §15.5 | Crisp Multi-Script Vector Bidi Typography & Commercial UX (`L6_text`, `HudCanvas`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§15.6` | §15.6 | Platform Windowing, Input Mapping & Audio Device Contracts (`L6_platform`) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§16.1` | §16.1 | `.islwe` V3 Crash-Safe Transactional Container & V2 Compatibility (`L4_persistence`) | Guarded in `gate_6` (`"IWR3"`, `WLD5`/`PLS4`, `zstd 1.5.7`, `EventStubRecord`, `FluxLedgerRecord`, non-destructive `migrate_v2_to_v3`, CI `48655313251` 11/11) | `verified` |
| `§16.2` | §16.2 | Local Save-Branch Conflict UX, `.islwepak` Mod Sandboxing & Integrated Tooling | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§16.3` | §16.3 | Complete 18-Scene (`S01`–`S18`) Benchmark, Optical-Oracle & Adversarial Verification Corpus | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§16.4` | §16.4 | Mandatory Automated KAT Gates (`islwe_tests`) & Independent Human QA Panels | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§16.5` | §16.5 | Mandatory 12-Phase Greenfield Implementation Sequence (Raster-First Calibration Rule) | Pending M3 `ISLWE-MONO-SPEC-3.0` implementation & CI gate | `open` |
| `§16.6` | §16.6 | Canonical Algorithm Contract Registry (All 36 `ALG-*-v3` Identifiers) | All 36 `ALG-*-v3` contracts closed in spec; per-algorithm verification tracked in Category 4 below | `open` |

## Category 2: Automated Gates & Human Panels

| ID | Spec Ref | Subject / Contract | Evidence & Notes | Status |
|---|---|---|---|---|
| `GATE-1` | §16.4 | Gate 1 (Ring-0 Math, Crypto, §3.3.1 KAT & `UPG_BACKEND_V1_H` C11/C++23) | Phase 1 `FailureKind`, `120 kHz`, `Philox` `u64`, & `upg_backend_v1.h` C11 ABI active in `gate_1`; `§3.3.1` full KAT vectors open | `open` |
| `GATE-2` | §16.4 | Gate 2 (Manifold Geometry, Enclosure, Speleothem & Cluster-DAG) | Phase 3 QEF `UNI-MESH-001..004` enclosure + Cluster DAG + 64-bit VisBuffer (`gate_3`, CI `48703268501`) and Phase 4 grounded speleothem enclosure (`gate_4` `4.22`, PR #23 CI `48724060401`) active; downstream geometry/animation wiring open | `open` |
| `GATE-3` | §16.4 | Gate 3 (`UPGX` 56B / `FluxReceipt` 86B Conservation, Softlock & `1T==NT`) | `UPGX` 56B / `FluxReceipt` 86B `ConservationGate` & 23-channel `L3_world` active in `gate_5`; Phase 5–6 HLL/biome migrations open | `open` |
| `GATE-4` | §16.4 | Gate 4 (Persistence V3/V2, `124B` `EventStub`, Optical, Audio, Klatt & Bidi) | V3 `"IWR3"` / `ZstdFrame` / `EventStub` / `FluxLedgerRecord` / V2 migration pass `gate_6`; Phase 9–10 `S13`/`HarfBuzz` open | `open` |
| `PANEL-1` | §16.4 | Visual & Experiential Panel (`>= 5` blind reviewers, 30 scenes + 28 assets) | Requires physical desktop GPU & human QA panel outside CI | `hardware-gated` |
| `PANEL-2` | §16.4 | Audio & Music Panel (`>= 5` reviewers, 50 SFX + 10 zones + 10 transitions) | Requires physical audio hardware & human listening panel outside CI | `hardware-gated` |
| `PANEL-3` | §16.4 | First-Session & Accessibility Usability Testing (6 modes, RTL `1.75x`, novice) | Requires physical desktop/input hardware & novice human testers | `hardware-gated` |
| `PANEL-4` | §16.4 | Fluent TTS Intelligibility Panel (`>= 10` listeners, optional `ProductionVoice`) | Deferred optional `ProductionVoice` `.islwevox` extension | `deferred` |

## Category 3: Benchmark & Adversarial Scenes (`S01`–`S18`)

| ID | Spec Ref | Subject / Contract | Evidence & Notes | Status |
|---|---|---|---|---|
| `S01` | §16.3 | S01 DARK (seed `21001`): Two `12×8×5 m` chambers separated by `0.25 m` solid limestone + door switch; `800 lm` source on lit side: sealed dark chamber leaked mean luminance **$\le 1.0\%$** of lit chamber; zero probe/froxel bleed; exact `0.0` radiance when extinguished. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S02` | §16.3 | S02 WEAVE (seed `21002`): Three `3 m` tunnels at `0 / 5 / 10 m` elevation, 2 grade-separated crossings, vertical shaft, ramp, `1 m` arched bridge, negative-coordinate Region/Macro seam: `0` accidental SDF leaks; `Recast` + 3D nav match conservative flood-fill 100%. | Phase 4 `gate_4` `4.25` verifies 3-tier weave crossings, arched bridge, negative Region/Macro seam zero-leak SDF, & sparse 3D A* == flood-fill (`48724060401`); full `Recast` walkable navmesh deferred to Phase 6 (`v3.4.0`) | `open` |
| `S03` | §16.3 | S03 KARST (seed `21003`): `300 m` piezometric karst network (vadose canyon $\to$ keyhole $\to$ phreatic tube) + 8 speleothem classes: every ceiling root ($+1.45\text{ m}$ `+Y`) and floor base ($-0.65\text{ m}$ `-Y`) satisfies $D < 0$ inside solid rock; `0` floating geometry. | Guarded in `gate_4` `4.25` (seed `21003` karst skeleton + 8-class grounded speleothems, `0` floating geometry, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `S04` | §16.3 | S04 MEGA (seed `21004`): `1.5 km` enclosed mega-cavern (`220 m` vault height), bridges, river, chemosynthetic forest, traversal from `0.25 m` wet rock inspection to `1,000 m` vista: crack-free Cluster-DAG cut ($\le 1.0\text{ px}$ `A2`, $\le 1.5\text{ px}$ `A1`), `0` main-thread mesh stalls, RAM/VRAM within tier caps. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S05` | §16.3 | S05 WATER (seed `21005`): `30×10 m` sloping channel, `2 m` head sluice gate opened at `tick 72,000` (`0.6 s`), plunge waterfall (`F2` HLL authoritative water + `F3` `LocalPhysical` APIC visual presentation on `A2`/`A3` / when enabled), buoyant Jolt crates: closed-basin `F0`–`F2` `HydroGraph` + `FluxReceipt` drift **`== 0 mL`** across all tiers (`A0`–`A4`, with `F3` on or off). | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S06` | §16.3 | S06 SIPHON (seed `21006`): Flooded inverted-U phreatic siphon into sealed Boyle's-law air-bell + mud floor: air-bell headspace pressure halts water rise; kick near mud triggers silt-out (`< 0.6 m` visibility); Snell's Window `48.6°` TIR active; guideline reel + `O2` refill verified. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S07` | §16.3 | S07 COLLAPSE (seed `21007`): `8 m` saturated shale mine span (`GSI = 38`), timber shoring removed at `tick 72,000`: precursor rock-stress pops (`1.0 <= SF < 1.25`) $\to$ `Manifold` watertight Voronoi fracture $\to$ Jolt fall $\to$ volume-conserved `Dcal` talus + `Recast`/GI/acoustic invalidation. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S08` | §16.3 | S08 GAS_FIRE (seed `21008`): `12×6×4 m` coal drift: `CO2` pools in `Zone 0` crawl sump, `CH4` in `Zone 2` crown; Davy lamp shows cyan halo at `1.0–4.9% CH4` and extinguishes at `< 12.5% O2`; unshielded spark at `7.5% CH4` triggers stoichiometric deflagration (`1 µmol` conservation). | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S09` | §16.3 | S09 ICE (seed `21009`): `CryoGlacialShelf` Regime-0 `IceCave` (`T = 268,150 mK`, `IOR = 1.310`) with geothermal vent boundary: verifies thickness-dependent ice transmission, `mu = 0.08` sliding friction, and exact `334 kJ/kg` latent-heat freeze-thaw water/ice mass conservation. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S10` | §16.3 | S10 CITY (seed `21010`): Multi-district terraced subterranean hold (`200+` `R4` skeletal/IK NPCs + thousands `R1`–`R3`), waterwheels, rails, hoists: bridge destruction invalidates `Gamma_N`, reroutes caravans, shifts market prices, and triggers overdue guild rescue charter. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S11` | §16.3 | S11 FAST (seed `21011`): `4 km` high-speed 3D traversal + vertical shaft plunge across negative/positive `MacroCoord` boundary with concurrent background `.islwe` V3 autosave: `0` missing collision frames, `0` ABA handle faults, main-thread streaming commit `p99 <= 2.0 ms`. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S12` | §16.3 | S12 LIGHTS (seed `21012`): `128–1,024` local area/emissive lights (braziers, swinging XPBD lanterns, glowing fungi, selenite crystals): verifies clustered overflow safety (`A1`) and ReSTIR DI/GI unbiased convergence vs. `A4` `REFIMG` oracle (`A2`/`A3`) with zero firefly explosion or ghost trails. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S13` | §16.3 | S13 MATERIAL (seed `21013`): Calibrated optical test chamber (12 PBR classes, wet clearcoat, metal/dielectric spheres, white-furnace dome) vs. `A4` `1024 spp` MIS oracle: **white-furnace energy error $\le 2.0\%$**, **direct inverse-square error $\le 3.0\%$**, static luma RMS flicker $\le 2.0\%$, tone-mapped `SSIM >= 0.90`, `0` NaN/Inf/negative pixels. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S14` | §16.3 | S14 AUDIO (seed `21014`): `40 m` bent rock corridor, side vault behind `0.85 m` stone wall, closing door, underwater immersion: verifies direct delay $d/c$, hollow-wall drumminess shift, portal low-pass diffraction, Sabine 8-line FDN $\text{RT}_{60}$, HRTF localization, and `0` callback underruns. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S15` | §16.3 | S15 ECOLOGY (seed `21015`): Closed aphotic habitat with fixed sulfide/detrital energy budget + flood disturbance: accelerated multi-year simulation proves zero solar input, biomass bounded by $E_{\text{in}}$, ecological succession transitions, and `0 mg` `R1 <-> R4` promotion/demotion drift. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S16` | §16.3 | S16 FAILURE (seed `21016`): Fault & security injection: simulated `VK_ERROR_DEVICE_LOST` recovery, missing vendor C-ABI DLL fallback, tornwrites across all 7 `.islwe` commit phases, and malicious `.islwepak` attack corpus (`..`, symlinks, `100:1` zip bomb, native `.dll`) — 100% fail-closed rejection and clean recovery. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S17` | §16.3 | S17 CINE (seed `21017`): `U-CINE` offline 4K HDR + 48 kHz binaural export along jerk-bounded collision-free camera spline: verifies exact frame/sample A/V sync, EBU R128 `-1.0 dBTP` mastering, and unchanged source world snapshot hash. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |
| `S18` | §16.3 | S18 WORLD (seed `21018`): Multi-hour exploration across `HistoricalFrontier` boundaries + `100,000`-seed headless topological sweep: `100%` `FrontierContract` projection consistency, `1T == 8T` bit-identical authoritative hashes, motif repetition within bounds, and bounded RAM/save growth. | Awaiting Phase 10–12 `3.0` scene runner & optical/physics gates | `open` |

## Category 4: Canonical Algorithms (`ALG-*-v3`)

| ID | Spec Ref | Subject / Contract | Evidence & Notes | Status |
|---|---|---|---|---|
| `ALG-GEO-PROVINCE-VORONOI-v3` | `AuthoritativeSemantic`, §5.1 | ALG-GEO-PROVINCE-VORONOI-v3 | Verified in `gate_4` (`3×3×3` tectonic Voronoi stencil & deterministic tie-break) | `verified` |
| `ALG-GEO-STRATA-IMPLICIT-v3` | `AuthoritativeSemantic`, §5.2 | ALG-GEO-STRATA-IMPLICIT-v3 | Verified in `gate_4` (12-unit `RockUnit` strata & 6 crustal depth regimes) | `verified` |
| `ALG-GEO-ORE-DISPATCH-v3` | `AuthoritativeSemantic`, §5.3, §5.3.1 | ALG-GEO-ORE-DISPATCH-v3 | Verified in `gate_4` (`§5.3.1` 6-model ore & coal seam dispatcher) | `verified` |
| `ALG-CAVE-DISPATCH-v3` | `AuthoritativeSemantic`, §6.1, §6.1.1 | ALG-CAVE-DISPATCH-v3 | Verified in `gate_4` `4.21` (`generate_regional_cave_network`, Bridson 3D Poisson + `Q16.16` anisotropic Dijkstra, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `ALG-ENCOUNTER-NWAY-v3` | `AuthoritativeSemantic`, §6.2, §6.2.1, §6.2.2 | ALG-ENCOUNTER-NWAY-v3 | Verified in `gate_4` `4.21` (`resolve_nway_encounters`, `VerticalMorphologyProfile`, `BoundaryContract`, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `ALG-MESH-DUAL-CONTOUR-v3` | `DerivedCache`, §7.2 | ALG-MESH-DUAL-CONTOUR-v3 | Verified in `gate_3` `3.30` (`surface_nets.cpp`, `mesh_verifier.cpp` `UNI-MESH-001..004`, PR #22 CI `48703268501` 11/11 `003986f`) | `verified` |
| `ALG-CONSTRUCT-GRAPH-GRAMMAR-v3` | `AuthoritativeSemantic`, §10.1, §10.1.1 | ALG-CONSTRUCT-GRAPH-GRAMMAR-v3 | Verified in `gate_4` `4.23` (`expand_attributed_grammar`, 6 cultural grammars, `ConstraintCoordinator`, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `ALG-DUNGEON-GRAMMAR-v3` | `AuthoritativeSemantic`, §10.2, §10.2.1 | ALG-DUNGEON-GRAMMAR-v3 | Verified in `gate_4` (`3D` BSP, `n * 16 * 2` state-space `verify_no_softlock_states`) | `verified` |
| `ALG-MINE-HISTORICAL-OPT-v3` | `AuthoritativeSemantic`, §10.3 | ALG-MINE-HISTORICAL-OPT-v3 | Verified in `gate_4` `4.24` (`plan_historical_mine_v3`, canonical profit tie-break, `<= 8%` rail grade, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `ALG-SETTLEMENT-GROWTH-v3` | `AuthoritativeSemantic`, §10.3 | ALG-SETTLEMENT-GROWTH-v3 | Verified in `gate_4` `4.24` (`grow_settlement_epochs`, `reoccupy_settlement_epoch`, 8 districts, PR #23 CI `48724060401` 11/11 `6cc2380`) | `verified` |
| `ALG-HISTORY-GENESIS-v3` | `AuthoritativeSemantic`, §11.1 | ALG-HISTORY-GENESIS-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-HISTORY-RETROSPECTIVE-v3` | `AuthoritativeSemantic`, §11.1 | ALG-HISTORY-RETROSPECTIVE-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-HISTORY-COMPACT-v3` | `AuthoritativeSemantic`, §11.1, §16.1.3 | ALG-HISTORY-COMPACT-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-CULTURE-NAME-GRAMMAR-v3` | `AuthoritativeSemantic`, §11.1 | ALG-CULTURE-NAME-GRAMMAR-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-TERRITORY-INFLUENCE-v3` | `AuthoritativeSemantic`, §11.1 | ALG-TERRITORY-INFLUENCE-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-DIRECTOR-OPPORTUNITY-v3` | `AuthoritativeSemantic`, §11.1 | ALG-DIRECTOR-OPPORTUNITY-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-ECO-POP-BOUNDED-v3` | `AuthoritativeSemantic`, §11.2 | ALG-ECO-POP-BOUNDED-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-ECO-FOODWEB-FLOW-v3` | `AuthoritativeSemantic`, §11.2 | ALG-ECO-FOODWEB-FLOW-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-ECO-SUCCESSION-v3` | `AuthoritativeSemantic`, §11.2 | ALG-ECO-SUCCESSION-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-MARKET-DAMPED-SCARCITY-v3` | `AuthoritativeSemantic`, §11.3 | ALG-MARKET-DAMPED-SCARCITY-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-ECON-TRADE-ROUTE-v3` | `AuthoritativeSemantic`, §11.3 | ALG-ECON-TRADE-ROUTE-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-PERCEPTION-VISION-v3` | `AuthoritativeSemantic`, §11.4 | ALG-PERCEPTION-VISION-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-PERCEPTION-HEARING-v3` | `AuthoritativeSemantic`, §11.4 | ALG-PERCEPTION-HEARING-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-PERCEPTION-CHEMICAL-v3` | `AuthoritativeSemantic`, §11.4 | ALG-PERCEPTION-CHEMICAL-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-REALIZATION-ASSIGN-v3` | `AuthoritativeSemantic`, §11.4 | ALG-REALIZATION-ASSIGN-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-NAV-HIER-ASTAR-v3` | `AuthoritativeSemantic`, §12.3 | ALG-NAV-HIER-ASTAR-v3 | Verified in `gate_4` (`NavigationRuntime::find_macro_path_3d` coarse chunk A*) | `verified` |
| `ALG-NAV-WALK-RECAST-v3` | `DerivedCache`, §12.3, §12.3.1 | ALG-NAV-WALK-RECAST-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-NAV-VOLUME-SPARSE3D-v3` | `DerivedCache`, §12.3, §12.3.1 | ALG-NAV-VOLUME-SPARSE3D-v3 | Verified in `gate_4` (`NavigationRuntime::find_local_path_3d` sparse `512 mm` 3D A*) | `verified` |
| `ALG-CROWD-ORCA-v3` | `LocalPhysical`, §12.3 | ALG-CROWD-ORCA-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-ASSET-COLLISION-DISPATCH-v3` | `DerivedCache`, §13.1 | ALG-ASSET-COLLISION-DISPATCH-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-PBR-LAYERED-v3` | `DerivedCache`, §13.2 | ALG-PBR-LAYERED-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-RENDER-BRDF-GGX-v3` | `DerivedCache`, §14.3, §14.4 | ALG-RENDER-BRDF-GGX-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-AMBIENT-NHPP-v3` | `DerivedCache`, §15.1, §15.1.1 | ALG-AMBIENT-NHPP-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-MUSIC-DP-v3` | `DerivedCache`, §15.3, §15.3.1 | ALG-MUSIC-DP-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
| `ALG-TTS-UNITSELECT-v3` | `DerivedCache`, §15.4 | ALG-TTS-UNITSELECT-v3 | Deferred optional `ProductionVoice` extension (fallback to `ALG-TTS-KLATT-v3` always active) | `deferred` |
| `ALG-TTS-KLATT-v3` | `DerivedCache`, §15.4, §15.4.1 | ALG-TTS-KLATT-v3 | Contract closed in §16.6; M3 `3.0` implementation & verification pending | `open` |
