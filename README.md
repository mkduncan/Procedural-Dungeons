# Procedural-Dungeons

**Infinite Subterranean Living-World Engine (ISLWE)** — A deterministic **C++23** and **Vulkan 1.3** procedural 3D dungeon and subterranean world engine built from scratch with zero third-party C/C++ libraries beyond the standard library, OS APIs, and the Vulkan headers/SDK.

[![CI](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml/badge.svg)](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Dependencies: Zero 3rd-Party C++ Libs](https://img.shields.io/badge/Third--Party_C%2B%2B_Libs-Zero-2ea44f.svg)

![First-Person Dungeon Exploration, Safety-Lamp Viewmodel, and Multi-Slice Subterranean Radar](docs/images/01_gameplay_hud_dungeon.png)

**Procedural-Dungeons** generates, simulates, renders, records/replays, and persists an unbounded three-dimensional underground world—spanning vaulted stone dungeons, historical mines, 3D subterranean settlements with river-driven waterwheels and arched bridges, piezometric karst caverns, flooded grottoes, and selenite crystal rifts—from a single 128-bit seed. BLAKE3, CRC32C, Philox-4x32-10, `Q16.16` fixed-point transcendentals, exact 256-bit geometric predicates, an LZ/FramedLZ codec, JSON parsing, QEF-regularized Surface Nets, procedural 3D meshes and PBR maps, Sabine 8-line Hadamard FDN cavern reverb, `Q16.16` Klatt speech synthesis, and Arabic contextual shaping + UAX #9 Bidi are all implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC / Clang):** Full interactive game (`islwe_game --play`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui`), Win32 windowing, HID raw mouse, XInput gamepad, WASAPI `48 kHz` audio, offline SAPI5 natural speech (+ `Q16.16` Klatt), Vulkan 1.3 dynamic rendering + swapchain resize, `.cmd` launchers, CLI tools, and all 8 verification gates.
> - **Linux x64 (GCC 14+ / Clang 18+):** Native **XCB** and **Wayland** desktop windowing (`VK_KHR_xcb_surface` / `VK_KHR_wayland_surface`), Linux `/dev/input/js0` gamepad, non-blocking **ALSA** `48 kHz` `SND_PCM_FORMAT_FLOAT_LE` hardware audio (with graceful software fallback), `Q16.16` Klatt speech, `.sh` launchers, CLI tools, ASan + UBSan sanitizers, and all 8 verification gates (including live Vulkan 1.3 GPU tests on hardware GPUs and Mesa Lavapipe in CI).

---

## Visual Gallery

| 3D Subterranean Settlement, Parabolic Bridge & Waterwheel Forge | Checkpoint Breadcrumb & Explored-Only Return Beacon |
| :---: | :---: |
| ![Subterranean Settlement, Parabolic Arched Stone Bridge, and Rotating Undershot Waterwheel](docs/images/07_subterranean_settlement.png) | ![Breadcrumb Waystone and Return Path Beacon](docs/images/02_breadcrumb_return_beacon.png) |
| **Delver Mine Hoist Cage, Timber Shoring & Ore Veins** | **Selenite Crystal Rift, Vault Bats & Bioluminescent Flora** |
| ![Delver Mine Counterweight Hoist Lift](docs/images/03_delver_mine_hoist.png) | ![Crystal Rift Cavern](docs/images/04_crystal_rift_cavern.png) |
| **5-Tab Visual & Audio QA Workbench (`islwe_showcase`)** | **3D Causal World Editor (`islwe_editor --ui`)** |
| ![QA Showcase Workbench](docs/images/05_qa_showcase_workbench.png) | ![3D Causal World Editor](docs/images/06_causal_world_editor.png) |

---

## Key Capabilities

### 1. Causal Geology, Speleogenesis, Dungeons & 3D Subterranean Settlements
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$2^{30}\text{ mm} = 1,073.74\text{ km}$ provinces] $\times$ `CellCoord` [$65.536\text{ m}$] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] at exact `1 mm` resolution) paired with camera-relative floating-origin presentation.
- **Causal Crustal Pipeline:** 12 lithological rock units, 6 crustal depth regimes, magmatic intrusions, dipping faults, 3D piezometric water tables, 8 speleogenetic cave processes, and 6 ore/coal genesis models.
- **Dungeons, Historical Mines & 3D Settlements:** Non-softlock BFS vaulted dungeons (`SecretHollowVault` behind `0.88 m` ashlar walls, `35 mm` crouch-safe/wedgeable pressure plates), optimized mine drifts with counterweight hoist lifts & haulage rails, and full 3D `SubterraneanSettlement` holds featuring `CommonsHall`, `HydraulicForge` with a live rotating **Undershot Cavern Waterwheel** & trip-hammer, a walkable **Parabolic Arched Stone Bridge** perpendicular across subterranean rivers, stepped `MushroomTerrace` beds, `Cistern` + **Inverted-U Pressurized Siphon Pipe**, `WatchBastion`, and `DeepObservatory`.
- **QEF-Regularized Dual-Feature Surface Nets (3 LODs):** Closed 2-manifold chunk extraction at `LOD0`/`LOD1`/`LOD2` (`1,024 mm` / `2,048 mm` / `4,096 mm` cells) with interior Lipschitz cell skipping and radial flooded-shaft waterfall collars.

