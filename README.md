# Procedural-Dungeons

**Infinite Subterranean Living-World Engine (ISLWE)** — A deterministic **C++23** and **Vulkan** procedural 3D dungeon and subterranean world engine built from scratch with zero third-party C/C++ libraries beyond the standard library, OS APIs, and the Vulkan headers/SDK.

[![CI](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml/badge.svg)](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3 API](https://img.shields.io/badge/Vulkan-1.3_API-AC162C.svg)
![Dependencies: Zero 3rd-Party C++ Libs](https://img.shields.io/badge/Third--Party_C%2B%2B_Libs-Zero-2ea44f.svg)

![First-Person Dungeon Exploration, Safety-Lamp Viewmodel, and Multi-Slice Subterranean Radar](docs/images/01_gameplay_hud_dungeon.png)

**Procedural-Dungeons** generates, simulates, renders, and persists an unbounded three-dimensional underground world—spanning vaulted stone dungeons, historical mines, piezometric karst caverns, flooded grottoes, and selenite crystal rifts—from a single 128-bit seed. BLAKE3, CRC32C, Philox-4x32-10, `Q16.16` fixed-point transcendentals, exact 256-bit geometric predicates, an LZ/FramedLZ codec, JSON parsing, QEF-regularized Surface Nets, procedural 3D meshes and PBR maps, Sabine 8-line Hadamard FDN cavern reverb, `Q16.16` Klatt speech synthesis, and Arabic contextual shaping + UAX #9 Bidi are all implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC / Clang):** Full interactive game (`islwe_game --play`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui`), Win32 windowing, HID raw mouse, XInput gamepad, WASAPI 48 kHz audio, offline SAPI5 natural speech (+ Klatt fallback), Vulkan swapchain rendering, headless CLI tools, and all 8 verification gates.
> - **Linux x64 (GCC 14+ / Clang 18+):** All libraries, SPIR-V shader builds, headless CLI tools (`islwe_headless`, `islwe_worldtool`, `islwe_mediagen`, `islwe_assetc`, `islwe_bench`), deterministic smoke checks, and Gates 1–7 (including ASan + UBSan). Desktop windowing and Linux hardware audio are not implemented yet (see [Limitations](#limitations)).

---

## Visual Gallery

| Checkpoint Breadcrumb & Explored-Only Return Beacon | Delver Mine Hoist Cage, Timber Shoring & Ore Veins |
| :---: | :---: |
| ![Breadcrumb Waystone and Return Path Beacon](docs/images/02_breadcrumb_return_beacon.png) | ![Delver Mine Counterweight Hoist Lift](docs/images/03_delver_mine_hoist.png) |
| **Selenite Crystal Rift, Vault Bats & Bioluminescent Flora** | **5-Tab Visual & Audio QA Workbench (`islwe_showcase`)** |
| ![Crystal Rift Cavern](docs/images/04_crystal_rift_cavern.png) | ![QA Showcase Workbench](docs/images/05_qa_showcase_workbench.png) |
| **3D Causal World Editor (`islwe_editor --ui`)** | **Unbounded $\mathbb{Z}^3$ Streaming & Causal Simulation** |
| ![3D Causal World Editor](docs/images/06_causal_world_editor.png) | Inspect lithology, objective world history ($\Theta$), subjective NPC beliefs ($\mathcal{K}$), gas/Hoek-Brown simulation metrics, and undoable `Dcal` SDF rock carving live in 3D. |

---

## Key Capabilities

### 1. Causal Geology, Speleogenesis & Non-Softlockable 3D Dungeons
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$2^{30}\text{ mm} = 1,073.74\text{ km}$ provinces] $\times$ `CellCoord` [$65.536\text{ m}$] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] at exact `1 mm` resolution) paired with camera-relative floating-origin presentation.
- **Causal Crustal Pipeline:** 12 lithological rock units, 6 crustal depth regimes, magmatic intrusions, dipping faults, 3D piezometric water tables, 8 speleogenetic cave processes, and 6 ore/coal genesis models.
- **Multi-Story Dungeons & Historical Mines:** Vaulted masonry galleries, vertical shafts, spiral ramps, operable sluice gates, counterweight hoist cage lifts, timber shoring, `35 mm` stone pressure-plate traps (crouch-safe & piton-wedgeable), and BFS non-softlock state verification.
- **QEF-Regularized Dual-Feature Surface Nets (3 LODs):** Closed 2-manifold chunk extraction at `LOD0`/`LOD1`/`LOD2` (`1,024 mm` / `2,048 mm` / `4,096 mm` cells) with interior Lipschitz cell skipping and flooded-shaft radial water collars.

### 2. Physical Simulation, Survival Mechanics & Epistemic Separation
- **6-Mode Character Physics:** `Stand`/`Walk`, `Crouch`, `Crawl` (`0.68 m` authoritative clearance; trap-safe), `Climb` (ladders, ropes, wall pitons), `Swim`, and underwater `SubmergedDive` with fall-impact damage and buoyancy/current drag.
- **Checkpoint Breadcrumbs & Explored-Only Return Beacon:** Drop a **Breadcrumb Waystone** (`K`) anywhere underground to set your respawn anchor on death, and toggle the **Return Path Beacon** (`X`) to route glowing 3D floor chevrons back to your checkpoint strictly through explored and observed space.
- **Subterranean Hazards & Conservation Laws:** 3-zone stratified chamber gases (`O2`, `CO2`, `CH4`, `CO`, `H2S`), Davy safety-lamp methane halo & firedamp ignition (`5.0%–15.0% CH4`), Hoek-Brown roof stability & over-mining rockfall, acid mine drainage, 12-species sunlight-free troglomorphic ecology, and 18-good / 12-recipe gram-balanced crafting.
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is separated from per-agent subjective beliefs ($\mathcal{K}$) and hand-drawn parchment maps that can fall out of date without mutating $\Theta$.

### 3. Direct Vulkan Rendering & 48 kHz Cavern Acoustics
- **Vulkan Renderer:** Targets the **Vulkan 1.3 API** (`VK_API_VERSION_1_3`, GLSL 460 compiled to embedded SPIR-V headers at build time) using classic render passes, Turquin multi-scattering GGX PBR across 12 coupled `64×64` procedural material classes, `512×512` 6-face omnidirectional lantern shadow cubemaps (Default `High` tier), volumetric methane/silt scatter, and self-contained Right-to-Left Arabic contextual shaping + UAX #9 Bidi text rendering on a `512×512` R8 glyph atlas.
- **48 kHz Physical Audio & Speech:** Portal-graph acoustic diffraction, Sabine-calibrated 8-line Hadamard FDN cavern reverb, hammer-tap echolocation, dynamic-programming cultural music (`Delver`, `Deepfolk`, `Ironbound`), physical modal/waveguide/granular SFX, and `Q16.16` Klatt formant speech (paired with offline Windows SAPI5 natural speech and WASAPI 48 kHz output on Windows x64).

### 4. Transactional Persistence & Cross-Compiler Determinism
- **Crash-Safe V2 `.islwe` Container:** 192-byte CRC32C file header, alternating dual 128-byte superblocks (`Slot A` / `Slot B`), `LzBlock` / `FramedLzBlock` compression, BLAKE3 record verification, reverse-scan recovery from torn writes, online compaction, and `F5`/`F9` quick-save/load.
- **Verified Cross-Compiler Determinism:** Checked 64/128-bit integer and `Q16.16` fixed-point math under `/fp:strict` (`-ffp-contract=off -fno-fast-math`) with RAII `ScopedDeterministicFp` control-word guards. Authoritative genesis and 40-tick multi-threaded simulation outputs are verified **bit-identical** across **Windows MSVC**, **Linux GCC**, and **Clang** for five fixed seeds (`42`, `108`, `777`, `2026`, `99999`), alongside single-thread vs. multi-thread checks (`islwe_game --determinism-check --threads 4`).

---

## Prerequisites

- **Compiler (C++23):**
  - Windows x64: **MSVC 19.38+** (Visual Studio 2022 / 2026) or **Clang (`clang-cl`)**
  - Linux x64 (headless libraries, tools, and tests): **GCC 13+** or **Clang 17+**
- **Build System:** **CMake 3.24+** and **Ninja**
- **Vulkan Build Tooling (for full build with shaders):** **Vulkan SDK** on Windows, or `libvulkan-dev` + `glslang-tools` on Linux. Pure headless builds (`--preset headless` / `--preset sanitizer`) require **no Vulkan headers and no shader compiler**.

---

## Quick Start

### Windows x64 (Full Engine + Game + Showcase + Editor)

From a Visual Studio x64 Developer Command Prompt / PowerShell:

```powershell
# Configure and build Determinism preset (/W4 /WX /fp:strict)
cmake --preset determinism
cmake --build --preset determinism

# Launch the first-person game (1440x900 Vulkan + 48 kHz WASAPI audio)
.\launch_game.cmd

# Launch with a custom seed and persistent .islwe save container
.\launch_game.cmd --seed 2026 --world my_cavern.islwe --new

# Launch the 5-tab Visual & Audio QA Workbench or 3D Causal World Editor
.\launch_qa_showcase.cmd
.\launch_editor.cmd
```

### Linux x64 (Headless Libraries, CLI Tools, Sanitizers & Gates 1–7)

```bash
# Full compile including GLSL->SPIR-V headers (requires libvulkan-dev and glslang-tools)
cmake --preset determinism -DISLWE_ENABLE_GPU_TESTS=OFF
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Zero-Vulkan headless build with ASan + UBSan
cmake --preset sanitizer -DCMAKE_CXX_COMPILER=clang++
cmake --build --preset sanitizer
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
ctest --preset sanitizer --output-on-failure
```

---

## Controls Summary (Windows x64)

| Key / Input | Action |
| :--- | :--- |
| `W` `A` `S` `D` + `Mouse` | Move (`Walk`, `Wade`, `Swim`, `Climb`) & first-person look |
| `Space` / `C` (`Left Ctrl`) | Jump, climb/swim up / Crouch-crawl (trap-safe) or dive down |
| `Left Shift` / `F` | Sprint / Toggle Free-Fly inspection camera |
| `E` | Interact (speak to NPCs, operate sluices & mine hoist lifts, gather ore/fungi/lore) |
| `R` (`LMB`) / `H` | Excavate rock & mine veins with hammer / Acoustic echolocation tap |
| `L` / `G` / `V` | Toggle safety lamp / Throw flare & wedge traps / Drive climbing piton |
| `K` / `X` | Place **Checkpoint Breadcrumb** (respawn anchor) / Toggle **Explored-Only Return Beacon** |
| `1` / `2` / `3` | Field craft: **Heal Poultice** (`1`), **Lamp Oil** (`2`), **Iron Pitons & Flares** (`3`) |
| `[` `]` / `Tab` | Shift subterranean radar Z-slice (`dCY`) / Cycle radar zoom |
| `F5` / `F9` / `Esc` | Transactional Quick-Save (`quicksave.islwe`) / Quick-Load / Exit |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for the full gameplay, QA Workbench, and Causal World Editor reference.

---

## Executable Suite & Verification

All 8 executables expose `--version` (`2.0.0`) and `--help`:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | Shipping first-person game (Windows) + smoke & determinism checks | `.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan + 48 kHz QA Workbench (Windows) | `.\build\determinism\apps\showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` (Windows) | `.\build\determinism\apps\editor\islwe_editor.exe` |
| `islwe_headless` | Zero-GPU world genesis, simulation, stats, region query & audit | `.\build\determinism\apps\headless\islwe_headless.exe genesis --seed 42 --years 200` |
| `islwe_worldtool` | `.islwe` diff, crash repair, compaction, seedscan, conformance & SLO | `.\build\determinism\apps\worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager & sandbox verifier | `.\build\determinism\apps\assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Authoritative 20 Hz tick, Surface Nets LOD0 & 48 kHz FDN benchmark | `.\build\determinism\apps\bench\islwe_bench.exe` |

### Automated Verification Suite (`ctest`)

`islwe_tests` registers **8 independent CTest gates** (`~415` distinct `CHECK` call sites executing **162,164 runtime assertions**, including per-vertex/per-sample/per-chunk verification loops):

| CTest Target | Scope | Executed Assertions |
| :--- | :--- | :---: |
| `gate_1_crypto_math_config` | CRC32C, BLAKE3, Philox, `Q16.16` trig/exp/CORDIC, UTF-8/JSON, config presets | `115` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords, origin rebasing, exact 256-bit geometric predicates | `25` |
| `gate_3_sdf_surfacenets_portal_lattice` | SDF DAG, sparse bricks, Surface Nets closed 2-manifold & 1T/4T identity, 6-mode physics, beacon, traps, hoist, collapse | `7,917` |
| `gate_4_geology_hydro_gas_structure_dungeons` | 12 rocks, 8 caves, surge hydro, 3-zone gas, Hoek-Brown, non-softlock dungeons, Tier-1 & Tier-2 3D A* navigation | `90` |
| `gate_5_ecology_economy_epistemic_realization` | 12-species ecology, 18-good/12-recipe gram balance, sensory AI, $\mathcal{K} \neq \Theta$, `R0`–`R4` | `87` |
| `gate_6_persistence_crash_recovery_sandbox` | LZ bounds, dual superblock A/B fallback, CRC/BLAKE3 tamper rejection, phased commit fault injection (`1..6`), compaction, `.islwepak` sandbox | `77` |
| `gate_7_media_audio_klatt_bidi` | 24+ 3D subjects, 12 PBR maps, Sabine FDN audio, DP music, `Q16.16` Klatt speech, Arabic/Bidi glyph atlas | `153,743` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live GPU Vulkan PBR + 6-face shadow cubemap renders & BMP/HUD verification *(Windows/GPU only)* | `110` |
| **Total** | **Gates 1–8 (`162,054` headless in Gates 1–7 + `110` live GPU in Gate 8)** | **`162,164`** |

```powershell
# Run all registered gates independently via CTest
ctest --preset determinism --output-on-failure

# Run a single gate directly with per-gate assertion counts
.\build\determinism\tests\islwe_tests\islwe_tests.exe --gate 6
```

### Measured Benchmarks (`islwe_bench`)

Measured on a Windows x64 `Determinism` (`-O2 /fp:strict`) build (exact numbers vary by CPU):

| Metric | Measured (`islwe_bench`) | Budget |
| :--- | :---: | :---: |
| Authoritative 20 Hz simulation tick (`sim_tick_avg_us`) | `6–8 µs` | `<= 4,000 µs` |
| 48 kHz 8-line Hadamard FDN audio block (`audio_block_avg_us`) | `22–30 µs` | `<= 600 µs` |
| Chunk `(0,0,0)` LOD0 QEF Surface Nets extraction (`6,026` vertices) | `40–54 ms` | `<= 85 ms` (`NDEBUG`) |
| Process working set (`working_set_bytes`) | `~6.2 MB` | — |

---

## Repository Structure & Documentation

- **[`docs/STATUS.md`](docs/STATUS.md):** Honest section-by-section conformance table comparing `SPECIFICATION.md` against what is implemented, partial, or not implemented.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 19-target acyclic library DAG (`17` engine libraries in Layers `0–7` + `2` app-support static libraries in Layer `8`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, QA Workbench, and 3D Causal World Editor controls.
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 20-part mathematical, physical, cryptographic, and systems design blueprint.
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

```text
Procedural-Dungeons/
├── .github/workflows/            # CI matrix (MSVC, GCC, Clang, ASan+UBSan, cross-compiler hashes) & release
├── CMakeLists.txt                # C++23 build (Dev, Release, Determinism, Headless, Sanitizer)
├── CMakePresets.json             # Configure, build, and test presets
├── cmake/                        # CompileSpirvHeader, FindOrSynthesizeVulkan, VerifyLayering
├── docs/                         # ARCHITECTURE.md, CONTROLS.md, STATUS.md, live Vulkan screenshots
├── launch_{game,qa_showcase,editor}.cmd  # Windows x64 interactive launchers
├── islwe_core/ .. islwe_tools_common/    # 17 engine libraries across 8 strict layers (Layers 0-7)
├── apps/                         # 8 executables + 2 Layer-8 support libs (islwe_debug_deck, islwe_infinite_streamer)
└── tests/islwe_tests/            # 8-gate C++23 verification harness (8 CTest entries)
```

---

## Limitations

- **Linux desktop & audio:** Linux x64 builds and passes all headless libraries, CLI tools, and Gates 1–7, but has no XCB/Wayland windowing, no Linux Vulkan swapchain surface, and no ALSA/PipeWire audio output (`Platform::init` fails closed on non-Windows video init, and audio uses a silent software mixer).
- **Vulkan 1.3 API features:** The renderer requests `VK_API_VERSION_1_3` and compiles GLSL 460 with `--target-env=vulkan1.3`, but uses classic `VkRenderPass` and standard pipeline barriers rather than Vulkan 1.3 dynamic rendering or synchronization2.
- **Session replay:** Deterministic cross-compiler and cross-thread simulation hashes are verified, and `islwe_headless replay` exercises the internal `ClockSession` replay driver on a fixed two-command log, but there is no recorded-input session file format or live gameplay session recorder yet.
- **Specification scope vs. implementation:** `SPECIFICATION.md` (~165 KB) specifies deeper multi-district towns, large-scale coupled multi-chunk fluid networks, and multi-body constraints than the current ~17k-line engine library implementation; see [`docs/STATUS.md`](docs/STATUS.md) for the exact breakdown.
- **GPU testing in CI:** Hosted GitHub Actions runners lack Vulkan GPUs, so CI executes Gates 1–7 (`-DISLWE_ENABLE_GPU_TESTS=OFF`) while building all Vulkan shaders and binaries; Gate 8 runs on local GPU hardware.

---

## Development Approach

This project was designed, specified (`SPECIFICATION.md`), reviewed, and verified by the repository author, who directed AI coding agents through iterative implementation, refactoring, and automated testing. Every architectural invariant, cross-compiler hash, sanitizer run, and conformance claim in this repository is checked directly against compiled code and automated test output rather than taken on trust.

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
