# Procedural-Dungeons

**Infinite Subterranean Living-World Engine (ISLWE)** — A clean-room, deterministic **C++23** and **Vulkan 1.3** procedural 3D dungeon and subterranean living-world engine.

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Dependencies: Zero Third-Party Libs](https://img.shields.io/badge/Third--Party_Libs-Zero-2ea44f.svg)

![First-Person Dungeon Exploration, Safety-Lamp Viewmodel, and Multi-Slice Subterranean Radar](docs/images/01_gameplay_hud_dungeon.png)

**Procedural-Dungeons** synthesizes, simulates, renders, and persists an unbounded three-dimensional underground world—spanning vaulted stone dungeons, historical mines, piezometric karst caverns, flooded siphons, and selenite crystal rifts—from a single 128-bit seed. Every 3D mesh, coupled PBR material, physical sound effect, cavern impulse response, musical score, spoken NPC line, and shaped glyph is generated locally at runtime with **zero external third-party C/C++ libraries**, **zero pre-authored asset packs**, and **zero neural/ML inference**.

---

## Visual Gallery

| Checkpoint Breadcrumb & Explored-Only Return Beacon | Delver Mine Hoist Cage, Timber Shoring & Ore Veins |
| :---: | :---: |
| ![Breadcrumb Waystone and Return Path Beacon](docs/images/02_breadcrumb_return_beacon.png) | ![Delver Mine Counterweight Hoist Lift](docs/images/03_delver_mine_hoist.png) |
| **Selenite Crystal Rift, Vault Bats & Bioluminescent Flora** | **Unbounded $\mathbb{Z}^3$ Streaming & Causal Simulation** |
| ![Crystal Rift Cavern](docs/images/04_crystal_rift_cavern.png) | Stream seamlessly across horizontal corridors, spiral ramps, climbable piton shafts, counterweight lifts, and flooded siphons at exact $1\text{ mm}$ integer coordinate precision. |

---

## Key Capabilities

### 1. Causal Geology, Speleogenesis & Non-Softlockable 3D Dungeons
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$1,073.74\text{ km}$ provinces] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] $\times$ `1 mm` authoritative resolution) paired with camera-relative floating-origin presentation—zero seam cracks and zero floating-point drift at arbitrary distance.
- **Causal Crustal Pipeline:** 12 lithological host units, pluton contact aureoles, dipping faults, 3D piezometric water tables, 8 speleogenetic cave regimes (*vadose*, *epiphreatic*, *phreatic*, *hypogene*, *selenite geode*, *tectonic fissure*, *lava tube*, *talus*), and 6 hydrothermal/magmatic ore genesis models.
- **Multi-Story Dungeons & Historical Mines:** Vaulted masonry galleries, spiral stair/ramp shafts, operable sluice floodgates, counterweight hoist cage lifts, timber shoring, `35 mm` stone pressure-plate traps (crouch-safe & piton-wedgeable), and topological $G_{\text{walk}}$ non-softlock verification.
- **Watertight Dual-Feature Surface Nets & 3-Tier LOD:** Closed 2-manifold chunk extraction with interior Lipschitz cell skipping, distance/frustum-culled `LOD0`/`LOD1`/`LOD2` streaming, and radial flooded-shaft water collars with 3D waterfall plumes.

### 2. Physical Simulation, Survival Mechanics & Epistemic AI
- **6-Mode Millimetre Character Physics:** Seamless `Walk`, `Crouch/Crawl` (`0.75 m` squeeze passages), `Climb` (ladders, ropes, forged wall pitons), `Wading` (progressive sluice current drag), `Swim`, and underwater `Dive` with fall-impact and drowning damage.
- **Checkpoint Breadcrumbs & Explored-Only Return Beacon:** Drop a **Breadcrumb Waystone** (`K`) anywhere underground to set your active respawn anchor on death, and toggle the **Return Path Beacon** (`X`) to project glowing 3D directional chevrons back to your checkpoint strictly through corridors and chunks you have physically explored or observed.
- **Subterranean Hazards & Conservation Laws:** 3-zone stratified chamber gases (`O2`, `CO2`, `CH4`, `CO`, `H2S`), Davy safety-lamp methane halo & firedamp ignition (`>= 5.0% CH4`), Hoek-Brown roof stability & over-mining rockfall (`TalusMound`), barometric cave wind, magnetite compass deflection, 12-species sunlight-free troglomorphic ecology, and gram-balanced field crafting (`1`–`3`).
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is strictly separated from per-agent subjective knowledge ($\mathcal{K}$). NPCs navigate via smooth string-pulled 3D voxel A* and make utility decisions solely from finite-speed rumors, memories, and sensory observations—never omniscient world state.

