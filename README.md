# Procedural-Dungeons

**Infinite Subterranean Living-World Engine (ISLWE)** — A deterministic **C++23** and **Vulkan 1.3** procedural 3D dungeon and subterranean world engine built with no third-party engine or middleware libraries (linking only the C++ standard library, OS system libraries, and Vulkan).

[![CI](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml/badge.svg)](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Version: 2.1.0](https://img.shields.io/badge/Version-2.1.0-2ea44f.svg)

![First-Person Subterranean Settlement Gameplay HUD, Arched Bridge, Waterwheel Forge, and Multi-Slice Radar](docs/images/08_gameplay_hud_settlement.png)

**Procedural-Dungeons** generates, simulates, renders, records/replays, and persists an unbounded three-dimensional underground world—spanning vaulted stone dungeons, mines, single-chunk subterranean settlements with river-driven waterwheels and arched bridges, piezometric karst caverns, flooded grottoes, and selenite crystal rifts—from a single 128-bit seed. BLAKE3, CRC32C, Philox-4x32-10, `Q16.16` fixed-point transcendentals, exact 256-bit geometric predicates, an LZ/FramedLZ codec, JSON parsing, QEF-regularized Surface Nets, procedural 3D meshes and PBR maps, Sabine 8-line Hadamard FDN cavern reverb, `Q16.16` Klatt speech synthesis, and Arabic contextual shaping + UAX #9 Bidi are all implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC):** Interactive game (`islwe_game --play`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui`), Win32 windowing, HID raw mouse, XInput gamepad, WASAPI `48 kHz` audio, deterministic `Q16.16` Klatt speech by default (with optional offline SAPI5 natural voice via `Shift+V` / `--natural-voice`), Vulkan 1.3 dynamic rendering + `vkQueueSubmit2` + live resize, `.cmd` launchers, and CLI tools. *(GitHub-hosted `windows-latest` runners have no Vulkan GPU, so Windows CI runs Gates 1–7 and game-level `--no-gpu` replay verification; Gate 8 runs locally on Windows GPU hardware.)*
> - **Linux x64 (GCC 14+ / Clang 18+):** **XCB** desktop windowing (`VK_KHR_xcb_surface`, runs on X11 and via XWayland; Wayland `xdg-shell` is not implemented), `/dev/input/js0` gamepad code, non-blocking **ALSA** `48 kHz` `SND_PCM_FORMAT_FLOAT_LE` audio (falling back to silent software when no card is present), `Q16.16` Klatt speech, `.sh` launchers, CLI tools, Clang 18 ASan + UBSan across Gates 1–8, and all 8 verification gates (including Gate 8 + Khronos Vulkan validation layers on **Mesa Lavapipe** software Vulkan 1.3 and `Xvfb` XCB runs in CI). *(Physical Linux desktop, ALSA audio hardware, gamepad hardware, and windowed Linux `islwe_showcase` have not yet been tested outside CI.)*

---

## Visual Gallery

### Real Shipping Gameplay HUD (`islwe_game --play --offscreen`)

| Ancient Dungeon Spawn, Safety Lamp & Multi-Slice Radar | Delver Mine Haulage Rails, Ore Veins & `LAMP:HALO[^]` HUD |
| :---: | :---: |
| ![First-Person Dungeon Exploration, Safety-Lamp Viewmodel, and Multi-Slice Subterranean Radar](docs/images/01_gameplay_hud_dungeon.png) | ![Delver Mine First-Person Gameplay HUD with Haulage Rails and Ore Veins](docs/images/09_gameplay_hud_delver_mine.png) |

### Verification Harness Captures (`islwe_tests --gate 8`) & Interactive Tools

| Subterranean Settlement `(0,0,1)` Bridge & Waterwheel Forge *(Gate 8)* | Checkpoint Breadcrumb & Explored-Only Return Beacon *(Gate 8)* |
| :---: | :---: |
| ![Subterranean Settlement, Parabolic Arched Stone Bridge, and Rotating Undershot Waterwheel](docs/images/07_subterranean_settlement.png) | ![Breadcrumb Waystone and Return Path Beacon](docs/images/02_breadcrumb_return_beacon.png) |
| **Delver Mine Hoist Cage & Timber Shoring *(Gate 8)*** | **Selenite Crystal Rift Cavern *(Gate 8)*** |
| ![Delver Mine Counterweight Hoist Lift](docs/images/03_delver_mine_hoist.png) | ![Crystal Rift Cavern](docs/images/04_crystal_rift_cavern.png) |
| **5-Tab Visual & Audio QA Workbench (`islwe_showcase`)** | **3D Causal World Editor (`islwe_editor --ui`)** |
| ![QA Showcase Workbench](docs/images/05_qa_showcase_workbench.png) | ![3D Causal World Editor](docs/images/06_causal_world_editor.png) |

---

## Key Capabilities

### 1. Causal Geology, Speleogenesis, Dungeons & Subterranean Settlements
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$2^{30}\text{ mm} = 1,073.74\text{ km}$ provinces] $\times$ `CellCoord` [$65.536\text{ m}$] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] at exact `1 mm` resolution) paired with camera-relative floating-origin presentation.
- **Causal Crustal Pipeline:** 12 lithological rock units, 6 crustal depth regimes, magmatic intrusions, dipping faults, 3D piezometric water tables, 8 speleogenetic cave processes, and 6 ore/coal genesis models.
- **Dungeons, Mines & Single-Chunk Settlements:** Vaulted stone dungeons (`SecretHollowVault` behind `0.88 m` ashlar walls, `35 mm` crouch-safe/wedgeable pressure plates), mines with counterweight hoist lifts & haulage rails, and `32.768 m` `SubterraneanSettlement` set pieces featuring a `CommonsHall`, `HydraulicForge` with a rotating **Undershot Cavern Waterwheel** & trip-hammer, a walkable **Parabolic Arched Stone Bridge** perpendicular across subterranean rivers, stepped `MushroomTerrace` beds, `Cistern` + **Inverted-U Siphon Pipe**, `WatchBastion`, and `DeepObservatory`.
- **QEF-Regularized Dual-Feature Surface Nets (3 LODs):** Closed 2-manifold chunk extraction at `LOD0`/`LOD1`/`LOD2` (`1,024 mm` / `2,048 mm` / `4,096 mm` cells) with interior Lipschitz cell skipping, radial flooded-shaft waterfall collars, and `Q16.16` deterministic trigonometry across chunk planning and meshing.

