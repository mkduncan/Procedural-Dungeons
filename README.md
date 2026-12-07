# Procedural-Dungeons

**Infinite Subterranean Living-World Engine (ISLWE)** — A deterministic **C++23** and **Vulkan 1.3** procedural 3D dungeon and subterranean world engine built with no third-party engine or middleware libraries (linking only the C++ standard library, OS system libraries, and Vulkan).

[![CI](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml/badge.svg)](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Version: 2.2.0](https://img.shields.io/badge/Version-2.2.0-2ea44f.svg)

![First-Person Subterranean Settlement Gameplay HUD, Arched Bridge, Waterwheel Forge, and Multi-Slice Radar](docs/images/08_gameplay_hud_settlement.png)

**Procedural-Dungeons** generates, simulates, renders, records/replays, and persists an unbounded three-dimensional underground world—spanning vaulted stone dungeons, mines, multi-chunk subterranean settlements with river-driven waterwheels and arched bridges, piezometric karst caverns, flooded grottoes, and selenite crystal rifts—from a single 128-bit seed. BLAKE3, CRC32C, Philox-4x32-10, `Q16.16` fixed-point transcendentals, exact 256-bit geometric predicates, an LZ/FramedLZ codec, JSON parsing, QEF-regularized Surface Nets, procedural 3D meshes and PBR maps, Sabine 8-line Hadamard FDN cavern reverb, `Q16.16` Klatt speech synthesis, and Arabic contextual shaping + UAX #9 Bidi are all implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC):** Prebuilt `.zip` release archive, interactive game (`islwe_game --play`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui`), Win32 windowing, HID raw mouse, XInput gamepad, WASAPI `48 kHz` audio, deterministic `Q16.16` Klatt speech by default (with optional offline SAPI5 natural voice via `Shift+V` / `--natural-voice`), Vulkan 1.3 dynamic rendering + `vkQueueSubmit2` + GPU timestamp queries + `VK_EXT_memory_budget` + live resize, `.cmd` launchers, and CLI tools. *(GitHub-hosted `windows-2025` runners have no Vulkan GPU, so Windows CI runs Gates 1–7, `--verify-budgets`, and game-level `--no-gpu` replay verification; Gate 8 runs locally on Windows GPU hardware.)*
> - **Linux x64 (GCC 14+ / Clang 18+):** Prebuilt `.tar.gz` release archive, native **`xdg-shell` Wayland** (`wayland-client` + build-time `wayland-scanner` codegen + `VK_KHR_wayland_surface`) and **XCB** (`VK_KHR_xcb_surface`, X11/XWayland fallback; selectable via `ISLWE_PLATFORM_BACKEND=wayland|xcb`), modern Linux `evdev` (`/dev/input/event*`) + legacy `/dev/input/js0` gamepad polling (verified with recorded-event unit tests), non-blocking **ALSA** `48 kHz` `SND_PCM_FORMAT_FLOAT_LE` audio (with `ISLWE_ALSA_DEVICE` override and silent fallback), `Q16.16` Klatt speech, `.sh` launchers, CLI tools, Clang 18 ASan + LSan (with driver-scoped Lavapipe suppressions) + UBSan across Gates 1–8, and all 8 verification gates (including Gate 8 + Khronos Vulkan validation layers on **Mesa Lavapipe** software Vulkan 1.3 on both GCC 14 and Clang 18, live windowed runs of all three `.sh` launchers and unpacked release tarballs under both headless **Weston** Wayland and **`Xvfb`** XCB asserting the active backend, and ALSA PCM `null` device verification in CI). *(Interactive play on a physical Linux workstation with physical speakers and USB gamepad hardware remains outside automated CI.)*

---

## Visual Gallery

All nine gallery captures below are regenerated deterministically at **`1280×720`** via [`scripts/capture_screenshots.py`](scripts/capture_screenshots.py):

### Real Shipping Gameplay HUD (`islwe_game --play --offscreen`)

| Ancient Dungeon Spawn (`ANCIENT DUNGEON`), Warden NPC, Safety Lamp & Radar | Delver Mine (`DELVER MINE`), Haulage Rails, Ore Veins & `LAMP:HALO[^]` HUD |
| :---: | :---: |
| ![First-Person Ancient Dungeon Gameplay HUD, Warden-Surveyor Torvath, Davy Safety Lamp, Survey Hammer, and Multi-Slice Radar](docs/images/01_gameplay_hud_dungeon.png) | ![Delver Mine First-Person Gameplay HUD with Steel Haulage Rails, Timber Shoring, and Sulfide Ore Veins](docs/images/09_gameplay_hud_delver_mine.png) |

### Verification Harness Captures (`islwe_tests --gate 8`) & Interactive Tools

| Subterranean Settlement `(0,0,1)` Arched Bridge, Sluice & Waterwheel Forge *(Gate 8)* | Checkpoint Breadcrumb Waystone & Explored-Only Return Beacon *(Gate 8)* |
| :---: | :---: |
| ![Subterranean Settlement, Parabolic Arched Stone Bridge, Sluice Gate, and Rotating Undershot Waterwheel Forge](docs/images/07_subterranean_settlement.png) | ![Breadcrumb Waystone and Explored-Only Glowing Directional Return Beacon Path](docs/images/02_breadcrumb_return_beacon.png) |
| **Delver Mine `(2,0,3)` Counterweight Hoist Cage & Timber Shoring *(Gate 8)*** | **Crystal Rift Cavern `(-1,0,0)` *(Gate 8)*** |
| ![Delver Mine Counterweight Hoist Cage Lift and Timber Shoring](docs/images/03_delver_mine_hoist.png) | ![Crystal Rift Cavern with Illuminated Crystal Clusters and Surveyor NPC](docs/images/04_crystal_rift_cavern.png) |
| **5-Tab Visual & Audio QA Workbench (`islwe_showcase`, `1280×720`)** | **3D Causal World Editor (`islwe_editor --ui`, `1280×720`)** |
| ![QA Showcase Workbench showing Ancient Dungeon HUD, 7x7 Multi-Slice Radar, and Controls](docs/images/05_qa_showcase_workbench.png) | ![3D Causal World Editor showing Why Exists Provenance Panel, Dungeon Plan, CSG Graph, and Drop Shaft](docs/images/06_causal_world_editor.png) |

---

## Key Capabilities

### 1. Causal Geology, Speleogenesis, Dungeons & Multi-Chunk Settlements
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$2^{30}\text{ mm} = 1,073.74\text{ km}$ provinces] $\times$ `CellCoord` [$65.536\text{ m}$] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] at exact `1 mm` resolution) paired with camera-relative floating-origin presentation.
- **Causal Crustal Pipeline:** 12 lithological rock units, 6 crustal depth regimes, magmatic intrusions, dipping faults, 3D piezometric water tables, 8 speleogenetic cave processes, and 6 ore/coal genesis models.
- **Dungeons, Mines & Multi-Chunk Settlements:** State-space non-softlock dungeon planning (`generate_dungeon`, `SecretHollowVault` behind `0.88 m` ashlar walls, `35 mm` crouch-safe/wedgeable pressure plates), economic mine block optimization (`plan_mine`, counterweight hoist lifts & haulage rails), evaluable AABB-pruned `SdfGraph` alcoves, and multi-chunk `SubterraneanSettlement` holds connecting primary hold `(0,0,1)` (`CommonsHall`, `HydraulicForge` with rotating **Undershot Cavern Waterwheel**, `Parabolic Arched Stone Bridge`, `Cistern` + **Inverted-U Siphon Pipe**, `WatchBastion`, `DeepObservatory`) via a forced vaulted canal arcade into East Annex `(1,0,1)` (`MushroomTerrace` market terraces, canal quays, granary silos, bastion pillars).
- **QEF-Regularized Dual-Feature Surface Nets (3 LODs):** Closed 2-manifold chunk extraction at `LOD0`/`LOD1`/`LOD2` (`1,024 mm` / `2,048 mm` / `4,096 mm` cells) using exact 256-bit `orient3d_mm` quad diagonal tie-breaking, interior Lipschitz cell skipping, radial flooded-shaft waterfall collars, and `Q16.16` deterministic trigonometry across chunk planning and meshing.