### 3. Direct Vulkan 1.3 PBR Rendering & 48 kHz Cavern Acoustics
- **Vulkan 1.3 Presentation:** Turquin (2019) multi-scattering GGX microfacet PBR across 12 coupled procedural material classes, `512×512` 6-face omnidirectional lantern shadow cubemaps, crystal micro-glints, concentric ceiling-drip water ripples, volumetric methane/silt scatter, and self-contained Right-to-Left Arabic contextual shaping + UAX #9 Bidi text rendering.
- **48 kHz Physical Audio & Natural Speech:** Portal-graph acoustic diffraction, Sabine-calibrated 8-line Hadamard Feedback Delay Network (FDN) cavern reverb, hammer-tap echolocation, dynamic-programming cultural music (`Delver`, `Deepfolk`, `Ironbound`), physical modal/waveguide/granular SFX, and dual-tier `48 kHz` offline SAPI5 natural voice + `Q16.16` Klatt formant speech synthesis.

### 4. Transactional Persistence & Cross-Build Determinism
- **Crash-Safe V2 `.islwe` Container:** Dual 128-byte CRC32C/BLAKE3 superblocks, `FramedLzBlock` compression, reverse-scan recovery from torn writes, online compaction, and `F5`/`F9` quick-save/load.
- **Bit-Identical Determinism:** Checked 64/128-bit integer and `Q16.16` fixed-point math under `/fp:strict` (`-ffp-contract=off -fno-fast-math`) and RAII `ScopedDeterministicFp` hardware control-word guards produce bit-identical authoritative world hashes across `Determinism`, `Release`, and `Dev` builds and across `1` to `N` worker threads.

---

## Prerequisites

- **Compiler:** C++23 compiler — **MSVC 19.38+** (Visual Studio 2022 / 2026) on Windows x64, or **GCC 13+** / **Clang 17+** on Linux
- **Build System:** **CMake 3.24+** and **Ninja**
- **Graphics SDK:** **Vulkan 1.3** headers & runtime (`Vulkan SDK`, or system `vulkan-1.dll` + headers; SPIR-V shaders compile automatically at build time via `glslc` or `glslangValidator`)

---

## Quick Start

### 1. Configure & Build

Using CMake Presets (`determinism`, `release`, or `dev`):

```powershell
# Windows (Developer PowerShell / vcvars64 environment) or Linux
cmake --preset determinism
cmake --build --preset determinism
```

### 2. Play the Game

Launch the full first-person subterranean living-world experience (`1440×900` Vulkan 1.3 + 48 kHz spatial audio):

```powershell
# Windows
.\launch_game.cmd

# Linux / POSIX
./launch_game.sh
```

You can also pass custom world seeds, presets, or persistent `.islwe` world containers:

```powershell
.\launch_game.cmd --seed 2026 --world my_cavern.islwe --new
```

### 3. Visual & Audio QA Workbench and 3D Causal World Editor

```powershell
# 5-Tab Interactive QA Workbench (World 3D, 24 Procedural Assets, Audio/Voice, Geology, Persistence)
.\launch_qa_showcase.cmd

# 3D Causal World Editor (Why Exists, Objective Theta, Subjective NPC Kappa, Reversible SDF Carve)
.\launch_editor.cmd
```

---

## Controls Summary

