# Procedural Dungeons

**Procedural Dungeons** *(internal engine name: ISLWE — Infinite Subterranean Living-World Engine)* targets **`ISLWE-MONO-SPEC-3.0 (version 3.0.6)`** ([`SPECIFICATION.md`](SPECIFICATION.md)) in deterministic **C++23** and **Vulkan 1.3**. Under the `3.0` Two-Ring architecture (`§1.4`), Ring-0 first-party engine kernels (`L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, `L6_audio`, `.islwe` framing) remain completely free of third-party code, while Ring-1 statically links surgical, permissively licensed vendored dependencies verified offline by BLAKE3-256 ([`third_party/third_party.lock.toml`](third_party/third_party.lock.toml)) — pinned **`zstd 1.5.7`** (`BSD-3-Clause`, isolated to [`libs/L4_persistence/src/zstd_codec.cpp`](libs/L4_persistence/src/zstd_codec.cpp)) in `v3.0.0` and **`meshoptimizer v1.3`** (`MIT`, isolated to [`libs/L2_geometry/src/cluster_dag.cpp`](libs/L2_geometry/src/cluster_dag.cpp)) in `v3.1.0` (see [`third_party/THIRD_PARTY_NOTICES.md`](third_party/THIRD_PARTY_NOTICES.md)).

> **Current Claim Status (`§1.1`):** Reaching an empty Appendix B (`0` open items) establishes **`SpecificationClosed`** for `SPECIFICATION.md` (`ISLWE-MONO-SPEC-3.0 (version 3.0.6)`; note tag `v3.2.0` carries `**Version:** 3.0.4`). The repository does **not** claim **`ConformancePassing`** or **`CommercialAccepted`** (`3.2.1` conformance catch-up across Phases 1–4, Phases 5–10, the Phase 10 `A1` hardware performance gate, `A2`–`A4` ray-tracing/path-tracing gates, and independent human QA panels remain open/hardware-gated in [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md)).

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Version: 3.2.0](https://img.shields.io/badge/Version-3.2.0-2ea44f.svg)

*(GitHub Actions CI runs 11 jobs on standard free `windows-2025`, `ubuntu-24.04`, and `ubuntu-24.04-arm` runners across Windows MSVC x64, Linux GCC 14 x64, Linux Clang 18 x64, and Linux GCC 14 ARM64, plus weekly ASan+UBSan `fuzz.yml` runs; CI run URLs and tracked local verification logs are recorded in [`docs/VERIFICATION.md`](docs/VERIFICATION.md).)*

![First-Person Subterranean Settlement Gameplay HUD, Arched Bridge, Waterwheel Forge, and Multi-Slice Radar](docs/images/08_gameplay_hud_settlement.png)

From a single 128-bit seed (`--seed <0xhex128|u64>`), Procedural Dungeons generates, simulates, renders, replays, and persists an unbounded 3D underground world on an exact `1 mm` integer coordinate lattice: vaulted stone dungeons, historical mines, multi-chunk settlements with river-driven waterwheels and arched bridges, piezometric karst caves, flooded grottoes, and selenite crystal rifts. Every cryptographic primitive (`BLAKE3`, `CRC-32C`, `Philox-4x32-10`), fixed-point math evaluator (`Q16.16`), exact 256-bit geometric predicate, LZ codec, canonical JSON parser, Asymptotic-Decider QEF Surface Nets mesher, 27 procedural 3D subject recipes, 12 coupled PBR materials, 48 kHz Sabine 8-line Hadamard FDN audio engine, `Q16.16` Klatt formant voice (`744`-word ARPAbet lexicon, provenance unconfirmed), and Arabic contextual shaper + UAX #9 Bidirectional Algorithm resolver (`P1–P3`, `X1–X10`, `W1–W7`, `N0–N2`, `I1–I2`, `L1–L4`, over the supported Latin/Greek/Cyrillic/Hebrew/Arabic script repertoire and 15 BD16 paired brackets; verified against Unicode 16.0.0 `BidiTest.txt` `770,241/770,241` and repertoire-filtered `BidiCharacterTest.txt` `15,041/15,041`) is implemented directly in this repository without external asset packs or neural inference.

> **Platform Support at a Glance:**
> - **Windows x64 (MSVC):** Interactive game (`islwe_game --play`, Pause/Settings/Key-Rebinding menu, `--quality`), 5-tab QA Workbench (`islwe_showcase`), 3D Causal World Editor (`islwe_editor --ui --world`), Win32 Per-Monitor V2 DPI, HID raw mouse, XInput gamepad, WASAPI `48 kHz` audio, deterministic `Q16.16` Klatt speech by default (opt-in offline SAPI5 via `Shift+V` / `--natural-voice`), Vulkan 1.3 dynamic rendering + `vkQueueSubmit2` (with Vulkan 1.2 `VkRenderPass` fallback), per-chunk static GPU buffers, `.cmd` launchers, and CLI tools.
> - **Linux x64 / ARM64 (GCC 14+ / Clang 18+):** Native **`xdg-shell` Wayland** (`pointer-constraints-unstable-v1` + `relative-pointer-unstable-v1` + `VK_KHR_wayland_surface`) and **XCB** (`VK_KHR_xcb_surface`, selectable via `ISLWE_PLATFORM_BACKEND=wayland|xcb`), Linux `evdev` (`/dev/input/event*`) + `/dev/input/js0` gamepad decoding, non-blocking **ALSA** `48 kHz` audio (with `ISLWE_ALSA_DEVICE` override and silent fallback), `Q16.16` Klatt speech, `.sh` launchers, and pure zero-Vulkan headless server builds (`--preset headless`).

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
- **Causal Crustal Pipeline:** 12 lithological rock units (`CryoGlacialShelf` incl. `mat.glacial_ice`), 6 crustal depth regimes, macro batholiths & pluton contact skarn aureoles, macro-continuous dipping faults with seismic strain, 3D piezometric water tables, 9 speleogenetic cave processes (`§6.1` incl. `IceCave` & kilometer mega-caverns), 8 grounded speleothem classes, and 6 ore/coal genesis models.
- **Dungeons, Mines & Multi-Chunk Settlements:** Dominator-tree non-softlock dungeons (`generate_dungeon`, `0.85 m` hollow secret walls, `35 mm` pressure plates), economic mine block optimization (`plan_historical_mine_v3`, causal abandonment, hoist cages & rails), balanced `SdfGraph` BVH carving, and 8-district terraced `SubterraneanSettlement` holds (`grow_settlement_epochs`, linking `(0,0,1)` and East Annex `(1,0,1)` across a vaulted canal arcade).
- **Asymptotic-Decider QEF Dual Contouring (`LOD0`/`LOD1`/`LOD2`):** 2-cell halo (`37³` at `LOD0`) extraction with 12-step canonical-edge bisection, 12-sweep Jacobi QEF solving (`ALG-MESH-DUAL-CONTOUR-v3`), bilinear Asymptotic Decider dual-component splitting + saddle-through-saddle quad-center fans (`0` non-manifold edges checked in Gate 3 on merged 27-chunk `[-1,1]^3` neighborhoods), exact 256-bit `orient3d_mm` diagonal tie-breaking, and 6-face seam identity across 20 seeds (including `cy <= -3`). Cold-chunk `(0,0,0)` LOD0 extraction (`11,330` vertices, pure `binary64` terrain SDF) measures `35.64 ms` (Linux ARM64 GCC 14), `42.31 ms` (Windows MSVC), `50.13 ms` (Linux Clang 18), and `54.99 ms` (Linux GCC 14) (`ok=true` vs `85.00 ms` budget in 11/11 green CI run [`48724060401`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48724060401); historical `v2.3.0`/`v2.3.2` laptop runs recorded in [`docs/VERIFICATION.md`](docs/VERIFICATION.md)).

### 2. Authoritative 6-Mode Physics, Conservation Laws, Parallel Simulation & Epistemic Separation
- **Authoritative Millimetre Physics & 6-DOF XPBD Props:** Player motion runs through `PhysicsWorld::move_character` (`Stand`, `Crouch`, `Crawl` `0.68 m`, `Climb`/`Mantle`, `Swim`, `SubmergedDive`) over pure IEEE-754 `binary64` shared terrain SDF (`ChunkEvalAccelerator::eval_mm_d` / `eval_world_sdf_mm_exact`) and exact integer-millimetre collider primitives (`SolidColliderMm`, `radius_mm`, `half_h_mm`) in `eval_collision_sdf_mm` with no floating-point master override, coupled with `FlashFloodGrid` surge drag, thermoregulation (`35.0 °C` hypothermia onset), timber shoring (`Key 4`, persisted in `WLD5` `Dcal.shoring_posts`), attached `World::Hcal` gas sampling, and 6-DOF integer-quaternion rigid bodies (`QuatQ16`, exact sphere buoyancy, Coulomb friction, XPBD ceiling-tethered hanging lanterns, and `r × J` torque impulses). Note: transient streamer-owned creatures, props, and talus mounds still live outside `World::E`; full `3.0` channel and entity ownership migration (`§4.1` / `§11.4`) remains open in [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md).
- **Conservation & Parallel Living-World Ticks (`1T == NT`):** Exact millilitre `HydroGraph` + coupled hydrostatic pipe `FlashFloodGrid`, 3-zone & `16×3×16` `SpatialGasGrid` (`1 µmol` exact across `R0 <-> R4` tier transitions, bulk `N2`/`O2` exempt from buoyant demixing, Boyle's-law air-bells, `5.0%–15.0% CH4` deflagration), Hoek-Brown roof mechanics & rockbursts, 12-species sunlight-free ecology (`0 mg` ledger conservation), 18-good / 12-recipe gram-balanced economy with `ActiveRecipeJob`s & physical trade caravans, `R0`–`R4` realization tiers, finite-speed `RumorPacket`s, and fixed `20 Hz` `ClockSession` ticks invariant across `30/60/144 FPS` and `1..N` worker threads.
- **Strict $\Theta$ vs. $\mathcal{K}$ Epistemic Split:** Objective world history ($\Theta$) is strictly separated from per-agent subjective beliefs ($\mathcal{K}$), finite-speed rumors, and NPC-authored parchment maps (`P` in-game).

### 3. Vulkan 1.3 Renderer, 48 kHz Cavern Acoustics, Quality Tiers & Accessibility
- **Vulkan 1.3 Renderer & Quality Tiers:** Uses Vulkan 1.3 dynamic rendering + synchronization2 + `vkQueueSubmit2` (with automatic Vulkan 1.1/1.2 `VkRenderPass` fallback), static `DEVICE_LOCAL` per-chunk GPU vertex/index buffers, 4-timestamp per-pass GPU telemetry, 4×3 12-class coupled PBR atlas, Turquin multi-scattering GGX PBR + dielectric wet clearcoat (`F0 = 0.021`), `512×512` 6-face omnidirectional lantern shadow cubemaps with 12-tap PCF, underwater Snell's window (`48.6°`), and `Low`/`Medium`/`High`/`Ultra` quality tiers (`--quality` + Pause Menu) leaving `identity_hash` and `gameplay_hash` unchanged.
- **48 kHz Physical Audio, 27 Subject Recipes & Speech:** All **27 procedural 3D subject recipes** (Dual-Contouring CSG, Catmull-Clark/Loop subdivision, LSCM + Skyline UVs, L-systems, screened-Poisson skinning, 24-iter XPBD cloth) and 12 PBR classes, portal-graph diffraction, 6-tap early reflections + Sabine 8-line Hadamard FDN cavern reverb, 7 NHPP ambience families, DP cultural music (`ALG-MUSIC-DP-v1`), queue-paced WASAPI & ALSA output (with synthetic 48 kHz silent mixing on hardware-free hosts), deterministic `Q16.16` Klatt speech (**`744`**-word ARPAbet lexicon, provenance unconfirmed), and Latin Extended-A + Arabic contextual shaping + UAX #9 Bidi (`P1–P3`, `X1–X10`, `W1–W7`, `N0–N2`, `I1–I2`, `L1–L4`, supported script repertoire & 15 BD16 bracket pairs).
- **Player Basics & Accessibility:** Pause/Settings/Key-Rebinding menu (`Esc`), keyboard/mouse/gamepad remapping saved to per-user JSON, hold-to-toggle stance/sprint/climb (`F4`), scalable UTF-8/Arabic HUD (`1.0x–1.75x`), configurable light flicker cap (`<= 8%` pulse depth), and 4-line FIFO captions.

### 4. Transactional V3 Persistence (`WLD5`/`PLS4`, `ZstdFrame`), V2 Migration & Golden-Hash Determinism
- **Crash-Safe V3 `.islwe` Container & `ISLWE-REPLAY-V3`:** 64-bit file I/O, dual 128-byte superblocks (`Slot A` / `Slot B`), vendored `zstd 1.5.7` (`ZstdFrame`, `level = 6`, bounded `windowLog <= 23` / `8 MiB`, `ZSTD_CONTENTSIZE_UNKNOWN` rejected) + `LzBlock`/`FramedLzBlock` with `ParserLimits` (`16 GiB` / `256 MiB`), 7-phase atomic commit & reverse-scan recovery validating `Superblock`/`Directory`/`TxCommit`, `"IWR3"` enforcement (`EventStubRecord`, `FluxLedgerRecord` `UPGX`/`FluxReceipt`), atomic compaction preserving `SafeToSkip`, native `WLD5`/`PLS4` (`120 kHz` ticks, `mK` temps, `BranchId`, `23` channels), `U-LAB` save write-guard (`--profile lab`), non-destructive V2 -> V3 auto-migration + `"BRK2"` SDF sign inversion (`islwe_worldtool migrate` & direct open in `islwe_game`/`islwe_headless`), non-merging branch fork (`islwe_worldtool fork`/`diff`), `F5`/`F9` quick-save/load, and BLAKE3-checksummed 10-command session replays ([`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md)). Note: new `3.0.0` seeds produce different deterministic worlds and golden hashes than `2.x` due to solid-negative SDF ($D < 0$), scoped chamber floors, `120 kHz` time, and `u64` Philox ordinals.
- **Golden Hashes, ABI & Security Hardening:** Committed [`tests/islwe_tests/golden_hashes.json`](tests/islwe_tests/golden_hashes.json) verified bit-for-bit across Windows MSVC x64, Linux GCC 14 x64 (`Debug`/`Dev`/`Release`/`Determinism`/`Headless`), Linux Clang 18 x64 (`libc++`), and Linux GCC 14 ARM64 across 5 canonical seeds (`42`, `108`, `777`, `2026`, `99999`) via [`scripts/verify_golden_hashes.py`](scripts/verify_golden_hashes.py) (`70/70` bit-identical keys with `headless_*_hash == game_*_hash`; `50/50` keys on `headless`), optional C11/C++23 `upg_backend_v1.h` ABI header verified under `-std=c11`, 7 libFuzzer targets under `tests/fuzz/` built with `-fsanitize=fuzzer-no-link` and run in `ci.yml` + weekly `.github/workflows/fuzz.yml` (`600 s` × 7 under ASan+UBSan), ThreadSanitizer + LLVM source coverage + regression-guard CI jobs, hardened mod sandboxing, and [`SECURITY.md`](SECURITY.md).