### 2. Physics, Conservation Laws, Survival & Epistemic Separation
- **6-Mode Character Traversal, Thermoregulation & Translational XPBD Props:** `Stand`/`Walk`, `Crouch`, `Crawl` (`0.68 m` clearance), `Climb`, `Swim`, and `SubmergedDive` (with river/millrace drag and thermoregulation tracking `body_temp_c` & `wetness` across cold karst streams vs. hydrothermal vents and radiant braziers), plus translational 3D XPBD chain-suspended swinging lanterns, pushable/climbable stacked crates, Hoek-Brown spall boulders, and constructive mortised **Timber Shoring Posts** (`Key 4`, `+0.60 SF`).
- **Checkpoint Breadcrumbs & Explored-Only Return Beacon:** Drop a **Breadcrumb Waystone** (`K`) anywhere underground as your respawn anchor on death, and toggle the **Return Path Beacon** (`X`) to route glowing 3D floor chevrons back strictly through explored and line-of-sight-observed space.
- **Conserved Hydrology, 3-Zone Gases & Living Ecology:** Conserved `HydroGraph` (`1 mL` exact), 3-zone stratified chamber gases (`O2`, `CO2`, `CH4`, `CO`, `H2S`, `SmokeSpores`) with chamber-to-chamber conduit wind transfer (`1 µmol` exact), Davy safety-lamp aureole & firedamp deflagration (`5.0%–15.0% CH4`), Hoek-Brown roof mechanics, 12-species sunlight-free ecology, and 18-good / 12-recipe gram-balanced crafting.
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is isolated from per-agent subjective beliefs ($\mathcal{K}$) and hand-drawn parchment maps.