### 2. Coupled Physics, Fluid/Gas Conservation, Survival & Epistemic Separation
- **6-Mode Character Physics, Thermoregulation & Live XPBD Rigid/Cable Props:** `Stand`/`Walk`, `Crouch`, `Crawl` (`0.68 m` clearance), `Climb`, `Swim`, and `SubmergedDive` (with sealed air-bell $\text{O}_2$ replenishment, quadratic river/millrace drag, and subterranean thermoregulation tracking core `body_temp_c` & clothing `wetness` across cold karst streams vs. hydrothermal vents and radiant braziers), plus live 3D XPBD chain-suspended swinging lanterns, pushable/climbable stacked crates, Hoek-Brown spall boulders, and constructive mortised **Timber Shoring Posts** (`Key 4`, `+0.60 SF`).
- **Checkpoint Breadcrumbs & Explored-Only Return Beacon:** Drop a **Breadcrumb Waystone** (`K`) anywhere underground as your respawn anchor on death, and toggle the **Return Path Beacon** (`X`) to route glowing 3D floor chevrons back strictly through explored and line-of-sight-observed space.
- **Coupled Hydrology, 3-Zone Gases & Living Ecology:** Conserved `HydroGraph` + multi-chunk `FlashFloodGrid` boundary spillover (`1 mL` exact conservation) with hydrodynamic surge drag ($\mathbf{F}_{\text{drag}}$), 3-zone stratified gases (`O2`, `CO2`, `CH4`, `CO`, `H2S`, `SmokeSpores`) with multi-chamber wind advection across conduits (`1 µmol` conservation), Davy safety-lamp aureole & firedamp deflagration (`5.0%–15.0% CH4`), Hoek-Brown roof mechanics, 12-species sunlight-free ecology, and 18-good / 12-recipe gram-balanced crafting.
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is isolated from per-agent subjective beliefs ($\mathcal{K}$) and hand-drawn parchment maps.