### 2. Rotational 6-DOF Physics, Conservation Laws, Parallel Simulation & Epistemic Separation
- **6-Mode Character Traversal, Thermoregulation & Rotational 6-DOF XPBD Props:** Authoritative millimetre `PhysicsWorld::move_character` (`Stand`/`Walk`, `Crouch`, `Crawl` `0.68 m`, `Climb`, `Swim`, `SubmergedDive`), coupled multi-chunk `FlashFloodGrid` surge drag, thermoregulation (`body_temp_c` & `wetness`), constructive mortised **Timber Shoring Posts** (`Key 4`, `+0.60 SF`), and 6-DOF rigid-body dynamics (`QuatQ16` pure-integer unit quaternions, `ang_vel_mrad_s`, principal inertia tensors `inertia_g_mm2`, off-center `r × J` torque impulses via `apply_impulse_at_offset_mm`, no-slip rolling boulder coupling, pendulum-tilting XPBD hanging lanterns, and oriented crate rendering via `quat_to_basis3`).
- **Checkpoint Breadcrumbs & Explored-Only Return Beacon:** Drop a **Breadcrumb Waystone** (`K`) anywhere underground as your respawn anchor on death, and toggle the **Return Path Beacon** (`X`) to route glowing 3D floor chevrons back strictly through explored and line-of-sight-observed space using Tier-1 `NavigationRuntime::find_macro_path_3d` + Tier-2 explored graph routing.
- **Conserved Hydrology, 3-Zone + Spatial 3D Gases & Parallel Living-World Ticks:** Conserved `HydroGraph` + coupled `32×32` `FlashFloodGrid` (`1 mL` exact), 3-zone chamber gases + chunk-local `16×3×16` `SpatialGasGrid` buoyancy/advection-diffusion (`1 µmol` exact across chunk seams), Davy safety-lamp aureole & firedamp deflagration (`5.0%–15.0% CH4`), Hoek-Brown roof mechanics, 12-species sunlight-free ecology, 18-good / 12-recipe gram-balanced crafting, dynamic runtime `R0 <-> R4` tier transitions, and **parallel deterministic simulation ticks** (`step_world_tick` via caller-participating `JobSystem` + `resolve_proposals_deterministic`, verified bit-identical `1T == NT`).
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is isolated from per-agent subjective beliefs ($\mathcal{K}$) and hand-drawn parchment maps.