### 3. Vulkan 1.3 Dynamic Rendering, 48 kHz Cavern Acoustics & Accessibility
- **Vulkan 1.3 Renderer:** Uses **Vulkan 1.3 core dynamic rendering** (`vkCmdBeginRendering`), **synchronization2** (`vkCmdPipelineBarrier2`), and **`vkQueueSubmit2`** (with automatic `VkRenderPass` / `vkQueueSubmit` fallback on Vulkan 1.2 drivers), optional Khronos validation layers (`ISLWE_VK_VALIDATION=1`), live swapchain/offscreen resize, Turquin multi-scattering GGX PBR + dielectric water-meniscus clearcoat (`F0 = 0.021`), `512×512` 6-face omnidirectional lantern shadow cubemaps with 12-tap spatially-rotated PCF, multi-light rippled water reflections, underwater Snell's window (`48.6°` TIR), and Right-to-Left Arabic contextual shaping + UAX #9 Bidi on a `512×512` R8 glyph atlas.
- **48 kHz Physical Audio & Speech:** Portal-graph diffraction, 6-tap shoebox image-source early reflections + Sabine 8-line Hadamard FDN cavern reverb, head/pinna rear-hemisphere spectral cueing, hammer-tap echolocation, dynamic-programming cultural music, physical modal/waveguide/granular SFX, queue-paced **WASAPI** (Windows) & **ALSA** (Linux) `48 kHz` playback, and deterministic per-clause ToBI `Q16.16` Klatt speech (**`744`**-word CMU-stressed lexicon, alveolar tap `[ɾ]`, nasal pole-zero anti-resonator) by default on all platforms (optional offline SAPI5 voice on Windows via `Shift+V` or `--natural-voice`).
- **Accessibility & Remapping:** JSON keyboard/mouse/gamepad remapping (`--bindings`), hold-vs-toggle stance/sprint/climb (`F4`), scalable UTF-8/Arabic HUD (`1.0x–1.75x` via `F2`/`F3`), non-color-solely safety-lamp & radar geometric icons, `<= 8%` photophobia flicker cap, and standardized `[VOICE]`/`[ECHO]`/`[GAS]`/`[ROCK-STRESS]`/`[SURGE]` captions — all preserving `identity_hash` and `gameplay_hash`.

### 4. Transactional Persistence, Checksummed Replays & Cross-Compiler Determinism
- **Crash-Safe V2 `.islwe` Container & BLAKE3-Checksummed `ISLWE-REPLAY-V2` Replays:** Dual 128-byte superblocks (`Slot A` / `Slot B`), `LzBlock` / `FramedLzBlock` compression, BLAKE3/CRC32C tamper rejection, 7-phase crash recovery, `F5`/`F9` quick-save/load, and BLAKE3-checksummed command-and-checkpoint session recording & fail-closed verification (`islwe_headless record`/`replay --file`, `islwe_game --record-replay`/`--replay-file`). See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
- **Verified Cross-Compiler Determinism:** World genesis, 40-tick simulation, causal SDF samples, and QEF Surface Nets chunk meshes (LOD 0, 1, 2) are verified **byte-for-byte identical** across **Windows MSVC**, **Linux GCC 14 (`libstdc++`)**, and **Linux Clang 18 (`libc++`)** on five fixed seeds (`42`, `108`, `777`, `2026`, `99999`) on every CI run, alongside 1-thread vs. 4-thread worker meshing bit-identity.

---

## Prerequisites

- **Compiler (C++23):**
  - Windows x64: **MSVC 19.38+** (Visual Studio 2022 / 2026)
  - Linux x64: **GCC 14+** or **Clang 18+** (`libc++-18-dev` when building with Clang 18 on Ubuntu 24.04)
- **Build System:** **CMake 3.24+** and **Ninja**
- **Platform & Vulkan Packages:**
  - Windows: **Vulkan SDK** (`glslc` or `glslangValidator`)
  - Linux (full desktop + audio + GPU build): `libvulkan-dev`, `glslang-tools`, `libxcb1-dev`, `libasound2-dev` (plus `mesa-vulkan-drivers` and `vulkan-validationlayers` for software Vulkan 1.3 and validation on GPU-less hosts). Pure headless builds (`--preset headless`) require **no Vulkan, windowing, or audio headers**.

---

## Quick Start

### Windows x64

From a Visual Studio x64 Developer Command Prompt / PowerShell:

```powershell
cmake --preset determinism
cmake --build --preset determinism

# Run all 8 verification gates (or omit Gate 8 on GPU-less machines via --skip-gpu)
ctest --preset determinism --output-on-failure

# Launch the first-person game, 5-tab QA Workbench, or 3D Causal World Editor
.\launch_game.cmd
.\launch_qa_showcase.cmd
.\launch_editor.cmd

# Record and verify a BLAKE3-checksummed deterministic gameplay replay (works with or without GPU)
.\build\determinism\apps\game\islwe_game.exe --play --no-gpu --frames 20 --seed 2026 --record-replay session.replay.json
.\build\determinism\apps\game\islwe_game.exe --replay-file session.replay.json
```

### Linux x64