---

## Prebuilt Releases & Runtime Requirements

Tagged GitHub Releases (`v2.2.0`, `v2.3.2+`) publish prebuilt **Windows x64** (`Procedural-Dungeons-<tag>-win64.zip`) and **Linux x64** (`Procedural-Dungeons-<tag>-linux-x64.tar.gz`) archives with combined `SHA256SUMS.txt` built and verified via `.github/workflows/release.yml` (historical `v2.3.0` and `v2.3.1` shipped Windows-only archives while CI was temporarily disabled).

- **Windows x64 Runtime Requirements:** Windows 10/11 x64, a Vulkan 1.2/1.3 GPU driver, and the **Microsoft Visual C++ 2015–2022 Redistributable (x64)** (`vcruntime140.dll` / `msvcp140.dll`); extract the `.zip` and launch `play_game.cmd`, `open_showcase.cmd`, or `open_editor.cmd`.
- **Linux x64 Runtime Requirements:** Ubuntu 24.04+ (`glibc 2.39+`) x64 with `libvulkan1` + GPU driver (or `mesa-vulkan-drivers`), `libwayland-client0` or `libxcb1`, and `libasound2t64` / `libasound2`; extract the `.tar.gz` and run `./play_game.sh`, `./open_showcase.sh`, or `./open_editor.sh`.

