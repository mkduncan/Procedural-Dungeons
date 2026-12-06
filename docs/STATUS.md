# Specification Conformance & Implementation Status

[`SPECIFICATION.md`](../SPECIFICATION.md) is the 20-part engineering blueprint for **Procedural-Dungeons (ISLWE)**. To keep implementation completeness separate from test-environment boundaries, this matrix tracks **Implementation Status** and **Verification Level** in two distinct columns (`162,356` executed assertions across 8 CTest gates, verified in CI by [`scripts/verify_doc_counts.py`](../scripts/verify_doc_counts.py)).

## Summary Counts

- **Implementation Status (20 Parts):** **`20` Implemented** (all 20 specification parts are implemented and wired into shipped executables under `apps/`), **`0` Library and tests only**, **`0` Not implemented**.
- **Verification Level (20 Parts):** **`16` Verified in CI (all targets)**, **`4` Verified in CI (software / headless environment; physical hardware outside CI)** — specifically Parts `14`, `16`, `17`, and `19`, where physical Linux speaker hardware, physical Linux desktop Wayland/X11/USB-gamepad sessions, and discrete desktop GPU `60 FPS` timing cannot be exercised on headless CI runners.

---

## Legends

### Implementation Status

| Status | Meaning |
| :--- | :--- |
| **Implemented** | Specification contract is implemented, called by at least one shipped executable in `apps/`, and covered by automated tests. |
| **Library and tests only** | Implemented in an `islwe_*` library with no caller in any shipped executable (`apps/*`). *(Currently `0`.)* |
| **Not implemented** | Specified behavior is absent from the current tree. *(Currently `0`.)* |

### Verification Level

| Level | Meaning |
| :--- | :--- |
| **CI Verified** | Fully verified on every CI run across Windows MSVC, Linux GCC 14, and Linux Clang 18 (plus ASan+LSan+UBSan and 3-compiler hash diff). |
| **CI Software / Headless** | Verified in CI using software/headless harnesses (Mesa Lavapipe Vulkan 1.3 + Khronos validation layers, headless Weston Wayland, `Xvfb` XCB, ALSA `null` PCM, offline audio spectral/hash audit, recorded `evdev`/`js0` gamepad packets); physical-hardware checks remain manual (see Section 3). |

---

## 1. Conformance Matrix (Parts 1–20)