### 3. Vulkan 1.3 Dynamic Rendering, 48 kHz Cavern Acoustics & Accessibility
- **Vulkan 1.3 Renderer:** Uses **Vulkan 1.3 core dynamic rendering** (`vkCmdBeginRendering`), **synchronization2** (`vkCmdPipelineBarrier2`), and **`vkQueueSubmit2`** (with automatic `VkRenderPass` / `vkQueueSubmit` fallback on Vulkan 1.2 drivers), optional Khronos validation layers (`ISLWE_VK_VALIDATION=1`), live swapchain/offscreen resize, Win32 / Wayland (`VK_KHR_wayland_surface`) / XCB (`VK_KHR_xcb_surface`) surfaces, Turquin multi-scattering GGX PBR + dielectric water-meniscus clearcoat (`F0 = 0.021`), `512×512` 6-face omnidirectional lantern shadow cubemaps with 12-tap spatially-rotated PCF, multi-light rippled water reflections, underwater Snell's window (`48.6°` TIR), and Right-to-Left Arabic contextual shaping + UAX #9 Bidi on a `512×512` R8 glyph atlas.
- **48 kHz Physical Audio & Speech:** Portal-graph diffraction, 6-tap shoebox image-source early reflections + Sabine 8-line Hadamard FDN cavern reverb, head/pinna rear-hemisphere spectral cueing, hammer-tap echolocation (`PhysicsWorld::survey_hammer_echolocation_probe`), dynamic-programming cultural music, physical modal/waveguide/granular SFX, queue-paced **WASAPI** (Windows) & **ALSA** (Linux) `48 kHz` playback, and deterministic per-clause ToBI `Q16.16` Klatt speech (**`744`**-word CMU-stressed lexicon, alveolar tap `[ɾ]`, nasal pole-zero anti-resonator) by default on all platforms (optional offline SAPI5 voice on Windows via `Shift+V` or `--natural-voice`).
- **Accessibility & Remapping:** JSON keyboard/mouse/gamepad remapping (`--bindings`), hold-vs-toggle stance/sprint/climb (`F4`), scalable UTF-8/Arabic HUD (`1.0x–1.75x` via `F2`/`F3`), non-color-solely safety-lamp & radar geometric icons, `<= 8%` flicker cap, and standardized `[VOICE]`/`[ECHO]`/`[GAS]`/`[ROCK-STRESS]`/`[SURGE]` captions — all preserving `identity_hash` and `gameplay_hash`.