## Build Prerequisites

- **Compiler (C++23 + C):** Windows x64 MSVC 19.38+ (Visual Studio 2022 / 2026) or Linux x64 GCC 14+ / Clang 18+ (`libc++-18-dev`).
- **Build System:** CMake 3.24+ and Ninja.
- **Platform & Vulkan Packages:** Vulkan SDK (`glslc` or `glslangValidator`) on Windows; `libvulkan-dev`, pinned upstream `KhronosGroup/glslang 16.7.0` (installed via `bash scripts/install_pinned_glslang.sh`), `libwayland-dev`, `libwayland-bin`, `wayland-protocols`, `libxcb1-dev`, `libasound2-dev` on Linux. Pure headless builds (`--preset headless`) require **no Vulkan, windowing, or audio headers**.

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
.\build\determinism\apps\islwe_game\islwe_game.exe --verify-budgets --frames 20 --threads 4

# Launch the game, 5-tab QA Workbench, or 3D Causal World Editor
.\launch_game.cmd
.\launch_qa_showcase.cmd
.\launch_editor.cmd
```

### Linux x64 / ARM64

```bash
sudo apt-get install -y gcc-14 g++-14 ninja-build cmake libvulkan-dev mesa-vulkan-drivers \
  vulkan-validationlayers libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
  libasound2-dev curl ca-certificates
bash scripts/install_pinned_glslang.sh "$HOME/.local/glslang-16.7.0"
export PATH="$HOME/.local/glslang-16.7.0/bin:$PATH"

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
| `H` (`LMB`) / `R` | Survey-hammer melee & `< 1.8 m` acoustic echo tap / Excavate persistent `Dcal` rock & veins (`RMB` defaults to hold-to-look) |
| `L` / `G` / `B` (`Shift+B`) / `T` / `Y` | Safety lamp / Flare / 7 Chalk blazes / Piton + `100 m` guideline / Gyro transit |
| `P` / `K` / `X` | Epistemic **Parchment Map** / **Checkpoint Breadcrumb** / **Explored-Only Return Beacon** |
| `V` (`Shift+V`) | Speak status via `Q16.16` Klatt voice (`Shift+V` toggles optional Windows SAPI5 voice) |
| `1` / `2` / `3` / `4` | Gram-balanced crafting & shoring: **Poultice** (`1`), **Lamp Oil** (`2`), **Pitons/Flares** (`3`), **Timber Shoring** (`4`) |
| `F2` / `F3` / `F4` / `F6` | UI scale (`1.0x–1.75x`) / Locale (`en`/`ar`/`en-XA`) / Hold-vs-Toggle / Diagnostic shade modes |
| `F5` / `F9` | Transactional Quick-Save (`WLD5`/`PLS4`) / Quick-Load |

See [`docs/CONTROLS.md`](docs/CONTROLS.md) for full gameplay, CLI, QA Workbench, and Causal World Editor documentation.

---

## Executable Suite & Verification

All 8 executables report version `3.2.0` via `--version`, accept `--help` (exit `0`), and accept 128-bit hex (`0x`-prefixed or `a-f`) or 64-bit decimal `--seed` values:

| Executable | Purpose | Verified Command Example |
| :--- | :--- | :--- |
| `islwe_game` | First-person game, Pause/Settings, `--quality`, `--mods-dir`, `--slice`, `--record-replay`/`--replay-file`, `--verify-budgets`, `--determinism-check` | `.\build\determinism\apps\islwe_game\islwe_game.exe --verify-budgets --frames 20 --threads 4` |
| `islwe_showcase` | 5-tab interactive Vulkan 1.3 + 48 kHz QA Workbench (`--frames <n>`, `--smoke`) | `.\build\determinism\apps\islwe_showcase\islwe_showcase.exe --smoke` |
| `islwe_editor` | 3D Causal World Editor with `--world` / `--save-out`, $\Theta$/$\mathcal{K}$ inspector & undoable `Dcal` | `.\build\determinism\apps\islwe_editor\islwe_editor.exe --save-out test.islwe` |
| `islwe_headless` | Zero-GPU `genesis`, parallel `simulate [--turn-based]`, `hash-geometry`, `stats`, `region`, `audit`, `record`/`replay` | `.\build\determinism\apps\islwe_headless\islwe_headless.exe simulate --seed 42 --ticks 40 --threads 4` |
| `islwe_worldtool` | `.islwe` `diff`, `repair`, `compact`, `drop-caches`, `migrate`, `fork`, `seedscan`, `conformance`, `slo` | `.\build\determinism\apps\islwe_worldtool\islwe_worldtool.exe conformance` |
| `islwe_mediagen` | Procedural 3D mesh (`.obj`) & coupled PBR map (`.bmp`) compiler/exporter | `.\build\determinism\apps\islwe_mediagen\islwe_mediagen.exe` |
| `islwe_assetc` | Deterministic `.islwepak` content packager (`pack`) & sandbox verifier (`verify`) | `.\build\determinism\apps\islwe_assetc\islwe_assetc.exe --help` |
| `islwe_bench` | Single- & multi-threaded 20 Hz tick, Surface Nets LOD0, 48 kHz FDN, RAM, VRAM & GPU timestamp benchmark | `.\build\determinism\apps\islwe_bench\islwe_bench.exe --runs 1` |

### Automated Verification Suite (`ctest`)

`islwe_tests` registers **8 independent CTest gates** (with `180 s` / `300 s` / `420 s` timeouts, `SKIP_RETURN_CODE 77` on `--skip-gpu`, and a 0-assertion failure guard) reporting both **distinct check sites** (`__FILE__:__LINE__`) and **executed assertions** (per-sample/per-vertex loop inflation has been collapsed into honest aggregate checks):