| Spec Part | Subsystem / Contract | Implementation Status | Verification Level | Primary Source Files | Shipped Callers (`apps/*`) | Automated Coverage & Boundaries |
| :--- | :--- | :---: | :---: | :--- | :--- | :--- |
| **Part 1** | Core Axioms (no 3rd-party engine libs, 1 mm integer space, $\Theta$ vs. $\mathcal{K}$, determinism) | **Implemented** | **CI Verified** | All `islwe_*` libraries | All 8 executables | Gates 1–8 (`162,356` assertions), `islwe_game --determinism-check --seed`, 3-compiler hash diff (genesis, 1T/4T `simulate`, 1T/4T `simulate-heavy`, chunk SDF/LOD0–2 meshes, offline 48 kHz audio mix). |
| **Part 2** | Acyclic Layered CMake Build, SPIR-V & Wayland Protocol Codegen | **Implemented** | **CI Verified** | `CMakeLists.txt`, `CMakePresets.json`, `cmake/{CompileSpirvHeader,VerifyLayering}.cmake`, `islwe_platform/CMakeLists.txt` | All build targets | Configure-time `islwe_verify_target_layering()` over 17 engine libs (Layers `0..7`) + 2 Layer-8 app-support libs + Linux `wayland-scanner` `xdg-shell` codegen. |
| **Part 3** | Checked 64/128 Math, `Q16.16`, BLAKE3, CRC32C, Philox, 3D Coords, Noise, Exact 256-Bit Predicates, JSON, Config | **Implemented** | **CI Verified** | `islwe_core/`, `islwe_math/`, `islwe_config/` | All 8 executables | Gate 1 (`123` assertions, including CMake version sync), Gate 2 (`25` assertions), Gate 3 (`orient2d_mm` in `infinite_world_planning.cpp`, `orient3d_mm` in `surface_nets.cpp`). |
| **Part 4** | Volumetric SDF DAG (`SdfGraph`), Sparse $16^3$ Bricks, QEF Surface Nets (3 LODs) | **Implemented** | **CI Verified** | `islwe_geometry/src/{sdf_graph,sparse_volume,surface_nets}.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless`, `islwe_bench` | Gate 3 (`7,950` assertions): `SdfGraph` alcoves evaluated in `eval_world_sdf_3d`, `SparseChunkVolume`, 6-face QEF Surface Nets (`LOD0`–`LOD2`, closed 2-manifold, `< 1e-6 m` seam error, `1T == 4T`). |
| **Part 5** | Typed World Channels, `resolve_proposals_deterministic`, & Async `StreamDirector` | **Implemented** | **CI Verified** | `islwe_world/src/{channels,stream_director,mod_sandbox}.cpp` | `islwe_game`, `islwe_editor`, `islwe_headless`, `islwe_worldtool`, `islwe_assetc` | Gates 3, 5, 6: typed channels (including `SpatialGasGrid`), `StreamDirector`, `.islwepak` path sandboxing, and order-invariant `resolve_proposals_deterministic` in `step_rock_mechanics`. |
| **Part 6** | 3D Geology, 12 Rock Units, 6 Depth Regimes, Intrusions, Dipping Faults, 6 Ore Models | **Implemented** | **CI Verified** | `islwe_generation/src/geology.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless`, `islwe_worldtool` | Gate 4 (`119` assertions), `islwe_worldtool seedscan`, `islwe_headless hash-geometry`. |
| **Part 7** | Piezometric Speleogenesis (8 Processes), $\mathbb{Z}^3$ Spanning Portal Lattice, 8 Speleothem Classes | **Implemented** | **CI Verified** | `islwe_generation/src/speleogenesis.cpp`, `apps/game/infinite_world_{planning,sdf}.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless` | Gates 3, 4: boundary-keyed 3D spanning portal connectivity verified over $11^3$ chunk neighborhoods and per-plane horizontal lattices. |
| **Part 8** | Conserved Hydrology, Coupled `FlashFloodGrid`, 3-Zone & `SpatialGasGrid`, Safety Lamp, Fire, AMD, Hoek-Brown | **Implemented** | **CI Verified** | `islwe_generation/src/hydrology.cpp`, `islwe_simulation/src/{hydro_gas_fire,rock_mechanics}.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless` | Gates 3, 4, `simulate-heavy`: conserved `HydroGraph` + coupled `32×32` `FlashFloodGrid` (`1 mL` exact) and 3-zone + `16×3×16` `SpatialGasGrid` (`1 µmol` exact) parallelized across chunks. *(2.5D pipe-model water & `16×3×16` 3D gas grids, not full Navier-Stokes CFD.)* |
| **Part 9** | Dungeons (`generate_dungeon`), Mines (`plan_mine`), Multi-Chunk Subterranean Settlements & Hydraulic Works | **Implemented** | **CI Verified** | `islwe_generation/src/constructed_spaces.cpp`, `apps/game/infinite_world_{planning,spawning,sdf,meshing,scene,geom_helpers}.*` | `islwe_game`, `islwe_showcase`, `islwe_editor` | Gates 3, 4, 8: wired into `ensure_plan` and inspected in `islwe_editor`; multi-chunk `SubterraneanSettlement` links `(0,0,1)` and East Annex `(1,0,1)` across a vaulted canal arcade. |
| **Part 10** | Pre-Play History ($\Theta$), 12-Species Ecology, 18-Good/12-Recipe Economy, Sensory AI, $\mathcal{K}$, `R0`–`R4`, Parallel Ticks, Replay V2 | **Implemented** | **CI Verified** | `islwe_simulation/src/living_world.cpp`, `apps/headless/main.cpp`, `apps/game/main.cpp` | `islwe_game`, `islwe_editor`, `islwe_headless`, `islwe_worldtool` | Gate 5 (`99` assertions), `simulate-heavy`, CI replay & 1T/4T 3-compiler hash checks (`ISLWE-REPLAY-V2` in [`REPLAY_FORMAT.md`](REPLAY_FORMAT.md)). |
| **Part 11** | 6-Mode Character Physics, Rotational 6-DOF Rigid Bodies, XPBD Tethers, Thermoregulation & Two-Tier 3D Navigation | **Implemented** | **CI Verified** | `islwe_physics/src/physics.cpp`, `islwe_navigation/src/navigation.cpp`, `apps/game/infinite_world_{physics,entities,interactions,scene}.cpp` | `islwe_game`, `islwe_showcase` | Gates 3, 4, `simulate-heavy`: `PhysicsWorld::move_character`, `survey_hammer_echolocation_probe`, `NavigationRuntime::find_macro_path_3d`, and rotational 6-DOF rigid bodies (`QuatQ16`, `ang_vel_mrad_s`, `inertia_g_mm2`, torque, rolling, `quat_to_basis3`). |
| **Part 12** | V2 `.islwe` Container, `LzBlock`/`FramedLzBlock`, Dual 128B Superblocks, 7-Phase Recovery, Compaction | **Implemented** | **CI Verified** | `islwe_persistence/include/islwe/persistence/lz_block.hpp`, `islwe_persistence/src/container_v2.cpp` | `islwe_game` (`F5`/`F9`), `islwe_showcase`, `islwe_worldtool`, `islwe_headless` | Gate 6 (`77` assertions): dual superblock A/B fallback, CRC32C/BLAKE3 tamper rejection, LZ ratio-bomb bounds, phased commit fault injection (`1..6`), compaction. |
| **Part 13** | 27 Procedural 3D Subject Recipes & 12 Coupled PBR Material Classes | **Implemented** | **CI Verified** | `islwe_media/src/{geometry_assets,materials}.cpp`, `apps/mediagen/main.cpp` | `islwe_showcase`, `islwe_mediagen` | Gate 7 (`153,834` assertions), `islwe_mediagen`, `verify_doc_counts.py`: all `27` addressable `(AssetFamily, subject_id)` recipes and 12 coupled PBR classes compiled and verified. |
| **Part 14** | 48 kHz Physical Audio, Early Reflections + Sabine FDN, Cultural Music, Klatt/OS Speech, Arabic Bidi | **Implemented** | **CI Software / Headless** | `islwe_media/src/{audio_synth,voice_klatt}.cpp`, `islwe_audio/src/audio_engine.cpp`, `islwe_text/src/text_shaper.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_bench` | Gate 7 (`153,834` assertions), `islwe_bench --hash-audio` (3-compiler identical 48 kHz mix hash + spectral purity + speech formant ratio), `744`-word Klatt lexicon, localized HUD archetype display names (`en`/`ar`/`en-XA`), and Linux ALSA `null` PCM setup/write. Audible playback on physical Linux speakers is outside CI (Section 3). |
| **Part 15** | Infinite $\mathbb{Z}^3$ Async Streamer, 3-Tier LOD, Floating-Origin Rebasing, Respawn & Breadcrumb Beacon | **Implemented** | **CI Verified** | `apps/game/infinite_world_{planning,spawning,sdf,physics,entities,interactions,meshing,scene}.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_bench` | Gates 3, 8, `islwe_game --determinism-check --seed`: bit-identical `1T == 4T` chunk meshing, zero seam cracks, LRU eviction, explored-only return beacon. |
| **Part 16** | Vulkan 1.3 Renderer (Dynamic Rendering, Sync2, `vkQueueSubmit2`), Wet Clearcoat PBR, 12-Tap Shadow Cubemap | **Implemented** | **CI Software / Headless** | `islwe_render_vk/src/{renderer_internal.hpp,renderer_init.cpp,renderer_frame.cpp,immediate_deck.cpp}`, `islwe_render_vk/shaders/*.{vert,frag}` | `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_bench` | Gate 8 (`129` assertions: 4 `256×144` PPM reference checks with documented tolerances, Khronos validation layers on both Linux GCC & Clang, ASan+LSan+UBSan with driver-scoped `tests/lsan_lavapipe.supp`), GPU timestamp queries, and `VK_EXT_memory_budget` VRAM reporting. Hardware GPU rendering is verified locally on Intel Iris Xe; CI uses Mesa Lavapipe. |
| **Part 17** | Cross-Platform Windowing (Win32 / `xdg-shell` Wayland / XCB), Gamepad (`XInput`/`evdev`/`js0`), Loopback QA Server & Queue-Paced Audio | **Implemented** | **CI Software / Headless** | `islwe_platform/src/platform.cpp`, `apps/game/loopback_server.cpp`, `islwe_audio/src/audio_engine.cpp` | `islwe_game`, `islwe_showcase`, `islwe_editor` | Gates 3, 7 (recorded `evdev` + `js0` packet decoder tests), 8; Linux CI headless **Weston** (`[ISLWE] platform_backend=wayland`) & **`Xvfb`** (`[ISLWE] platform_backend=xcb`) + ALSA `null` on both GCC & Clang. Physical Linux desktop, speaker, and USB gamepad hardware remain manual (Section 3). |
| **Part 18** | Shipping Game, QA Workbench, Causal World Editor, Launchers, Linux/Windows Releases & 5 CLI Tools | **Implemented** | **CI Verified** | `apps/{game,showcase,editor,headless,worldtool,mediagen,assetc,bench}/`, `launch_*.{cmd,sh}`, `scripts/package_linux_release.sh` | All 8 executables | CI tests all 8 CLI tools, `--smoke`, replays, `--verify-budgets`, all 3 `.sh` launchers under Weston & `Xvfb`, and unpacked Linux release tarball smoke tests. |
| **Part 19** | Mod Sandboxing, Input Bounds, Automated Budgets, Quality-Tier Invariance & Accessibility | **Implemented** | **CI Software / Headless** | `islwe_world/src/mod_sandbox.cpp`, `islwe_config/src/config.cpp`, `apps/game/main.cpp`, `apps/bench/main.cpp` | `islwe_game`, `islwe_assetc`, `islwe_bench`, `islwe_worldtool` | Gates 1, 6, `islwe_game --verify-budgets --runs 3`, `islwe_bench --runs 3` (`sim_tick_avg_us <= 4000`, `chunk_lod0_mesh_us <= 85000` in `NDEBUG`, `working_set_bytes <= 640 MiB`, `estimated_vram_bytes <= 512 MiB`, `main_thread_mesh_stalls == 0`, `audio_block_avg_us <= 600`). Hardware `60 FPS` (`16.6 ms`) GPU frame rate is hardware-dependent and measured outside Lavapipe CI (Section 3). |
| **Part 20** | Known-Answer Oracles, 8-Gate Suite, Linting & Doc-Drift Guards | **Implemented** | **CI Verified** | `tests/islwe_tests/{main,gate_*}.cpp`, `scripts/{verify_doc_counts,generate_bench_table,check_format,run_clang_tidy}.py`, `.github/workflows/ci.yml` | `islwe_tests` | All 8 CTest gates (`162,356` assertions), `clang-format-18`, `clang-tidy-18 --warnings-as-errors`, 3-compiler hash diff (sim, heavy-sim, geometry, audio), ASan+LSan+UBSan Gates 1–8, Khronos validation on both Linux compilers, and doc/citation/benchmark-table drift checks. |