### 4. Transactional Persistence, Checksummed Replays & Cross-Compiler Determinism
- **Crash-Safe V2 `.islwe` Container & BLAKE3-Checksummed `ISLWE-REPLAY-V2` Replays:** Dual 128-byte superblocks (`Slot A` / `Slot B`), `LzBlock` / `FramedLzBlock` compression, BLAKE3/CRC32C corruption detection, 7-phase crash recovery, `F5`/`F9` quick-save/load, and BLAKE3-checksummed command-and-checkpoint session recording & fail-closed verification (`islwe_headless record`/`replay --file`, `islwe_game --record-replay`/`--replay-file`). See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
- **Verified Cross-Compiler & Multi-Threaded Determinism:** World genesis, single- and 4-thread 40-tick simulation (`--threads 1` vs. `--threads 4`), 80-tick multi-subsystem `simulate-heavy` (`1T == 4T` with coupled flood surges, 3D spatial gas grids, collapses, and 6-DOF rotational physics), causal SDF samples, QEF Surface Nets chunk meshes (LOD 0, 1, 2), and 48 kHz offline audio mix hashes (`islwe_bench --hash-audio`) are verified **byte-for-byte identical** across **Windows MSVC**, **Linux GCC 14 (`libstdc++`)**, and **Linux Clang 18 (`libc++`)** on five fixed seeds (`42`, `108`, `777`, `2026`, `99999`) on every CI run.

---

## Prebuilt Releases & Runtime Requirements

Tagged GitHub Releases publish prebuilt **Windows x64** (`Procedural-Dungeons-<tag>-win64.zip`) and **Linux x64** (`Procedural-Dungeons-<tag>-linux-x64.tar.gz`) archives with combined `SHA256SUMS.txt`:

- **Windows x64 Runtime Requirements:** Windows 10/11 x64 with a Vulkan 1.2/1.3 GPU driver; extract the `.zip` and launch `play_game.cmd`, `open_showcase.cmd`, or `open_editor.cmd`.
- **Linux x64 Runtime Requirements:** Ubuntu 24.04+ (glibc 2.39+) x64 with a Vulkan loader and ICD driver (`libvulkan1` + GPU driver or `mesa-vulkan-drivers`), a Wayland compositor (`libwayland-client0`) or X11/XWayland server (`libxcb1`), and ALSA (`libasound2t64` / `libasound2`); extract the `.tar.gz` and run `./play_game.sh`, `./open_showcase.sh`, or `./open_editor.sh`.

## Build Prerequisites

- **Compiler (C++23 + C):**
  - Windows x64: **MSVC 19.38+** (Visual Studio 2022 / 2026)
  - Linux x64: **GCC 14+** (`gcc-14` / `g++-14`) or **Clang 18+** (`clang-18` / `clang++-18` + `libc++-18-dev`)