| Key / Input | Action |
| :--- | :--- |
| `W` `A` `S` `D` + `Mouse` | Move (`Walk`, `Wade`, `Swim`, `Climb`) & first-person look |
| `Space` / `C` (`Left Ctrl`) | Jump, climb/swim up / Crouch-crawl (`0.75 m` passages & trap-safe) or dive down |
| `Left Shift` / `F` | Sprint / Toggle Free-Fly inspection camera |
| `E` | Interact (speak to NPCs, operate sluices & mine hoist lifts, gather ore/fungi/lore) |
| `R` (`LMB`) / `H` | Excavate rock & mine veins with hammer / Acoustic echolocation tap |
| `L` / `G` / `V` | Toggle safety lamp / Throw flare & wedge traps / Drive climbing piton |
| `K` / `X` | Place **Checkpoint Breadcrumb** (respawn anchor) / Toggle **Explored-Only Return Beacon** |
| `1` / `2` / `3` | Field craft: **Heal Poultice** (`1`), **Lamp Oil** (`2`), **Iron Pitons & Flares** (`3`) |
| `[` `]` / `Tab` | Shift subterranean radar Z-slice (`dCY`) / Cycle radar zoom |
| `F5` / `F9` / `Esc` | Transactional Quick-Save / Quick-Load / Exit |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for the complete gameplay, QA Workbench, and Causal World Editor reference.

---

## Executable Suite & Verification

Building the project produces **8 specialized executables** plus the unified **8-gate verification suite**:

| Target | Purpose | Example Invocation |
| :--- | :--- | :--- |
| `islwe_game` | Shipping first-person game + deterministic smoke & replay checks | `islwe_game --play --seed 42` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench | `islwe_showcase --seed 42` |
| `islwe_editor` | 3D Causal World Editor with $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` sculpting | `islwe_editor --ui` |
| `islwe_headless` | Zero-GPU / zero-window world genesis, simulation, region query & replay | `islwe_headless genesis --seed 42 --years 250` |
| `islwe_worldtool` | `.islwe` container diff, crash repair, compaction, seedscan & conformance | `islwe_worldtool conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR texture (`.bmp`) compiler/exporter | `islwe_mediagen --out exported_media` |
| `islwe_assetc` | Deterministic `.islwepak` content packager & sandbox verifier | `islwe_assetc --help` |
| `islwe_bench` | Authoritative 20 Hz tick, Surface Nets LOD0 & 48 kHz FDN DSP benchmark | `islwe_bench` |

### Run the Automated Verification Suite

```powershell
# Run all 8 verification gates (~162,100 assertions across crypto, SDF manifold closure,
# geology/hydro/gas conservation, non-omniscient AI, crash recovery, audio/TTS, and live Vulkan PBR)
ctest --preset determinism

# Verify single-thread vs. multi-thread bit-identical authoritative state hashes
.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4

# Verify simulation, meshing, and real-time DSP budgets
.\build\determinism\apps\bench\islwe_bench.exe
```

---

## Repository Structure & Documentation

- **[`SPECIFICATION.md`](SPECIFICATION.md):** Complete mathematical, physical, cryptographic, rendering, acoustic, and systems specification (Parts 1–20).
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 8-layer acyclic CMake target graph (`islwe_core` $\rightarrow$ `apps/*`), binary spatial coordinate hierarchy, and epistemic dataflow.
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** Detailed controls for `islwe_game`, `islwe_showcase`, and `islwe_editor`.

```text
Procedural-Dungeons/
├── CMakeLists.txt                # Root C++23 build definition (Dev, Release, Determinism)
├── CMakePresets.json             # Cross-platform Ninja configure, build & test presets
├── LICENSE                       # MIT License
├── README.md                     # Project overview, gallery & quick-start guide
├── SPECIFICATION.md              # Full normative engine specification
├── cmake/                        # Portable SPIR-V header compiler & Vulkan 1.3 discovery
├── docs/                         # Architecture guide, controls reference & screenshots
├── launch_game.{cmd,sh}          # One-click first-person game launchers
├── launch_qa_showcase.{cmd,sh}   # One-click 5-tab QA workbench launchers
├── launch_editor.{cmd,sh}        # One-click 3D causal world editor launchers
├── islwe_core/ .. islwe_tools_common/  # 17 strictly acyclic static engine libraries (Layers 0-7)
├── apps/                         # 8 executables (game, showcase, editor, headless, worldtool, mediagen, assetc, bench)
└── tests/islwe_tests/            # Unified 8-gate C++23 verification suite
```

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