### 3. Vulkan 1.3 Dynamic Rendering, 48 kHz Cavern Acoustics & Accessibility
- **Vulkan 1.3 Renderer:** Uses **Vulkan 1.3 core dynamic rendering** (`vkCmdBeginRendering`) and **synchronization2** (`vkCmdPipelineBarrier2`) with automatic `VkRenderPass` fallback on Vulkan 1.2 drivers, live swapchain/offscreen resize, Turquin multi-scattering GGX PBR + dielectric water-meniscus clearcoat (`F0 = 0.021`), `512×512` 6-face omnidirectional lantern shadow cubemaps with 12-tap spatially-rotated contact-hardening PCF, multi-light rippled water reflections, underwater Snell's window (`48.6°` TIR), and Right-to-Left Arabic contextual shaping + UAX #9 Bidi on a `512×512` R8 glyph atlas.
- **48 kHz Physical Audio & Expressive Speech:** Portal-graph diffraction, 6-tap shoebox image-source early reflections + Sabine 8-line Hadamard FDN cavern reverb, head/pinna rear-hemisphere spectral cueing, hammer-tap echolocation, dynamic-programming cultural music, physical modal/waveguide/granular SFX, queue-paced **WASAPI** (Windows) & **ALSA** (Linux) `48 kHz` playback, and expressive per-clause ToBI `Q16.16` Klatt speech (420+ CMU-stressed lexicon, intervocalic alveolar tap `[ɾ]`, nasal pole-zero anti-resonator) + multi-persona offline OneCore/SAPI5 speech on Windows.
- **Accessibility & Remapping:** JSON keyboard/mouse/gamepad remapping (`--bindings`), hold-vs-toggle stance/sprint/climb (`F4`), scalable UTF-8/Arabic HUD (`1.0x–1.75x` via `F2`/`F3`), non-color-solely safety-lamp & radar geometric icons, `<= 8%` photophobia flicker cap, and standardized `[VOICE]`/`[ECHO]`/`[GAS]`/`[ROCK-STRESS]`/`[SURGE]` captions — all strictly preserving `identity_hash` and `gameplay_hash`.

### 4. Transactional Persistence, Signed Session Replays & Cross-Compiler Determinism
- **Crash-Safe V2 `.islwe` Container & Signed `ISLWE-REPLAY-V2` Replays:** Dual 128-byte superblocks (`Slot A` / `Slot B`), `LzBlock` / `FramedLzBlock` compression, BLAKE3/CRC32C tamper rejection, 7-phase crash recovery, `F5`/`F9` quick-save/load, and BLAKE3-signed deterministic session recording & verification (`islwe_headless record`/`replay --file`, `islwe_game --record-replay`/`--replay-file`).
- **Verified Cross-Compiler Determinism:** Authoritative genesis and 40-tick multi-threaded simulation hashes are verified **byte-for-byte identical** across **Windows MSVC**, **Linux GCC 14+**, and **Linux Clang 18 (`libc++`)** on five fixed seeds (`42`, `108`, `777`, `2026`, `99999`) on every CI run.

---

## Prerequisites

- **Compiler (C++23):**
  - Windows x64: **MSVC 19.38+** (Visual Studio 2022 / 2026) or **Clang (`clang-cl`)**
  - Linux x64: **GCC 14+** or **Clang 18+** (`libc++-18-dev` when building with Clang 18 on Ubuntu 24.04)
- **Build System:** **CMake 3.24+** and **Ninja**
- **Platform & Vulkan Packages:**
  - Windows: **Vulkan SDK** (`glslc` or `glslangValidator`)
  - Linux (full desktop + audio + GPU build): `libvulkan-dev`, `glslang-tools`, `libxcb1-dev`, `libwayland-dev`, `libasound2-dev` (plus `mesa-vulkan-drivers` for software Vulkan 1.3 on GPU-less hosts). Pure headless builds (`--preset headless` / `--preset sanitizer`) require **no Vulkan, windowing, or audio headers**.

---

## Quick Start

### Windows x64

From a Visual Studio x64 Developer Command Prompt / PowerShell:

```powershell
cmake --preset determinism
cmake --build --preset determinism

# Launch the first-person game, 5-tab QA Workbench, or 3D Causal World Editor
.\launch_game.cmd
.\launch_qa_showcase.cmd
.\launch_editor.cmd

# Record and cryptographically verify a deterministic gameplay session
.\build\determinism\apps\game\islwe_game.exe --play --offscreen --frames 20 --seed 2026 --record-replay session.replay.json
.\build\determinism\apps\game\islwe_game.exe --replay-file session.replay.json
```

### Linux x64