| CTest Target | Scope | Distinct Check Sites | Executed Assertions |
| :--- | :--- | :---: | :---: |
| `gate_1_crypto_math_config` | Official BLAKE3 multi-chunk/keyed/derive-key vectors, CRC32C, Philox `u64`/`u32` carries/`uniform_int`/`bernoulli`, `FailureKind` `0..13`, `StableIdRegistry` KAT, checked/wide/128-bit `wide_divmod_s`+LE/Q16 RNE math + all 21 §3.3.1 KATs + `120 kHz` time/`mK` temp, UTF-8/JSON/`ParserLimits`/`parse_toml`, 3D `"ISLWE/NOISE"` noise & independent 27-neighbor `worley3_q16` oracle (`[8192, 57344]` jitter, `f2 - f1 > 0`, neighbor-cell wins), `256`-bit `orient3d_mm`, `ScopedDeterministicFp` (FTZ/DAZ/FZ + §2.1 layout `static_assert`s), Part 1 governance (`SpecAmbiguity` all 5 fields, ordered `MaturityStage`s) & full `A0–A4` `HardwareTierBudget`/`parse_hardware_tier`/`apply_hardware_tier`, `islwe_tablegen`, `JobSystem` (1–8T FP guard + 2-worker `enqueue()` poison-then-probe), `upg_backend_v1.h` C11/C++23 ABI, `A0–A4` config + strict TOML overrides | `362` | `1,106` |
| `gate_2_spatial_and_predicates` | 1 mm power-of-two 3D coords (`Region`/`District`/`Chunk`/`BrickKey`/`OriginAnchor`), zero-FP conversions, `normalize_world_position` (`FailureKind::Overflow`) & `rebase_origin_mm` `abs(Δmacro) > 2^33` overflow, exact 256-bit/512-bit + binary64-filtered `orient2d_mm`/`orient3d_mm`/`insphere_mm`, SoS tie-breaking, permutation-invariant 3D Bowyer-Watson Delaunay, right-handed `render::make_look_at` camera basis (`-Z` forward, `+X` right, `+Y` up) | `84` | `722` |
| `gate_3_sdf_surfacenets_portal_lattice` | All 15 `SdfGraph` nodes (`D < 0` solid-negative convention incl. `SmoothMax` & `Warp` Lipschitz bounds + binary/smooth AABB pruning; real content reaches `Plane`/`Box`/`Capsule`/`Sweep`/`Union`/`Intersect`/`Warp` from `csg_root` on 5 fixed chunks after removing the non-spec alcove; remaining 8 node kinds are unit-tested only pending Phases 5/8), certified `128 mm` `SparseChunkVolume` bricks & `compact_overflowing_dcal_chunks` no-double-apply compaction, `ALG-MESH-DUAL-CONTOUR-v3` (12-step canonical-edge bisection + Jacobi QEF incl. `rank_eps`, `0.08`, subproblems, & multi-component crease QEF, `orient3d_mm` tie-break, skirtless `LOD1`, Asymptotic Decider + `saddle_pinch_fans`, `brick_interval_mm()` soundness, `240×` 20-seed 6-face `0 ULP` seams on `LOD0`/`LOD1` + `cy <= -3`, runtime `HeroLOD`, mixed-LOD ray-cast seals), `UNI-MESH-001..004` manifold/enclosure verifier (`HeroLOD` `512 mm` thin-wall, piercing/coplanar/`>100k`-tri, `300`-voxel enclosure), Ring-1 `meshoptimizer` Cluster DAGs (`<=64v/<=124t`), crack-free cuts, Region merge & 64-bit VisBuffer bit-packing, `A0–A3` budgets & `A0` `LOD2`, portal-BFS unpinned `LOD1`, `7×7×7` `LOD2`, `LOD2->LOD1->LOD0` eviction, async `ChunkPlan` (`0` stalls, 100-frame `commit_barrier p99 <= 2.0 ms`, `Gamma_G` `prefetch`), `-16,384 mm` background / `1250/1150/850 mm` `smax` / `+3.2 m` halo / `[-2,400, +3,200]` early-out, all 9 causal archetypes, pre-relief `DepositTalus` composition, `TalusCollapse` + solid 8-class speleothem SDF union (incl. `IceCave` `mat_id == 12`) & deferred-vs-eager `speleothem_bounds_mm` parity, worker-pool `1T == 4T`, `<= 8%` flicker cap, LRU eviction, integer `CharacterBody`, `eval_collision_sdf_mm` & `SolidColliderMm`, fixed-chunk `1.6` prop-collider (`col_c={-1,0,-1}`), `3.17` settlement seam (`c_settle0={1,0,-1}<->c_annex={2,0,-1}`), & `AP3-A10` karst (`kAp3KarstChunk={1,-1,-1}`), plus all 6 formerly `find_causal_chunk` checks pinned (`c_sv`/`c_floor`/`c_ceil={0,-1,1}`, `c_hoist={3,-3,-1}`, `c_mine_dry={-1,0,0}`, `AP3-E10` `cs`), §1.2 camera `yaw=0` basis / extracted `SurfaceNetVertex` outward normals / `smax`/`smin` duality / `kSdfBackgroundSolidMm = -16,384 mm`, bounded rockfall & melee combat, `World::A` settlements, `Hcal` gas, `WLD5`+`PLS4` active-play round-trip | `506` | `121,518` |
| `gate_4_geology_hydro_gas_structure_dungeons` | Field-by-field 12 rocks, `"ISLWE/GEO/VORONOI"`, Delaunay 1-ring topological `neighbor_edges` & all 6 `dominant_crustal_regime`s, `(dist_sq_mm ASC, site_id ASC)` bisector, `PrincipalStressTensorQ16` `{s1, s2, s3, azimuth_q16}` consumers (`Hoek-Brown`, `rockburst`, `speleogenesis`), verbatim 6 depth names & `T(Y)`, `5.3-R1a` pluton stocks (`120–420 m`)/`1–3` dikes/`85 m` aureole/Skarn+Marble & `25 km` batholiths, `"ISLWE/GEO/STRATA"` + macro-continuous `dip_faults[]` strata & `GeologicAgeYears` beds, `[48..78 deg]` faults (`GSI -25`, `10x` perm), 6-model ore precedence `1>2>3>4>5>6` + `ore_richness_u16` (`1..95%` clamp) + multi-pluton/fault runtime `dispatch_ore_multi`, `CryoGlacialShelf` & `mu=0.08` `mat.glacial_ice` sliding, host-gated `r^-3` dipoles (`±65,000 mdeg` clamp & gyro immunity), §6.1 `4.194 km` untruncated Bridson (`k=30`, `5×5×5` hash, `2*r` halo) + SoS Delaunay + Q16.16 Dijkstra 4-key tie-break (`sort_cave_dispatch_candidates`) + monotonic `Q_e` + 9-process precedence + MegaCavern (`arch_support_envelope_mm -> Rho` + waterfall/watershed/mist)/quiet-transit pacing, §6.2 N-way 3D weaving (`ALG-ENCOUNTER-NWAY-v3` all 4 dispositions incl. `GradeSeparate` in `4.21`/`4.27(a)`, 6 tie-break keys & `hard_lock`), pure parent-Region `DistrictCaveNetwork`/fixed-chunk `FlowBoundaryContract` (water+air) slicing (`kFixedSliceChunks`/`reg_chunk`/`rt_chunk` + `dnet_quiet.edges.empty()`), `4.194 km` spanning lattice, `VerticalMorphologyProfile` (`1..5`) + `"GENERATION_PROFILE_UNSATISFIED"`, `Minecart`/`Hoist` & `Gamma_{S,G,N}`, `12..36`-node B-spline `CaveSkeleton` + jumpable chasms (`<= 3.2 m`), §6.3 8-class / 4-material speleothems (`dm/dt`, `D_world = min(D_world, D_spel)`, `column_support_mm -> Rho`, `Psi`/`Hcal` `3*5 mL` drips + `compute_stalactite_drip_audio` Minnaert consumer, `15°–65°` drapery, `-350 mm` rimstone micro-pool, `+250 mm` helictite/hoarfrost, `±1,100 mm` selenite, host-rock-only `S03` burial via `include_speleothems=false`), §10.1 attributed grammars & `ConstraintCoordinator` (`ALG-07`, 18 motifs, 6 programs, multi-hop/`Soft`/lexicographic solver, non-commuting 4-key permutation invariance, `max_candidates` `BudgetExceeded`, `§4.2.1` Part 4 commit, 6 `HistoricalMotifEvent`s, `(WorldId, ReservationId)` unique reservation + `WLD5` persistence, runtime `ensure_plan`/`run_world_genesis`/real-geology `sync_chunk`), §10.2 multi-story non-softlockable BSP dungeons (`ALG-08`, `builder_culture`, `gate_count <= 4`, `ChasmBridge`, `concealed_secret_wall` `SecretHollowVault`, `n*16*2` proof, `PressureTrap` provenance & `piton_count > 0`, full multi-elevation room carving & lock/key gate unlocking), §10.3 historical mines (`ALG-09`, 3-stage `OreEstimate`, `sample_geology_with_macro` Worley `-4` GSI & `surface_datum_temp_mK`, `sort_mine_extraction_order` permutation tie-break, `route_mine_haulage_astar <= 8%`, `tech_tier`/`hydro_risk_u16`, hoist/soughs/brattices/minecart brakes, runtime `DelverMine`) & 3D terraced subterranean cities (`ALG-10`, enum-indexed `kDistrictSizes[8]`, exact `epochs`, non-hard-gated dry growth, `sort_settlement_candidates` tie-break, `reoccupy_settlement_epoch` in `run_world_genesis`/`ensure_plan`, `role == 2u` `has_sluice_gate`/`has_undershot_waterwheel` meshing/spawning/animation, pinned `4.32(c)` chunks), `S02` (`seed 21002`, `0/5/10 m`, `1 m` arched bridge, `x=0` `0 ULP` seam, 18-pair nav/flood-fill parity)/`S03` (`seed 21003` real `s03_rnet` `Vadose->Keyhole->Phreatic` + fixed `kS03KarstChunks`/`kS03IceMacro`), `FiredampBlast`, `R0 <-> R4` gas & water sweeps, 6-DOF/XPBD + `2.1-R3c` poisoned-FP entry/restore guards (`move_character`, `step_rigid_bodies_and_constraints`, `step_hydrology`), `450 mm`-compliant A* | `863` | `117,844` |
| `gate_5_ecology_economy_epistemic_realization` | Epoch genesis, field-by-field 12-species / 18-good / 12-recipe / 3-culture catalogs, `ActiveRecipeJob`s, caravans, `RumorPacket`s, `R0 <-> R4`, all 23 `kChannelRegistry` entries (index/symbol/member/`StateClass`/`DeterminismClass` incl. `Gcal`/`Gamma` `AuthoritativeSemantic`), `drop_derivable_caches()` preserving compacted `SBK3` `V.chunks`, `H`/`L`/`T`/`EventStub`/`E.soa`+`active_index`, 9-step `step_world_tick` epochs & `Rho.last_tick_{accepted,rejected}_proposals`, all 8 `ConservedQuantity` ordinals (`1..8`), exact 86B `FluxReceipt` LE offsets & negative tests (incl. both-null rejection in `deserialize_flux_receipt`/`serialize_upgx_batch`), `UPGX` 56B `ConservationGate`, exact 7-field `§4.2.1` `StateProposal` (`proposer_id.hi`, 20-item 3-key tie-stability `exclusive=false/true`, empty `AabbMm`), all 12 `WorldEventType` ordinals (`0..11`) & 8-field `WorldEvent` layout, `1T == 4T == 8T` & `30/60/144 Hz` invariance, `1.2M`-tick `ClockSession`, 10-cmd `ISLWE-REPLAY-V3` + lowercase seed hex + `ReplaySession::from_json_verified` bounds (`history_years`, `fixed_step_ticks`, `ParserLimits`), QA `stance`/`sluice` | `246` | `480` |
| `gate_6_persistence_crash_recovery_sandbox` | 64-bit I/O, golden `LzBlock`/`WLD5` (`principal_stress_s2_q16`, `span_azimuth_q16`, all 12 `WorldEventType` ordinals `0..11` + invalid `12` rejection)+`PLS4`+`DCV1` `Gcal` vectors, vendored `zstd 1.5.7` (`ZstdFrame` `level=6`, `8 MiB` `windowLog=23` cap with pre-alloc `windowLog=24` `ParserBound` rejection, ratio-bomb `ParserBound`, `ZSTD_CONTENTSIZE_UNKNOWN` rejection), strict `"IWR3"` across all 4 record types (`Superblock`, `Directory`, `TxCommit`, `Segment`) + `EventStubRecord`/`FluxLedgerRecord` + `"SBK3"` compacted V3 `DeltaArchive` round-trip, `TxCommit` chain validation, `ParserLimits` (incl. `max_record_raw_bytes` & `max_directory_entries` `ParserBound` propagation), `U-LAB` write-guard, non-destructive `migrate_v2_to_v3`/`open_or_migrate_world_container` + `MigrationEpoch` (`7`) + exact `×120` V2 ticks & `Overflow` + `"BRK2"` inversion on `tests/fixtures/v233_genesis_seed42.islwe`, `fork_local_branch`/`detect_branch_conflict`, dual superblock A/B fallback, 7-phase torn-write recovery, legacy `v2.2.0` `WLD2` refusal, `drop_derivable_caches` -> rebuild parity, atomic compaction (`compact_overflowing_dcal_chunks` + `applied_dcal_counts_` reload guard) preserving `SafeToSkip`, hostile inputs, `.islwepak` sandbox, TCP loopback QA dispatcher (`9` ops) | `415` | `541` |
| `gate_7_media_audio_klatt_bidi` | All Part 13 solvers, 27 recipes, 12 PBR classes + `mat.glacial_ice` (`IOR = 1.310`, roughness `0.065`, `128×128` & `256×256` synthesis), NHPP ambiences, FDN/Sabine/ITD/pinna, DP music, `Q16.16` Klatt (`744`-word lexicon), `AudioDevice` + silent starvation underflow fault injection, CPU renderer, XInput press+release & platform key/gamepad tests, `UserSettings` JSON, Latin Extended-A + UAX #9 Bidi conformance (`P1–P3`, `X1–X10`, `W1–W7`, `N0–N2`, `I1–I2`, `L1–L4`, supported script repertoire & Unicode 16.0.0 edge cases) | `299` | `942` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | Live Vulkan 1.3 dynamic rendering + Sync2 + `vkQueueSubmit2` + legacy `VkRenderPass` + non-sRGB/RGBA + High-vs-Low pixel-delta + `mat_id == 12` (`mat.glacial_ice` `IOR = 1.310` + `4×4` PBR atlas tile 12 UV sampling) vs `mat_id == 7` checks, 54B BMP header validation, sRGB-EOTF HUD legibility (`lum < 55` & `> 165` & contrast `>= 80`), all 19 mandatory `256×144` reference PPM checks (`--skip-gpu` exits `77`) | `118` | `206` |
| **Gates 1–7 Headless Subtotal** | **Zero-GPU CPU Verification Suite (Windows MSVC, Linux GCC 14, Linux Clang 18)** | **`2,775`** | **`243,153`** |
| **Full 8-Gate Total** | **Complete CPU + Vulkan 1.3 Suite (`+10` Gate 5 / `+17` Gate 6 assertions, `+21` sites in PR #69 over PR #68 `243,332/2,872`; recorded in [`docs/VERIFICATION.md`](docs/VERIFICATION.md))** | **`2,893`** | **`243,359`** |

### Measured Benchmarks (`islwe_bench` & `islwe_game --verify-budgets`)

*(Windows MSVC, Linux GCC 14 (`Dev`/`Release`/`Determinism`/`Headless`), and Linux Clang 18 (`libc++`) builds verify bit-for-bit against [`tests/islwe_tests/golden_hashes.json`](tests/islwe_tests/golden_hashes.json) across all 5 canonical seeds (`42, 108, 777, 2026, 99999`): `70/70` keys with `headless_*_hash == game_*_hash`, and `50/50` keys on `headless` (`20 game_*` keys skipped in `--headless-only` mode); see [`docs/VERIFICATION.md`](docs/VERIFICATION.md).)*

<!-- BENCH_TABLE_START -->
Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py).