- **Build System:** **CMake 3.24+** and **Ninja**
- **Platform & Vulkan Packages:**
  - Windows: **Vulkan SDK** (`glslc` or `glslangValidator`)
  - Linux (full Wayland + XCB + ALSA + GPU build): `libvulkan-dev`, `glslang-tools`, `libwayland-dev`, `libwayland-bin` (`wayland-scanner`), `wayland-protocols`, `libxcb1-dev`, `libasound2-dev` (plus `mesa-vulkan-drivers`, `vulkan-validationlayers`, `weston`, and `xvfb` for software Vulkan 1.3 and headless display verification). Pure headless builds (`--preset headless`) require **no Vulkan, windowing, or audio headers**.

---

## Quick Start

### Windows x64

From a Visual Studio x64 Developer Command Prompt / PowerShell:

```powershell
cmake --preset determinism
cmake --build --preset determinism

# Run all 8 verification gates (on GPU-less machines, exclude Gate 8 via `ctest --preset determinism -E gate_8` or run `.\build\determinism\tests\islwe_tests\islwe_tests.exe --skip-gpu`)
ctest --preset determinism --output-on-failure

# Verify 1T vs 4T simulation + chunk-meshing determinism and runtime memory/tick budgets
.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4
.\build\determinism\apps\game\islwe_game.exe --verify-budgets --frames 20 --threads 4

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
# Install build, Wayland xdg-shell, XCB, ALSA, and Vulkan 1.3 Lavapipe packages on Ubuntu 24.04
sudo apt-get install -y gcc-14 g++-14 ninja-build cmake libvulkan-dev mesa-vulkan-drivers \
  vulkan-validationlayers libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
  libasound2-dev glslang-tools

# Configure, build, and run all 8 verification gates (Gate 8 runs on Mesa Lavapipe or hardware GPU)
cmake --preset determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Launch interactive game, QA Workbench, or 3D Causal World Editor
# (Auto-selects Wayland xdg-shell when WAYLAND_DISPLAY is set, else XCB; override with ISLWE_PLATFORM_BACKEND=wayland|xcb)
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

All 8 executables report version `2.2.0` via `--version` and document their flags via `--help`:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | Shipping first-person game, `--record-replay`/`--replay-file`, `--hash-geometry`, `--verify-budgets`, `--smoke` & `--determinism-check` | `.\build\determinism\apps\game\islwe_game.exe --verify-budgets --frames 20 --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench (`--frames <n>`, `--smoke`) | `.\build\determinism\apps\showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with $\Theta$/$\mathcal{K}$ inspector, `Rcal` tiering & undoable `Dcal` | `.\build\determinism\apps\editor\islwe_editor.exe` |
| `islwe_headless` | Zero-GPU world genesis, parallel `simulate --threads <n>`, `hash-geometry`, stats, region query, audit & `record`/`replay` | `.\build\determinism\apps\headless\islwe_headless.exe simulate --seed 42 --ticks 40 --threads 4` |
| `islwe_worldtool` | `.islwe` diff, crash repair, compaction, seedscan, conformance & SLO | `.\build\determinism\apps\worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager & sandbox verifier | `.\build\determinism\apps\assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Single- & multi-threaded 20 Hz tick, Surface Nets LOD0, 48 kHz FDN, RAM & VRAM microbenchmark | `.\build\determinism\apps\bench\islwe_bench.exe` |

### Automated Verification Suite (`ctest`)

`islwe_tests` (split into one source file per gate under `tests/islwe_tests/`) registers **8 independent CTest gates** executing **`162,356` runtime assertions**, verified automatically against this table in CI by [`scripts/verify_doc_counts.py`](scripts/verify_doc_counts.py):

| CTest Target | Scope | Executed Assertions |
| :--- | :--- | :---: |
| `gate_1_crypto_math_config` | CRC32C, BLAKE3, Philox, `Q16.16` trig/exp/CORDIC, UTF-8/JSON, presets, `InputBindings`, accessibility hash invariance & CMake version sync | `123` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords, origin rebasing, exact 256-bit geometric predicates | `25` |
| `gate_3_sdf_surfacenets_portal_lattice` | SDF DAG (`SdfGraph`), sparse bricks, Surface Nets (`orient3d_mm`, closed 2-manifold, 1T/4T identity), multi-chunk settlement `(0,0,1)<->(1,0,1)`, wired `dungeon_plan`/`mine_plan`, XPBD props, thermoregulation, shoring, beacon, traps, hoist | `7,950` |
| `gate_4_geology_hydro_gas_structure_dungeons` | 12 rocks, 8 caves, coupled surge spillover & drag, 3-zone & `16×3×16` `SpatialGasGrid` buoyancy/cross-chunk advection (`1 µmol`), Hoek-Brown, non-softlock dungeons, rotational 6-DOF rigid bodies (`QuatQ16`, inertia, torque, rolling) & XPBD ropes, 3D A* | `119` |
| `gate_5_ecology_economy_epistemic_realization` | 12-species ecology, 18-good/12-recipe gram balance, sensory AI, $\mathcal{K} \neq \Theta$, `R0`–`R4`, order-invariant `resolve_proposals_deterministic`, `1T == 4T` parallel `step_world_tick` hash identity, BLAKE3-checksummed `ISLWE-REPLAY-V2` replay & checkpoints | `99` |
| `gate_6_persistence_crash_recovery_sandbox` | LZ bounds, dual superblock A/B fallback, CRC/BLAKE3 corruption detection, 7-phase commit fault injection, compaction, `.islwepak` sandbox, loopback QA server | `77` |
| `gate_7_media_audio_klatt_bidi` | 27 3D subject recipes, 12 PBR maps, early reflections + Sabine FDN, pinna rear cueing, DP music, ToBI `Q16.16` Klatt (`744`-word lexicon), offline 48 kHz audio spectral/hash audit, Linux `evdev`+`js0` gamepad decoder, Arabic/Bidi + localized HUD archetype names | `153,834` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live Vulkan 1.3 dynamic rendering + sync2 + `vkQueueSubmit2`, validation-error check, 12-tap shadow cubemap, 4 `256×144` P6 PPM reference image checks *(runs on local GPU hardware & Linux CI Mesa Lavapipe with driver-scoped LSan suppressions)* | `129` |
| **Total** | **Gates 1–8 (`162,227` headless in Gates 1–7 + `129` live Vulkan 1.3 in Gate 8)** | **`162,356`** |

### Measured Benchmarks (`islwe_bench` & `islwe_game --verify-budgets`)

<!-- BENCH_TABLE_START -->
Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py) (verified in CI against drift).

- **CI Source:** [GitHub Actions run `47702889530`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/47702889530) on commit `78aa36e` (2026-12-06); median of `3` runs per runner.
- **Local Hardware Source:** 11th Gen Intel Core i5-1135G7 @ 2.40 GHz (Windows 11 x64, MSVC Determinism (-O2 /fp:strict), GPU `Intel(R) Iris(R) Xe Graphics`), commit `78aa36e` (2026-12-06); median of `3` runs.

| Metric | Spec Budget (§19.2) | Enforced in CI | Windows MSVC (CI) | Linux GCC 14 (CI) | Linux Clang 18 (CI) | Local Hardware |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| 20 Hz sim tick 1T / NT (`islwe_bench`) | `<= 4.00 ms` | Yes | `2 µs` / `2 µs` | `2 µs` / `2 µs` | `3 µs` / `3 µs` | `8 µs` / `8 µs` |
| Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids) | `<= 4.00 ms` | Yes | `70 µs` | `86 µs` | `105 µs` | `200 µs` |
| Cold chunk `(0,0,0)` LOD0 Surface Nets (`6,014` verts) | `<= 85.00 ms` (`NDEBUG`) | Yes (`NDEBUG`) | `26.08 ms` | `22.15 ms` | `22.87 ms` | `83.47 ms` |
| 48 kHz Early Reflections + 8-line FDN block (`islwe_bench`) | `<= 600 µs` | Yes | `10 µs` | `12 µs` | `12 µs` | `36 µs` |
| Full-world working-set RAM (`--verify-budgets`) | `<= 640 MiB` | Yes | `63.20 MiB` (`66,269,184 B`) | `308.59 MiB` (`323,584,000 B`) | `310.47 MiB` (`325,550,080 B`) | `132.43 MiB` (`138,866,688 B`) |
| Streamer estimated VRAM (`estimated_vram_bytes`, estimate) | `<= 512 MiB` | Yes | `44.24 MiB` (`46,391,880 B`) | `44.24 MiB` (`46,391,880 B`) | `44.24 MiB` (`46,391,880 B`) | `44.24 MiB` (`46,391,880 B`) |
| Vulkan device-local VRAM (`VK_EXT_memory_budget`) | `<= 512 MiB` | No *(telemetry)* | — *(no GPU)* | `1047.63 MiB` (`1,098,518,528 B`) *(host RAM, Lavapipe)* | `1058.46 MiB` (`1,109,880,832 B`) *(host RAM, Lavapipe)* | `57.34 MiB` (`60,125,184 B`) |
| Main-thread synchronous mesh stalls (`--verify-budgets`) | `0` | Yes | `0` | `0` | `0` | `0` |
| Offscreen `1280×720` CPU frame time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `417.64 ms` / `418.69 ms` / `421.21 ms` *(Lavapipe SW)* | `575.78 ms` / `582.53 ms` / `597.94 ms` *(Lavapipe SW)* | `59.23 ms` / `60.80 ms` / `74.79 ms` |
| Offscreen `1280×720` GPU timestamp time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `416.45 ms` / `417.50 ms` / `420.00 ms` *(Lavapipe SW)* | `574.20 ms` / `581.05 ms` / `596.45 ms` *(Lavapipe SW)* | `56.53 ms` / `57.35 ms` / `71.56 ms` |

> **Caveat on frame-time measurements:** Linux CI renders offscreen on **Mesa Lavapipe** (CPU software Vulkan rasterizer), so CI frame times establish functional timestamp/pipeline telemetry rather than hardware GPU performance. The Part 19 `60 FPS` (`16.6 ms`) interactive target on desktop GPU hardware is **not verified in CI**; local integrated/discrete GPU measurements are reported separately in the rightmost column.
<!-- BENCH_TABLE_END -->

---

## Limitations & Scope Boundaries

A transparent summary of current physical-hardware boundaries and intentional design scope (detailed further in [`docs/STATUS.md`](docs/STATUS.md)):

1. **Physical Linux workstation hardware auditioning:** Linux CI automatically verifies native **`xdg-shell` Wayland** (under headless **Weston**), **XCB** (under **`Xvfb`**), all three `.sh` launchers and unpacked Linux release tarballs (asserting `[ISLWE] platform_backend=wayland|xcb`), **ALSA** PCM setup/write/teardown (`ISLWE_ALSA_DEVICE=null`), offline 48 kHz audio spectral/hash audits (`islwe_bench --hash-audio`), recorded `evdev`/`js0` gamepad decoding, and Gate 8 + Khronos Vulkan validation layers on **Mesa Lavapipe** software Vulkan 1.3. Interactive human playtesting on a physical Linux desktop, audible verification on physical Linux speaker hardware, and physical USB gamepad hardware testing remain manual (see the checklist in [`docs/STATUS.md`](docs/STATUS.md)).
2. **GPU frame-time budget is hardware-dependent:** `islwe_game --verify-budgets` continuously enforces CPU simulation tick latency (`<= 4 ms`), working-set RAM (`<= 640 MiB`), estimated VRAM (`<= 512 MiB`), and `0` main-thread mesh stalls in CI, and `islwe_bench` verifies audio DSP latency (`<= 600 µs`). Interactive `60 FPS` (`16.6 ms`) GPU rendering performance depends on the user's GPU hardware and is not gated on Mesa Lavapipe CPU software rasterization in CI.
3. **Fluid & gas discretization scope:** Water surges use coupled multi-chunk `32×32` 2.5D hydrostatic pipe-model `FlashFloodGrid`s plus lumped `HydroGraph` conservation (`1 mL` exact), and resident atmospheric plumes use coupled `16×3×16` 3D `SpatialGasGrid`s plus 3-zone chamber columns (`1 µmol` exact), rather than full 3D Navier-Stokes volumetric CFD.
4. **Replays are command-and-checkpoint logs with unkeyed BLAKE3 checksums:** `ISLWE-REPLAY-V2` records authoritative simulation commands and intermediate state checkpoints (not raw per-frame input) and guards them with an unkeyed BLAKE3-256 digest (`session_blake3`), not a public-key or HMAC signature. See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
5. **Speech defaults & Windows SAPI5:** Both `islwe_game` and `islwe_showcase` default to the deterministic built-in `Q16.16` Klatt formant synthesizer (`744`-word lexicon) on all platforms; optional Windows offline SAPI5 natural speech (`Shift+V` / `--natural-voice`) depends on OS-installed voices and is non-deterministic across machines.
6. **Single-player offline scope:** Networked multiplayer and external scripting VMs are out of scope.

---

## Repository Structure & Documentation

- **[`docs/STATUS.md`](docs/STATUS.md):** Honest 20-part conformance matrix mapping every subsystem to its source files, shipped callers, automated verification, and remaining hardware/scope boundaries.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 19-target acyclic library DAG (`17` engine libraries in Layers `0–7` + `2` app-support static libraries in Layer `8`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, remapping/accessibility flags, QA Workbench, and 3D Causal World Editor controls.
- **[`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md):** Complete schema and verification algorithm for `ISLWE-REPLAY-V2`.
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 20-part mathematical, physical, cryptographic, and systems design blueprint.
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