```bash
# Install build & desktop/audio headers on Ubuntu 24.04
sudo apt-get install -y g++-14 ninja-build cmake libvulkan-dev mesa-vulkan-drivers \
  libxcb1-dev libwayland-dev libasound2-dev glslang-tools

# Configure, build, and run all 8 verification gates (including live Vulkan 1.3)
cmake --preset determinism -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Launch interactive game, QA Workbench, or 3D Causal World Editor (XCB / Wayland + ALSA)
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
| `1` / `2` / `3` / `4` | Field craft & shoring: **Heal Poultice** (`1`), **Lamp Oil** (`2`), **Pitons & Flares** (`3`), **Timber Shoring Post** (`4`, `+0.60 SF`) |
| `F2` / `F3` / `F4` | Cycle UI scale (`1.0x–1.75x`) / Cycle locale (`en`/`ar`/`en-XA`) / Toggle Hold-vs-Toggle stance |
| `F5` / `F9` / `Esc` | Transactional Quick-Save (`quicksave.islwe`) / Quick-Load / Release mouse or exit |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for the complete gameplay, accessibility, QA Workbench, and Causal World Editor reference.

---

## Executable Suite & Verification

All 8 executables expose `--version` (`2.0.0`) and `--help`:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | Shipping first-person game + `--record-replay`/`--replay-file`, `--smoke` & `--determinism-check` | `.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench | `.\build\determinism\apps\showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` | `.\build\determinism\apps\editor\islwe_editor.exe` |
| `islwe_headless` | Zero-GPU world genesis, simulation, stats, region query, audit & `record`/`replay` | `.\build\determinism\apps\headless\islwe_headless.exe record --seed 42 --ticks 20 --out s.replay.json` |
| `islwe_worldtool` | `.islwe` diff, crash repair, compaction, seedscan, conformance & SLO | `.\build\determinism\apps\worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager & sandbox verifier | `.\build\determinism\apps\assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Authoritative 20 Hz tick, Surface Nets LOD0 & 48 kHz FDN benchmark | `.\build\determinism\apps\bench\islwe_bench.exe` |

### Automated Verification Suite (`ctest`)

`islwe_tests` registers **8 independent CTest gates** executing **`162,227` runtime assertions** across known-answer oracles, per-vertex/per-edge topology checks, conservation laws, fault-injected persistence recovery, and live shadowed Vulkan 1.3 renders:

| CTest Target | Scope | Executed Assertions |
| :--- | :--- | :---: |
| `gate_1_crypto_math_config` | CRC32C, BLAKE3, Philox, `Q16.16` trig/exp/CORDIC, UTF-8/JSON, presets, `InputBindings` & accessibility hash invariance | `121` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords, origin rebasing, exact 256-bit geometric predicates | `25` |
| `gate_3_sdf_surfacenets_portal_lattice` | SDF DAG, sparse bricks, Surface Nets closed 2-manifold & 1T/4T identity, 3D settlements & bridge, XPBD hanging lanterns & crates, thermoregulation, shoring, beacon, traps, hoist | `7,935` |
| `gate_4_geology_hydro_gas_structure_dungeons` | 12 rocks, 8 caves, multi-chunk coupled surge spillover & drag, multi-chamber wind gas advection, Hoek-Brown, non-softlock dungeons, XPBD rigid stacking & rope tension, 3D A* | `105` |
| `gate_5_ecology_economy_epistemic_realization` | 12-species ecology, 18-good/12-recipe gram balance, sensory AI, $\mathcal{K} \neq \Theta$, `R0`–`R4`, signed `ISLWE-REPLAY-V2` replay & tamper rejection | `92` |
| `gate_6_persistence_crash_recovery_sandbox` | LZ bounds, dual superblock A/B fallback, CRC/BLAKE3 tamper rejection, phased commit fault injection (`1..6`), compaction, `.islwepak` sandbox | `77` |
| `gate_7_media_audio_klatt_bidi` | 24+ 3D subjects, 12 PBR maps, early reflections + Sabine FDN, pinna rear cueing, DP music, ToBI `Q16.16` Klatt prosody/allophony, Arabic/Bidi glyph atlas | `153,748` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live Vulkan 1.3 dynamic rendering + sync2, wet clearcoat PBR, 12-tap shadow cubemap, settlement & multi-biome renders *(runs on GPU hardware & Linux CI Mesa Lavapipe)* | `124` |
| **Total** | **Gates 1–8 (`162,103` headless in Gates 1–7 + `124` live Vulkan 1.3 in Gate 8)** | **`162,227`** |

