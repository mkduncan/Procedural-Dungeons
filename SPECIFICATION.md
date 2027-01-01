# Infinite Subterranean Living-World Engine (ISLWE)
## Unified Standalone Monolithic Engineering & Production Specification

**Document Identifier:** `ISLWE-MONO-SPEC-3.0`  
**Version:** `3.0.21` (Base Document Restored)  
**Date:** `2027-01-01`  
**Supersedes:** `ISLWE-MONO-SPEC-3.0` (`3.0.0`/`3.0.1`/`3.0.2`), `ISLWE-HYPER-3.0`, `UPG-ISLWE-MONO-2.2.1`, `ISLWE-MONO-SPEC-1.14`, `BIDI-PGCG-SPEC-5.3-CPP-STATIC`, and `ISLWE-UNIFIED-MONOLITHIC-SPEC`  
**Normative Status:** Single flat-authority standalone engineering, mathematical, simulation, rendering, audio, persistence, security, and commercial-verification specification  
**Language Baseline:** ISO C++23 (`-std=c++23` / `/std:c++latest`), optional feature-probed ISO C++26; strict ISO C11 (`-std=c11`) compatibility on external C-ABI headers  
**Primary Runtime Targets:** 64-bit Desktop Operating Systems (Windows x64 primary reference; Linux x64 / ARM64 POSIX first-class compatible)  
**Architecture Model:** Two-Ring Native Static-Link-First C++23 Engine (Zero-Dependency Authoritative Ring-0 Kernel + Surgical 11-Library Permissive Ring-1 Presentation/Geometry/Navigation/Physics Backends)  
**Graphics & Audio Baseline:** Vulkan 1.3+ Virtualized Cluster-DAG & Hybrid Hardware Ray-Traced / Wavefront Path-Traced Renderer (`A0`–`A4` Capability Tiers) + 48,000 Hz Binaural Built-In 72-Direction HRTF (Optional `L6_audio_sofa` Adapter) & Sabine 8-Line Hadamard FDN Cavern Acoustics

---

## Specification Change Log

- **Base Document:** Derived from `islwe_monolithic_specification_v3_0_2.md` (`1,945` lines, SHA-256 `1df8aeefbeb200cd299bd94961e9951091e0adaa18f94f00fd55c65e62b0bd61`).
- **`3.0.3` (Item 2 — Contradiction Closure Base):**
  1. **`F3` APIC/FLIP water presentation-only:** Restricted authoritative water to `F0`–`F2`; redefined `F3` as `LocalPhysical` visual presentation on every tier (`A2`/`A3`) that reads `F0`/`F2` one-way and exchanges zero authoritative `FluxReceipt`s (§1.1, §1.3, §4.1, §4.2, §8.1, `S05`, Gate 3).
  2. **§14.1 descriptor table reconciled to §14.4 verbatim shader:** Updated Sets 0–4 bindings in §14.1 so `uLights` (Set 0 b5), `uVsmShadowPool` (Set 0 b6), `uProbeDepthMoments` (Set 0 b7), `uVerts` (Set 1 b3), `uIndices` (Set 1 b4), `uSvtAlbedoAo` (Set 2 b2), `uSvtNormalRoughMetal` (Set 2 b3), and `uSvtFeedback` (Set 2 b4) match `visbuffer_shade.comp` identically.
  3. **Verbatim shader SVT UV gradient fix (§14.4):** Added `svt_tile_scale * svt_table_size` factor (`svt_grad_scale = max(mp.optics.w, 1.0) * vec2(textureSize(uSvtPageTable, 0)) * (128.0 / 4096.0)`) to `duv_dx`/`duv_dy` passed into `textureGrad` in `visbuffer_shade.comp`.
  4. **Probe GI reconciled (§14.1, §14.3, §14.4):** `A0`/`A1` use 3-cascade `16×16×16` clipmap L0 irradiance + Chebychev radial-depth moments (matching `visbuffer_shade.comp`); `A2+` upgrades to hardware-RT octahedral DDGI irradiance + depth moments.
  5. **Smith $G_2$ reconciled (§14.3):** Amended prose to separable Smith $G_2 = G_1(\mathbf{n}\cdot\mathbf{v})\,G_1(\mathbf{n}\cdot\mathbf{l})$ matching `accumulate_ggx_clearcoat` in §14.4.
  6. **SVT Normal/Roughness/Metal pool format (§1.4, §13.2, §14.1):** Unified on 4-channel `BC7` with `RGBA8` fallback (removing `"BC5+BC4"`).
  7. **HRTF / `libmysofa` Ring-0 isolation (§1.4, §2.2, §15.2):** Moved optional `libmysofa` SOFA loading behind a Ring-1 adapter (`L6_audio_sofa` under `ISLWE_ENABLE_MYSOFA_HRTF`); `L6_audio` remains strictly Ring 0.
  8. **Cross-references & envelope labels:** Fixed §1.4 cross-references (3.0.2 sec 14.7 -> §14.5, 3.0.2 sec 15.4.3 -> §15.4 item 3), Gate 2 (3.0.2 sec 5.3 -> §7.2), §2.2 tree (`ISLWE_Monolithic_Specification_v3.0.md` -> `SPECIFICATION.md`), and every `"56-byte FluxReceipt"` heading to distinguish the 56-byte `UPGX` envelope header from 86-byte `FluxReceipt` records.
  9. **`world_checkpoint_hash` 65-byte per-entry layout (§16.1.3 item 4):** Verified against `islwe_persistence/src/container_v2.cpp` and specified exact byte order `segment_type(4B u32_le) || scope_id(16B) || logical_sequence(8B u64_le) || state_class(1B u8) || flags(4B u32_le) || semantic_hash(32B)`.
  10. **`"V2"` definition (§1.2, §16.1.3 item 5):** Defined `"V2"` as saves/worlds created by this repository's `2.x` releases and pinned migrated worlds to the frozen `2.3.3` V2 generator bundle (`ISLWE/GENERATOR-BUNDLE/v2.3.1|geology=6|sdf=v2|surfacenets=qef|checkpoint=WLD4`).
  11. **Local branches only (§15.5, §16.1.3, §16.2):** Clarified there is no network/cloud sync service; branch conflict UI operates strictly on two local `.islwe` branch files on disk.
  12. **64-bit atomics two-pass fallback (§1.2, §14.2):** Specified `VK_KHR_shader_atomic_int64` primary path with mandatory reversed-Z `D32_SFLOAT` pre-pass + `COMPARE_OP_EQUAL` `RG32_UINT` visibility write fallback.
  13. **Recipes 3–5 $\text{CO}_2$ exhaust (§11.3):** Stated explicitly that `Hcal` $\text{CO}_2$ exhaust in Recipes 3–5 is gram-balanced accounting exhaust, not atom-balanced.
  14. **Phase 10 `A4` `REFIMG` oracle (§16.5):** Placed offline compute `A4` `REFIMG` (no RT hardware needed) into Phase 10 test infrastructure so `S13 MATERIAL` runs before unlocking Phase 11.
  15. **Appendices initialized:** Added Appendix A (Supersession Map scaffold) and Appendix B (Open Items tracker for remaining Items 3–5).
- **`3.0.3` (Item 3 — Carried-Forward Contracts & Gate 1 KAT Vectors):**
  1. **Math, KAT Vectors, Spatial Normalization, Noise & UTF-8/JSON (§3.3.1, §3.5.1, §3.6.1, §3.6.2, §16.4 Gate 1):** Added explicit known-answer vectors for `sin_q16`, `cos_q16`, `atan2_q16` (including `INT64_MIN`), and `exp2_q16` verified against verbatim §3.3 code; added exact `normalize_world_position`, `chunk_to_world_center`, `rebase_origin_mm` overflow bound, lattice noise hashing/salts/evaluators, and strict UTF-8 / Canonical JSON byte rules.
  2. **Proposal Sort Key, `WorldEvent` Types & Clock Catch-Up (§4.2.1, §4.2.2, §11.4.1):** Added `StateProposal`, `JobSystem::parallel_for_deterministic` work-stealing rules, `(priority DESC, proposer_id ASC, sequence ASC)` sort/reservation conflict protocol, complete 12-value `WorldEventType` enum + `WorldEvent` fields, and `ClockSession` remainder-carry / 5-step catch-up cap (`SlowWorld`).
  3. **Geology, Speleogenesis, Streamer, Rock Mechanics & Dungeon Parameters (§5.3.1, §6.1.1, §6.2.1, §7.4, §9.2.1, §9.3.1, §10.2.1):** Carried forward exact 6-model ore dispatch rules/probs/grades, piezometric $W(x,z)$, 9-process precedence & radii, `CaveSkeleton` B-spline/overpass/capability rules, asynchronous `3×3×3` `LOD0`/`5×5×5` `LOD1`/`7×7×7` `LOD2` `StreamDirector` + solid-negative `ChunkPlan` SDF rules, `120 kHz` fire/deflagration rates, Hoek-Brown/seismic/rockburst formulas, and 3D BSP dungeon/non-softlock bounds. Documented engineering choice in §6.1.1: quantized `Q16.16` conduit cost weights `w_lith=22938`, `w_perm=16384`, `w_up=19661`, `w_joint=9830`, `w_barrier=65536`.
  4. **Audio, Music DP, Klatt Table/Lexicon, SDL3 Platform/Audio, Loopback QA, CLI Flags & Performance Budgets (§15.1.1, §15.2.1, §15.3.1, §15.4.1, §15.6, §16.2.1, §16.2.2, §16.3.1):** Carried forward modal/waveguide/Minnaert/ITD/pinna formulas, 3-culture music DP cost function, `canonical_klatt_formant_table`, `Q30`->`Q28`->`Q24` cascade & `744`-word bootstrap lexicon (`provenance unconfirmed`), SDL3 platform/canonical input mapping & queue-paced `48 kHz` audio device contracts, loopback NDJSON protocol, per-app CLI flags across all 8 executables, and automated CI/bench SLO budgets.
- **`3.0.3` (Item 4 — Named Structures, Profiles, Replay Container & All 36 `ALG-*-v3` Contracts):**
  1. **Volumetric & Structural Schema Additions (§6.2.2, §9.3.2, §10.1.1):** Defined `VerticalMorphologyProfile` with quantized $V_z$, $R_{\text{overlap}}$, $R_{\text{vcycle}}$ metrics and 5 built-in conformance archetypes (§6.2.2); `PhysicsSemanticCommit` with `120 kHz` ticks, `WorldPosition`, impulse/energy hysteresis, and total-order barrier sort key (§9.3.2); and `MotifDefinition` with 14 historical transformation bits, typed `SemanticSocket`s, and precondition bounds (§10.1.1).
  2. **Navigation, HRTF, Debug UI & Replay Definitions (§12.3.1, §15.2.2, §15.5.1, §16.1.5):** Froze `RecastReferenceProfileV3` multi-layer `256 mm` cell / `1,800 mm` humanoid / `512 mm` sparse-3D parameters (§12.3.1); defined the build-time 72-direction spherical-head-and-pinna HRTF table generator (`6` elevations × `12` azimuths, Woodworth ITD, Brown-Duda head shadow, pinna notch/rolloff, 512-FFT minimum-phase 256-tap FIR in §15.2.2); specified dev-only `ImmediateDeck` (`L7_tools_common` only in §15.5.1); and defined `ISLWE-REPLAY-V3` canonical JSON + unkeyed BLAKE3 checksum container with `120 kHz` `fixed_step_ticks` (§16.1.5).
  3. **Canonical Algorithm Contract Registry (§11.4, §16.6):** Expanded `ALG-PERCEPTION-VISION-v3`, `ALG-PERCEPTION-HEARING-v3`, and `ALG-PERCEPTION-CHEMICAL-v3` explicitly in §11.4 and published §16.6 closing inputs, outputs, constants, canonical tie-break keys, and Philox RNG domain tags for all `36` `ALG-*-v3` algorithms.
  4. **Appendices Updated:** Linked all new sections in Appendix A and closed `OB-02` in Appendix B (leaving only `OB-03`).
- **`3.0.3` (Item 5 — External Inputs Closed, Exhaustive Appendix A & Empty Appendix B):**
  1. **Ring-1 Pin Policy & Lock Schema (§1.4.1):** Defined newest-stable-upstream-release pin policy at vendoring time, the complete `third_party/third_party.lock.toml` schema (`[[dependency]]`, `[[build_tool]]`, `[[data_asset]]`), offline configure-time `VerifyDependencyLock.cmake` BLAKE3/SHA-256 verification, and honest public dependency disclosure transition starting at `3.0.0`.
  2. **Build-Tool Shader Compiler Lock (§2.3.1):** Pinned offline GLSL 460 -> SPIR-V 1.6 compiler (`glslangValidator` / `glslc`) by version and SHA-256 (`LunarG Vulkan SDK 1.4.363.1` on Windows x64 + host `glslang-tools` package lock on Linux) with mandatory zero runtime linkage.
  3. **CMUdict G2P/Lexicon, Unicode 16.0.0 UCD & OFL Font Subsets (§15.4.1, §15.4.2, §15.5.2):** Pinned `cmusphinx/cmudict` (`BSD-2-Clause`) to replace the `744`-entry bootstrap lexicon in Phase 9; pinned Unicode 16.0.0 UCD files (`Unicode-3.0`) including verified `BidiTest.txt` / `BidiCharacterTest.txt` SHA-256 digests and `NormalizationTest.txt`; and specified deterministic embedded **Noto Sans** and **Noto Naskh Arabic** (`OFL-1.1`) glyph subsets under `assets/fonts/`.
  4. **Appendix A Exhaustive Closure & Empty Appendix B:** Replaced the Appendix A summary table with Table A.1 (all 97 numbered headings of prior `SPECIFICATION.md`) and Table A.2 (all 4 Parts, sections `0`–`98`, and Appendices `A`–`KQ` of `v2.2.1`); removed `OB-03`, leaving Appendix B empty (`0` open items).
- **`3.0.4` (M1 CI Hardening — Upstream Linux `glslang` Pin Amendment):**
  1. **Pinned Upstream Linux Shader Compiler (§1.4.1, §2.3.1):** Replaced the distro `glslang-tools` package reference on Linux x64 and ARM64 with upstream `KhronosGroup/glslang 16.7.0`, verified by SHA-256 via `scripts/install_pinned_glslang.sh` (`glslang-16.7.0-linux-x86_64-release.tar.gz` SHA-256 `d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c` on Linux x64; source archive `16.7.0.tar.gz` SHA-256 `68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e` built standalone on Linux ARM64). Appendix B remains empty (`0` open items).
- **`3.0.5` (Item 5a Audit — Internal Contradiction Reconciliation under Decision 1):**
  1. **Lockfile License Digest Field (§1.4 vs. §1.4.1):** Unified `§1.4` on `license_file_sha256` matching the §1.4.1 `third_party.lock.toml` schema and offline verification rule.
  2. **`ImmediateDeck` Static Target Isolation (§2.2, §15.5.1):** Clarified that `ImmediateDeck` builds as an isolated dev-only static library target (`islwe_debug_deck`, depending only on pure-CPU `HudCanvas` + `L6_text`) separate from Ring-0 `L7_tools_common`, so `islwe_game` may link Ring-0 CLI/mod utilities from `L7_tools_common` while `cmake/VerifyLayering.cmake` strictly forbids `islwe_game` and `islwe_headless` from linking or including `ImmediateDeck`.
  3. **`ALG-GEO-PROVINCE-VORONOI-v3` Lattice & Jitter (§5.1 vs. §16.6.1):** Unified §16.6.1 with §5.1 (`1,073.74 km` `MacroCoord` lattice `kMacroExtentMm`, central `[0.25, 0.75]` jitter, `3×3×3` stencil).
  4. **`ALG-GEO-STRATA-IMPLICIT-v3` Fault Dip & Unfaulted Strata (§5.3 vs. §16.6.1):** Unified §16.6.1 with §5.3 (`[48..78 deg]` dip, hanging-wall unfaulting prior to evaluating continuous folded horizons `68 m` + `42 m` fBm, bed thickness `>= 512 mm`).
  5. **`ALG-GEO-ORE-DISPATCH-v3` Ore Lattice & `grade_ppm` (§5.3 / §5.3.1 vs. §16.6.1):** Unified §16.6.1 with §5.3 and §5.3.1 (`16,384 mm` global ore-block lattice including `MacroCoord`, integer `grade_ppm`).
  6. **`VerticalMorphologyProfile` Exhaustion `FailureKind` (§6.2.2 vs. §3.1):** Replaced nonexistent `FailureKind::GenerationFailure` in §6.2.2 with `FailureKind::UnsatisfiableConstraint` (error code `"GENERATION_PROFILE_UNSATISFIED"`), preserving §3.1's closed 14-value `FailureKind` enum.
  7. **`ALG-MESH-DUAL-CONTOUR-v3` Parameters (§7.2 vs. §16.6.1):** Unified §16.6.1 with §7.2 (`SurfaceFieldFn + Chunk16³ SdfBricks`, 2-cell global border halo `[0, N+4]³`, `HeroLOD 256 mm` / `LOD0 1,024 mm` / `LOD1 2,048 mm`, 12-sweep Jacobi eigensolver `rank_eps = 2^-40 * lambda_max`, Tikhonov `lambda = 0.08`, `[2 mm, Delta_mm - 2 mm]³` snap, Nielson asymptotic decider + saddle-through-saddle 2-manifold fan).
  8. **`PlayerState` V3 Tag (§16.1.3):** Updated `segment_type = 10` native V3 `PlayerState` magic label in §16.1.3 to `PLS4` (`120 kHz` ticks, `mK`; retaining `PLS1`/`PLS2`/`PLS3` V2 import). Appendix B remains empty (`0` open items).
- **`3.0.6` (Item 5a Step 2 — `ImmediateDeck` Placement & Pure-CPU Layering Resolution under Decision 1):**
  1. **`ImmediateDeck` Restored to `libs/L7_tools_common/` (§2.2, §15.5.1):** Undoes Item 2 of `3.0.5` and restores `ImmediateDeck` (`immediate_deck.{hpp,cpp}`) physically to `libs/L7_tools_common/` (`3.0.4` placement). Records the `SpecAmbiguity` resolution: shipped `islwe_game` and `islwe_headless` both link Ring-0 `ISLWE::tools_common` (`CliArgs`, `.islwepak`, audit), while §2.2 Rule 3 forbids `islwe_game` from linking or including `ImmediateDeck`, §2.2 Rule 2 forbids `islwe_headless` from linking `L6_text`/`vulkan.h`, and §1.4 keeps `ISLWE::tools_common` Ring-0. Therefore `libs/L7_tools_common/` builds two isolated static targets with disjoint include trees: Ring-0 `ISLWE::tools_common` (`include/`) and dev-only pure-CPU `ISLWE::debug_deck` (`debug_deck_include/`, `debug_deck_src/`).
  2. **Pure-CPU `HudCanvas` Extraction (`ISLWE::hud_canvas`, §2.2, §15.5.1):** Moves `HudCanvas` into pure-CPU `ISLWE::hud_canvas` (`libs/L7_render_vk/hud_include/`, `src/hud_canvas.cpp`, linking ONLY `ISLWE::render_types` + `ISLWE::text`), so `ISLWE::debug_deck` links ONLY `ISLWE::hud_canvas` + `ISLWE::text` with **zero** `ISLWE::render_vk` and **zero** `vulkan.h`, enforced alongside `_ring0_targets` (`islwe_release_support`, `islwe_tools_common`) by `cmake/VerifyLayering.cmake`. Appendix B remains empty (`0` open items).
- **`3.0.7` (Phase 5D — Part 9 Gas Species, Thermal Conduction PDE & Davy Lamp Reconciliation under Decision 1):**
  1. **§9.1 vs. §9.2.1 8-Species Slot Reconciliation:** Reconciles the legacy `v2.3.3` `SmokeSpores` wording in §9.2.1 with §9.1's 8-species inventory (`N2`, `O2`, `CO2`, `CH4`, `CO`, `H2S`, `H2O_vapor`, `Radon_Spores`), freezing exact slot indices and centi-molar masses (`g/mol × 100`): `0 = N2 (2801, exempt)`, `1 = O2 (3200, exempt)`, `2 = CO2 (4401 -> Zone 0)`, `3 = CH4 (1604 -> Zone 2)`, `4 = CO (2801 -> Zone 2)`, `5 = H2S (3408 -> Zone 0)`, `6 = H2O_vapor (1802 -> Zone 2)`, `7 = Radon_Spores (22200 -> Zone 0)`.
  2. **§9.2 / §9.2.1 Exact Molar Stoichiometry, `Gamma_G` Shockwave & Jolt Blast Impulse:** Sets standard combustion outputs to `co2 = floor(o2_burn * 90 / 100)`, `co = floor(o2_burn * 8 / 100)`, and `h2o_vapor = o2_burn - co2 - co` (`0-µmol` molar balance; soot deposited to `M.soot_u16`), firedamp deflagration (`CH4 + 2 O2 -> CO2 + 2 H2O_vapor`) to `-react_ch4 CH4`, `-2*react_ch4 O2`, `+react_ch4 CO2`, `+2*react_ch4 H2O_vapor` (`0-µmol` balance) with `1/8` `H2O_vapor` afterdamp conduit push via `GasMicromoles` `FluxReceipt`s, multi-hop `Gamma_G` shockwave propagation (`<= 4` hops through open unblocked edges, `240 kPa >> hop`, blocked by closed doors), and Jolt blast impulse (`radius = 16,000 mm`, `peak_impulse = 250,000 mN·s`).
  3. **§9.2.1 Exact Integer Thermal Energy & Rock/Ice Wall Conduction PDE:** Defines chamber air heat capacity `C_gas = max(1,000, floor(capacity_mL * 1,206 / 1,000,000))` (`mJ/mK`), wall shell heat capacity `C_wall = 10 * C_gas`, exact energy representation `E = C * T_mK + rem_mJ` (`0 <= rem_mJ < C`), rock conductivity `k_rock = 2,800 mW/(m·K)` vs. ice conductivity `k_ice = 2,200 mW/(m·K)` (when `ice_mass_mg > 0 || T_mK <= 273,150`), and equilibrium-clamped gas-wall and wall-wall Fourier conduction plus advective conduit/`SpatialGasGrid` heat transport emitting `EnergyMilliJ` (`subtype = 3`) `FluxReceipt`s with `0 mJ` drift.
  4. **§9.2 Davy Lamp `>= 5.0% CH4` State:** Clarifies that whenever `!flame_extinguished` (`1000 * X_O2 >= 125`), `1000 * X_CH4 >= 50` sets `gauze_blue_flame = true`, `audible_hiss = true`, `methane_halo_q16 = 65536`, and `SafetyLampFlameState::GauzeBlueFlameHiss` (for all `CH4 >= 50`, including above UEL `150`, while `explosive_envelope` remains `CH4 in [50, 150] && O2 >= 120`). Appendix B remains empty (`0` open items).
- **`3.0.8` (Work Item 6 — Part 9 Fracture & Talus Volume Conservation Discretization Bounds under Decisions 1 & 2):**
  1. **§9.3.2 Volume Conservation Discretization Bounds:** Records the exact integer-representation tolerances and mathematical/engineering reasons across the four fracture-to-talus stages: Voronoi shard sum (`<= 1 mm^3` per shard, `<= 24 mm^3` for `<= 24` shards), `DebrisTalusBake` `magnitude_q16` semantic commit (`<= 1,000 mm^3` = `1 mL`), authoritative `Dcal` `DepositTalus` integer-mm hemisphere radius (`<= 0.5%` for valid collapse domes `R >= 300 mm`, since `|\Delta V|/V <= 3 |\Delta R|/R = 1.5/R`), and `128 mm` center-sampled `SparseChunkVolume` voxel lattice deposit above a flat floor (`<= 8.0%` for `R >= 1,000 mm`, driven by the `h/2 = 64 mm` basal offset `~ 3h/(4R)` and discrete cubic boundary rounding). Appendix B remains empty (`0` open items).
- **`3.0.9` (Work Item 4 — Part 9 Radius-Dependent `128 mm` Voxel Volume Conservation Formula Amendment under Decisions 1 & 2):**
  1. **§9.3.2 item 4 Derived Radius-Dependent Bound:** Replaces the fixed `8.0%` `SparseChunkVolume` `DepositTalus` voxelization bound (which was tighter than its own `3h/(4R) = 9.6%` basal-offset term at `R = 1,000 mm`) with the derived bound `|V_vox - V_src| / V_src <= 5h/(4R) = 3h/(4R) + h/(2R)` (exact integer check `|V_vox - V_src| * 4R <= V_src * 5h`) for `h = 128 mm` and `R >= 1,000 mm` (`16.00%` at `1,000 mm`, `13.33%` at `1,200 mm`, `8.00%` at `2,000 mm`, `5.33%` at `3,000 mm`), deriving the `h/(2R)` non-basal budget explicitly from exact quadratic Euler–Maclaurin vertical-slice quadrature (`<= 0.0341 h/R` apex/truncation), `radius_mm` rounding + `isqrt128` floor expansion (`<= 0.0352 h/R`), and curved-cap 3D Gauss sphere lattice discrepancy (`<= 1.1 (h/R)^{3/2} <= 0.3935 h/R`; sum `0.4628 h/R < 0.5000 h/R = h/(2R)`). Gate 4 `4.37(c)` retains the strict `8.0%` check on the real collapse while sweeping all `128` sub-voxel floor heights and both horizontal voxel alignments across `R = 1,000..3,000 mm` (covering the `-12.40%` voxel-centered worst case at `R = 1,030 mm`). Appendix B remains empty (`0` open items).
- **`3.0.10` (Work Item 1 of `3.4.0` — Part 12 Throw by a Bite Amendment under Decisions 1 & 2):**
  1. **§12.1 item 8 Throw by a Bite:** The specification was silent on what a predator's bite does to the player's movement. The engine gives the player `4,800 mm/s` (as `v2.3.3` did), but loses it in the next step, because the controller derives its horizontal velocity from the player's input alone. Item 8 keeps that value and states how the push ends: kinetic friction by the coefficients that items 1 and §5.2 already use (`mu = 0.70` dry rock, `mu = 0.08` glacial ice), walls, `Mantle`, free flight, and placement of the player. Friction as the brake is an engineering choice: it needs no new constant, and it lets ice carry a thrown player as far as a running one. Appendix B remains empty (`0` open items).
- **`3.0.11` (Work Item 3 of `3.4.0` — Part 12 Routes Amendment under Decisions 1 & 2):**
  1. **§12.3 Tiers 0–2 (`ALG-NAV-HIER-ASTAR-v3`):** The contract named three graphs without saying what their nodes are, how large a district or region is, what a step costs on the upper levels, or when a level is used. Now stated: `16³` and `128³` chunks, areas named by their smallest chunk, the crossing of a cluster as the cost, and the promise that a way is found exactly when one exists. A far way need not be the cheapest one; that is what the levels save their work on.
  2. **§12.3 Passages:** Which edges of `Gamma_N` count, and that a passage must not depend on the order in which chunks join the world.
  3. **§12.3 Tier 3 (`ALG-NAV-VOLUME-SPARSE3D-v3`):** Costs of the `26` neighbours, no cutting of corners, no flight under water, no fish on land, and what the game bounds. Appendix B remains empty (`0` open items).
- **`3.0.12` (Work Item 3 of `3.4.0` — Part 11 Senses Amendment under Decisions 1 & 2):**
  1. **§11.4 Vision:** The contract named the light on the target and the line of sight, but no strengths of lamps, no reach, and no way to test the line. Now stated; the reach of the player's own lamp is the one the game had (`8.88 m`).
  2. **§11.4 Hearing:** The contract named bands, a portal graph and a noise floor without saying how many bands there are, how they add up, or where the graph has its nodes. Now stated: four bands of which the loudest decides, points in every room, and which noises mask. Thresholds and loudness are the game's.
  3. **§11.4 Smell:** The scent grid of `Hcal` has one value per room. Now stated, with how a room takes over the scent of the air that flows in, and who smells.
  4. **§11.4 Evidence:** Which part of a perception is kept in `Kappa`. Appendix B remains empty (`0` open items).
- **`3.0.13` (Work Item 1 of `3.4.1` — Part 11 Predator Lamp/Flare/Mimicry & Part 12 Firedamp Throw Amendment under Decisions 1 & 2):**
  1. **§11.4 Predator Chase Speed, Flare Dazzle & Mimicry:** States the chasing speed of predators (`2.6 m/s` only in a step in which a sighted predator sees the player with a lit lamp, otherwise `4.4 m/s`; the blind echo stalker stays at `4.2 m/s`), requires a clear line of sight within `6.5 m` for magnesium flare dazzle, and requires an open-air acoustic way within `24 m` for blind echo stalker voice mimicry.
  2. **§12.1 item 8 Throw by a Firedamp Explosion & Sluice Surge Current:** Caps the horizontal push from a `5%–15% CH4` deflagration within `10 m` at `6,000 mm/s` (`6 m/s`, about `2.6 m` on dry rock), gated strictly on a clear line from the blast to the player and braked/ended by the same rules as a bite; states that an active sluice flash-flood surge acts as a water current inside the character controller rather than a single-step velocity impulse. Appendix B remains empty (`0` open items).
- **`3.0.14` (Work Items 1–3 of `3.4.2` — Part 10 Portcullis & Part 15 Hit Mark Amendment under Decisions 1 & 2):**
  1. **§10.2.2 Portcullises in a Passage between Chunks:** The specification demanded that a lock never shuts the player in, but said nothing about the gates in the passages between two chunks: since `3.4.1` they close the whole passage, and their only lever stood on one side. Now stated: the state belongs to the gate, a lever stands on each side, the save has one entry per gate, how a gate moves, and that it stops above whatever stands under it.
  2. **§15.5.3 Marks of Hits:** The specification named directional captions, but no sign of where harm came from. Now stated: which harm has a place, how the mark points there, for how long, and the words beside it. Appendix B remains empty (`0` open items).
- **`3.0.15` (Work Item 1 of `3.5.0` — Part 12 Walkable Tiles Amendment under Decisions 1 & 2):**
  1. **§12.3.1 Whole Cells:** The profile gave lengths that are no multiple of a cell, and in four places two values for one thing: a radius of `320 mm` and of `1.25` cells, a height of `1,800 mm` and of `14..15` cells, a step of `450 mm` and of `3` cells, and three or four keys for ties. Now stated in whole cells: a step of `3` cells and `450 mm` at most, `2` cells from a wall and `1` from a ledge, a height of `15`, `10` and `6` cells, and ties by all four keys. The keys are named: a portal is the chunk that the way enters, a route the layer, the ordinal the polygon.
  2. **§12.3 Tier 3 (`ALG-NAV-WALK-RECAST-v3`):** What a tile is made from, what a way costs, how gates, changes of the ground and joining work, and what stays unlinked. `Detour` is not used: it adds up costs in fractions and breaks ties by the order in memory. The search over the polygons is the engine's own. Appendix B remains empty (`0` open items).
- **`3.0.21` (Work Item 1 of `3.7.0` — Base Document Restored):** Version `3.0.3` had filled gaps from the `2.x` engine, and its parameter sections demanded what the sections above them forbid, above all one room in every `32.768 m` chunk. Each change below goes back to the purpose of the base document `3.0.2`; Appendix B says what was decided where the base document leaves something open, and what was chosen in its sense.
  1. **§1.1, item 3 of the protocol:** A section with parameters `MUST NOT` narrow the section that it belongs to.
  2. **§7.4, §6.2.1, §6.1.1, §6.1.2, §6.2.2, Appendix C:** A chunk is a cut through what Region and District laid out. It makes no room, floor or opening of its own. The layout of earlier versions holds for worlds that were made with it, and only for those. The water table follows the aquifer, the radius of a passage follows its water, and the amounts of rock, passages and places are stated.
  3. **§5.3.1:** Order of the ore models as in §5.3.
  4. **§7.4 item 1, §16.3.1:** Fine rock near the player, sight to the end of every line, and no memory ceiling below those of §1.3.
  5. **§10.1.2, §10.2.1:** Sizes and numbers of dungeons, mines and settlements; a large dungeon has several sections.
  6. **§11.4, §12.3, §9.3.2:** Nothing stands still because it is far away; things move in the whole cube; rock dampens sound instead of cutting it off; smell uses the grid of §9.1; ladders, ropes, hoists, climbs and crawls are links; a chunk has one place on a route for each of its open spaces; heaps hold their volume to `1%`.
  7. **§14.3, §16.6:** Height-correlated Smith term and probes that know the direction of light, as the text of the base document asked for.
  8. **§15.6.1, §16.1.3, §16.1.5, §16.5:** Buttons for pause, radar and sprint; water and locks have one owner; a world keeps the generators that made it, and a program leaves a save alone whose generators it does not know; a replay of a played game has its creatures; light may be built before Phase 10.
  9. **§4.2:** A gate forgets receipts after one second of the world, and refuses an old one by its `tick`.
  10. **§10.3 item 3:** What is drawn of a place is what stops a body.
  11. **§9.3 item 3:** A new room bears its own roof, and a roof that gives way comes down from where it is.
  12. **§9.2:** Lamp, voice and flame ask one sampler, and firedamp burns as the pocket that the flame met.

- **`3.0.20` (Work Item 4 of `3.6.0` — Part 12 Layers of Rooms Amendment under Decisions 1 & 2):**
  1. **§12.3 `ALG-NAV-WALK-RECAST-v3`:** Tiles of chunks above each other had no passage, so a slope through the level between two layers of rooms had none either, and scene `S02` asks for one. Now stated which tile a floor belongs to, how a step between two of them joins their polygons, and what becomes of ground too small for `Recast`.
  2. **§12.1 item 8 Throw after Loading:** It said that loading a save ends a throw. §16.1.3 item 7 asks since `3.0.18` that a loaded game goes on step for step, so that held only for saves without a `PlayMoment`. Now stated so. Appendix B remains empty (`0` open items).

- **`3.0.19` (Work Item 3 of `3.6.0` — Part 11 Realization Levels Amendment under Decisions 1 & 2):**
  1. **§11.4 item 3 `ALG-REALIZATION-ASSIGN-v3`:** The contract named five levels, a bonus, an order and a tag, but neither what a priority is, nor from which one on a creature has a level, nor how many each level holds, nor what an animal is in the books. Now stated, with what each level does and when it changes. The `1,500` of `R4` are those of the retired draft 2.2.1; all other numbers are chosen so that a creature comes and goes `57 m` away or farther. Appendix B remains empty (`0` open items).

- **`3.0.18` (Work Item 2 of `3.6.0` — Part 16 Moment of Play Amendment under Decisions 1 & 2):**
  1. **§16.1.3 item 7 `PlayMoment` (`segment_type = 14`):** §11.4 item 3 makes the state of creatures and things authoritative, but no place said that a loaded game goes on as one that was not left, nor where a save keeps what a step reads besides: blows, sounds, gates on their way and the known ground. Now stated, with a form that has one spelling, and with what a reader does without it. Appendix B remains empty (`0` open items).

- **`3.0.17` (Work Item 2 of `3.6.0` — Part 16 Replay Amendment under Decisions 1 & 2):**
  1. **§16.1.5 `ISLWE-REPLAY-V4`:** Since §11.4 item 3 the state of the world holds its creatures, things and heaps of loose rock, which the hash of a replay would have to repeat, although a replay holds the commands of the player and no creature lives in the world that it makes. Now stated: all hashes of a replay leave them out, the format has a new version, and a replay of an older version is refused by its name instead of being converted.
  2. **§16.1.3 Item 6:** Several creatures or things of a room can have the same id, and a room did not say which of them had changed. Now stated: it holds all of them, in the order of the plan. Appendix B remains empty (`0` open items).

- **`3.0.16` (Work Item 1 of `3.6.0` — Part 16 Population Segment Amendment under Decisions 1 & 2):**
  1. **§16.1.3 Item 6 `Population` (`segment_type = 13`):** §11.4 item 3 gives every creature, every thing and every heap of loose rock one owner, `World::E`, but §16.1.3 had no place for them in a save. Now stated: what is stored, in which form, to which `Checkpoint` it belongs, and what a version without the segment does with it. Only what differs from the plan of a room is stored: the rooms streamed in one hour of running hold about `85,000` creatures and things, and with `80,000` of them the hash of the world takes `64 ms` and a save `330 ms`, where a fifth of a step, `10 ms`, is what they may take. Appendix B remains empty (`0` open items).

---

## Table of Contents

1. [Part 1 — Product Charter, Governance Safeguards, Reconciled Conventions & Two-Ring Dependency Lock](#part-1--product-charter-governance-safeguards-reconciled-conventions--two-ring-dependency-lock)
2. [Part 2 — Acyclic Repository Graph, CMake Build & Offline SPIR-V/Table Codegen](#part-2--acyclic-repository-graph-cmake-build--offline-spir-vtable-codegen)
3. [Part 3 — Foundational Math, Crypto, `Philox-4x32-10`, Power-of-Two $\mathbb{Z}^3$ Coordinates & `120 kHz` Time](#part-3--foundational-math-crypto-philox-4x32-10-power-of-two-z3-coordinates--120-khz-time)
4. [Part 4 — Typed 23-Channel State Model, Concurrent Proposals & 56-Byte-Header `UPGX` / 86-Byte `FluxReceipt` Protocol](#part-4--typed-23-channel-state-model-concurrent-proposals--56-byte-header-upgx--86-byte-fluxreceipt-protocol)
5. [Part 5 — Multiscale 3D Geology, 6 Crustal Depth Regimes, Geochemistry & 6-Model Ore Genesis](#part-5--multiscale-3d-geology-6-crustal-depth-regimes-geochemistry--6-model-ore-genesis)
6. [Part 6 — Regional 9-Process Piezometric Speleogenesis, Ice Caves, N-Way 3D Weaving & Grounded Speleothems](#part-6--regional-9-process-piezometric-speleogenesis-ice-caves-n-way-3d-weaving--grounded-speleothems)
7. [Part 7 — Sparse `128 mm` SDF Bricks, 6-Face QEF Dual-Feature Meshing & GPU Cluster DAGs](#part-7--sparse-128-mm-sdf-bricks-6-face-qef-dual-feature-meshing--gpu-cluster-dags)
8. [Part 8 — Multiscale Conserved Hydrology (`F0`–`F2` Authoritative $\to$ `F3` Presentation APIC/FLIP) & Acid Mine Drainage](#part-8--multiscale-conserved-hydrology-f0f2-authoritative--f3-presentation-apicflip--acid-mine-drainage)
9. [Part 9 — Stratified 3-Zone & Spatial Gas, Davy Safety-Lamp Physics, Barometric Wind, Fire & Jolt Hoek-Brown Fracture](#part-9--stratified-3-zone--spatial-gas-davy-safety-lamp-physics-barometric-wind-fire--jolt-hoek-brown-fracture)
10. [Part 10 — Constructed Grammars, Bidirectional Locks, Non-Softlock Dungeons, Historical Mines & Hydraulic Cities](#part-10--constructed-grammars-bidirectional-locks-non-softlock-dungeons-historical-mines--hydraulic-cities)
11. [Part 11 — Genesis & `HistoricalFrontier` Civilizations, 12-Species Troglomorphic Biosphere, Gram-Balanced Economy & Epistemic AI](#part-11--genesis--historicalfrontier-civilizations-12-species-troglomorphic-biosphere-gram-balanced-economy--epistemic-ai)
12. [Part 12 — 6-Mode Subterranean Locomotion, Siphon Diving, Skeletal/IK/Ragdoll Presentation & 4-Tier Recast/3D Navigation](#part-12--6-mode-subterranean-locomotion-siphon-diving-skeletalikragdoll-presentation--4-tier-recast3d-navigation)
13. [Part 13 — Procedural 3D Asset Synthesis (Sub-mm `Manifold` CSG, 27+ Recipes), 12 Coupled PBR Classes & Sparse Virtual Texturing](#part-13--procedural-3d-asset-synthesis-sub-mm-manifold-csg-27-recipes-12-coupled-pbr-classes--sparse-virtual-texturing)
14. [Part 14 — Vulkan 1.3 Virtual-Geometry & Hybrid RT/PT Renderer, 64-Bit VisBuffer & Verbatim GLSL 460 Material-Resolve Compute Shader](#part-14--vulkan-13-virtual-geometry--hybrid-rtpt-renderer-64-bit-visbuffer--verbatim-glsl-460-material-resolve-compute-shader)
15. [Part 15 — 48 kHz Physical Audio, Sabine 8-Line Hadamard FDN + HRTF Acoustics, Adaptive Music, Unit-Selection + Klatt Speech & Vector Bidi UI](#part-15--48-khz-physical-audio-sabine-8-line-hadamard-fdn--hrtf-acoustics-adaptive-music-unit-selection--klatt-speech--vector-bidi-ui)
16. [Part 16 — `.islwe` V3/V2 Transactional Persistence, Local-Branch UX, Mod Security, 18-Scene (`S01`–`S18`) Oracles, Human QA & Raster-First Gates](#part-16--islwe-v3v2-transactional-persistence-local-branch-ux-mod-security-18-scene-s01s18-oracles-human-qa--raster-first-gates)
17. [Appendix A — Supersession Map](#appendix-a--supersession-map)
18. [Appendix B — Open Items](#appendix-b--open-items)
19. [Appendix C — Layout of Worlds Made before the Region Layout](#appendix-c--layout-of-worlds-made-before-the-region-layout)

---

# Part 1 — Product Charter, Governance Safeguards, Reconciled Conventions & Two-Ring Dependency Lock

## 1.1 Product Definition, Flat-Authority Governance & Claim-Honesty Safeguards

The **Infinite Subterranean Living-World Engine (`ISLWE-MONO-SPEC-3.0`, Version `3.0.21`)** specifies a complete, deterministic, offline-first, infinitely streamed, hyper-realistic three-dimensional subterranean universe engine, playable first-person underground survival and archaeology simulation, integrated Vulkan QA showcase and 3D causal world editor, offline 4K HDR cinematic exporter, and headless simulation/verification suite written in ISO C++23.

This document is a **flat-authority standalone specification**. All multi-document precedence tables, historical specification appendices, unpromoted 561-entry research catalogs, and unpinned `BLOCKED_UNVERIFIED_PIN` halting gates from predecessor documents are retired. Within this document:

- **`MUST` / `REQUIRED` / `SHALL`**: Mandatory requirement of every conforming build.
- **`MUST NOT` / `SHALL NOT`**: Absolute prohibition.
- **`SHOULD` / `RECOMMENDED`**: Default engineering behavior departing only with structured diagnostic disclosure.
- **`MAY` / `OPTIONAL`**: Capability-gated or profile-selected extension that `MUST NOT` alter authoritative world-state hashes when disabled or absent.

### Mandatory `SpecAmbiguity` STOP Protocol & 4-Stage Claim-Honesty Ladder

1. **Algorithmic Closure & `SpecAmbiguity` STOP Gate:**
   - Every baseline operation in `ISLWE-MONO-SPEC-3.0` is algorithmically closed. An autonomous implementation agent or engineer encountering any unresolved baseline parameter domain, numerical rounding rule, tie-break key, wire offset, or fallback policy `MUST` halt that specific work item and emit a structured `SpecAmbiguity { spec_id: "ISLWE-MONO-SPEC-3.0 (version 3.0.21)", section_anchor, unresolved_decision, candidate_interpretations[], invariants_at_risk[] }` record rather than silently inventing ad-hoc rules or substituting unverified heuristics. Independent DAG work items `MAY` proceed while the blocked item awaits resolution.
2. **Strict 4-Stage Claim-Honesty Ladder (Zero Self-Certification):**
   Implementations and release manifests `MUST` distinguish four strictly ordered maturity states—no earlier state implies any later state, and no automated agent may self-certify human perceptual quality:
   - `SpecificationClosed`: Zero unresolved normative design choices or missing wire/math definitions.
   - `ImplementationComplete`: All applicable `Ring 0` and `Ring 1` modules, shaders, tools, and tests compiled with zero placeholders or stubs on active profile paths.
   - `ConformancePassing`: 100% of automated unit, KAT, manifold/enclosure, conservation, `1T == NT` determinism, crash-recovery, optical oracle (`S13`/`S14`), security (`S16`), and target-hardware performance SLOs (`S01`–`S18`) pass with raw evidence hashes.
   - `CommercialAccepted`: `ConformancePassing` **plus** passing scores from independent human visual, audio, fluent TTS listener, and accessibility QA panels (§16.4).
3. **A Parameter Section Fills In, and Never Narrows:**
   - A section that gives parameters for another one (`x.y.1` for `x.y`, tables, budgets, contracts of §16.6) `MUST NOT` narrow, weaken or contradict that section or this one. Where two sentences do not fit together, the one that states the purpose holds, and the next version of this document settles the conflict. That an engine does something already is never a reason for a requirement.

### Non-Negotiable Core Axioms

1. **Procedural Causality Over Procedural Noise:** Every geological formation, cave conduit, ice glacier shelf, mineral deposit, speleothem, water body, gas pocket, structural collapse, mine drift, hydraulic machine, dungeon sanctum, settlement district, food web, trade caravan, rumor, parchment map, 3D asset, PBR material, and acoustic signature `MUST` derive from physical, chemical, ecological, or historical causality. Bounded stochastic fields supply micro-variation only within causal envelopes.
2. **True Pitch-Black Subterranean Realism & Kilometer-Scale Continuity:** No skybox, global directional sun, or artificial ambient floor exists underground. Sealed caverns without emitters have physical scene radiance $L = 0$. The engine `MUST` stream seamlessly from sub-centimeter wet fracture micro-geometry at $0.25\text{ m}$ inspection range out to $2\text{ km}+$ enclosed mega-caverns and multi-district underground cities without chunk-grid periodicity, boundary cracks, `96 m` fog curtains, or main-thread stalls.
3. **Strict Epistemic & Realization Separation:**
   $$\text{ProceduralBaseline} \neq \text{CurrentWorldTruth } (\Theta, \mathcal{D}) \neq \text{AgentBelief } (\Kappa_a) \neq \text{CulturalHistoriography } (C_f)$$
   Non-player agents `MUST NEVER` read $\Theta$ or unseen geometry directly; every decision consumes local photonic/acoustic/olfactory perception and finite-latency $\Kappa_a$ beliefs. Distant populations transition across five realization tiers (`R0`–`R4`) with exact wide-integer conservation; authoritative hydrology lives strictly in tiers `F0`–`F2` with exact conservation, while `F3` APIC/FLIP executes strictly as `LocalPhysical` visual presentation.
4. **Hardware-Independent World Truth:** Renderer tier (`A0`–`A4`), frame rate, temporal upscaling, frame generation, GPU vendor, worker thread count (`1T == NT`), audio device presence, and UI locale `MUST NOT` alter `identity_hash`, `gameplay_hash`, or `.islwe` authoritative state hashes.

## 1.2 Master Reconciliation Table (Unified Mathematical & Binary Conventions)

To eliminate sign inversions, clock drift, seed breakage, and wire-size mismatches across all subsystems, every module in `ISLWE-MONO-SPEC-3.0` `MUST` obey the following single set of reconciled conventions:

| Domain | Canonical `ISLWE-MONO-SPEC-3.0` Contract |
|---|---|
| **Coordinate Frame** | Right-handed Cartesian metric space: $+X$ East, $-X$ West, $+Y$ Up/Zenith, $-Y$ Down/Crustal Depth ($Z_{\text{depth}} = -Y$), $-Z$ North (camera forward at `yaw = 0, pitch = 0`), $+Z$ South. Spatial vertical shifts (`+Y` upward into ceiling rock, `-Y` downward into floor rock) are distinct from scalar SDF field signs. |
| **SDF Sign Convention** | **Solid-Negative / Void-Positive:** $D(\mathbf{p}) < 0 \Rightarrow \text{Solid Host Rock / Masonry / Ice}$; $D(\mathbf{p}) = 0 \Rightarrow \text{Isosurface}$; $D(\mathbf{p}) > 0 \Rightarrow \text{Open Traversable Void / Fluid Space}$. Outward rock-to-void surface normal is $\mathbf{n}(\mathbf{p}) = +\nabla D(\mathbf{p}) / \|\nabla D(\mathbf{p})\|_2$. |
| **CSG Operators ($D < 0$ Solid)** | Solid union: $D_{A \cup B} = \min(D_A, D_B)$. Solid intersection: $D_{A \cap B} = \max(D_A, D_B)$. Void excavation (carving cavity $V$ where $D_V > 0$ inside cavity out of rock $R$): $D_{R \setminus V} = \max(D_R, D_V)$ (smooth: $\operatorname{smax}(D_R, D_V, k) = -\operatorname{smin}(-D_R, -D_V, k)$). Solid insertion (adding solid speleothem/masonry $S$ where $D_S < 0$ inside solid): $D_{\text{with\_solid}} = \min(D, D_S)$. |
| **Scoped 3D Chamber Floor Rule** | Uncarved background rock is $D_{\text{bg}}(\mathbf{p}) = -16{,}384\text{ mm}$. A chamber shell with $D_{\text{shell}}(\mathbf{p}) > 0$ inside its 3D cavity applies its local floor **strictly inside its own positive support**: $D_{\text{chamber}}(\mathbf{p}) = \min\!\big(D_{\text{shell}}(\mathbf{p}),\; p_y - y_{\text{local\_floor}}(p_x, p_z)\big)$. Outside $D_{\text{shell}} > 0$, $D_{\text{chamber}} \le D_{\text{shell}} < 0$, so upper chamber floors **never seal deeper chunks** $(c_x, c_y - k, c_z)$. Vertical shafts unite via $\max(D_{\text{world}}, D_{\text{shaft}})$ *after* chamber floors, punching cleanly across vertical chunk faces. |
| **Master Seed Key & V2 Compatibility** | Canonical BLAKE3 key-derivation context string is **`"ISLWE/MASTER-SEED-KEY/v1"`** (permanently frozen across V1/V2/V3 so identical `Seed128` inputs derive bit-identical `WorldKey`s). `"V2"` denotes saves and worlds produced by this repository's `2.x` releases (`2.3.3` generators frozen as the pinned V2 generator bundle in §16.1.3). Domain tags carry algorithm versions (`"ISLWE/.../v3"` for V3 multiscale generators; `"ISLWE/.../v2"` retained when replaying pinned V2 worlds). |
| **Authoritative Chronology & SI Units** | `kWorldTicksPerSecond = 120,000` (`int64_t` ticks; $\pm 2.42 \times 10^6$ years range). Exact intervals: `120 Hz` $= 1{,}000$ ticks; `60 Hz` $= 2{,}000$ ticks; `30 Hz` $= 4{,}000$ ticks; `20 Hz` ($50\text{ ms}$) $= 6{,}000$ ticks; `1 ms` $= 120$ ticks. Legacy V2 `1 ms` timestamps convert via `ticks_v3 = checked_mul_i64(ticks_v2_ms, 120LL)`. All temperatures in authoritative state use integer **milliKelvin (`mK`)** (`273,150 mK == 0.0 °C`; `310,150 mK == 37.0 °C`). Deep geological time uses `GeologicAgeYears { int64_t years_before_present; }`. |
| **Spatial Hierarchy (Power-of-Two mm)** | `1 mm` base $\to$ `2–8 mm` object-local small-prop CSG grid $\to$ `128 mm` ($2^7$) world SDF edit voxel $\to$ `256 mm` ($2^8$) hero cavern/architecture contour cell $\to$ `1,024 mm` ($2^{10}$) standard chunk contour cell $\to$ `2,048 mm` ($2^{11}$, $16^3$ voxels) sparse brick $\to$ `32,768 mm` ($2^{15}$, $32.768\text{ m}$) 3D Chunk $\to$ `65,536 mm` ($2^{16}$) Cell $\to$ `524,288 mm` ($2^{19}$, $524.288\text{ m}$, $16^3$ chunks) District $\to$ `4,194,304 mm` ($2^{22}$, $4.194\text{ km}$, $8^3$ districts) Region $\to$ `1,073,741,824 mm` ($2^{30}$, $1{,}073.74\text{ km}$) Macro-Province. |
| **64-Bit Visibility Buffer Packing** | Single-pass `VK_KHR_shader_atomic_int64` `atomicMax` on `R64_UINT` (aliased as `RG32_UINT` for `imageLoad`), or mandatory two-pass fallback (reversed-Z `D32_SFLOAT` depth pre-pass with `VK_COMPARE_OP_GREATER_OR_EQUAL` followed by `VK_COMPARE_OP_EQUAL` `RG32_UINT` ID write): bits `[63:32]` (`g` word) = `32-bit Reversed-Z Float Depth`; bits `[31:0]` (`r` word) = `(visible_cluster_id_25bit << 7) | (tri_id_7bit & 0x7Fu)` (`0` = background clear; `1 .. 33,554,431` indexing `VisibleClusterBuffer`). |
| **Persistence, `EventStub` & `UPGX`** | `.islwe` V3 (`magic = "ISLWEWLD"`, `container_version = 3`, record magic `"IWR3"` = `0x33525749u`) + transparent V2 migration reader (`"IWR2"` = `0x32525749u`), codecs `0` (`None`), `1` (`LzBlock`), `2` (`FramedLzBlock`), `3` (`ZstdFrame`), **`124-byte` base `EventStubRecord`** (`record_type = 7` / `segment_type = 12`), and **`56-byte`-header `UPGX` `FluxLedgerRecord`** (`record_type = 8` / `segment_type = 11`) wrapping 86-byte `FluxReceipt`s. |

## 1.3 Determinism Classes, Operating Profiles, and Hardware Capability Tiers

### Determinism Classes (`DeterminismClass`)

Every schema field, channel, and task `MUST` declare one `DeterminismClass`:

1. `AuthoritativeBitStable (1)`: Bit-for-bit identical across all compilers, OS targets, CPU architectures (x86_64 / ARM64), and worker thread counts (`1..64`). Required for IDs, RNG, integer coordinates, conservation ledgers, `Q16.16` math, `Theta`, `Dcal`, `Xi`, `Lambda`, `Kappa`, and `.islwe` canonical checkpoint hashes.
2. `AuthoritativeSemantic (2)`: Bounded `binary64` (`/fp:strict`, FMA contraction disabled, `ScopedDeterministicFp`) or Jolt fixed-tick state whose persistent outcomes cross quantized integer commit barriers (`PhysicsSemanticCommit`, `FluxReceipt`), producing identical authoritative hashes within certified toolchain classes.
3. `LocalPhysical (3)`: Active `R4` Jolt rigid-body microstate prior to semantic barrier quantization, `F3` APIC/FLIP waterfall/splash fluid presentation (one-way consumer of `F0`–`F2`; never mutates authoritative `Hcal` or emits `FluxReceipt`s), and XPBD secondary cable/cloth motion.
4. `DerivedCache (4)`: Regenerable cluster-DAG meshlets, `Manifold` prop meshes, virtual texture pages, Jolt BVHs, `Recast` navigation tiles, BLAS/TLAS acceleration structures, and TTS audio buffers keyed by content BLAKE3 digest.
5. `CosmeticNondeterministic (5)`: Frame-rate interpolation, GPU particles, temporal denoiser/upscaler histories, and uncommitted pre-exposure Edge-LLM drafts.

### Operating Profiles & Hardware Capability Tiers (`A0`–`A4`)

- **Operating Profiles:**
  - `U-LIVE` (Default): Real-time persistent infinite subterranean world simulation, exploration, and survival.
  - `U-BOUNDED`: Deterministic bounded cave/dungeon/settlement generation with bidirectional authored constraints and glTF 2.0 / `.obj` scene export.
  - `U-CINE` (Optional Extension): Immutable world-snapshot camera-spline solver and offline 4K HDR / 48 kHz binaural media exporter.
  - `U-LAB` (Optional Extension): Isolated sandbox for experimental continuum (MLS-MPM/IPC) or neural-cache benchmarking; forbidden from writing `U-LIVE` saves.

| Tier | Hardware Envelope | Output / Internal Scale | Real Frame Target | RAM / VRAM Soft Cap | Active Render & Local Physics |
|---|---|---|---|---|---|
| `A0` Compat | 4–8 threads, shared iGPU, 16 GiB RAM | `1280×720` (`0.67–1.0`) | `30 Hz` (`33.33 ms` p95) | `4 GiB` / `1.5 GiB` | Indexed indirect cluster raster, local shadow cubemap + VSM static cache, bounded probe GI, `60 Hz` char / `20 Hz` env (`F0–F2`) |
| `A1` Raster | 6+ cores, 8 GiB dGPU, 16–32 GiB RAM | `1920×1080` (`0.67–1.0`) | `60 Hz` (`16.67 ms` p95) | `8 GiB` / `5 GiB` | GPU-driven 64-bit VisBuffer, clustered 3D lights, Virtual Shadow Maps, visibility-aware clipmap probe GI, froxel media, TAAU (`F0–F2`) |
| `A2` Hybrid RT | 8+ cores, HW RT 12 GiB dGPU, 32 GiB RAM | `2560×1440` (`0.67–1.0`) | `60 Hz` (`16.67 ms` p95) | `12 GiB` / `8 GiB` | 64-bit VisBuffer + KHR ray-query/RT pipeline, ReSTIR DI many-light shadows, RT DDGI probes, RT reflections, SVGF/à-trous denoise, `F3` `LocalPhysical` APIC/FLIP waterfall presentation |
| `A3` Path Trace | 8–16+ cores, HW RT 16–24 GiB dGPU, 32–64 GiB RAM | `3840×2160` (`0.50–0.75`) | `30 Hz` min / `60 Hz` stretch | `20 GiB` / `14 GiB` | Wavefront multi-bounce MIS path tracing (`1–2 spp`, `2–4` bounces), ReSTIR DI/GI reuse, demodulated temporal denoising, TAAU/vendor upscale, `F3` `LocalPhysical` APIC/FLIP presentation |
| `A4` Offline | Batch workstation (`U-CINE` / `REFIMG`) | Native `3840×2160+` (`1024+ spp`) | Non-real-time batch | Job-configured | Unbiased no-reuse MIS path-traced oracle & offline 4K HDR / 48 kHz binaural master render |

## 1.4 Two-Ring Dependency Architecture & Pinned 11-Library Lock Policy

### Ring 0 — Zero-Third-Party-Library Authoritative Kernel

`L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, and `L4_persistence` (except the isolated `codec_id = 3` Zstd wrapper TU) `MUST` link **zero external C/C++ libraries**—using only ISO C++23 standard headers and the first-party `BLAKE3-256`, `CRC-32C`, `Philox-4x32-10`, `WideInt128`/`256`, `Q16.16` transcendentals, 3D lattice/Worley noise, 256-bit exact geometric predicates, and `LzBlock`/`FramedLzBlock` implementations defined verbatim in Parts 3 and 16.

### Ring 1 — Surgical 11-Library Vendored Permissive Stack

Only the following **11 source-vendored, statically linked, permissively licensed C/C++ libraries** are permitted in `third_party/vendor/`, isolated strictly behind project-owned Ring-1 adapter interfaces (`BUILD_SHARED_LIBS=OFF`):

| # | Canonical ID | Upstream Release Line | SPDX License | Ring-1 Adapter Owner | Exact Permitted Scope (Zero Authority Leakage) |
|---|---|---|---|---|---|
| 1 | `SDL3` | `3.4.x` pinned commit | `Zlib` | `L6_platform` | Windowing, raw mouse/HID, gamepad, DPI, `VkSurfaceKHR`, low-latency audio device callback |
| 2 | `volk` (+ `Vulkan-Headers` `1.3.296+`) | `1.3.296+` pinned commit | `MIT` / `Apache-2.0` | `L7_render_vk` | Meta-loader dispatch to system Vulkan loader/ICD (GPU driver never statically linked) |
| 3 | `VulkanMemoryAllocator` | `3.2.x+` pinned commit | `MIT` | `L7_render_vk` | Device-local heap, virtual texture page pool, staging ring, and `VK_EXT_memory_budget` queries |
| 4 | `JoltPhysics` | `5.2.x+` pinned commit | `MIT` | `L4_physics` | `R4` convex/compound rigid bodies, CCD, ragdolls, Voronoi debris (`JPH_CROSS_PLATFORM_DETERMINISTIC=ON`), gated behind quantized `PhysicsSemanticCommit` |
| 5 | `Manifold` | `3.0.x+` pinned commit | `Apache-2.0` | `L2_geometry` / `L5_media` | Watertight solid mesh Boolean CSG for sub-millimetre discrete 3D props and closed Voronoi rock-fracture shards (`MANIFOLD_PAR=OFF`, `MANIFOLD_DOWNLOADS=OFF`; `DerivedCache` only) |
| 6 | `RecastDetour` | `1.6.x+` pinned commit | `Zlib` | `L4_navigation` | Multi-layer local walkable cave, stair, ramp, and bridge navmesh tiles (`DerivedCache`). Only `Recast` is used; the search over the polygons is the engine's own (§12.3) |
| 7 | `meshoptimizer` | `0.22+` / `1.x` pinned commit | `MIT` | `L2_geometry` | Cluster-DAG meshlet building (`64` verts / `124` tris), vertex cache/fetch optimization, locked-seam QEM simplification |
| 8 | `zstd` (`lib/` only) | `1.5.7` pinned commit | `BSD-3-Clause` | `L4_persistence` | Durable `.islwe` V3 archival segment compression (`codec_id = 3`) with bounded window size |
| 9 | `KTX-Software` (+ `BasisU`) | `4.3.x+` pinned commit | `Apache-2.0` | `L5_media` / `L7_render_vk` | 4-channel `BC7` (with `RGBA8` fallback) Sparse Virtual Texture page transcoding |
| 10 | `FreeType` | `2.13.x+` pinned commit | `FTL` | `L6_text` | Hint-consistent SDF/grayscale vector glyph rasterization from embedded permissive OTF/TTF fonts (Noto Sans + Noto Naskh Arabic) |
| 11 | `HarfBuzz` | `10.x+` pinned commit | `MIT-Modern-Variant` | `L6_text` | OpenType glyph shaping & mark positioning (paired with first-party UAX #9 Bidi & UTF-8 NFC in `L6_text`; zero `ICU4C` bloat) |

- **Optional Non-Required Feature Extensions:**
  - `libmysofa` (`BSD-3-Clause`, `ISLWE_ENABLE_MYSOFA_HRTF=ON`): Sits strictly behind an optional Ring-1 adapter library (`L6_audio_sofa`) that parses custom SOFA files into `L6_audio`'s plain-data `HrtfTable`; **`L6_audio` itself remains strictly Ring 0** with zero third-party includes or linkage, defaulting to its build-time-generated 72-direction spherical-head-and-pinna FIR HRTF table (§15.2).
  - `cgltf` (`MIT`, `ISLWE_ENABLE_GLTF_IO=ON`): Single-header glTF 2.0 `.gltf`/`.glb` interchange importer/exporter in `L5_media` / `islwe_mediagen` for external studio skeletal clips and `U-BOUNDED` scene export.
  - **Optional Vendor C-ABI Runtime Plugins (`ISLWE_ENABLE_VENDOR_PLUGINS=ON`):** External upscaler/denoiser DLLs/SOs (`DLSS`, `XeSS`, `FSR`, `NRD`) `MAY` load solely through the C11/C++23 64-bit C ABI `UpgBackendV1` (§14.5) using verified absolute paths and BLAKE3/SHA-256 manifest checks, with automatic fallback to native TAAU and SVGF/à-trous shaders.
  - **Optional Local Edge-LLM Process/Plugin (`ISLWE_ENABLE_EDGE_LLM=ON`):** Out-of-process or C-ABI sandboxed local text inference for non-authoritative `CommittedSurface` book/dialogue prose (§15.4 item 3), backed 100% by deterministic cultural grammar templates.
- **Explicit Exclusions:** `raylib`, `Dear ImGui`, `ICU4C`, `EnTT`, `Shewchuk predicates.c`, `LZ4`, `CGAL`, `FFmpeg`, `CUDA`/`OptiX`, and runtime scripting interpreters are **prohibited**.
- **`third_party/third_party.lock.toml` Schema:** Every vendored Ring-1 dependency entry `MUST` record `{ name, spdx_license, upstream_url, git_commit_sha1_40, source_tree_blake3_256, license_file_sha256, cmake_options[] }`, verified offline at configure time by `cmake/VerifyDependencyLock.cmake`.

### 1.4.1 Ring-1 Pin Policy, `third_party.lock.toml` Schema & Offline Lock Verification

1. **Vendoring & Pin Rule:** Each Ring-1 dependency in §1.4 (and any enabled optional extension) is vendored into `third_party/vendor/<vendor_subdir>/` **in the first §16.5 implementation phase that requires it** (`zstd` first in Phase 2 / release `3.0.0`), pinned strictly to the **newest stable upstream release tag/commit at or above the stated §1.4 version floor** at the time of vendoring. Floating branch refs, unpinned Git submodules, configure-time `FetchContent`/network downloads (`MANIFOLD_DOWNLOADS=ON`), and copyleft or non-commercial transitive dependencies are prohibited.
2. **Complete `third_party/third_party.lock.toml` Schema:** All vendored libraries, pinned offline build tools, and external data tables/fonts `MUST` appear in `third_party/third_party.lock.toml` under these three typed table arrays:

```toml
schema_version = 1

[[dependency]]
name                  = "zstd"
spdx_license          = "BSD-3-Clause"
upstream_url          = "https://github.com/facebook/zstd"
upstream_version      = "1.5.7"
git_commit_sha1_40    = "<40-hex commit SHA-1 recorded at vendoring>"
vendor_subdir         = "zstd"
license_file          = "third_party/vendor/zstd/LICENSE"
license_file_sha256   = "<64-hex SHA-256>"
source_tree_blake3_256 = "<64-hex deterministic sorted-path BLAKE3>"
first_phase           = 2
adapter_owner         = "L4_persistence"
cmake_options         = ["-DZSTD_BUILD_PROGRAMS=OFF", "-DZSTD_BUILD_SHARED=OFF", "-DZSTD_LEGACY_SUPPORT=OFF"]

[[build_tool]]
name                      = "glslangValidator"
role                      = "offline_spirv_compiler"
executable                = "glslangValidator"
version_string            = "1.4.363.1"
platform                  = "windows-x64"
sdk_or_package_version    = "LunarG Vulkan SDK 1.4.363.1"
binary_or_installer_sha256 = "c02932bd9a968b22d404536108adaacac908c081cd6b0113f5bfefc523dd0a6a"
linked_at_runtime         = false

[[build_tool]]
name                      = "glslangValidator"
role                      = "offline_spirv_compiler"
executable                = "glslangValidator"
version_string            = "16.7.0"
platform                  = "linux-x64"
sdk_or_package_version    = "KhronosGroup/glslang 16.7.0 (glslang-16.7.0-linux-x86_64-release.tar.gz)"
binary_or_installer_sha256 = "d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c"
linked_at_runtime         = false

[[build_tool]]
name                      = "glslangValidator"
role                      = "offline_spirv_compiler"
executable                = "glslangValidator"
version_string            = "16.7.0"
platform                  = "linux-arm64"
sdk_or_package_version    = "KhronosGroup/glslang 16.7.0 (tags/16.7.0.tar.gz)"
binary_or_installer_sha256 = "68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e"
linked_at_runtime         = false

[[data_asset]]
name                     = "ucd-16.0.0"
category                 = "unicode_ucd"
spdx_license             = "Unicode-3.0"
upstream_url             = "https://www.unicode.org/Public/16.0.0/ucd/"
upstream_version_or_commit = "16.0.0"
repo_path                = "third_party/data/ucd-16.0.0"
license_file             = "third_party/data/ucd-16.0.0/UNICODE-3.0-LICENSE.txt"
sha256                   = "<64-hex deterministic manifest SHA-256>"
```

3. **Offline Verification (`cmake/VerifyDependencyLock.cmake` & `THIRD_PARTY_NOTICES.md`):**
   - Computes sorted POSIX relative path + file-byte `BLAKE3-256` across each active `third_party/vendor/<vendor_subdir>/` and SHA-256 across each `license_file` and `[[data_asset]]`. Any digest mismatch, undeclared vendor directory, or `linked_at_runtime != false` build tool fails CMake configure offline.
   - `third_party/THIRD_PARTY_NOTICES.md` mirrors every locked `[[dependency]]` and `[[data_asset]]` with its verbatim upstream copyright notice and SPDX licence text.
   - Public dependency claims follow actual repository state: prior to Phase 2 (`3.0.0`) vendoring `zstd`, `third_party/vendor/` remains empty; from `3.0.0` onward, `README.md` and release notes explicitly list the vendored Ring-1 libraries active in that release.

---

# Part 2 — Acyclic Repository Graph, CMake Build & Offline SPIR-V/Table Codegen

## 2.1 Compiler, Floating-Point, and Sanitizer Discipline

1. **Standard & Encoding:** ISO C++23 (`cxx_std_23`), ISO C11 (`c_std_11`) for C-ABI test TUs, UTF-8 source/execution character sets (`/utf-8` on MSVC), LF line endings, `CMAKE_CXX_EXTENSIONS OFF`, hidden symbol visibility by default.
2. **Authoritative Floating-Point Discipline:**
   - All Ring-0 and physics/geometry targets `MUST` compile with `/fp:strict` (MSVC) or `-ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math` (Clang/GCC).
   - Every authoritative simulation tick and background generation worker `MUST` instantiate `ScopedDeterministicFp` at thread/task entry:
     ```cpp
     struct ScopedDeterministicFp {
         int prev_round{FE_TONEAREST};
         std::uint32_t prev_arch_fp_ctrl{};
         ScopedDeterministicFp() noexcept;  // Sets FE_TONEAREST; clears x86 MXCSR FTZ(bit 15)/DAZ(bit 6) or ARM64 FPCR FZ(bit 24)
         ~ScopedDeterministicFp() noexcept; // Restores previous thread FP environment
     };
     ```
   - Authoritative Ring-0 code `MUST NEVER` invoke `<cmath>` transcendentals (`std::sin`, `std::cos`, `std::tan`, `std::atan2`, `std::exp`, `std::log`, `std::pow`, `std::hypot`); it `MUST` use the `Q16.16` and integer root primitives in §3.2–§3.3.
3. **Warning & Sanitizer Policy:** `/W4 /permissive-` (MSVC) and `-Wall -Wextra -Wpedantic -Wconversion` (Clang/GCC), promoted to `/WX` / `-Werror` in `Determinism` builds. Zero unary negation on unsigned types (`0u - x` always). CI `MUST` build and pass `islwe_tests` (including a strict C11 compilation test of `upg_backend_v1.h`) under `Debug`, `Release`, `Determinism`, and `Sanitize` (`-fsanitize=address,undefined`).

## 2.2 Required 18-Target Acyclic Library & Application DAG

```text
islwe/
├── CMakeLists.txt
├── CMakePresets.json
├── SPECIFICATION.md
├── cmake/
│   ├── VerifyLayering.cmake          # Configure-time strict acyclic #include & target link verifier
│   ├── VerifyDependencyLock.cmake    # Offline BLAKE3 verifier for third_party/vendor/ vs lockfile
│   ├── CompileSpirvHeader.cmake      # Offline GLSL 460 -> validated constexpr uint32_t[] SPIR-V header
│   └── GenerateLookupTables.cmake    # Build-time deterministic generator for MC/DC, HRTF & FST tables
├── third_party/
│   ├── third_party.lock.toml         # Immutable commit + BLAKE3 lock for all 11 Ring-1 libraries
│   ├── THIRD_PARTY_NOTICES.md
│   └── vendor/{SDL3,volk,Vulkan-Headers,VMA,JoltPhysics,Manifold,RecastDetour,meshoptimizer,zstd,KTX-Software,freetype,harfbuzz}/
├── assets/
│   ├── fonts/                        # Embedded OFL/Apache-2.0 NotoSans + NotoNaskhArabic subset blobs
│   └── voices/                       # Optional licensed 48 kHz unit-selection voice packs (.islwevox)
├── libs/
│   ├── L0_core/                      # [Ring 0] Types, checked 64/128 math, CRC32C, BLAKE3, Philox, 3D coords, JSON/TOML, JobSystem
│   ├── L1_math/                      # [Ring 0] Q16.16, Horner trig/exp, CORDIC atan2, 3D grad/Worley noise, 256-bit predicates
│   ├── L1_config/                    # [Ring 0] Rule schemas, preset stack, disjoint identity/gameplay/presentation hashes
│   ├── L2_geometry/                  # [Ring 0+Manifold+meshoptimizer] SdfGraph, 128mm bricks, 6-face QEF DC mesher, Cluster DAGs
│   ├── L3_world/                     # [Ring 0] 23 typed channels, Proposal resolver, 56B-header UPGX / 86B FluxReceipt ledger, StreamDirector
│   ├── L4_persistence/               # [Ring 0+zstd] .islwe V3/V2 container, LzBlock/FramedLzBlock/Zstd, 7-phase commit, recovery
│   ├── L4_generation/                # [Ring 0] Multiscale geology, 9-process caves (incl. Ice), N-way weave, dungeons, mines, cities
│   ├── L4_physics/                   # [Ring 0+Jolt] 6-mode mm character controller, Jolt R4, Manifold Voronoi fracture, Ragdoll/IK
│   ├── L4_navigation/                # [Ring 0+RecastDetour] 4-tier macro/region/portal + multi-layer Recast walk & 3D swim/fly A*
│   ├── L5_simulation/                # [Ring 0] Genesis & Frontier history, F0/F2/F3 hydro, 3-zone/spatial gas, Hoek-Brown, ecology, economy, AI
│   ├── L5_media/                     # [Ring 0+Manifold+KTX] Sub-mm 27+ 3D recipes, 12 coupled PBR graphs, SVT baker, SFX, DP music, TTS
│   ├── L6_text/                      # [Ring 1: FreeType+HarfBuzz] UTF-8 NFC, UAX #9 Bidi, OpenType shaping, SDF glyph atlas + fallback bitmap
│   ├── L6_audio/                     # [Ring 0] Portal diffraction, 6-tap early refl, Sabine 8-line Hadamard FDN, HRTF binaural 6-bus mixer
│   ├── L6_audio_sofa/                # [Optional Ring 1: libmysofa] SOFA HRTF loader adapter populating L6_audio HrtfTable (when enabled)
│   ├── L6_platform/                  # [Ring 1: SDL3] Window, raw HID mouse, gamepad, Vulkan surface, SPSC 48 kHz audio pump, NDJSON QA socket
│   ├── L6_release_support/           # [Ring 0] Crash dump handler, redacted support bundle, SBOM/provenance manifest
│   ├── L7_render_vk/                 # [Ring 1: volk+VMA] Vulkan 1.3 render graph, 64-bit VisBuffer, VSM, ReSTIR/DDGI/PT, SVT, TAAU, HUD
│   ├── L7_tools_common/              # [Ring 0 + dev deck] Ring-0 ISLWE::tools_common (include/: CLI, .islwepak, audit) + isolated dev-only pure-CPU ISLWE::debug_deck (debug_deck_include/: ImmediateDeck)
│   └── L8_runtime/                   # [Ring 0+1] InfiniteWorldStreamer, origin rebasing, R0-R4/F0-F3 runtime coordinator, GameSession
├── apps/
│   ├── islwe_game/                   # Shipping playable 3D subterranean game (links HudCanvas; NEVER links ImmediateDeck)
│   ├── islwe_showcase/               # Integrated Vulkan 6-tab visual, lighting, physics, audio, TTS & persistence QA workbench
│   ├── islwe_editor/                 # Integrated Vulkan 3D causal world inspector, constraint author & Dcal editor
│   ├── islwe_headless/               # Zero-GPU/zero-SDL deterministic genesis, simulation, replay & statistical seed sweep runner
│   ├── islwe_worldtool/              # Offline audit, explain, diff, repair, compact, migrate, seedscan & conformance verifier
│   ├── islwe_mediagen/               # Offline procedural 3D mesh/meshlet, KTX2 SVT, WAV audio/TTS & U-CINE batch exporter
│   ├── islwe_assetc/                 # Deterministic .islwepak & CompiledFstV1 content/voice compiler
│   └── islwe_bench/                  # Automated CPU/GPU frame-percentile, optical oracle, conservation & memory SLO runner
└── tests/
    └── islwe_tests/                  # Self-contained C++23 + C11 unit, KAT, property, fuzz, manifold, conservation & S01-S18 runner
```

### Strict Layering & Isolation Rules (`cmake/VerifyLayering.cmake`)

1. A target at Layer $L_i$ `MUST NOT` `#include` or link against any target at Layer $L_j$ with $j > i$.
2. `L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, `L6_audio`, and `islwe_headless` `MUST NOT` include `vulkan.h`, `SDL3/*`, `Jolt/*`, `manifold/*`, `Recast.h`, `mysofa.h`, or external audio/font headers.
3. `islwe_game` `MUST NOT` link `ImmediateDeck` or editor override panels.

## 2.3 Build Configurations, Offline SPIR-V Compilation & Deterministic Table Codegen

- **Required CMake Configurations:** `Debug`, `Dev`, `Release`, `Determinism` (`/fp:strict` / `-ffp-contract=off`, `/WX` / `-Werror`, runtime determinism hash assertions enabled), and `Sanitize`.
- **Offline SPIR-V Compilation (`cmake/CompileSpirvHeader.cmake`):** Compiles every GLSL 460 compute, vertex, fragment, and ray-query shader offline using the pinned `glslangValidator` / `glslc` (`--target-env vulkan1.3`), validates the binary and descriptor bindings against Part 14 layout manifests, and emits `constexpr std::uint32_t kSpirv_<Name>[]` headers. The runtime `MUST NEVER` require a runtime shader compiler.
- **Deterministic Build-Time Lookup Tables (`cmake/GenerateLookupTables.cmake`):** Compiles and runs a host-C++23 generator (`islwe_tablegen`) during build to deterministically emit `constexpr` tables for Marching-Cubes/Dual-Contouring edge-component masks, 64-sample Halton/Sobol Owen-scrambled blue-noise tiles, 72-direction spherical-head-and-pinna default HRTF FIR taps, and base English ARPAbet G2P FST arcs.

### 2.3.1 Offline Build-Tool Shader Compiler Lock (`glslangValidator` / `glslc`)

The GLSL 460-to-SPIR-V compiler is strictly an **offline build tool** (`linked_at_runtime = false`) recorded by version and SHA-256 under `[[build_tool]]` in `third_party/third_party.lock.toml` and `build_manifest.json`:

- **Pinned Toolchains:** Windows x64 builds pin `glslangValidator` / `glslc` from LunarG Vulkan SDK **`1.4.363.1`** (`installer SHA-256 c02932bd9a968b22d404536108adaacac908c081cd6b0113f5bfefc523dd0a6a`, verifying `--version` before compile); Linux x64 and Linux ARM64 builds pin upstream **`KhronosGroup/glslang 16.7.0`** installed via `scripts/install_pinned_glslang.sh` (`glslang-16.7.0-linux-x86_64-release.tar.gz` SHA-256 `d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c` on Linux x64; `tags/16.7.0.tar.gz` SHA-256 `68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e` compiled standalone on Linux ARM64) instead of unpinned distro `glslang-tools`.
- **Invocation & Zero Runtime Coupling:** `cmake/CompileSpirvHeader.cmake` invokes the offline compiler with `-V --target-env vulkan1.3 --quiet` (stripping source paths so generated `constexpr std::uint32_t kSpirv_<Name>[]` byte arrays are byte-identical across build directories), validates SPIR-V magic `0x07230203` + descriptor bindings, and fails configure/release packaging (`dumpbin`/`ldd` checks) if any runtime target links `glslang` or `shaderc`.

---

# Part 3 — Foundational Math, Crypto, `Philox-4x32-10`, Power-of-Two $\mathbb{Z}^3$ Coordinates & `120 kHz` Time

## 3.1 Core Status, Error, Identity, and `120 kHz` Chronology (`namespace islwe`)

```cpp
namespace islwe {

enum class FailureKind : std::uint8_t {
    None = 0, InputValidation = 1, Overflow = 2, ParserBound = 3, Utf8Invalid = 4,
    SchemaMismatch = 5, ChecksumMismatch = 6, Cancelled = 7, ResourceExhausted = 8,
    UnsatisfiableConstraint = 9, StaleSnapshot = 10, DeviceLost = 11, SpecAmbiguity = 12,
    InternalInvariant = 13,
};

struct Error {
    FailureKind kind{FailureKind::InternalInvariant};
    std::string code;
    std::string message;
};

template <typename T>
using Result = std::expected<T, Error>;

struct StableId {
    std::uint64_t hi{};
    std::uint64_t lo{};
    [[nodiscard]] constexpr bool is_null() const noexcept { return hi == 0 && lo == 0; }
    friend constexpr bool operator==(StableId, StableId) noexcept = default;
    friend constexpr auto operator<=>(StableId, StableId) noexcept = default;
};

using ObjectId   = StableId;
using WorldId    = StableId;
using BranchId   = StableId;
using ProvinceId = StableId;
using RegionId   = StableId;
using DistrictId = StableId;
using Blake3Hash = std::array<std::uint8_t, 32>;
using Seed128    = std::array<std::uint8_t, 16>;
using WorldKey   = std::array<std::uint8_t, 32>;

inline constexpr std::int64_t kWorldTicksPerSecond  = 120'000LL;
inline constexpr std::int64_t kTicksPerMillisecond  = 120LL;       // Exact V2 1ms -> V3 tick conversion multiplier
inline constexpr std::int64_t kPhysicsStepTicks60Hz = 2'000LL;     // Exact 16.666... ms
inline constexpr std::int64_t kEnvStepTicks20Hz     = 6'000LL;     // Exact 50.0 ms

struct WorldTime {
    std::int64_t ticks{};
    friend constexpr bool operator==(WorldTime, WorldTime) noexcept = default;
    friend constexpr auto operator<=>(WorldTime, WorldTime) noexcept = default;
};

struct WorldDuration {
    std::int64_t ticks{};
    friend constexpr bool operator==(WorldDuration, WorldDuration) noexcept = default;
    friend constexpr auto operator<=>(WorldDuration, WorldDuration) noexcept = default;
};

struct GeologicAgeYears {
    std::int64_t years_before_present{};
};

struct EventId {
    WorldId world;
    BranchId branch;
    std::uint64_t sequence{};
    friend constexpr bool operator==(EventId, EventId) noexcept = default;
    friend constexpr auto operator<=>(EventId, EventId) noexcept = default;
};

} // namespace islwe
```

- **Endianness & StableId Registry:** All persisted or hashed multi-byte integers encode in two's-complement **little-endian** order (`encode_u16_le`, `encode_u32_le`, `encode_u64_le`). Procedural `StableId`s derive from `blake3_keyed_hash(WorldKey, domain_tag || kind_u16 || scope_16B || ordinal_u64 || collision_ordinal_u32)`: bytes `[0..15]` form `(hi, lo)` while the full 32-byte digest is retained in the world object registry to detect and deterministically increment `collision_ordinal_u32` on any hypothetical 128-bit truncation collision.
- **Deterministic Worker Pool (`JobSystem`):** Fixed `std::jthread` pool (`1..64` workers, `--threads 1` synchronous on caller thread). `parallel_for_deterministic(count, eval_fn, commit_fn)` executes `eval_fn(i)` under `ScopedDeterministicFp` into disjoint per-index slots `results[i]` and runs `commit_fn(i, results[i])` strictly in ascending `i = 0 .. count - 1` order at the barrier.

## 3.2 Checked 64/128/256-Bit Arithmetic, Exact Integer Roots & Floor Division

1. **Checked Signed 64-Bit Arithmetic:** `checked_add_i64`, `checked_sub_i64`, `checked_mul_i64`, and `checked_neg_i64` compute in unsigned/128-bit intermediates and return `false` without UB if outside `[INT64_MIN, INT64_MAX]`.
2. **`WideInt128` & `WideInt256`:**
   - `WideInt128 { std::uint64_t lo, hi; }` implements exact two's-complement addition, subtraction, 64×64 signed/unsigned multiplication, 128-step restoring `wide_divmod_s` (division by zero returns `{0, 0}` without UB), and little-endian 16-byte serialization.
   - `WideInt256 { std::uint64_t limb[4]; }` implements exact signed 256-bit addition, subtraction, and multiplication for exact $3 \times 3$ millimetre determinant predicates (`orient3d_mm`).
3. **Exact Integer Square Roots (`isqrt64`, `isqrt128`):**
   ```cpp
   constexpr std::uint32_t isqrt64(std::uint64_t x) noexcept {
       std::uint64_t rem = x, res = 0, bit = 1ull << 62;
       while (bit > rem) bit >>= 2;
       while (bit != 0) {
           if (rem >= res + bit) { rem -= res + bit; res = (res >> 1) + bit; }
           else { res >>= 1; }
           bit >>= 2;
       }
       return static_cast<std::uint32_t>(res);
   }
   ```
   `isqrt128(WideInt128 x) -> std::uint64_t` applies the identical digit-by-digit shift-by-2 recurrence starting at bit `126`.
4. **Canonical Euclidean Floor Division & Modulus ($m > 0$):**
   ```cpp
   constexpr std::int64_t floor_div(std::int64_t a, std::int64_t m) noexcept {
       const std::int64_t q = a / m, r = a % m;
       return (r < 0) ? (q - 1) : q;
   }
   constexpr std::int64_t floor_mod(std::int64_t a, std::int64_t m) noexcept {
       const std::int64_t r = a % m;
       return (r < 0) ? (r + m) : r;
   }
   ```

## 3.3 Fixed-Point `Q16.16` and Overflow-Free Deterministic Transcendentals (`L1_math`)

- `mul_q16(a, b) = floor_div(a * b + 32768LL, 65536LL)` (promoted through `WideInt128` whenever $|a \cdot b|$ can exceed $2^{62}$); `div_q16(a, b)` divides `(WideInt128(a) << 16)` by `b` with round-to-nearest-even. `UnitRatioU16` stores `uint16_t raw` $\in [0, 65535]$ representing $\text{raw}/65535$.
- **Exact Minimax Horner `sin_q16` & `cos_q16` (`kPiQ16 = 205887`, `kTwoPiQ16 = 411775`, `kHalfPiQ16 = 102944`):**
  ```cpp
  constexpr std::int64_t sin_q16(std::int64_t angle_q16) noexcept {
      std::int64_t a = floor_mod(angle_q16 + 205887LL, 411775LL) - 205887LL;
      if (a > 102944LL) a = 205887LL - a;
      else if (a < -102944LL) a = -205887LL - a;
      const std::int64_t x2 = mul_q16(a, a);
      std::int64_t p = 542LL - mul_q16(x2, 11LL);
      p = 10922LL - mul_q16(x2, p);
      p = 65536LL - mul_q16(x2, p);
      return std::clamp<std::int64_t>(mul_q16(a, p), -65536LL, 65536LL);
  }
  constexpr std::int64_t cos_q16(std::int64_t angle_q16) noexcept {
      return sin_q16(angle_q16 + 102944LL);
  }
  ```
- **16-Iteration `INT64_MIN`-Safe CORDIC `atan2_q16(y, x)`:**
  ```cpp
  inline constexpr std::int64_t kCordicAtanQ16[16] = {
      51472, 30386, 16055, 8150, 4091, 2047, 1024, 512, 256, 128, 64, 32, 16, 8, 4, 2
  };
  constexpr std::int64_t atan2_q16(std::int64_t y, std::int64_t x) noexcept {
      if (x == 0 && y == 0) return 0;
      const std::uint64_t ax = (x < 0) ? (0ull - static_cast<std::uint64_t>(x)) : static_cast<std::uint64_t>(x);
      const std::uint64_t ay = (y < 0) ? (0ull - static_cast<std::uint64_t>(y)) : static_cast<std::uint64_t>(y);
      const int bw = std::bit_width(std::max(ax, ay));
      const int shift = (bw > 30) ? (bw - 30) : 0;
      std::int64_t u = static_cast<std::int64_t>(ax >> shift) << 16;
      std::int64_t v = static_cast<std::int64_t>(ay >> shift) << 16;
      std::int64_t z = 0;
      for (int i = 0; i < 16 && v != 0; ++i) {
          const std::int64_t du = (v < 0) ? -((-v) >> i) : (v >> i);
          const std::int64_t dv = u >> i;
          if (v > 0) { u += du; v -= dv; z += kCordicAtanQ16[i]; }
          else       { u -= du; v += dv; z -= kCordicAtanQ16[i]; }
      }
      if (x < 0) z = 205887LL - z;
      return (y < 0) ? -z : z;
  }
  ```
- **Octave-Continuous `exp2_q16`, `exp_q16`, and `sigmoid_u16`:**
  ```cpp
  constexpr std::int64_t exp2_q16(std::int64_t x_q16) noexcept {
      if (x_q16 <= -1048576LL) return 0;
      if (x_q16 >= 983040LL)   return 0x7FFFFFFFLL;
      const std::int64_t n = floor_div(x_q16, 65536LL);
      const std::int64_t f = floor_mod(x_q16, 65536LL);
      std::int64_t p = 11LL;
      p = 87LL + mul_q16(f, p); p = 630LL + mul_q16(f, p); p = 3638LL + mul_q16(f, p);
      p = 15744LL + mul_q16(f, p); p = 45426LL + mul_q16(f, p);
      const std::int64_t val = 65536LL + mul_q16(f, p);
      return (n >= 0) ? (val << n) : (val >> (-n));
  }
  constexpr std::int64_t exp_q16(std::int64_t x_q16) noexcept {
      return exp2_q16(mul_q16(x_q16, 94548LL));
  }
  constexpr std::uint16_t sigmoid_u16(std::int64_t z_q16) noexcept {
      const std::int64_t e_neg = exp_q16(-std::clamp<std::int64_t>(z_q16, -524288LL, 524288LL));
      return static_cast<std::uint16_t>(std::clamp<std::int64_t>((65535LL * 65536LL) / (65536LL + e_neg), 0LL, 65535LL));
  }
  ```

### 3.3.1 Mandatory Gate 1 `Q16.16` Transcendental Known-Answer Vectors

Every conformant build (`Debug`, `Dev`, `Release`, `Determinism`, `Sanitize` across MSVC, GCC, Clang, x86_64, and ARM64) `MUST` reproduce these exact signed 64-bit integer outputs from the verbatim §3.3 evaluators with zero signed overflow or UB:

| Function | Exact Inputs | Expected Exact Output |
|---|---|---|
| `sin_q16` | `0`, `34315`, `102944`, `-102944` | `0`, `32768`, `65536`, `-65536` |
| `cos_q16` | `0`, `102944`, `205887` | `65536`, `0`, `-65536` |
| `atan2_q16` | `(0, 0)`, `(65536, 65536)`, `(32768, 56756)`, `(0, -100)` | `0`, `51472`, `34315`, `205887` |
| `atan2_q16` (`INT64_MIN`) | `(INT64_MIN, INT64_MIN)`, `(INT64_MIN, 0)`, `(0, INT64_MIN)` | `-154415`, `-102945`, `205887` |
| `exp2_q16` | `-1048576`, `-65536`, `0`, `65535`, `65536`, `131072`, `983040` | `0`, `32768`, `65536`, `131071`, `131072`, `262144`, `2147483647` |

## 3.4 Verbatim First-Party Cryptographic & Counter-PRNG Primitives (`L0_core`)

### 3.4.1 Verbatim Warning-Clean `CRC-32C` (Castagnoli)

```cpp
constexpr std::uint32_t crc32c(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t byte : data) {
        crc ^= static_cast<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0u - (crc & 1u); // Warning-clean under /W4 /WX (no C4146)
            crc = (crc >> 1) ^ (0x82F63B78u & mask);
        }
    }
    return ~crc;
}
```
- **Known-Answer Vector:** ASCII `"123456789"` (9 bytes) $\to$ `0xE3069283u`.

### 3.4.2 Complete First-Party `BLAKE3-256` (`blake3_hash`, `blake3_keyed_hash`, `blake3_derive_key`)

- **IV (`kBlake3IV[8]`):** `{0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au, 0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u}`.
- **Flags:** `CHUNK_START = 1u`, `CHUNK_END = 2u`, `PARENT = 4u`, `ROOT = 8u`, `KEYED_HASH = 16u`, `DERIVE_KEY_CONTEXT = 32u`, `DERIVE_KEY_MATERIAL = 64u`.
- **Message Word Permutation (`kMsgPerm[16]`):** `{2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8}`; Block size $= 64\text{ B}$; Chunk size $= 1024\text{ B}$ (16 blocks); Output $= 32\text{ B}$.
- **Quarter-Round `G(v, a, b, c, d, mx, my)`:**
  ```cpp
  v[a] = v[a] + v[b] + mx;  v[d] = std::rotr(v[d] ^ v[a], 16);
  v[c] = v[c] + v[d];       v[b] = std::rotr(v[b] ^ v[c], 12);
  v[a] = v[a] + v[b] + my;  v[d] = std::rotr(v[d] ^ v[a], 8);
  v[c] = v[c] + v[d];       v[b] = std::rotr(v[b] ^ v[c], 7);
  ```
- **Block Compression `compress(cv[8], block_words[16], counter_u64, block_len, flags)`:**
  1. `v[0..7] = cv[0..7]`, `v[8..11] = kBlake3IV[0..3]`, `v[12] = uint32_t(counter_u64)`, `v[13] = uint32_t(counter_u64 >> 32)`, `v[14] = block_len`, `v[15] = flags`.
  2. Copy `m[0..15] = block_words[0..15]`. Execute **7 rounds**: apply `G` to columns `(0,4,8,12; m[0],m[1])`, `(1,5,9,13; m[2],m[3])`, `(2,6,10,14; m[4],m[5])`, `(3,7,11,15; m[6],m[7])` and diagonals `(0,5,10,15; m[8],m[9])`, `(1,6,11,12; m[10],m[11])`, `(2,7,8,13; m[12],m[13])`, `(3,4,9,14; m[14],m[15])`. Between rounds $r = 0 \dots 5$, permute `m_next[i] = m[kMsgPerm[i]]`.
  3. Return `out[i] = v[i] ^ v[i + 8]` for $i \in [0, 7]$.
- **Merkle Tree Reduction:** Partition input into 1024-byte chunks (empty input $= 1$ chunk of `0` bytes at `counter = 0`). Within chunk $c$, compress 64-byte little-endian blocks sequentially (`CHUNK_START` on block `0`, `CHUNK_END` on final block of chunk, final partial block zero-padded to 64 bytes with `block_len` equal to actual unpadded bytes). If input $\le 1024\text{ B}$, OR `ROOT` into the final block's `flags` and serialize `out[0..7]` little-endian. Otherwise push each completed chunk's `cv` onto a stack of 32-byte chaining values: after pushing chunk $c$ (for $c + 1 < N_{\text{chunks}}$), let `total = c + 1`; while `(total & 1u) == 0`, pop `right_cv`, pop `left_cv`, compress `left_cv || right_cv` (`counter = 0, block_len = 64, flags = base_flags | PARENT`), push parent `cv`, and shift `total >>= 1`. After pushing final chunk $N_{\text{chunks}} - 1$, merge remaining stack entries right-to-left using `PARENT`, setting `PARENT | ROOT` on the final root merge.
- **Modes:** `blake3_hash` (`key_words = kBlake3IV, base_flags = 0`); `blake3_keyed_hash` (`key_words = decode_8x_u32_le(key32), base_flags = KEYED_HASH`); `blake3_derive_key(context_ascii, key_material)` (hash `context_ascii` with `kBlake3IV` and `DERIVE_KEY_CONTEXT` $\to$ `ctx_words`, then hash `key_material` with `ctx_words` and `DERIVE_KEY_MATERIAL` $\to$ 32-byte key).
- **Known-Answer Vector:** `blake3_hash("") == af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262`.

### 3.4.3 Backward-Compatible Master Seed Key & Verbatim `Philox-4x32-10`

1. **`WorldKey` Derivation (Preserves V1/V2/V3 Seed Compatibility):**
   $$\text{WorldKey} = \operatorname{blake3\_derive\_key}\!\big(\text{"ISLWE/MASTER-SEED-KEY/v1"},\; \text{master\_seed\_16B}\big)$$
2. **Domain-Addressed Stream Derivation:**
   Encode `domain_ascii || 0x00 || scope_bytes || encode_u64_le(sample_ordinal)` (or `encode_u32_le(sample_ordinal)` when replaying pinned V2 generator bundle streams), compute `d = blake3_keyed_hash(WorldKey, buffer)`, and extract `PhiloxKey k = { u32_le(d[0..4]), u32_le(d[4..8]) }` and `PhiloxCounter c = { u32_le(d[8..12]), u32_le(d[12..16]), u32_le(d[16..20]), u32_le(d[20..24]) }`.
3. **Verbatim `philox4x32_10` & Counter/Sampling Primitives:**
   ```cpp
   constexpr std::array<std::uint32_t, 4> philox4x32_10(
       std::array<std::uint32_t, 4> c, std::array<std::uint32_t, 2> k) noexcept
   {
       for (int r = 0; r < 10; ++r) {
           if (r > 0) { k[0] += 0x9E3779B9u; k[1] += 0xBB67AE85u; }
           const std::uint64_t p0 = static_cast<std::uint64_t>(c[0]) * 0xD2511F53ull;
           const std::uint64_t p1 = static_cast<std::uint64_t>(c[2]) * 0xCD9E8D57ull;
           const auto hi0 = static_cast<std::uint32_t>(p0 >> 32), lo0 = static_cast<std::uint32_t>(p0);
           const auto hi1 = static_cast<std::uint32_t>(p1 >> 32), lo1 = static_cast<std::uint32_t>(p1);
           c = { hi1 ^ c[1] ^ k[0], lo1, hi0 ^ c[3] ^ k[1], lo0 };
       }
       return c;
   }

   constexpr void increment_philox_counter(std::array<std::uint32_t, 4>& c) noexcept {
       if (++c[0] == 0u) if (++c[1] == 0u) if (++c[2] == 0u) ++c[3];
   }

   constexpr std::uint32_t uniform_int(std::uint32_t bound,
       std::array<std::uint32_t, 4>& c, std::array<std::uint32_t, 2> k) noexcept
   {
       auto w = philox4x32_10(c, k);
       increment_philox_counter(c);
       if (bound <= 1u) return 0u;
       const std::uint64_t b = bound;
       const std::uint64_t t = (0ull - b) % b;
       for (;;) {
           const std::uint64_t x = static_cast<std::uint64_t>(w[0]) | (static_cast<std::uint64_t>(w[1]) << 32);
           const WideInt128 prod = wide_mul_u64(x, b); // prod.hi = upper 64 bits, prod.lo = lower 64 bits
           if (prod.lo >= t) return static_cast<std::uint32_t>(prod.hi);
           w = philox4x32_10(c, k);
           increment_philox_counter(c);
       }
   }

   constexpr bool bernoulli(UnitRatioU16 p, const std::array<std::uint32_t, 4>& block) noexcept {
       if (p.raw == 0u) return false;
       if (p.raw == 65535u) return true;
       return ((static_cast<std::uint64_t>(block[0]) * 65535ull) >> 32) < static_cast<std::uint64_t>(p.raw);
   }
   ```
   - **Known-Answer Vector:** `philox4x32_10({0,0,0,0}, {0,0}) == {0x6627E8D5u, 0xE169C58Du, 0xBC57AC4Cu, 0x9B00DBD8u}`.

## 3.5 Exact Power-of-Two Unbounded 3D Spatial Hierarchy & Origin Rebasing

```cpp
inline constexpr std::int32_t kBrickVoxelMm       = 128;             // 2^7  mm (0.128 m)
inline constexpr std::int32_t kHeroContourCellMm  = 256;             // 2^8  mm (0.256 m near-field world hero LOD)
inline constexpr std::int32_t kContourCellMm      = 1'024;           // 2^10 mm (1.024 m standard chunk LOD0)
inline constexpr std::int32_t kBrickExtentMm      = 2'048;           // 2^11 mm (2.048 m = 16^3 voxels)
inline constexpr std::int32_t kChunkExtentMm      = 32'768;          // 2^15 mm (32.768 m = 16^3 bricks)
inline constexpr std::int32_t kCellExtentMm       = 65'536;          // 2^16 mm (65.536 m = 2^3 chunks)
inline constexpr std::int32_t kDistrictExtentMm   = 524'288;         // 2^19 mm (524.288 m = 16^3 chunks)
inline constexpr std::int32_t kRegionExtentMm     = 4'194'304;       // 2^22 mm (4,194.304 m = 8^3 districts)
inline constexpr std::int32_t kCellsPerMacroAxis  = 16'384;          // 2^14 cells per macro axis
inline constexpr std::int64_t kMacroExtentMm      = 1'073'741'824LL; // 2^30 mm (~1,073.74 km province)

struct MacroCoord       { std::int64_t x{}, y{}, z{}; auto operator<=>(const MacroCoord&) const = default; };
struct RegionCoord3D    { std::int64_t x{}, y{}, z{}; auto operator<=>(const RegionCoord3D&) const = default; };
struct DistrictCoord3D  { std::int64_t x{}, y{}, z{}; auto operator<=>(const DistrictCoord3D&) const = default; };
struct ChunkCoord3D     { std::int64_t x{}, y{}, z{}; auto operator<=>(const ChunkCoord3D&) const = default; };
struct CellCoord        { std::int32_t x{}, y{}, z{}; auto operator<=>(const CellCoord&) const = default; }; // [0, 16384)
struct LocalMillimeters { std::int32_t x{}, y{}, z{}; auto operator<=>(const LocalMillimeters&) const = default; }; // [0, 65536)
struct WorldPosition    { MacroCoord macro; CellCoord cell; LocalMillimeters local_mm; auto operator<=>(const WorldPosition&) const = default; };
struct Vec3Mm           { std::int64_t x{}, y{}, z{}; auto operator<=>(const Vec3Mm&) const = default; };
struct AabbMm           { Vec3Mm min{}, max{}; };
```

- Every conversion between `WorldPosition`, `RegionCoord3D` ($256^3$ per Macro), `DistrictCoord3D` ($2{,}048^3$ per Macro), `ChunkCoord3D` ($32{,}768^3$ per Macro), and `BrickKey` uses exact `floor_div` and `floor_mod` Euclidean carry-borrow with **zero floating-point operations**.
- **Origin Rebasing (`OriginAnchor`):** Rendering and local `R4` Jolt physics execute in camera/anchor-rebased coordinates relative to the active `OriginAnchor` (`MacroCoord` + `ChunkCoord3D`). Crossing a chunk boundary shifts `OriginAnchor` atomically between physics ticks, updating active Jolt body transforms and render instance offsets with zero world-event emission and zero sub-millimetre precision loss at $\pm 10^{12}\text{ m}$.

### 3.5.1 Position Normalization, Chunk-Center Conversion & Rebase Bounds

- **Canonical Position Normalization (`normalize_world_position`):** For each axis $a \in \{x, y, z\}$:
  1. `carry_cell = floor_div(pos.local_mm.a, 65536LL)` and `out.local_mm.a = static_cast<int32_t>(floor_mod(pos.local_mm.a, 65536LL))`;
  2. `tot_cell = checked_add(static_cast<int64_t>(pos.cell.a), carry_cell)`;
  3. `carry_macro = floor_div(tot_cell, 16384LL)` and `out.cell.a = static_cast<int32_t>(floor_mod(tot_cell, 16384LL))`;
  4. `out.macro.a = checked_add(pos.macro.a, carry_macro)` (fails closed with `FailureKind::Overflow` on signed 64-bit overflow).
- **Exact Integer `chunk_to_world_center(MacroCoord m_base, ChunkCoord3D c)`:** For each axis $a \in \{x, y, z\}$, sets `cell_a = floor_div(c.a, 2LL)`, `half_a = floor_mod(c.a, 2LL)`, and `local_a = static_cast<int32_t>(half_a * 32768LL + 16384LL)`, then normalizes through `normalize_world_position`. Zero floating-point or `<cmath>` operations occur.
- **Exact Rebase Difference (`rebase_origin_mm(origin, target)`):** Computes signed 64-bit millimetre delta `target - origin` across `(MacroCoord, CellCoord, LocalMillimeters)` using checked 64-bit multiplies/adds and fails closed with `FailureKind::Overflow` if macro delta exceeds $\pm 2^{33}$ provinces ($|\Delta \text{macro}| > 2^{33}$, preventing signed 64-bit overflow at $kMacroExtentMm = 2^{30}\text{ mm}$).

## 3.6 Multi-Scale 3D Lattice Noise, Worley Fields, Exact Predicates & Config Stack

1. **First-Party 3D Noise (`L1_math`):** Quintic $C^2$ fade $s(u) = u^3(6u^2 - 15u + 10)$ and analytical derivative $s'(u) = 30u^2(u - 1)^2$ in `Q16.16`; 12-edge `grad_noise3_q16` returning `{val, dx, dy, dz}`; `value_noise3_q16`; octave-normalized `fbm_gradient_noise3`; and jitter-clamped (`[8192, 57344]`) 27-cell `worley3_q16` returning `{f1_q16, f2_minus_f1_q16, cell_hash}`.
2. **Exact Integer Orientation Predicates:** `orient2d_mm` (`WideInt128`) and `orient3d_mm` (`WideInt256`) return exact $\{-1, 0, +1\}$ signs; Simulation-of-Simplicity (`SoS`) breaks exact `0` cospherical/coplanar ties in 3D Bowyer-Watson Delaunay tetrahedralization strictly by ascending `StableId`.
3. **Strict UTF-8, Canonical JSON & Disjoint Config Hashes (`L1_config`):**
   - `utf8_is_well_formed` rejects overlongs, surrogates `U+D800..U+DFFF`, and `> U+10FFFF`.
   - `JsonValue::to_canonical_json()` emits whitespace-free UTF-8 with byte-lexicographically sorted keys and exact signed 64-bit integer literals (no raw floats in authoritative schemas).
   - Configuration hashes split strictly into `identity_hash` (seed, generator bundle version, geological/world-law constants), `gameplay_hash` (`identity_hash` + simulationism, director authority, difficulty), and `presentation_hash` (tier `A0`–`A4`, render scale, upscaler, audio device, UI scale, locale). Mutating any presentation setting leaves `identity_hash` and `gameplay_hash` bit-identical.

### 3.6.1 Noise Hashing, Salts, Field Evaluators & Exact Predicates

1. **Lattice Coordinates & `lattice_hash`:** Given integer world/local millimetre point $\mathbf{p}$ and wavelength $W_{\text{mm}} \ge 1$, compute per-axis lattice cell $i_a = \operatorname{floor\_div}(p_a, W_{\text{mm}})$ and `Q16.16` fractional coordinate $u_a = \lfloor \operatorname{floor\_mod}(p_a, W_{\text{mm}}) \cdot 65536 / W_{\text{mm}} \rfloor$. Derive `PhiloxKey pk = derive_philox_stream(world_key, "ISLWE/NOISE", salt)` (encoding the sample ordinal as `u64_le` in V3 or pinned `u32_le` in V2 replay) and evaluate `philox4x32_10(c, pk)` with counter:
   $$c = \{\text{u32}(i_x),\; \text{u32}(i_y),\; \text{u32}(i_z),\; \text{u32}((i_x \gg 32) \oplus ((i_y \gg 32)\cdot \text{0x85EBCA6Bu}) \oplus ((i_z \gg 32)\cdot \text{0xC2B2AE35u}))\}$$
2. **Gradient, Value, fBm & Worley Evaluators (`Q16.16`):**
   - `grad_noise3_q16`: selects uniformly among the 12 cube-edge gradient directions `{(±1,±1,0), (±1,0,±1), (0,±1,±1)}` by `h[0] % 12`, blends using quintic fade $s(u) = u^3(6u^2 - 15u + 10)$ and exact derivative $s'(u) = 30u^2(u - 1)^2$, returning `{value_q16, dx_q16, dy_q16, dz_q16}`.
   - `value_noise3_q16`: maps corner hash `clamp(int64(h[0] >> 15) - 65536, -65536, +65536)` and trilinearly interpolates with `s(u)`.
   - `fbm_gradient_noise3`: evaluates $k = \operatorname{clamp}(\text{octaves}, 1, 8)$ octaves with lacunarity `2` (`wave = max(1, wave >> 1)`), per-octave salt `salt + i * 7919u`, default `persistence_q16 = 32768` (`0.5`), and amplitude normalization `div_q16(sum, norm)`.
   - `worley3_q16`: jitters one feature point per neighbor cell in $[-1, +1]^3$ strictly into `[8192, 57344]` (`[0.125, 0.875]` via `8192 + ((h[axis] >> 16) * 49152) / 65536`), returning `{ f1_q16 = isqrt64(best1_sq), f2_minus_f1_q16, cell_hash = h[3] }`.
3. **Exact Integer Predicates:** `orient2d_mm(A, B, C)` evaluates $(B_x - A_x)(C_y - A_y) - (B_y - A_y)(C_x - A_x)$ in `WideInt128`; `orient3d_mm(A, B, C, D)` evaluates the exact $3 \times 3$ determinant in 4-limb signed `int64[4]` 256-bit integer arithmetic with zero floating-point roundoff.

### 3.6.2 Strict UTF-8 Byte Rules & Canonical JSON Encoding

1. **Strict UTF-8 Validation (`utf8_is_well_formed`):** Accepts strictly:
   - 1-byte ASCII: `0x00..0x7F`;
   - 2-byte: lead `0xC2..0xDF`, trail `0x80..0xBF`;
   - 3-byte: (`0xE0` + `0xA0..0xBF`), (`0xED` + `0x80..0x9F` rejecting UTF-16 surrogates `U+D800..U+DFFF`), or (`0xE1..0xEC, 0xEE..0xEF` + `0x80..0xBF`), followed by trail `0x80..0xBF`;
   - 4-byte: (`0xF0` + `0x90..0xBF`), (`0xF1..0xF3` + `0x80..0xBF`), or (`0xF4` + `0x80..0x8F` rejecting `> U+10FFFF`), followed by two trail bytes `0x80..0xBF`.
   All overlong encodings, truncated sequences, and lone continuation bytes `MUST` fail closed with `FailureKind::Utf8Invalid`.
2. **Canonical JSON (`JsonValue::to_canonical_json` & `parse_json`):** Emits zero insignificant whitespace, sorts object keys strictly by raw unsigned UTF-8 byte lexicographic order, formats integers as base-10 signed 64-bit decimal literals without `+` or leading zeros, and escapes only `\"`, `\\`, `\b`, `\f`, `\n`, `\r`, `\t`, and lowercase `\u00xx` for remaining control bytes `0x00..0x1F` (never escaping `/` or valid UTF-8 code points `>= 0x20`). `parse_json` `MUST` fail closed on floating-point literals, duplicate object keys, non-UTF-8 sequences, recursion/size overflows (`ParserLimits`), and trailing tokens.

---

# Part 4 — Typed 23-Channel State Model, Concurrent Proposals & 56-Byte-Header `UPGX` / 86-Byte `FluxReceipt` Protocol

## 4.1 Single-Owner 23-Channel World State Registry (`L3_world`)

Every semantic fact in `World` has **exactly one authoritative channel owner**. Cross-channel projections are read-only or deterministically rebuildable:

| # | Symbol | ASCII Channel Member | Scope | Persistence Class | Single Authoritative Ownership |
|---|---|---|---|---|---|
| 1 | `Omega` | `context` | Global | `Authoritative` | `WorldId`, `BranchId`, `Seed128`, `WorldKey`, generator bundle ID, world laws, gameplay rules, `WorldTime` |
| 2 | `Gcal` | `geology` | Macro / Region | `Reconstructible` | Tectonic provinces, 6 depth regimes, 12 `RockUnit` strata, plutons, dipping faults, 6-model ore bodies |
| 3 | `Gamma` | `topology` | Macro $\to$ Chunk | `Reconstructible` | Multiscale semantic multigraph ($\Gamma_S$ semantic, $\Gamma_G$ geometric portals, $\Gamma_N(c,t)$ capability nav, `BoundaryContract`s) |
| 4 | `A` | `anchors` | Region $\to$ Chunk | `Authoritative` | Exclusive 3D `AabbMm` reservations (`MegaCavern`, `CityEnvelope`, `MineComplex`, `Dungeon`, `RiverCorridor`) & sockets |
| 5 | `H` | `locks` | Global $\to$ Chunk | `Authoritative` | Designer/quest/constraint `Hard`, `Soft`, and `Advisory` locked facts & overrides |
| 6 | `Hcal` | `hydro_atmo` | Basin / Chamber / Chunk | `Authoritative` | `HydroGraph` (`mL`, `pH_q8`, contaminants `mg`), `F2` `FlashFloodGrid` (`F0`–`F2` authoritative water only; zero `F3` write-back), 3-zone & `16×3×16` gases (`µmol`), draft wind, glacier ice mass |
| 7 | `V` | `volumes` | $16^3$ Brick | `Reconstructible` | Sparse `128 mm` signed-distance & `MaterialId` bricks + conservative min/max occupancy certificates |
| 8 | `Dcal` | `deltas` | Chunk / Object | `Irreversible` | Ordered `PersistentDelta` fold (`SdfEditDelta`, `TimberShoringPost`, sluice/door/piton/guideline/chalk-blaze mutations, tombstones) |
| 9 | `Phi` | `fields` | Region / Chunk | `Derivable` | Lazy multiresolution scalar/vector projections sampled from `Gcal`/`Hcal`/`Rho` |
| 10 | `Rho` | `mechanics` | Region / Chunk | `Authoritative` | Hoek-Brown `SF`, fault shear strain, active stoichiometric fires, freeze-thaw damage, AMD corrosion, Jolt fracture commit records |
| 11 | `Theta` | `history` | Global Segmented | `Irreversible` | Append-only causal `WorldEvent` ledger, compacted `EventStub` anchors, `FrontierContract`s, and `ProvenanceRecord` chains |
| 12 | `Kappa` | `knowledge` | Agent / Faction | `Authoritative` | Subjective `BeliefRecord`s, finite-latency `RumorPacket`s, `EventInterpretation`s, NPC `ParchmentMap` items |
| 13 | `Lambda` | `ecology` | Region / Chunk | `Authoritative` | Chemosynthetic/radiolytic/detrital energy budgets, 12-species `mg` biomass stocks, succession state, mycelial web |
| 14 | `Xi` | `economy` | Hold / Route | `Authoritative` | 18 conserved goods (`g`), 12 gram-balanced recipes, `CurrencyUnit` ledgers, order books, physical `CaravanCohort`s |
| 15 | `Sigma` | `society` | Faction / Agent | `Authoritative` | Civilizations, diplomacy/territory, named `R3` individuals, utility/HTN goals, guild shifts, overdue rescue expeditions |
| 16 | `Rcal` | `realization` | Global / Region | `Authoritative` | `R0`–`R4` and authoritative `F0`–`F2` fidelity assignments (+ one-way `F3` presentation attachment) + conserved aggregate-to-individual sufficient statistics |
| 17 | `E` | `entities` | Active `R3`/`R4` | `Authoritative` | Realized first-party SoA entity tables + $O(1)$ bidirectional `ActiveEntityIndex` (`ObjectId <-> EntityHandle` bijection) |
| 18 | `L` | `fidelity` | Region / Chunk | `Derivable` | Independent `GeometryFidelity` (`ClusterDAG` cut) and `SimulationFidelity` (`R0`–`R4`) budgets & priorities |
| 19 | `N` | `navigation` | Macro $\to$ Chunk | `Derivable` | 4-tier route cache: macro/region gateway graphs, `Recast` layered walk tiles, sparse 3D swim/fly cells, off-mesh climb/hoist links |
| 20 | `S` | `style` | Region / Faction | `Derivable` | Weighted architectural/geological/decay `StyleInfluence` vectors, cultural phonotactics & musical grammars |
| 21 | `M` | `materials` | Global / Surface | `Derivable` | Physical material properties + `MaterialSynthesisDescriptor` state (wetness, ice frost, yellowboy ochre, soot, wear, calcite sheen) |
| 22 | `Psi` | `acoustics` | Zone / Portal | `Derivable` | 3D acoustic zone/portal graph, Sabine $\text{RT}_{60}$, 6-tap early reflections, 8-line Hadamard FDN state, echolocation taps |
| 23 | `T` | `temporal` | Global / Scope | `Authoritative` | Multi-rate min-heap `ScheduledEvent` queue `(due_tick, phase, priority, owner_id, action_id, ordinal, seq)` |

## 4.2 Deterministic Tick Barrier, Operator Splitting & 56-Byte-Header `UPGX` / 86-Byte `FluxReceipt` Ledger

Each authoritative step reads an immutable revisioned snapshot `(world_rev, geom_rev, phys_epoch, env_epoch, tick)` and executes deterministic operator splitting:

```text
1. Intake quantized due InputCommands & ScheduledEvents
2. Kinematic 6-mode character & R4 Jolt step -> canonical sorted PhysicsSemanticCommit
3. Hoek-Brown / Voussoir structural evaluation & Manifold/Jolt Voronoi fracture proposals -> Rho / Dcal
4. Portal/sluice/breach conductance update -> Hcal / Gamma_G
5. Coupled HydroGraph + FlashFloodGrid (F0-F2 authoritative hydrology) -> Hcal
6. Coupled 3-zone & SpatialGasGrid buoyancy/wind/fire/ice-phase/AMD chemistry -> Hcal / Rho
7. Ecology (Lambda), Economy/Logistics (Xi), Faction/Agent/Rumor AI (Sigma / Kappa), Director opportunities
8. Proposal conflict resolution + FluxReceipt zero-sum conservation verification -> Atomic Epoch Publish
9. Dirty-halo invalidation of derived Cluster-DAG, collision, Recast nav, SVT, lighting & acoustic caches
```

### Concrete 86-Byte `FluxReceipt` & 8-Byte-Aligned 56-Byte `UPGX` Envelope Wire Contract

Every conserved transfer across chambers, chunks, `F0 <-> F2` authoritative fluid solvers, `R0 <-> R4` realization transitions, ice phase transitions, or crafting recipes `MUST` emit an exact debit/credit pair (or explicit typed `ExternalSource`/`ExternalSink` such as `Hcal` $\text{CO}_2$/$\text{H}_2\text{O}$ recipe exhaust):

```cpp
namespace islwe::tx {

enum class ConservedQuantity : std::uint16_t {
    MassMg = 1, EnergyMilliJ = 2, WaterMilliliters = 3, GasMicromoles = 4,
    GoodGrams = 5, BiomassMg = 6, CurrencyUnits = 7, UniqueArtifactCustody = 8,
};

// Packed wire encoding:
// 4x16B StableIds (64B) + i64 tick (8B) + u16 quantity (2B) + u32 subtype_id (4B) + i64 amount (8B) = EXACT 86 BYTES.
// Note: serialized field-by-field in little-endian order (never raw sizeof(FluxReceipt) struct dump).
struct FluxReceipt {
    StableId transaction_id;
    StableId interface_id;
    StableId from_owner;        // Null StableId only if explicit WorldLaw ExternalSource
    StableId to_owner;          // Null StableId only if explicit WorldLaw ExternalSink
    std::int64_t tick{};
    ConservedQuantity quantity{ConservedQuantity::MassMg};
    std::uint32_t subtype_id{}; // GoodId, GasSpeciesId, SpeciesId, or Artifact lo-hash
    std::int64_t amount{};      // Strictly >= 0; direction is from_owner -> to_owner
};

} // namespace islwe::tx
```

- **Exact 56-Byte `UPGX` Header & Payload Wire Framing:**
  - Every `UPGX` envelope begins with an **exact 56-byte, 8-byte-aligned header**:
    `0x00: 4B magic "UPGX" (0x58475055u)` | `0x04: u16 major (3)` | `0x06: u16 minor (0)` | `0x08: u32 record_kind (1 = ReceiptBatch)` | `0x0C: u32 flags (0; nonzero rejected)` | `0x10: u64 payload_bytes (8 + 86 * receipt_count)` | `0x18: 32B blake3_hash(payload)` (**Total Header $= 4 + 2 + 2 + 4 + 4 + 8 + 32 = 56\text{ bytes}$**), immediately followed by `u64 receipt_count || receipt_count * 86B packed FluxReceipts`.
  - Inside `.islwe` V3 containers (§16.1), `UPGX` batches are persisted both as streaming append-log records (`record_type = 8` `FluxLedgerRecord`) and indexed in `DirectoryEntryV3` under `segment_type = 11` (`FluxLedgerArchive`, `state_class = Irreversible`).
- **Hard Conservation Gate:** At commit, `WideInt128` summation verifies that for every `(ConservedQuantity, subtype_id)`, $\text{Initial} + \sum \text{ExternalSources} - \sum \text{ExternalSinks} - \text{Final} == 0$ (zero clamp-hiding of negative stocks; any overflow, negative donor balance, duplicate `transaction_id`, nonzero `flags`, or stale read-set rejects the transaction cleanly without mutating canonical state).
- **How Long a Gate Remembers:** A gate knows at least every receipt of the last second of the world (`120,000` ticks) and forgets older ones, so that its memory does not grow with the length of a game. A receipt that comes again within that time is refused by its `transaction_id`, an older one by its `tick`. It `MUST NOT` be accepted because it was forgotten. After loading, everything from before the tick of the save counts as committed. A save holds the receipts of the last step and those since (`FluxLedgerArchive`).

### 4.2.1 Deterministic Proposal Sort Key & Exclusive-Reservation Conflict Resolution

Worker threads (`JobSystem::parallel_for_deterministic`, bounded `1..64` workers with caller-thread work stealing and granularity threshold `>= 2` items/grids so multi-threaded execution exercises concurrency even on small worlds) evaluate immutable tick snapshots into per-index scratch buffers and emit `StateProposal { StableId proposer_id, StableId scope_id, std::uint32_t priority, std::uint64_t sequence, bool exclusive, AabbMm conflict_aabb, std::string payload }`. At the Stage-8 tick barrier (`world::resolve_proposals_deterministic`):
1. Stable-sort all collected proposals strictly by **`(priority DESC, proposer_id ASC, sequence ASC)`** (`StableId` compared by `(hi, lo)` unsigned integers).
2. Accept each proposal in sorted order iff its `conflict_aabb` does not intersect any already-accepted `exclusive == true` reservation (rejecting both conflicting `exclusive` proposals and non-exclusive proposals overlapping accepted exclusive bounds); record deterministic counts into `Rho.last_tick_accepted_proposals` and `Rho.last_tick_rejected_proposals`.
3. Commit accepted proposals to authoritative channels strictly in sorted order before advancing `Omega.now`, guaranteeing bit-identical world hashes across `1..64` worker threads (`1T == NT`).

### 4.2.2 Canonical `WorldEvent` Types & Record Layout

Every immutable causal record appended to `Theta` carries `{ std::uint64_t sequence, WorldTime timestamp /* 120 kHz */, WorldEventType type, StableId actor_id, StableId target_id, ChunkCoord3D location_chunk, Vec3Mm location_mm, std::string summary }` with closed `WorldEventType` enumeration:
`0 = ExpeditionFounded`, `1 = OreVeinDiscovered`, `2 = MineExcavated`, `3 = SettlementFounded`, `4 = ArtifactForged`, `5 = CustodyTransferred`, `6 = TreatyOrTrade`, `7 = SiegeOrSkirmish`, `8 = AquiferFlood`, `9 = RoofCollapse`, `10 = MicroTremor`, `11 = FiredampBlast`.

---

# Part 5 — Multiscale 3D Geology, 6 Crustal Depth Regimes, Geochemistry & 6-Model Ore Genesis

## 5.1 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`L4_generation::geology`)

1. **Macro-Province Partition (`ALG-GEO-PROVINCE-VORONOI-v3`):**
   Each `MacroCoord` ($1{,}073.74\text{ km}$ cube) derives one deterministic jittered site within the central $\pm \frac{1}{4}$ cell envelope. Evaluating the $3 \times 3 \times 3$ macro neighborhood via exact `WideInt128` squared distance (tie-broken by `ProvinceId`) yields `ProvinceSample { ProvinceId id, LithologyClass {CratonicShield, CarbonateKarstBasin, EvaporiteCoalRift, VolcanicArc, CryoGlacialShelf}, PrincipalStressTensorQ16 stress, int32_t geothermal_grad_mK_per_m [18..65], int32_t surface_datum_temp_mK [263,150..286,150], GeologicAgeYears age }`.
2. **Six Vertical Crustal Depth Regimes ($Z_{\text{depth}} = -Y$):**
   Ambient rock temperature is $T(Y) = T_{\text{datum,prov}} + g_{\text{prov}} \cdot \max(0, \lfloor -Y_{\text{mm}} / 1000 \rfloor) + \Delta T_{\text{plume}}\text{ mK}$:
   - **Regime 0 — Epikarst, Cryo-Permafrost & Vadose Threshold ($Y \ge -180\text{ m}$):** Percolating meteoric recharge, organic detritus import, vertical vadose canyons & pitch shafts, and sub-zero `IceCave` glacier conduits ($T < 273{,}150\text{ mK}$) in `CryoGlacialShelf` provinces ($263\text{–}290\text{ K}$).
   - **Regime 1 — Epiphreatic Karst & Coal Measures ($Y \in (-180\text{ m}, -650\text{ m}]$):** Fluctuating piezometric water table, keyhole river caves, interbedded anthracite coal seams (`CH4` firedamp), primary delver mines & holds.
   - **Regime 2 — Deep Phreatic & Hypogene Sulfuric Belt ($Y \in (-650\text{ m}, -1{,}800\text{ m}]$):** Pressurized flooded siphon loops, upwelling $\text{H}_2\text{S}$ sulfuric-acid cupola mega-caverns, halite/gypsum evaporite domes.
   - **Regime 3 — Mesothermal Metamorphic & Skarn Aureole ($Y \in (-1{,}800\text{ m}, -4{,}000\text{ m}]$):** Folded marble/schist, magnetite-copper contact skarns, giant hydrothermal selenite crystal geodes ($312\text{–}342\text{ K}$).
   - **Regime 4 — Cratonic High-Stress & Radiolytic Basement ($Y \in (-4{,}000\text{ m}, -7{,}500\text{ m}]$):** Brittle high-modulus granite, hoop-stress rockburst spalling, piezoelectric quartz veins, hypersaline radiolytic $\text{H}_2$ brines.
   - **Regime 5 — Abyssal Ultramafic & Magmatic Root ($Y < -7{,}500\text{ m}$):** Serpentinizing peridotite venting abiotic $\text{H}_2$/$\text{CH}_4$, basaltic sills, hyperthermophilic lithotrophic vents ($> 355\text{ K}$).

## 5.2 Canonical 12-Unit Lithology Catalog

| ID | `logical_id` | Density ($\text{kg/m}^3$) | Mohs (`Q16.16`) | $\sigma_{ci}$ (MPa) | Base `GSI` | Porosity (`U16`) | Solubility (`U16`) | Causal Geomechanical & Geochemical Properties |
|---|---|---|---|---|---|---|---|---|
| `1` | `rock.granite` | `2700` | `425984` (6.50) | `140` | `78` | `655` | `150` | `is_intrusion=true, piezo_quartz=true`, rockburst-prone below $-2.5\text{ km}$ |
| `2` | `rock.limestone` | `2600` | `196608` (3.00) | `55` | `68` | `5243` | `42000` | `soluble_for_karst=true, stratiform_host=true, fossil_bearing=true` |
| `3` | `rock.shale` | `2400` | `196608` (3.00) | `28` | `42` | `8500` | `800` | Low-GSI aquitard; high roof-collapse & talus propensity |
| `4` | `rock.sandstone` | `2320` | `262144` (4.00) | `48` | `64` | `16500` | `1400` | `sediment_host=true`, primary porous aquifer sandstone |
| `5` | `rock.organic_mudstone` | `2150` | `131072` (2.00) | `20` | `38` | `12000` | `400` | `stratiform_host=true`, pyritic/organic-rich |
| `6` | `rock.hydrothermal_skarn` | `2950` | `360448` (5.50) | `110` | `72` | `7500` | `2200` | `magnetic_suscept=true`, pluton-carbonate contact aureole |
| `7` | `rock.basalt` | `2900` | `393216` (6.00) | `130` | `74` | `3200` | `300` | `lava_tube_host=true`, hexagonal columnar cooling joints |
| `8` | `rock.dolostone` | `2840` | `245760` (3.75) | `75` | `70` | `6200` | `26000` | `soluble_for_karst=true, stratiform_host=true` |
| `9` | `rock.evaporite_gypsum` | `2300` | `131072` (2.00) | `18` | `50` | `4000` | `62000` | `soluble_for_karst=true`, hyper-soluble karst & giant selenite geodes |
| `10` | `rock.anthracite_coal` | `1550` | `147456` (2.25) | `16` | `36` | `9500` | `200` | `combustible_seam=true`, desorbs conserved `CH4` firedamp when mined |
| `11` | `rock.marble_schist` | `2750` | `262144` (4.00) | `95` | `75` | `1400` | `18000` | `soluble_for_karst=true`, metamorphic contact & ancient monument stone |
| `12` | `rock.peridotite_serpentinite` | `3100` | `327680` (5.00) | `115` | `62` | `2800` | `500` | `magnetic_suscept=true, h2_serpentinizing=true` |

*(Subterranean glacier/permafrost ice in `CryoGlacialShelf` Regime-0 zones is represented as a phase-coupled `MaterialId` layer `mat.glacial_ice` [`density = 917 kg/m^3`, `IOR = 1.310`, `latent_heat_fusion = 334,000,000 mJ/kg`, `friction_mu = 0.08`] over host bedrock so thawing and refreezing conserve exact water mass in `Hcal`.)*

## 5.3 Magmatic Intrusions, Dipping Faults, Geophysical Anomalies & 6-Model Ore Dispatch

1. **Plutons & Contact Skarn Aureoles (`sample_intrusion`):** Tiled on a $2\times\text{District}$ (`1,048.576 m`) 3D lattice placing ellipsoidal `Granite` (`1`) or `Basalt` (`7`) stocks ($120\text{–}420\text{ m}$ radii) and $1\text{–}3$ planar feeder dikes ($1.8\text{–}6.0\text{ m}$ thick). Host carbonate rocks within `kContactAureoleMm = 85,000` ($85\text{ m}$) thermally metamorphose into `Hydrothermal Skarn` (`6`) or `Marble` (`11`).
2. **Dipping Faults, Riedel Breccia Halos & Folded Stratigraphy (`ALG-GEO-STRATA-IMPLICIT-v3`):**
   - Fault planes tile on a macro-divisible `2,097.152 m` lattice ($7 \times 7$ neighborhood search) with strike normal $\mathbf{n}_s$, dip $\delta \in [48^\circ, 78^\circ]$, oblique throw `slip_mm` $\in [8{,}000, 32{,}000]\text{ mm}$, and a breccia damage halo $w_{\text{dmg}} = \max(1{,}500\text{ mm}, \lfloor 0.08 \cdot \text{slip\_mm} \rfloor)$ where `GSI` drops by $-25$ and hydraulic permeability rises $10\times$.
   - Hanging-wall coordinates unfault before evaluating continuous 3D folded stratigraphic horizons ($68\text{ m}$ strike fold + $42\text{ m}$ 3-octave gradient fBm, strictly positive minimum bed thickness) ordered by `GeologicAgeYears`.
3. **Micro-Seismicity, Piezoelectric Quartz Flashes & Magnetite Compass Deflection:**
   - Fault tectonic strain release emits `MicroTremor` events in $\Theta$, propagating sub-bass waves through `Psi`, testing `SF < 1.08` roofs in `Rho`, and inducing transient blue-violet piezoelectric flashes along `piezo_quartz` walls.
   - `magnetic_suscept` bodies (`Skarn`, `Peridotite`) generate dipole magnetic anomalies $\mathbf{B}_{\text{anom}}(\mathbf{p}) \propto r^{-3}$ deflecting magnetic compasses by up to $\pm 65^\circ$ (while gyroscopic/optical `survey_transit` instruments remain unaffected).
4. **Closed 6-Model Ore & Coal Dispatcher (`ALG-GEO-ORE-DISPATCH-v3`):**
   Evaluated on a global `16,384 mm` ore-block lattice (`65,536` blocks per macro axis including full `MacroCoord` in the 3×`int64_t` scope so ore never repeats across `1,073.74 km`), deriving stream `"ISLWE/GEO/ORE"`. Nominal probability scaling is `scaled_prob(base_pct) = clamp((base_pct * ore_richness_u16) / 32768, 1, 95)` (`32768 == 1.0x`).

### 5.3.1 Six-Model Ore & Coal Seam Dispatch Parameters

| Precedence | Logical ID (`Assemblage`) | Exact Causal Condition | Base Prob | Grade (`ppm`) | Systemic Flags |
|---|---|---|---|---|---|
| 1 | `mineral.hydrothermal_vein` (`Au-Ag-Quartz-Chalcopyrite`) | `fault.present && dist <= w_dmg && aperture_mm > 120 && fracture_accepted` | `68%` | `1,200–18,000` (`w[1] % 16,801`) | Structural vein |
| 2 | `mineral.contact_skarn` (`Cu-W-Magnetite`) | `intr.in_contact_aureole && !rock.is_intrusion && rock.id in {2, 6, 8}` | `70%` | `2,500–24,000` (`w[1] % 21,501`) | Magnetic dipole source |
| 3 | `mineral.bedded_sulfide` (`Pyrite-Sphalerite-Galena`) | `rock.stratiform_host && horizon_idx in {0, 2}` (`floor_div(global_y_mm, 24,000) mod 4`) | `36%` | `3,000–16,000` (`w[1] % 13,001`) | `amd_reactive` |
| 4 | `mineral.karst_precipitate` (`Fluorite-Barite-Amethyst`) | `rock.soluble_for_karst && (thermal_plume_mK > 0 \|\| regime >= 1 \|\| in_river_channel)` | `28%` | `1,500–12,000` (`w[1] % 10,501`) | Karst void lining |
| 5 | `mineral.placer_heavy` (`Cassiterite-NativeGold`) | `(rock.id == 4 [Sandstone] \|\| in_river_channel)` (`(w[2] >> 8) % 100`) | `32%` | `800–6,500` (`w[1] % 5,701`) | Point-bar alluvial |
| 6 | `mineral.coal_seam_measure` (`Anthracite + Adsorbed CH4`) | `regime == EpiphreaticKarstCoal` (Regime 1) and either `rock.combustible_seam` or a seam between shale and sandstone | `100%` | `100,000–650,000` (`w[0] % 550,001`) | `amd_reactive`, `emits_ch4` |

---

# Part 6 — Regional 9-Process Piezometric Speleogenesis, Ice Caves, N-Way 3D Weaving & Grounded Speleothems

## 6.1 Top-Down Regional 9-Process Speleogenesis & Mega-Cavern Architecture (`L4_generation::caves`)

To eliminate 33-meter chunk-room repetition, natural cave topology `MUST` be authored at **Region (`4.194 km`) and District (`524.288 m`) scales** before chunk realization, then sliced into deterministic per-chunk `BoundaryContract`s:

1. **Regional Piezometric Water-Table Surface $W(x, z)$ & 9-Process Speleogenesis (`ALG-CAVE-DISPATCH-v3`):**
   - Each Region ($4.194\text{ km}$ cube) evaluates its continuous `Q16.16` piezometric surface $W(x, z)$ from macro aquifer head + geological permeability, places Bridson 3D Poisson anchors (`k = 30`, `2*r` scope halo), builds a SoS Bowyer-Watson 3D Delaunay candidate graph, and routes primary drainage conduits from infiltration sources to springs/sumps by minimizing normalized anisotropic hydraulic/geological cost:
     $$c(e) = L_e \cdot \big(w_{\text{lith}}(1 - \hat{s}_{\text{sol}}) + w_{\text{perm}}(1 - \hat{\kappa}) + w_{\text{up}}\max(0, \Delta H_{\text{up}}) + w_{\text{joint}}\theta_{\text{misalign}} + w_{\text{barrier}}B_{\text{aquiclude}}\big)$$
   - Accumulated flow discharge $Q_e$ sizes passage radii monotonically and classifies morphology across **9 causal cave processes** by $\Delta y_w = y - W(x, z)$, temperature $T$, and host rock:
     1. `IceCave` (`CryoGlacialShelf` $\land T < 273{,}150\text{ mK}$ in Regime 0): Sub-glacial meltwater & airflow tubes carved through translucent `mat.glacial_ice` (`IOR = 1.310`, thickness-dependent cyan-blue optical transmission, low-friction `mu = 0.08` ice floors, hoarfrost crystals, and latent-heat `334 kJ/kg` freeze-thaw phase accounting into `Hcal`/`Rho`).
     2. `VadoseKarst` ($\Delta y_w > +4.0\text{ m}$): Tall meandering `Canyon` slots + vertical waterfall `PitchShaft` cascades.
     3. `EpiphreaticKeyhole` ($|\Delta y_w| \le 4.0\text{ m}$): Elliptical upper phreatic tube + incised lower canyon (`Keyhole`).
     4. `PhreaticConduit` ($\Delta y_w < -4.0\text{ m}$): Smooth pressurized 3D anastomotic `PhreaticTube` loops and inverted-U siphons.
     5. `HypogeneSulfuric` ($\Delta y_w < -12.0\text{ m} \land \text{H}_2\text{S}$ upwelling): Cupola chambers ($40\text{–}120\text{ m}$) + secondary gypsum rinds.
     6. `EvaporiteGeode` (`EvaporiteGypsum` + hydrothermal plume): Flooded or drained vugs spanned by $11\text{ m}$ selenite beams.
     7. `TectonicFissure` (fault damage zone): Inclined `AngularFracture` rifts aligned to fault dip $\delta$.
     8. `LavaTube` (`Basalt` volcanic arc): Stacked braided `LavaTube` conduits with lateral cooling benches and roof skylights.
     9. `TalusCollapse` (`GSI < 45` `Shale`/`Mudstone`): Breakout dome above conserved boulder scree.
2. **Explicit Kilometer-Scale Mega-Caverns (`MegaCavernDescriptor`):**
   - Reserved at Macro/Region scope ($350\text{ m}$ to $2{,}400\text{ m}$ horizontal span, $80\text{ m}$ to $320\text{ m}$ vault clearance) with explicit structural arch support envelopes, internal watershed channels, waterfalls, subterranean lakes, condensation mist layers, and enclosed chemosynthetic/bioluminescent or hydrothermal pseudo-outdoor valleys—while maintaining a physically closed subterranean rock ceiling overhead.
3. **Negative-Space & Pacing Control:** Region topology `MUST` decouple `void_volume_fraction`, `traversable_network_density`, and `landmark_content_density`, intentionally preserving quiet transit tubes and unremarkable rock stretches so mega-caverns, ruins, and holds retain dramatic spatial contrast.

### 6.1.1 Piezometric Water-Table, 9-Process Precedence & Anisotropic Conduit Cost Parameters

- **Piezometric Surface $W(x,z)$:** Interpolated between the heads of the macro aquifer at the infiltration sources, springs and rivers of the Region, and lower where the rock lets water through (§6.1 item 1). Noise `MAY` move it by at most `10%` of the local difference in head. It `MUST` be continuous over the borders of Regions.
- **Canonical Conduit Cost Weights (`Q16.16`):** In §6.1 item 1's anisotropic cost $c(e)$, normalized multipliers are fixed as: `w_lith = 22,938` (`0.35`), `w_perm = 16,384` (`0.25`), `w_up = 19,661` (`0.30`), `w_joint = 9,830` (`0.15`), `w_barrier = 65,536` (`1.00`), evaluated in fixed `Q16.16` integer arithmetic over edge length $L_e$ (mm).
- **Deterministic 9-Process Dispatch Precedence & Reference Radii $r_0$ (`k = clamp(karst_solubility_scale_u16 * 2, 45875, 85196)` = `0.70..1.30x`):**
  1. `IceCave` (`CryoGlacialShelf && T < 273,150 mK && regime == 0`, `3,600 mm`);
  2. `EvaporiteGeode` (`rock == EvaporiteGypsum && thermal_plume_mK > 2,000`, `7,800 mm`);
  3. `LavaTube` (`rock.lava_tube_host`, `4,200 mm`);
  4. `HypogeneSulfuric` (`dy_w < -12,000 mm && h2s_upwelling`; its chambers span `40..120 m`, drawn for each chamber at Region scale; the passages between them `4,000 mm`);
  5. `rock.soluble_for_karst`: `VadoseKarst` (`dy_w > +4,000 mm`, `mul_q16(3400, k)`), `EpiphreaticKeyhole` (`|dy_w| <= 4,000 mm`, `mul_q16(3800, k)`), or `PhreaticConduit` (`dy_w < -4,000 mm`, `mul_q16(3600, k)`);
  6. `TalusCollapse` (`rock.base_gsi < 45 || effective_gsi < 45`, `4,800 mm`);
  7. `TectonicFissure` (`in_damage_zone || fracture_accepted`, `2,600 mm`);
  8. Rock without any of these causes has **no cave**.
- **Radius of a Passage:** $r_e = \operatorname{clamp}(r_0 \sqrt{Q_e / Q_0},\; 340\text{ mm},\; 4\,r_0)$ with the discharge $Q_e$ of §6.1 item 1 and $Q_0$, the median discharge of the passages of its Region. So passages range from squeezes, just wide enough to crawl (§6.2.1), to halls within one cave. What is narrower carries water and air only.
- **Shape:** Each process `MUST` carve the shape that §6.1 names for it: canyon and pitch, keyhole, tube and loop, cupola, vug, rift along the dip, tube with benches, dome above scree, tube in ice. A process that differs from another only in colour does not meet §6.1.

### 6.1.2 Amounts of Rock, Passages and Places

The three quantities of §6.1 item 3 are measured apart from each other over every Region, and `MUST` lie within these bounds:

| Quantity | Bounds |
|---|---|
| `traversable_network_density`: length of passages that can be walked, crawled, climbed or swum, for each District (`524.288 m` cube) | `2..6 km` in soluble rock, `0..1 km` in other rock; more only around mega-caverns and settlements |
| `void_volume_fraction`: open share of the rock outside mega-caverns | at most `3%` |
| Chunks that no feature touches | more than half of all chunks of a Region |
| Mega-caverns for each Region | `1..3`, and from the place where a game begins one of them within an hour's walk |
| `landmark_content_density` | one dungeon, mine or settlement in `30..60` minutes of walking, the first within `10` minutes of the place where a game begins |

- A passage `MUST` be able to run for `300 m` and more without a chamber. Dead ends, squeezes and passages above each other are part of the network.
- Passages and chambers that people dug (§10) need no cause of §6.1.1 and count towards the same bounds.

## 6.2 N-Way 3D Topological Weaving, `BoundaryContract` Slicing & Verbatim $\mathbb{Z}^3$ Spanning Backbone

1. **Common-Parent N-Way Encounter Resolver (`ALG-ENCOUNTER-NWAY-v3`):**
   - Whenever two or more 3D spline sweeps (caves, rivers, mines, dungeons, roads) approach within their combined interaction envelope, the smallest common parent District/Region classifies the encounter as `Intersect` (creating an explicit junction/breach portal and historical event), `GradeSeparate` (enforcing minimum solid septum $d_{\text{sep}} \ge \max(2{,}400\text{ mm}, d_{\text{structural}}, d_{\text{sampling}}, d_{\text{hydraulic}})$ so passages weave above/below one another in 3D without accidental SDF leaks), `Reroute`, or `ReserveForHistoricalBreach`.
   - Every Region `MUST` satisfy its `VerticalMorphologyProfile` bands for total vertical travel variation $V_z$, grade-separated XY-overlap ratio $R_{\text{overlap}}$, and vertical fundamental cycle-basis ratio $R_{\text{vcycle}}$.
2. **Order-Independent `BoundaryContract` & Verbatim $\mathbb{Z}^3$ Spanning Backbone (`is_forced_spanning_portal_3d`):**
   - Child Districts and Chunks derive exact `BoundaryPortal` slices (center `WorldPosition`, tangent/up `QuantizedDirection`, `PassageCrossSection`, `TraversalCapabilityMask`, water/air `FlowBoundaryContract`, lithology) purely from their committed parent Region skeleton.
   - To guarantee **100% global single-component reachability across all $\mathbb{Z}^3$** (and across every horizontal plane $i_y \in \mathbb{Z}$) with zero inter-scope messaging, regional trunk conduits across shared Region faces (`4.194 km` lattice in V3 worlds; also callable at chunk lattice scale when importing/replaying pinned V2 worlds) evaluate this exact closed-form predicate (`axis = 0`: East/West face between $i_x - 1$ and $i_x$; `axis = 1`: Up/Down vertical shaft face between $i_y - 1$ and $i_y$; `axis = 2`: North/South face between $i_z - 1$ and $i_z$):
     ```cpp
     constexpr bool is_forced_spanning_portal_3d(
         std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) noexcept
     {
         const std::int64_t y_par = floor_mod(iy, 2LL);
         if (axis == 0) { // X-face between lx = ix - 1 and ix on plane iy
             if (iy == 0 && iz == 0 && (ix == 0 || ix == 1)) return true;
             const std::int64_t lx = ix - 1;
             const std::int64_t u  = (lx - iz) + y_par;
             if (floor_mod(u, 2LL) == 0) return true;            // Intra-ribbon meandering step (2m -> 2m+1)
             const std::int64_t m  = floor_div(u, 2LL);
             return floor_mod(lx + iz + 2LL * m + iy, 4LL) == 1; // Inter-ribbon bridge (2m+1 -> 2m+2) for EVERY m & iy
         }
         if (axis == 2) { // Z-face between tz = iz - 1 and iz on plane iy
             if (iy == 0 && ix == 0 && (iz == 0 || iz == 1)) return true;
             const std::int64_t tz = iz - 1;
             const std::int64_t u  = (ix - tz) + y_par;
             if (floor_mod(u, 2LL) != 0) return true;            // Intra-ribbon meandering step (2m+1 -> 2m)
             const std::int64_t m  = floor_div(u, 2LL);
             return floor_mod(ix + tz + 2LL * m + 3LL * iy, 8LL) == 2; // Secondary cross-ribbon loop
         }
         if (axis == 1) { // Y-face (vertical trunk shaft / fault pitch) between by = iy - 1 and iy
             if (ix == 0 && iz == 0 && (iy == 0 || iy == 1)) return true;
             const std::int64_t by = iy - 1;
             return (floor_mod(ix + 2LL * by, 4LL) == 0) && (floor_mod(iz + 3LL * by, 4LL) == 0);
         }
         return false;
     }
     ```
3. **Three Distinct Connectivity Graphs:** Maintain $\Gamma_S$ (intended historical/semantic routes), $\Gamma_G$ (realized open geometric void/fluid portals), and $\Gamma_N(c, t)$ (capability-filtered traversability for `Walk`, `Crawl`, `Climb`, `Swim`, `SubmergedDive`, `Fly`, `Minecart`, `Hoist`).

### 6.2.1 3D `CaveSkeleton` Geometry, Overpass Separation & Portal Thresholds

- **`CaveSkeleton` of a Region (`"ISLWE/CAVE/SKELETON"`):**
  The skeleton belongs to the Region. Its nodes are the anchors and junctions of §6.1 item 1, its edges the routed conduits; each District adds the side passages along them. Nothing is placed relative to a chunk. Edges use uniform clamped 4-point cubic B-splines ($B_0(t)=\frac{(1-t)^3}{6}, B_1(t)=\frac{3t^3-6t^2+4}{6}, B_2(t)=\frac{-3t^3+3t^2+3t+1}{6}, B_3(t)=\frac{t^3}{6}$) with deterministic lateral and vertical meander, and run through the borders of chunks without a step or a bend that the rock does not give. Vertical shafts join passages of different levels; their height follows from the passages that they join.
- **2D XZ Plan-Crossing Overpass Check:** Uses `orient2d_mm` to test edge plan crossings. Whenever two passages cross in XZ with vertical clearance $|\Delta y| \ge r_{\text{new}} + r_{\text{prev}} + 2{,}400\text{ mm}$, preserve both as a **grade-separated 3D overpass** (`0` SDF merge); otherwise merge at an explicit junction/karst-piracy node.
- **Capability Graph Thresholds & Non-Forced Portals:**
  - `Fluid` ($G_{\text{fluid}}$): conduit diameter `>= 100 mm`;
  - `Walk` ($G_{\text{walk}}$): `width >= 900 mm`, `height >= 1,800 mm`, `slope <= 38 deg` (`|dy|*1000 <= horiz*781`), `dy_water > -600 mm`;
  - `Crawl` (`>= 680 mm`), `Climb` (`slope > 38 deg` or shaft), `Swim`/`Dive` (`dy_water <= -600 mm`), jumpable chasm `<= 3.2 m`.
  - A face of a chunk is open exactly where a feature of Region or District scale crosses it. No face is opened by chance. Whether a trunk conduit crosses a face between two Regions is decided by `is_forced_spanning_portal_3d` (§6.2); `compute_shared_portal_3d`, which draws lots, is for worlds of Appendix C only.

### 6.2.2 `VerticalMorphologyProfile` & Volumetric Conformance Archetypes

Every macro-region archetype binds an explicit deterministic `VerticalMorphologyProfile` governing 3D verticality, overpass separation, vertical cycles, and local planar bounds:

```cpp
struct VerticalMorphologyProfile {
    std::uint32_t profile_id;                  // Stable hash/index of archetype profile
    std::int32_t  v_z_min_q16;                 // Lower bound of vertical travel variation ratio V_z
    std::int32_t  v_z_max_q16;                 // Upper bound of V_z
    std::int32_t  r_overlap_min_q16;           // Minimum grade-separated XZ plan-crossing overlap ratio
    std::int32_t  r_vcycle_min_q16;            // Minimum vertical cycle-basis ratio (loop |dy| >= 8,000 mm)
    std::uint16_t stacked_route_prob_u16;      // Q0.16 probability of multi-tier stacked conduits
    std::uint16_t non_intersecting_cross_u16;  // Q0.16 target probability of grade-separated overpasses
    std::uint16_t reascending_prob_u16;        // Q0.16 probability of U-bend / phreatic reascending loops
    std::int32_t  shaft_freq_per_km_q16;       // Target PitchShaft / winze count per linear km of backbone
    std::uint16_t chimney_pit_ramp_weights_u16[3]; // Normalized Q0.16 mix for {Chimney, Pit, HelicalRamp}
    std::int32_t  chamber_aspect_min_q16;      // Min height/span ratio for major chambers
    std::int32_t  chamber_aspect_max_q16;      // Max height/span ratio for major chambers
    std::int32_t  min_septum_mm;               // Solid rock septum >= 2,400 mm for overpasses
    std::int32_t  layer_correlation_q16;       // Stratigraphic horizontal-bedding bias [-65536..+65536]
    bool          local_planar_allowed;        // True ONLY for engineered mine horizons / planar rooms
};
```

- **Fixed-Point Volumetric Topology Metrics (`Q16.16`):** Over the accepted `CaveSkeleton` edge set $E$ of the Region, shafts included (length $L_e = \max(1, \|\mathbf{p}_b - \mathbf{p}_a\|_2)$ in mm) and fundamental cycle basis $C$:
  - $V_z = \lfloor (\sum_{e \in E} |\Delta y_e| \ll 16) / \max(1, \sum_{e \in E} L_e) \rfloor$;
  - $R_{\text{overlap}} = \lfloor (|\{e \in E_{\text{nonshaft}} : \exists e' \text{ XZ-crossing } e \text{ with } |\Delta y| \ge r_e + r_{e'} + \text{min\_septum\_mm}\}| \ll 16) / \max(1, |E_{\text{nonshaft}}|) \rfloor$;
  - $R_{\text{vcycle}} = \lfloor (|\{c \in C : (\max_{v \in c} y_v - \min_{v \in c} y_v) \ge 8{,}000\text{ mm}\}| \ll 16) / \max(1, |C|) \rfloor$.
- **Canonical Built-In Archetype Bounds (Floors Cannot Be Zeroed by Content Packs):**

| Archetype (`profile_id`) | $V_z$ Band (`Q16.16`) | $R_{\text{overlap,min}}$ | $R_{\text{vcycle,min}}$ | `stacked` / `cross` / `reascend` | Shafts `/ km` | `min_septum_mm` | `local_planar_allowed` |
|---|---|---|---|---|---|---|---|
| `1: sedimentary_planar` | `[3,277 .. 16,384]` (`0.05..0.25`) | `0` (`0.00`) | `0` (`0.00`) | `0.10 / 0.05 / 0.05` | `0.60` (`39,322`) | `2,400` | `true` (bounded horizon) |
| `2: mixed_karst` | `[16,384 .. 39,322]` (`0.25..0.60`) | `6,554` (`0.10`) | `6,554` (`0.10`) | `0.28 / 0.22 / 0.20` | `1.60` (`104,858`) | `2,400` | `false` |
| `3: fracture_abyss` | `[36,045 .. 58,982]` (`0.55..0.90`) | `9,830` (`0.15`) | `9,830` (`0.15`) | `0.35 / 0.25 / 0.15` | `3.20` (`209,715`) | `2,800` | `false` |
| `4: vertical_mine_ruin` | `[29,491 .. 51,118]` (`0.45..0.78`) | `16,384` (`0.25`) | `13,107` (`0.20`) | `0.45 / 0.32 / 0.28` | `2.40` (`157,286`) | `2,400` | `true` (stopes/levels only) |
| `5: mega_cavern_network` | `[26,214 .. 49,152]` (`0.40..0.75`) | `13,107` (`0.20`) | `9,830` (`0.15`) | `0.30 / 0.24 / 0.22` | `1.80` (`117,965`) | `3,200` | `false` |

- **Repair & Failure Rule:** Violation of any non-zero hard floor lays the Region out again on `"ISLWE/CAVE/SKELETON"` advancing `retry_ordinal` up to `max_profile_retries = 4`; persistent failure returns `FailureKind::UnsatisfiableConstraint` (error code `"GENERATION_PROFILE_UNSATISFIED"`) rather than shipping a collapsed 2D floorplan.

## 6.3 Eight-Class Causally Grounded Speleothems (Zero Floating Geometry)

Speleothem growth integrates $dm/dt = A k \max(S_{\text{sat}} - 1, 0)$ over regional hydrological history from fracture drip loci (or freeze-drip icicle accretion in `IceCave` regimes). Because $+Y$ is Up (§1.2) and solid rock/ice satisfies $D(\mathbf{p}) < 0$, every ceiling attachment shifts upward ($+\Delta Y$) into ceiling rock where $D < 0$, every floor attachment shifts downward ($-\Delta Y$) into floor rock where $D < 0$, and every solid speleothem SDF $D_{\text{spel}}(\mathbf{p})$ ($< 0$ inside solid mineral/ice) unites into the world field via $D_{\text{world}} \leftarrow \min(D_{\text{world}}, D_{\text{spel}})$:

1. **Conical Stalactites, Soda Straws & Glacial Icicles:** Ray-marched upward ($+Y$) from void to ceiling isosurface $D(x, y_{\text{ceil}}, z) = 0$, solid overburden verified at $y_{\text{ceil}} + 0.90\text{ m}$ ($D < 0$), and conical root buried **`+1.45 m` upward (`y_root = y_ceil + 1,450 mm`)** deep inside solid ceiling rock ($D < 0$); active tips drip Minnaert bubbles into `Psi`/`Hcal`.
2. **Flared Stalagmites:** Aligned directly beneath ceiling drip vectors clear of primary `Walk` corridors at floor isosurface $D(x, y_{\text{floor}}, z) = 0$, solid substrate verified at $y_{\text{floor}} - 0.65\text{ m}$ ($D < 0$), and flared base buried **`-0.65 m` downward (`y_base = y_floor - 650 mm`)** into solid floor rock ($D < 0$).
3. **Joined Fluted Calcite / Ice Columns:** Continuous floor-to-ceiling pillars anchored from $y_{\text{floor}} - 0.65\text{ m}$ to $y_{\text{ceil}} + 1.45\text{ m}$, contributing structural roof support $S_k$ to `Rho`.
4. **Inclined Ceiling Draperies ("Bacon-Rind" Curtains):** Translucent undulating calcite fins swept along $15^\circ\text{–}65^\circ$ ceilings with upper seam buried `+0.45 m` (`+Y`) into solid ceiling rock (`sss = 0.45`).
5. **Wet Ribbed Flowstone Cascades:** Wall/floor calcium-carbonate sheets below fracture seeps (`roughness = 0.16`, dielectric water-film clearcoat).
6. **Terraced Rimstone Dams (Gours):** Sinusoidal micro-weirs anchored `-0.35 m` (`-Y`) into gentle stream beds, impounding calm pools.
7. **Capillary Helictites & Hoarfrost Needles:** Anisotropic crystal twigs rooted `+0.25 m` along wall/ceiling fracture normals into solid host rock in low-draft pockets.
8. **Giant Hydrothermal Selenite Megacrystals:** Hexagonal translucent gypsum beams up to $11\text{ m}$ spanning `EvaporiteGeode` vugs with both terminal sockets buried `1.10 m` outward along the beam axis into solid geode wall rock (`sss = 0.65`).

---

# Part 7 — Sparse `128 mm` SDF Bricks, 6-Face QEF Dual-Feature Meshing & GPU Cluster DAGs

## 7.1 Sparse Volumetric Page Table & Certified SDF Bricks (`L2_geometry`)

1. **Authoritative `SdfGraph` & Lipschitz-Safe Evaluation ($D < 0$ Solid, $D > 0$ Void):**
   - Supports analytic primitives (`Plane`, `Sphere`, `Box`, `Ellipsoid`, `Capsule`, `Torus`, `HexPrism`), precomputed parallel-transport cubic B-spline `SweepOp`s (`SweepSegFrame` built once at construction; zero heap allocation in `evaluate()`), conservative AABB-pruned `UnionOp`/`IntersectOp`/`SubtractOp`/`SmoothMin`/`SmoothMax`/`ChamferMin`, and bounded `WarpOp` (with Lipschitz step factor $\le 1 / (1 + \|\nabla \mathbf{w}\|_\infty)$).
2. **Sparse `16 × 16 × 16` Bricks (`128 mm` Voxels, `2,048 mm` Brick Extent):**
   - Each `32.768 m` Chunk addresses $16^3$ logical bricks. Untouched bricks store zero-payload tags (`ConstantSolid` $D < 0$, `ConstantVoid` $D > 0$, `ProceduralImplicit`) **only** when interval arithmetic or Lipschitz range bounds certify no interior zero crossing ($|D_{\text{center}}| > L_{\text{Lip}} \cdot \frac{\sqrt{3}}{2} \cdot 2{,}048\text{ mm}$).
   - Excavations, blast craters, masonry construction, and settled collapse talus materialize quantized `int16_t sdf_mm` + `uint16_t material_id` bricks backed by `Dcal` `SdfEditDelta` chains (periodically compacted into replacement bricks once chain length $> 64$).

## 7.2 6-Face Haloed Asymptotic-Decider QEF Dual-Feature Surface Extraction (`ALG-MESH-DUAL-CONTOUR-v3`)

To achieve **zero boundary cracks (`0 ULP`)**, **sharp architectural/crystal creases**, and **strictly 2-manifold closed shells**:

1. **Global-Coordinate 2-Cell Border Halo:**
   - Extract world terrain/architecture grids at `256 mm` (`HeroLOD` near-field world architecture/speleothems), `1,024 mm` (`Chunk LOD0`, $N = 32$, $37^3$ corner lattice), or `2,048 mm` (`Chunk LOD1`, $N = 16$, $21^3$ corner lattice) by evaluating $D(\mathbf{p})$ at exact global integer millimetre coordinates $\mathbf{p}_{i,j,k} = \mathbf{O} + ((i - 2)\Delta, (j - 2)\Delta, (k - 2)\Delta)$ for $(i,j,k) \in [0, N + 4]^3$. Shared boundary faces, edges, and corners evaluate identical global integer inputs across adjacent chunks (`0 ULP` drift).
2. **12-Step Fixed-Work Hermite Bisection & Bilinear Asymptotic Decider:**
   - On every sign-changing canonical edge (`CanonicalEdgeKey { lower_endpoint_mm, axis, lod }`), isolate the root via **12 fixed bisection steps** (`EdgeParamQ24`) and evaluate symmetric central-difference outward rock-to-void unit gradient $\mathbf{n}_e = +\nabla D(\mathbf{p}_e) / \|\nabla D(\mathbf{p}_e)\|_2$ (pointing toward $D > 0$ open void).
   - Partition multi-component cells and `4`-crossing checkerboard saddle faces deterministically via the exact bilinear **Asymptotic Decider** (`d00 * d11` vs. `d10 * d01`), emitting one dual vertex per disjoint contour component.
   - For saddle-through-saddle shared faces where both adjacent cells reconnect both face contours, insert two distinct face-contour midpoint vertices and fan the 4 dual quads from a unique face-center vertex so every interior edge is **strictly 2-manifold (`0` non-manifold edges)**.
3. **12-Sweep Jacobi Constrained QEF & Integer-Millimetre Seam Snapping:**
   - Accumulate $\mathbf{A}^T\mathbf{A}$, $\mathbf{A}^T\mathbf{b}$ in canonical `CanonicalEdgeKey` order (`binary64`, `/fp:strict`), solve via 12-sweep Jacobi eigendecomposition (`rank_eps = 2^-40 * lambda_max`) with Tikhonov regularization toward the Hermite mass point $\bar{\mathbf{p}}$ ($\lambda = 0.08$), clamp to constrained face/edge/corner subproblems if outside `[0, Delta]^3`, and snap local coordinates to exact integer millimetres in `[2 mm, Delta_mm - 2 mm]^3`.
   - Emit owned quads on grid edges $(x, y, z) \in [1, N]^3$ with outward CCW winding facing the $D > 0$ void endpoint and split along the normal-coherent diagonal (`orient3d_mm` tie-break).
4. **Conservative Enclosure & Portal Leak Verifier (`UNI-MESH-001..004`):**
   - Validates every extracted mesh and test region for oriented half-edge manifoldness, cyclic single-fan vertex links, zero degenerate/self-intersecting triangles, and 6-neighbor conservative voxel flood-fill agreement classifying all openings strictly into `AuthorizedPortal`, `StreamingBoundary`, `UnexpectedLeak` (hard failure `== 0`), or `MalformedSurface` (hard failure `== 0`).

## 7.3 Hierarchical GPU Cluster DAG Virtual Geometry (`L2_geometry` + `meshoptimizer`)

To render kilometer-scale mega-caverns simultaneously with centimeter-scale foreground rock without `PortalBulkheadCap` walls or `96 m` fog cutoffs:

1. **Cluster DAG Construction (`AAA-MESH-003`):**
   - Partition `LOD0` chunk/asset meshes into spatially coherent **meshlets** (`max 64 vertices`, `max 124 triangles` $\le 128$ so `TriangleId` fits in `7 bits`) preserving material and chunk-seam boundaries, with quantized chunk-relative vertex positions, bounding sphere, AABB, normal cone (backface cluster culling), and parent/child error bounds.
   - Iteratively group 4–8 sibling clusters, lock outer group boundary edges, simplify to $50\%$ triangles via `meshoptimizer` attribute-and-boundary-constrained QEM, and split into parent clusters—forming a **seamless Hierarchical Cluster DAG** up to `4.194 km` Region macro-clusters.
2. **Crack-Free Runtime DAG Cut:**
   - Every DAG group enforces a monotone parent/child error metric $e_{\text{parent}} > \max_{c} e_{\text{child}}$. At render time, a GPU compute pass selects the unique crack-free cut where `parent_projected_error_px > threshold_px && self_projected_error_px <= threshold_px` (`threshold_px = 1.0 px` on `A2`/`A3`, `1.5 px` on `A1`, `2.0 px` on `A0`), appending each surviving cluster into `VisibleClusterBuffer` (`1 .. 33,554,431`, indexed by `25-bit VisibleClusterId`) and keeping parent clusters resident until all child clusters in a streaming group are uploaded.
3. **Separate Conservative Collision Proxy:**
   - `R4` Jolt physics and ray selection consume the un-decimated `LOD0` static collision mesh / canonical `128 mm` SDF within the active `3 × 3 × 3` player reality cube, plus conservative solid barriers at any not-yet-generated frontier—guaranteeing an entity can never fall through streamed terrain.

## 7.4 Asynchronous 3D Volumetric Streamer, Residency Shells & `ChunkPlan` (`L8_runtime`)

1. **Residency by Distance:**
   - Rock is held at `256 mm` contour cells within `16 m` of the player, at `1,024 mm` in the `3 × 3 × 3` cube (`98.304 m` edge; full `R4` collision, lights and props; never evicted), at `2,048 mm` in the `5 × 5 × 5` and at `4,096 mm` in the `7 × 7 × 7` cube. What is finer than `256 mm` is displacement and normal in the material (§13.2), down to the sub-centimetre relief of §1.1.
   - Every chunk of a shell that the player could see into is loaded, nearest first. None is left out because a count is reached.
   - Beyond them the clusters of §7.3 show the Region up to the end of every line of sight, `2,000 m` and more, with no gap, no fog and no fade that hides the change from one level to the next.
   - What is held is bounded by the memory of the tier (§1.3) alone. Eviction is strict LRU from the farthest shell inwards.
2. **Asynchronous `StreamDirector` State Machine (`StreamItemKey`):**
   - Keys every streamable unit as `StreamItemKey { StreamableKind, RegionId, ChunkCoord3D, std::uint8_t lod }` transitioning strictly `Unrequested -> Queued -> Loading -> ReadyToCommit -> Resident -> Unloaded`.
   - Worker threads (`JobSystem`) execute `ensure_plan`, geometry extraction, and Cluster DAG cooking off the main thread; GPU buffers upload once per unique `(MacroCoord, ChunkCoord3D, lod)` and retire strictly in lockstep with CPU LRU eviction, `Dcal` edits, and `OriginAnchor` shifts.
   - `commit_barrier()` atomically promotes ready chunks at frame start within `p99 <= 2.0 ms` (`main_thread_mesh_stalls == 0`); `prefetch()` projects player velocity up to `6` chunks ahead along open $\Gamma_G$ portals.
3. **`ChunkPlan`: A Chunk Is a Cut, Not a Place (`D < 0` Solid):**
   - `ensure_plan(cx, cy, cz)` collects everything laid out at Region and District scale (§6.1, §6.2, §8, §10) that touches the chunk with its margin: passages, chambers, mega-caverns, rivers, dungeons, mines, settlements and roads. It `MUST NOT` make a room, a floor, an opening or a kind of place of its own. **A chunk that nothing touches is solid rock, and that is the normal case.**
   - A kind (`NaturalCavern`, `AncientDungeon`, `DelverMine`, `CrystalRift`, `SeleniteGeode`, `FloodedGrotto`, `LavaTubeGallery`, `AbyssalVentChamber`, `SubterraneanSettlement`) belongs to a feature. One chunk `MAY` hold parts of several, and most features go through many chunks.
   - A floor belongs to the feature that it lies in, follows its slope, and runs through the border of the chunk.
   - **Composition (§1.2 Solid-Negative):** World SDF starts at background rock `d_world = -16,384 mm` (solid). Over the features of the `3 × 3 × 3` neighbor `ChunkPlan`s:
     1. Each chamber ($D_{\text{shell}} > 0$ inside void) applies the floor of its feature $D_{\text{ch}} = \min(D_{\text{shell}},\; y - y_{\text{floor}}(x, z))$ and carves void via $\operatorname{smax}(D_{\text{world}}, D_{\text{ch}}, 1{,}250\text{ mm})$;
     2. Passages carve along their splines with their own cross-section and floor via $\operatorname{smax}(D_{\text{world}}, D_{\text{pass}}, 1{,}150\text{ mm})$;
     3. Shafts unite **after** chamber floors via $\operatorname{smax}(D_{\text{world}}, D_{\text{shaft}}, 850\text{ mm})$;
     4. Sparse `Dcal` `128 mm` brick edits and solid speleothems/talus ($\min(D, D_{\text{solid}})$) apply, with fast early-out outside `[-2,400 mm, +3,200 mm]` before adding deterministic `WorldKey`-keyed `Q16.16` rock relief.
   - **Check:** Over a Region, the heights of floors, the widths of passages and the places of chambers `MUST NOT` show a period of `32,768 mm`, and the rock of a world `MUST` change where one of its conduits is taken out.
   - **Worlds of earlier versions** keep the layout that they were made with (Appendix C). The layout is chosen by the generator bundle of the save, never by the version of the program. A program that does not know the bundle of a save `MUST` say so and leave the file as it is.

---

# Part 8 — Multiscale Conserved Hydrology (`F0`–`F2` Authoritative $\to$ `F3` Presentation APIC/FLIP) & Acid Mine Drainage

## 8.1 Four-Tier Hydrology Architecture (`F0`–`F2` Conserved Authoritative `Hcal`, `F3` Presentation Only)

Authoritative water volume lives strictly in tiers `F0`–`F2` and is conserved across the entire world in exact integer millilitres (`mL`) linked across `F0` $\leftrightarrow$ `F2` promotions via 56-byte-header `UPGX` / 86-byte `FluxReceipt`s:

1. **`F0` / `F1` Regional `HydroGraph` & Boyle's-Law Siphon Air-Bells:**
   - Chamber storage capacity uses exact `WideInt128` geometry (`sphere_capacity_mL`: $\min(4 \times 10^{12}, \max(1, \lfloor 4189 \cdot r_{\text{mm}}^3 / 10^6 \rfloor))$ or integrated SDF void storage curve $V(h)$).
   - Snapshot-simultaneous edge fluxes evaluate `FreeSurfaceWeir` ($Q = C_w \max(0, h_{\text{up}} - z_{\text{crest}})^{3/2}$), `SubmergedOrifice`, `PressurizedPipe`, `SluiceGate`, and porous `DarcySeepage` ($q = -K \nabla H$) using `isqrt64` over total piezometric head $H_i = z_i + h_{\text{water},i} + P_{\text{gas},i} / (\rho g)$.
   - **Sealed Siphon Air-Bells:** In unvented flooded chambers, rising water compresses trapped gas headspace $V_{\text{gas},i} = \max(V_{\text{gross},i} - V_{\text{water},i}, V_{\text{gas,min}})$, raising $P_{\text{gas},i} = n_i R T_i / V_{\text{gas},i}$ until hydraulic back-pressure halts further flooding—creating breathable high-pressure **air-bell pockets** beyond submerged cave siphons!
   - Outgoing fluxes exceeding donor inventory scale proportionally in ascending `ConnectionId` order; closed-basin drift is **zero millilitres**.
2. **`F2` Local Well-Balanced HLL Shallow-Water Surge Grid (`FlashFloodGrid`):**
   - Promoted automatically in `R4` chunks during sluice releases, dam breaks, or aquifer mining breaches ($\Delta h > 0.35\text{ m}$) on a `32 × 32` (`1.024 m` cell) finite-volume grid solving conservative $\mathbf{U} = (h, hu, hv)^T$ with Audusse hydrostatic reconstruction, positivity-preserving HLL Riemann fluxes, Manning bed friction, and CFL $C \le 0.45$.
   - Extinguishes floor flames with steam hiss, applies quadratic hydrodynamic drag $\mathbf{F}_{\text{drag}} = \frac{1}{2}\rho_w C_d A_\perp \|\mathbf{v}_w - \mathbf{v}_e\|(\mathbf{v}_w - \mathbf{v}_e)$ to characters and Jolt rigid bodies, and reconciles boundary outflow into `F0` via `FluxReceipt`s.
3. **`F3` Local 3D Free-Surface Incompressible APIC/FLIP (`LocalPhysical` Presentation Only — All Tiers When Enabled):**
   - Strictly `LocalPhysical` visual presentation on `A2`/`A3` (or whenever enabled under any profile) in bounded active domains (`32³` to `96³` staggered MAC cells around active `R4` waterfalls, sluice jets, and breach cascades; strict particle budget $\le 262{,}144$):
     - Reads `F0`/`F2` boundary inflow, surface height, and velocity **one-way** from the immutable post-tick snapshot; **never writes back to `Hcal`, never emits authoritative `FluxReceipt`s, and never alters `.islwe` state, `identity_hash`, or `gameplay_hash`** (`A0`–`A4` world hashes remain bit-identical whether `F3` is active or disabled).
     - Executes Affine Particle-in-Cell (`APIC`) P2G momentum + affine $\mathbf{C}_p$ transfer $\to$ SDF cut-cell solid wall no-penetration $\to$ Multigrid-Preconditioned Conjugate Gradient pressure projection $\nabla \cdot (\frac{1}{\rho}\nabla p) = \frac{1}{\Delta t}\nabla \cdot \mathbf{u}^*$ (`rel_res <= 1e-5`, `max_iter = 24`) $\to$ `97% APIC / 3% PIC` G2P velocity update $\to$ RK2 CFL advection.
     - Extracts smooth narrow-band level-set water mesh + derived spray/foam/bubble emitters for visual rendering, discarding local solver state cleanly on domain exit.

## 8.2 Exothermic Pyrite Acid Mine Drainage (`AMD`) & Freeze-Thaw Phase Coupling

- Conserved dissolved/suspended mass (`mg`) advects proportionally with carrier water flux (`concentration = mass_mg / volume_mL`).
- Oxygenated water contacting exposed `mineral.bedded_sulfide` or `rock.anthracite_coal` executes stoichiometric pyrite oxidation ($\text{FeS}_2 + \frac{15}{4}\text{O}_2 + \frac{7}{2}\text{H}_2\text{O} \to \text{Fe(OH)}_3\downarrow + 2\text{H}_2\text{SO}_4 + \Delta H$): consuming dissolved/Zone-0 $\text{O}_2$, lowering `pH_q8` from `1894` (`pH 7.40`) down to `563` (`pH 2.20`), depositing rust-orange `yellowboy` (`SulfurOchreCrust`) onto `M`, releasing exothermic heat into `Hcal`, and accelerating `Rho` iron rail/gate/tool corrosion $6\times$.
- **Ice-Cave Freeze-Thaw Latent Heat:** In `IceCave` zones, heat exchange across $273{,}150\text{ mK}$ absorbs or releases exact latent heat of fusion ($334\text{ J/g} = 334{,}000\text{ mJ/mL}$), transferring exact water mass (`mL` $\leftrightarrow$ `mg` ice) via `FluxReceipt`s and degrading host-rock joint `GSI` over repeated freeze-thaw expansion cycles.

---

# Part 9 — Stratified 3-Zone & Spatial Gas, Davy Safety-Lamp Physics, Barometric Wind, Fire & Jolt Hoek-Brown Fracture

## 9.1 Three-Zone Molar Gas Buoyancy, `16×3×16` Spatial Gas Grid & Cave Winds (`Hcal`)

1. **Conserved 8-Species Molar Inventory (`gas_umol`):**
   Tracks exact integer micromoles (`µmol` $\ge 0$) in fixed slot order and centi-molar mass (`g/mol × 100`): `0 = N2` (`2801`, $28\text{ g/mol}$), `1 = O2` (`3200`, $32$), `2 = CO2` (`4401`, $44$ *chokedamp*), `3 = CH4` (`1604`, $16$ *firedamp*), `4 = CO` (`2801`, $28$ *whitedamp*), `5 = H2S` (`3408`, $34$ *stinkdamp*), `6 = H2O_vapor` (`1802`, $18$), and `7 = Radon_Spores` (`22200`, $222$) across **three vertical buoyancy zones** per chamber (`Zone 0` Floor Sump `[0, 0.25H]`, `Zone 1` Standing Mid-Column `[0.25H, 0.78H]`, `Zone 2` Ceiling Cupola `[0.78H, 1.00H]`) plus resident `R4` **`16 × 3 × 16` (`2.048 m` horizontal) `SpatialGasGrid`s** exchanging seamless cross-chunk boundary `FluxReceipt`s.
2. **Physical Buoyancy & Richardson-Number Shear Mixing:**
   - Bulk dry air (`N2`, `O2`) is exempt from artificial gravitational demixing. Quiescent ticks sort dense trace gases (`CO2`, `H2S`, `Radon_Spores`) into `Zone 0` floor sumps/crawlways and buoyant trace gases (`CH4`, `CO`, `H2O_vapor`) into `Zone 2` ceiling domes at rate $k_b \propto |M_s - 28.97|$.
   - Conduit airflow turbulently mixes zones when $\text{Re} > 2{,}300$, damped above the Miles-Howard stability threshold ($\text{Ri} > 0.25$) by $1 / (1 + 4\max(0, \text{Ri} - 0.25))$.
3. **Barometric Tide & Geothermal Chimney-Effect Ventilation:**
   - Antisymmetric portal gas flux $Q_{ij} = G_{ij}\operatorname{sgn}(\Delta P)\sqrt{|\Delta P|}$ is driven by planetary barometric tide $\Delta P_{\text{baro}}(t) = \operatorname{mul\_q16}(\operatorname{sin\_q16}(\lfloor t_{\text{ticks}} / 12{,}000 \rfloor \bmod 411{,}775), 180)\text{ Pa}$ (`±180 Pa` on surface-vented Regime-0 portals) plus geothermal chimney buoyancy $\Delta P_{\text{chimney}} = \lfloor (\bar{T}_{\text{K}} - 286)\Delta z_{\text{m}} / 25 \rfloor$—driving realistic winds through narrow cave throats (exciting `Psi` Helmholtz/waveguide whistles) and advecting smoke and olfactory scent plumes.

## 9.2 Stoichiometric Fire, `5%–15% CH4` Deflagration & Davy Safety-Lamp Diagnostics

- **Combustion & Heat Conduction:** Active fires consume stoichiometric `fuel_g` and `O2` (`>= 12.0%`), emit `CO2`, `CO`, `Smoke`, and enthalpy (`EnergyMilliJ`), conduct heat into rock/ice walls ($\rho c_p \partial T / \partial t = \nabla \cdot (k \nabla T) + Q$), and self-extinguish in sealed rooms once `O2 < 12.0%`.
- **`5.0%–15.0%` Firedamp Deflagration:** Any unshielded flame, torch, brazier, or pick-on-pyrite flint spark entering a cell where integer permille $1000\,X_{\text{CH4}} \in [50, 150]$ and $1000\,X_{\text{O2}} \ge 120$ triggers stoichiometric **Firedamp Deflagration** ($\text{CH}_4 + 2\text{O}_2 \to \text{CO}_2 + 2\text{H}_2\text{O}$): propagating an overpressure shockwave $\Delta P$ across $\Gamma_G$, applying blast impulses to Jolt bodies and timber shoring, and recording a `FiredampBlast` event in $\Theta$.
- **Shielded Davy/Geordie Miner's Safety Lamp (`item.miners_safety_lamp`):** Its wire-gauze arrestor prevents external `CH4` ignition while providing diegetic gas readouts:
  - **$1000\,X_{\text{CH4}} \in [10, 49]$ (`1.0%–4.9%`):** A **pale cyan-blue methane aureole halo** rises above the wick proportional to `CH4` concentration; at `>= 5.0%` (while `O2 >= 12.5%`, including above UEL `15.0%`, while `explosive_envelope` remains `CH4 in [50, 150] && O2 >= 120`) the gauze fills with blue flame (`gauze_blue_flame = true`, `methane_halo_q16 = 65536`) and hisses audible warning (`audible_hiss = true`, `SafetyLampFlameState::GauzeBlueFlameHiss`).
  - **$1000\,X_{\text{O2}} < 165$ (`< 16.5%`):** Flame dims and reddens, **extinguishing cleanly at `< 12.5% O2`** before player hypoxia (`< 10.0% O2`).
- **One Sampler:** Whatever burns, breathes or measures somewhere asks one place what the air is there: that of its cell in the grid of §9.1, or of its layer where a room has no grid. A flame that moves and is not behind gauze asks wherever it is, a spark where it is struck, and a fire that stands once a second. A flame that meets firedamp burns the pocket that it met, which is all cells of its layer that touch one another and can burn, and the blast goes out from the flame.
- **Words for the Air:** The player can have said in words what is in the air at their head: what it is, how much of it, and what it does. Firedamp that gathers under the roof above them is named too, because whoever stands below it breathes good air.

### 9.2.1 Stoichiometric Fire & Firedamp Deflagration Parameters (`120 kHz` Ticks)

Stepped in `step_fire_and_deflagration` over interval `dt_ticks` (nominal `6,000` ticks $= 50\text{ ms}$; `dt_ms = floor_div(dt_ticks, 120)`):
- **Ignition & Self-Extinguishment:** Active fire requires `fuel_g > 0`, `1000 * X_O2 >= 120` (`12.0%`), and `ActiveFire::temperature_mK >= 520,000` (`520 K`). An uncontrolled blaze is `!shielded_safety_lamp && temperature_mK >= 900,000`.
- **Fuel & Stoichiometric Gas Exchange:** Fuel consumed per step is `burn_g = min(fuel_g, max(1, dt_ticks / 6,000))`. $\text{O}_2$ demand per `6,000` ticks is `120 µmol` (shielded safety lamp), `1,500 µmol` (contained brazier `< 900 K`), or `burn_g * 30,000 µmol` (uncontrolled blaze). Consumed `o2_burn_umol = min(o2_avail, o2_demand)` converts stoichiometrically with exact `0-µmol` balance (`co2 = floor(o2_burn_umol * 90 / 100)`, `co = floor(o2_burn_umol * 8 / 100)`, `h2o_vapor = o2_burn_umol - co2 - co`; soot deposits onto `M.soot_u16`) with temperature gain `+burn_g * 80 mK` (blaze) or `+2 mK` (contained), capped at `950,000 mK` and accounted via `EnergyMilliJ` (`subtype = 3`) `FluxReceipt`. Uncontrolled blazes (`>= 900 K`) burn overhead timber shoring by `max(1, dt_ticks / 3,000) mm` per step (braziers/lamps never strip shoring).
- **Firedamp Deflagration (`5.0%–15.0% CH4`):** Triggers iff `!shielded_safety_lamp && enable_firedamp_deflagration && 50 <= ch4_permille <= 150 && o2_permille >= 120`. Reacts `react_ch4 = min(ch4_avail, o2_avail / 2)` (`-react_ch4` `CH4`, `-2*react_ch4` `O2`, `+react_ch4` `CO2`, `+2*react_ch4` `H2O_vapor`, exact `0-µmol` balance), spikes zone pressure `+240,000 Pa` (cap `650,000 Pa`) and temperature `+850,000 mK` (cap `1,800,000 mK`, emitting `EnergyMilliJ(3)` `FluxReceipt`), halves local timber shoring, drops chunk `GSI -= 10` (floor `15`), sets `soot_u16 = 65535`, pushes `+65,000 Pa` (scaled by `aperture_u16 / 65535` on sluices, cap `550,000 Pa`) + `1/8` of `H2O_vapor` afterdamp through open conduits via `GasMicromoles` `FluxReceipt`s, propagates a multi-hop `Gamma_G` shockwave (`<= 4` hops through open unblocked edges, `240,000 Pa >> hop`, blocked by closed doors, setting `Psi` `blast_shockwave_this_tick` and `blast_overpressure_Pa`, degrading hop-1 `Rho` shoring to `3/4` and `GSI -= 3`), and emits a Jolt blast impulse (`radius_mm = 16,000`, `peak_impulse_mNs = 250,000`).
- **Exact Integer Thermal Energy & Rock/Ice Wall Conduction PDE:** Chamber air heat capacity is `C_gas = max(1,000, floor(capacity_mL * 1,206 / 1,000,000))` (`mJ/mK`), wall shell heat capacity is `C_wall = 10 * C_gas`, and total thermal energy is represented exactly as `E = C * T_mK + rem_mJ` (`0 <= rem_mJ < C`; `SpatialGasGrid` cells store exact `thermal_mJ`). Fourier conduction (`step_thermal_conduction`) uses `k_rock = 2,800 mW/(m·K)` or `k_ice = 2,200 mW/(m·K)` (when `ice_mass_mg > 0 || T_mK <= 273,150`) with equilibrium-clamped gas-wall (`alpha_bp = clamp(k * dt_ticks / (120,000 * 40), 1, 2,500)`) and cross-chunk wall-wall (`alpha_bp = clamp(k * dt_ticks / (120,000 * 100), 1, 1,000)`) exchanges, plus advective conduit/`SpatialGasGrid` heat transport, emitting `EnergyMilliJ` (`subtype = 3`) `FluxReceipt`s with `0 mJ` drift.

## 9.3 Hoek-Brown / Voussoir Rock Mechanics, Rockbursts & `Manifold` + `Jolt` Voronoi Fracture (`Rho`, `L4_physics`)

1. **Hoek-Brown & Voussoir Arch Safety Factor (`SF`):**
   - Evaluates effective span $L_{\text{eff}} = \max(0.5\text{ m}, L_{\text{raw}} - \sum S_{\text{pillars/columns/shoring}})$, rock-mass capacity $\sigma_{\text{rm}} = \lfloor \frac{\sigma_{ci}}{10} \operatorname{exp\_q16}(\lfloor (\text{GSI} - 100) \cdot 65536 / 28 \rfloor) / 65536 \rfloor$ (degraded by pore water saturation, freeze-thaw damage, fault breccia, and blast damage), and flexural/arch demand $\sigma_{\text{demand}}$, yielding hysteretic `SF_q16`.
   - **Precursor Telegraphing:** $1.00 \le \text{SF} < 1.25$ emits periodic modal rock-stress pops and falling dust trickles. Player-erected mortised **Timber Shoring Posts** add `+0.60` to local `SF` (until rotted, burned, or blasted).
   - **Deep Hoop-Stress Rockbursts ($Z_{\text{depth}} > 2{,}500\text{ m}$):** Brittle `Granite`/`Basalt`/`Peridotite` walls where $\sigma_\theta = 2.4 \rho g Z_{\text{depth}} > 0.45 \sigma_{ci}$ without rock-bolting/shoring spall high-velocity rock slabs with rifle-crack acoustics and piezoelectric quartz flashes.
2. **Watertight `Manifold` Voronoi Fracture $\to$ `Jolt` Debris $\to$ Conserved `Dcal` SDF Talus:**
   - When $\text{SF} < 1.00$, excavate the failed roof slab upward ($+Y$) into a stable parabolic Voussoir breakout arch via `Dcal` `SdfEditDelta` ($D > 0$ void carve).
   - In `R4`, clip the detached rock solid against stress-aligned 3D Voronoi half-spaces using **`Manifold`** (`MANIFOLD_PAR=OFF`) to guarantee **100% watertight, non-overlapping fracture shards** ($\le 24$ convex/compound **Jolt** rigid bodies whose exact volumes sum to the detached rock mass), simulate dynamic fall and impacts in Jolt (crossing `PhysicsSemanticCommit` for entity/prop damage), and once kinetic energy settles below sleep threshold, bake the settled shards into a permanent volume-conserved `Dcal` SDF rubble talus bed ($D < 0$ solid deposit) + dust plume while invalidating `Recast` nav tiles, `Hcal`, `Psi`, and GI caches at a single epoch barrier!
3. **A New Room Bears Its Own Roof:** A room that joins the world has stood for ages, so none of its roofs and walls gives way in its first step. Where its span is too wide for its rock, it has what nature would have left there: a smaller span, a pillar that grows out of the floor and out of the roof, or an old fall, which is a heap under an open dome. What holds the roof up counts as `S` in item 1, and what has always held it does not rust away while somebody is near; posts that are put up later do, and the frames of mines and settlements burn (§9.2). Nothing hangs in the air: a heap that the history of a place left lies on the floor. A roof or a wall that gives way in play breaks out of the rock that is there, above or beside ground on which its pieces can come to lie, whether it was dug, struck or shaken loose; where no player is near, the hole and the heap are there at once.

### 9.3.1 Hoek-Brown, Voussoir Arch, Seismic Strain & Rockburst Parameters

- **Exact Integer `SF_q16` Formula (`compute_hoek_brown_sf_q16`):**
  1. `gsi = clamp(span.gsi, 15, 90)`, `sigma_rm_pa = floor((sigma_ci_pa / 10) * exp_q16(floor_div((gsi - 100) * 65536, 28)) / 65536)` (`WideInt128`).
  2. `L_eff_mm = max(500, span_mm - shoring_support_mm)`, `t_arch_mm = max(250, arch_thickness_mm)`, `rho_g = (density_kg_m3 * 981) / 100`.
  3. `q_tot_pa = (rho_g * t_arch_mm) / 1000 + (rho_g * 35 * L_eff_mm) / 100,000`; `sigma_demand_pa = max(1, floor((q_tot_pa * L_eff_mm^2) / (2 * t_arch_mm^2)))` (`WideInt128`).
  4. `SF_q16 = min(0x7FFFFFFF, floor((sigma_rm_pa << 16) / sigma_demand_pa))`: precursor `[65536, 81920)` (`1.00..1.25`), collapse `< 65536` (`< 1.00`).
- **Excavation & Seismic Strain Coupling (`120 kHz`):** Mining radius `r = clamp(radius_mm, 200, 4000)` adds `span_mm = min(32000, span_mm + r)` and reduces `arch_thickness_mm = max(350, arch_thickness_mm - r / 5)`. Fault strain (`"ISLWE/GEO/STRAIN"`) accumulates `48..144 / 65536` per `6,000` ticks scaled by `seismic_rate_u16 * 2`; reaching `threshold_q16 = 65536` emits `MicroTremor` and loosens adjacent spans with `SF_q16 < 70,779` (`1.08`: `t_arch -= 180 mm` min `300 mm`, `GSI -= 3` min `15`).
- **Deep Rockburst Condition:** Triggers iff `depth_m > 2,500`, `rock_unit_id in {1 [Granite], 7 [Basalt], 12 [Peridotite]}`, `shoring_support_mm < 1,500`, and `(24 * density_kg_m3 * 981 * depth_m) / 1000 > (45 * sigma_ci_mpa * 1,000,000) / 100`.

### 9.3.2 Physics-to-Semantic Commit Boundary (`PhysicsSemanticCommit`)

Rigid-body simulation inside Jolt is classified `LocalPhysical` unless an interaction crosses into persistent authoritative world state. Every consequential outcome (`damage`, `death`, `item transfer`, `trap/switch activation`, `structural failure`, `route closure`, `conserved fluid-zone entry`, `settled debris talus bake`) `MUST` cross the tick barrier via a canonical `PhysicsSemanticCommit`:

```cpp
enum class SemanticEventKind : std::uint16_t {
    ImpactDamage      = 1,
    EntityDeath       = 2,
    ItemTransfer      = 3,
    TriggerActivated  = 4,
    StructuralFailure = 5,
    RouteClosure      = 6,
    FluidZoneCrossing = 7,
    DebrisTalusBake   = 8,
};

struct PhysicsSemanticCommit {
    WorldTime         tick;           // Authoritative 120 kHz WorldTime at barrier commit
    std::uint8_t      phase;          // Part 4 SimulationPhase ordinal
    std::uint8_t      reserved{0};
    SemanticEventKind kind;
    std::uint32_t     reserved2{0};
    ObjectId          a;              // Primary participating object/body StableId
    ObjectId          b;              // Secondary object or terrain/zone StableId
    WorldPosition     contact;        // Quantized integer-mm contact locus (MacroCoord + local_mm)
    std::int64_t      impulse_mNs;    // Quantized normal impulse in millinewton-seconds (mN*s)
    std::int32_t      magnitude_q16;  // Kind-specific quantized scalar (damage hp_q16, volume_mL, etc.)
    std::uint64_t     local_ordinal;  // Monotonic per-substep disambiguator assigned pre-sort
};
```

- **Canonical Sort Key & Determinism Policy:** Before any mutation to `E`, `Dcal`, `Hcal`, or `Theta`, pending commits sort lexicographically by `(tick ASC, phase ASC, kind ASC, min(a, b) ASC, max(a, b) ASC, contact.macro_xyz ASC, contact.local_mm_xyz ASC, local_ordinal ASC)`. Determinism builds enable Jolt's cross-platform deterministic configuration where available and `MUST` never depend on broad-phase callback iteration order.
- **Volume Conservation Discretization Bounds (Voronoi Shards, Semantic Commit, `Dcal` Talus Dome & `128 mm` Voxel Lattice):**
  1. **Voronoi shard sum (`Manifold`):** $\left|\sum V_{\text{shard}} - V_{\text{src}}\right| \le 1\text{ mm}^3$ per shard ($\le 24\text{ mm}^3$ for $\le 24$ shards), accounting solely for per-shard integer-`mm^3` volume truncation of watertight clipped meshes.
  2. **`DebrisTalusBake` semantic commit (`magnitude_q16`):** $\le 1{,}000\text{ mm}^3$ (`1 mL`) quantization between settled shard volume and the committed talus volume, because `PhysicsSemanticCommit::magnitude_q16` stores baked volume in integer millilitres.
  3. **Authoritative `Dcal` `DepositTalus` hemisphere radius (`radius_mm`):** $\left|V_{\text{dome}}(R) - V_{\text{src}}\right| / V_{\text{src}} \le 0.5\%$ for valid collapse domes $R \ge 300\text{ mm}$ ($V_{\text{src}} \ge 5.65 \times 10^7\text{ mm}^3$), because `SdfEditDelta::radius_mm` is quantized to the nearest integer millimetre ($|\Delta R| \le 0.5\text{ mm} \implies |\Delta V|/V \le 3|\Delta R|/R = 1.5/R \le 0.005$).
  4. **`128 mm` `SparseChunkVolume` voxelized deposit:** The height of a heap is fitted until its voxels hold the volume to `1%`, or the remainder is booked. Before the fitting, the error of the dome alone is $\left|V_{\text{vox}} - V_{\text{src}}\right| / V_{\text{src}} \le \frac{5h}{4R} = \frac{3h}{4R} + \frac{h}{2R}$ (exact integer check $\left|V_{\text{vox}} - V_{\text{src}}\right| \cdot 4R \le V_{\text{src}} \cdot 5h$) for center-sampled $h = 128\text{ mm}$ cubic voxels ($128^3\text{ mm}^3$ each) above a flat floor at $R \ge 1{,}000\text{ mm}$ ($16.00\%$ at $1{,}000\text{ mm}$, $13.33\%$ at $1{,}200\text{ mm}$, $8.00\%$ at $2{,}000\text{ mm}$, $5.33\%$ at $3{,}000\text{ mm}$). Derivation ($V_{\text{src}} = \frac{2}{3}\pi R^3$, $h/R \le 0.128$):
     - *(a) Exact vertical-slice quadrature ($A(y) = \pi(R^2 - (y-y_0)^2)$, $A''' \equiv 0$):* Let the lowest sampled voxel plane strictly above $y_0$ be $y_1 = y_0 + \alpha h$ ($\alpha \in (0, 1]$, $t = \alpha - \tfrac{1}{2} \in (-\tfrac{1}{2}, \tfrac{1}{2}]$) and the highest inside the dome be $y_N = y_0 + R - \beta h$ ($\beta \in [0, 1)$, $s = \tfrac{1}{2} - \beta \in (-\tfrac{1}{2}, \tfrac{1}{2}]$). The exact midpoint-rule identity is $h\sum_{k=1}^{N}\pi(R^2 - (y_k - y_0)^2) - \frac{2}{3}\pi R^3 = -\pi R^2 h\,t + \pi R h^2\!\left(\frac{1}{12} - s^2\right) + \pi h^3\!\left(\frac{t^3 - s^3}{3} + \frac{s - t}{12}\right)$. Dividing by $V_{\text{src}}$: the basal-shift term $-\frac{3h}{2R}t$ is bounded by $\frac{3h}{4R}$ ($|t| \le \tfrac{1}{2}$), and since $|\frac{1}{12}-s^2| \le \tfrac{1}{6}$ and $|\frac{t^3-s^3}{3}+\frac{s-t}{12}| \le \tfrac{1}{12}$, the apex curvature and truncation remainder is bounded by $\frac{h^2}{4R^2} + \frac{h^3}{8R^3} \le 0.0341\,\frac{h}{R}$ for $R \ge 1{,}000\text{ mm}$.
     - *(b) Integer-mm `radius_mm` rounding and `isqrt128` floor expansion:* $|\Delta R_{\text{round}}| \le 0.5\text{ mm}$ plus `isqrt128(sq) <= R` ($\iff \sqrt{\text{sq}} < R + 1\text{ mm}$, outward shift $\le 1.0\text{ mm}$) shift the effective radius by at most $1.5\text{ mm}$, contributing at most $\frac{3 \times 1.5\text{ mm}}{R} = \frac{4.5}{128}\,\frac{h}{R} \approx 0.0352\,\frac{h}{R}$.
     - *(c) Curved-cap 2D-slice lattice discrepancy (3D Gauss sphere scaling):* Summing horizontal $128\text{ mm}$ disc lattice discrepancies $\sum_{k=1}^N (h^2 M_2(r_k) - \pi r_k^2)\,h$ over the hemispherical cap scales as $O((R/h)^{3/2})$ in volume, i.e., $O((h/R)^{3/2})$ relative to $V_{\text{src}}$. Exhaustive verification over $R \in [1{,}000, 3{,}000]\text{ mm}$, all $128$ floor heights, and horizontal sub-voxel phases satisfies $|\Delta V_{\text{lat}}|/V_{\text{src}} \le 1.1\,(h/R)^{3/2} \le 1.1\sqrt{0.128}\,\frac{h}{R} \approx 0.3935\,\frac{h}{R}$ (peak observed total error $-12.40\%$ at $R = 1{,}030\text{ mm}$ voxel-centered vs. the $15.53\%$ bound).
     - *(d) Combined non-basal bound:* $(0.0341 + 0.0352 + 0.3935)\,\frac{h}{R} = 0.4628\,\frac{h}{R} < 0.5000\,\frac{h}{R} = \frac{h}{2R}$, yielding $\left|V_{\text{vox}} - V_{\text{src}}\right| / V_{\text{src}} \le \frac{3h}{4R} + \frac{h}{2R} = \frac{5h}{4R}$.
- **Quantization & Hysteresis Thresholds:** `ImpactDamage` engages only when `impulse_mNs >= 18,000` (with a `2,000 mNs` hysteresis band preventing boundary chatter); `DebrisTalusBake` commits settled Voronoi fracture shards into `Dcal` (`D < 0` talus deposit) only after peak shard kinetic energy remains `< 50 mJ` for `60,000` consecutive ticks (`0.5 s`). Visual particle sprays never generate `PhysicsSemanticCommit`s.

---

# Part 10 — Constructed Grammars, Bidirectional Locks, Non-Softlock Dungeons, Historical Mines & Hydraulic Cities

## 10.1 Attributed Architectural Grammars & Bounded Bidirectional Constraint Solver

1. **Attributed Graph Grammars (`ALG-CONSTRUCT-GRAPH-GRAMMAR-v3`):** Constructed complexes expand from functional/cultural root programs (`MiningColony`, `SubterraneanHold`, `SunkenSanctuary`, `WardenFortress`, `BurialCatacomb`, `AqueductLock`) with hard structural, hydraulic, ventilation, slope, and technology preconditions; generic 2D mazes are prohibited except for subfeatures explicitly tagged `DeliberateMaze`.
2. **Deterministic Bidirectional `ConstraintCoordinator` (`U-BOUNDED` & Authored Motifs):**
   - Operates over a finite working hypergraph $G = (V, E)$ with hard predicates $H_i(x)$, `Hard`/`Soft` locks $L_k$, spatial reservations $A$, and quantized lexicographic soft objectives $\mathbf{S}(x)$ (hard predicates are **never** relaxed into soft penalties).
   - Executes a deterministic worklist sorted by `(priority_class, stable_constraint_id)` and `(channel_id, target_id, algorithm_id, edge_id)` within explicit `SolveBudget { max_evaluations, max_sweeps, max_candidates }`, tracking per-sweep state BLAKE3 digests to return `Converged`, `Unsatisfiable`, `CycleDetected`, `BudgetExceeded`, or `StaleSnapshot`—committing accepted `EffectProposal`s through the Part 4 barrier.
   - **Transformable Motifs:** Authored `MotifDefinition` atoms store parametric CSG/socket recipes transformable by historical layers (`Pristine`, `Aged`, `Collapsed`, `Burned`, `Flooded`, `Frozen`, `Looted`, `Reoccupied`, `Fortified`, `Overgrown`, `AcidCorroded`).

### 10.1.1 Authored Motif Schema (`MotifDefinition` & Historical Transformations)

An authored `MotifDefinition` binds structural preconditions, typed traversal sockets, parametric `Manifold`/CSG recipes, and historical transformation rules into an atomic procedural unit:

```cpp
enum class MotifTransformBit : std::uint32_t {
    Pristine          = 0u,
    Aged              = 1u << 0,
    Collapsed         = 1u << 1,
    Burned            = 1u << 2,
    Flooded           = 1u << 3,
    Frozen            = 1u << 4,
    Looted            = 1u << 5,
    Reoccupied        = 1u << 6,
    Fortified         = 1u << 7,
    Overgrown         = 1u << 8,
    AcidCorroded      = 1u << 9,
    ExcavatedThrough  = 1u << 10,
    PartiallyBuried   = 1u << 11,
    ConvertedToNewUse = 1u << 12,
    Contaminated      = 1u << 13,
};

struct SemanticSocket {
    std::uint32_t socket_id;
    Vec3Mm        local_pos_mm;        // Socket origin relative to motif local frame
    std::int16_t  outward_dir_oct[2];  // Pinned octahedral quantized outward normal
    std::int32_t  width_mm;            // Clear opening width (Walk >= 900 mm, Crawl >= 680 mm)
    std::int32_t  height_mm;           // Clear opening height (Walk >= 1,800 mm)
    std::uint8_t  capability_mask;     // TraversalCapabilityMask bits permitted across socket
    bool          mandatory;           // True if socket must connect to parent route graph
};

struct MotifPreconditions {
    std::uint8_t  depth_regime_mask;   // Allowed crustal depth regimes (bits 0..5)
    std::uint32_t rock_unit_mask;      // Allowed host RockUnit bitmask (units 1..12)
    std::int32_t  max_slope_q16;       // Maximum local substrate slope tan(theta) in Q16.16
    std::uint8_t  water_state_mask;    // {Dry=1, Damp=2, Flooded=4, Siphon=8, CryoIce=16}
    std::int32_t  min_gsi;             // Minimum host rock GSI [15..90]
    std::uint8_t  min_tech_tier;       // Minimum cultural/engineering epoch tier
};

struct MotifDefinition {
    std::uint32_t              id;                     // Stable MotifId
    std::uint32_t              version;                // Monotonic schema version
    std::vector<std::string>   tags;                   // Canonical sorted UTF-8 semantic tags
    std::uint32_t              max_global_count;       // 0 = repeatable; 1 = world-unique via ReservationId
    std::uint32_t              selection_weight_u32;   // Integer roulette weight for weighted choice
    AabbMm                     reservation_bounds;     // Local axis-aligned footprint in mm
    MotifPreconditions         preconditions;
    std::vector<SemanticSocket> sockets;
    std::uint32_t              semantic_graph_id;      // Sub-grammar production root id
    std::uint32_t              geometry_recipe_id;     // Parametric CSG/mesh synthesis recipe
    std::uint32_t              allowed_transform_mask; // Bitmask of MotifTransformBit values
    std::uint32_t              loot_policy_id;
    std::uint32_t              min_history_era;
    std::uint32_t              ecology_compat_mask;
};
```

- **Semantic Transformation Law:** Applying any historical event (`Fire`, `RoofCollapse`, `Flood`, `Freeze`, `Abandonment`, `SettlementGrowth`) applies the corresponding `MotifTransformBit` mask onto an already committed motif instance (`R3`/`Dcal`)—replacing damaged segments, deposing soot/talus/corrosion, or blocking secondary sockets while preserving unique `MotifId` identity and provenance. Unique motifs (`max_global_count == 1`) reserve globally via `(WorldId, ReservationId)` before local chunk realization.

### 10.1.2 Sizes and Numbers of Built Places

Built places are laid out at Region and District scale (§6.1.2, §7.4 item 3). The reference extents, for each Region of `4.194 km`:

| Place | Extent | Number |
|---|---|---|
| Dungeon (§10.2) | `60..200 m` across, `3..8` storeys | `2..5` |
| Mine (§10.3 item 1) | `200..800 m` along the ore, levels every `15..30 m` | `3..8` |
| Settlement (§10.3 item 2) | `300..1,000 m` across | `1..2` |

A place `MUST` have a reason that the world gives: an ore body, a river, a road, a natural cave, an event of `Theta`. It `MUST NOT` be cut down to fit a chunk. Each can be reached from the natural network. Where two places meet, or a place and a cave, item 1 of §6.2 decides what becomes of it.

## 10.2 Multi-Story Non-Softlockable Dungeons (`ALG-DUNGEON-GRAMMAR-v3`)

- Partitions 3D `AabbMm` envelopes into multi-elevation chambers (`EntryVestibule`, `PillaredNave`, `SpiralStepwellShaft`, `ChasmBridge`, `HydraulicSluiceChamber`, `CatacombCrypt`, `SanctumAltar`, and `SecretHollowVault` concealed behind a $0.85\text{ m}$ stone wall detectable via survey-hammer acoustic drumminess).
- **Mathematically Proven Zero-Softlock Puzzle Graph:** Builds the dominator tree from `entry` to `sanctum`. Every locked portcullis, flooded siphon lock, or drawbridge on cut edge $(u \to v)$ is controlled by a **non-consumable persistent `KeyRing` emblem, counterweight lever, or hydraulic capstan sluice wheel** placed inside `visited_without_edge(entry, u->v)`. Full state-space BFS (`verify_no_softlock_states`) `MUST` prove `sanctum` and `exit` remain reachable from **every** reachable `(room, gate_mask, water_level_state)` tuple.
- **Fair Physical Traps:** All artificial traps have historical builder provenance, age/maintenance decay, and unmistakable physical telegraphing ($35\text{ mm}$ raised bronze-rimmed pressure plates, wall dart embrasures, tensioned tripwires, scorch/ochre floor wear; crouch-safe or wedgeable with `good.climb_piton`).

### 10.2.1 3D BSP Dungeon Size, Wall-Gap & Softlock Verification Parameters

- **Minimum Chamber Extents & Masonry Gaps:** `kMinRoomXMm = 6,000`, `kMinRoomYMm = 4,200`, `kMinRoomZMm = 6,000`; inter-room half-gaps `kWallHalfXZMm = 400` (`800 mm` walls) and `kSlabHalfYMm = 300` (`600 mm` floor/ceiling slabs).
- **BSP Split & Room Count:** Splits an axis iff `sx >= 12,800` (X), `sz >= 12,800` (Z), or `sy >= 9,000` (Y), sampling split ratio `frac_q16 in [26,214..39,321]` (`0.40..0.60`), clamped to `[min_cut, extent - min_cut]`, up to `depth = 5` and `<= 28` BSP leaves (`8–32` rooms including concealed vault behind `850 mm` wall).
- **Face-Adjacency & Non-Softlock State Space:** Horizontal portal adjacency requires `gap_xz <= 900 mm`, `oy >= 2,200 mm`, lateral overlap `>= 1,600 mm`; vertical stair/shaft adjacency requires `gap_y <= 700 mm`, `ox >= 2,000 mm`, `oz >= 2,000 mm`. Cooper-Harvey-Kennedy dominator tree + `verify_no_softlock_states` BFS checks `n * 16 * 2` states (`<= 4` gate bits, reversible `dr in {0, 1}` sluice state) to prove `entry` and `sanctum` remain reachable from every reachable state.
- **Sections:** The numbers above hold for one section of a dungeon. A dungeon that is larger (§10.1.2) `MUST` have several, joined by stairs, shafts and passages, and the proof `MUST` cover the dungeon as a whole, with the gates and the water of all its sections.

### 10.2.2 Portcullises in a Passage between Chunks

- **One state per gate:** A portcullis is open or shut. The state belongs to the gate, not to what moves it: its levers, the levers of the lock plan and the emblem of its `KeyRing` all read and change the same state, and one use `MUST` change it. The save holds one entry per gate, open or shut. Saves of earlier releases hold one per lever and emblem; there the gate is open if any of them says so.
- **A lever on each side:** A shut portcullis closes its passage over the whole height and width. On each side a lever `MUST` stand in the open, on the evaluated floor, where a player who has come to the gate can reach it: nobody is ever locked in or out. The prompt says what a use will do (`(Open Gate)` or `(Close Gate)`).
- **Movement:** A portcullis rises and falls in `1.5 s`. Its collider is the shut box with a raised lower edge, at a height in whole millimetres that changes once per step. It counts as shut for creatures, routes and sound until it is fully open. While a body (the player, a creature, a cart or a loose object) stands under a falling gate, the gate stops, and it goes on when the place is free; it never catches or harms anyone. A gate out of the rooms around the player is at once where it was going. When a save is loaded, each gate is where its entry says, except that a shut gate hangs above a player or creature standing in it, and falls when they have gone.

## 10.3 Historical Mines, Hydraulic Works & Multi-District Subterranean Cities

1. **Historical Mine Optimization (`ALG-MINE-HISTORICAL-OPT-v3`):**
   - Historical miners operate on imperfect `OreEstimate` fields refined by prospecting drifts, excavating 3D blocks where $J(b_k) = V_{\text{mineral}} - C_{\text{dig}}(\text{Mohs}) - C_{\text{hoist}}(\text{dist}, \Delta y) - C_{\text{shoring}}(\text{GSI}) - C_{\text{drainage}}(Q_{\text{water}}, \text{AMD}) > 0$.
   - Generates **Vertical Hoist Shafts** with operable counterweight `HoistLift` cages, graded haulage galleries with **Iron Minecart Rails** (`MinecartEntity` momentum + mechanical brakes), **Gravity Drainage Soughs**, **Wooden Ventilation Brattices** sweeping `CH4` away from coal faces, and **Oak Timber Shoring**. Unpumpable aquifer breaches, firedamp explosions, or vein exhaustion transition workings to `abandoned = true` with authentic industrial archaeology.
2. **Hydraulic Engineering & Multi-Chunk Terraced Cities (`ALG-SETTLEMENT-GROWTH-v3`):**
   - Settlements grow across historical epochs along $G_{\text{walk}}$ and underground rivers inside District/Region envelopes (`ResidentialTerraces`, `CommonsHall`, `HydraulicForge`, `MushroomFarms`, `CisternWaterworks`, `MarketQuay`, `WatchBastion`, `LiftHeadframe`), linked by **Parabolic Arched Stone Bridges**, **Operable Capstan Sluice Gates**, **Pressurized Siphon Aqueducts**, and **Undershot Cavern Waterwheels** driving forge trip-hammers, ore stamp mills, and ventilation bellows.
3. **Drawn Is Solid:** Whatever stands in a dungeon, a mine or a settlement has one shape for the eye and for the body. What is drawn of it stops a body, and nothing stops a body where nothing is drawn; only what a foot passes over, as rails and gutters do, needs no body. Nothing is built on a shaft, on a stair or in the mouth of a passage, and what stands on the floor stands on the floor that was cut.

---

# Part 11 — Genesis & `HistoricalFrontier` Civilizations, 12-Species Troglomorphic Biosphere, Gram-Balanced Economy & Epistemic AI

## 11.1 Finite Genesis Envelope & Lazy `HistoricalFrontier` Civilizations (`Theta`, `Sigma`)

1. **Fast Playable Genesis & Retrospective `FrontierContract`s (`ALG-HISTORY-GENESIS-v3`, `ALG-HISTORY-RETROSPECTIVE-v3`):**
   - New-world creation simulates $100\text{–}500\text{ years}$ of 9-phase causal history (`Geology/Voids` $\to$ `Ecology` $\to$ `Migration` $\to$ `Settlements` $\to$ `Trade/Politics` $\to$ `Wars/Construction` $\to$ `Disasters/Depletion` $\to$ `Abandonment/Succession` $\to$ `Present Stabilization`) inside a finite **Historical Genesis Envelope** around the starting province so `T_playable` stays fast ($\le 8\text{ s}$ Quick, $\le 25\text{ s}$ Standard on `A2` NVMe).
   - Cross-boundary empires, trade routes, rivers, wars, and rumors crossing into ungenerated regions commit compact immutable `FrontierContract`s. When an explorer or scout approaches the `HistoricalFrontier`, retrospective genesis synthesizes local past events constrained to project back to the exact committed `FrontierContract` without ever rewriting exposed history.
   - Old low-importance events compact via `ALG-HISTORY-COMPACT-v3` into immutable **`124-byte`-base `EventStub`** summary anchors persisted in `.islwe` V3 under `record_type = 7` / `segment_type = 12` (§16.1.3) while preserving 100% of live `Dcal`, `ProvenanceRecord`, and named-actor causal chains.
2. **Civilizations, Phonotactic Languages & Competing Historiography:**
   - Ships at least 3 distinct subterranean cultures (`culture.delver`, `culture.deepfolk`, `culture.wardens`), each with its own phonotactic WFST/morpheme language (`ALG-CULTURE-NAME-GRAMMAR-v3` with historical sound shifts, endonyms/exonyms), architectural style, musical grammar, diplomacy/territory graph (`ALG-TERRITORY-INFLUENCE-v3`), and `EventInterpretation` rules allowing two factions to remember the same immutable `EventId` as a heroic liberation or a treacherous massacre.
   - **Narrative Director (`ALG-DIRECTOR-OPPORTUNITY-v3`):** Defaults to `PureSimulation` (`ObserveOnly`); higher optional modes (`Simulationist`, `Balanced`, `Dramatic`) may surface or schedule *existing* causally valid opportunities within declared `InterventionAuthority` ceilings—never spawning entities or loot ex nihilo.

## 11.2 Sunlight-Free 12-Species Troglomorphic Biosphere (`Lambda`)

Zero solar photosynthesis exists anywhere in the world. Habitat primary energy $E_{\text{in}}(\Delta t) = E_{\text{sulfide\_iron}} + E_{\text{serpentinization\_H2}} + E_{\text{radiolysis}} + E_{\text{detritus}}$ bounds carrying capacity $K_{s,r}$ and trophic assimilation ($\eta \le 0.15$) in exact integer milligrams (`mg`) via positivity-preserving logistic/food-web flows (`ALG-ECO-POP-BOUNDED-v3`, `ALG-ECO-FOODWEB-FLOW-v3`, `ALG-ECO-SUCCESSION-v3`):

| # | `species_id` | Trophic | Adult Mass (`mg`) | Depth Regimes | Causal Biology & Systemic Gameplay Coupling |
|---|---|---|---|---|---|
| 1 | `species.chemo_mat` | `0` | `1,000` | `0–4` | Sulfide/iron-oxidizing bacterial biofilm mats on wet rock walls |
| 2 | `species.abyssal_lithotroph` | `0` | `800` | `4–5` | Hyperthermophilic $\text{H}_2$/radiolytic archaeal crusts on deep vents |
| 3 | `species.glow_fungus` | `0` | `25,000` | `0–3` | Cyan/emerald bioluminescent saprotrophic gill-mushrooms (`mat_id = 6`) |
| 4 | `species.mycelial_cord` | `0` | `15,000` | `1–3` | Conductive floor rhizomorph web; footsteps transmit mechanical alerts $20\text{ m}$ through the web! |
| 5 | `species.cave_isopod` | `1` | `1,800` | `0–3` | Depigmented amphibious detritivore grazing rimstone gours & pools |
| 6 | `species.cave_cricket` | `1` | `3,200` | `0–2` | Wall jumper whose ambient stridulation chorus falls silent when apex predators approach! |
| 7 | `species.blind_cavefish` | `1` | `18,000` | `1–3` | Eyeless lateral-line pressure-sensing fish in subterranean rivers & siphons |
| 8 | `species.vent_tubeworm` | `1` | `140,000` | `3–5` | Crimson-plumed chemosymbiotic worm colonies around hydrothermal fissures |
| 9 | `species.snare_glowworm` | `2` | `4,500` | `0–2` | Ceiling-vault *Arachnocampa* hanging beaded mucilage silk threads lit by starry blue-green lures |
| 10 | `species.cave_salamander` | `2` | `42,000` | `0–3` | Eyeless electroreceptive olm ambush predator hunting shallow riverbanks |
| 11 | `species.cave_bat` | `2` | `28,000` | `0–1` | Epikarst colonial insectivore navigating via ultrasonic echolocation click trains |
| 12 | `species.echo_stalker` | `2` | `950,000` | `2–4` | Blind chitinous apex predator; hunts strictly by 3D portal acoustics & wind-advected scent, and lures prey by mimicking Minnaert water drips or Klatt human voice formants! |

## 11.3 Strictly Gram-Conserved 18-Good / 12-Recipe Economy (`Xi`) & Provenance

Every good in `Xi` carries an exact integer `unit_mass_g`, and every production recipe `MUST` conserve **100% of input mass to the exact gram** across output goods plus `FluxReceipt`-coupled `Hcal` water-vapor (`1 mL H2O == 1 g`) and furnace $\text{CO}_2$ exhaust (`44 g == 1,000,000 µmol CO2`, rounded with exact remainder accounting):

### Embedded Catalog of All 18 Canonical Reference Goods (`GoodId 0..17`)

| ID | `good_id` | Base Credits | `unit_mass_g` | Physical Role |
|---|---|---|---|---|
| `0` | `good.water` | `4` | `1000` | Potable cavern water (`1,000 mL`) |
| `1` | `good.organic_substrate` | `6` | `500` | Composted detritus & mycelial substrate brick |
| `2` | `good.rations` | `12` | `500` | Preserved subterranean fungal & protein ration |
| `3` | `good.timber` | `14` | `4000` | Seasoned shoring / structural beam |
| `4` | `good.wood_scrap` | `2` | `500` | Wood shavings, kindling & compostable trim |
| `5` | `good.coal_lump` | `16` | `2000` | Anthracite coal fuel |
| `6` | `good.ore_lump` | `20` | `3000` | Raw metalliferous sulfide/oxide cobble |
| `7` | `good.slag` | `2` | `500` | Vitrified furnace slag & crushed mineral aggregate |
| `8` | `good.iron_ingot` | `52` | `2000` | Smelted wrought/pig iron bar |
| `9` | `good.steel_ingot` | `90` | `2000` | High-carbon crucible steel bar |
| `10` | `good.lamp_oil` | `24` | `500` | Pressed fungal-lipid lamp oil flask |
| `11` | `good.tools` | `80` | `2500` | Forged pickaxe, survey hammer & drill kit |
| `12` | `good.broken_tool` | `15` | `2500` | Fractured/worn tool awaiting forge salvage |
| `13` | `good.climb_piton` | `35` | `500` | Forged steel rock piton + anchor ring |
| `14` | `good.rope_coil` | `38` | `1000` | Braided high-tensile mycelial climbing/guideline rope (`100 m`) |
| `15` | `good.sulfur_salt` | `28` | `500` | Crystalline sulfur & alum chemical salt |
| `16` | `good.medicine` | `65` | `250` | Antiseptic fungal-sulfur poultice |
| `17` | `good.crystal_shard` | `95` | `500` | Piezoelectric/optical quartz or amethyst prism |

### Embedded Catalog of All 12 Exact Gram-Balanced Production Recipes (`120 kHz` `WorldDuration`)

| # | `recipe_id` | Exact Inputs (`sum_in_g`) | Exact Outputs + Conserved `Hcal` Exhaust (`sum_out_g`) | Duration (`120 kHz` ticks) |
|---|---|---|---|---|
| 1 | `recipe.cultivate_rations` | `1 water (1000g) + 2 organic_substrate (1000g)` = **`2000g`** | `3 rations (1500g)` + **`500g` `Hcal` transpired $\text{H}_2\text{O}$ (`500 mL`)** = **`2000g`** | `4,800,000` (`40 s`) |
| 2 | `recipe.compost_substrate` | `2 wood_scrap (1000g) + 1 water (1000g)` = **`2000g`** | `4 organic_substrate (2000g)` = **`2000g`** | `2,400,000` (`20 s`) |
| 3 | `recipe.smelt_iron` | `2 ore_lump (6000g) + 1 coal_lump (2000g)` = **`8000g`** | `2 iron_ingot (4000g) + 6 slag (3000g)` + **`1000g` `Hcal` $\text{CO}_2$** = **`8000g`** | `3,600,000` (`30 s`) |
| 4 | `recipe.smelt_iron_charcoal` | `2 ore_lump (6000g) + 1 timber (4000g)` = **`10000g`** | `1 iron_ingot (2000g) + 12 slag (6000g)` + **`1000g` $\text{H}_2\text{O}$ + `1000g` $\text{CO}_2$** = **`10000g`** | `4,200,000` (`35 s`) |
| 5 | `recipe.refine_steel` | `1 iron_ingot (2000g) + 1 coal_lump (2000g)` = **`4000g`** | `1 steel_ingot (2000g) + 2 slag (1000g)` + **`1000g` `Hcal` $\text{CO}_2$** = **`4000g`** | `4,200,000` (`35 s`) |
| 6 | `recipe.forge_tools` | `1 iron_ingot (2000g) + 1 timber (4000g)` = **`6000g`** | `2 tools (5000g) + 2 wood_scrap (1000g)` = **`6000g`** | `3,000,000` (`25 s`) |
| 7 | `recipe.forge_pitons` | `1 steel_ingot (2000g)` = **`2000g`** | `4 climb_piton (2000g)` = **`2000g`** | `2,160,000` (`18 s`) |
| 8 | `recipe.braid_rope` | `3 organic_substrate (1500g)` = **`1500g`** | `1 rope_coil (1000g) + 1 wood_scrap (500g)` = **`1500g`** | `1,920,000` (`16 s`) |
| 9 | `recipe.press_lamp_oil` | `2 rations (1000g)` = **`1000g`** | `1 lamp_oil (500g) + 1 organic_substrate (500g)` = **`1000g`** | `2,400,000` (`20 s`) |
| 10 | `recipe.extract_sulfur` | `1 ore_lump (3000g)` = **`3000g`** | `2 sulfur_salt (1000g) + 4 slag (2000g)` = **`3000g`** | `2,880,000` (`24 s`) |
| 11 | `recipe.brew_medicine` | `1 rations (500g) + 1 sulfur_salt (500g) + 1 crystal_shard (500g)` = **`1500g`** | `4 medicine (1000g) + 1 slag (500g)` = **`1500g`** | `3,840,000` (`32 s`) |
| 12 | `recipe.salvage_broken_tool` | `1 broken_tool (2500g)` = **`2500g`** | `1 iron_ingot (2000g) + 1 wood_scrap (500g)` = **`2500g`** | `1,440,000` (`12 s`) |

- **Furnace $\text{CO}_2$ Exhaust Note (Recipes 3–5):** In `recipe.smelt_iron`, `recipe.smelt_iron_charcoal`, and `recipe.refine_steel`, the `1000g` `Hcal` $\text{CO}_2$ exhaust entry is a gram-balanced accounting exhaust sink enforcing `sum_in_g == sum_out_g` (`FluxReceipt` `GasMicromoles` transfer); it is not an atom-balanced stoichiometric $\text{C} + \text{O}_2 \to \text{CO}_2$ reaction equation.
- Market prices update via bounded damped scarcity (`ALG-MARKET-DAMPED-SCARCITY-v3`); inter-hold trade dispatches physical `CaravanCohort`s and `MinecartEntity` shipments over $\Gamma_N$ (`ALG-ECON-TRADE-ROUTE-v3`).
- Unique historical artifacts maintain unbroken `ProvenanceRecord` custody chains (`SingleDisposition` invariant across `R0 <-> R4`) separating physical custody from disputed faction ownership claims.

## 11.4 Tri-Modal Sensory AI, Epistemic Cartography, Rescue Charters & `R0`–`R4` Realization

1. **Tri-Modal Subterranean Perception (`ALG-PERCEPTION-VISION-v3`, `ALG-PERCEPTION-HEARING-v3`, `ALG-PERCEPTION-CHEMICAL-v3`):**
   - **Photonic Vision:** Scales strictly with local authoritative surface illuminance $E_{\text{lux}}$ and line-of-sight; extinguishing one's lamp in an unlit cave drops visual detection by sighted agents to $0.0\text{ m}$ (while blind `Echo Stalker` and `Cave Salamander` predators hunt unimpaired).
     - **Light:** The light on a target is `5,500 mlx` from a lamp it carries itself, plus $I/d^2$ of the four strongest other sources that have a clear line to it, among the twelve strongest (the last `0.6 m` before a source are its housing and block nothing): `150 cd` a flare, `15 cd` a lamp of the room, `10 cd` a companion, a hoist or a hanging lantern, `0.3 cd` a glowing plant.
     - **Reach:** $\min(40\text{ m}, \lfloor\sqrt{E}\rfloor \cdot 120\text{ mm})$ with $E$ in `mlx`. The observer looks at the target's head and at its middle.
     - **Line of sight:** It ends at rock, masonry, shut gates, props and bodies, and `MUST NOT` pass a wall of `2 mm` or more, wherever it begins. One line asks for the distance to the rock at most `160` times; if it needs more, because it runs close along a wall, it counts as blocked.
     - **Lamp speed & flare dazzle:** A chasing sighted predator moves at `2.6 m/s` only in a step in which it sees the player with a lit lamp, and at `4.4 m/s` otherwise; the blind echo stalker stays at `4.2 m/s`. A magnesium flare within `6.5 m` dazzles a sighted predator only when the line from the predator's eyes to the flare is clear.
   - **3D Portal Hearing:** Propagates source band power across `Psi` portals (attenuated by bends, doors, and rock walls; alerted by `mycelial_cord` floor vibrations).
     - **Loudness:** A source has a level in each of four bands (`125`, `500`, `2,000`, `8,000 Hz`). After a way of `m` whole metres each has lost $6 \lfloor\log_2 m\rfloor$ dB, `4.5 dB` per bend and `18 dB` per closed door, and what lies above the cut-off of the low-pass of §15.2 `12 dB` per octave more. The loudest band decides.
     - **Ways:** The straight line, if no rock is in it. Otherwise from chunk to chunk over points in the open air: the mouths of the passages, the middle of the chamber, the feet of the shafts and the bends of the passages, at most `12` per chunk. Two points are joined only by a clear line, and each point on a way is a bend. Every line that crosses a shut portcullis, also the first and the last one, passes a closed door; for sound it closes its passage over the whole height and width. A wall of rock up to `2 m` thick lets the band of `125 Hz` through with a loss of `12 dB` and the band of `500 Hz` with `30 dB` for each metre; higher bands and thicker rock let nothing through. The game searches the `27` chunks around the player; it measures one chunk per step, and again after an edit.
     - **Threshold:** `14 dB` for blind creatures, `22 dB` for others. In the listener's chunk running water drowns what is below `24 dB`, and wind of `v m/s` what is below $6 \lfloor\log_2 4v\rfloor$ dB.
     - **Web of cords:** A step on `mycelial_cord` is felt up to `20 m` along the same ways by creatures that walk over ground with such a web, whatever the noise. Animals attend in every fourth step to the loudest sound, and to a step on the web, of the last four; predators attend in every step.
     - **What is learned:** On the straight line, where the source is. Round a bend, only the last point the sound came from. A blind echo stalker mimics speech within `24 m` only when an open-air sound way reaches the player (never through solid rock).
   - **Wind-Advected Olfaction:** Transports chemical scent plumes downwind along `Hcal` barometric/chimney airflow vectors.
     - **Scent grid:** Values from `0` to `65,536`, on the grid of §9.1 (`16 × 3 × 16` for each open space) in the cube around the player, one for each open space elsewhere. So a smell leads along a wall and round a corner. The player leaves `50,000` in its cell once a second, but not under water. A cell takes over from the air that comes in the share of the difference that the wind carries through its own length in the step; so it never smells stronger than its source, and nothing travels against the wind. A space that has one value is one cell as long as its chunk. Scent fades with a time constant of `120 s`.
     - **Who smells:** Each species has a threshold of its own; one that cannot smell has none. The blind echo stalker notices from `16,384` on, once a second while it neither hears nor feels prey. It walks towards the neighbouring cell from which the air brings the strongest scent, at most `32.768 m` from where it lives.
   - **Evidence:** Each step makes its `ObservationEvidence` anew, in the order of the contract. A creature acts on where it perceived the player, not on where the player is. Only once it has noticed the player and is near does it feel where the player is: a predator within `2.45 m` on a clear line, a companion within `1.55 m`. What it then believes is kept in $\Kappa_a$ as one record per creature, with chunk, sense and confidence, until the chunk or the sense changes.
2. **Epistemic Parchment Maps & Overdue Guild Rescue Expeditions (`Kappa`, `Sigma`):**
   - NPC `item.parchment_map` scrolls serialize the author's actual $\Kappa_a$ beliefs—accurate along surveyed routes, blank in unvisited branches, and potentially outdated where a `RoofCollapse` or `AquiferFlood` occurred after the survey date!
   - Guild shifts record `expected_return_tick` in the hold's ledger; if a party fails to return past `grace_ticks`, the hold commissions a physical **Rescue Expedition** equipped with `miners_safety_lamp`, `climb_piton`, `rope_coil`, and `medicine` along their filed route.
3. **Conserved `R0`–`R4` Realization & Unified Clock Drivers:**
   - `R0` (Latent) $\leftrightarrow$ `R1` (Statistical) $\leftrightarrow$ `R2` (Traveling Cohort) $\leftrightarrow$ `R3` (Semantic Individual) $\leftrightarrow$ `R4` (Active ECS + Jolt + Render/Audio) promote and demote with hysteresis (`ALG-REALIZATION-ASSIGN-v3`) verified by `FluxReceipt` conservation.
     - **Who has a level:** Each creature and each thing of `World::E` has one, and nobody else keeps a copy of it. The level follows from where the player is, so it is neither saved with the world nor part of `world_checkpoint_hash`; a `PlayMoment` (§16.1.3 item 7) holds it, because the bonus depends on it. What a group or a number carries at `R0`..`R2` belongs to `Rcal`, is `Authoritative` (§4.1) and is saved.
     - **Priority:** `131,072` less the distance from the eyes of the player in millimetres, as `Q16.16`, so one whole is worth `65.536 m`. A creature that sees or hears the player, or follows a smell, has `65,536` more.
     - **Levels:** Whoever is in the `3 × 3 × 3` cube around the player asks for `R4`, however far away. Elsewhere `R4` takes `81,920` (at rest: `49.152 m`), `R3` `73,728` (`57.344 m`), `R2` `32,768` (`98.304 m`), `R1` `0` (`131.072 m`); the rest is `R0`. The bonus of `8,192` counts for the present level and for those below it: a creature that has a level keeps it while it is short of it by `8,192` or less, and loses it at `8,193`.
     - **Budgets and ties:** `R4` holds `1,500`, `R3` `4,096`, `R2` `16,384`. First `R4` takes those that ask for it, in the order of the contract with the bonus counted, then `R3` those that are left, then `R2`. `ObjectId`s are compared as numbers; those of things stand below those of creatures.
     - **What each level does:** At `R4` it moves, decides, is heard and is drawn, with full contact, and things move there too. At `R3` it goes on along its route and its daily round without touching anything, is drawn with the shared moving poses of §12.2 and is heard. At `R2` it is part of a group that travels over $\Gamma_N$ at the speed of its slowest member, and arrives. At `R1` and `R0` births, deaths, hunger and trade go on by numbers. What one could see `MUST NOT` stand still because of its level.
     - **Ground:** `R4` needs ground that is ready. Whoever does not get `R4` for want of ground is `R3`, so it does not vanish.
     - **Barrier:** Levels change once in each step of the creatures, before the first of them moves, and when the player is set down in another place. Within `40 m` of the player, no creature appears or goes.
     - **Who is there:** Every creature and thing of the Region has a level. Those of the `5 × 5 × 5` cube, and those that strayed from farther away into it, are held one by one; the others `MAY` be held as groups and numbers.
     - **Books:** For each chunk and species, the herd and the animals one by one have an account each in `BiomassMg`, at `adult_mass_mg` (§11.2) each; an abyssal lurker weighs as an echo stalker. An animal that goes from `R2` to `R3` or back is moved from one to the other, and one that dies leaves its account, with receipts whose ids come from `"ISLWE/REALIZE/PROMOTE"`, the account, the tick and the revision of the books. They take no number from `next_flux_tx_ordinal`: that somebody looks at a place is no event in the world.
   - `Realtime`, `TurnBased`, `RealtimeWithPause`, `Replay`, and `FastForward` clock drivers all advance the single `120 kHz` simulation (`SlowWorld` default under sustained CPU overload—never dropping authoritative ticks).

### 11.4.1 Clock Drivers & Bounded Catch-Up Policy (`ClockSession`)

All clock modes advance the identical `120 kHz` timeline (`fixed_step_ticks = 6,000` [`50 ms`, `20 Hz`] default authoritative step; `2,000` ticks [`60 Hz`] character/Jolt sub-step):
- **`RealTime` / `RealtimeWithPause`:** Accumulates clamped elapsed ticks (`elapsed_ticks >= 0`), capping `accumulator_ticks = min(accumulator_ticks + elapsed_ticks, max_steps_per_call * fixed_step_ticks)` (`max_steps_per_call = 5` default) before stepping up to `max_steps_per_call` fixed steps per frame (`SlowWorld` graceful dilation on overload, zero dropped ticks).
- **`TurnBased`:** Advances `turn_ticks = max(fixed_step_ticks, requested_turn_ticks)` sliced deterministically into `min(rem, fixed_step_ticks)` increments.
- **`Replay`:** Advances `advance_replay_to(target_tick)` applying every recorded command with `at_tick <= Omega.now` in sequence order prior to each `fixed_step_ticks` step.

---

# Part 12 — 6-Mode Subterranean Locomotion, Siphon Diving, Skeletal/IK/Ragdoll Presentation & 4-Tier Recast/3D Navigation

## 12.1 Six-Mode Millimetre Character Controller, Siphon Diving & Thermoregulation (`L4_physics`)

Player and `R4` character locomotion integrates at `60 Hz` (`2,000` ticks) in rebased coordinates backed by exact 64-bit integer millimetres (`Vec3Mm`) within the active `MacroCoord` (floor sweeps initialized to `INT64_MIN / 2`, never `0`):

1. **`Stand` (`1,800 mm` height, `1,720 mm` eye):** `3,200–5,400 mm/s`, `450 mm` step-up, slope/wall sliding (incorporating low-friction `mu = 0.08` sliding inertia on `IceCave` floors), breathing `Zone 1` mid-column air.
2. **`Crouch` (`1,200 mm` height, `1,100 mm` eye):** `1,850 mm/s`, $-12\text{ dB}$ stealth footsteps, pressure-plate safe traversal; uncrouching verifies `1,800 mm` SDF headroom ($D > 0$).
3. **`Crawl` (`680 mm` height, `520 mm` eye):** `950 mm/s` through tight phreatic/karst squeeze tubes; **breathes `Zone 0` Floor Sump gas directly** (exposing crawlers to dense $\text{CO}_2$ chokedamp pockets!).
4. **`Climb` & `Mantle`:** Engages on ladders, anchored `climb_piton` + XPBD `rope_coil` lines, `HoistLift` cages, or rough rock faces (`Mohs >= 3.0 && slope_deg in [65, 92] && stamina > 0`) at `1,400 mm/s`, with smooth `30,000`-tick (`250 ms`) ledge `Mantle` vaulting.
5. **`Swim` (`1,560 mm` height, `1,480 mm` eye):** Engages at `water_depth_mm > 1,150`; Archimedes buoyancy holds eyes $+280\text{ mm}$ above free water surface (`1,200 mm` submergence hysteresis preventing surface chatter) coupled to `FlashFloodGrid` / river quadratic drag.
6. **`SubmergedDive` (`900 mm` height, `500 mm` eye) & Silt-Out Cave-Diving Physics:**
   - Traverses 3D underwater siphons (`G_fluid`) tracking `pulmonary_o2_ticks` (`5,400,000` ticks $= 45\text{ s}$ baseline, replenishing immediately upon surfacing inside a sealed **Boyle's-law siphon air-bell** with $X_{\text{O2}} \ge 14.0\%$).
   - **Silt-Out Turbidity Plume:** Rapid kicking/sprinting within `650 mm` of a mud/sediment/ochre floor injects `silt_turbidity_q16` into `Hcal`, driving underwater Mie/Beer-Lambert extinction so visibility drops below `0.6 m` until advected/settled—making taut physical `rope_coil` guidelines indispensable for returning alive!
7. **Subterranean Thermoregulation (`mK`):** Core `body_temp_mK` (`310,150 mK` $= 37.0^\circ\text{C}$ normothermia; hypothermia shivering/stamina loss $< 308,150\text{ mK}$) and `clothing_wetness_u16` respond dynamically to sub-zero `IceCave` air, `9 °C` (`282,150 mK`) karst sumps, `60 °C+` (`333,150 mK+`) Regime-3/4 geothermal chambers, cave wind chill, and inverse-square radiant heat from braziers, forge hearths, and lanterns.
8. **Throw by a Bite or a Firedamp Explosion (and Sluice Surge Current):** A predator's bite that the player survives `MUST` add a push of `4,800 mm/s`, horizontally away from the predator, to the player's own movement. A `5%–15% CH4` firedamp deflagration within `10 m` on a clear line from the blast to the player that the player survives `MUST` add a horizontal push of $\min(6{,}000,\; 12{,}000 / d)\text{ mm/s}$ (at most `6 m/s`, about `2.6 m` on dry rock, where $d = \max(\text{dist}_m, 0.5)$) away from the blast; solid rock, masonry or a shut gate between the blast and the player blocks both blast damage and the throw. An active sluice flash-flood surge wave acts as a water current inside `step_fps_controller` rather than a friction-braked push, carrying a wading or swimming player with the rising or draining wave until the level settles. Both bite and blast pushes obey the same braking and end rules:
   - Kinetic friction of the ground brakes the push by $\mu g$ ($g = 9{,}810\text{ mm/s}^2$; `mu = 0.70` on dry rock, which stops it after about `1.6 m` and `0.7 s`; `mu = 0.08` on ice, where it carries up to `14.8 m` in `6.2 s`). It is braked alike in the air and in water, so every throw ends.
   - A wall ends the push along the horizontal axis on which it blocks the player; a push `MUST NOT` move the player into or through a wall.
   - `Mantle`, free flight, respawning, being placed elsewhere, and loading a save without a `PlayMoment` (§16.1.3 item 7) end it at once. Such a save keeps the total velocity only, which after loading counts as the player's own movement: on ice the player slides on. With a `PlayMoment` the throw goes on.

## 12.2 Living `R4` Character & Creature Animation (Skeletal Skinning, Terrain IK, Motion Blending & Jolt Ragdoll)

Active `R4` NPCs and multi-legged/winged/swimming troglomorphic creatures `MUST NOT` render as rigid sliding statues:

1. **Articulated Skeletal Hierarchy & Pose LOD:** Humanoid delvers/wardens and all mobile fauna (`cave_bat`, `cave_salamander`, `cave_cricket`, `cave_isopod`, `blind_cavefish`, `echo_stalker`) evaluate dual-quaternion or linear-blend skeletal skinning (`4` bone influences/vertex, `sum(bone_w_u16) == 65535`) with distance/visibility-tiered pose evaluation rates (`60 Hz` near, `20 Hz` mid, shared instanced clip poses far) and accurate previous-frame skinned vertex positions for TAAU/denoiser motion vectors.
2. **Terrain-Conforming Foot/Hand/Limb Inverse Kinematics (`IK`):** Two-bone analytical limb IK + ankle/pelvis alignment places feet, claws, and climbing hands onto uneven karst talus, stairs, ladder rungs, and narrow cave ledges queried against the local `LOD0` collision proxy, adjusting gait stride and posture slope without altering the authoritative `CharacterBody` capsule position.
3. **Locomotion Blending & Jolt Physical Ragdoll Transitions:** State-machine / feature-matched locomotion blends walk, crouch-walk, crawl, ladder/rock climb, swim, flight, tool-work, and telegraphed attack windup/active-arc/recovery windows synced to `120 kHz` authoritative action markers (`ActionMarker`). Knockdown, blast shockwaves, or death transition smoothly into articulated **Jolt** ragdoll constraints (`CosmeticPhysical` presentation around the committed corpse/entity coordinate; animation never teleports an entity through solid rock or authors damage outside `PhysicsSemanticCommit`).

## 12.3 Diegetic Surveying, Echolocation, Non-Cheating Return Beacon & 4-Tier `Recast` + 3D Navigation

- **Diegetic Caving Instruments:**
  - **Survey Hammer (`item.survey_hammer`):** Melee/excavation tool (`1,150 mm` `Dcal` rock carve) + acoustic probe: tapping rock emits a bisected ($\le 1\text{ mm}$) **echolocation impulse** (`Psi`) measuring chasm/shaft depth in pitch darkness and shifting flexural **drumminess** pitch downward when a `SecretHollowVault` or cave lies $< 1.8\text{ m}$ behind solid stone!
  - **Chalk & Mineral Wall Blazes (`Dcal` decals):** Persistent player/NPC directional arrows and hazard glyphs (`GAS`, `SUMP`, `UNSTABLE`).
  - **Spooling Guideline Reel (`good.rope_coil`):** Anchors to pitons/stalagmites and pays out `100 m` of physical XPBD-tethered line with tactile follow-back interaction in zero-visibility silt-outs or darkness.
  - **Gyroscopic/Optical Survey Transit (`item.survey_transit`):** Immune to magnetite skarn compass anomalies; logs exact clinometer/azimuth stations into $\Kappa$.
  - **Explored-Only Checkpoint Breadcrumb & Return Beacon:** Routes A\* **strictly over the player's physically traversed and short-LOS (`<= 6.5 m`) observed epistemic graph** with directed reverse-climbability checks—never cheating across unexplored rock or sheer un-roped drops.
- **Four-Tier 3D Navigation (`L4_navigation` + `Recast`):**
  - **Tier 0–2 (`ALG-NAV-HIER-ASTAR-v3`):** Macro route graph $\to$ Region gateway graph $\to$ District 3D portal graph.
    - **District level:** Nodes are the connected open spaces of a chunk, as the tiles below find them: a chunk with two passages that do not meet has two, solid rock has none. Before a chunk has tiles, they are the spaces that its plan lays out. A node is named by its `ChunkCoord3D` and the number of the space in the chunk, counted by the smallest cell of each. Edges are the real passages of $\Gamma_N$ between them; an edge that is only intended (`Gamma_S`), blocked, or closed by a gate `MUST NOT` be used. A level passage admits `Walk`, `Crawl`, `Fly` and `Fluid`, a shaft `Climb`, `Fly` and `Fluid`; standing water adds `Swim` and `Dive`. A step costs `10`, through a shaft `14`.
    - **Region and macro level:** A district holds `16³` chunks, a region `128³`. The nodes of a district (areas of a region) that are connected for a capability mask form one area, named by its smallest node. A step into an area of a neighbouring cluster costs as much as crossing the cluster: `160` or `224` between districts, `1,280` or `1,792` between regions.
    - **Use of the levels:** To the same or an adjoining district the district level alone finds the cheapest way within `search_radius_chunks`. Farther away the region level first chooses the areas to pass, and between regions that do not adjoin the macro level before it. A way `MUST` be found exactly when one exists within the radius; a far one `MAY` cost more than the cheapest.
    - **Passages of $\Gamma_N$:** When both chunks have joined the world, their passage and the state of its gate `MUST NOT` depend on which of them joined first. For a chunk that has not joined, a creature's search asks the chunk's plan.
    - **Use in the game:** A creature whose goal is out of reach of its local search goes to the passage into the next chunk of its route, not straight at the goal. A local search that ends at its limit leads to the reached place that is nearest to its goal. The return beacon prefers a way without closed gates and cave-ins, and otherwise shows the explored way.
  - **Tier 3 Walkable Multi-Layer Tiles (`ALG-NAV-WALK-RECAST-v3`):** One tile per chunk, from the real ground: the evaluated rock, the player's edits, and every collider that never moves (bridges, stairs, pillars, rubble). Vendored **`Recast`** makes its regions, contours and polygons under frozen `RecastReferenceProfileV3` parameters (handling overlapping multi-elevation cave floors, narrow arched bridges, and spiral stepwells without 2D heightfield collapse). Polygons that lie over each other `MUST` have different layers, keyed by `(ChunkCoord3D, layer_idx)`.
    - **Ground:** The height field is filled in whole numbers: the middle of a cell is rock or not. Slope, steps, ledges, walls and headroom are decided on that field by §12.3.1, before `Recast` sees it. The surface of a floor is known to within `2 mm`. A tile looks `1,024 mm` past its chunk to the sides and below, and `3,072 mm` above.
    - **Ways:** The search over the polygons is the engine's own, in whole millimetres from the corner of a chunk. A millimetre costs `10` on `Walk`, `14` on `Crouch`, `15` in `ShallowWater` and `20` on `Crawl`. Equal costs are decided by the four keys of §12.3.1. A place that lies on polygons of two tiles, within `512 mm` of the nearest, counts as on both. A way `MUST NOT` depend on the order in which tiles joined, nor on where in the world it lies.
    - **Gates:** The ground under a gate is a polygon of its own. It is open to a creature exactly when the gate lets that creature through.
    - **Joining:** A tile is built beside the running world and joins it in a step that is fixed when its build begins: `60` steps later for a new tile, `12` for one that is built again. Where the ground changes, the polygons there `MUST` close in the same step; what a change opens joins with the new tile. A tile that is built again after a change `MUST` equal one that is built anew.
    - **Use in the game:** Creatures that walk follow such a way when the chunks at both of its ends have tiles. Until then, and where the tiles give no way, they use the local search below. The first `4 m` of a way lead around things that are not in the tiles (minecarts, other creatures), over cells of `256 mm`. A creature comes within `300 mm` of things and of rock. One that gets no farther than `300 mm` in `0.6 s` looks for another way. The second time in a row, or the third time in five, it uses the local search for `3 s`, and unless it hunts, it goes to its next goal instead. Where neither finds a way, it does not walk there. Chunks within `2` of the player get tiles, the nearest first, when a creature wants to go there.
    - **Between layers of chunks:** A floor belongs to the tile of the chunk that its first open cell lies in. A step from there to a floor of the chunk above or below (§12.3.1) joins a polygon of the one tile to a polygon of the other, across the common edge of the two cells; cells side by side make one passage. The polygon of a cell is the nearest one of its region, at most `512 mm` away. Ground that `Recast` leaves out because it is small, and that goes on in the other chunk, is kept: each of its cells is a polygon. A flood over the cells and the search over the polygons `MUST` reach the same places in both layers.
    - **Links:** Semantic off-mesh links (`Climb`, `Ladder`, `Rope`, `HoistLift`) join the tiles wherever a feature has a climb, a ladder, a rope or a hoist, and crawl links wherever a squeeze lets a body through. Each creature uses those that its body and its clearance allow. Where several ways are equally good, the route is chosen by `(quantized_semantic_cost, portal_id, route_id)`.
  - **Tier 3 Volumetric Swim/Fly (`ALG-NAV-VOLUME-SPARSE3D-v3`) & Crowd Avoidance (`ALG-CROWD-ORCA-v3`):** Sparse 3D octree A\* (`512 mm` leaf cells) for `blind_cavefish`, `cave_bat`, and submerged siphon divers, plus deterministic stable-ID ORCA local velocity steering.
    - **Octree:** One tree per chunk. A block of at most `4,096 mm` whose middle proves it wholly open (more than `200 mm` from rock) or wholly solid is one node. A search through blocks `MUST` give the same way as one through single leaves.
    - **On the ground (`14` moves):** One step rises `450 mm` at most, a drop is `2,048 mm` deep at most, and a crawler needs `680 mm` of height.
    - **In the volume (`26` neighbours):** A step costs `10`, `14` or `17` along one, two or three axes, and every cell of the box between two cells must be open. `Fly` `MUST NOT` be used under water, `Swim` and `Dive` `MUST NOT` be used above it, and more than `500 mm` under the surface needs `Dive`.
    - **Use in the game:** `blind_cavefish`, `cave_salamander` and `cave_bat` travel between places near their home, straight where the way is clear, otherwise by such routes. They `MUST NOT` enter rock or leave their element; one that is placed without space moves to the nearest place with space, and is left out if there is none within `4 m`. At most one such search runs per step of the world, with at most `512` expansions.

### 12.3.1 Frozen Multi-Layer Navigation Profile (`RecastReferenceProfileV3`)

`ALG-NAV-WALK-RECAST-v3` `MUST` use the following frozen `RecastReferenceProfileV3` constants for the canonical humanoid walking class (non-humanoid creatures derive separately hashed profiles and never silently retune `RecastReferenceProfileV3` when a chamber fails validation):

```cpp
struct RecastReferenceProfileV3 {
    // 1. 3D Chunk-Layered Tile Addressing (aligns with 128 mm SDF bricks & 32,768 mm chunks)
    std::int32_t tile_extent_mm             = 32'768; // 1 chunk = 128 x 128 cells @ cs_mm = 256
    std::int32_t max_layers_per_tile        = 16;     // Overlapping vertically separated floors/bridges
    std::int32_t cs_mm                      = 256;    // Horizontal raster cell size (0.256 m)
    std::int32_t ch_mm                      = 128;    // Vertical raster cell height (0.128 m == SDF brick voxel)
    std::int32_t border_size_cells          = 4;      // 1,024 mm of ground around the chunk

    // 2. Canonical Humanoid Agent Geometry in whole cells (§12.1 Stand / Crouch / Crawl alignment)
    std::int32_t wall_radius_cells          = 2;      // Of floor along a wall that is left out
    std::int32_t ledge_radius_cells         = 1;      // and along a ledge
    std::int32_t stand_height_cells         = 15;     // 1,920 mm
    std::int32_t crouch_height_cells        = 10;     // 1,280 mm
    std::int32_t crawl_height_cells         = 6;      // 768 mm
    std::int32_t max_climb_cells            = 3;      // Between two cells side by side: at most 3 cells,
    std::int32_t max_climb_mm               = 450;    // and at most this between their floors
    std::int32_t slope_rise_per_mille       = 781;    // 38 degrees: |dy|*1000 <= horiz*781
    std::int32_t shallow_water_mm           = 1'150;

    // 3. Recast Regions (watershed) & Polygonization
    std::int32_t min_region_area_cells      = 8;
    std::int32_t merge_region_area_cells    = 20;
    std::int32_t max_edge_len_cells         = 48;     // 12,288 mm max contour edge
    float        max_simplification_error   = 1.3f;   // Cells
    std::int32_t max_verts_per_poly         = 6;
    std::int32_t detail_sample_dist_cells   = 6;
    std::int32_t detail_sample_max_err_cells = 1;

    // 4. Query Budgets & Off-Mesh Links
    std::int32_t max_nodes                  = 2'048;
    std::int32_t max_path_polys             = 256;
    std::int32_t max_straight_path_pts      = 256;
    std::int32_t max_tiles_resident         = 512;
    std::int32_t offmesh_conn_radius_mm     = 400;

    // 5. Sparse 3D Volumetric Navigation (ALG-NAV-VOLUME-SPARSE3D-v3)
    std::int32_t sparse3d_leaf_cell_mm      = 512;    // Matches NavigationRuntime kCellMm
    std::int32_t sparse3d_max_safe_drop_mm  = 2'048;  // 4 cells without Climb/Swim/Fly
    std::int32_t sparse3d_default_expansions = 4'096; // Default A* expansion cap
};
```

- **Rules on the Height Field:**
  1. A floor is an open cell on a cell of rock or of a collider. Its height is the surface of the rock, or the top of the collider in that column.
  2. The slope of a floor follows from the smaller difference in height to its two neighbours along each axis. The flat top of a box or cylinder has none, so stairs are walkable. A floor at most `3` cells above one that is walkable is walkable too.
  3. Two floors side by side are connected when they are within a step and have `6` common open cells. Where a floor has no such neighbour on a side, there is a ledge if a lower floor lies there, and otherwise a wall.
  4. A floor is left out when it lies at a ledge, or when a wall is at one of the `9` floors around it.
  5. A region too small for a contour becomes part of the region beside it with which it shares most of its edge. Two regions side by side get the corners of both along their common edge, so that their polygons share it. More than `16` regions over each other: those above are left out and counted.
- **Navmesh Area Flags (`uint8_t`):** `1:Walk` (`>= 15` open cells), `2:Crouch` (`10..14`), `3:Crawl` (`6..9`), `4:ShallowWater` (`depth <= 1,150 mm`), `5:IceSlip` (`mu = 0.08`), `6:GasHazard` (active `CH4/CO2/H2S` alarm), `7:OffMeshClimb`, `8:OffMeshLadder`, `9:OffMeshRope`, `10:OffMeshHoist`.
- **Canonical Tie-Break Order:** All hierarchical and local path queries canonicalize equal-cost alternatives lexicographically by `(quantized_semantic_cost ASC, portal_id ASC, route_id ASC, local_ordinal ASC)`. For ways over tiles, `portal_id` is the `ChunkCoord3D` that the way enters, `route_id` the layer, and `local_ordinal` the number of the polygon in its tile.

---

# Part 13 — Procedural 3D Asset Synthesis (Sub-mm `Manifold` CSG, 27+ Recipes), 12 Coupled PBR Classes & Sparse Virtual Texturing

## 13.1 Deterministic Non-ML 3D Asset Synthesis Pipeline (`L5_media::geometry` + `Manifold`)

Discrete 3D props, geological formations, flora, creatures, cloth, and damaged variants compile deterministically from `SemanticAssetDescriptor`s into Cluster-DAG meshlets + Jolt collision hulls (`ALG-ASSET-COLLISION-DISPATCH-v3`: primitive fit $\le 2\%$ error $\to$ single deterministic QuickHull $\le 1\%$ error $\to$ $\le 16$-piece recursive concavity decomposition for dynamics; constrained QEM collider for statics) + semantic attachment sockets:

- **Scale-Appropriate CSG & Surface Solvers (Eliminating Coarse-Grid Prop Collapse):**
  - **Discrete Handheld & Manufactured Props (`< 2.0 m` extent, e.g., `item.ceramic_mug`, `item.votive_amulet`, `item.miners_safety_lamp`, `good.climb_piton`):** Construct parts via analytic lathe/extrusion/sweep/superquadric primitives and execute exact closed-solid Boolean unions, hollowings, chamfers, fastener holes, and Voronoi chip/fracture cuts through vendored **`Manifold`** (`MANIFOLD_PAR=OFF`, sub-millimetre geometric precision) or object-local `2 mm–8 mm` Hermite Dual-Contouring grids for organic implicit blends—**never** `256 mm` world terrain cells!
  - **Large World-Scale Hero Structures (`>= 2.0 m`, e.g., `11 m` selenite beams, waterwheels, monumental arches):** Use `Manifold` solid booleans or `32 mm–256 mm` Dual-Feature SDF extraction.
  - **Parameterization, Skinning, Cloth & Growth:** Catmull-Clark (quad) / Loop (triangle) subdivision, 64-iteration Jacobi-preconditioned CG **LSCM conformal UV unwrapping** + deterministic Skyline atlas packing (`4-texel` mip gutter), 32-iteration cotangent-Laplacian **4-bone heat skinning** (`sum(bone_w_u16) == 65535`, inverse-distance fallback on disconnected components), 2D pattern **XPBD cloth draping**, and Bridson **3D Space-Colonization** root/branch skeletons (`r_parent^p = sum r_child^p`) + **3D L-system** organs.
- **Mandatory 27 Canonical Baseline Subject Recipes (`Echo Stalker` included as the 28th rigged apex-predator creature recipe in `L5_media`):**
  1. `item.lantern` (forged-iron cage + emissive core), 2. `item.miners_safety_lamp` (brass vessel + Davy wire-gauze cylinder), 3. `item.ceramic_mug` (`Manifold`-hollowed stoneware + swept handle), 4. `item.survey_hammer` (ash shaft + cross-peen steel pick), 5. `item.survey_transit` (brass clinometer scope + tripod), 6. `item.votive_amulet` (carved octagonal medallion + faceted cabochon), 7. `good.lamp_oil` (stoppered flask), 8. `good.climb_piton` (forged spike + carabiner ring), 9. `item.parchment_map` (vellum scroll + wax seal), 10. `structure.sluice_wheel` (spoked capstan + worm-gear pedestal), 11. `structure.minecart` (riveted ore tub + flanged rail wheels), 12. `material.crystal` (tilted quartz/amethyst cluster), 13. `material.selenite_beam` (giant translucent gypsum twin-blade), 14. `material.basalt` (hexagonal columnar joint prism), 15. `material.sandstone` (ripple-marked cross-bedded slab), 16. `good.ore_lump` (chalcopyrite/galena cobble), 17. `flora.glow_mushroom` (gill-cap cluster + spore fronds), 18. `species.mycelial_cord` (rhizomorph web), 19. `species.cave_bat` (4-bone skinned membrane wings + acoustic pinnae), 20. `species.cave_salamander` (6-segment spine + external gills), 21. `species.cave_cricket`, 22. `species.cave_isopod` (7 articulated tergite plates), 23. `species.blind_cavefish`, 24. `species.snare_glowworm` (ceiling larva + beaded silk snare threads), 25. `cloth.expedition_banner` (XPBD swallowtail clan pennant), 26. `damaged.ashlar_limestone` (`Manifold` Voronoi-chipped block), 27. `damaged.forged_iron_plate` (dented/torn metal), plus `species.echo_stalker` (articulated blind chitinous hexapod rig for `R4` encounters).

## 13.2 Twelve Coupled Causal PBR Material Classes & Sparse Virtual Texturing (`SVT`)

1. **Shared Causal Material Layer Stack (`ALG-PBR-LAYERED-v3`):**
   Evaluates ordered physically coupled layers (`Substrate` $\to$ `Geological/Manufacturing Microstructure` $\to$ `Coating/Patina` $\to$ `Oxidation/Weathering` $\to$ `Mechanical Edge Wear` $\to$ `Capillary Wetness, Ice Frost & Flowstone` $\to$ `Soot/Ochre/Dust Deposition` $\to$ `Chemosynthetic Biofilm`) so cracks, rust, yellowboy, soot, frost, and water films align identically across linear `Albedo`, filtered `Normal`, variance-preserving `Roughness`, `Metallic`, `Height`, `AO/Cavity`, `Emissive`, and `SSS/Clearcoat` (`F0 = ((IOR - 1)/(IOR + 1))^2`; zero fake albedo-only weathering).
2. **All 12 Canonical Material Classes (+ Glacial Ice Phase Overlay):**
   `1:Stone`, `2:Wood` (longitudinal fibers + growth rings), `3:Metal` (anisotropic hammer/tool marks), `4:OxidizedMetal` (crevice rust/verdigris dropping `metallic -> 0.08`, raising `roughness -> 0.85`), `5:Fabric` (warp/weft weave), `6:Leather_Chitin`, `7:Masonry` (recessed mortar + chiseled ashlar bevels), `8:Biological` (reaction-diffusion & gill striae), `9:WetFlowstone` (`roughness = 0.16` + `F0 = 0.021` water-film clearcoat), `10:EvaporiteSelenite` (`roughness = 0.065`, `sss = 0.65`; shared transmission path with `GlacialIce` `IOR = 1.310`), `11:AnthraciteCoal` (`roughness = 0.24`), and `12:SulfurOchreCrust` (AMD `yellowboy` precipitate).
3. **Sparse Virtual Texture (`SVT`) Streaming (`AAA-VIRT-002`):**
   - World triplanar surfaces and UV-mapped hero props evaluate into `128 × 128` virtual texture pages (`+ 4 texel` block-aligned border gutters, 4-channel `BC7` compressed via `KTX-Software` for both `AlbedoAo` and `NormalRoughMetal` pools, or uncompressed `RGBA8` fallback) with guaranteed resident mip-tails, visibility-buffer GPU page-feedback requests, asynchronous worker baking, and timeline-semaphore-fenced LRU eviction.

---

# Part 14 — Vulkan 1.3 Virtual-Geometry & Hybrid RT/PT Renderer, 64-Bit VisBuffer & Verbatim GLSL 460 Material-Resolve Compute Shader

## 14.1 Explicit-Hazard Render Graph & Descriptor ABI (`L7_render_vk`)

- `L7_render_vk` owns all Vulkan 1.3 objects (`volk` + `VMA`), compiling a topological **Render Graph** every frame into explicit `VK_KHR_synchronization2` barriers, queue-family ownership transfers, `VK_KHR_dynamic_rendering` passes, and transient VMA memory aliasing—with **zero `vkDeviceWaitIdle` calls** during normal gameplay (2 frames in flight, timeline-semaphore resource retirement, offline SPIR-V layout validation, and clean `VK_ERROR_DEVICE_LOST` reconstruction from immutable CPU world snapshots).
- **Canonical Descriptor Set ABI (`Sets 0..4`, Governing `visbuffer_shade.comp` Bindings):**
  - `Set 0` (Per-Frame Globals & Lighting Structures): `Binding 0` `uFrame` (`FrameUniforms` UBO, `std140`); `Binding 1` `uLightGrid` (`LightClusterBuf` readonly SSBO: `cluster_off_cnt[24 * 256 * 144]` `16×16` px tiles × `24` log-Z slices + `light_indices[]`); `Binding 2` `uLanternShadowCube` (`samplerCube`, `512²×6`); `Binding 3` `uProbeIrradianceL0[3]` (`sampler3D[3]`, `3` clipmap cascades `16×16×16` RGBA16F L0 irradiance + validity alpha on `A0`/`A1`; octahedral RT DDGI irradiance atlas on `A2+`); `Binding 4` `uFroxelScatter` (`sampler3D`, `160×90×64` RGBA16F integrated in-scatter + transmittance); `Binding 5` `uLights` (`LightArrayBuf` readonly SSBO: `GpuLight lights[]`); `Binding 6` `uVsmShadowPool` (`sampler2DArray` physical VSM depth pool); `Binding 7` `uProbeDepthMoments[3]` (`sampler3D[3]`, `3` clipmap cascades `16×16×16` RG16F `(mean_dist, mean_dist_sq)` on `A0`/`A1`; octahedral RT DDGI depth moments on `A2+`).
  - `Set 1` (Virtualized Scene Geometry): `Binding 0` `uVisClusters` (`VisClusterBuf` readonly SSBO, `25-bit` `VisibleClusterId -> {instance_id, cluster_id}`); `Binding 1` `uInstances` (`InstanceBuf` readonly SSBO: current/previous rebased transforms, material override); `Binding 2` `uClusters` (`ClusterBuf` readonly SSBO: `GpuClusterHeader`); `Binding 3` `uVerts` (`VertexPoolBuf` readonly SSBO: `PackedVertex verts[]`); `Binding 4` `uIndices` (`IndexPoolBuf` readonly SSBO: `uint tri_indices[]`).
  - `Set 2` (Sparse Virtual Textures & Material Library): `Binding 0` `uMaterials` (`MatParamBuf` readonly SSBO: `MaterialParams params[]`); `Binding 1` `uSvtPageTable` (`usampler2D`, `R32_UINT`); `Binding 2` `uSvtAlbedoAo` (`sampler2D`, 4-channel `BC7` with `RGBA8` fallback); `Binding 3` `uSvtNormalRoughMetal` (`sampler2D`, 4-channel `BC7` with `RGBA8` fallback); `Binding 4` `uSvtFeedback` (`SvtFeedbackBuf` SSBO: atomic `uint page_bits[]` request bitset).
  - `Set 3` (Pass Targets): `Binding 0` `uVisBuffer` (`readonly uimage2D`, `RG32_UINT` storing 64-bit `Depth32 | VisibleClusterId25 | TriId7`); `Binding 1` `uOutDiffuse` (`writeonly image2D`, `RGBA16F`); `Binding 2` `uOutSpecular` (`writeonly image2D`, `RGBA16F`); `Binding 3` `uOutNormalRough` (`writeonly image2D`, `RGBA16F`); `Binding 4` `uOutMotion` (`writeonly image2D`, `RG16F`).
  - `Set 4` (Hardware Ray Tracing, `A2`–`A4` Only): `Binding 0` `uTopLevelAS` (`accelerationStructureEXT`); `Binding 1` `RestirReservoirBuffer` (ReSTIR DI/GI reservoir buffer used by RT raygen/compute passes on `A2`/`A3`).

## 14.2 Frame Pipeline & 64-Bit Visibility-Buffer Bit Packing

```text
Acquire & Retire -> Upload Dirty Meshlet/SVT/BLAS Pages -> TLAS Update (A2/A3)
-> GPU Cluster-DAG Cut + Frustum/Normal-Cone/Two-Pass Hi-Z Occlusion Cull -> Emit VisibleClusterBuffer (<= 33.5M clusters)
-> Visibility Buffer Raster (Single-pass VK_KHR_shader_atomic_int64 atomicMax on R64_UINT aliased as RG32_UINT,
   or mandatory two-pass fallback [D32_SFLOAT reversed-Z GREATER_OR_EQUAL pre-pass + EQUAL RG32_UINT ID write]:
   high32 = floatBitsToUint(reversed_z_depth), low32 = (visible_cluster_id_25bit << 7) | (tri_id_7bit & 0x7Fu))
-> Compute Material Resolve & SVT Feedback + Direct/Indirect Shading:
   [A0/A1 RASTER]: Clustered 3D Lights + Virtual Shadow Maps (VSM) / Lamp Cubemap + Visibility-Aware Clipmap Probe GI + Hi-Z SSR
   [A2 HYBRID RT]: ReSTIR DI (Light BVH + Ray-Query Visibility) + RT DDGI Probes + Roughness-Gated RT Reflections
   [A3 PATH TRACE]: Wavefront Multi-Bounce MIS Path Tracer (1-2 spp, 2-4 bounces, NEE, ReSTIR DI/GI)
-> Froxel Participating Media Composite -> Refractive/Caustic Water & Underwater Snell's Window
-> Demodulated Spatiotemporal Denoising (SVGF / à-trous / optional NRD)
-> Temporal Super-Resolution / TAAU (or optional DLSS/FSR/XeSS C-ABI)
-> Weighted Histogram Auto-Exposure (Preserving True Cave Blackness) -> ACES Filmic HDR/SDR
-> Vector-Shaped Bidi 2D HUD (`HudCanvas` at native output resolution) -> Present
```

- **Why `Depth32 | VisibleClusterId25 | TriId7` Eliminates Instance Overflow:** Because every meshlet is capped at `124` triangles (`7 bits`: `0..127`), dedicating `25 bits` (`1 .. 33,554,431`; `0` reserved for background clear) to the per-frame culled `VisibleClusterId` allows each large cave or city instance to contain **hundreds of thousands of meshlets** without artificial sub-instance splitting while keeping visibility writes to a single 64-bit word.

## 14.3 Subterranean Surface Shading, True Darkness, GI & Optical Water

1. **Energy-Conserving Subterranean BSDF (`ALG-RENDER-BRDF-GGX-v3`):**
   - Scene-linear FP16/FP32 radiance: Trowbridge-Reitz GGX NDF, height-correlated Smith $G_2$ (the listing of §14.4 has the separable form; `accumulate_ggx_clearcoat` `MUST` use the height-correlated one), dielectric/conductor Fresnel, **Turquin multi-scattering energy compensation**, subsurface wrap transmission (`sss = 0.45` calcite draperies, `0.55` glacial ice `IOR 1.31`, `0.65` selenite beams, `0.68` bioluminescent fungi/snares), and **physical dielectric water-meniscus clearcoat** (`IOR = 1.333`, $F_0 = 0.021$, $\alpha_c = 0.0032$) on wet karst walls, flowstone, and damp timber.
   - **Zero Artificial Cave Ambient:** Sealed caverns with zero active emitters evaluate to **exact `0.0` linear radiance** (`S01 DARK` leaked luminance $\le 1\%$ across `0.25 m` wall; `S14` white-furnace energy error $\le 2\%$; direct inverse-square error $\le 3\%$).
2. **Global Illumination & Many-Light Transport:**
   - `A0` / `A1`: 3-cascade `16×16×16` (`2 m / 8 m / 32 m`) clipmap **L2-SH irradiance + Chebychev radial-depth-moment** visibility probes, so that bounced light shows where it comes from (the listing of §14.4 reads `uProbeIrradianceL0[3]`; its probes `MUST` be given the further bands, beside `uProbeDepthMoments[3]`) relocated strictly inside certified `KnownVoid` cells ($D > +150\text{ mm}$).
   - `A2+`: ReSTIR DI (proposal PDF, nonnegative target $\hat{p}$, temporal + spatial neighbor reservoir reuse with Jacobian/normal/depth guards and `rayQueryEXT` shadow visibility) + hardware-RT **octahedral DDGI** probe atlases (irradiance + depth moments) + roughness-gated RT specular reflections.
   - `A3` / `A4`: Wavefront MIS path tracer with Owen-scrambled Sobol sampling, NEE, BSDF/phase importance sampling, and Russian roulette (`A4` `REFIMG` disables all biased reuse/clamping at `1024+ spp` as the ground-truth optical oracle).
3. **Froxel Media, Refractive Water & Snell's Window:**
   - `160×90×64` log-depth froxel volume driven strictly by authoritative dust, smoke, waterfall spray, steam, and spores (Henyey-Greenstein phase + Beer-Lambert transmittance).
   - Water surfaces render dual-layer Voronoi caustics, ray-thickness Beer-Lambert absorption (`vec3(0.26, 0.085, 0.068)` $\text{m}^{-1}$), ceiling-drip capillary rings, and underwater **Snell's Window (`48.6°` critical angle, $\cos\theta_c = 0.661$)** total internal reflection + `silt_turbidity` Mie extinction.

## 14.4 Verbatim GLSL 460 Visibility-Buffer Material-Resolve & Subterranean Lighting Compute Shader (`visbuffer_shade.comp`)

The following complete, placeholder-free GLSL 460 compute shader defines the normative `A1`/`A2` Visibility-Buffer material resolve, analytic ray-differential UV gradient reconstruction, logarithmic-Z 3D cluster light lookup, VSM / ray-query / lantern-cubemap shadow visibility, Turquin multi-scattering GGX + water-film clearcoat BSDF, Davy safety-lamp `CH4` blue halo shift, piezoelectric quartz flash, Chebychev visibility-weighted clipmap DDGI probe sampling, froxel scatter composite, and underwater Snell's Window:

```glsl
#version 460
#extension GL_EXT_nonuniform_qualifier : enable
#ifdef ISLWE_ENABLE_RAY_QUERY
#extension GL_EXT_ray_query : require
#endif

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

const float PI = 3.14159265359;

struct GpuLight {
    vec4 pos_radius;   // xyz = camera-rebased pos (m), w = effective radius (m)
    vec4 color_power;  // rgb = linear luminous color, w = intensity (cd)
    uvec4 shadow_meta; // x = vsm_page_base (0xFFFFFFFFu = unshadowed), y = flags (bit0=warm_flame)
};

struct VisibleClusterRef {
    uint instance_id;
    uint cluster_id;
};

struct GpuInstance {
    mat4 world_from_local;
    mat4 prev_world_from_local;
    uvec4 mat_flags; // x = base_material_id, y = lod_tier
};

struct GpuClusterHeader {
    vec4 origin_scale; // xyz = chunk/local origin, w = quant_scale_m
    uvec4 offsets;     // x = vertex_base, y = tri_base, z = mat_tag
};

struct PackedVertex {
    vec4 pos_u;  // xyz = local pos (m), w = uv.x
    vec4 nrm_v;  // xyz = unit local normal, w = uv.y
    vec4 rgba;   // rgb = linear tint/emissive, a = wetness_or_sss
};

struct MaterialParams {
    vec4 base_rough_metal; // rgb = base tint, a = packed (rough_u8 | metal_u8<<8)
    vec4 optics;           // x = ior, y = sss, z = clearcoat_max, w = svt_tile_scale
};

layout(set = 0, binding = 0, std140) uniform FrameUniforms {
    mat4 view_proj;
    mat4 inv_view_proj;
    mat4 prev_view_proj;
    mat4 view_from_world;
    vec4 cam_pos_time;      // xyz = rebased camera pos (0,0,0), w = time_s
    vec4 lantern_pos_rad;   // xyz = held safety-lamp pos (m), w = radius (m)
    vec4 lantern_col_flags; // rgb = base lamp linear color, w = bitmask (bit0=shadows, bit1=rt_shadows, bit2=lamp_on)
    vec4 env_params;        // x = dust_scatter, y = piezo_flash, z = ch4_halo [0..1], w = silt_turbidity [0..1]
    vec4 water_clip;        // x = water_y_m (-1e5 if dry), y = z_near, z = z_far, w = log_z_scale
    uvec4 viewport_cluster; // xy = resolution_px, z = cluster_tiles_x, w = cluster_tiles_y
    vec4 probe_origin_step[3]; // xyz = cascade min corner (m), w = probe spacing (2m, 8m, 32m)
} uFrame;

layout(set = 0, binding = 1, std430) readonly buffer LightClusterBuf {
    uvec2 cluster_off_cnt[24 * 256 * 144]; // [slice * tiles_y * tiles_x + ty * tiles_x + tx] -> (offset, count)
    uint light_indices[];
} uLightGrid;

layout(set = 0, binding = 5, std430) readonly buffer LightArrayBuf {
    GpuLight lights[];
} uLights;

layout(set = 0, binding = 2) uniform samplerCube uLanternShadowCube;
layout(set = 0, binding = 6) uniform sampler2DArray uVsmShadowPool;
layout(set = 0, binding = 3) uniform sampler3D uProbeIrradianceL0[3]; // RGB = L0 irradiance, A = valid
layout(set = 0, binding = 7) uniform sampler3D uProbeDepthMoments[3]; // RG = (mean_dist, mean_dist_sq)
layout(set = 0, binding = 4) uniform sampler3D uFroxelScatter;        // RGB = in-scattered radiance, A = transmittance

layout(set = 1, binding = 0, std430) readonly buffer VisClusterBuf { VisibleClusterRef refs[]; } uVisClusters;
layout(set = 1, binding = 1, std430) readonly buffer InstanceBuf   { GpuInstance instances[]; } uInstances;
layout(set = 1, binding = 2, std430) readonly buffer ClusterBuf    { GpuClusterHeader clusters[]; } uClusters;
layout(set = 1, binding = 3, std430) readonly buffer VertexPoolBuf { PackedVertex verts[]; } uVerts;
layout(set = 1, binding = 4, std430) readonly buffer IndexPoolBuf  { uint tri_indices[]; } uIndices;

layout(set = 2, binding = 0, std430) readonly buffer MatParamBuf   { MaterialParams params[]; } uMaterials;
layout(set = 2, binding = 1) uniform usampler2D uSvtPageTable;
layout(set = 2, binding = 2) uniform sampler2D uSvtAlbedoAo;
layout(set = 2, binding = 3) uniform sampler2D uSvtNormalRoughMetal;
layout(set = 2, binding = 4, std430) buffer SvtFeedbackBuf { uint page_bits[]; } uSvtFeedback;

layout(set = 3, binding = 0, rg32ui) uniform readonly uimage2D uVisBuffer;
layout(set = 3, binding = 1, rgba16f) uniform writeonly image2D uOutDiffuse;
layout(set = 3, binding = 2, rgba16f) uniform writeonly image2D uOutSpecular;
layout(set = 3, binding = 3, rgba16f) uniform writeonly image2D uOutNormalRough;
layout(set = 3, binding = 4, rg16f)   uniform writeonly image2D uOutMotion;

#ifdef ISLWE_ENABLE_RAY_QUERY
layout(set = 4, binding = 0) uniform accelerationStructureEXT uTopLevelAS;
#endif

float hash31(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

// Analytic ray-triangle barycentric & screen-derivative solver for visibility-buffer shading
struct BaryDeriv {
    vec3 lambda;
    vec3 ddx;
    vec3 ddy;
};

BaryDeriv compute_barycentrics(vec4 clip0, vec4 clip1, vec4 clip2, vec2 ndc, vec2 inv_res) {
    BaryDeriv b;
    float inv_w0 = 1.0 / max(clip0.w, 1e-6);
    float inv_w1 = 1.0 / max(clip1.w, 1e-6);
    float inv_w2 = 1.0 / max(clip2.w, 1e-6);
    vec2 ndc0 = clip0.xy * inv_w0;
    vec2 ndc1 = clip1.xy * inv_w1;
    vec2 ndc2 = clip2.xy * inv_w2;
    float det = determinant(mat2(ndc2 - ndc1, ndc0 - ndc1));
    float inv_det = abs(det) > 1e-12 ? (1.0 / det) : 0.0;
    vec2 d1 = ndc2 - ndc0;
    vec2 d2 = ndc0 - ndc1;
    vec2 p0 = ndc - ndc0;
    float l1 = determinant(mat2(ndc2 - ndc0, p0)) * (-inv_det);
    float l2 = determinant(mat2(p0, ndc1 - ndc0)) * (-inv_det);
    float l0 = 1.0 - l1 - l2;
    vec3 w_corr = vec3(l0 * inv_w0, l1 * inv_w1, l2 * inv_w2);
    float w_sum = max(w_corr.x + w_corr.y + w_corr.z, 1e-8);
    b.lambda = w_corr / w_sum;

    vec2 step_x = vec2(2.0 * inv_res.x, 0.0);
    vec2 step_y = vec2(0.0, -2.0 * inv_res.y);
    float dl1_dx = determinant(mat2(d1, step_x)) * (-inv_det);
    float dl2_dx = determinant(mat2(step_x, -d2)) * (-inv_det);
    float dl1_dy = determinant(mat2(d1, step_y)) * (-inv_det);
    float dl2_dy = determinant(mat2(step_y, -d2)) * (-inv_det);
    b.ddx = vec3(-(dl1_dx + dl2_dx), dl1_dx, dl2_dx);
    b.ddy = vec3(-(dl1_dy + dl2_dy), dl1_dy, dl2_dy);
    return b;
}

float sample_lantern_cube_pcf(vec3 light_to_frag, float max_r, float ndotl, vec3 wp) {
    float dist = length(light_to_frag);
    if (dist <= 0.14 || dist >= max_r) return 1.0;
    vec3 dir = light_to_frag / dist;
    float bias = 0.025 + 0.035 * (1.0 - clamp(ndotl, 0.0, 1.0));
    float ref_d = (dist - bias) / max_r;
    float r_tap = clamp(0.0045 + dist * 0.0006, 0.0045, 0.020);
    vec3 up_ref = abs(dir.y) < 0.92 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t1 = normalize(cross(up_ref, dir));
    vec3 t2 = cross(dir, t1);
    float ang = hash31(floor(wp * 256.0)) * 6.2831853;
    float ca = cos(ang), sa = sin(ang);
    vec3 b1 = t1 * ca + t2 * sa;
    vec3 b2 = -t1 * sa + t2 * ca;
    const vec2 disk[12] = vec2[12](
        vec2(0.0, 0.0), vec2(0.52, 0.18), vec2(-0.44, 0.42), vec2(-0.18, -0.58),
        vec2(0.48, -0.46), vec2(0.88, 0.22), vec2(-0.82, 0.34), vec2(-0.68, -0.58),
        vec2(0.14, 0.92), vec2(0.24, -0.90), vec2(0.76, 0.64), vec2(-0.92, -0.14));
    float vis = 0.0;
    for (int i = 0; i < 12; ++i) {
        float occ = texture(uLanternShadowCube, normalize(dir + (b1 * disk[i].x + b2 * disk[i].y) * r_tap)).r;
        vis += (ref_d <= occ + 0.002) ? 1.0 : 0.0; // Exact 0.0 occlusion in sealed pitch-black caves!
    }
    return vis * (1.0 / 12.0);
}

float trace_visibility(vec3 origin, vec3 light_pos, uint vsm_page) {
    vec3 to_l = light_pos - origin;
    float d = length(to_l);
    if (d <= 1e-4) return 1.0;
#ifdef ISLWE_ENABLE_RAY_QUERY
    if ((uint(uFrame.lantern_col_flags.w) & 2u) != 0u) {
        rayQueryEXT rq;
        rayQueryInitializeEXT(rq, uTopLevelAS, gl_RayFlagsTerminateOnFirstHitEXT | gl_RayFlagsOpaqueEXT,
                              0xFFu, origin, 0.015, to_l / d, max(d - 0.02, 0.02));
        while (rayQueryProceedEXT(rq)) {}
        return (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionNoneEXT) ? 1.0 : 0.0;
    }
#endif
    if (vsm_page == 0xFFFFFFFFu) return 1.0;
    vec3 dir = -to_l / d;
    vec3 ad = abs(dir);
    uint face = (ad.x >= ad.y && ad.x >= ad.z) ? (dir.x > 0.0 ? 0u : 1u)
              : ((ad.y >= ad.z) ? (dir.y > 0.0 ? 2u : 3u) : (dir.z > 0.0 ? 4u : 5u));
    vec2 uv = (face < 2u) ? vec2(dir.z, dir.y) / ad.x
            : ((face < 4u) ? vec2(dir.x, dir.z) / ad.y : vec2(dir.x, dir.y) / ad.z);
    uv = uv * 0.5 + 0.5;
    float occ_d = texture(uVsmShadowPool, vec3(uv, float(vsm_page + face))).r;
    return (d - 0.03 <= occ_d) ? 1.0 : 0.0;
}

// Turquin Multi-Scatter GGX + Dielectric Water-Meniscus Clearcoat (Returns split diffuse & specular)
void accumulate_ggx_clearcoat(
    vec3 n, vec3 v, vec3 l, vec3 radiance, vec3 albedo,
    float rough, float metal, float sss, float wet_coat,
    inout vec3 out_diff, inout vec3 out_spec)
{
    vec3 h = normalize(v + l);
    float ndotl = max(dot(n, l), 0.0);
    float ndotv = max(dot(n, v), 1e-4);
    float ndoth = max(dot(n, h), 0.0);
    float vdoth = max(dot(v, h), 0.0);
    if (ndotl <= 0.0 && sss <= 0.01) return;

    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float den = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * den * den, 1e-6);
    float g_v = 2.0 * ndotv / (ndotv + sqrt(a2 + (1.0 - a2) * ndotv * ndotv));
    float g_l = 2.0 * max(ndotl, 1e-4) / (max(ndotl, 1e-4) + sqrt(a2 + (1.0 - a2) * ndotl * ndotl));
    float G = g_v * g_l;

    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdoth, 5.0);
    float ess = clamp(1.0 - rough * (0.42 + 0.35 * (1.0 - ndotv)), 0.25, 1.0);
    vec3 ms = vec3(1.0) + F0 * ((1.0 - ess) / ess);
    vec3 spec = ((D * G * F) / max(4.0 * ndotv, 1e-4)) * ms * step(0.0, ndotl);

    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    float wrap = (sss > 0.01) ? max((dot(n, l) + sss) / (1.0 + sss), 0.0) : ndotl;
    vec3 diff = kD * (wrap / PI); // Demodulated diffuse irradiance (albedo remodulated after denoising)

    if (wet_coat > 0.02 && ndotl > 0.0) {
        const float ac = 0.0032; // Water-film clearcoat (IOR=1.333 => F0=0.021)
        float dc_den = ndoth * ndoth * (ac - 1.0) + 1.0;
        float Dc = ac / max(PI * dc_den * dc_den, 1e-6);
        float Gc = (2.0 * ndotv / (ndotv + sqrt(ac + (1.0 - ac) * ndotv * ndotv)))
                 * (2.0 * ndotl / (ndotl + sqrt(ac + (1.0 - ac) * ndotl * ndotl)));
        float Fc = (0.021 + 0.979 * pow(1.0 - vdoth, 5.0)) * wet_coat;
        float coat_att = 1.0 - Fc * 0.85;
        diff *= coat_att;
        spec = spec * coat_att + vec3((Dc * Gc * Fc) / max(4.0 * ndotv, 1e-4));
    }
    out_diff += diff * radiance;
    out_spec += spec * radiance;
}

// Visibility-aware Chebychev radial-moment clipmap probe GI (zero cross-wall light leaking)
vec3 sample_clipmap_gi(vec3 wp, vec3 n) {
    for (int c = 0; c < 3; ++c) {
        float step_m = uFrame.probe_origin_step[c].w;
        vec3 grid_p = (wp - uFrame.probe_origin_step[c].xyz) / step_m;
        if (all(greaterThanEqual(grid_p, vec3(0.5))) && all(lessThan(grid_p, vec3(15.5)))) {
            ivec3 base_i = ivec3(floor(grid_p));
            vec3 frac_p = grid_p - vec3(base_i);
            vec3 accum_irr = vec3(0.0);
            float w_sum = 0.0;
            for (int dz = 0; dz <= 1; ++dz) {
                for (int dy = 0; dy <= 1; ++dy) {
                    for (int dx = 0; dx <= 1; ++dx) {
                        ivec3 pi = clamp(base_i + ivec3(dx, dy, dz), ivec3(0), ivec3(15));
                        vec3 probe_pos = uFrame.probe_origin_step[c].xyz + (vec3(pi) + 0.5) * step_m;
                        vec3 to_probe = probe_pos - wp;
                        float dist = length(to_probe);
                        vec3 dir = dist > 1e-4 ? (to_probe / dist) : n;
                        float wrap_n = max(dot(n, dir) * 0.5 + 0.5, 0.0);
                        vec4 irr_v = texelFetch(uProbeIrradianceL0[c], pi, 0);
                        if (irr_v.a < 0.5) continue; // Certified KnownSolid probe excluded!
                        vec2 mom = texelFetch(uProbeDepthMoments[c], pi, 0).rg;
                        float cheb = 1.0;
                        if (dist > mom.x) {
                            float var = max(mom.y - mom.x * mom.x, 0.0025);
                            float d_diff = dist - mom.x;
                            cheb = var / (var + d_diff * d_diff);
                            cheb = max(cheb * cheb * cheb, 0.0);
                        }
                        vec3 tri_w = mix(1.0 - frac_p, frac_p, vec3(dx, dy, dz));
                        float w = max(tri_w.x * tri_w.y * tri_w.z * wrap_n * cheb, 1e-6);
                        accum_irr += irr_v.rgb * w;
                        w_sum += w;
                    }
                }
            }
            if (w_sum > 1e-4) return accum_irr / w_sum;
        }
    }
    return vec3(0.0); // Physical pitch-black fallback in sealed unlit caves!
}

void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    if (px.x >= int(uFrame.viewport_cluster.x) || px.y >= int(uFrame.viewport_cluster.y)) return;

    uvec2 vis_raw = imageLoad(uVisBuffer, px).rg; // r = low32 (Cluster25 | Tri7), g = high32 (Depth32)
    uint visible_cluster_id = vis_raw.x >> 7u;
    uint tri_id = vis_raw.x & 0x7Fu;
    if (visible_cluster_id == 0u) {
        imageStore(uOutDiffuse, px, vec4(0.0));
        imageStore(uOutSpecular, px, vec4(0.0));
        imageStore(uOutNormalRough, px, vec4(0.0, 1.0, 0.0, 1.0));
        imageStore(uOutMotion, px, vec4(0.0));
        return;
    }

    VisibleClusterRef cref = uVisClusters.refs[visible_cluster_id];
    GpuInstance inst = uInstances.instances[cref.instance_id];
    GpuClusterHeader cl = uClusters.clusters[cref.cluster_id];

    uint idx_base = cl.offsets.y + tri_id * 3u;
    PackedVertex v0 = uVerts.verts[cl.offsets.x + uIndices.tri_indices[idx_base + 0u]];
    PackedVertex v1 = uVerts.verts[cl.offsets.x + uIndices.tri_indices[idx_base + 1u]];
    PackedVertex v2 = uVerts.verts[cl.offsets.x + uIndices.tri_indices[idx_base + 2u]];

    vec3 wp0 = (inst.world_from_local * vec4(v0.pos_u.xyz, 1.0)).xyz;
    vec3 wp1 = (inst.world_from_local * vec4(v1.pos_u.xyz, 1.0)).xyz;
    vec3 wp2 = (inst.world_from_local * vec4(v2.pos_u.xyz, 1.0)).xyz;

    vec2 inv_res = 1.0 / vec2(uFrame.viewport_cluster.xy);
    vec2 uv_screen = (vec2(px) + 0.5) * inv_res;
    vec2 ndc = vec2(uv_screen.x * 2.0 - 1.0, 1.0 - uv_screen.y * 2.0);

    BaryDeriv bary = compute_barycentrics(
        uFrame.view_proj * vec4(wp0, 1.0),
        uFrame.view_proj * vec4(wp1, 1.0),
        uFrame.view_proj * vec4(wp2, 1.0), ndc, inv_res);

    vec3 wp = wp0 * bary.lambda.x + wp1 * bary.lambda.y + wp2 * bary.lambda.z;
    vec3 prev_wp = (inst.prev_world_from_local * vec4(
        v0.pos_u.xyz * bary.lambda.x + v1.pos_u.xyz * bary.lambda.y + v2.pos_u.xyz * bary.lambda.z, 1.0)).xyz;
    vec4 prev_clip = uFrame.prev_view_proj * vec4(prev_wp, 1.0);
    vec2 prev_uv = (prev_clip.xy / max(prev_clip.w, 1e-6)) * vec2(0.5, -0.5) + 0.5;
    imageStore(uOutMotion, px, vec4(uv_screen - prev_uv, 0.0, 0.0));

    mat3 nrm_mat = transpose(inverse(mat3(inst.world_from_local)));
    vec3 n_geom = normalize(nrm_mat * (v0.nrm_v.xyz * bary.lambda.x + v1.nrm_v.xyz * bary.lambda.y + v2.nrm_v.xyz * bary.lambda.z));
    float cam_dist = length(wp - uFrame.cam_pos_time.xyz);
    vec3 view_dir = cam_dist > 1e-4 ? ((uFrame.cam_pos_time.xyz - wp) / cam_dist) : vec3(0.0, 0.0, 1.0);
    if (dot(n_geom, view_dir) < 0.0) n_geom = -n_geom;

    vec2 uv0 = vec2(v0.pos_u.w, v0.nrm_v.w);
    vec2 uv1 = vec2(v1.pos_u.w, v1.nrm_v.w);
    vec2 uv2 = vec2(v2.pos_u.w, v2.nrm_v.w);
    vec2 surf_uv = uv0 * bary.lambda.x + uv1 * bary.lambda.y + uv2 * bary.lambda.z;
    vec2 duv_dx = uv0 * bary.ddx.x + uv1 * bary.ddx.y + uv2 * bary.ddx.z;
    vec2 duv_dy = uv0 * bary.ddy.x + uv1 * bary.ddy.y + uv2 * bary.ddy.z;

    vec4 v_rgba = v0.rgba * bary.lambda.x + v1.rgba * bary.lambda.y + v2.rgba * bary.lambda.z;
    uint mat_id = cl.offsets.z != 0u ? cl.offsets.z : inst.mat_flags.x;
    MaterialParams mp = uMaterials.params[mat_id];

    // Sparse Virtual Texture indirection + page feedback request
    float svt_tile_scale = max(mp.optics.w, 1.0);
    vec2 svt_table_size = vec2(textureSize(uSvtPageTable, 0));
    vec2 v_uv = fract(surf_uv * svt_tile_scale);
    uvec2 page_coord = uvec2(v_uv * svt_table_size);
    uint page_entry = texelFetch(uSvtPageTable, ivec2(page_coord), 0).r;
    if ((page_entry & 0x80000000u) == 0u) {
        uint bit_idx = page_coord.y * uint(svt_table_size.x) + page_coord.x;
        atomicOr(uSvtFeedback.page_bits[bit_idx >> 5u], 1u << (bit_idx & 31u));
    }
    vec2 phys_uv = vec2(float(page_entry & 0xFFFu), float((page_entry >> 12u) & 0xFFFu)) * (1.0 / 4096.0)
                 + fract(v_uv * svt_table_size) * (128.0 / 4096.0);
    vec2 svt_grad_scale = svt_tile_scale * svt_table_size * (128.0 / 4096.0);
    vec4 svt_alb_ao = textureGrad(uSvtAlbedoAo, phys_uv, duv_dx * svt_grad_scale, duv_dy * svt_grad_scale);
    vec4 svt_nrm_rm = textureGrad(uSvtNormalRoughMetal, phys_uv, duv_dx * svt_grad_scale, duv_dy * svt_grad_scale);

    vec3 albedo = clamp(svt_alb_ao.rgb * mp.base_rough_metal.rgb * max(v_rgba.rgb, vec3(0.04)), 0.0, 1.0);
    float ao = clamp(svt_alb_ao.a, 0.12, 1.0);
    float roughness = clamp(svt_nrm_rm.b, 0.045, 1.0);
    float metallic = clamp(svt_nrm_rm.a, 0.0, 1.0);
    float sss = mp.optics.y;

    float water_y = uFrame.water_clip.x;
    float capillary_wet = (water_y > -9000.0) ? exp(-max(wp.y - water_y, 0.0) * 1.15) : 0.0;
    float wet_coat = clamp(max(v_rgba.a, capillary_wet) * mp.optics.z, 0.0, 1.0);
    albedo *= mix(1.0, 0.62, wet_coat * (1.0 - metallic));
    roughness = mix(roughness, min(roughness, 0.22), wet_coat * 0.75);

    // Orthonormal tangent basis from vertex positions + UVs
    vec3 dp1 = wp1 - wp0, dp2 = wp2 - wp0;
    vec2 du1 = uv1 - uv0, du2 = uv2 - uv0;
    vec3 t_vec = dp1 * du2.y - dp2 * du1.y;
    t_vec = length(t_vec) > 1e-6 ? normalize(t_vec - n_geom * dot(n_geom, t_vec))
                                 : normalize(cross(abs(n_geom.y) < 0.9 ? vec3(0,1,0) : vec3(1,0,0), n_geom));
    vec3 b_vec = cross(n_geom, t_vec);
    vec2 n_xy = svt_nrm_rm.rg * 2.0 - 1.0;
    vec3 n = normalize(t_vec * n_xy.x + b_vec * n_xy.y + n_geom * sqrt(max(1.0 - dot(n_xy, n_xy), 0.0)));

    vec3 diff_irradiance = vec3(0.0);
    vec3 spec_radiance   = vec3(0.0);
    uint flags = uint(uFrame.lantern_col_flags.w + 0.5);

    // 1. Handheld Davy Safety Lamp (CH4 cyan-blue halo shift + 6-face contact-hardening cubemap shadow)
    if ((flags & 4u) != 0u) {
        vec3 to_lamp = uFrame.lantern_pos_rad.xyz - wp;
        float l_dist = length(to_lamp);
        float max_r = max(uFrame.lantern_pos_rad.w, 0.5);
        if (l_dist < max_r) {
            vec3 l_dir = to_lamp / max(l_dist, 1e-4);
            float win = clamp(1.0 - pow(l_dist / max_r, 4.0), 0.0, 1.0);
            float atten = (win * win) / max(l_dist * l_dist, 0.04); // Calibrated inverse-square outside emitter!
            float sh = ((flags & 1u) != 0u) ? sample_lantern_cube_pcf(-to_lamp, max_r, dot(n, l_dir), wp) : 1.0;
            vec3 lamp_col = mix(uFrame.lantern_col_flags.rgb, vec3(0.22, 0.68, 1.95), clamp(uFrame.env_params.z, 0.0, 0.75));
            accumulate_ggx_clearcoat(n, view_dir, l_dir, lamp_col * (atten * sh), albedo, roughness, metallic, sss, wet_coat, diff_irradiance, spec_radiance);
        }
    }

    // 2. Logarithmic-Z 3D Clustered Many-Light Direct Transport (VSM or Hardware Ray-Query Shadows)
    float view_z = max(-(uFrame.view_from_world * vec4(wp, 1.0)).z, uFrame.water_clip.y);
    uint z_slice = uint(clamp(floor(log(view_z / uFrame.water_clip.y) * uFrame.water_clip.w), 0.0, 23.0));
    uint tile_x  = min(uint(px.x) / 16u, uFrame.viewport_cluster.z - 1u);
    uint tile_y  = min(uint(px.y) / 16u, uFrame.viewport_cluster.w - 1u);
    uint cell_id = (z_slice * uFrame.viewport_cluster.w + tile_y) * uFrame.viewport_cluster.z + tile_x;
    uvec2 l_span = uLightGrid.cluster_off_cnt[cell_id];

    for (uint i = 0u; i < l_span.y; ++i) {
        GpuLight L = uLights.lights[uLightGrid.light_indices[l_span.x + i]];
        vec3 to_l = L.pos_radius.xyz - wp;
        float d2 = dot(to_l, to_l);
        float r_max = L.pos_radius.w;
        if (d2 >= r_max * r_max) continue;
        float d = sqrt(max(d2, 1e-6));
        vec3 l_dir = to_l / d;
        if (dot(n, l_dir) <= 0.0 && sss <= 0.01) continue;
        float win = clamp(1.0 - (d2 / (r_max * r_max)) * (d2 / (r_max * r_max)), 0.0, 1.0);
        float atten = (win * win) / max(d2, 0.0225);
        float vis = ((flags & 1u) != 0u) ? trace_visibility(wp + n_geom * 0.012, L.pos_radius.xyz, L.shadow_meta.x) : 1.0;
        if (vis <= 0.0) continue;
        float flick = ((L.shadow_meta.y & 1u) != 0u) ? (1.0 + 0.045 * sin(uFrame.cam_pos_time.w * 7.1 + float(i) * 1.9)) : 1.0;
        accumulate_ggx_clearcoat(n, view_dir, l_dir, L.color_power.rgb * (L.color_power.w * atten * vis * flick),
                                 albedo, roughness, metallic, sss, wet_coat, diff_irradiance, spec_radiance);
    }

    // 3. Visibility-Aware Clipmap Probe / DDGI Indirect Diffuse + Emissive + Piezoelectric Quartz Flash
    diff_irradiance += sample_clipmap_gi(wp, n) * ao;
    float max_vc = max(max(v_rgba.r, v_rgba.g), v_rgba.b);
    vec3 emissive = (max_vc > 1.05) ? (v_rgba.rgb - vec3(1.0)) : vec3(0.0);
    if (uFrame.env_params.y > 1e-4) {
        emissive += vec3(0.30, 0.48, 1.95) * (uFrame.env_params.y * pow(hash31(floor(wp * 16.0)), 6.0));
    }

    // 4. Underwater Snell's Window (48.6 deg Critical Angle, cos_crit = 0.661) & Beer-Lambert Silt-Out
    bool cam_underwater = (water_y > -9000.0) && (uFrame.cam_pos_time.y < water_y);
    if (cam_underwater) {
        if (abs(wp.y - water_y) < 0.08 && n_geom.y < -0.5) {
            float cos_inc = max(dot(n, view_dir), 0.0);
            float tir = 1.0 - smoothstep(0.58, 0.72, cos_inc); // Total Internal Reflection outside 48.6 deg cone!
            spec_radiance = mix(spec_radiance, sample_clipmap_gi(wp - vec3(0.0, 0.5, 0.0), vec3(0.0, -1.0, 0.0)) * 0.85, tir);
        }
        float turbidity = uFrame.env_params.w;
        vec3 ext = vec3(0.26, 0.085, 0.068) + vec3(1.45, 1.35, 1.25) * turbidity;
        vec3 trans = exp(-cam_dist * ext);
        vec3 silt_scatter = mix(vec3(0.004, 0.024, 0.032), vec3(0.075, 0.058, 0.032), turbidity) * (1.0 - trans);
        diff_irradiance = diff_irradiance * trans;
        spec_radiance   = spec_radiance * trans + silt_scatter + emissive * trans;
    } else {
        // 5. Froxel Participating Media (Authoritative Dust, Smoke, Waterfall Mist & Steam)
        float froxel_z = clamp(log(view_z / uFrame.water_clip.y) / log(uFrame.water_clip.z / uFrame.water_clip.y), 0.0, 1.0);
        vec4 media = texture(uFroxelScatter, vec3(uv_screen, froxel_z));
        diff_irradiance *= media.a;
        spec_radiance    = (spec_radiance + emissive) * media.a + media.rgb;
    }

    // Store demodulated diffuse irradiance & specular radiance for SVGF/NRD temporal denoising
    imageStore(uOutDiffuse, px, vec4(diff_irradiance, ao));
    imageStore(uOutSpecular, px, vec4(spec_radiance, albedo.g));
    imageStore(uOutNormalRough, px, vec4(n * 0.5 + 0.5, roughness));
}
```

## 14.5 Optional 64-Bit Vendor Backend C11 / C++23 ABI (`UPG_BACKEND_V1_H`)

Optional third-party temporal upscaler or denoiser modules (`DLSS`, `XeSS`, `FSR`, `NRD`) `MAY` attach only through this exact 64-bit C11/C++23-compatible header (zero C++ exceptions/STL across boundary, `reserved == 0` enforced, all sizes and `offsetof` layouts verified at compile time in both C11 and C++23 TUs, portable built-in fallback mandatory):

```c
#ifndef ISLWE_UPG_BACKEND_V1_H
#define ISLWE_UPG_BACKEND_V1_H

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
# if defined(_MSC_VER) || defined(__clang__) || defined(__GNUC__)
#  define UPG_CDECL __cdecl
# else
#  error "Unsupported Windows C/C++ compiler for UPG_BACKEND_V1_H"
# endif
#else
# define UPG_CDECL
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct UpgBackendCapsV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t flags;
};

struct UpgFrameV1 {
    uint32_t size;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    uint64_t frame_id;
    uint64_t epoch;
    uint64_t color_handle;
    uint64_t depth_handle;
    uint64_t motion_handle;
    uint64_t output_handle;
};

struct UpgBackendV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t reserved; /* Provider MUST zero; host MUST reject nonzero */
    int32_t (UPG_CDECL *query_caps)(struct UpgBackendCapsV1*);
    int32_t (UPG_CDECL *create)(const void* config, uint32_t config_size, void** ctx);
    int32_t (UPG_CDECL *dispatch)(void* ctx, const struct UpgFrameV1* frame);
    void    (UPG_CDECL *destroy)(void* ctx);
};

int32_t UPG_CDECL upg_backend_get_v1(uint32_t host_size, struct UpgBackendV1* out);

#ifdef __cplusplus
}
# define UPG_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
# define UPG_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/* Strict 64-bit native ABI layout verification across both ISO C11 and ISO C++23 */
UPG_STATIC_ASSERT(sizeof(void*) == 8, "64-bit pointer target required");
UPG_STATIC_ASSERT(sizeof(struct UpgBackendCapsV1) == 16, "UpgBackendCapsV1 size mismatch");
UPG_STATIC_ASSERT(sizeof(struct UpgFrameV1) == 64, "UpgFrameV1 size mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgFrameV1, frame_id) == 16, "UpgFrameV1::frame_id offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgFrameV1, output_handle) == 56, "UpgFrameV1::output_handle offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, reserved) == 12, "UpgBackendV1::reserved offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, query_caps) == 16, "UpgBackendV1::query_caps offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, create) == 24, "UpgBackendV1::create offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, dispatch) == 32, "UpgBackendV1::dispatch offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, destroy) == 40, "UpgBackendV1::destroy offset mismatch");
UPG_STATIC_ASSERT(sizeof(struct UpgBackendV1) == 48, "UpgBackendV1 size mismatch");

#undef UPG_STATIC_ASSERT
#endif /* ISLWE_UPG_BACKEND_V1_H */
```

---

# Part 15 — 48 kHz Physical Audio, Sabine 8-Line Hadamard FDN + HRTF Acoustics, Adaptive Music, Unit-Selection + Klatt Speech & Vector Bidi UI

## 15.1 Physical Foley, Echolocation, Hollow-Wall Drumminess & NHPP Ambience (`L5_media::audio`)

Internal synthesis operates at **`48,000 Hz` float32** (`96,000 Hz` float64 in `OfflineMaster` / `U-CINE` downsampled via windowed-sinc FIR), lock-free SPSC-queued to SDL3 audio (`256` stereo frames $= 5.33\text{ ms}$, zero heap allocations/locks in callback, synthetic monotonic clock fallback on headless/no-audio hosts):

1. **Physical SFX Synthesizers:**
   - **12-Mode Dispersive Euler-Bernoulli Modal Bank (`synthesize_modal`):** Footsteps by lithology/wetness/ice, pick/steel impacts, crystal chimes, Hoek-Brown rock-stress micro-pops, and **Hollow-Wall Drumminess** (when solid stone thickness $t_{\text{wall}} < 1.8\text{ m}$ conceals a `SecretHollowVault` or cave, flexural stiffness scales $f_1$ by $\max(0.42, t_{\text{wall}} / 1.8\text{ m})$ and damping $\eta$ by $0.55\times$, producing a resonant low hollow boom!).
   - **1D Digital Waveguide Tube (`synthesize_waveguide`):** Shaft/bore wind resonances when $L / D_h \ge 6$ and $L \ge 2.0\text{ m}$.
   - **Minnaert Bubble & Turbulent Water (`synthesize_water`):** Upward-chirping bubble impacts $f_b = \frac{1}{2\pi r}\sqrt{3\gamma P / \rho} \approx 3.26 / r_b$ ($r_b \in [0.8, 5.5]\text{ mm}$) + multi-band river/waterfall roar scaled by `Hcal` discharge.
   - **Helmholtz Wind, Stoichiometric Fire Crackle, Ice Fracture Creak, Asperity Scrape/Minecart Roll & Syrinx/Stridulation Fauna.**
2. **Time-Addressed NHPP Ambient Soundscapes (`ALG-AMBIENT-NHPP-v3`):** Evaluates nonhomogeneous Poisson thinning in fixed `120,000`-tick (`1.0 s`) windows across 7 causal families (`Hydrology`, `Airflow`, `Ecology`, `Settlement`, `Machinery`, `Fire`, `Geology`) so traversal direction and FPS never alter ambient event history.

### 15.1.1 Modal Bank, 1D Waveguide & Minnaert Formulas

- **12-Mode Dispersive Euler-Bernoulli Bank (`synthesize_modal`):** Mode frequency and decay rate:
  $$f_m = \min\!\left(0.45 f_s,\; \frac{\sqrt{E/\rho}}{2L}\,m\sqrt{1 + 0.018 m^2}\right), \qquad \alpha_m = \pi f_m \eta (1 + 0.15 m) \qquad (m = 1..12)$$
  For hollow-wall drumminess ($t_{\text{wall}} < 1.8\text{ m}$ concealing a void), $f_1$ scales by $\max(0.42, t_{\text{wall}} / 1.8\text{ m})$ and $\eta$ scales by $0.55\times$.
- **1D Digital Waveguide Tube (`synthesize_waveguide`):** Active when $L / D_h \ge 6$ and $L \ge 2.0\text{ m}$; delay length $N = \operatorname{clamp}(\lfloor 2 L f_s / 343.0 \rfloor, 16, 8192)$ frames with wall low-pass reflection filter $R(z) = -0.94(0.7 + 0.3z^{-1})$.
- **NHPP Ambience Windowing:** `7` ambient families switch/blend with `1,024`-frame linear/raised-cosine crossfades.

## 15.2 3D Portal Diffraction, Sabine 8-Line Hadamard FDN, Echolocation & HRTF Binaural Mixer (`L6_audio`)

1. **3D Portal Propagation & Occlusion:** Bounded Dijkstra over `Psi` 3D chamber/shaft portals:
   $$L_{\text{dB}} = L_0 - 20\log_{10}(\max(1.0, d_{\text{path}})) - \sum_{\text{bends}} 4.5\text{ dB} - \sum_{\text{closed\_doors}} 18.0\text{ dB}, \quad f_c = \operatorname{clamp}\!\left(18{,}000 \cdot 2^{-0.65(N_{\text{bends}} + 2N_{\text{doors}})},\; 350,\; 18{,}000\right)\text{ Hz}$$
   (with underwater camera low-pass cutoff $f_c = 620\text{ Hz}$).
2. **6-Tap Image-Source Early Reflections + Sabine-Calibrated 8-Line Walsh-Hadamard FDN:**
   - 6 discrete lateral/floor/ceiling early reflection taps scaled by chamber mean free path $\bar{\ell} = 4V / S \in [1.8, 28.0]\text{ m}$ precede an 8-line prime-delay Walsh-Hadamard FDN ($L_k \in \{1481, 1877, 2311, 2803, 3371, 4007, 4793, 5653\}$ frames, $\frac{1}{\sqrt{8}}\mathbf{H}_8$ feedback matrix) whose per-band decay tracks real chamber volume and rock/ice/water absorption:
     $$\text{RT}_{60} = \operatorname{clamp}\!\left(\frac{0.161 V}{\max(1.0, S\bar{\alpha})},\; 0.14\text{ s},\; 4.80\text{ s}\right), \qquad g_k = 10^{-3 L_k / (f_s \cdot \text{RT}_{60})}$$
   - **Hammer-Tap Echolocation Tap:** Emits a discrete primary reflection impulse at $\tau_{\text{echo}} = 2 d_{\text{ray}} / 343.0\text{ s}$ from the facing shaft floor or cavern wall.
3. **HRTF Binaural Spatialization & 6-Bus Mastering (`Master`, `Music`, `Ambience`, `Sfx`, `Dialogue`, `UI`):** Convolves point sources with interpolated 256-tap HRTF FIR pairs (from the build-time 72-direction spherical-head-and-pinna table in `L6_audio`, or populated into `L6_audio`'s `HrtfTable` by optional Ring-1 `L6_audio_sofa` wrapping `libmysofa`) + sub-sample ITD, sidechain dialogue ducking, EBU R128 loudness normalization, and $4\times$-oversampled `-1.0 dBTP` true-peak limiting.

### 15.2.1 Interaural Time Delay (ITD), Rear Pinna Cue & Voice Priority

- **ITD & Constant-Power ILD / Pinna Fallback/Companion Model:** Horizontal azimuth $\theta_{\text{az}}$ yields integer-bounded ITD $\Delta n_{\text{ITD}} = \lfloor 0.00062 f_s \sin\theta_{\text{az}} \rfloor$ ($\pm 30$ samples at $f_s = 48{,}000\text{ Hz}$), constant-power head-shadow panning, and outer-ear rear-hemisphere pinna rolloff $f_{\text{pinna}} = 1{,}650 + 18{,}350\,u_{\text{front}}^2\text{ Hz}$ where $u_{\text{front}} = \frac{1}{2}(1 + \cos\theta_{\text{az}})$.
- **Voice Stealing & Cavern Absorption:** Active mixer voices prioritize `Dialogue > Sfx > Ambience` during polyphony contention (`256`-frame blocks $= 5.333\text{ ms}$); chamber Sabine $\bar{\alpha}$ spans `0.03` (wet flowstone) to `0.18` (mudstone/timber).

### 15.2.2 Build-Time 72-Direction Spherical-Head-and-Pinna HRTF Model (`islwe_tablegen` $\to$ `L6_audio`)

The Ring-0 default binaural spatializer embeds a deterministic `constexpr` `HrtfTable` emitted at build time by `islwe_tablegen`—eliminating any mandatory runtime `libmysofa` link:

- **72-Direction Unit Sphere Lattice:** `6` elevation rings `el_deg in {-62.5, -37.5, -12.5, +12.5, +37.5, +62.5}` × `12` uniform azimuths `az_deg = 30.0 * k` (`k = 0..11`, clockwise from listener forward `+Z`, right ear `+X`, left ear `-X`), indexed `dir_idx = el_ring * 12 + az_idx`. Unit direction vector for `(el, az)` is $\hat{d} = (\cos\text{el}\sin\text{az},\; \sin\text{el},\; \cos\text{el}\cos\text{az})$.
- **Ear Incidence Angle & Woodworth Spherical-Head ITD ($a = 0.0875\text{ m}, c = 343.0\text{ m/s}$):** For ear axis $\hat{e}_R = (+1, 0, 0)$ / $\hat{e}_L = (-1, 0, 0)$, define $\theta_{\text{ear}} = \arccos(\operatorname{clamp}(\hat{d}\cdot\hat{e}, -1, 1)) \in [0, \pi]$:
  $$\tau(\theta_{\text{ear}}) = \begin{cases} \dfrac{a}{c}(1 - \cos\theta_{\text{ear}}), & \theta_{\text{ear}} \le \dfrac{\pi}{2}, \\[6pt] \dfrac{a}{c}\left(1 + \theta_{\text{ear}} - \dfrac{\pi}{2}\right), & \theta_{\text{ear}} > \dfrac{\pi}{2}, \end{cases}$$
  stored separately as fractional delay in samples (`f_s * tau`, differential bounded to `±30` samples at `48,000 Hz`, matching §15.2.1) so interpolating directions never smears phase.
- **Magnitude Transfer Function (Rigid-Sphere Head Shadow + Pinna Reflection/Notch):** At radian frequency $\omega = 2\pi f$ ($k = 0..256$ over a `512`-point FFT @ `48,000 Hz`), synthesize per-ear minimum-phase magnitude $|H(\omega)| = |H_{\text{head}}| \cdot |H_{\text{pinna}}|$ (floored at `1e-4`):
  1. *Brown-Duda Rigid-Sphere Shadow:* $H_{\text{head}}(\omega, \theta_{\text{ear}}) = \frac{1 + j\alpha(\theta_{\text{ear}})(\omega / \omega_0)}{1 + j(\omega / \omega_0)}$ where $\omega_0 = 2c/a$ and $\alpha(\theta_{\text{ear}}) = 1.05 + 0.95\cos\theta_{\text{ear}}$ (`2.0` ipsilateral boost, `0.1` contralateral shadow).
  2. *Pinna Concha Peak & Elevation Notch:* Multiply by second-order peaking boost `P1` ($f_{P1} = 4{,}100\text{ Hz}, Q = 3.0, +4.0\text{ dB}$), elevation notch `N1` ($f_{N1}(\text{el}) = 6{,}500 + 2{,}800\sin(\text{el})\text{ Hz}, Q = 4.5$, depth $-12.0\text{ dB}$ front / $-7.0\text{ dB}$ rear), and rear-hemisphere 1-pole rolloff ($f_{\text{pinna}} = 1{,}650 + 18{,}350\,u_{\text{front}}^2\text{ Hz}$, $u_{\text{front}} = \frac{1}{2}(1 + \cos\text{az})$).
- **Minimum-Phase 256-Tap FIR Emission & Runtime Lookup:** Compute `512`-point real-cepstrum Hilbert minimum-phase conversion from $\ln|H(\omega_k)|$, inverse-FFT, apply a causal half-Hann window over taps `224..255` to truncate to `256` taps, normalize broadband RMS gain to `1.0` at `(el=0, az=0)`, and emit `HrtfTable { float fir[72][2][256]; float itd_samples[72][2]; uint8_t digest_blake3[32]; }`. Runtime spatialization uses bilinear interpolation in `(el_deg, az_deg mod 360)` (blending smoothly toward the top/bottom ring average above `|el| = 62.5°` to eliminate zenith discontinuities). Optional Ring-1 `L6_audio_sofa` replaces `fir`/`itd_samples` inside the identical `HrtfTable` struct.

## 15.3 Adaptive Cultural Music (`ALG-MUSIC-DP-v3`)

Dynamic-programming voice-leading & Bjorklund Euclidean rhythm composer across cultural grammars (`Delver` 4/4 Dorian + modal stone/iron percussion, `Deepfolk` 5/4 Phrygian + bowed/wind waveguides, `Warden` 3/4 Aeolian + Karplus-Strong plucked strings), transitioning cleanly on bar/phrase boundaries in response to regional culture, discovery, and danger tension.

### 15.3.1 Cultural Grammars & Dynamic-Programming Voice-Leading Cost Function

- **Cultural Grammars:** `Delver` (`4/4` Dorian above D3 `MIDI 50`, `bar_steps = 8`, Euclidean pulses `5` or `7`); `Deepfolk` (`5/4` Phrygian above E3 `MIDI 52`, `bar_steps = 10`, pulses `5` or `7`); `Warden` (`3/4` Aeolian above A2 `MIDI 45`, `bar_steps = 6`, pulses `4` or `5`).
- **Phrase Geometry (`120 kHz` Ticks) & DP Transitions:** For phrase duration `duration_ticks`, `num_bars = clamp(duration_ticks / 288,000, 1, 6)` and `steps = bar_steps * num_bars`. PRNG `"ISLWE/AUDIO/MUSIC"` keyed by `section_id * 7919 + now.ticks / 240,000` rotates Bjorklund rhythms $E(\text{pulses}, \text{bar\_steps})$ (inserting cadence rests when `danger_q16 < 24,000`) and seeds contour targets across `10` scale degrees (`1.5` octaves: `target_deg[0] = (section_id % 2 == 0) ? 0 : 4`, `target_deg[steps - 1] = (section_id % 3 == 2) ? 0 : 2`). State cost (`dp[0][d] = |d - target_deg[0]| * 10`):
  $$\text{cost}(p \to d) = dp[t-1][p] + (p == d \;?\; 6 : 0) + \text{leap\_pen}(|d - p|, \text{tension\_q16}) + 4\,|d - \text{target\_deg}[t]|$$
  where $\text{leap\_pen}(\ell) = 3\ell$ for $\ell \le 2$ else $\ell \cdot (\text{tension\_q16} > 32768 \;?\; 5 : 9)$. Backtracking minimum-cost terminal state emits deterministic `midi_notes`.

## 15.4 Dual-Tier Non-ML Speech Stack & Optional `CommittedSurface` Edge-LLM Prose

1. **Primary Human Voice Tier — Non-ML Concatenative Unit-Selection (`ALG-TTS-UNITSELECT-v3`):**
   - When a consented/licensed `.islwevox` 48 kHz voice pack ($\ge 12\text{ hr}$ clean 48 kHz/24-bit source, $\ge 98\%$ reachable diphone coverage for `ProductionVoice` claims) is mounted, runs deterministic text normalization $\to$ stress lexicon + packed WFST G2P fallback (`CompiledFstV1`) $\to$ ToBI clause prosody (`L-H%`, `!H* L-L%`, `L* H-H%`) $\to$ Viterbi dynamic-programming unit selection minimizing target + spectral/phase join cost $\to$ pitch-synchronous TD-PSOLA (voiced) and WSOLA (`960`-sample window, unvoiced) adaptation, emitting natural human speech + exact phoneme/viseme lip-sync timestamps.
2. **Guaranteed Universal Fallback & Diegetic Creature Tier — Pure-`Q16.16` Unity-DC Klatt Formant Cascade (`ALG-TTS-KLATT-v3`):**
   - Always compiled into Ring 0 with zero external voice files (explicitly disclosed via `VoiceClaim::DiagnosticParametricFormant` rather than `ProductionVoice`): 5-formant unity-DC cascade (`a_q16 + b1_q16 - r2_q16 == 65536`), subglottal chest resonator (`165 Hz`), nasal pole/zero (`270 / 465 Hz`), 3-band consonant frication, alveolar flapping (`[ɾ]`), and Fant-LF glottal source. Serves automatically whenever no `.islwevox` pack is installed, renders procedural fictional-language chants/inscriptions, and powers **`Echo Stalker` uncanny voice-mimicry lures**.

### 15.4.1 Klatt Formant/Bandwidth Table, Fixed-Point Cascade & Bootstrap Lexicon

- **Formant & Bandwidth Table (`canonical_klatt_formant_table`, Hz `[F1, B1, F2, B2, F3, B3]`):**
  `AA:(720,92, 1090,105, 2440,145)` | `AE:(655,88, 1720,112, 2410,145)` | `AH:(590,88, 1220,108, 2390,145)` | `AO:(565,88, 845,95, 2410,145)` | `EH:(530,84, 1840,114, 2480,145)` | `ER:(480,88, 1345,108, 1685,132)` | `EY:(diphthong EH->IY)` | `IH:(395,80, 1985,114, 2555,150)` | `IY:(285,74, 2295,114, 3010,158)` | `OW:(diphthong AO->UW)` | `UW:(315,78, 870,94, 2240,135)` | `L:(365,88, 1060,115, 2660,155)` | `R:(415,88, 1280,115, 1625,138)` | `M:(260,110, 980,150, 2250,175)` | `N:(270,110, 1680,155, 2530,180)`. Plus parallel frication (`2,200–5,800 Hz`, 3-band bank `2,400 / 3,250 / 5,150 Hz`) and `25 ms` (`1,200`-sample) stop closure + burst (`P/T/K/B/D/G`) and `28 ms` intervocalic alveolar flapping (`[ɾ]`).
- **Fixed-Point Cascade & Lip Radiation (`<cmath>`-free):** Vocal-tract scaled `F4 = 3480/215`, `F5 = 4150/280`, pre-cascade chest `r_chest = 165/130`, nasal branch `r_np = 270/105` and `z_nz = 465/175`. `CascadeResonatorQ16` derives pure-integer `Q30` Taylor `exp_neg_q30_small`/`cos_q30_small` -> `Q28` (`a_q28 = 2^28 - b1_q28 + r2_q28`) -> `Q24` difference state while guaranteeing public `Q16.16` unity-DC `a_q16 + b1_q16 - r2_q16 == 65536`, followed by `y_out[n] = y_5[n] - mul_q16(62915LL, y_5[n-1])`.
- **Bootstrap Stress Lexicon (`744` Entries):** Existing Ring-0 code embeds a `744`-entry English ARPAbet stress lexicon (**provenance unconfirmed**) paired with morphological prefix/suffix rules; Phase 9 replaces and expands the lexicon via the pinned CMUdict source defined in §15.4.2.
3. **Optional Local Edge-LLM Surface Prose (`ISLWE_ENABLE_EDGE_LLM=ON`):** Confined strictly to read-only `Kappa_a`/`DocumentPlan` surface phrasing (`IGenerativeTextProvider`). Never mutates authoritative channels; validated against named-entity/date/number hallucination checks; immediately falls back to deterministic cultural grammar templates on timeout or absence; and once exposed to the player, persists its exact UTF-8 bytes as a `CommittedSurface` record so books never rewrite themselves on reload.

### 15.4.2 Pinned CMUdict G2P & Stress Lexicon Source (`third_party/data/cmudict/`, Phase 9)

To replace the provisional `744`-entry Ring-0 bootstrap table cleanly with fully traced licensing and full-vocabulary coverage:

- **Canonical Source & Licence:** Phase 9 commits the pinned upstream release/commit of **`cmusphinx/cmudict`** (`https://github.com/cmusphinx/cmudict`, newest stable master commit at Phase 9 integration) under `third_party/data/cmudict/` alongside its verbatim **`BSD-2-Clause` `LICENSE`** file, listed in `third_party/third_party.lock.toml` (`[[data_asset]]`) and `third_party/THIRD_PARTY_NOTICES.md` with exact UTF-8 `SHA-256`.
- **Offline Lexicon & WFST G2P Compilation:** `islwe_tablegen` / `islwe_assetc compile-fst` parses canonical CMUdict 39-phoneme ARPAbet entries with lexical stress markers (`0` unstressed, `1` primary, `2` secondary), strips alternative-variant suffixes only by explicit ordinal rule, emits a minimal perfect-hash / sorted prefix lookup table (`<= 4.5 MiB` packed) plus a deterministic rule/WFST fallback (`CompiledFstV1`) trained purely offline on CMUdict grapheme-to-phoneme alignments for out-of-vocabulary proper nouns and newly coined compound delver words (`>= 99%` accuracy on the frozen curated pronunciation corpus).
- **Determinism Invariant:** Lexicon compilation uses zero host locale calls; identical CMUdict input bytes yield bit-identical `CompiledFstV1` blobs across Windows x64, Linux x64, and Linux ARM64.

## 15.5 Crisp Multi-Script Vector Bidi Typography & Commercial UX (`L6_text`, `HudCanvas`)

- **Pipeline:** Validated UTF-8 NFC $\to$ first-party **UAX #9 Bidirectional Algorithm** (`P1–P3`, `X1–X10`, `W1–W7`, BD16 paired brackets `N0–N2`, `I1–I2`, `L1–L4` 18-pair bracket mirroring) $\to$ **HarfBuzz** OpenType shaping (full contextual Arabic joining, ligatures, kerning, and diacritic mark attachment) $\to$ **FreeType** vector SDF/grayscale rasterization from embedded permissive fonts into a dynamic `1024 × 1024` `VK_FORMAT_R8_UNORM` GPU glyph atlas (retaining the procedural `5×7` Latin + `8×12` Arabic stroke-grid rasterizer solely as an emergency zero-font boot diagnostic fallback).
- **Shipping `HudCanvas` & Accessibility:** Renders crisp resolution-independent UI (`1.0x–1.75x` scale) in `en`, `ar` (mirrored RTL layout), and `en-XA` (+35% expansion) across the full commercial application state machine (Boot capability check, Main Menu, New World Genesis with cancel, Save/Local-Branch-Conflict browser, In-Game diegetic HUD & multi-slice 3D radar, Rebindable Keyboard/Mouse/Gamepad controls, High-Contrast & Non-Color-Solely hazard icons, $\le 8\%$ flicker cap, and synchronous directional `[VOICE]`/`[ECHO]`/`[GAS]`/`[ROCK-STRESS]`/`[SURGE]` captions).

### 15.5.1 Developer-Only Immediate-Mode UI Deck (`ImmediateDeck`, `L7_tools_common` / `islwe_debug_deck`)

`islwe::ui::ImmediateDeck` is the self-contained immediate-mode GUI for `islwe_showcase`, `islwe_editor`, and visual `islwe_tests` fixtures. Its sources live physically under `libs/L7_tools_common/` (`debug_deck_include/`, `debug_deck_src/`) and build as the isolated dev-only static library target `islwe_debug_deck` (`ISLWE::debug_deck`), separate from Ring-0 `ISLWE::tools_common` (`include/`, `src/`) so `islwe_game` and `islwe_headless` link `tools_common` without ever linking or including `ImmediateDeck`. It depends strictly on pure-CPU `ISLWE::hud_canvas` (`HudCanvas`) and `ISLWE::text` with **zero `ISLWE::render_vk` dependency, zero Vulkan API calls (`vulkan.h`), and zero external IMGUI dependencies**, enforced at configure time by `cmake/VerifyLayering.cmake` (§2.2):

```cpp
namespace islwe::ui {
class ImmediateDeck {
public:
    void begin_frame(render::HudCanvas* canvas, float mouse_x, float mouse_y,
                     bool lmb_down, bool lmb_pressed);
    void begin_panel(std::string_view title, float x, float y, float w, float h);
    void end_panel();

    int  tab_bar(const std::vector<std::string_view>& tabs, int active_tab);
    bool button(std::string_view label, float w = 132.0f, float h = 24.0f);
    void same_line(float spacing = 8.0f);
    bool checkbox(std::string_view label, bool& value);
    bool slider_float(std::string_view label, float& value, float min_v, float max_v, float width = 200.0f);
    bool slider_int(std::string_view label, int& value, int min_v, int max_v, float width = 200.0f);
    bool combo_cycle(std::string_view label, int& index, const std::vector<std::string_view>& items);
    void text_line(std::string_view text, float r = 0.90f, float g = 0.92f, float b = 0.95f);
    void plot_lines(std::string_view label, const std::vector<float>& samples,
                    float w, float h, float r = 0.28f, float g = 0.88f, float b = 0.64f);
};
}
```

- **State & Layout Determinism Rules:** `begin_frame` resets widget ID counter `next_id_ = 1`, stores cursor `(mx_, my_, lmb_down_, lmb_pressed_)`, and clears `active_id_ = 0` whenever `!lmb_down_`. `slider_float`/`slider_int` latch `active_id_` on press inside widget bounds and map `(mx_ - track_x) / width` clamped to `[min_v, max_v]` cleanly on subsequent frames even if the cursor exits the track rect while `lmb_down_ == true`. All controls advance cursor `(cur_x_, cur_y_)` in deterministic widget-call order and honor `same_line(spacing)` for horizontal grouping.

### 15.5.2 Pinned Unicode 16.0.0 UCD Data & Embedded OFL-1.1 Noto Font Subsets (`L6_text`)

1. **Unicode 16.0.0 Character Database (`third_party/data/ucd-16.0.0/`, `Unicode-3.0` Licence):**
   - Phase 9 commits pinned Unicode **`16.0.0`** UCD tables under `third_party/data/ucd-16.0.0/` together with `UNICODE-3.0-LICENSE.txt`, recorded under `[[data_asset]]` in `third_party/third_party.lock.toml` and `third_party/THIRD_PARTY_NOTICES.md`.
   - **Codegen Inputs (`islwe_tablegen` $\to$ packed compact trie tables in `L6_text`):** `UnicodeData.txt`, `DerivedNormalizationProps.txt`, `CompositionExclusions.txt`, `DerivedBidiClass.txt`, `BidiBrackets.txt`, and `BidiMirroring.txt` (enabling first-party UTF-8 NFC normalization and full UAX #9 `P1–P3`, `X1–X10` incl. isolate embeddings, `W1–W7`, `N0–N2`, `I1–I2`, `L1–L4` across all assigned Unicode code points without linking `ICU4C`).
   - **Mandatory Conformance Test Vectors:** CI `islwe_tests` Gate 4 executes against the official Unicode `16.0.0` vectors (`100%` pass required once Phase 9 compiles the full UCD tables into `L6_text`; pre-Phase-9 `2.3.x` builds remain scoped to their documented script repertoire):
     - `BidiTest.txt` (Unicode 16.0.0, `770,241` vectors, `SHA-256 93e5eb9d88ca89dcf895f5576486a3363762ad2aa8f2db2fa56fe60cb82b9520`);
     - `BidiCharacterTest.txt` (Unicode 16.0.0, `91,707` vectors, `SHA-256 d04a51a90052dcd71c4e91ee5b3a9d973ee35c12406b5a99875ac8163c8f2804`);
     - `NormalizationTest.txt` (Unicode 16.0.0 NFC invariant assertions, SHA-256 locked on Phase 9 commit).

2. **Embedded SIL Open Font License (`OFL-1.1`) Glyph Subsets (`assets/fonts/`):**
   - Runtime text shaping `MUST NOT` depend on host OS system fonts. Phase 9 commits deterministic binary font subsets + verbatim `assets/fonts/OFL-1.1-LICENSE.txt` locked via SHA-256 in `third_party/third_party.lock.toml` (`[[data_asset]]`) and embedded into read-only `L6_text` memory buffers:

| Font Family (`assets/fonts/`) | SPDX Licence | Required Unicode Coverage Ranges | Mandatory OpenType Tables & Size Ceiling |
|---|---|---|---|
| `NotoSans-Regular.ttf`, `NotoSans-Bold.ttf` | `OFL-1.1` | Basic Latin & Latin-1 (`U+0020–U+00FF`), Latin Ext-A/B (`U+0100–U+024F`), Combining Diacritics (`U+0300–U+036F`), Greek & Cyrillic (`U+0370–U+052F`), Latin Ext Additional (`U+1E00–U+1EFF`), General Punctuation/Currency/Arrows/Operators/Geometric (`U+2000–U+20CF`, `U+2190–U+22FF`, `U+25A0–U+25FF`) | `cmap, head, hhea, hmtx, maxp, name, OS/2, post, glyf, loca` + `GSUB/GPOS` (`ccmp, liga, kern, mark, mkmk`); `<= 384 KiB` combined |
| `NotoNaskhArabic-Regular.ttf`, `NotoNaskhArabic-Bold.ttf` | `OFL-1.1` | Arabic (`U+0600–U+06FF`), Arabic Supplement (`U+0750–U+077F`), Arabic Ext-A (`U+08A0–U+08FF`), Presentation Forms-A/B (`U+FB50–U+FDFF`, `U+FE70–U+FEFF`), plus ASCII digits/punctuation (`U+0020–U+007E`) | Full Arabic positional & ligature GSUB/GPOS (`ccmp, init, medi, fina, isol, rlig, calt, liga, curs, kern, mark, mkmk`); `<= 256 KiB` combined |

   - Any glyph missing after NFC normalization selects the explicit `.notdef` tofu box of the subset font (`U+FFFD` replacement marker), never falling back silently to `5×7` bitmap strokes during normal UI operation.

### 15.5.3 Marks of Hits (`HudCanvas`)

- **Harm with a place:** A bite, a firedamp blast and a dart trap `MUST` leave a mark at the edge of the picture for `1 s`. It lies on the line from the middle of the picture to the source, `<= 15°` off, straight ahead being up, and turns with the view while it is shown. Falling rock comes from overhead and has its mark at the top edge. Hits from several sides show several marks. Cold, drowning, a fall and other harm without a place get none.
- **Shape and words:** Each of the four kinds `MUST` have a shape of its own, so that no mark depends on colour. With captions on, a line says kind and side in words (`Bitten, from the left`), in one of eight directions.

## 15.6 Platform Windowing, Input Mapping & Audio Device Contracts (`L6_platform`)

### 15.6.1 SDL3 Platform Contract & Canonical Input Mapping Table

- **Unified SDL3 Platform Layer (`L6_platform`):** Window creation, Per-Monitor DPI scaling, Vulkan `VkSurfaceKHR` creation (`SDL_Vulkan_CreateSurface`), raw relative mouse delta capture, keyboard events, and gamepad state/release tracking execute through `L6_platform`'s SDL3 adapter across Windows x64, Linux x64 (Wayland primary / XCB fallback), and Linux ARM64 POSIX hosts; clean headless/video-off bypass when `--offscreen` or `--no-gpu` (`video == false`).
- **Canonical Cross-Backend Input Mapping Table (`InputBindings`, JSON-remappable):**

| Logical Action | Canonical VK | SDL3 Scancode / Button | Default Gamepad (`GamepadButtonMap`) |
|---|---|---|---|
| Move (`W/A/S/D`) | `'W','A','S','D'` | `W/A/S/D` | Left Stick (`move_x/move_y`) |
| Jump / Ascend | `0x20` (`Space`) | `Space` | South (`A`/`Cross` -> `0x20`) |
| Crouch / Crawl | `'C'` / `0x11` (`Ctrl`) | `C` / `LCtrl` | East (`B`/`Circle` -> `'C'`) |
| Sprint | `0x10` (`Shift`) | `LShift` | Left Stick pressed |
| Interact / Pick up | `'E'` / MMB (`3`) | `E` / `SDL_BUTTON_MIDDLE` | West (`X`/`Square` -> `'E'`) |
| Lantern Toggle | `'L'` | `L` | North (`Y`/`Triangle`) & `LT >= 120/255` |
| Survey Hammer / Attack | `'H'` / LMB (`1`) | `H` / `SDL_BUTTON_LEFT` | `RB` & `RT >= 120/255` |
| Excavate Rock | `'R'` | `R` | `LB` -> `'R'` |
| Look Hold / Free-Fly | RMB (`2`) / `'F'` | `SDL_BUTTON_RIGHT` / `F` | Right Stick (`look_x/look_y`) |
| Radar Slice `[` / `]` | `0xDB` / `0xDD` | `[` / `]` | D-Pad down / up |
| Pause / Settings Menu | `0x1B` (`Esc`) | `Escape` | `Menu`/`Start` |
| Mouse Capture Toggle | `'M'` | `M` + `SDL_SetWindowRelativeMouseMode` | Right Stick (`look_x/look_y`) |

### 15.6.2 Queue-Paced Audio Device Contract & Hardware-Free Silent Mixing

- Lock-free SPSC queue-paced **`48,000 Hz` 2-channel interleaved `float32`** output over SDL3 audio stream callback (`256` stereo frames $= 5.333\text{ ms}$ DSP block, pulling until `queued_bytes >= 38,400` [`100 ms`] with zero heap allocations, locks, or frame-rate pitch coupling on the audio callback thread).
- **Graceful Hardware-Free Hosts:** When no physical audio endpoint exists (`audio_hardware_present == false` or `SDL_AUDIODEVICE_DEFAULT` null/dummy backend), the audio pump advances a deterministic synthetic `48 kHz` clock at `5.333 ms` / `256`-frame blocks and tracks `audio_underflows` on caller starvation without failing initialization or mutating authoritative hashes.

---

# Part 16 — `.islwe` V3/V2 Transactional Persistence, Local-Branch UX, Mod Security, 18-Scene (`S01`–`S18`) Oracles, Human QA & Raster-First Gates

## 16.1 `.islwe` V3 Crash-Safe Transactional Container & V2 Compatibility (`L4_persistence`)

### 16.1.1 192-Byte File Header (`FileHeaderV3`, Backward-Compatible with `FileHeaderV2`)

| Byte Offset | Size | Type | Field & Required Value |
|---|---|---|---|
| `0x000` | `8` | `uint8[8]` | Magic ASCII `"ISLWEWLD"` (`49 53 4C 57 45 57 4C 44`) |
| `0x008` | `4` | `uint32_le` | `container_version`: `3` for native V3 writers; readers `MUST` accept both `2` (legacy V2) and `3` |
| `0x00C` | `4` | `uint32_le` | `header_size` $= 192$ (`0x000000C0`) |
| `0x010` | `4` | `uint32_le` | `flags` (`bit 0 = MigratedFromV2`, `bit 1 = ForkedBranch`, default `0`) |
| `0x014` | `4` | `uint32_le` | `endian_marker` $= \text{0x01020304u}$ |
| `0x018` | `16` | `uint8[16]` | `world_id` (`StableId` `hi_le || lo_le`) |
| `0x028` | `16` | `uint8[16]` | `master_seed` (`Seed128`; derives `WorldKey` via `"ISLWE/MASTER-SEED-KEY/v1"`) |
| `0x038` | `32` | `uint8[32]` | `content_manifest_hash` (BLAKE3-256) |
| `0x058` | `32` | `uint8[32]` | `generator_bundle_hash` (BLAKE3-256 of the name of the generators that made the world, §16.1.3 item 8) |
| `0x078` | `8` | `uint64_le` | `superblock_a_offset` (`0` if unused) |
| `0x080` | `8` | `uint64_le` | `superblock_a_generation` |
| `0x088` | `8` | `uint64_le` | `superblock_b_offset` (`0` if unused) |
| `0x090` | `8` | `uint64_le` | `superblock_b_generation` |
| `0x098` | `32` | `uint8[32]` | Reserved — `MUST` be all `0x00` (non-zero rejected) |
| `0x0B8` | `4` | `uint32_le` | `header_crc32c` = `crc32c(bytes[0x000 .. 0x0B7])` |
| `0x0BC` | `4` | `uint32_le` | Reserved trailer — `MUST` be `0x00000000` |

### 16.1.2 64-Byte Framed Record Header (`RecordHeaderV3`, 8-Byte Aligned)

| Byte Offset | Size | Type | Field & Exact Enumerated Values |
|---|---|---|---|
| `0x00` | `4` | `uint32_le` | `record_magic`: `0x33525749u` (`"IWR3"`) in V3 containers; `0x32525749u` (`"IWR2"`) accepted when reading `container_version == 2` |
| `0x04` | `2` | `uint16_le` | `record_type`: `1 = TxBegin`, `2 = Segment`, `3 = TxCommit`, `4 = Directory`, `5 = Superblock`, `6 = Tombstone`, **`7 = EventStubRecord`**, **`8 = FluxLedgerRecord`** |
| `0x06` | `2` | `uint16_le` | `header_bytes` $= 64$ |
| `0x08` | `4` | `uint32_le` | `schema_version` (`1` for V2 records; `1` or `3` per record schema) |
| `0x0C` | `4` | `uint32_le` | `flags` (`bit 0 = SafeToSkip`) |
| `0x10` | `8` | `uint64_le` | `record_sequence` ($1, 2, 3, \dots$) |
| `0x18` | `8` | `uint64_le` | `payload_bytes` (stored compressed byte length) |
| `0x20` | `8` | `uint64_le` | `raw_bytes` (uncompressed byte length) |
| `0x28` | `4` | `uint32_le` | `codec_id`: `0 = None`, `1 = LzBlock`, `2 = FramedLzBlock`, `3 = ZstdFrame` |
| `0x2C` | `4` | `uint32_le` | `payload_crc32c` = `crc32c(stored_payload)` |
| `0x30` | `16` | `uint8[16]` | `payload_blake3_prefix16` = `blake3_hash(stored_payload)[0..15]` |

### 16.1.3 Directory, Superblock, `124-Byte` `EventStub`, `56-Byte`-Header `UPGX` `FluxLedger`, Local Branches & V2 Migration

1. **116-Byte `DirectoryEntryV3` & `segment_type` Registry:**
   - `Directory` payload: `u32_le entry_count` ($\le 262{,}144$) + `entry_count × 116-byte` `DirectoryEntryV3` records (`0x00 segment_type(u32)` | `0x04 scope_id(16B)` | `0x14 logical_sequence(u64)` | `0x1C record_offset(u64)` | `0x24 record_length(u64)` | `0x2C payload_hash(32B)` | `0x4C state_class(u8)` | `0x4D pad[3]=0` | `0x50 flags(u32)` | `0x54 semantic_hash(32B)`).
   - **Complete `segment_type` Enumeration:**
     `1 = EventArchive`, `2 = DeltaArchive`, `3 = Checkpoint` (`WLD5` native V3; `WLD3`/`WLD4` V2 import), `4 = DerivedCache`, `5 = PhysicalProjection`, `6 = Provenance`, `7 = MigrationEpoch`, `8 = AutosaveMarker`, `9 = RuleConfig`, `10 = PlayerState` (`PLS4` native V3 [`120 kHz` ticks, `mK`]; `PLS1`/`PLS2`/`PLS3` V2 import), **`11 = FluxLedgerArchive` (`UPGX` 86-byte `FluxReceipt` batches)**, **`12 = EventStubArchive` (compacted `EventStub` summary anchors)**, **`13 = Population` (creatures, things and heaps of loose rock, item 6)**, **`14 = PlayMoment` (what the next step of the game needs besides, item 7)**.

2. **Exact `124-Byte`-Base `EventStub` Wire Layout (`record_type = 7` / `segment_type = 12`):**
   - Payload begins with `u32_le stub_count`, followed by `stub_count` variable-length little-endian `EventStub` records:
     `world_id(16B) || branch_id(16B) || original_event_seq(u64: 8B) || event_type(u16: 2B) || reserved(u16=0: 2B) || semantic_tick_v3(i64: 8B) || scope_id(16B) || summary_anchor_id(16B) || compacted_range_blake3(32B) || parent_count(u32: 4B) || parent_event_seqs(8B * parent_count) || live_ref_count(u32: 4B) || live_object_ids(16B * live_ref_count)` (**exact `124 + 8 * parent_count + 16 * live_ref_count` bytes per stub**; $16+16+8+2+2+8+16+16+32+4+4 = 124\text{ bytes}$).

3. **Exact `56-Byte`-Header `UPGX` `FluxLedger` Framing (`record_type = 8` / `segment_type = 11`):**
   - Payload consists of one complete **56-byte `UPGX` header** (§4.2: `"UPGX"(4B) || u16 major(3) || u16 minor(0) || u32 record_kind(1) || u32 flags(0) || u64 payload_bytes || 32B blake3_hash(payload)`) followed by `u64_le receipt_count` and `receipt_count × 86-byte` packed little-endian `FluxReceipt` records (`56 + 8 + 86 * receipt_count` raw bytes total). Both `L3_world` transaction logs and `L4_persistence` `.islwe` segment readers validate the identical 56-byte envelope before deserializing receipts.

4. **128-Byte `SuperblockPayloadV3`, 7-Phase Atomic Commit & Torn-Header Reverse-Scan Recovery:**
   - **`SuperblockPayloadV3` (Exact `128` Bytes):**
     `0x00 generation(u64)` | `0x08 committed_tx_seq(u64)` | `0x10 committed_tx_hash(32B)` | `0x30 directory_record_offset(u64)` | `0x38 directory_hash(32B)` | `0x58 prev_superblock_offset(u64)` | `0x60 world_checkpoint_hash(32B)` ($8+8+32+8+32+8+32 = 128\text{ B}$).
   - `world_checkpoint_hash` hashes `u64_le(canonical_count)` followed by every non-`Derivable` and non-`Presentation` directory entry sorted by `(segment_type, memcmp(scope_id, 16), logical_sequence)` using the exact `65`-byte little-endian per-entry layout verified in `islwe_persistence/src/container_v2.cpp`: `segment_type(4B u32_le) || scope_id(16B) || logical_sequence(8B u64_le) || state_class(1B u8) || flags(4B u32_le) || semantic_hash(32B)` (`4 + 16 + 8 + 1 + 4 + 32 = 65` bytes), so `drop_derivable_caches()` and `SaveContainer::compact()` preserve `world_checkpoint_hash` bit-for-bit.
   - **7-Phase Atomic Transaction Protocol:**
     1. Append `TxBegin` (`116 B`: `tx_seq(u64) || op_count(u64) || "IWID"(u32) || world_id(16B) || master_seed(16B) || content_manifest_hash(32B) || generator_bundle_hash(32B)`);
     2. Append `Segment`, `Tombstone`, `EventStubRecord`, and/or `FluxLedgerRecord` frames;
     3. Append `TxCommit` (`40 B`: `tx_seq(u64) || tx_hash(32B)`);
     4. Append updated `Directory`;
     5. Append 128-byte `Superblock`;
     6. Issue durable `fsync` / `_commit` (`FlushFileBuffers` on Windows) on the appended log tail;
     7. Update the alternating `FileHeaderV3` superblock slot (`A` or `B`) with fresh `header_crc32c` and issue final `fsync`.
   - **Automatic Reverse-Scan Recovery:** If `FileHeaderV3` is torn or both header superblock pointers fail validation, the normal loader scans backward on 8-byte alignment from EOF within `ParserLimits`, locates the highest-generation valid `"IWR3"`/`"IWR2"` `Superblock` whose `Directory` and `TxCommit` chain validate, authenticates `world_id`/`master_seed` from `TxBegin`/`RuleConfig`, and recovers the last committed world state without requiring an external repair utility.

5. **Non-Destructive Legacy V2 $\to$ V3 Save Migration Protocol (`MigratedFromV2`):**
   - **`"V2"` Definition:** `"V2"` means saves and worlds produced by this repository's `2.x` releases (`container_version == 2`, `"IWR2"` records, `WLD3`/`WLD4` checkpoints, `PLS1`/`PLS2`/`PLS3` player state). The `2.3.3` generators (`default_generator_bundle_hash() == blake3_hash("ISLWE/GENERATOR-BUNDLE/v2.3.1|geology=6|sdf=v2|surfacenets=qef|checkpoint=WLD4")`) are frozen as the pinned V2 generator bundle for migrated V2 worlds.
   - When opening a `.islwe` V2 container:
     1. Preserve `master_seed` and `WorldKey` (`"ISLWE/MASTER-SEED-KEY/v1"`).
     2. Pin the world's procedural baseline to the frozen V2 `generator_bundle_hash` recorded in the V2 container and fork into a new V3 save file `<name>.v3.islwe` with `flags |= 1u` (`MigratedFromV2`), never overwriting the V2 source file in place.
     3. Convert every persisted V2 `1 ms` timestamp and duration to `120 kHz` ticks via `ticks_v3 = checked_mul_i64(ticks_v2_ms, 120LL)`.
     4. Invert every persisted V2 void-negative `SdfEditDelta` and modified quantized SDF brick sample to V3 solid-negative convention via $d_{\text{v3}} = -d_{\text{v2}}$ (checked against `INT16_MIN` saturation to `+32767`).
     5. Append a `MigrationEpoch` segment (`segment_type = 7`) recording pre/post semantic hashes.

6. **`Population` (`segment_type = 13`, `"PPL1"`) — Creatures, Things & Heaps of Loose Rock:**
   - **What it holds:** Of each creature and thing that differs from what the plan of its chunk makes, the members that can change: place, speed and turn, health, goal and way, what it perceived, the swing of its attack, whether it is dead, broken or in use. And each heap of rock that came down. Everything else is as the plan makes it. The records are kept by the chunk (`ChunkCoord3D`) that the creature or thing comes from. A chunk that is no longer streamed stays in the form in which the save holds it, together with its `BLAKE3`, so that neither the hash of the world nor a save has to go through it again.
   - **Form:** The `BLAKE3` of the raw payload of the `Checkpoint` that it belongs to (`32 B`), then `"PPL1"`, the count of chunks, and for each chunk in the order of `(x, y, z)` its coordinates as differences from those of the chunk before, the count of its bytes, and these bytes: the creatures in the order of their `StableId`, then the things in the order of their ids. Ids are drawn by lot, so several in a chunk can have the same one; when one of these differs, all of them are written, in the order in which the plan makes them. The heaps follow in the order in which they fell. Whole numbers are written in groups of seven bits, the lowest first and without zeros in front, signed ones doubled, and inverted when negative; places in `mm` from the corner of their chunk, all measures that are not whole in steps of $2^{-40}$ of their unit. A byte in front of every eight members marks those that differ from their usual value, and only these are written. So a population has exactly one form, and a reader `MUST` refuse every other.
   - **The `Checkpoint` that it belongs to:** The segment is flagged `SafeToSkip`. A version before `3.6.0` opens the save with creatures and things as their plans make them, and keeps the segment when it saves again. A reader therefore takes the segment only if the hash at its start is that of the `Checkpoint` that it has read; otherwise, and in a save without the segment, creatures and things are as their plans make them.
   - **Never at the cost of the world:** A writer reads the population back before it saves. If it cannot, or if it does not fit into one record, it saves the world with an empty one.
   - **Hash of the world:** After all other channels `compute_authoritative_hash()` takes in one `BLAKE3` over the coordinates and the `BLAKE3` of each chunk, and over the heaps; if there is nothing to store, it takes in nothing.

7. **`PlayMoment` (`segment_type = 14`, `"PMT1"`) — What the Next Step of the Game Needs Besides:**
   - **Rule:** A game that is saved and loaded `MUST` go on exactly as one that was not, step for step, as long as the same commands follow: the same places, turns, health and goals of all creatures and things, and the same hash of the world. This holds from the first step after loading, in the middle of a fight too.
   - **What it holds:** All that a step reads and that is neither in the `Checkpoint` nor in `PlayerState` nor in the `Population`: the speed, posture, breath, blow and hit marks of the player down to the last bit; the number of the step, by which creatures take turns to listen; the last sounds that the player made; what was thrown and still flies; for each fall of rock (§9.3.2) that has not become a heap, the id of the collapse, the number of steps since the rock broke off, and the ids and levels of its pieces, whose places follow from that number; how far each gate has moved (which locks and gates are open is in `Dcal`, and the height of water follows from its volume in `Hcal`: each has that one owner); the tiles of the walkable ground that creatures know (§12.3.1), and which of them were being drawn and when they are due; the chunks whose creatures and things are there, and those whose turn is still to come and when; the chunks that wait to join the world, and the passages, layers of rock and echoes of those that joined.
   - **Form:** The `BLAKE3` of the raw payload of the `Checkpoint` that it belongs to (`32 B`), then `"PMT1"`, then the members in a fixed order, written as in item 6. A writer first brings the game into the state in which a reader takes it up: it begins a tile that was being drawn anew when its ground has changed since, and lets all digging that waits join the world. A fall that has lasted for more than `2,400` steps is left out and begins anew after loading; none lasts nearly as long.
   - **Derivable, and never needed:** Its `state_class` is `Derivable` and it is flagged `SafeToSkip`, so it is not part of `world_checkpoint_hash`. A reader `MUST` refuse a moment that is not in this form, that names a place, chunk, corner or level that cannot be, or that belongs to another `Checkpoint`. It then opens the save without it: the player stands in the same place, creatures and things are as the `Population` has them, and the rest is worked out anew within the first seconds. The same holds for a save of an earlier version.

8. **The Generators of a World:**
   - **Rule:** A world is made by one set of generators, and keeps it for good: its rock, passages, places and things, where nobody changed them, are those that the version showed which made the world. Each save writes the same `generator_bundle_hash` again, also one that a later version writes. A program `MUST NOT` go on with a world by other generators than those which made it.
   - **Names:** The hash is the `BLAKE3` of one of these ASCII names. A version that changes what a new world is made of adds a name; a version that does not, keeps the last one.

     | Worlds | Name | `generator_epoch` of the `Checkpoint` |
     |---|---|---|
     | converted from `"V2"` (item 5) | `ISLWE/GENERATOR-BUNDLE/v2.3.1\|geology=6\|sdf=v2\|surfacenets=qef\|checkpoint=WLD4` | `2` |
     | made by a version from `3.0.0` to `3.6.0` | `ISLWE/GENERATOR-BUNDLE/v3.0.0\|geology=6\|sdf=v3-solid-neg\|ticks=120khz\|checkpoint=WLD5` | `3`, in the first of them `2` |
     | made by `3.7.0` | `ISLWE/GENERATOR-BUNDLE/v3.7.0\|geology=6\|sdf=v3-solid-neg\|ticks=120khz\|checkpoint=WLD5` | `4` |

   - **Agreement:** `generator_bundle_hash` and `generator_epoch` say the same thing twice. A save in which they contradict each other is damaged, and a reader `MUST` refuse it.
   - **A name that the program does not know:** Opening `MUST` fail with `FailureKind::SchemaMismatch` and the code `"E_UNKNOWN_GENERATOR"`, the player is told that a later version made the world, and nothing is written to the file. This holds for every program, the command-line tools as well.

### 16.1.4 Verbatim Ring-0 `LzBlock` (`codec_id = 1`), `FramedLzBlock` (`codec_id = 2`) & `ZstdFrame` (`codec_id = 3`)

`ParserLimits` defaults to `{ max_file_bytes = 16 GiB, max_record_raw_bytes = 64 MiB, max_tx_raw_bytes = 256 MiB, max_decompression_ratio = 64, max_directory_entries = 262,144 }` and is enforced strictly *before* memory allocation across all codecs:

```cpp
namespace islwe::persistence {

struct ParserLimits {
    std::uint64_t max_file_bytes{16ull << 30};
    std::size_t   max_record_raw_bytes{64u << 20};
    std::size_t   max_tx_raw_bytes{256u << 20};
    std::uint32_t max_decompression_ratio{64u};
    std::uint32_t max_directory_entries{262'144u};
};

inline constexpr std::size_t kLzBlockMaxMatchLen = 180u;

inline std::vector<std::uint8_t> lz_block_compress(std::span<const std::uint8_t> raw) {
    std::vector<std::uint8_t> out;
    if (raw.empty()) return out;
    std::array<std::int32_t, 4096> htab;
    htab.fill(-1);
    auto append_ext = [&](std::size_t rem) {
        while (rem >= 255u) { out.push_back(255u); rem -= 255u; }
        out.push_back(static_cast<std::uint8_t>(rem));
    };
    std::size_t anchor = 0, pos = 0;
    while (pos + 4u <= raw.size()) {
        const std::uint32_t w = static_cast<std::uint32_t>(raw[pos])
            | (static_cast<std::uint32_t>(raw[pos + 1u]) << 8)
            | (static_cast<std::uint32_t>(raw[pos + 2u]) << 16)
            | (static_cast<std::uint32_t>(raw[pos + 3u]) << 24);
        const std::uint32_t h = (w * 2654435761u) >> 20;
        const std::int32_t ref = htab[h];
        htab[h] = static_cast<std::int32_t>(pos);
        if (ref >= 0 && (pos - static_cast<std::size_t>(ref)) <= 65535u &&
            std::memcmp(raw.data() + ref, raw.data() + pos, 4u) == 0)
        {
            const std::size_t lit_len = pos - anchor;
            const std::size_t offset  = pos - static_cast<std::size_t>(ref);
            std::size_t mlen = 4u;
            while (mlen < kLzBlockMaxMatchLen && pos + mlen < raw.size() &&
                   raw[static_cast<std::size_t>(ref) + mlen] == raw[pos + mlen]) {
                ++mlen;
            }
            const auto t_lit = static_cast<std::uint8_t>(std::min<std::size_t>(lit_len, 15u));
            const auto t_mat = static_cast<std::uint8_t>(std::min<std::size_t>(mlen - 4u, 15u));
            out.push_back(static_cast<std::uint8_t>((t_lit << 4) | t_mat));
            if (lit_len >= 15u) append_ext(lit_len - 15u);
            out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor),
                       raw.begin() + static_cast<std::ptrdiff_t>(pos));
            out.push_back(static_cast<std::uint8_t>(offset & 0xFFu));
            out.push_back(static_cast<std::uint8_t>((offset >> 8) & 0xFFu));
            if (mlen - 4u >= 15u) append_ext((mlen - 4u) - 15u);
            pos += mlen;
            anchor = pos;
        } else {
            ++pos;
        }
    }
    const std::size_t tail_len = raw.size() - anchor;
    out.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(tail_len, 15u) << 4));
    if (tail_len >= 15u) append_ext(tail_len - 15u);
    out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor), raw.end());
    return out;
}

inline Result<std::vector<std::uint8_t>> lz_block_decompress(
    std::span<const std::uint8_t> src, std::size_t raw_bytes, const ParserLimits& limits = {})
{
    if (raw_bytes > limits.max_record_raw_bytes)
        return std::unexpected(Error{FailureKind::ParserBound, "LZ_RAW_LIMIT", "raw_bytes exceeds max_record_raw_bytes"});
    if (raw_bytes == 0u) {
        if (!src.empty()) return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_NONEMPTY_ZERO", "non-empty src for zero raw_bytes"});
        return std::vector<std::uint8_t>{};
    }
    if (src.empty())
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_EMPTY_SRC", "empty compressed payload"});
    if (limits.max_decompression_ratio > 0u) {
        const std::size_t ratio = limits.max_decompression_ratio;
        const std::size_t max_allowed = (src.size() > std::numeric_limits<std::size_t>::max() / ratio)
                                            ? std::numeric_limits<std::size_t>::max()
                                            : (src.size() * ratio);
        if (raw_bytes > max_allowed)
            return std::unexpected(Error{FailureKind::ParserBound, "LZ_RATIO_BOMB", "decompression ratio limit exceeded"});
    }
    std::vector<std::uint8_t> out;
    out.reserve(raw_bytes);
    std::size_t pos = 0u;
    while (pos < src.size()) {
        const std::uint8_t token = src[pos++];
        std::size_t lit_len = token >> 4;
        if (lit_len == 15u) {
            std::uint8_t b = 0u;
            do {
                if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_LIT_EOF", "truncated literal length"});
                b = src[pos++];
                if (lit_len > raw_bytes - out.size() || b > raw_bytes - out.size() - lit_len)
                    return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_LIT_OVERFLOW", "literal length overflow"});
                lit_len += b;
            } while (b == 255u);
        }
        if (lit_len > src.size() - pos || lit_len > raw_bytes - out.size())
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_LIT_BOUNDS", "literal exceeds buffer"});
        out.insert(out.end(), src.begin() + static_cast<std::ptrdiff_t>(pos),
                   src.begin() + static_cast<std::ptrdiff_t>(pos + lit_len));
        pos += lit_len;
        if (pos == src.size()) break;
        if (src.size() - pos < 2u) return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_OFF_EOF", "truncated match offset"});
        const std::size_t offset = static_cast<std::size_t>(src[pos]) | (static_cast<std::size_t>(src[pos + 1u]) << 8);
        pos += 2u;
        if (offset == 0u || offset > out.size())
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_BAD_OFFSET", "invalid back-reference offset"});
        std::size_t mlen = 4u + (token & 0x0Fu);
        if ((token & 0x0Fu) == 15u) {
            std::uint8_t b = 0u;
            do {
                if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_MAT_EOF", "truncated match length"});
                b = src[pos++];
                if (mlen > raw_bytes - out.size() || b > raw_bytes - out.size() - mlen)
                    return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_MAT_OVERFLOW", "match length overflow"});
                mlen += b;
            } while (b == 255u);
        }
        if (mlen > raw_bytes - out.size())
            return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_MAT_BOUNDS", "match exceeds raw_bytes"});
        for (std::size_t i = 0u; i < mlen; ++i) out.push_back(out[out.size() - offset]);
    }
    if (out.size() != raw_bytes)
        return std::unexpected(Error{FailureKind::ChecksumMismatch, "LZ_SIZE_MISMATCH", "output byte count mismatch"});
    return out;
}

} // namespace islwe::persistence
```

- **`FramedLzBlock` (`codec_id = 2`):** Appends `encode_u32_le(crc32c(raw))` to `lz_block_compress(raw)` (falling back to `codec_id = 0` `None` if compressed ratio would exceed `max_decompression_ratio = 64`), and verifies `crc32c(decompressed) == footer_crc32c` on read.
- **`ZstdFrame` (`codec_id = 3`):** Compresses durable `Checkpoint` and `EventArchive` segments via vendored `zstd` (`level = 6`, window capped at `8 MiB`), enforcing `ZSTD_getFrameContentSize(src) == raw_bytes` and `ParserLimits` before allocation.

### 16.1.5 Deterministic Session Replay Container (`ISLWE-REPLAY-V4`)

`ISLWE-REPLAY-V4` is the deterministic, BLAKE3-checksummed authoritative command-and-checkpoint container emitted by `islwe_headless record` and `islwe_game --record-replay` and verified fail-closed by `islwe_headless replay --file` and `islwe_game --replay-file`:

- **Scope & Integrity Honesty:** `ISLWE-REPLAY-V4` records authoritative simulation commands and periodic world-state checkpoints (never raw per-frame OS input polling). `session_blake3` is an **unkeyed `BLAKE3-256` integrity checksum** detecting accidental file corruption or editing—never a public-key or HMAC signature.
- **Two Kinds of Replay:** A replay of a **played game** begins with the save that the game began with, repeats the commands of the player in the world in which one plays, has all its creatures, things and heaps of loose rock, and ends in the same `world_checkpoint_hash`. A replay that begins with `run_world_genesis` and has none of them is a **test of the simulation** and is called that wherever it is offered; each `state_hash` and the `expected_final_hash` of it are those of the world without them.
- **What This Version Holds:** The envelope, the commands and the procedure below are those of the test of the simulation. A replay of a played game needs a version of its own, which also names the `world_checkpoint_hash` of the save that it begins with and holds what each step of the game reads from the player. Until that version is there, a program `MUST NOT` call a file of this version a replay of a played game.
- **Canonical JSON Envelope (§3.6.2 Sorted Keys, No Extraneous Whitespace, Trailing `\n`):**

```json
{
  "payload": {
    "checkpoints": [
      { "at_tick": 18000, "state_hash": "<64-hex BLAKE3>" }
    ],
    "commands": [
      {
        "arg0": 16384, "arg1": 12320, "arg2": 15200, "arg3": 6029568,
        "at_tick": 6000, "cx": 0, "cy": 0, "cz": 0,
        "tag": "GAS", "type": "player_state"
      }
    ],
    "end_tick": 72000,
    "expected_final_hash": "<64-hex BLAKE3>",
    "fixed_step_ticks": 6000,
    "format": "ISLWE-REPLAY-V4",
    "gameplay_hash": "<64-hex BLAKE3>",
    "history_years": 200,
    "identity_hash": "<64-hex BLAKE3>",
    "master_seed_hex": "<32-hex 128-bit Seed128>",
    "preset_id": "default"
  },
  "session_blake3": "<64-hex BLAKE3 of canonical JSON of payload>"
}
```

- **`payload` Schema:** `format` == `"ISLWE-REPLAY-V4"`, and `"ISLWE-REPLAY-V2"` and `"ISLWE-REPLAY-V3"` are refused with a message that names the version of the file; `master_seed_hex` (`32` lowercase hex chars); `preset_id`; `history_years` (`1..5000`); `fixed_step_ticks` (`120..1,200,000` at `120 kHz`, default `6,000` = `50 ms`); `end_tick` (`120 kHz` final `Omega.now.ticks`); `identity_hash`; `gameplay_hash`; `expected_final_hash` (`World::compute_authoritative_hash()` without creatures, things and heaps at `end_tick`); chronological `commands[]`; optional `checkpoints[]` (`0 <= at_tick <= end_tick`).
- **Command Schema (`commands[]`):** Each entry carries integer `at_tick` (`120 kHz`), `arg0..arg3`, `cx`, `cy`, `cz`, string `type`, and optional non-empty `tag`:

| `type` | `arg0` | `arg1` | `arg2` | `arg3` | `cx, cy, cz` | `tag` | Authoritative Effect |
|---|---|---|---|---|---|---|---|
| `"craft"` | `hold_idx` | `recipe_id` | `0` | `0` | `0` | unused | Executes mass-balanced `recipe_id` at `hold_idx` |
| `"sluice"` | `conduit_idx` | `aperture_u16` (`0..65535`) | `0` | `0` | `0` | unused | Sets conduit aperture and commits `Dcal.sluice_apertures` |
| `"excavate"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `radius_mm` (`128..8000`) | target chunk | unused | Appends `CarveSphere` `SdfEditDelta` (`D > 0` void carve) in `Dcal` |
| `"blaze"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `0` | target chunk | label (default `"ARROW_N"`) | Appends `ChalkBlaze` marker with `StableId` in `Dcal` |
| `"player_state"` | `x_mm` | `y_mm` | `z_mm` | `posture \| (lantern_lit<<8) \| (hp<<16)` | chunk | unused | Updates authoritative `EntityKind::Player` in `E` |
| `"surge"` | `chamber_idx` | `cell_x` | `cell_z` | `volume_mL` | target chunk | unused | Injects conserved `FlashFloodGrid` surge impulse (`Hcal`) |
| `"trap_expedition"` | `expedition_idx` | `0` | `0` | `0` | `0` | unused | Flags expedition charter as overdue/trapped (`Sigma`) |
| `"place_shoring"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `support_mm` (`100..4000`) | target chunk | unused | Installs timber shoring post in `Rho` (`+0.60` `SF` contribution) |
| `"hammer_tap"` | `local_x_mm` | `local_y_mm` | `local_z_mm` | `dir_oct_packed` | target chunk | unused | Triggers deterministic `Psi` echolocation/drumminess probe |
| `"toggle_beacon"` | `enable_flag` (`0\|1`) | `0` | `0` | `0` | `0` | unused | Recomputes explored-only return beacon route in $\Kappa$ |

- **Fail-Closed Verification Procedure (`run_verified_replay`):** (1) Validate `blake3_hash(payload.to_canonical_json()) == session_blake3`, returning `FailureKind::ChecksumFailure` on mismatch; (2) Verify `resolve_rule_stack(preset_id, master_seed)` matches both `identity_hash` and `gameplay_hash` (`SchemaFailure` otherwise); (3) Run `World::create` + `run_world_genesis(w, history_years)`; (4) Stably sort `checkpoints[]` by `at_tick`, advance via `ClockSession::advance_replay_to(w, cp.at_tick)`, and assert exact `compute_authoritative_hash()` match at each checkpoint; (5) Advance to `end_tick` and assert exact `expected_final_hash` match (`DeterminismFailure` on any bit mismatch).

## 16.2 Local Save-Branch Conflict UX, `.islwepak` Mod Sandboxing & Integrated Tooling

1. **Non-Merging Local Save-Branch Conflict Policy (Zero Network Service):**
   - Save branches are strictly **local `.islwe` files on disk** (for example, a copied save or a file synced externally by the user); the engine includes **no built-in network or cloud synchronization service**.
   - World histories are causal append-only event ledgers, never field-mergeable documents. When two local branch files diverge from common ancestor $S_0$ ($S_A = S_0 + \Theta_A$, $S_B = S_0 + \Theta_B$), `SaveContainer` detects the `BranchId` / `committed_tx_hash` split and presents three explicit user choices: **`Keep Primary Local Branch`**, **`Keep Incoming File Branch`**, or **`Keep Both as Distinct Local Save Branches`** (minting a fresh `BranchId` while sharing `WorldId` and `Seed128`). Silent automatic field or event merging of divergent authoritative timelines is **prohibited**.
2. **Untrusted `.islwepak` Mod Security Boundary & Supply-Chain Provenance:**
   - Baseline mods are data/schema packages mounted in deterministic `(explicit_load_rank ASC, package_id_utf8 ASC)` order and recorded in the save's `content_manifest_hash`.
   - The `.islwepak` loader `MUST` reject absolute paths, `..` traversal, drive-relative/UNC/device names, case-insensitive path collisions, symlinks/hardlinks, decompression bombs (`> 64:1` or `> 64 MiB`), nested archives, unvalidated raw SPIR-V shaders, and native executable binaries (`.dll`, `.so`, `.dylib`, `.exe`).
   - Release builds emit `build_manifest.json`, an SPDX/CycloneDX SBOM derived from `third_party.lock.toml`, detached debug symbols, and a privacy-redacted `islwe_support_bundle` exporter (excluding user saves and OS usernames unless opted in).
3. **Integrated Vulkan Applications & Loopback NDJSON QA Server:**
   - **`islwe_game`:** Shipping playable subterranean world (links `HudCanvas` only; never `ImmediateDeck`), supporting `127.0.0.1` `--input-listen [port]` (`64 KiB` line cap, canonical NDJSON commands `move`, `look`, `stance`, `pause`, `hammer_tap`, `sluice`, `interact`, `blaze`, `status`) and `ISLWE-REPLAY-V4` deterministic replay verification.
   - **`islwe_showcase`:** Integrated Vulkan 6-tab visual, Cluster-DAG/SVT, ReSTIR/DDGI/PT lighting, Jolt/APIC physics, 48 kHz FDN/HRTF audio, and Unit-Selection/Klatt/Bidi QA workbench.
   - **`islwe_editor`:** Integrated Vulkan 3D causal world inspector exposing live *"Why Does This Exist?"* (`Theta`/`Gcal`/`SdfGraph` causal trees), *"Where Did This Come From?"* (`ProvenanceRecord`), *"What Does This NPC Know?"* ($\Kappa_a$ vs. $\Theta$), and *"What Is Simulated Here?"* (`Rcal`/`F0–F3`/`Hcal`/`Rho`) queries + reversible `Dcal` editing.
   - **CLI Suite (`exit 0` pass, `1` runtime/IO error, `2` validation/arg failure):** `islwe_headless`, `islwe_worldtool`, `islwe_mediagen` (including `U-CINE` offline 4K HDR EXR/AV1 + 48 kHz binaural export from immutable snapshots), `islwe_assetc`, and `islwe_bench`.

### 16.2.1 Loopback NDJSON QA Server Protocol (`--input-listen [port]`)

- **Binding & Transport Limits:** Binds strictly to `127.0.0.1` (`SO_EXCLUSIVEADDRUSE` on Windows; `MSG_NOSIGNAL` on Linux; default port `19777`, valid CLI port `1..65535`). Accepts one active client at a time with automatic reconnect recovery on close/`RST` and rejects lines exceeding `65,536` bytes (`64 KiB` cap).
- **Request/Reply Contract (`runtime::dispatch_qa_command`):** Accepts `{"op":"move","dx":i64,"dy":i64,"dz":i64}` (`[-32768, +32768] mm`), `{"op":"look","dyaw_mrad":i64,"dpitch_mrad":i64}` (`pitch in [-1.42, +1.42] rad`), `{"op":"stance","mode":"walk|crouch|crawl"}`, `{"op":"pause"}`, `{"op":"hammer_tap"}`, `{"op":"sluice"}`, `{"op":"interact"}`, `{"op":"blaze"}`, and `{"op":"status"}`. Valid commands emit canonical JSON containing `ok:true, op, cx, cy, cz, lx_mm, ly_mm, lz_mm, yaw_mrad, tick, paused, stance, hp, entities` plus op fields (`hammer_echo_mm`, `hollow_behind`, `sluice_toggled`, `interacted`, `blaze_placed`); malformed/unknown ops fail closed with `{"ok":false,"error":"invalid_ndjson"|"unknown_op"}`.

### 16.2.2 Per-Application CLI Flag & Exit-Code Contracts

All 8 shipping/tool executables enforce uniform exit codes (`0` = success, `1` = runtime/IO error, `2` = invalid CLI args/schema/verification failure) and support `--help` (exits `0`), `--version`, and `--seed <32-hex128|u64>`:
- **`islwe_game`:** `--play [--windowed] [--offscreen] [--no-gpu] [--new] [--world <path.islwe>] [--preset <stack_id>] [--bindings <keymap.json>] [--ui-scale <1.0..1.75>] [--locale <en|ar|en-XA>] [--flicker-cap <0..8>] [--toggle-crouch] [--toggle-sprint] [--toggle-climb] [--natural-voice] [--threads <1..64>] [--record-replay <out.replay.json>] [--input-listen [port]]`; plus `--replay-file <in.replay.json>`, `--smoke`, `--determinism-check [--threads N]`, `--verify-budgets [--frames N] [--threads N]`, `--hash-geometry`, `--inspect-presentation [--screenshot <out>]`, `--slice [--chunk X Z | --chunk3 X Y Z]`.
- **`islwe_showcase`:** `[--frames N] [--smoke]` (6-tab Vulkan + audio/TTS/persistence workbench).
- **`islwe_editor`:** `[--ui] [--world <in.islwe>] [--save-out <out.islwe>] [--frames N]`.
- **`islwe_headless`:** `genesis`, `simulate [--ticks N] [--threads N] [--turn-based --turn-ms M]`, `hash-geometry`, `stats`, `region`, `audit`, `record`, `replay [--file <in.replay.json>]`.
- **`islwe_worldtool`:** `diff <a.islwe> <b.islwe>`, `repair <in.islwe>`, `compact <in.islwe>`, `drop-caches <in.islwe>`, `migrate <in_v2.islwe> <out_v3.islwe>`, `explain <in.islwe> --scope <id>`, `seedscan [--count N]`, `conformance`, `slo`.
- **`islwe_mediagen`:** Baseline 28-recipe mesh/KTX2/WAV batch exporter + `--ucine` (`U-CINE` offline 4K HDR EXR/AV1 + 48 kHz binaural export from immutable snapshot).
- **`islwe_assetc`:** `pack <dir> <out.islwepak>`, `verify <in.islwepak>`, `compile-fst <in> <out.fst>` (`CompiledFstV1`).
- **`islwe_bench`:** `[--runs N] [--frames N] [--offscreen-render]` emitting CPU/GPU `p50`/`p95`/`p99`, meshing, audio, RAM/VRAM JSON and `"ok":true|false`.

## 16.3 Complete 18-Scene (`S01`–`S18`) Benchmark, Optical-Oracle & Adversarial Verification Corpus

Every scene uses deterministic `64-bit` decimal seeds (`21001`–`21018`), fixed scripted traversal/action timelines (`10` minutes sustained per benchmark run, `3` repeats cold and warm, frame generation disabled, nearest-rank `p50`/`p95`/`p99` real frame intervals):

| Scene ID / Seed | Mandatory Fixture, Physical/Optical Witness & Pass Threshold |
|---|---|
| `S01 DARK` / `21001` | Two `12×8×5 m` chambers separated by `0.25 m` solid limestone + door switch; `800 lm` source on lit side: sealed dark chamber leaked mean luminance **$\le 1.0\%$** of lit chamber; zero probe/froxel bleed; exact `0.0` radiance when extinguished. |
| `S02 WEAVE` / `21002` | Three `3 m` tunnels at `0 / 5 / 10 m` elevation, 2 grade-separated crossings, vertical shaft, ramp, `1 m` arched bridge, negative-coordinate Region/Macro seam: `0` accidental SDF leaks; `Recast` + 3D nav match conservative flood-fill 100%. |
| `S03 KARST` / `21003` | `300 m` piezometric karst network (vadose canyon $\to$ keyhole $\to$ phreatic tube) + 8 speleothem classes: every ceiling root ($+1.45\text{ m}$ `+Y`) and floor base ($-0.65\text{ m}$ `-Y`) satisfies $D < 0$ inside solid rock; `0` floating geometry. |
| `S04 MEGA` / `21004` | `1.5 km` enclosed mega-cavern (`220 m` vault height), bridges, river, chemosynthetic forest, traversal from `0.25 m` wet rock inspection to `1,000 m` vista: crack-free Cluster-DAG cut ($\le 1.0\text{ px}$ `A2`, $\le 1.5\text{ px}$ `A1`), `0` main-thread mesh stalls, RAM/VRAM within tier caps. |
| `S05 WATER` / `21005` | `30×10 m` sloping channel, `2 m` head sluice gate opened at `tick 72,000` (`0.6 s`), plunge waterfall (`F2` HLL authoritative water + `F3` `LocalPhysical` APIC visual presentation on `A2`/`A3` / when enabled), buoyant Jolt crates: closed-basin `F0`–`F2` `HydroGraph` + `FluxReceipt` drift **`== 0 mL`** across all tiers (`A0`–`A4`, with `F3` on or off). |
| `S06 SIPHON` / `21006` | Flooded inverted-U phreatic siphon into sealed Boyle's-law air-bell + mud floor: air-bell headspace pressure halts water rise; kick near mud triggers silt-out (`< 0.6 m` visibility); Snell's Window `48.6°` TIR active; guideline reel + `O2` refill verified. |
| `S07 COLLAPSE` / `21007` | `8 m` saturated shale mine span (`GSI = 38`), timber shoring removed at `tick 72,000`: precursor rock-stress pops (`1.0 <= SF < 1.25`) $\to$ `Manifold` watertight Voronoi fracture $\to$ Jolt fall $\to$ volume-conserved `Dcal` talus + `Recast`/GI/acoustic invalidation. |
| `S08 GAS_FIRE` / `21008` | `12×6×4 m` coal drift: `CO2` pools in `Zone 0` crawl sump, `CH4` in `Zone 2` crown; Davy lamp shows cyan halo at `1.0–4.9% CH4` and extinguishes at `< 12.5% O2`; unshielded spark at `7.5% CH4` triggers stoichiometric deflagration (`1 µmol` conservation). |
| `S09 ICE` / `21009` | `CryoGlacialShelf` Regime-0 `IceCave` (`T = 268,150 mK`, `IOR = 1.310`) with geothermal vent boundary: verifies thickness-dependent ice transmission, `mu = 0.08` sliding friction, and exact `334 kJ/kg` latent-heat freeze-thaw water/ice mass conservation. |
| `S10 CITY` / `21010` | Multi-district terraced subterranean hold (`200+` `R4` skeletal/IK NPCs + thousands `R1`–`R3`), waterwheels, rails, hoists: bridge destruction invalidates `Gamma_N`, reroutes caravans, shifts market prices, and triggers overdue guild rescue charter. |
| `S11 FAST` / `21011` | `4 km` high-speed 3D traversal + vertical shaft plunge across negative/positive `MacroCoord` boundary with concurrent background `.islwe` V3 autosave: `0` missing collision frames, `0` ABA handle faults, main-thread streaming commit `p99 <= 2.0 ms`. |
| `S12 LIGHTS` / `21012` | `128–1,024` local area/emissive lights (braziers, swinging XPBD lanterns, glowing fungi, selenite crystals): verifies clustered overflow safety (`A1`) and ReSTIR DI/GI unbiased convergence vs. `A4` `REFIMG` oracle (`A2`/`A3`) with zero firefly explosion or ghost trails. |
| `S13 MATERIAL` / `21013` | Calibrated optical test chamber (12 PBR classes, wet clearcoat, metal/dielectric spheres, white-furnace dome) vs. `A4` `1024 spp` MIS oracle: **white-furnace energy error $\le 2.0\%$**, **direct inverse-square error $\le 3.0\%$**, static luma RMS flicker $\le 2.0\%$, tone-mapped `SSIM >= 0.90`, `0` NaN/Inf/negative pixels. |
| `S14 AUDIO` / `21014` | `40 m` bent rock corridor, side vault behind `0.85 m` stone wall, closing door, underwater immersion: verifies direct delay $d/c$, hollow-wall drumminess shift, portal low-pass diffraction, Sabine 8-line FDN $\text{RT}_{60}$, HRTF localization, and `0` callback underruns. |
| `S15 ECOLOGY` / `21015` | Closed aphotic habitat with fixed sulfide/detrital energy budget + flood disturbance: accelerated multi-year simulation proves zero solar input, biomass bounded by $E_{\text{in}}$, ecological succession transitions, and `0 mg` `R1 <-> R4` promotion/demotion drift. |
| `S16 FAILURE` / `21016` | Fault & security injection: simulated `VK_ERROR_DEVICE_LOST` recovery, missing vendor C-ABI DLL fallback, tornwrites across all 7 `.islwe` commit phases, and malicious `.islwepak` attack corpus (`..`, symlinks, `100:1` zip bomb, native `.dll`) — 100% fail-closed rejection and clean recovery. |
| `S17 CINE` / `21017` | `U-CINE` offline 4K HDR + 48 kHz binaural export along jerk-bounded collision-free camera spline: verifies exact frame/sample A/V sync, EBU R128 `-1.0 dBTP` mastering, and unchanged source world snapshot hash. |
| `S18 WORLD` / `21018` | Multi-hour exploration across `HistoricalFrontier` boundaries + `100,000`-seed headless topological sweep: `100%` `FrontierContract` projection consistency, `1T == 8T` bit-identical authoritative hashes, motif repetition within bounds, and bounded RAM/save growth. |

### 16.3.1 Reference CPU, Meshing, Audio & Memory Performance Budgets (`NDEBUG`)

In addition to §1.3 tier frame-rate/VRAM caps (`A0: 30 Hz / 1.5 GiB`, `A1: 60 Hz / 5 GiB`, `A2: 60 Hz / 8 GiB`, `A3: 30–60 Hz / 14 GiB`), every build enforces these continuous automated SLOs in `islwe_game --verify-budgets` and `islwe_bench` (`NDEBUG` / `Release` / `Determinism`):

| Metric | Hard Ceiling / Budget | Scope |
|---|---|---|
| Authoritative step (`sim_tick_avg_us`) | `<= 4,000 µs` (`4.0 ms` per `6,000`-tick `50 ms` step) | `L5_simulation`, `1T` & `NT` |
| Cold `LOD0` chunk extraction (`chunk_lod0_mesh_us`) | `<= 85,000 µs` (`85 ms`) | `L2_geometry` off main thread |
| Main-thread streaming commit (`commit_barrier`) | `p99 <= 2.0 ms`, `main_thread_mesh_stalls == 0` | `L8_runtime` (`S11 FAST`) |
| Real-time audio DSP block (`256` frames @ `48 kHz`) | `audio_block_avg_us <= 600 µs`, `audio_underflows == 0` | `L5_media::audio` + `L6_audio` |
| Resident working set (`working_set_bytes`) | RAM and VRAM of the tier (§1.3); no growth while one stands still, or walks in a circle for an hour | `L8_runtime` + `L7_render_vk` |

## 16.4 Mandatory Automated KAT Gates (`islwe_tests`) & Independent Human QA Panels

### Automated Gate Summary (`islwe_tests` — 100% Pass Required for `ConformancePassing`)

1. **Gate 1 (Ring-0 Math, Crypto & C11/C++23 ABI):** Verifies `crc32c("123456789") == 0xE3069283u`, `blake3_hash("") == af1349b9...`, `philox4x32_10({0,0,0,0},{0,0}) == {0x6627E8D5u, 0xE169C58Du, 0xBC57AC4Cu, 0x9B00DBD8u}`, **every `sin_q16`/`cos_q16`/`atan2_q16`/`exp2_q16` vector in §3.3.1** (including `atan2_q16(INT64_MIN, INT64_MIN) == -154415`), 256-bit `orient3d_mm`, `"ISLWE/MASTER-SEED-KEY/v1"` key stability, and clean compilation of `UPG_BACKEND_V1_H` under **both `-std=c11` and `-std=c++23`**.
2. **Gate 2 (Manifold Geometry, Enclosure, Speleothem Grounding & Cluster-DAG):** 20-seed 6-face (`±X, ±Y, ±Z`) `0 ULP` seam welding, `0` non-manifold edges across all §7.2 adversarial fixtures, $D < 0$ solid-rock burial verification on all 8 speleothem classes, sub-mm `Manifold` watertightness on all 28 3D asset recipes, `Depth32 | VisibleClusterId25 | TriId7` bit-unpack accuracy up to `> 1,000,000` clusters, and `1,331 / 1,331` $\mathbb{Z}^3$ spanning reachability.
3. **Gate 3 (56-Byte-Header `UPGX` / 86-Byte `FluxReceipt` Conservation, Zero-Softlock & `1T == NT` Replay):** Exact `0 mL` authoritative water drift (`F0`–`F2`; invariant with `F3` `LocalPhysical` presentation enabled or disabled), `0 µmol` gas drift, `0 mg` ice phase/biomass drift, exact gram equality across all **12 crafting recipes**, `56-byte`-header `UPGX` + `86-byte` `FluxReceipt` wire round-trip, 100% state-space non-softlock dungeon proof, and bit-identical `1T == 4T == 8T` parallel world hashes.
4. **Gate 4 (Persistence V3/V2, `124-Byte` `EventStub`, Optical & Audio Integrity):** Verifies `FileHeaderV3 (192B)`, `RecordHeaderV3 (64B)`, `DirectoryEntryV3 (116B)`, `SuperblockPayloadV3 (128B)`, `EventStub (124B base)`, `LzBlock`/`FramedLzBlock`/`ZstdFrame` round-trips, 7-phase torn-write recovery, non-destructive V2 (`"IWR2"`, `1 ms`, void-negative) $\to$ V3 (`"IWR3"`, `120 kHz`, solid-negative) migration, `S01`/`S13` optical error bounds, `0` NaN/Inf audio frames, unity-DC Klatt + Unit-Selection TTS timing, and `en`/`ar`/`en-XA` UAX #9 Bidi shaping.

### Independent Human QA Panels (Required for `CommercialAccepted` Release Sign-Off)

Automated tests cannot self-certify `CommercialAccepted`. Release certification additionally requires:
- **Visual & Experiential Panel ($\ge 5$ independent reviewers blind to seed, including $\ge 2$ environment/lighting specialists and $\ge 2$ target players):** Score `30` world scenes + `28` procedural hero assets across scale, material causality, pitch-black lighting readability, seam/temporal stability, and non-repetition (`1–5` rubric: median $\ge 4$ in every category, `0` severity-1 defects).
- **Audio & Music Panel ($\ge 5$ independent reviewers):** Score `50` physical SFX events, `10` subterranean ambience zones, and `10` adaptive-music transitions (`median >= 4/5`, `<= -1.0 dBTP`, zero audible loop clicks).
- **Fluent TTS Intelligibility Panel (for any `ProductionVoice` claim: $\ge 10$ fluent human listeners unfamiliar with the test corpus across $\ge 200$ frozen utterances):** Blinded transcription word accuracy **$\ge 97\%$**, curated lexicon pronunciation **$\ge 99\%$**, median naturalness **$\ge 4/5$**, `0` severity-1 join clicks.
- **First-Session & Accessibility Usability Testing:** Novice tester completion of world genesis, 6-mode caving, safety-lamp reading, map/beacon navigation, control remapping, maximum `1.75x` UI scale + RTL Arabic layout, and save/recovery without external documentation or debug tools.

## 16.5 Mandatory 12-Phase Greenfield Implementation Sequence (Raster-First Calibration Rule)

An autonomous engineering agent or studio team implementing `ISLWE-MONO-SPEC-3.0` `MUST` execute in this dependency order—**never starting `A2`/`A3` ray tracing or `F3` 3D APIC fluids before Phase 10 (`A1` Navigable Raster Pilot) passes on target hardware**:

1. **Phase 1 — Ring-0 Deterministic Kernel (`L0_core`, `L1_math`, `L1_config`):** `ScopedDeterministicFp`, checked 64/128/256 math, `CRC-32C`, `BLAKE3-256`, `"ISLWE/MASTER-SEED-KEY/v1"`, `Philox-4x32-10`, power-of-two $\mathbb{Z}^3$ coordinates, `120 kHz` `WorldTime`, `Q16.16` Horner/CORDIC math, 3D noise/Worley, 256-bit `orient3d_mm`, UTF-8/JSON, disjoint config hashes, and `islwe_tablegen`.
2. **Phase 2 — 23-Channel World Store & `.islwe` V3/V2 Persistence (`L3_world`, `L4_persistence`):** 23 channels, deterministic proposal barrier, `56-byte`-header `UPGX` + `86-byte` `FluxReceipt` ledger, `LzBlock`/`FramedLzBlock`/`ZstdFrame`, `124-byte` `EventStub`, 7-phase commit, reverse-scan recovery, and V2 $\to$ V3 migration.
3. **Phase 3 — Sparse `128 mm` SDF Bricks, 6-Face QEF Dual-Feature Mesher & Cluster DAGs (`L2_geometry`):** Solid-negative scoped-floor `SdfGraph`, certified `16^3` bricks, `0 ULP` halo QEF Dual-Feature mesher, conservative enclosure verifier, and `meshoptimizer` Cluster DAGs.
4. **Phase 4 — Multiscale 3D Geology, 9-Process Speleogenesis (incl. Ice Caves) & Constructed Spaces (`L4_generation`):** Tectonic provinces, 6 depth regimes, 12 `RockUnit`s, plutons/faults/ores, `4.194 km` regional piezometric + `IceCave` skeletons, `2 km` mega-caverns, N-way 3D weaving, 8 grounded speleothems, bidirectional `ConstraintCoordinator`, non-softlock dungeons, mines, and hydraulic cities.
5. **Phase 5 — Coupled `F0`–`F2` Hydrology, 3-Zone/Spatial Gas, Davy Lamp & `Manifold`+`Jolt` Collapse (`L5_simulation`, `L4_physics`):** `HydroGraph` + Boyle's-law siphon air-bells, `F2` HLL `FlashFloodGrid`, AMD, freeze-thaw latent heat, 3-zone & `16×3×16` gas buoyancy, barometric/chimney wind, `5–15% CH4` deflagration, Hoek-Brown/rockbursts, and `Manifold` Voronoi fracture $\to$ Jolt debris $\to$ `Dcal` SDF talus.
6. **Phase 6 — `HistoricalFrontier` Civilizations, Troglomorphic Biosphere, Gram-Balanced Economy & Epistemic AI (`L5_simulation`, `L4_navigation`):** Genesis envelope + lazy `FrontierContract`s, 3 cultural languages/historiographies, 12 sunlight-free species, 18 goods & 12 gram-balanced recipes, `Recast` multi-layer + sparse 3D navigation, photonic/acoustic/scent AI, parchment maps, rescue expeditions, and `R0`–`R4` realization.
7. **Phase 7 — 6-Mode Subterranean Locomotion, Siphon Diving, Skeletal/IK/Ragdoll & Diegetic Instruments (`L4_physics`, `L8_runtime`):** Kinematic/Jolt character traversal, silt-out diving, thermoregulation, `R4` skeletal skinning + foot/hand IK + Jolt ragdoll blends, survey-hammer echolocation/drumminess, chalk blazes, guideline reels, gyro transit, and explored-only return beacon.
8. **Phase 8 — Sub-mm `Manifold` 3D Assets (28 Recipes), 12 Coupled PBR Classes & SVT Baker (`L5_media`):** Discrete sub-mm `Manifold` CSG + LSCM/heat-skin/XPBD/space-colonization asset compiler, 12 causal PBR layer graphs, and `KTX2` Sparse Virtual Texture page baker.
9. **Phase 9 — 48 kHz Physical Audio, Sabine 8-Line FDN + HRTF, DP Music, Unit-Selection + Klatt Speech & Vector Bidi UI (`L6_audio`, `L6_text`, `L6_platform`):** SDL3 platform/audio, modal/waveguide/Minnaert SFX, 6-tap + 8-line Hadamard FDN + HRTF mixer, DP music, Unit-Selection + `Q16.16` Klatt TTS, and FreeType/HarfBuzz + UAX #9 Bidi `HudCanvas`.
10. **Phase 10 — MANDATORY `A1` Navigable Raster Pilot Gate (`L7_render_vk`, `L8_runtime`, `islwe_game`):** Deliver Vulkan 1.3 Render Graph, GPU Cluster-DAG cut, `Depth32 | VisibleClusterId25 | TriId7` VisBuffer, `visbuffer_shade.comp`, SVT streaming, Clustered 3D Lights, VSM + Davy-lamp cubemap shadows, visibility-aware Clipmap Probe GI, froxel media, optical water/Snell's Window, TAAU, and the **offline compute `A4` `REFIMG` optical oracle** (requiring no hardware ray tracing, built here as test infrastructure). **Hard Gate:** Pass `S01 DARK`, `S02 WEAVE`, `S04 MEGA`, `S05 WATER`, `S06 SIPHON`, and `S13 MATERIAL` (against the offline compute `A4` `REFIMG` oracle) on target `A1` hardware (`60 Hz` / `16.67 ms` p95, `0` leaks, `0` stalls) and freeze empirical pass budgets before unlocking Phase 11.
11. **Phase 11 — `A2` Hybrid RT (ReSTIR DI + RT DDGI), `A3` Real-Time Wavefront Path Tracing & `F3` 3D APIC Waterfall Presentation:** Activate KHR BLAS/TLAS streaming, ReSTIR DI/GI, octahedral RT DDGI/reflections, SVGF/NRD denoising, optional `UPG_BACKEND_V1_H` C-ABI upscalers, and bounded `F3` `LocalPhysical` 3D APIC/FLIP waterfall presentation domains.
12. **Phase 12 — Full Tooling (`islwe_showcase`, `islwe_editor`, `U-CINE`), `S01`–`S18` Stress Soak, Security Audit & Human QA Release Certification:** Complete integrated Vulkan Showcase/Editor, `U-CINE` 4K HDR exporter, `.islwepak` attack-corpus & device-loss validation (`S16`), 24-hour deterministic soak (`S18`), and independent human visual/audio/TTS/accessibility sign-off.

**Before Phase 10:** Light, shadow, exposure, darkness and the views of §7.4 item 1 `MAY` be built earlier, in the renderer that is there, because no cave can be judged in a picture without them. What is locked until Phase 10 passes stays locked.

## 16.6 Canonical Algorithm Contract Registry (All 36 `ALG-*-v3` Identifiers)

Every `ALG-*-v3` identifier normatively referenced in `ISLWE-MONO-SPEC-3.0` `MUST` satisfy its registered contract below. All candidate sets iterate in ascending stable ID order unless a stricter tie-break key is stated; all stochastic draws address `Philox-4x32-10` using the listed `RNG Domain Tag` (`None` denotes purely deterministic non-stochastic execution).

### 16.6.1 Geology, Speleogenesis, Meshing & Constructed Spaces (`ALG-*`, `1–10`)

| Algorithm ID | Class & Owner | Inputs | Outputs | Constants & Profile Bounds | Canonical Tie-Break Key | RNG Domain Tag |
|---|---|---|---|---|---|---|
| `ALG-GEO-PROVINCE-VORONOI-v3` | `AuthoritativeSemantic`, §5.1 | `(WorldKey, macro_coord, WorldPosition)` | `ProvinceId`, dominant crustal regime, neighbor edges | `1,073.74 km` `MacroCoord` lattice cell (`kMacroExtentMm`); axis jitter bounded to central `[0.25, 0.75]` cell fraction evaluated over `3×3×3` stencil (`27` neighbors) | `(dist_sq_mm ASC, site_id ASC)` | `"ISLWE/GEO/VORONOI"` |
| `ALG-GEO-STRATA-IMPLICIT-v3` | `AuthoritativeSemantic`, §5.2 | `(WorldKey, province_profile, dip_faults[], p_mm)` | `RockUnitId (1..12)`, stratum thickness, GSI/Mohs/strength props | Dip angle bounded `[48..78 deg]`; hanging-wall coordinates unfaulted before evaluating continuous folded horizons (`68 m` strike fold + `42 m` 3-octave fBm, strictly positive bed thickness `>= 512 mm`); `6` crustal depth regimes | `(layer_rank ASC, unit_id ASC)` | `"ISLWE/GEO/STRATA"` |
| `ALG-GEO-ORE-DISPATCH-v3` | `AuthoritativeSemantic`, §5.3, §5.3.1 | `(WorldKey, crust_voxel, RockUnit, plutons[], faults[], p_mm)` | `OreModel (1..6)`, `mineral_id`, `grade_ppm` (`int32_t`), deposit flag | `16,384 mm` global ore-block lattice (`65,536` blocks per macro axis including `MacroCoord`); model thresholds & `grade_ppm` verbatim per §5.3.1 | `(model_precedence ASC, pluton_or_fault_id ASC)` | `"ISLWE/GEO/ORE"` |
| `ALG-CAVE-DISPATCH-v3` | `AuthoritativeSemantic`, §6.1, §6.1.1, §6.1.2 | `(WorldKey, region_coord, W(x,z), geology, Bridson anchors)` | Classified `9`-process passage conduits (`CaveSkeleton` + radii) | Bridson `k=30`, `2r` scope halo, `5×5×5` hash stencil (`r*37837/65536`); `Q16.16` weights `w_lith=22938, w_perm=16384, w_up=19661, w_joint=9830, w_barrier=65536`; §6.1.1 `9`-process precedence | `(process_priority ASC, f_cost ASC, g_cost ASC, dst_node_id ASC)` | `"ISLWE/CAVE/DISPATCH"` |
| `ALG-ENCOUNTER-NWAY-v3` | `AuthoritativeSemantic`, §6.2, §6.2.1, §6.2.2 | `(parent_scope, features[], EnvelopeAabb, VerticalMorphologyProfile)` | `EncounterDisposition` (`Intersect \| GradeSeparate \| Reroute \| Reserve`), repair ops | `min_septum_mm >= 2,400 mm`; max `max_profile_retries = 4`; hard predicates never relaxed | `(hard_lock DESC, hydro_commit DESC, res_priority DESC, history_age ASC, FeatureId ASC, local_ordinal ASC)` | `"ISLWE/CAVE/SKELETON"` |
| `ALG-MESH-DUAL-CONTOUR-v3` | `DerivedCache`, §7.2 | `(SurfaceFieldFn + Chunk16³ SdfBricks, 2-cell global border halo [0, N+4]³, HeroLOD 256 mm / LOD0 1,024 mm / LOD1 2,048 mm)` | Watertight manifold indexed triangle mesh (`0 ULP` seams) + cluster inputs | `12`-step exact canonical-edge bisection; `12`-sweep `QEF` Jacobi eigensolver (`rank_eps = 2^-40 * lambda_max`, Tikhonov `lambda = 0.08`, `[2 mm, Delta_mm - 2 mm]³` snap); Nielson asymptotic decider + saddle-through-saddle 2-manifold fan | `(cell_zyx ASC, feature_slot ASC, corner_mask ASC)` | `None` |
| `ALG-CONSTRUCT-GRAPH-GRAMMAR-v3` | `AuthoritativeSemantic`, §10.1, §10.1.1 | `(SemanticProgram root, MotifDefinition[], SolveBudget, WorldSnapshot)` | Committed structural nodes/edges, reservations, transformed motifs | Hard predicates never relaxed; `SolveBudget { max_evaluations <= 4096, max_sweeps <= 64, max_candidates <= 256 }`; cycle detection via per-sweep BLAKE3 digest | `(priority_class DESC, production_id ASC, candidate_ordinal ASC)` | `"ISLWE/CONSTRUCT/GRAMMAR"` |
| `ALG-DUNGEON-GRAMMAR-v3` | `AuthoritativeSemantic`, §10.1.2, §10.2, §10.2.1 | `(WorldKey, District AabbMm, builder_culture, gate_count <= 4)` | Non-softlock `3D` BSP room graph, portals, `KeyRing`/sluice DAG, fair traps | `kMinRoom = (6000, 4200, 6000) mm`, walls `800 mm`, slabs `600 mm`, depth `<= 5`, `<= 28` leaves (`8..32` rooms) for each section; `verify_no_softlock_states` BFS over `n * 16 * 2` states of a section, and a proof for the whole | `(bsp_node_id ASC, room_id ASC, edge_id ASC)` | `"ISLWE/DUNGEON/BSP"` |
| `ALG-MINE-HISTORICAL-OPT-v3` | `AuthoritativeSemantic`, §10.3 | `(WorldKey, OreEstimate, RockUnit, hydro_risk, tech_tier)` | Vertical shafts, hoist stations, haulage galleries, soughs, shoring, `abandoned` flag | Positive profitability cutoff `J(b_k) > 0`; grade-constrained A* corridor; `has_counterweight_hoist` iff `profitable_count > 0 && shaft_stations >= 2` | `(j_profit_q16 DESC, level_y DESC, block_coord ASC)` | `"ISLWE/MINE/HISTORY"` |
| `ALG-SETTLEMENT-GROWTH-v3` | `AuthoritativeSemantic`, §10.3 | `(WorldKey, District envelope, G_walk, river_arcs, culture, epochs)` | Found site, district zones, bridges/sluices/waterwheels, epoch growth events | Bridson surface candidates (`k=30`); single growth action per epoch via normalized settlement utility; reoccupation mutates existing fabric | `(utility_q16 DESC, candidate_id ASC, epoch_idx ASC)` | `"ISLWE/SETTLEMENT/GROWTH"` |

### 16.6.2 History, Ecology, Economy, AI & Realization (`ALG-*`, `11–25`)

| Algorithm ID | Class & Owner | Inputs | Outputs | Constants & Profile Bounds | Canonical Tie-Break Key | RNG Domain Tag |
|---|---|---|---|---|---|---|
| `ALG-HISTORY-GENESIS-v3` | `AuthoritativeSemantic`, §11.1 | `(Seed128, WorldKey, history_years [100..500], GenesisEnvelope)` | Committed `Theta` ledger, initial `Sigma` holds, `FrontierContract[]` | `9` ordered phases (§11.1 item 1); epoch size strictly from versioned history profile; hard `T_playable` scope ceiling | `(phase_idx ASC, scope_id ASC, priority_q16 DESC, candidate_id ASC)` | `"ISLWE/HISTORY/GENESIS"` |
| `ALG-HISTORY-RETROSPECTIVE-v3` | `AuthoritativeSemantic`, §11.1 | `(latent_scope_id, FrontierContract[], global_hard_facts, geology)` | Local `Theta`/`Sigma`/`Dcal` history projecting 100% identically to boundary contracts | Hard contract projection tolerance `== 0`; bounded repair budget before `RetrospectiveGenesisUnsatisfied`; never alters exposed chunks | `(contract_id ASC, scope_id ASC, repair_step ASC)` | `"ISLWE/HISTORY/RETRO"` |
| `ALG-HISTORY-COMPACT-v3` | `AuthoritativeSemantic`, §11.1, §16.1.3 | `(closed EventRange, live ObjectIds, active FrontierContracts)` | `124-byte`-base `EventStub` (`segment_type = 12`) + verified state digests | Retains 100% live `Dcal`, `ProvenanceRecord`, ownership & unresolved quest links; checkpoint replay hash equality mandatory | `(tx_seq ASC, event_id ASC)` | `None` |
| `ALG-CULTURE-NAME-GRAMMAR-v3` | `AuthoritativeSemantic`, §11.1 | `(WorldKey, CultureId, NameSemanticId, candidate_ordinal)` | Phonemic form, sound-shifted orthography (`UTF-8`), non-linguistic `StableId` | Ships >= `3` cultures (`delver, deepfolk, wardens`); taboo-rejection increments `candidate_ordinal` up to `64` retries | `(CultureId ASC, NameSemanticId ASC, epoch ASC, candidate_ordinal ASC)` | `"ISLWE/CULTURE/NAME"` |
| `ALG-TERRITORY-INFLUENCE-v3` | `AuthoritativeSemantic`, §11.1 | `(G_route control graph, faction anchors[], edge costs[])` | Node `owner_faction`, `influence_q16`, `contested` boolean | Multisource fixed-point Dijkstra `max(0, src_strength - cost)`; `contested` iff `top1 - top2 < contest_threshold_q16` | `(cost_q16 ASC, node_id ASC, FactionId ASC)` | `None` |
| `ALG-DIRECTOR-OPPORTUNITY-v3` | `AuthoritativeSemantic`, §11.1 | `(DirectorAuthority, active candidates[], world_snapshot, cooldowns)` | Scheduled causal opportunity or `ObserveOnly` (`PureSimulation`) | Zero ex-nihilo spawning; cooldown & repetition floors strictly enforced by mode ceiling | `(score_q16 DESC, OpportunityId ASC)` | `"ISLWE/DIRECTOR/OPP"` |
| `ALG-ECO-POP-BOUNDED-v3` | `AuthoritativeSemantic`, §11.2 | `(Lambda species pools, habitat E_in, carrying_capacity K_mg)` | Clamped integer `biomass_mg >= 0` & organism counts | Logistic rate + migration/predation clamped `[0, K_max]`; stochastic count rounding via Philox Bernoulli; zero solar flux | `(species_id ASC, habitat_id ASC)` | `"ISLWE/ECO/POP"` |
| `ALG-ECO-FOODWEB-FLOW-v3` | `AuthoritativeSemantic`, §11.2 | `(pre-tick biomass_mg[], trophic matrix, eta <= 0.15)` | Simultaneous consumption/assimilation/detritus deltas (`0 mg` drift) | Conversion efficiency `eta <= 0.15`; proportional donor rationing when `sum(demand) > donor_mg` | `(donor_species_id ASC, consumer_species_id ASC, habitat_id ASC)` | `None` |
| `ALG-ECO-SUCCESSION-v3` | `AuthoritativeSemantic`, §11.2 | `(habitat succession_state, dwell_ticks, disturbance_event, E_in)` | Committed state transition & carrying-capacity multiplier deltas | Fixed dwell thresholds & disturbance reset rules per versioned graph; at most `1` transition per tick per habitat | `(priority DESC, TransitionId ASC)` | `None` |
| `ALG-MARKET-DAMPED-SCARCITY-v3` | `AuthoritativeSemantic`, §11.3 | `(GoodId 0..17, P_t_credits, demand_units, supply_units, risk_q16)` | Bounded next integer market price `P_{t+1}` | Uses pinned `exp_q16` clamped within `[max(1, base/4), base*4]`; damped exponent step `alpha_q16 = 8192` (`0.125`) | `(hold_id ASC, GoodId ASC)` | `None` |
| `ALG-ECON-TRADE-ROUTE-v3` | `AuthoritativeSemantic`, §11.3 | `(hold surplus/deficit by GoodId, Gamma_N trade arcs, risk/spoilage)` | Matched `ActiveCaravan` / `MinecartEntity` cohorts & reserved inventory | Deterministic min-cost flow (`cost = travel + risk + toll + spoilage + policy`) reserving exact `GoodId` units at commit | `(reduced_cost_q16 ASC, GoodId ASC, src_hold ASC, dst_hold ASC, arc_id ASC)` | `"ISLWE/ECON/CARAVAN"` |
| `ALG-PERCEPTION-VISION-v3` | `AuthoritativeSemantic`, §11.4 | `(observer pose/acuity, local illuminance E_lux, portals, LOS geometry)` | Ranked `ObservationEvidence[]` entries (`Kappa_a`) | Zero detection when `E_lux == 0` for sighted species; blind `Echo Stalker`/`Cave Salamander` bypass optical check; never reads framebuffers | `(detection_tick ASC, target_id ASC)` | `None` |
| `ALG-PERCEPTION-HEARING-v3` | `AuthoritativeSemantic`, §11.4 | `(source band_db, Psi portal graph, mycelial_cord couplings, listener)` | Band-attenuated `ObservationEvidence[]` (`Kappa_a`) | Uses acoustic portal formula ($4.5\text{ dB}$/bend, $18\text{ dB}$/door) + noise floor mask; never reads audio PCM ring buffer | `(detection_tick ASC, source_id ASC)` | `None` |
| `ALG-PERCEPTION-CHEMICAL-v3` | `AuthoritativeSemantic`, §11.4 | `(Hcal 8-species gas + scent grid, barometric airflow vector, listener)` | Chemotactic `ObservationEvidence[]` & wind-bearing confidence | Downwind transport strictly from `Hcal` conduit/cell airflow; cosmetic smoke particles excluded | `(detection_tick ASC, plume_id ASC)` | `None` |
| `ALG-REALIZATION-ASSIGN-v3` | `AuthoritativeSemantic`, §11.4 | `(player anchors, entity cohort/individual list, R2/R3/R4 budgets)` | New `R0..R4` assignments + conserved promotion/demotion batches | Applies hysteresis bonus `+8,192` `Q16.16` to current level; promotes/demotes strictly at realization barrier with `0 mg`/`0 unit` residual | `(forced_debug DESC, priority_q16 DESC, ObjectId ASC)` | `"ISLWE/REALIZE/PROMOTE"` |

### 16.6.3 Navigation, Procedural Assets, Rendering & Audio/Speech (`ALG-*`, `26–36`)

| Algorithm ID | Class & Owner | Inputs | Outputs | Constants & Profile Bounds | Canonical Tie-Break Key | RNG Domain Tag |
|---|---|---|---|---|---|---|
| `ALG-NAV-HIER-ASTAR-v3` | `AuthoritativeSemantic`, §12.3 | `(start/goal (ChunkCoord3D, space), capability_mask, Gamma_N portal fn, radius)` | Ordered coarse chunk corridor (`MacroPathResult`) + cost | `step_cost = 10` horizontal, `14` vertical shaft (§12.3); bounded by `search_radius_chunks` | `(f_cost ASC, g_cost ASC, ChunkCoord3D ASC, space ASC)` | `None` |
| `ALG-NAV-WALK-RECAST-v3` | `DerivedCache`, §12.3, §12.3.1 | `(evaluated rock, player edits, fixed colliders, water level, gates, RecastReferenceProfileV3)` | Multi-layer walkable tiles `(ChunkCoord3D, layer_idx)` + ways in whole mm | `cs_mm = 256, ch_mm = 128, max_layers = 16`, heights `15 / 10 / 6` cells, step `3` cells and `450 mm`, slope `<= 38 deg`, radius `2` cells (wall) and `1` (ledge), query cap `2048` nodes (§12.3.1) | `(quantized_semantic_cost ASC, portal_id ASC, route_id ASC, local_ordinal ASC)` | `None` |
| `ALG-NAV-VOLUME-SPARSE3D-v3` | `DerivedCache`, §12.3, §12.3.1 | `(start_mm, goal_mm, cap_mask, SdfFn, water_y_mm, corridor)` | Sparse 3D `512 mm` voxel A* waypoints (`LocalPathResult`) | `leaf_cell_mm = 512, max_safe_drop_mm = 2,048` (`4` cells), `kMaxWalkStepUpMm = 450`, `14`-move terrain / `26`-neighbor volume, default cap `4,096` | `(f_cost ASC, g_cost ASC, GridCell ASC)` | `None` |
| `ALG-CROWD-ORCA-v3` | `LocalPhysical`, §12.3 | `(active R4 agents[], preferred velocities, Recast bounds, dt_ticks)` | Collision-free local steering velocities (fine visual motion only) | Deterministic half-plane LP solve with fixed neighbor horizon & `time_horizon = 1.5 s` (`180,000` ticks); never alters authoritative route edge without barrier | `(ObjectId ASC, neighbor_id ASC)` | `None` |
| `ALG-ASSET-COLLISION-DISPATCH-v3` | `DerivedCache`, §13.1 | `(SemanticAssetDescriptor mesh, static/dynamic flag, tolerance)` | Watertight Jolt convex/compound or static QEM collision hull | Dispatch ladder: primitive fit (`<= 2%` err) -> single QuickHull (`<= 1%` err) -> `<= 16`-hull dynamic decomposition; static -> constrained QEM | `(tier_ordinal ASC, hull_idx ASC, vertex_id ASC)` | `None` |
| `ALG-PBR-LAYERED-v3` | `DerivedCache`, §13.2 | `(12-class MaterialSpec, world/object UV + curvature + cavity + wetness/soot)` | Coupled `BC7` (or `RGBA8`) Albedo/Normal/Roughness/Metallic/AO/Emissive SVT tiles | `8`-layer fixed evaluation order (§13.2 item 1); coupled Fresnel `F0 = ((IOR-1)/(IOR+1))^2`; albedo-only weathering forbidden | `(layer_idx ASC, texel_xy ASC)` | `"ISLWE/MEDIA/PBR"` |
| `ALG-RENDER-BRDF-GGX-v3` | `DerivedCache`, §14.3, §14.4 | `(N, V, L, linear albedo, metallic, perceptual roughness r, IOR, clearcoat)` | Linear shaded RGB radiance (`visbuffer_shade.comp` canonical path) | Clamp `r >= 0.045`, `alpha = r^2`; isotropic GGX $D$, height-correlated Smith $G_2$, Schlick $F$; Turquin multi-scattering compensation; white-furnace `<= 2%` error | `(pixel_xy ASC, light_id ASC)` | `None` |
| `ALG-AMBIENT-NHPP-v3` | `DerivedCache`, §15.1, §15.1.1 | `(listener chunk, 7 causal rates lambda(t), window_idx = ticks / 120,000)` | Accepted ambient SFX trigger timestamps within `1.0 s` window | Fixed `120,000`-tick (`1.0 s`) windows; candidate cap `lambda_max` per family; frame rate & entry order invariant; `1,024`-frame window crossfade | `(window_idx ASC, family_id ASC, candidate_ordinal ASC)` | `"ISLWE/AUDIO/AMBIENT"` |
| `ALG-MUSIC-DP-v3` | `DerivedCache`, §15.3, §15.3.1 | `(culture_id, section_id, now.ticks, duration_ticks, tension_q16, danger_q16)` | `bar_steps`, Bjorklund rhythm mask, `midi_notes[]` | `num_bars = clamp(dur/288000, 1, 6)`; `3` cultural scales (`Delver/Deepfolk/Warden`); `10` pitch states; verbatim DP leap/repetition cost (§15.3.1) | `(step_idx ASC, pitch_degree ASC)` | `"ISLWE/AUDIO/MUSIC"` |
| `ALG-TTS-UNITSELECT-v3` | `DerivedCache`, §15.4 | `(normalized UTF-8 NFC text, .islwevox diphone inventory, ToBI prosody)` | `48 kHz` float PCM + exact phoneme/viseme millisecond intervals | Requires `>= 98%` diphone coverage (`>= 12 hr` source) for `ProductionVoice`; WSOLA window `960` samples; auto-falls back to `ALG-TTS-KLATT-v3` on missing unit | `(target_cost + join_cost ASC, unit_id ASC)` | `None` |
| `ALG-TTS-KLATT-v3` | `DerivedCache`, §15.4, §15.4.1 | `(UTF-8 NFC text / creature mimicry request, voice params, pitch_hz)` | `48 kHz` pure-`Q16.16` unity-DC synthesized PCM + timing track | Unity-DC guarantee `a_q16 + b1_q16 - r2_q16 == 65536` across `Q30`->`Q28`->`Q24` cascade; `165 Hz` chest; `270/465 Hz` nasal; `canonical_klatt_formant_table`; `VoiceClaim::DiagnosticParametricFormant` | `(phoneme_idx ASC, sample_idx ASC)` | `None` |

---

# Appendix A — Supersession Map

This appendix maps **every normative section of prior `SPECIFICATION.md` (`v2.3.3`)** and **every major part/appendix area of `UPG_ISLWE_Monolithic_Specification_v2.2.1.md`** to its exact `ISLWE-MONO-SPEC-3.0` target section (or explicitly records its retirement with rationale).

## A.1 Complete Section-by-Section Map of Prior `SPECIFICATION.md` (`v2.3.3`, All 97 Numbered Headings)

*(Prior v2 section numbers are shown without `§` so automated citation validation checks exclusively against `3.0` headings.)*

| Prior `v2` Heading | Prior Topic | `3.0` Disposition |
|---|---|---|
| `1.1` | Product Definition | §1.1 (expanded with Flat-Authority governance & 4-stage claim ladder) |
| `1.2` | Self-Contained Normative Keywords | §1.1–§1.2, §1.4 (keyword semantics retained; dependency table moved to Ring 0 / Ring 1) |
| `1.3` | Non-Negotiable Architectural Axioms | §1.1–§1.4 (core axioms retained; `Binary32` exclusion and `ImmediateDeck` isolation enforced) |
| `2.1` | Compiler & Floating-Point Determinism Discipline | §2.1 |
| `2.2` | Required Directory Tree and Acyclic Library DAG | §2.2 (restructured into `libs/L0_core`..`L8_runtime` & `apps/islwe_*` 18-target DAG) |
| `2.3` | CMake Build & Portable SPIR-V Header Embedding | §2.3, §2.3.1 (adds pinned build-tool shader compiler lock & `islwe_tablegen`) |
| `3.1` | Core Status, Error, Cancellation, Job Pool, Identity Types | §3.1 (`14`-value `FailureKind`, `120 kHz` `WorldTime`, `1–64` worker `JobSystem`) |
| `3.2` | Checked 64/128-Bit Arithmetic, Roots, Floor Division | §3.2 |
| `3.3` | Fixed-Point `Q16.16` & Deterministic Transcendentals | §3.3, §3.3.1 (adds §3.3.1 Gate 1 KAT vectors incl. `INT64_MIN`) |
| `3.4`, `3.4.1`, `3.4.2` | Cryptographic & Checksum Primitives (`CRC-32C`, `BLAKE3-256`) | §3.4, §3.4.1, §3.4.2 |
| `3.5` | Master Seed Derivation and `Philox-4x32-10` | §3.4.3 (`u64` counter ordinal for V3; `u32` preserved for frozen V2 replay/migration) |
| `3.6` | Unbounded 3D Spatial Hierarchy & Origin Rebasing | §3.5, §3.5.1 |
| `3.7` | Multi-Scale 3D Lattice Noise, Worley & Exact Predicates | §3.6, §3.6.1 |
| `3.8` | UTF-8 Validation, Canonical JSON & Config Stack | §3.6.2 (extended config schema with disjoint hashes) |
| `4.1` | SDF Coordinate Frame, Sign & Scoped Floor Rule | §1.2, §7.1 (**sign inverted** to solid-negative $D < 0$, void background $+16{,}384$, normal $+\nabla D$) |
| `4.2` | Authoritative `SdfGraph` DAG and Conservative Pruning | §7.1 (prefiltered parallel-transport `SweepSegFrame` + Lipschitz bounds) |
| `4.3` | Sparse Volumetric Page Table (`16^3` `128 mm` Bricks) | §7.1 |
| `4.4` | 6-Face Haloed QEF-Regularized Dual-Feature Surface Nets | §7.2, §7.3 (`ALG-MESH-DUAL-CONTOUR-v3` + Cluster-DAG meshlets via `meshoptimizer`) |
| `5.1` | Typed Channel Registry | §4.1 (`23` explicit channels separating authoritative, derived, and local physical) |
| `5.2` | Deterministic Concurrent Proposal & Tick Barrier Protocol | §4.2, §4.2.1, §4.2.2 (`56`-byte `UPGX` header + `86`-byte `FluxReceipt`, proposal sort & events) |
| `6.1` | 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes | §5.1 |
| `6.2` | Embedded Reference Catalog of 12 Canonical `RockUnit`s | §5.2 |
| `6.3` | 3D Folded Stratigraphy, Intrusions, Faults, Geochemistry | §5.2, §5.3 |
| `6.4` | Causal 6-Model Ore & Coal Seam Dispatcher | §5.3, §5.3.1 |
| `7.1` | Piezometric Water-Table Speleogenesis | §6.1, §6.1.1 (upgraded from 5 to 9 causal cave processes incl. `IceCave` & `MegaCavern`) |
| `7.2` | 3D `CaveSkeleton` Weaving & Capability Connectivity Graphs | §6.2, §6.2.1, §6.2.2 at Region scale (adds N-way weaving & `VerticalMorphologyProfile`); the skeleton of a chunk in Appendix C |
| `7.3` | Single-Component $\mathbb{Z}^3$ Spanning Portal Lattice | §6.2 (lifted to `4.194 km` Regional scale for V3; chunk scale in Appendix C, for worlds made with it) |
| `7.4` | Eight-Class Grounded Speleothem Mineralogy | §6.3 (solid-negative sign updated: $D_{\text{world}} \leftarrow \min(D_{\text{world}}, D_{\text{spel}})$) |
| `8.1`, `8.1.4` | Conserved `HydroGraph`, Air-Bells, `FlashFloodGrid` Surge, AMD | §8.1, §8.2 (upgraded to positivity-preserving HLL + freeze-thaw; `F3` APIC presentation-only) |
| `8.2`, `8.2.1–8.2.5` | 3-Zone Gas, Fire/Deflagration, Davy Lamp, Wind, `SpatialGasGrid` | §9.1, §9.2, §9.2.1 (`120 kHz` time & `8` gas species incl. `H2O_vapor` + `Radon_Spores`) |
| `8.3`, `8.3.1`, `8.3.2` | Hoek-Brown / Voussoir Rock Mechanics & Deep Rockbursts | §9.3, §9.3.1, §9.3.2 (adds `Manifold` Voronoi fracture + Jolt `PhysicsSemanticCommit` talus bake) |
| `9.1`, `9.1.1–9.1.3` | Multi-Story Non-Softlock Dungeons, BSP, Locks & Fair Traps | §10.1, §10.1.1, §10.2, §10.2.1 (adds `ConstraintCoordinator` & `MotifDefinition`) |
| `9.2`, `9.2.1–9.2.3` | Historical Mine Optimization, Hoists, Rails, Depletion | §10.3 |
| `9.3`, `9.3.1–9.3.3` | Hydraulic Works, Diegetic Survey Tools & Subterranean Cities | §10.3 (Settlements & Hydraulics), §12.3 (Diegetic Surveying Tools) |
| `10.1` | Epochal World History (`Theta`) & Retrospective Archaeology | §11.1 (`HistoricalFrontier` + `FrontierContract`s + `EventStub` compaction) |
| `10.2` | Sunlight-Free 12-Species Troglomorphic Biosphere (`Lambda`) | §11.2 |
| `10.3` | Strictly Gram-Conserved 18-Good / 12-Recipe Economy (`Xi`) | §11.3 (`120 kHz` recipe durations; `Hcal` $\text{CO}_2$ accounting exhaust clarified) |
| `10.4` | Cultural Grammars, Sensory AI, Rescue & Epistemic Maps | §11.1, §11.4 (tri-modal perception + `item.parchment_map` + guild rescue charters) |
| `10.5` | Five Realization Tiers (`R0`–`R4`), Ticks & Clock Drivers | §11.4, §11.4.1 (`ClockSession` `120 kHz` driver & `SlowWorld` cap) |
| `11.1` | Six-Mode Millimetre Character Controller | §12.1 |
| `11.2` | Telegraphed Combat, Echolocation & Two-Tier $\mathbb{Z}^3$ Nav | §12.2, §12.3, §12.3.1 (adds IK/Ragdoll & 4-tier `Recast` `RecastReferenceProfileV3` + ORCA) |
| `11.3` | Multi-Body Rigid Dynamics, XPBD Ropes, Drag & Thermoregulation | §9.3.2, §12.1, §12.2 |
| `12.1`, `12.1.1–12.1.3` | `.islwe` V2 Binary Format, `FileHeaderV2`, `DirectoryEntryV2` | §16.1.1–§16.1.3 (`FileHeaderV3`/`RecordHeaderV3` superseding V2 + `65B` hash + frozen V2 migration) |
| `12.2` | Verbatim `LzBlock` & `FramedLzBlock` Codecs | §16.1.4 (retains `LzBlock`/`FramedLzBlock` + adds Ring-1 `ZstdFrame` `codec_id = 3`) |
| `13.1` | Procedural 3D Mesh Data Structures & Compilation Solvers | §13.1 (sub-mm `Manifold` CSG + LSCM UV + heat skinning + XPBD + space colonization) |
| `13.2` | Embedded Catalog of 27 Canonical 3D Subject Recipes | §13.1 (`27` baseline + `species.echo_stalker` as `28th` rig) |
| `13.3` | Twelve Coupled Procedural PBR Material Classes | §13.2 (`ALG-PBR-LAYERED-v3` + `BC7` SVT + selenite `roughness = 0.065`) |
| `14.1` | Physical Audio Synthesis (`48 kHz`) | §15.1, §15.1.1 |
| `14.2` | Sabine 8-Line Hadamard FDN, Binaural Spatialization & Echo | §15.2, §15.2.1, §15.2.2 (adds 6-tap ER, 72-dir HRTF table & optional Ring-1 `L6_audio_sofa`) |
| `14.3` | Adaptive Cultural Music Composer | §15.3, §15.3.1 |
| `14.4`, `14.4.1–14.4.3` | Pure-`Q16.16` Unity-DC Klatt Formant Speech Synthesis | §15.4, §15.4.1, §15.4.2 (primary Unit-Selection + Ring-0 Klatt fallback + pinned CMUdict) |
| `14.4.4` | Optional Presentation-Layer Offline OS SAPI Extension | **Retired** (superseded cleanly by non-ML Unit-Selection `.islwevox` + Ring-0 Klatt in §15.4) |
| `14.5` | Multilingual Catalog, Contextual Arabic, Bidi & Glyph Atlas | §15.5, §15.5.2 (FreeType+HarfBuzz `1024^2` atlas + pinned UCD `16.0.0` + OFL Noto subsets) |
| `15.1` | Unbounded 3D Chunk Lattice, Async Meshing & `StreamDirector` | §7.4, Appendix C (`StreamDirector` moved next to SDF/meshing; `R0–R4`/`E` entities kept in `L3_world`) |
| `15.2` | Per-Chunk Causal `ChunkPlan` & True 3D Volumetric SDF | **Retired** for new worlds (§7.4 item 3: a chunk is a cut, not a place); Appendix C for worlds made with it |
| `15.3` | 3D Floating-Origin Rebasing, Light Gather & Multi-Slice Radar | §3.5.1, §15.5 |
| `15.4` | Extended `LOD2`, Waterfalls, Survival/Respawn & Return Beacon | §7.4, §7.3, §12.3 |
| `16.1–16.3` | Vulkan 1.3 GGX Forward Renderer, Cubemap & GLSL Shaders | §14.1–§14.4 (forward `presentation.frag` superseded by Cluster-DAG 64-bit VisBuffer `visbuffer_shade.comp` + Hybrid RT/PT) |
| `16.4` | Vulkan Memory Selector, `ImmediateDeck` HUD & BMP Readback | §14.1, §15.5, §15.5.1, §16.3 (`ImmediateDeck` retained strictly for dev tools; `HudCanvas` uses HarfBuzz/FreeType) |
| `17.1`, `17.2` | Native Win32/POSIX Windowing, Input & Queue-Paced Audio | §15.6, §15.6.1, §15.6.2 (unified over Ring-1 `SDL3` adapter in `L6_platform`) |
| `17.3` | Loopback NDJSON QA Server (`--input-listen`) | §16.2.1 |
| `18.1–18.3` | `islwe_game`, `islwe_showcase`, `islwe_editor` & CLI Tools | §16.2, §16.2.2 (expands to `8` shipping/CLI executables incl. `islwe_mediagen`, `islwe_assetc`) |
| `19.1` | Mod Sandboxing & Parser Hardening | §16.2 item 2 |
| `19.2` | Desktop Reference Performance & Memory Budgets | §1.3 (Tier Table `A0–A4`), §16.3.1 |
| `19.3` | Accessibility | §15.5 |
| `20.1` | Mandatory Automated Verification Suite (`islwe_tests`) | §16.1.5 (`ISLWE-REPLAY-V4`), §16.3 (`S01`–`S18`), §16.4 (Gates 1–4 + Human QA Panels) |
| `20.2` | Recommended 10-Phase Implementation Sequence | §16.5 (expanded to mandatory 12-phase Raster-First sequence with Phase 10 `A1` gate) |

## A.2 Area Supersession Map of `UPG_ISLWE_Monolithic_Specification_v2.2.1.md`

| `v2.2.1` Part / Sections / Appendices | `v2.2.1` Topic Scope | `3.0` Target Section / Disposition |
|---|---|---|
| Part I & II (`UPG_BACKEND_V1_H`, ABI Fixes) | 64-bit Vendor Upscaler/Denoiser C11 ABI & Corrective Clauses | §14.5 (verbatim 16/64/48-byte C-ABI header preserved) |
| Part III `0`–`3`, `69`–`71`, `AV`, `GP`, `GS`, `GR`, `IZ` | Charter, Technology Policy, Acyclic DAG, Lockfile, Release Eng | §1.1–§1.4.1, §2.1–§2.3.1, §16.2 item 2 |
| Part III `4`–`9`, `A`–`C`, `AU`, `BA`, `CJ`–`CM`, `FO`–`FU`, `IN`, `IK` | Math, Seed/Philox, Coordinates, Noise, 23 Channels, Proposals | §3.1–§3.6.2, §4.1–§4.2.2 |
| Part III `10`–`13`, `55`, `58`, `D`, `G`, `N`–`O`, `HP`–`HR`, `JR`, `IU` | Geology, 9-Process Caves, Weaving, Hydrology, Gas, Rock Mech, Bricks/QEF | §5.1–§5.3.1, §6.1–§6.3, §7.1–§7.4, §8.1–§8.2, §9.1–§9.3.2 |
| Part III `14`, `17`–`18`, `54`, `57`, `59`, `E`–`F` | Attributed Grammars, `ConstraintCoordinator`, `MotifDefinition`, Dungeons/Mines/Cities | §10.1–§10.3, §10.1.1, §10.2.1 |
| Part III `15`–`16`, `19`–`23`, `51`–`53`, `H`–`M`, `BB`–`EX`, `KB` | Genesis & Frontier History, Ecology, Economy, Knowledge, `R0–R4` | §11.1–§11.4.1, §16.6 |
| Part III `24`–`29`, `49`–`50`, `V`–`W`, `BD`–`BE`, `BJ`, `BH` | 6-Mode Locomotion, Siphon Diving, IK/Ragdoll, Combat, 4-Tier `Recast`/3D Nav | §9.3.2, §12.1–§12.3.1 |
| Part III `30`, `48`, `56`, `P`–`U`, `BY`–`CE`, `JU` | Vulkan 1.3 Render Graph, VisBuffer, `visbuffer_shade.comp`, Lighting, Water, UI | §14.1–§14.4, §15.5–§15.5.2 |
| Part III `31`, `GQ`, `GU`, `GW` | Legacy `Preview3D` raylib / ImGui Frontend & Dual-Renderer Equivalence | **Retired** (explicitly excluded by §1.4; replaced by Vulkan `islwe_showcase` & `islwe_editor`) |
| Part III `32`, `35`–`38`, `60`–`63`, `72`–`79`, `JE`, `ZQ` | SDL3 Platform, Streamer, V3 Persistence/Migration, CLI, Replay, Local Branch UX | §15.6–§15.6.2, §16.1–§16.2.2 (`JE` cloud sync **retired** -> local-only disk branches per §16.2) |
| Part III `34`, `39`–`40`, `89`–`92`, `95`, `JH`–`JO`, `JS` | Sub-mm `Manifold` Props, 12 PBR Classes, SVT, 48 kHz Audio/FDN/HRTF, Music, TTS, i18n/UI | §13.1–§13.2, §15.1–§15.5.2 |
| Part III `65`–`68`, `80`–`88`, `93`–`98`, `JW`, `KF`, `HA`–`HO` | `S01`–`S18` Scenes, Automated KAT Gates 1–4, SLOs, Human QA Panels, 12-Phase Plan | §16.3–§16.5 |
| Part III `45`–`46`, `JQ`–`JT`, `JX`, `JZ`, `KB` | Canonical Algorithm Registry (`ALG-*`), Mechanical Profiles, Golden Vectors | §16.6 (consolidated canonical 36-algorithm registry inside monolith; external bundle manifests below retired) |
| Appendices `JY`, `KA`, `KC`–`KQ` & Part IV (`BiDi-PGCG v5.3`) | External Specification-Package Python Validators, `REQ-*` JSON Ledgers & Legacy Bidi-PGCG | **Retired** (superseded directly by this self-contained single-file `ISLWE-MONO-SPEC-3.0`, `verify_doc_counts.py`, and `sync_spec.py`) |

---

# Appendix B — Open Items

**Open items: `0` (all specification ambiguities, carried-forward contracts, named types/profiles, canonical `ALG-*-v3` contracts, and external input pins are resolved).**

**Decided in `3.0.21` where the base document `3.0.2` is silent or contradicts itself:**

| Question | Decision |
|---|---|
| Order of work (§16.5) | Light and darkness before Phase 10; `A2`/`A3` ray tracing and `F3` stay locked until it passes |
| Amounts of rock, passages and places; sizes of built places | §6.1.2 and §10.1.2. They `MUST` be tried on the map of one Region before rock is carved from it |
| Darkness | The default (§1.1). The player has a setting for brightness, which lights nothing that has no light |
| Worlds made by earlier versions | They keep their layout (Appendix C). New worlds get the layout of §6 and §7.4 |
| Cloud synchronization, `U-CINE` (`S17`), recorded voice packs, vendor upscalers (§14.5), glTF export (§1.3), Edge-LLM prose (§15.4) | Later. Each stays a requirement of a build that claims it |
| Replay of a played game (§16.1.5) | Needs a version of the container of its own. What is there until then is called a test of the simulation |

**Chosen in the sense of the base document, and open to change:** the probes of `A0`/`A1` know the direction of light (§14.3), at about four times the memory of one band; the finest mesh has cells of `256 mm`, and what is finer is in the material (§7.4 item 1); beyond the `3 × 3 × 3` cube everything moves without touching (§11.4 item 3); rock dampens sound as §11.4 says; the numbers of §10.2.1 hold for one section of a dungeon; a passage is at least `680 mm` wide (§6.1.1); whoever is in the `3 × 3 × 3` cube asks for `R4` (§11.4 item 3); `F3` shows water and never moves the masses of the world (§8.1); the search over the walkable ground is the engine's own (§12.3).

---

# Appendix C — Layout of Worlds Made before the Region Layout

Every world made by a `2.x` or `3.x` program before the layout of §6 and §7.4 has one room in each chunk. Such a world stays playable with its rock, its edits and its places, by the generator bundle that its save names. This appendix describes that layout for those worlds. It `MUST NOT` be used for a new world, and nothing in it is a requirement of §6 or §7.4.

- **Water Table:**
  Evaluated at global horizontal coordinates via `sample_water_table_y_mm`:
  $$W(x, z) = -185{,}000\text{ mm} + \operatorname{mul\_q16}(\text{fbm\_gradient\_noise3}(\text{0xA901u}, 524{,}288\text{ mm}, 3),\; 120{,}000) + \operatorname{mul\_q16}(\text{grad\_noise3\_q16}(\text{0xA902u}, 131{,}072\text{ mm}),\; 24{,}000)$$
- **Radii:**
  1. `IceCave` (`CryoGlacialShelf && T < 273,150 mK && regime == 0`, radius `3,600 mm`);
  2. `EvaporiteGeode` (`rock == EvaporiteGypsum && thermal_plume_mK > 2,000`, radius `7,800 mm`, `is_megachamber`);
  3. `LavaTube` (`rock.lava_tube_host`, radius `4,200 mm`);
  4. `HypogeneSulfuric` (`dy_w < -12,000 mm && h2s_upwelling`, radius `16,000 mm` [up to `64 m` cupola], `is_megachamber`);
  5. `rock.soluble_for_karst`: `VadoseKarst` (`dy_w > +4,000 mm`, `mul_q16(3400, k)`), `EpiphreaticKeyhole` (`|dy_w| <= 4,000 mm`, `mul_q16(3800, k)`), or `PhreaticConduit` (`dy_w < -4,000 mm`, `mul_q16(3600, k)`);
  6. `TalusCollapse` (`rock.base_gsi < 45 || effective_gsi < 45`, radius `4,800 mm`);
  7. `TectonicFissure` (`in_damage_zone || fracture_accepted`, radius `2,600 mm`);
  8. Intact non-soluble un-faulted host rock (`causal_cave_present = false`, tight `1,900 mm` portal-only jointing).
- **Skeleton of a Chunk:**
  Synthesizes $12 + \operatorname{uniform\_int}(21)$ base nodes plus coupled vertical shaft top/bottom pairs ($\le 36$ nodes total; Node `0` hub at local `{16,384, 14,000, 16,384} mm` with `suggested_radius_mm`; other nodes in `[4,000..28,767] × [5,000..26,999] × [4,000..28,767] mm` with radius `[1,300..4,099] mm`; vertical shafts separate upper rim `[22,500..26,999] mm` from lower sump by `10,500 mm`, minimum `5,000 mm`). Edges use uniform clamped 4-point cubic B-splines ($B_0(t)=\frac{(1-t)^3}{6}, B_1(t)=\frac{3t^3-6t^2+4}{6}, B_2(t)=\frac{-3t^3+3t^2+3t+1}{6}, B_3(t)=\frac{t^3}{6}$) with deterministic perpendicular lateral meander `±1,800 mm` and vertical meander `±600 mm`.
- **Openings:**
  Non-forced lattice boundary faces open via `bernoulli_raw` on `"ISLWE/PORTAL/3D"` with $p_{\text{horiz}} = 0.40$ (`26214/65535`) and $p_{\text{vert}} = 0.16$ (`10486/65535`).
- **Order of the Ore Models:** coal seam (only where `rock.combustible_seam && regime == EpiphreaticKarstCoal`), contact skarn, hydrothermal vein, bedded sulfide, karst precipitate, placer.
- **Residency:**
  - **Inner `3 × 3 × 3` Cube (`27` chunks, `98.304 m` edge):** Pinned at `LOD0` (`1,024 mm` contour cells, full `R4` collision, Cluster DAGs, lights, and props); never evicted while inside the active `3³` cube.
  - **Outer `5 × 5 × 5` Horizon Shell (`98` shell slots out to `163.840 m`):** Scheduled selectively at `LOD1` (`2,048 mm` cells) for sightline-connected chunks across every tier (`A0`–`A4`), prioritized below `LOD0` during LRU eviction.
  - **Far `7 × 7 × 7` Megachamber Horizon (`LOD2`, `4,096 mm` cells out to `229 m`):** Handed off seamlessly beyond `229 m` into §7.3 Region-scale Cluster DAG macro-clusters (`A0`–`A3`), bounded by per-tier mesh/plan budgets (`A0: 48` meshes / `256` plans; `A1: 96` / `320`; `A2: 160` / `512`; `A3: 256` / `768`) and evicted in strict LRU order (`LOD2 -> non-pinned LOD1 -> out-of-cube LOD0`).
- **Plan of a Chunk:**
  - `ensure_plan(cx, cy, cz)` queries `sample_geology`, `sample_cave`, `sample_hydrology`, and 6-face `compute_shared_portal_3d`, assigns causal `ChunkArchetype` (`NaturalCavern`, `AncientDungeon`, `DelverMine`, `CrystalRift`, `SeleniteGeode`, `FloodedGrotto`, `LavaTubeGallery`, `AbyssalVentChamber`, `SubterraneanSettlement`), and builds the chunk `SdfGraph` BVH + horizontal/vertical capsule arrays.
  - **Restated in 3.0 Solid-Negative Convention (§1.2):** World SDF starts at background rock `d_world = -16,384 mm` (solid). Over the `3 × 3 × 3` neighbor `ChunkPlan`s:
    1. Each chamber shell ($D_{\text{shell}} > 0$ inside void) applies its **scoped local floor** $D_{\text{ch}} = \min(D_{\text{shell}},\; y - y_{\text{local\_floor}}(x, z))$ and carves void via $\operatorname{smax}(D_{\text{world}}, D_{\text{ch}}, 1{,}250\text{ mm})$;
    2. Horizontal N/S/E/W portal/skeleton capsules (`+3.2 m` halo overlap, lerped local floor) carve via $\operatorname{smax}(D_{\text{world}}, D_{\text{cap}}, 1{,}150\text{ mm})$;
    3. Vertical Up/Down shafts unite **after** chamber floors via $\operatorname{smax}(D_{\text{world}}, D_{\text{shaft}}, 850\text{ mm})$, punching cleanly across vertical chunk layers without sealing deeper $c_y$;
    4. Sparse `Dcal` `128 mm` brick edits and solid speleothems/talus ($\min(D, D_{\text{solid}})$) apply, with fast early-out outside `[-2,400 mm, +3,200 mm]` before adding deterministic `WorldKey`-keyed `Q16.16` rock relief.

<!-- END ISLWE-MONO-SPEC-3.0 (v3.0.21) -->