```bash
# Install build, XCB, ALSA, and Vulkan 1.3 Lavapipe packages on Ubuntu 24.04
sudo apt-get install -y g++-14 ninja-build cmake libvulkan-dev mesa-vulkan-drivers \
  vulkan-validationlayers libxcb1-dev libasound2-dev glslang-tools

# Configure, build, and run all 8 verification gates (Gate 8 runs on Mesa Lavapipe or hardware GPU)
cmake --preset determinism -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Launch interactive game, QA Workbench, or 3D Causal World Editor (XCB / XWayland + ALSA)
./launch_game.sh
./launch_qa_showcase.sh
./launch_editor.sh
```

---

## Controls Summary

| Key / Gamepad | Action |
| :--- | :--- |
| `W` `A` `S` `D` + `Mouse` / `Left & Right Sticks` | Move (`Walk`, `Wade`, `Swim`, `Climb`) & first-person look (remappable via `--bindings`) |
| `Space` / `C` / `Left Ctrl` | Jump, climb/swim up / Crouch / Crawl (`0.68 m`, trap-safe) or dive down |
| `Left Shift` / `F` | Sprint / Toggle Free-Fly inspection camera |
| `E` | Interact (speak to NPCs, operate sluices & mine hoist lifts, harvest fungi/ore/maps) |
| `R` / `H` (`LMB`) | Excavate rock & mine veins / Survey-hammer melee & `< 1.8 m` hollow-wall acoustic probe |
| `L` / `G` / `B` / `T` / `Y` | Toggle safety lamp / Throw flare or echo stone / Chalk blaze / Anchor piton / Survey transit |
| `K` / `X` | Place **Checkpoint Breadcrumb** (respawn anchor) / Toggle **Explored-Only Return Beacon** |
| `V` (`Shift+V`) | Speak status via `Q16.16` Klatt voice (`Shift+V` toggles optional Windows SAPI5 voice) |
| `1` / `2` / `3` / `4` | Field craft & shoring: **Heal Poultice** (`1`), **Lamp Oil** (`2`), **Pitons & Flares** (`3`), **Timber Shoring Post** (`4`, `+0.60 SF`) |
| `F2` / `F3` / `F4` | Cycle UI scale (`1.0x–1.75x`) / Cycle locale (`en`/`ar`/`en-XA`) / Toggle Hold-vs-Toggle stance |
| `F5` / `F9` / `Esc` | Transactional Quick-Save (`quicksave.islwe`) / Quick-Load / Release mouse or exit |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for the complete gameplay, accessibility, QA Workbench, and Causal World Editor reference.

---

## Executable Suite & Verification

