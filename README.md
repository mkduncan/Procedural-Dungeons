# Procedural Dungeons

**Procedural Dungeons** *(internal engine name: ISLWE — Infinite Subterranean Living-World Engine)* is a deterministic **C++23** and **Vulkan 1.3** first-person subterranean exploration game and engine with no third-party engine or middleware libraries (linking only the C++23 standard library, OS system libraries, and Vulkan).

[![CI](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml/badge.svg)](https://github.com/mkduncan/Procedural-Dungeons/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Version: 2.2.0](https://img.shields.io/badge/Version-2.2.0-2ea44f.svg)

![First-Person Subterranean Settlement Gameplay HUD, Arched Bridge, Waterwheel Forge, and Multi-Slice Radar](docs/images/08_gameplay_hud_settlement.png)

From a single 128-bit seed (`--seed <32-hex|u64>`), Procedural Dungeons generates, simulates, renders, replays, and persists an unbounded 3D underground world on an exact `1 mm` integer coordinate lattice: vaulted stone dungeons, historical mines, multi-chunk settlements with river-driven waterwheels and arched bridges, piezometric karst caves, flooded grottoes, and selenite crystal rifts. Every cryptographic primitive (`BLAKE3`, `CRC-32C`, `Philox-4x32-10`), fixed-point math evaluator (`Q16.16`), exact 256-bit geometric predicate, LZ codec, canonical JSON parser, Asymptotic-Decider QEF Surface Nets mesher, 27 procedural 3D subject recipes, 12 coupled PBR materials, 48 kHz Sabine 8-line Hadamard FDN audio engine, `Q16.16` Klatt formant voice (`744`-word author-curated ARPAbet lexicon), and Arabic contextual shaper + UAX #9 Bidi engine is implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC):** Interactive game (`islwe_game --play`, Pause/Settings/Key-Rebinding menu, `--quality`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui --world`), Win32 Per-Monitor V2 DPI, HID raw mouse, XInput gamepad, WASAPI `48 kHz` audio, deterministic `Q16.16` Klatt speech by default (opt-in offline SAPI5 via `Shift+V` / `--natural-voice`), Vulkan 1.3 dynamic rendering + `vkQueueSubmit2` (with Vulkan 1.2 `VkRenderPass` fallback), per-chunk static GPU buffers, `.cmd` launchers, and CLI tools.
> - **Linux x64 (GCC 14+ / Clang 18+):** Native **`xdg-shell` Wayland** (`pointer-constraints-unstable-v1` + `relative-pointer-unstable-v1` + `VK_KHR_wayland_surface`) and **XCB** (`VK_KHR_xcb_surface`, selectable via `ISLWE_PLATFORM_BACKEND=wayland|xcb`), Linux `evdev` (`/dev/input/event*`) + `/dev/input/js0` gamepad decoding, non-blocking **ALSA** `48 kHz` audio (with `ISLWE_ALSA_DEVICE` override and silent fallback), `Q16.16` Klatt speech, `.sh` launchers, and pure zero-Vulkan headless server builds (`--preset headless`).

---

## Visual Gallery

All nine gallery captures below were generated deterministically at **`1280×720`** via [`scripts/capture_screenshots.py`](scripts/capture_screenshots.py):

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

### 1. Causal Geology, Speleogenesis, Dungeons & Watertight 2-Manifold Surface Nets
- **Unbounded $\mathbb{Z}^3$ Spatial Lattice:** Hierarchical power-of-two integer coordinates (`MacroCoord` [$2^{30}\text{ mm} = 1,073.74\text{ km}$ provinces] $\times$ `CellCoord` [$65.536\text{ m}$] $\times$ `ChunkCoord3D` [$32.768\text{ m}$ chunks] at exact `1 mm` resolution) paired with chunk-relative floating-origin evaluation and automatic macro-province shifting (`shift_macro`).
- **Causal Crustal Pipeline:** 12 lithological rock units, 6 crustal depth regimes, macro batholiths & pluton contact skarn aureoles, macro-continuous dipping faults with seismic strain, 3D piezometric water tables, 8 speleogenetic cave processes, 8 grounded speleothem classes, and 6 ore/coal genesis models.
- **Dungeons, Mines & Multi-Chunk Settlements:** Dominator-tree non-softlock dungeons (`generate_dungeon`, `0.85 m` hollow secret walls, `35 mm` pressure plates), economic mine block optimization (`plan_mine`, causal abandonment, hoist cages & rails), balanced `SdfGraph` BVH carving, and organic 7-plot `SubterraneanSettlement` holds (linking `(0,0,1)` and East Annex `(1,0,1)` across a vaulted canal arcade).
- **Asymptotic-Decider QEF Surface Nets (`LOD0`/`LOD1`/`LOD2`):** 2-cell halo (`37³` at `LOD0`) extraction with exact bilinear Asymptotic Decider dual-component splitting + saddle-through-saddle quad-center fans (`0` non-manifold edges verified across single chunks and merged/welded 27-chunk `[-1,1]^3` neighborhoods), exact 256-bit `orient3d_mm` diagonal tie-breaking, `< 1e-6 m` 6-face seam identity across 20 seeds (including `cy <= -3`), and `57.3 ms` cold LOD0 chunk extraction (`<= 85 ms` budget).

### 2. Authoritative 6-Mode Physics, Conservation Laws, Parallel Simulation & Epistemic Separation
- **Authoritative Millimetre Physics & 6-DOF XPBD Props:** Live player motion runs directly through `PhysicsWorld::move_character` (`Stand`, `Crouch`, `Crawl` `0.68 m`, `Climb`/`Mantle`, `Swim`, `SubmergedDive`), coupled with `FlashFloodGrid` surge drag, thermoregulation (`35.0 °C` hypothermia onset), timber shoring (`Key 4`, `+0.60 SF`), and 6-DOF integer-quaternion rigid bodies (`QuatQ16`, exact sphere buoyancy, Coulomb friction, XPBD ceiling-tethered hanging lanterns, and `r × J` torque impulses).
- **Strict Conservation & Parallel Living-World Ticks (`1T == NT`):** Exact millilitre `HydroGraph` + coupled hydrostatic pipe `FlashFloodGrid`, 3-zone & `16×3×16` `SpatialGasGrid` (`1 µmol` exact, bulk `N2`/`O2` exempt from buoyant demixing, Boyle's-law air-bells, `5.0%–15.0% CH4` deflagration), Hoek-Brown roof mechanics & rockbursts, 12-species sunlight-free ecology (`0 mg` ledger conservation), 18-good / 12-recipe gram-balanced economy with `ActiveRecipeJob`s & physical trade caravans, `R0 <-> R4` tier transitions, finite-speed `RumorPacket`s, and fixed `20 Hz` `ClockSession` ticks invariant across `30/60/144 FPS` and `1..N` worker threads.
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is strictly separated from per-agent subjective beliefs ($\mathcal{K}$), finite-speed rumors, and NPC-authored parchment maps (`P` in-game).

### 3. Vulkan 1.3 Renderer, 48 kHz Cavern Acoustics, Quality Tiers & Accessibility
- **Vulkan 1.3 Renderer & Quality Tiers:** Uses Vulkan 1.3 dynamic rendering + synchronization2 + `vkQueueSubmit2` (with automatic Vulkan 1.1/1.2 `VkRenderPass` fallback), static `DEVICE_LOCAL` per-chunk GPU vertex/index buffers, 4-timestamp per-pass GPU telemetry, 4×3 12-class coupled PBR atlas, Turquin multi-scattering GGX PBR + dielectric wet clearcoat (`F0 = 0.021`), `512×512` 6-face omnidirectional lantern shadow cubemaps with 12-tap PCF, underwater Snell's window (`48.6°`), and working `Low`/`Medium`/`High`/`Ultra` quality tiers (`--quality` + Pause Menu) leaving `identity_hash` and `gameplay_hash` unchanged.
- **48 kHz Physical Audio, 27 Subject Recipes & Speech:** All **27 procedural 3D subject recipes** (Dual-Contouring CSG, Catmull-Clark/Loop subdivision, LSCM + Skyline UVs, L-systems, screened-Poisson skinning, 24-iter XPBD cloth) and 12 PBR classes, portal-graph diffraction, 6-tap early reflections + Sabine 8-line Hadamard FDN cavern reverb, 7 NHPP ambience families, DP cultural music (`ALG-MUSIC-DP-v1`), queue-paced WASAPI & ALSA output (with synthetic 48 kHz silent mixing on hardware-free hosts), deterministic `Q16.16` Klatt speech (**`744`**-word author-curated ARPAbet lexicon), and full Latin Extended-A + Arabic contextual shaping + UAX #9 Bidi.
- **Player Basics & Accessibility:** Pause/Settings/Key-Rebinding menu (`Esc`), keyboard/mouse/gamepad remapping saved to per-user JSON, hold-to-toggle stance/sprint/climb (`F4`), scalable UTF-8/Arabic HUD (`1.0x–1.75x`), `<= 8%` flicker cap across all lights, and 4-line FIFO captions.

### 4. Transactional Persistence (`WLD3`/`PLS2`), Checksummed Replays & Golden-Hash Determinism
- **Crash-Safe V2 `.islwe` Container & `ISLWE-REPLAY-V2`:** 64-bit file I/O, dual 128-byte superblocks (`Slot A` / `Slot B`), `LzBlock`/`FramedLzBlock` with overflow-safe `ParserLimits`, 7-phase atomic commit & reverse-scan recovery, atomic compaction swap, `WLD3`/`PLS2` full-state checkpoints (retaining `WLD2`/`PLS1` read compatibility), `F5`/`F9` quick-save/load in per-user save directories, and BLAKE3-checksummed command-and-checkpoint session replays ([`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md)).
- **Golden Hashes & Security Hardening:** Committed [`tests/islwe_tests/golden_hashes.json`](tests/islwe_tests/golden_hashes.json) verified bit-for-bit across 5 canonical seeds (`42`, `108`, `777`, `2026`, `99999`) via [`scripts/verify_golden_hashes.py`](scripts/verify_golden_hashes.py), 5 libFuzzer targets under `tests/fuzz/`, hardened mod sandboxing, and [`SECURITY.md`](SECURITY.md).

---

## Prebuilt Releases & Runtime Requirements

Tagged GitHub Releases publish prebuilt **Windows x64** (`Procedural-Dungeons-<tag>-win64.zip`) and **Linux x64** (`Procedural-Dungeons-<tag>-linux-x64.tar.gz`) archives with combined `SHA256SUMS.txt`:

- **Windows x64 Runtime Requirements:** Windows 10/11 x64, a Vulkan 1.2/1.3 GPU driver, and the **Microsoft Visual C++ 2015–2022 Redistributable (x64)** (`vcruntime140.dll` / `msvcp140.dll`); extract the `.zip` and launch `play_game.cmd`, `open_showcase.cmd`, or `open_editor.cmd`.
- **Linux x64 Runtime Requirements:** Ubuntu 24.04+ (`glibc 2.39+`) x64 with `libvulkan1` + GPU driver (or `mesa-vulkan-drivers`), `libwayland-client0` or `libxcb1`, and `libasound2t64` / `libasound2`; extract the `.tar.gz` and run `./play_game.sh`, `./open_showcase.sh`, or `./open_editor.sh`.

## Build Prerequisites

- **Compiler (C++23 + C):** Windows x64 MSVC 19.38+ (Visual Studio 2022 / 2026) or Linux x64 GCC 14+ / Clang 18+ (`libc++-18-dev`).
- **Build System:** CMake 3.24+ and Ninja.
- **Platform & Vulkan Packages:** Vulkan SDK (`glslc` or `glslangValidator`) on Windows; `libvulkan-dev`, `glslang-tools`, `libwayland-dev`, `libwayland-bin`, `wayland-protocols`, `libxcb1-dev`, `libasound2-dev` on Linux. Pure headless builds (`--preset headless`) require **no Vulkan, windowing, or audio headers**.

---

## Quick Start

### Windows x64

```powershell
cmake --preset determinism
cmake --build --preset determinism

# Run verification gates (on GPU-less machines, `--gate 8 --skip-gpu` exits with CTest skip code 77)
ctest --preset determinism --output-on-failure

# Verify golden hashes, hygiene lint, spec sync & budgets
python scripts/verify_golden_hashes.py --build-dir build/determinism
python scripts/check_hygiene_and_determinism.py
python scripts/sync_spec.py --check
.\build\determinism\apps\game\islwe_game.exe --verify-budgets --frames 20 --threads 4

# Launch the game, 5-tab QA Workbench, or 3D Causal World Editor
.\launch_game.cmd
.\launch_qa_showcase.cmd
.\launch_editor.cmd
```

### Linux x64

```bash
sudo apt-get install -y gcc-14 g++-14 ninja-build cmake libvulkan-dev mesa-vulkan-drivers \
  vulkan-validationlayers libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
  libasound2-dev glslang-tools

cmake --preset determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

./launch_game.sh
./launch_qa_showcase.sh
./launch_editor.sh
```

---

## Controls Summary

| Key / Gamepad | Action |
| :--- | :--- |
| `Esc` | **Pause & Settings Menu** (Save/Load/Quit, Quality Tier, Volume, FOV, Sensitivity, Key Rebinding) |
| `W` `A` `S` `D` + `Mouse` / `Left & Right Sticks` | Move (`Walk`, `Wade`, `Swim`, `Climb`) & first-person look (`M` toggles mouse capture) |
| `Space` / `C` / `Left Ctrl` | Jump, climb/swim up / Crouch / Crawl (`0.68 m`, trap-safe) or dive down |
| `Left Shift` / `F` | Sprint / Toggle Free-Fly inspection camera |
| `E` | Interact (NPCs, sluice wheels, mine hoist lifts, traps, fungi/ore/parchment maps) |
| `H` (`LMB`) / `R` (`RMB`) | Survey-hammer melee & `< 1.8 m` acoustic echo tap / Excavate persistent `Dcal` rock & veins |
| `L` / `G` / `B` (`Shift+B`) / `T` / `Y` | Safety lamp / Flare / 7 Chalk blazes / Piton + `100 m` guideline / Gyro transit |
| `P` / `K` / `X` | Epistemic **Parchment Map** / **Checkpoint Breadcrumb** / **Explored-Only Return Beacon** |
| `V` (`Shift+V`) | Speak status via `Q16.16` Klatt voice (`Shift+V` toggles optional Windows SAPI5 voice) |
| `1` / `2` / `3` / `4` | Gram-balanced crafting & shoring: **Poultice** (`1`), **Lamp Oil** (`2`), **Pitons/Flares** (`3`), **Timber Shoring** (`4`) |
| `F2` / `F3` / `F4` / `F6` | UI scale (`1.0x–1.75x`) / Locale (`en`/`ar`/`en-XA`) / Hold-vs-Toggle / Diagnostic shade modes |
| `F5` / `F9` | Transactional Quick-Save (`WLD3`/`PLS2`) / Quick-Load |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for full gameplay, CLI, QA Workbench, and Causal World Editor documentation.

---

## Executable Suite & Verification

All 8 executables report version `2.2.0` via `--version`, accept `--help` (exit `0`), and accept 128-bit hex or 64-bit decimal `--seed` values:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | First-person game, Pause/Settings, `--quality`, `--mods-dir`, `--slice`, `--record-replay`/`--replay-file`, `--verify-budgets`, `--determinism-check` | `.\build\determinism\apps\game\islwe_game.exe --verify-budgets --frames 20 --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench (`--frames <n>`, `--smoke`) | `.\build\determinism\apps\showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with `--world` / `--save-out`, $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` | `.\build\determinism\apps\editor\islwe_editor.exe --save-out test.islwe` |
| `islwe_headless` | Zero-GPU `genesis`, parallel `simulate [--turn-based]`, `hash-geometry`, `stats`, `region`, `audit`, `record`/`replay` | `.\build\determinism\apps\headless\islwe_headless.exe simulate --seed 42 --ticks 40 --threads 4` |
| `islwe_worldtool` | `.islwe` `diff`, `repair`, `compact`, `drop-caches`, `seedscan`, `conformance`, `slo` | `.\build\determinism\apps\worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager (`pack`) & sandbox verifier (`verify`) | `.\build\determinism\apps\assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Single- & multi-threaded 20 Hz tick, Surface Nets LOD0, 48 kHz FDN, RAM, VRAM & GPU timestamp benchmark | `.\build\determinism\apps\bench\islwe_bench.exe --runs 1` |

### Automated Verification Suite (`ctest`)

`islwe_tests` registers **8 independent CTest gates** (with `180 s` / `300 s` timeouts, `SKIP_RETURN_CODE 77` on `--skip-gpu`, and a 0-assertion failure guard) reporting both **distinct check sites** (`__FILE__:__LINE__`) and **executed assertions** (per-sample/per-vertex loop inflation has been collapsed into honest aggregate checks):

| CTest Target | Scope | Distinct Check Sites | Executed Assertions |
| :--- | :--- | :---: | :---: |
| `gate_1_crypto_math_config` | Official BLAKE3 multi-chunk/keyed/derive-key vectors, CRC32C, Philox carries/`uniform_int`/`bernoulli`, checked/wide/Q16 math + runtime negative-multiple `floor_div`/`floor_mod` invariants, UTF-8/JSON, 3D noise/Worley, `ScopedDeterministicFp`, `JobSystem`, 4-tier × 3-locale invariance | `217` | `308` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords, direct `normalize_world_position` overflow tests, origin rebasing, exact 256-bit `10^15 mm` geometric predicates | `34` | `34` |
| `gate_3_sdf_surfacenets_portal_lattice` | All 14 `SdfGraph` nodes, `SparseChunkVolume`, Asymptotic-Decider Surface Nets (6-face unrounded seams across 20 seeds + `cy <= -3`, mixed-LOD ray-cast seals, 0 non-manifold edges across merged 27-chunk `[-1,1]^3` neighborhoods), worker-pool `1T == 4T` LOD0–2, `<= 8%` flicker cap, LRU eviction, respawn, 7 damage sources, full active-play save -> restart -> load round-trip (`AP2-D24`) | `265` | `477` |
| `gate_4_geology_hydro_gas_structure_dungeons` | Field-by-field 12 rocks, exact depth boundaries, macro batholiths, dipping faults, `r^-3` magnetic dipoles, 8 caves, hand-computed conduit/Hoek-Brown/LEL/lamp boundaries, 10,000-tick exact water & 8-species gas conservation sweep (`AP4-E4`), non-softlock dungeons, 6-DOF rigid bodies & XPBD, Tier 1+2 3D A* | `260` | `5,119` |
| `gate_5_ecology_economy_epistemic_realization` | Causal epoch genesis, 12-species 0-solar/0-mg ecology, 18-good/12-recipe gram balance, `ActiveRecipeJob`s, caravans, `RumorPacket`s, `R0<->R4`, `resolve_proposals_deterministic`, `1T == 4T` & 30/60/144 FPS invariance, `ISLWE-REPLAY-V2`, QA `stance`/`sluice` | `88` | `195` |
| `gate_6_persistence_crash_recovery_sandbox` | 64-bit I/O, golden LZ/V2 byte vectors, dual superblock A/B fallback, `FramedLzBlock` bit-flip rejection, 7-phase torn-write recovery, `WLD3`/`PLS2`, atomic compaction, hostile inputs, `.islwepak` sandbox (incl. trailing-dot/symlink/`262,145`-entry rejection), hardened loopback QA server | `213` | `330` |
| `gate_7_media_audio_klatt_bidi` | All Part 13 solvers (CSG, Catmull-Clark/Loop, LSCM+Skyline, L-system, heat skinning, XPBD cloth), 27 recipes, 12 PBR classes, NHPP ambiences, FDN/Sabine/ITD/pinna, DP music, `Q16.16` Klatt (`744`-word lexicon), `AudioDevice`, CPU renderer & platform key/gamepad tests, `UserSettings` JSON, full Latin Extended-A + UAX #9 Bidi | `257` | `865` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live Vulkan 1.3 dynamic rendering + Sync2 + `vkQueueSubmit2` + legacy `VkRenderPass` + non-sRGB/RGBA + Low-tier shadow skip, 54B BMP header validation, sRGB-calibrated HUD text legibility, all 19 committed `256×144` reference PPM checks (`--skip-gpu` exits `77`) | `90` | `176` |
| **Gates 1–7 Headless Subtotal** | **Zero-GPU CPU Verification Suite (`0` failures)** | **`1,334`** | **`7,328`** |
| **Full 8-Gate Total** | **Complete CPU + Live Vulkan 1.3 Suite (`0` failures on `feat/conformance-2.3.0`)** | **`1,424`** | **`7,504`** |

### Measured Benchmarks (`islwe_bench` & `islwe_game --verify-budgets`)

*(All four build presets — `determinism`, `release`, `dev`, and `headless` — verify bit-for-bit against [`tests/islwe_tests/golden_hashes.json`](tests/islwe_tests/golden_hashes.json) across all 5 canonical seeds (`42, 108, 777, 2026, 99999`). Local 300-frame Intel Iris Xe profiling below reflects analytical 3D noise gradients, a vertex-only depth pre-pass, and front-to-back chunk sorting; CI runner numbers remain from the last enabled CI run while GitHub Actions is disabled.)*

<!-- BENCH_TABLE_START -->
Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py) (verified in CI against drift).

- **CI Source:** [GitHub Actions run `47702889530`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/47702889530) on commit `78aa36e` (2026-12-06); median of `3` runs per runner.
- **Local Hardware Source:** 11th Gen Intel Core i5-1135G7 @ 2.40 GHz (Windows 10 x64, MSVC Determinism (/O2 /fp:strict), GPU `Intel(R) Iris(R) Xe Graphics`), commit `feat/conformance-2.3.0` (2026-12-07); median of `3` runs, `300` measured frames.

| Metric | Spec Budget (§19.2) | Enforced in CI | Windows MSVC (CI) | Linux GCC 14 (CI) | Linux Clang 18 (CI) | Local Hardware |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| 20 Hz sim tick 1T / NT (`islwe_bench`) | `<= 4.00 ms` | Yes | `2 µs` / `2 µs` | `2 µs` / `2 µs` | `3 µs` / `3 µs` | `101 µs` / `137 µs` |
| Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids) | `<= 4.00 ms` | Yes | `70 µs` | `86 µs` | `105 µs` | `825 µs` |
| Cold chunk `(0,0,0)` LOD0 Surface Nets (`6,014` verts) | `<= 85.00 ms` (`NDEBUG`) | Yes (`NDEBUG`) | `26.08 ms` | `22.15 ms` | `22.87 ms` | `123.63 ms` |
| 48 kHz Early Reflections + 8-line FDN block (`islwe_bench`) | `<= 600 µs` | Yes | `10 µs` | `12 µs` | `12 µs` | `36 µs` |
| Full-world working-set RAM (`--verify-budgets`) | `<= 640 MiB` | Yes | `63.20 MiB` (`66,269,184 B`) | `308.59 MiB` (`323,584,000 B`) | `310.47 MiB` (`325,550,080 B`) | `172.96 MiB` (`181,366,784 B`) |
| Streamer estimated VRAM (`estimated_vram_bytes`, estimate) | `<= 512 MiB` | Yes | `44.24 MiB` (`46,391,880 B`) | `44.24 MiB` (`46,391,880 B`) | `44.24 MiB` (`46,391,880 B`) | `61.12 MiB` (`64,090,560 B`) |
| Vulkan device-local VRAM (`VK_EXT_memory_budget`) | `<= 512 MiB` | No *(telemetry)* | — *(no GPU)* | `1047.63 MiB` (`1,098,518,528 B`) *(host RAM, Lavapipe)* | `1058.46 MiB` (`1,109,880,832 B`) *(host RAM, Lavapipe)* | `69.88 MiB` (`73,277,440 B`) |
| Main-thread synchronous mesh stalls (`--verify-budgets`) | `0` | Yes | `0` | `0` | `0` | `0` |
| Offscreen `1280×720` CPU frame time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `417.64 ms` / `418.69 ms` / `421.21 ms` *(Lavapipe SW)* | `575.78 ms` / `582.53 ms` / `597.94 ms` *(Lavapipe SW)* | `28.02 ms` / `35.47 ms` / `57.48 ms` |
| Offscreen `1280×720` GPU timestamp time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `416.45 ms` / `417.50 ms` / `420.00 ms` *(Lavapipe SW)* | `574.20 ms` / `581.05 ms` / `596.45 ms` *(Lavapipe SW)* | `23.98 ms` / `28.79 ms` / `30.26 ms` |
| Local Iris Xe GPU pass breakdown (`main` / `shadow` / `HUD` `p50`) | *(profiling)* | No | — | — | — | `16.41 ms` / `7.56 ms` / `0 µs` |
| Local Iris Xe `Low` tier (`1280×720`, shadows off, `300` frames GPU `p50`/`p95`) | `<= 16.6 ms` *(60 FPS HW target)* | No | — | — | — | `12.06 ms` / `14.70 ms` |

> **Caveat on CI & Local measurements:** Linux CI runs offscreen rendering on **Mesa Lavapipe** (CPU software Vulkan rasterizer), so Linux CI working-set RAM includes the Lavapipe driver footprint (whereas GPU-less Windows CI does not) and Linux CI frame times establish functional timestamp/pipeline telemetry rather than hardware GPU performance. Local Intel Iris Xe hardware numbers are 300-frame captures taken on an integrated mobile iGPU (`i5-1135G7`) after replacing 6× finite-difference shader noise with analytical 3D noise gradients (`vnoise_d`/`fbm3_d`), adding a vertex-only depth pre-pass (`1.0×` overdraw), and sorting chunks front-to-back: `1280×720 High` GPU `p50` improved from `64.13 ms` (`56.47 ms` main) to `23.98 ms` (`16.41 ms` main, `7.56 ms` 6-face shadow cubemap), and `1280×720 Low` (shadows off) reaches `12.06 ms` GPU `p50` / `14.70 ms` `p95` (`15.72 ms` CPU `p50`, clearing `60 FPS` on integrated graphics). Note that the local cold-chunk mesh time (`123.6 ms` for `12,200` 2-manifold vertices) was measured under background laptop CPU contention; clean CI runners remain the authoritative `<= 85 ms` gate, and the Part 19 `60 FPS` `High`-tier target on mid-range discrete desktop GPUs is **not verified in CI**.
<!-- BENCH_TABLE_END -->

---

## Limitations & Scope Boundaries

A transparent summary of current physical-hardware boundaries, deferred checks, and intentional design scope (see also [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md) and [`docs/STATUS.md`](docs/STATUS.md)):

1. **GPU frame-time target & integrated GPUs:** The `60 FPS` (`16.6 ms`) `High`-tier interactive target applies to mid-range discrete desktop GPUs (`1440×900`/`1080p` High) and has not been benchmarked on discrete hardware in CI. On integrated Intel Iris Xe graphics (`Windows 10 x64`, `1280×720`, 300-frame capture), analytical 3D noise gradients + a vertex-only depth pre-pass + front-to-back chunk sorting improved `High` GPU `p50` from `64.13 ms` to `23.98 ms` (`~41.7 FPS` GPU) and `Low` (shadows off) from `47.95 ms` to `12.06 ms` GPU `p50` / `14.70 ms` `p95` (`15.72 ms` CPU `p50`, clearing `60 FPS` on integrated graphics). Use `--quality low` for `60+ FPS` on integrated GPUs.
2. **Physical Linux workstation hardware auditioning:** Interactive human playtesting on a physical Linux desktop, audible verification on physical Linux speaker hardware, and physical USB gamepad testing remain manual (see the checklist in [`docs/STATUS.md`](docs/STATUS.md)).
3. **Fluid & gas discretization scope:** Water surges use coupled multi-chunk `32×32` 2.5D hydrostatic pipe-model `FlashFloodGrid`s plus lumped `HydroGraph` conservation (`1 mL` exact), and resident atmospheric plumes use coupled `16×3×16` 3D `SpatialGasGrid`s plus 3-zone chamber columns (`1 µmol` exact), rather than full 3D Navier-Stokes volumetric CFD.
4. **Replays use unkeyed BLAKE3 checksums:** `ISLWE-REPLAY-V2` records authoritative simulation commands and intermediate state checkpoints guarded by an unkeyed BLAKE3-256 digest (`session_blake3`), not a public-key or HMAC signature. See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
5. **Speech defaults & Windows SAPI5:** Both `islwe_game` and `islwe_showcase` default to the deterministic built-in `Q16.16` Klatt formant synthesizer (`744`-word author-curated ARPAbet lexicon) on all platforms; optional Windows offline SAPI5 natural speech (`Shift+V` / `--natural-voice`) depends on OS-installed voices and is non-deterministic across machines.
6. **Save-file compatibility & single-player offline scope:** Save Container V2 supports `WLD3` (with `WLD2` backward read compatibility) and `PLS2` (with `PLS1` backward read compatibility); future incompatible schema versions fail closed with `SchemaFailure`. Networked multiplayer and external scripting VMs are out of scope.

---

## Repository Structure & Documentation

- **[`docs/CONFORMANCE.md`](docs/CONFORMANCE.md):** Full 381-item requirement-by-requirement conformance audit ledger and deferred verification queue.
- **[`docs/STATUS.md`](docs/STATUS.md):** 20-part specification status matrix and dated manual physical-hardware verification checklist.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** 19-target acyclic library DAG (`17` engine libraries in Layers `0–7` + `2` app-support static libraries in Layer `8`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, Pause/Settings/Key-Rebinding menu, accessibility flags, QA Workbench, and 3D Causal World Editor controls.
- **[`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md):** Complete schema and verification algorithm for `ISLWE-REPLAY-V2`.
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 20-part mathematical, physical, cryptographic, and systems specification (clickable TOC & verbatim §16.3 shaders kept synced via `scripts/sync_spec.py`).
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

---

## Development Approach

This project was designed, specified (`SPECIFICATION.md`), reviewed, and verified by the repository author, who directed AI coding agents through iterative implementation, refactoring, and automated testing. Every architectural invariant, golden hash, conformance claim, and documentation citation in this repository is checked directly against compiled code and automated test output rather than taken on trust.

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
