# Specification Conformance & Implementation Status

[`SPECIFICATION.md`](../SPECIFICATION.md) is the 16-part **`ISLWE-MONO-SPEC-3.0.3`** engineering blueprint for **Procedural Dungeons (ISLWE)** (`SpecificationClosed` — Appendix B has `0` open items). Detailed requirement-by-requirement tracking lives in [`docs/CONFORMANCE.md`](CONFORMANCE.md), and every CI run, tracked local log (`docs/verification_logs/`), golden-hash check, and benchmark is recorded in [`docs/VERIFICATION.md`](VERIFICATION.md).

## Summary Counts (Derived from [`docs/CONFORMANCE.md`](CONFORMANCE.md) and [`docs/VERIFICATION.md`](VERIFICATION.md))

- **Claim Level (`§1.1`):** **`SpecificationClosed`** (`SPECIFICATION.md` `v3.0.3` Appendix B = `0` open items). The current `v2.3.3` CMake baseline targets `ISLWE-MONO-SPEC-3.0.3` and does **not** claim `ConformancePassing` or `CommercialAccepted`.
- **`ISLWE-MONO-SPEC-3.0.3` Conformance Ledger Rollup (`121` tracked units across `§1.1–§16.6`, Gates/Panels, `S01`–`S18`, and `36` `ALG-*-v3`):** **`12` `verified`** (`6` invariant `§` sections + `6` `ALG-*-v3` contracts guarded in `v2.3.3` CI), **`0` `implemented`**, **`104` `open`** (`53` sections pending M2–M3 `3.0.3` work, `4` `3.0.3` KAT Gates, `18` `S01`–`S18` scenes, `29` `ALG-*-v3`), **`3` `hardware-gated`** (Visual, Audio/Music, Accessibility Human QA Panels), **`2` `deferred`** (`ALG-TTS-UNITSELECT-v3` and Fluent TTS Human QA Panel for optional `ProductionVoice`).
- **Active `v2.3.3` Baseline Verification Snapshot (`2.3.3` release `v2.3.3` @ `cc5f663` & `main` CI — 9/9 Green Jobs):**
  - **Legacy 8-Gate CMake Suite:** **`6,212` executed assertions across `1,639` distinct check sites** (`0` failures) — Gate 1 (`311` assertions / `220` sites), Gate 2 (`34` / `34`), Gate 3 (`552` / `340`), Gate 4 (`3,597` / `292`), Gate 5 (`228` / `101`), Gate 6 (`368` / `259`), Gate 7 (`935` / `292`: `744`-entry Klatt lexicon provenance unconfirmed + `27` baseline procedural 3D recipes), and Gate 8 (`187` / `101`, verified on **Mesa Lavapipe + Khronos Vulkan Validation Layers** [`0` errors] in Linux GCC 14 & Clang 18 CI and local **Intel Iris Xe** hardware).
  - **Cross-Config & Cross-Compiler Determinism:** `70/70` golden hash keys (`5` canonical seeds `42, 108, 777, 2026, 99999`, `headless_*_hash == game_*_hash`) verified bit-for-bit across GCC 14 `Dev == Release == Determinism == Headless` and **Windows MSVC == Linux GCC 14 == Linux Clang 18** (`CI-07`–`CI-16`).
  - **Sanitizers, Fuzzers, Coverage, Packaging & Static Analysis:** Linux Clang 18 **ThreadSanitizer** (`linux-tsan`), **LLVM Source Coverage** (`linux-coverage`), **ASan + LSan + UBSan** across Gates 1–8 + **5 `libFuzzer` targets** (15 s each, `0` crashes), **`clang-format-18` / `clang-tidy-18 --warnings-as-errors`**, headless **Weston Wayland + `Xvfb` XCB + `ALSA null`** smoke checks, and `release.yml` reproducible packaging (`REL-2.3.3`) all pass **100% green**.

---

## Legends (`ISLWE-MONO-SPEC-3.0.3` Transition)

| Status | Meaning |
| :--- | :--- |
| **`verified` (in `3.0.3`)** | Contract survives identically from `v2.3.3` and is actively guarded by automated CI tests. |
| **Partial (`v2.3.3` Baseline / `3.0.3` `open`)** | A `v2.3.3` implementation runs and passes legacy CI gates, while `3.0.3` architectural changes (`120 kHz` time, solid-negative SDF `D < 0`, `libs/L*` 18-target DAG, Ring-1 lockfile, `Manifold`+`Jolt`, Cluster-DAG VisBuffer, `SDL3`, `HarfBuzz`, `FileHeaderV3`) remain **open** for Milestones M2–M3. |
| **Open / Hardware-Gated / Deferred** | Not yet implemented for `3.0.3`, requires physical GPU/audio/human panel QA outside CI (`hardware-gated`), or explicitly deferred optional `ProductionVoice` (`deferred`). |

---

## 1. Specification Status Matrix (`§1`–`§16`)