All 8 executables report version `2.1.0` via `--version` and document their flags via `--help`:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | Shipping first-person game, `--record-replay`/`--replay-file`, `--hash-geometry`, `--smoke` & `--determinism-check` | `.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench | `.\build\determinism\apps\showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` | `.\build\determinism\apps\editor\islwe_editor.exe` |
| `islwe_headless` | Zero-GPU world genesis, simulation, `hash-geometry`, stats, region query, audit & `record`/`replay` | `.\build\determinism\apps\headless\islwe_headless.exe record --seed 42 --ticks 20 --out s.replay.json` |
| `islwe_worldtool` | `.islwe` diff, crash repair, compaction, seedscan, conformance & SLO | `.\build\determinism\apps\worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager & sandbox verifier | `.\build\determinism\apps\assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Authoritative 20 Hz tick, Surface Nets LOD0 & 48 kHz FDN microbenchmark | `.\build\determinism\apps\bench\islwe_bench.exe` |

### Automated Verification Suite (`ctest`)

`islwe_tests` (split into one source file per gate under `tests/islwe_tests/`) registers **8 independent CTest gates** executing **`162,240` runtime assertions**, verified automatically against this table in CI by [`scripts/verify_doc_counts.py`](scripts/verify_doc_counts.py):

| CTest Target | Scope | Executed Assertions |
| :--- | :--- | :---: |
| `gate_1_crypto_math_config` | CRC32C, BLAKE3, Philox, `Q16.16` trig/exp/CORDIC, UTF-8/JSON, presets, `InputBindings` & accessibility hash invariance | `121` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords, origin rebasing, exact 256-bit geometric predicates | `25` |
| `gate_3_sdf_surfacenets_portal_lattice` | SDF DAG, sparse bricks, Surface Nets closed 2-manifold & 1T/4T identity, settlement chunk & bridge, XPBD hanging lanterns & crates, thermoregulation, shoring, beacon, traps, hoist | `7,935` |
| `gate_4_geology_hydro_gas_structure_dungeons` | 12 rocks, 8 caves, coupled surge spillover & drag, conduit wind advection, Hoek-Brown, non-softlock dungeons, XPBD rigid stacking & rope tension, 3D A* | `105` |
| `gate_5_ecology_economy_epistemic_realization` | 12-species ecology, 18-good/12-recipe gram balance, sensory AI, $\mathcal{K} \neq \Theta$, `R0`–`R4`, BLAKE3-checksummed `ISLWE-REPLAY-V2` replay, intermediate checkpoint & tamper rejection | `93` |
| `gate_6_persistence_crash_recovery_sandbox` | LZ bounds, dual superblock A/B fallback, CRC/BLAKE3 tamper rejection, phased commit fault injection (`1..6`), compaction, `.islwepak` sandbox | `77` |
| `gate_7_media_audio_klatt_bidi` | 26 3D subject recipes, 12 PBR maps, early reflections + Sabine FDN, pinna rear cueing, DP music, ToBI `Q16.16` Klatt (`744`-word lexicon), Arabic/Bidi + symbol glyph ink checks | `153,755` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live Vulkan 1.3 dynamic rendering + sync2 + `vkQueueSubmit2`, validation-error check, 12-tap shadow cubemap, 4 16×9 reference thumbnail checks *(runs on local GPU hardware & Linux CI Mesa Lavapipe)* | `129` |
| **Total** | **Gates 1–8 (`162,111` headless in Gates 1–7 + `129` live Vulkan 1.3 in Gate 8)** | **`162,240`** |

### Measured Benchmarks (`islwe_bench`)

Single recorded run of `.\build\determinism\apps\bench\islwe_bench.exe` on **Windows 11 x64**, **11th Gen Intel Core i5-1135G7 @ 2.40 GHz**, MSVC `Determinism` (`-O2 /fp:strict`) build:

| Metric | Measured (`islwe_bench`) | Microbenchmark Budget |
| :--- | :---: | :---: |
| Authoritative 20 Hz simulation tick (`sim_tick_avg_us`) | `4 µs` | `<= 4,000 µs` |
| 48 kHz Early Reflections + 8-line Hadamard FDN block (`audio_block_avg_us`) | `19 µs` | `<= 600 µs` |
| Chunk `(0,0,0)` cold 27-plan + LOD0 QEF Surface Nets (`6,014` vertices) | `32.2 ms` (`32,215 µs`) | `<= 85 ms` (`NDEBUG`) |
| Process working set (`working_set_bytes`) | `5.31 MiB` (`5,570,560 B`) | — |

---

## Limitations

A concise summary of known architectural boundaries, library-only modules, and untested environments (detailed further in [`docs/STATUS.md`](docs/STATUS.md)):

1. **Library-and-tests-only modules (not yet wired into `apps/`):** Several subsystems specified in `SPECIFICATION.md` are implemented and pass unit/integration tests, but have no caller in `islwe_game` or the other executables:
   - Exact 256-bit predicates (`orient2d_mm`, `orient3d_mm` in `islwe_math/src/predicates.cpp`)
   - Evaluable CSG DAG (`SdfGraph` in `islwe_geometry/src/sdf_graph.cpp`; runtime chunks evaluate analytic SDF closures directly)
   - Deterministic channel proposal resolution (`resolve_proposals_deterministic` in `islwe_world/src/channels.cpp` — compiled only)
   - Coupled multi-chunk `FlashFloodGrid` boundary spillover and surge drag (`enable_coupled_surge_grid`, `compute_surge_drag_force_mN` in `islwe_simulation/src/hydro_gas_fire.cpp`; `islwe_game` river drag is separate local code)
   - State-space dungeon & mine planners (`generate_dungeon`, `plan_mine` in `islwe_generation/src/constructed_spaces.cpp`; runtime chunks build rooms and drifts directly in `infinite_world_planning.cpp`)
   - Library character controller (`PhysicsWorld::move_character`, `survey_hammer_echolocation_probe` in `islwe_physics/src/physics.cpp`) and Tier-1 chunk-lattice A* (`NavigationRuntime::find_macro_path_3d` in `islwe_navigation/src/navigation.cpp`)
   - Dynamic runtime `R0 <-> R4` region promotion/demotion (`transition_region_tier` is tested in Gate 5; `run_world_genesis` initializes 3 holds / 4 entities at `R4`)
2. **Physics & fluid modeling scope:** `step_rigid_bodies_and_constraints` models translational point-mass / AABB-sphere bodies with ground/box stacking and XPBD distance tethers — **there is no rigid-body orientation, angular velocity, or inertia tensor**. Fluid and gas transport across chambers uses lumped `HydroGraph` and 3-zone chamber-node exchange rather than spatial 3D CFD.
3. **Single-chunk settlements:** `SubterraneanSettlement` holds (such as `(0, 0, 1)`) are single-chunk (`32.768 m`) set pieces rather than multi-chunk towns.
4. **Threading model:** Authoritative simulation ticks (`step_world_tick`) execute on a single thread; **chunk meshing** (`InfiniteWorldStreamer`) runs on background worker threads and is verified bit-identical (`1T` vs. `4T`).
5. **Replays are command-and-checkpoint logs with integrity checksums:** `ISLWE-REPLAY-V2` records authoritative simulation commands and intermediate state checkpoints (not raw per-frame input) and guards them with an unkeyed BLAKE3-256 digest (`session_blake3`), not a public-key or HMAC signature. See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
6. **Speech defaults & Windows SAPI5:** Both `islwe_game` and `islwe_showcase` default to the deterministic built-in `Q16.16` Klatt formant synthesizer (`744`-word lexicon) on all platforms; optional Windows offline SAPI5 natural speech (`Shift+V` / `--natural-voice`) depends on OS-installed voices and is non-deterministic across machines.
7. **Linux desktop & hardware coverage:** Linux windowing is **XCB-only** (`VK_KHR_xcb_surface`, working on X11 and via XWayland; Wayland `xdg-shell` is not implemented). CI verifies Linux builds, Gate 8 + Khronos validation layers on **Mesa Lavapipe**, and `Xvfb` windowed runs of `islwe_game` and `islwe_editor`; interactive runs on a physical Linux desktop, physical ALSA audio hardware, `/dev/input/js0` gamepads, Linux `.sh` launchers, and windowed Linux `islwe_showcase` have not yet been tested.
8. **Unmeasured full-world budgets:** `islwe_bench` measures isolated simulation ticks, audio blocks, and single-chunk LOD0 meshing. The specification's interactive `60 FPS` (`16.6 ms`) frame budget and full-world resident RAM/VRAM budgets (`640 MiB` / `512 MiB`) are not continuously measured or enforced.
9. **Single-player offline scope:** Networked multiplayer and external scripting VMs are out of scope.

---

## Repository Structure & Documentation

- **[`docs/STATUS.md`](docs/STATUS.md):** Honest 20-part conformance matrix and subcomponent audit mapping every subsystem to its source files, shipped callers, tests, and limits.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 19-target acyclic library DAG (`17` engine libraries in Layers `0–7` + `2` app-support static libraries in Layer `8`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, remapping/accessibility flags, QA Workbench, and 3D Causal World Editor controls.
- **[`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md):** Complete schema and verification algorithm for `ISLWE-REPLAY-V2`.
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 20-part mathematical, physical, cryptographic, and systems design blueprint.
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