---

## 2. Subcomponent Wiring Audit

All 12 subsystems audited during `v2.0` -> `v2.1` remain wired into shipped executables and verified in CI (`0` library-and-tests-only, `0` unimplemented):

| Subsystem | Wired In (`apps/*` / Engine) | Automated Verification |
| :--- | :--- | :--- |
| Exact 256-bit predicates (`orient2d_mm`, `orient3d_mm`) | `islwe_geometry/src/surface_nets.cpp`, `apps/game/infinite_world_planning.cpp` | Gates 2 & 3 |
| Evaluable CSG DAG (`SdfGraph`) | `apps/game/infinite_world_sdf.cpp`, `apps/editor/main.cpp` | Gate 3 |
| Deterministic channel proposals (`resolve_proposals_deterministic`) | `islwe_simulation/src/rock_mechanics.cpp` | Gate 5 (`1T == 4T` & order-invariance) |
| Coupled multi-chunk `FlashFloodGrid` spillover & surge drag | `apps/game/main.cpp`, `apps/game/infinite_world_physics.cpp`, `apps/headless/main.cpp` (`simulate-heavy`) | Gate 4, `--verify-budgets`, 3-compiler `simulate-heavy` |
| Non-softlock dungeon & mine planners (`generate_dungeon`, `plan_mine`) | `apps/game/infinite_world_planning.cpp`, `apps/editor/main.cpp` | Gates 3 & 4 |
| Runtime `R0 <-> R4` tier transitions (`transition_region_tier`) | `apps/game/main.cpp`, `apps/editor/main.cpp` | Gate 5, `--verify-budgets` |
| Character controller & echolocation probe (`PhysicsWorld::move_character`, `survey_hammer_echolocation_probe`) | `apps/game/infinite_world_physics.cpp`, `apps/game/infinite_world_interactions.cpp` | Gates 3 & 4 |
| Macro chunk-lattice A* (`NavigationRuntime::find_macro_path_3d`) | `apps/game/infinite_world_physics.cpp` (`recompute_beacon_path`) | Gates 3 & 4 |
| Direct Wayland (`xdg-shell`) & XCB windowing | `islwe_platform/src/platform.cpp`, `islwe_render_vk/src/renderer_init.cpp` | Linux CI Weston (`platform_backend=wayland`) & `Xvfb` (`platform_backend=xcb`) |
| Linux `evdev` (`/dev/input/event*`) + `/dev/input/js0` gamepad decoder | `islwe_platform/src/platform.cpp` (`GamepadEventReader`, `LinuxGamepadDecoder`) | Gate 7 (`7.8` recorded `evdev` & `js0` packet tests) |
| Rotational 6-DOF rigid-body dynamics (`QuatQ16`, inertia, torque) | `islwe_physics/src/physics.cpp`, `apps/game/infinite_world_{entities,scene}.cpp` | Gate 4 (`4.8D`), Gate 3, 3-compiler `simulate-heavy` |
| Spatial 3D gas advection-diffusion (`SpatialGasGrid`) | `islwe_simulation/src/hydro_gas_fire.cpp`, `apps/game/main.cpp` | Gate 4 (`4.9`), Gate 5 (`1T == 4T`), 3-compiler `simulate-heavy` |