```text
Procedural-Dungeons/
├── .github/                      # CI (format+tidy, MSVC, GCC 14, Clang 18, ASan+LSan+UBSan, 3-way hash diff), dual-OS release, Dependabot
├── CMakeLists.txt                # C++23 build (v2.2.0; Dev, Release, Determinism, Headless, Sanitizer)
├── CMakePresets.json             # Configure, build, and test presets
├── .clang-format / .clang-tidy   # Code formatting and static-analysis rules (+ .git-blame-ignore-revs)
├── cmake/                        # CompileSpirvHeader, FindOrSynthesizeVulkan, VerifyLayering
├── scripts/                      # verify_doc_counts, generate_bench_table, capture_screenshots, check_format, run_clang_tidy, extract_release_notes, package_linux_release
├── docs/                         # ARCHITECTURE.md, CONTROLS.md, REPLAY_FORMAT.md, STATUS.md, benchmarks/, releases/, 1280x720 images/
├── launch_{game,qa_showcase,editor}.{cmd,sh}  # Windows & Linux interactive launchers
├── islwe_core/ .. islwe_tools_common/         # 17 engine libraries across 8 strict layers (Layers 0-7)
├── apps/                         # 8 executables + 2 Layer-8 support libs (islwe_debug_deck, islwe_infinite_streamer)
└── tests/                        # 8 per-gate C++23 tests, 256x144 Gate 8 reference PPMs, lsan_lavapipe.supp
```

---

## Development Approach

This project was designed, specified (`SPECIFICATION.md`), reviewed, and verified by the repository author, who directed AI coding agents through iterative implementation, refactoring, and automated testing. Every architectural invariant, cross-compiler hash, sanitizer run, and conformance claim in this repository is checked directly against compiled code and automated test output rather than taken on trust.

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