```text
Procedural-Dungeons/
├── .github/workflows/            # CI (MSVC, GCC 14 + Lavapipe/Validation, Clang 18 + Lavapipe, ASan+UBSan, 3-way hash diff)
├── CMakeLists.txt                # C++23 build (v2.1.0; Dev, Release, Determinism, Headless, Sanitizer)
├── CMakePresets.json             # Configure, build, and test presets
├── cmake/                        # CompileSpirvHeader, FindOrSynthesizeVulkan, VerifyLayering
├── scripts/                      # verify_doc_counts.py (CI assertion-count & doc-drift guard)
├── docs/                         # ARCHITECTURE.md, CONTROLS.md, REPLAY_FORMAT.md, STATUS.md, screenshots
├── launch_{game,qa_showcase,editor}.{cmd,sh}  # Windows & Linux interactive launchers
├── islwe_core/ .. islwe_tools_common/         # 17 engine libraries across 8 strict layers (Layers 0-7)
├── apps/                         # 8 executables + 2 Layer-8 support libs (islwe_debug_deck, islwe_infinite_streamer)
└── tests/islwe_tests/            # 8 per-gate C++23 test files + shared harness (8 CTest entries)
```

---

## Development Approach

This project was designed, specified (`SPECIFICATION.md`), reviewed, and verified by the repository author, who directed AI coding agents through iterative implementation, refactoring, and automated testing. Every architectural invariant, cross-compiler hash, sanitizer run, and conformance claim in this repository is checked directly against compiled code and automated test output rather than taken on trust.

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