---

## 3. Manual Physical-Hardware Verification Checklist

Automated CI covers software Vulkan 1.3 (Mesa Lavapipe), headless Weston Wayland, `Xvfb` XCB, ALSA `null` PCM, offline audio mixing/spectral audits, and recorded `evdev`/`js0` gamepad packets. The following four checks require a physical workstation outside CI:

- [ ] **Physical Linux speaker audio auditioning:** Run `./play_game.sh` (or `./launch_game.sh`) on a Linux desktop with PipeWire/ALSA speakers; verify clean `48 kHz` footsteps, cavern reverb, and Klatt speech (`V`) with zero dropouts or clipping.
- [ ] **Physical Linux desktop interactive session (Wayland & X11):** Run `./play_game.sh`, `./open_showcase.sh`, and `./open_editor.sh` on both a live Wayland compositor (confirming `[ISLWE] platform_backend=wayland`) and X11/XWayland (`ISLWE_PLATFORM_BACKEND=xcb`); verify pointer capture (`M`), keyboard look/move, and live window resizing.
- [ ] **Physical Linux USB gamepad hardware:** Plug in an Xbox/PlayStation/standard controller exposing `/dev/input/event*` (or `/dev/input/js0`), run `./play_game.sh`, and verify left-stick movement, right-stick camera look, and face-button actions (`Space`/`C`/`E`/`L`/`H`/`R`).
- [ ] **Discrete desktop GPU `60 FPS` frame-time check:** Run `islwe_bench --runs 3 --offscreen-render --frames 60` and interactive `islwe_game --play` on target discrete GPU hardware (AMD/NVIDIA/Intel Arc) to verify `gpu_frame_p95_us <= 16,667 µs` at `1280×720` with 6-face cubemap shadows enabled.