### Measured Benchmarks (`islwe_bench`)

Measured on a Windows x64 `Determinism` (`-O2 /fp:strict`) build (exact numbers vary by CPU):

| Metric | Measured (`islwe_bench`) | Budget |
| :--- | :---: | :---: |
| Authoritative 20 Hz simulation tick (`sim_tick_avg_us`) | `4–9 µs` | `<= 4,000 µs` |
| 48 kHz Early Reflections + 8-line Hadamard FDN block (`audio_block_avg_us`) | `30–175 µs` | `<= 600 µs` |
| Chunk `(0,0,0)` cold 27-plan + LOD0 QEF Surface Nets (`6,014` vertices) | `40–55 ms` | `<= 85 ms` (`NDEBUG`) |
| Process working set (`working_set_bytes`) | `~5.5 MB` | — |

---

## Repository Structure & Documentation

- **[`docs/STATUS.md`](docs/STATUS.md):** Complete 20-part specification conformance matrix mapping every subsystem to its source files and verification gates.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 19-target acyclic library DAG (`17` engine libraries in Layers `0–7` + `2` app-support static libraries in Layer `8`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, remapping/accessibility flags, QA Workbench, and 3D Causal World Editor controls.
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 20-part mathematical, physical, cryptographic, and systems design blueprint.
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

```text
Procedural-Dungeons/
├── .github/workflows/            # CI matrix (MSVC, GCC 14 + Lavapipe Gate 8, Clang 18 + Lavapipe Gate 8, ASan+UBSan, hash diff)
├── CMakeLists.txt                # C++23 build (Dev, Release, Determinism, Headless, Sanitizer)
├── CMakePresets.json             # Configure, build, and test presets
├── cmake/                        # CompileSpirvHeader, FindOrSynthesizeVulkan, VerifyLayering
├── docs/                         # ARCHITECTURE.md, CONTROLS.md, STATUS.md, live Vulkan screenshots
├── launch_{game,qa_showcase,editor}.{cmd,sh}  # Windows & Linux interactive launchers
├── islwe_core/ .. islwe_tools_common/         # 17 engine libraries across 8 strict layers (Layers 0-7)
├── apps/                         # 8 executables + 2 Layer-8 support libs (islwe_debug_deck, islwe_infinite_streamer)
└── tests/islwe_tests/            # 8-gate C++23 verification harness (8 CTest entries)
```

---

## Scope & Architectural Notes

- **Single-player deterministic scope:** ISLWE is an offline, deterministic single-player subterranean engine and simulation suite; networked multiplayer and external scripting VMs are intentionally out of scope.
- **Multi-tier fluid & physics realization (`R0`–`R4`):** Unloaded chunks (`R0`–`R2`) conserve water and gas mass on the lumped `HydroGraph` network rather than running full 3D Navier-Stokes CFD across unstreamed space, while resident chunks (`R3`–`R4`) step coupled `32×32` shallow-water `FlashFloodGrid` boundary spillovers and millimetre XPBD rigid-body/cable constraints.
- **Platform speech backends:** The pure-`Q16.16` Klatt formant synthesizer runs deterministically on both Windows and Linux; optional OS-native natural neural/concatenative voice synthesis uses offline SAPI5 on Windows (`Shift+V` toggles between SAPI5 and Klatt on Windows).
- **CI GPU coverage:** GitHub-hosted `windows-latest` VMs have no physical Vulkan GPU (`windows-msvc` runs Gates 1–7), whereas `linux-gcc` and `linux-clang` execute **all 8 gates (`gate_1`–`gate_8`)** plus `Xvfb` windowed XCB swapchain sessions against Mesa Lavapipe (Khronos-conformant Vulkan 1.3).

---

## Development Approach

This project was designed, specified (`SPECIFICATION.md`), reviewed, and verified by the repository author, who directed AI coding agents through iterative implementation, refactoring, and automated testing. Every architectural invariant, cross-compiler hash, sanitizer run, and conformance claim in this repository is checked directly against compiled code and automated test output rather than taken on trust.

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