- **CI Source (`v3.2.0`):** [GitHub Actions run `48724060401`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/48724060401) on commit `6cc2380` (2026-12-11); median of `3` runs per runner.
- **Provisional Local Laptop Source (`v2.3.0`, static-scene offscreen bench + game-loop verify-budgets):** 11th Gen Intel Core i5-1135G7 @ 2.40 GHz (Windows 10 x64, MSVC Determinism (/O2 /fp:strict), GPU `Intel(R) Iris(R) Xe Graphics`), commit `8a9ec7d` (2026-12-07); median of `3` runs, `300` static frames (`islwe_bench --offscreen-render` re-submits one static frame `300` times). All local laptop timings are provisional.

| Metric | Spec Budget (§16.3.1) | CI Gate | Windows MSVC (v3.2.0 CI) | Linux GCC 14 (v3.2.0 CI) | Linux Clang 18 (v3.2.0 CI) | Linux ARM64 (v3.2.0 CI) | Local Laptop (Provisional) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 20 Hz sim tick 1T / NT (`islwe_bench`) | `<= 4.00 ms` | Yes | `32 µs` / `84 µs` | `53 µs` / `138 µs` | `45 µs` / `146 µs` | `40 µs` / `96 µs` | `101 µs` / `137 µs` |
| Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids) | `<= 4.00 ms` | Yes | `203 µs` | `2.94 ms` | `681 µs` | `3.96 ms` | `825 µs` |
| Cold chunk `(0,0,0)` LOD0 Surface Nets | `<= 85.00 ms` (`NDEBUG`) | Yes (`NDEBUG`) | `42.31 ms` (`11,330` verts) | `54.98 ms` (`11,330` verts) | `50.13 ms` (`11,330` verts) | `35.64 ms` (`11,330` verts) | `123.63 ms` (`12,200` verts, `ok=false`) |
| 48 kHz Early Reflections + 8-line FDN block (`islwe_bench`) | `<= 600 µs` | Yes | `11 µs` | `15 µs` | `10 µs` | `14 µs` | `36 µs` |
| Full-world working-set RAM (`--verify-budgets`) | `<= 640 MiB` | Yes | `103.48 MiB` (`108,507,136 B`) | `375.05 MiB` (`393,269,248 B`) | `374.22 MiB` (`392,396,800 B`) | `375.53 MiB` (`393,773,056 B`) | `172.96 MiB` (`181,366,784 B`) |
| Streamer estimated VRAM (`estimated_vram_bytes`, estimate) | `<= 512 MiB` | Yes | `35.40 MiB` (`37,116,036 B`) | `61.58 MiB` (`64,574,960 B`) | `61.61 MiB` (`64,602,296 B`) | `61.58 MiB` (`64,574,576 B`) | `61.12 MiB` (`64,090,560 B`) |
| Vulkan device-local VRAM (`VK_EXT_memory_budget`) | `<= 512 MiB` | No *(telemetry)* | — *(no GPU)* | `1119.24 MiB` (`1,173,610,496 B`) *(host RAM, Lavapipe)* | `1186.03 MiB` (`1,243,639,808 B`) *(host RAM, Lavapipe)* | `1065.21 MiB` (`1,116,958,720 B`) *(host RAM, Lavapipe)* | `69.88 MiB` (`73,277,440 B`) |
| Main-thread synchronous mesh stalls (`--verify-budgets`) | `0` | Yes | `0` | `0` | `0` | `0` | `0` |
| Offscreen `1280×720` static-scene CPU frame time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `327.85 ms` / `331.48 ms` / `349.73 ms` *(Lavapipe SW)* | `325.21 ms` / `326.87 ms` / `334.25 ms` *(Lavapipe SW)* | `515.30 ms` / `515.79 ms` / `516.65 ms` *(Lavapipe SW)* | `28.02 ms` / `35.47 ms` / `57.48 ms` |
| Offscreen `1280×720` static-scene GPU timestamp time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `326.06 ms` / `329.74 ms` / `347.92 ms` *(Lavapipe SW)* | `322.20 ms` / `323.86 ms` / `331.30 ms` *(Lavapipe SW)* | `514.34 ms` / `514.80 ms` / `515.67 ms` *(Lavapipe SW)* | `23.98 ms` / `28.79 ms` / `30.26 ms` |
| Game-loop `--verify-budgets` `High` `1280×720` CPU / GPU `p50` (`p95` CPU) | `<= 16.6 ms` *(60 FPS HW target)* | No | — | — | — | — | `84.02 ms` / `27.20 ms` (`p95` `169.57 ms`) |
| Local Iris Xe static-scene GPU pass breakdown (`main` / `shadow` / `HUD` `p50`) | *(profiling)* | No | — | — | — | — | `16.41 ms` / `7.56 ms` / `0 µs` |
| Local Iris Xe `Low` static-scene (`1280×720`, shadows off, GPU `p50`/`p95`; CPU `p95`) | `<= 16.6 ms` *(60 FPS HW target)* | No | — | — | — | — | `12.06 ms` / `14.70 ms`; CPU `p95` `30.82 ms` |