| Spec Part | Subsystem / Scope (`ISLWE-MONO-SPEC-3.0.3`) | `v2.3.3` Baseline | `3.0.3` Ledger Status | Primary Source / Migration Target | Recorded Coverage & Remaining `3.0.3` Scope |
| :--- | :--- | :---: | :---: | :--- | :--- |
| **§1** | Charter, Flat-Authority Conventions (`D < 0`), Tiers `A0–A4`, Ring-0/Ring-1 Lock | **Baseline (`v2.3.3`)** | **Open** (M2) | `CMakeLists.txt` -> `third_party.lock.toml` | `v2.3.3` compiles with zero 3P libs; `3.0.3` `D < 0` SDF inversion, `120 kHz` chronology, and Ring-1 vendoring (starting with `zstd` in `3.0.0`) begin in M2. |
| **§2** | Compiler FP Discipline, 18-Target `libs/L*` DAG, Offline SPIR-V & `islwe_tablegen` | **Baseline (`v2.3.3`)** | **Open** (M2) | `islwe_*` (`19` targets) -> `libs/L*` (`18` targets) | `MSVC`, `GCC 14`, `Clang 18` pass CI on x64; `VerifyDependencyLock.cmake`, `islwe_tablegen`, `18`-target migration & ARM64 determinism are M2 work. |
| **§3** | `120 kHz` `WorldTime`, Checked 64/128/256 Math, `Q16.16` KATs, `BLAKE3`/`Philox`, Coords & Config | **Baseline (`v2.3.3`)** | **Open** (M2) | `islwe_{core,math,config}` -> `L0_core`, `L1_{math,config}` | `CRC-32C`, `BLAKE3-256`, `Philox` V2, `Q16.16`, `orient3d_mm` pass Gate 1–2 (`311` + `34`); `120 kHz` ticks, `u64` Philox counter & `INT64_MIN` §3.3.1 KATs are M2. |
| **§4** | 23-Channel Single-Owner World Store, Tick Barrier, `56B` `UPGX` & `86B` `FluxReceipt` | **Baseline (`v2.3.3`)** | **Open** (M2) | `islwe_world` -> `L3_world` | Legacy `20`-channel `resolve_proposals_deterministic` passes CI; `23` channels, operator splitting, and `56B`/`86B` wire receipts are M2. |
| **§5** | Tectonic Voronoi, 6 Depth Regimes, Canonical 12 `RockUnit`s, Faults & 6 Ore Models | **Implemented** | **`verified`** | `islwe_generation/src/geology.cpp` -> `L4_generation` | `§5.1`, `§5.2` (12/12 `RockUnit`s), `§5.3`, and `ALG-GEO-{PROVINCE-VORONOI,STRATA-IMPLICIT,ORE-DISPATCH}-v3` guarded in `gate_4` + `verify_doc_counts.py`. |
| **§6** | Regional 9-Process Speleogenesis (`IceCave`), N-Way Weaving & 8 Speleothems | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_generation/src/speleogenesis.cpp` -> `L4_generation` | 8-process piezospeleogenesis & 8 grounded speleothems pass `gate_4`; `4.194 km` region scale, `IceCave` process 9 & `VerticalMorphologyProfile` open for M3. |
| **§7** | Sparse `128 mm` SDF Bricks ($D < 0$), 6-Face QEF Dual Contour, Cluster DAGs & Streamer | **Baseline (`v2.3.3`)** | **Open** (M2/M3) | `islwe_geometry` -> `L2_geometry`, `L8_runtime` | Legacy QEF Surface Nets passes `gate_3` (`552`); solid-negative $D < 0$ inversion, `meshoptimizer` Cluster DAG & `L2_geometry` streamer unification open. |
| **§8** | 4-Tier Hydrology (`F0`–`F2` Authoritative `Hcal`, `F3` Presentation), AMD & Freeze-Thaw | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_simulation/src/hydrology*` -> `L5_simulation` | `0 mL` conserved `HydroGraph` + `FlashFloodGrid` passes `gate_4`; HLL positivity, `F3` APIC presentation domain, and `334 kJ/kg` freeze-thaw open. |
| **§9** | 3-Zone / `16×3×16` Gas, Cavern Wind, Davy Lamp, Hoek-Brown & `Manifold`+`Jolt` Collapse | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_simulation` -> `L5_simulation`, `L4_physics` | `1 µmol` conservation & Davy halo pass `gate_4`; `8`-species gas (`Radon_Spores`), `120 kHz` fire, `Manifold` fracture & Jolt `PhysicsSemanticCommit` open. |
| **§10** | Attributed Grammars, `ConstraintCoordinator`, 3D BSP Dungeons (`§10.2` `verified`), Mines & Cities | **Partial** | **`verified` (§10.2) / Open** | `islwe_generation/src/constructed_spaces.cpp` -> `L4_generation` | `§10.2` (`ALG-DUNGEON-GRAMMAR-v3`) 3D BSP + dominator non-softlock proof guarded in `gate_4`; `ConstraintCoordinator`, `MotifDefinition`, `Mine`/`City` `3.0.3` updates open. |
| **§11** | `HistoricalFrontier`, 12 Troglomorphic Species (`§11.2` `verified`), 18 Goods / 12 Recipes (`§11.3` `verified`), Sensory AI & `ClockSession` | **Partial** | **`verified` (§11.2–§11.3) / Open** | `islwe_simulation/src/living_world.cpp` -> `L5_simulation` | `12` species (`§11.2`), `18` goods & `12` gram-conserved recipes (`§11.3`) pass `gate_5` (`228`) + `verify_doc_counts.py`; lazy `FrontierContract`, tri-modal AI, and `ClockSession` open. |
| **§12** | 6-Mode Character Controller, Siphon Diving, `R4` Skeletal/IK/Ragdoll & 4-Tier `Recast`/3D Nav | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_{physics,navigation}` -> `L4_{physics,navigation}` | Macro (`ALG-NAV-HIER-ASTAR-v3`) & local `512 mm` (`ALG-NAV-VOLUME-SPARSE3D-v3`) paths pass `gate_4`; `Recast/Detour`, `ORCA`, IK/ragdoll open for M3. |
| **§13** | Non-ML 3D Asset Synthesis (`27+1` -> `28` Recipes) & 12 Coupled PBR Classes / SVT | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_media` -> `L5_media` | `27` legacy recipes (`27/28` matched in `verify_doc_counts.py`) + 12 PBR classes pass `gate_7` (`935`); `Manifold` sub-mm CSG (`species.echo_stalker` #28) & SVT baker open. |
| **§14** | Render Graph, 64-Bit VisBuffer (`visbuffer_shade.comp`), Lighting/RT, & `UPG_BACKEND_V1_H` | **Baseline (`v2.3.3`)** | **Open** (M3) | `islwe_render_vk` -> `L7_render_vk` | Forward GGX passes `gate_8` (`187` Lavapipe + Iris Xe); Raster-first VisBuffer `A1`, `A4` REFIMG oracle, `A2`/`A3` RT/PT & C11 ABI open for M3 Phases 10–11. |
| **§15** | 48 kHz Audio/FDN/HRTF, DP Music, `744`-Word Klatt / Unit-Select, HarfBuzz Bidi UI & `SDL3` | **Baseline (`v2.3.3`)** | **Open / Deferred** | `islwe_{audio,text,platform}` -> `L6_{audio,text,platform}` | `744`-entry Klatt (`provenance unconfirmed`), 8-line FDN, and UAX #9 repertoire pass `gate_7`; `cmudict`, Unicode 16.0.0 UCD, `HarfBuzz`/`FreeType`, `SDL3` open; `ALG-TTS-UNITSELECT-v3` `deferred`. |
| **§16** | `.islwe` V3 (`192B`/`64B`/`116B`/`128B`/`124B` + `ZstdFrame`), `ISLWE-REPLAY-V3`, `8` CLIs, `S01`–`S18`, Gates & Registry | **Baseline (`v2.3.3`)** | **Open / Hardware-Gated** | `islwe_persistence`, `apps/*`, `tests/*` | V2 `WLD4`/`PLS3` & `8` CLIs pass `gate_6` (`368`); V3 container + `zstd`, `ISLWE-REPLAY-V3`, `S01`–`S18`, `3.0.3` KAT Gates 1–4 `open`; 3 Human QA Panels `hardware-gated`. |

---

## 2. Manual Physical-Hardware & Remote CI Verification Checklist

*(Last reviewed: `2026-12-10` on `spec/m1-07-swap` at `ISLWE-MONO-SPEC-3.0.3` swap.)*

- [x] **Clean-tree historical `v2.3.1` runs, `v2.3.2` release dry-run & `v2.3.3` `REL-2.3.3` release (`2026-12-07..10`):** Recorded in [`docs/VERIFICATION.md`](VERIFICATION.md) with 9/9 green CI runs `CI-07`–`CI-16`.
- [x] **Vulkan Khronos Validation Layers & Mesa Lavapipe cross-GPU comparison (`fix/2.3.2`..`main` CI):** `19/19` Gate 8 reference PPMs pass with `ISLWE_VK_VALIDATION=1` (`0` validation errors) on Mesa Lavapipe alongside local Intel Iris Xe (`V-23`).
- [ ] **Phase 10 `A1` Navigable Raster Pilot Hardware Gate (`§16.5`):** Pass `S01 DARK`, `S02 WEAVE`, `S04 MEGA`, `S05 WATER`, `S06 SIPHON`, and `S13 MATERIAL` on target `A1` hardware (`60 Hz` / `16.67 ms` p95) before unlocking Phase 11 RT/PT.
- [ ] **Physical Linux speaker audio auditioning & USB gamepad (`§15.6`, `§16.4`):** Verify live `48 kHz` audio DSP (`0` underruns) and physical Wayland / XCB input + USB controller support on desktop hardware.
- [ ] **Independent Human QA Panels (`§16.4` Required for `CommercialAccepted`):** Visual & Experiential Panel (`>= 5` blind reviewers), Audio & Music Panel (`>= 5` reviewers), and First-Session & Accessibility Usability Testing (`1.75x` + RTL Arabic).