> **Caveat on CI Software Rasterizer & Provisional Local Measurements:** The four CI columns (`windows-2025`, `ubuntu-24.04`, and `ubuntu-24.04-arm`) are **v3.2.0** GitHub Actions runs on standard free runners, where all hard CPU, cold LOD0 Surface Nets (`<= 85 ms`), audio, RAM, estimated-VRAM, and mesh-stall budgets pass (`ok=true`). Linux CI executes offscreen Vulkan 1.3 rendering on **Mesa Lavapipe** (CPU software rasterizer), so CI frame times and `VK_EXT_memory_budget` (host RAM) do not represent discrete GPU performance. Local Intel Iris Xe figures are **provisional** single-laptop captures (`i5-1135G7`, Windows 10 Pro x64, `v2.3.0` commit `8a9ec7d`, 2026-12-07): `islwe_bench --offscreen-render` re-submits a single pre-built chunk `(0,0,0)` static frame 300 times (`High` static GPU `p50 = 23.98 ms`; `Low` static GPU `p50 = 12.06 ms`, `p95 = 14.70 ms`, CPU `p95 = 30.83 ms`), whereas the live game-loop `--verify-budgets` `High` run measured CPU `p50 = 84.02 ms` (`~12 FPS`, `p95 = 169.57 ms`, GPU `p50 = 27.20 ms`), and `8a9ec7d` local `islwe_bench` runs reported `ok=false` on throttled cold LOD0 meshing (`117.06–148.68 ms` vs `85.00 ms`; `78.5 ms` `ok=true` on `v2.3.2` `c191864`; see `docs/VERIFICATION.md`). The §1.3 / §16.3.1 `60 FPS` `High`-tier target on mid-range discrete desktop GPUs is **not verified**.
<!-- BENCH_TABLE_END -->

---

## Limitations & Scope Boundaries

A transparent summary of current physical-hardware boundaries, deferred checks, and intentional design scope (see also [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md) and [`docs/STATUS.md`](docs/STATUS.md)):

1. **GPU frame-time target & integrated GPUs:** The `60 FPS` (`16.6 ms`) `High`-tier interactive target applies to mid-range discrete desktop GPUs (`1440×900`/`1080p` High) and has not been benchmarked on discrete hardware. On integrated Intel Iris Xe graphics (`Windows 10 x64`, `1280×720`, provisional single-laptop measurements), `islwe_bench --offscreen-render` re-submits one static chunk `(0,0,0)` frame 300 times (`High` static GPU `p50 = 23.98 ms`; `Low` static GPU `p50 = 12.06 ms`, `p95 = 14.70 ms`, CPU `p95 = 30.83 ms`), while the live game-loop `--verify-budgets` `High` run measures CPU `p50 = 84.02 ms` (`~12 FPS`, `p95 = 169.57 ms`, GPU `p50 = 27.20 ms`). `60 FPS` gameplay is not demonstrated on integrated graphics.
2. **Physical Linux workstation hardware:** GitHub Actions CI (`11/11` jobs across `windows-2025`, `ubuntu-24.04`, and `ubuntu-24.04-arm`) verifies Linux GCC 14 (x64 & ARM64) and Clang 18 (x64) builds, 4-target golden hashes, ASan/LSan/UBSan + 7 libFuzzer targets (plus weekly 10-minute `fuzz.yml` runs with `-fsanitize=fuzzer-no-link`), ThreadSanitizer, LLVM source coverage, regression-guard verification, Mesa Lavapipe + Khronos Vulkan Validation Layers, and headless Weston Wayland / `Xvfb` XCB + `ALSA null` launcher smoke checks. Interactive human playtesting on a physical Linux desktop, audible verification on physical Linux speaker hardware, and physical USB gamepad testing remain manual (see [`docs/STATUS.md`](docs/STATUS.md) and [`docs/VERIFICATION.md`](docs/VERIFICATION.md)).
3. **Two-worlds boundary & fluid/gas discretization scope:** Terrain meshing and collision share a plan-driven field, player motion runs through `PhysicsWorld::move_character` over exact integer-mm `eval_collision_sdf_mm` with no floating-point master override, settlement chunks reserve all 8 `grow_settlement_epochs` district plots in `World::A`, and attached play reads live `World::Hcal` gas; however, transient streamer-owned creatures, props, and talus mounds still live outside `World::E` (full `3.0` single-owner migration remains open under `§4.1` and `§11.4` in [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md)). Water surges use coupled `32×32` 2.5D hydrostatic pipe-model `FlashFloodGrid`s plus lumped `HydroGraph` conservation (`1 mL` exact), and resident atmospheric plumes use coupled `16×3×16` 3D `SpatialGasGrid`s plus 3-zone chamber columns rather than full 3D Navier-Stokes volumetric CFD.
4. **Replays use unkeyed BLAKE3 checksums:** `ISLWE-REPLAY-V3` records authoritative simulation commands and intermediate state checkpoints guarded by an unkeyed BLAKE3-256 digest (`session_blake3`), not a public-key or HMAC signature. See [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md).
5. **Speech defaults & Windows SAPI5:** Both `islwe_game` and `islwe_showcase` default to the deterministic built-in `Q16.16` Klatt formant synthesizer (`744`-word ARPAbet lexicon, provenance unconfirmed) on all platforms; optional Windows offline SAPI5 natural speech (`Shift+V` / `--natural-voice`) depends on OS-installed voices and is non-deterministic across machines.
6. **Save-file compatibility & single-player offline scope:** Save Container V3 writes `"IWR3"` / `WLD5` / `PLS4` checkpoints compressed with vendored `zstd 1.5.7` (reads V2 `WLD3`/`WLD4`/`PLS1`–`PLS3` and migrates `v2.x` saves non-destructively via `islwe_worldtool migrate`). Because terrain generation changed between `v2.2.0` -> `v2.3.x` -> `v3.0.0`, `load_world_snapshot()` explicitly refuses legacy `v2.2.0` `WLD2` saves and mismatched or all-zero `generator_bundle_hash` headers with `SchemaMismatch` unless migrated (`MigratedFromV2` pinning the frozen `v2.3.3` bundle). Unsupported future container or schema versions also fail closed with `SchemaMismatch`. Networked multiplayer and external scripting VMs are out of scope.

---

## Repository Structure & Documentation

- **[`docs/VERIFICATION.md`](docs/VERIFICATION.md):** Authoritative log of CI runs, tracked local verification logs (`docs/verification_logs/`), golden-hash checks, delegated owner decisions, and outward-facing approvals.
- **[`docs/CONFORMANCE.md`](docs/CONFORMANCE.md):** Requirement-by-requirement `ISLWE-MONO-SPEC-3.0 (version 3.0.6)` conformance ledger tracking `59` spec sections, `8` gates/panels, `18` scenes (`S01`–`S18`), and `36` `ALG-*-v3` contracts, backed by [`docs/conformance/part-01.md`](docs/conformance/part-01.md)–[`part-16.md`](docs/conformance/part-16.md).
- **[`docs/STATUS.md`](docs/STATUS.md):** 16-part `ISLWE-MONO-SPEC-3.0 (version 3.0.6)` status matrix, active verification snapshot (`243,359` assertions across `2,893` check sites), and manual physical-hardware / CI checklist.
- **[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md):** Acyclic 20-target CMake library DAG (`libs/L0_core`–`libs/L7_*` incl. pure-CPU `islwe_hud_canvas` + Layer 8 `libs/L8_runtime` & `islwe_debug_deck` in `L7_tools_common` + `apps/islwe_*`), enforced by [`cmake/VerifyLayering.cmake`](cmake/VerifyLayering.cmake) (`§2.2`).
- **[`docs/CONTROLS.md`](docs/CONTROLS.md):** First-person game, Pause/Settings/Key-Rebinding menu, accessibility flags, QA Workbench, and 3D Causal World Editor controls.
- **[`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md):** Complete schema and verification algorithm for deterministic replays (`ISLWE-REPLAY-V3` defined in §16.1.5).
- **[`SPECIFICATION.md`](SPECIFICATION.md):** Full 16-part `ISLWE-MONO-SPEC-3.0 (version 3.0.6)` mathematical, physical, cryptographic, and systems specification (`SpecificationClosed`, `§` citations & `§14.4`/`§14.5` blocks verified via `scripts/sync_spec.py`, 5 catalogs checked via `scripts/verify_doc_counts.py`).
- **[`CONTRIBUTING.md`](CONTRIBUTING.md)** | **[`CHANGELOG.md`](CHANGELOG.md)** | **[`SECURITY.md`](SECURITY.md)**

---

## Development Approach

This project was designed and specified (`SPECIFICATION.md`) by the repository author with iterative implementation, review, and auditing assisted by AI coding agents. All current local verification evidence, baseline failures, and remaining conformance gaps are recorded openly in [`docs/VERIFICATION.md`](docs/VERIFICATION.md) and [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md).

---

## License

Released under the [MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
