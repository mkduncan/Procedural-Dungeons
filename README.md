# Procedural Dungeons

Procedural Dungeons is a first-person game in an underground world that goes on in every direction and is made from one number, the seed. You walk, climb, swim, dig, fight, and find your way by lamp and chalk. The program makes everything itself: rock, places, creatures, textures, sounds, music and voices. It ships no asset files. It is written in C++23 and Vulkan 1.3 for Windows and Linux; the engine is called ISLWE in the source.

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![Standard: ISO C++23](https://img.shields.io/badge/C%2B%2B-23-00599C.svg)
![Graphics: Vulkan 1.3](https://img.shields.io/badge/Vulkan-1.3-AC162C.svg)
![Version: 3.7.0](https://img.shields.io/badge/Version-3.7.0-2ea44f.svg)

## What the Game Is Today

Version `3.7.0` can be played, but its world is still simple:

- **One room to a chunk.** The world is a grid of chunks of 32.768 m. Each holds one chamber, 18 to 28 m across and always at the same height in its chunk, with a few side rooms and short tubes. Openings in its walls, floor and roof, drawn by lot, lead to the next ones. There are no long winding caves and no wide views.
- **Nine kinds of room:** natural cavern, flooded grotto, crystal rift, selenite geode, lava tube, vent chamber, dungeon, mine and settlement. The rock decides in part which one it is, and a lot decides the rest. A dungeon or a mine ends with its chunk. A settlement is one chunk, and some have an annex in the next.
- **Few inhabitants.** Five persons turn up again and again, and each always says the same. There are seven kinds of animal. Two of them hunt you.
- **Dark, and lit without bounces.** Light comes only from what you can see shine, and rock stops it. What light does after it has hit a wall is missing, so that a shadow is blacker than it would be. The view ends at 96 m. Water is an opaque surface.

What works well is what you do there: dig anywhere and find it as you left it, bring down a roof or prop it up, read the air from the flame of your lamp, hide from creatures that see, hear and smell you, and stop in the middle of a fight and go on exactly there after loading.

## What It Aims At

[`SPECIFICATION.md`](SPECIFICATION.md) (`ISLWE-MONO-SPEC-3.0`, version 3.0.21) describes the game that this is to become: caves that wind for kilometres as water and rock would make them, caverns seen from end to end, dungeons, mines and cities across many chunks, real darkness and real light, and peoples and animals that live without you. The project targets this specification and does **not** claim to conform to it. Of its 121 units 4 are verified, 111 are open, 3 need hardware and people to judge, and 3 are put off. [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md) lists them one by one and says what is missing.

![First-person view of a settlement: a forge under a roof, stalls of stone, glowing fungi, water, and the head-up display with the radar](docs/images/08_gameplay_hud_settlement.png)

---

## Play It

Get the archive for **Windows x64** or **Linux x64** from the [releases](https://github.com/mkduncan/Procedural-Dungeons/releases). `SHA256SUMS.txt` beside them has their checksums.

- **Windows 10 or 11, x64:** You need a graphics driver with Vulkan 1.2 or 1.3, and nothing else. Unpack the `.zip` and start `play_game.cmd`. If the game cannot start, a message box says why, and `%LOCALAPPDATA%\ProceduralDungeons\startup.log` says more.
- **Linux, x64:** You need glibc 2.39 or newer (Ubuntu 24.04), `libvulkan1` with a driver, `libwayland-client0` or `libxcb1`, and `libasound2`. Unpack the `.tar.gz` and start `./play_game.sh`.

The game begins with a menu: **Continue**, if there is a save, and **New Expedition**, which makes a world of its own each time. The seed of that world stands in the menu, where you can also type one, and later in the pause menu; the same seed makes the same world. The first steps are shown in the game. It saves by itself every 30 seconds and when you quit. Each expedition has saves of its own.

### What You Can Do

- **Keep your lamp burning.** The caves are dark, and the oil in your lamp lasts 50 minutes. Fungi give more, and the game warns you in time. Without it you still have flares (`G`), the sparks of your hammer (`H`), and every fire, lantern or fungus that you can see.
- **Dig and build.** `R` takes rock away anywhere, and it stays away, also in the save. A roof that you undermine comes down in pieces and leaves a heap of rubble. A timber post (`4`) holds it up.
- **Read the air.** In coal, methane gathers under the roof and carbon dioxide on the floor. The methane puts a pale halo round the flame of your safety lamp. Crawl in such a room, and the flame goes out for want of oxygen. `V` says it in words. A flare that you throw up into the methane blows it up.
- **Listen to the rock.** A tap of the hammer (`H`) tells a hollow wall from a solid one. Dungeons hide a vault behind such a wall.
- **Hide or fight.** Creatures see you by the light that falls on you, hear your steps and follow your smell. They find their way over bridges, stairs, slopes and rubble, and go round by another way when you close a gate. A bite throws you, and marks at the edge of the picture show where a blow came from.
- **Work the machines.** Levers, key rings and wheels open the gates of dungeons, and sluices raise and lower water. Mine carts roll, and hoists ride down their shafts and up again.
- **Find the way back.** Chalk marks, flares, a map of the chunks around you, and a beacon that leads back to your last waystone by ways that you have seen.

### Keys

| Key | Action |
| :--- | :--- |
| `Esc` | Lets go of the mouse; once more opens the menu (save, load, settings, keys, quit) |
| `W` `A` `S` `D`, mouse | Walk, wade, swim, climb, and look round. Click into the picture to catch the mouse |
| `Space` / `C` / `Left Ctrl` / `Left Shift` | Jump and climb / crouch / crawl and dive / sprint |
| `E` | Talk, take, pull a lever, turn a wheel, ride a hoist |
| `H` or left click / `R` | Strike or tap with the hammer / dig |
| `L` / `G` / `B` / `T` | Lamp / flare / chalk mark (`Shift+B` picks the sign) / steel piton with a cord |
| `K` / `X` | Set the waystone where you wake up again / show the way back to it |
| `1` `2` `3` `4` | Make a poultice / lamp oil / pitons and flares / a timber post |
| `F5` / `F9` | Save / load |

A gamepad works for walking, looking, jumping, crouching, `E`, the lamp, the hammer and digging. [`docs/CONTROLS.md`](docs/CONTROLS.md) has all keys, the settings, the options of the command line, the workbench and the editor.

### What Is Missing

These are the gaps that you notice first. The complete list is in [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md).

1. **Shape of the world:** one room to a chunk, as said above. No lock stands inside a dungeon, only in the passage to the next chunk. A mine has one level and does not follow its ore into the next chunk. A settlement is a hall of 28 m, in about half of them with up to eight small buildings.
2. **Light:** none that bounces off rock, so that the shadows in a lit hall are black. Nothing beyond 96 m is drawn, not even a fire there.
3. **Water:** it stands in pools. No river flows through the rooms, and no passage lies under water.
4. **Life:** nobody trades, works, sleeps or remembers you. A second model beside the rooms computes three holds with their stocks, caravans, history and wildlife, but only in numbers. You meet it mostly where crafting takes from the stock of one hold.
5. **Sound:** outside mines every room has the same echo. Rivers, wheels and forges have no sound of their own. Voices come from a simple formant synthesizer with a lexicon of 744 words (provenance unconfirmed); on Windows, `Shift+V` takes the voice of the system instead.
6. **Comfort:** there is no map that you can unfold, and no inventory. The menu changes 15 keys; the other keys, the mouse buttons and the gamepad buttons can be changed only in a file. The language setting changes the name of the place and one line; all other text stays English.
7. **Speed on real graphics cards is not measured in CI.** All automatic runs draw on a software renderer. The 60 frames per second that the specification asks of a desktop graphics card are not verified.
8. **Not judged by people yet:** playing on a Linux desktop with real loudspeakers and a USB gamepad, and the panels of testers of §16.4.

---

## Pictures

All nine are 1280×720 and were taken by [`scripts/capture_screenshots.py`](scripts/capture_screenshots.py) from a world of version 3.7.0 (January 2027).

| A dungeon with a warden | A mine with a rock-lurker |
| :---: | :---: |
| ![A dungeon hall with a guard in a red coat, a lever, the lamp, the hammer and the radar](docs/images/01_gameplay_hud_dungeon.png) | ![A mine with a red rock-lurker, glowing fungi and veins of ore](docs/images/09_gameplay_hud_delver_mine.png) |
| **A settlement** | **A waystone and the arrows that lead back to it** |
| ![A settlement with a stone bridge and a wheel](docs/images/07_subterranean_settlement.png) | ![A glowing waystone and a row of arrows](docs/images/02_breadcrumb_return_beacon.png) |
| **The cage of a hoist over its shaft** | **Crystals** |
| ![A hoist cage in a mine](docs/images/03_delver_mine_hoist.png) | ![Glowing crystals in a cavern](docs/images/04_crystal_rift_cavern.png) |
| **The workbench** | **The editor** |
| ![The workbench with its tabs and a map of 7 by 7 chunks](docs/images/05_qa_showcase_workbench.png) | ![The editor, which says why the rock of a cavern is as it is](docs/images/06_causal_world_editor.png) |

---

## Build It

**You need:** CMake 3.24 or newer, Ninja, and Visual Studio 2022 or newer (MSVC 19.38) on Windows, or GCC 14 or Clang 18 on Linux. On Windows the Vulkan SDK gives the shader compiler. `--preset headless` builds the tools without Vulkan, window or sound.

### Windows x64

```powershell
cmake --preset determinism
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

.\launch_game.cmd
.\launch_qa_showcase.cmd
.\launch_editor.cmd
```

### Linux x64 and ARM64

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
```

Without a graphics card, `--gate 8 --skip-gpu` ends with code 77, which CTest counts as skipped. Before a pull request, run `python scripts/prepush.py` and `python scripts/verify_golden_hashes.py --build-dir build/determinism`.

## Programs

All eight say their version, `3.7.0`, with `--version`, explain themselves with `--help`, and take a seed of 64 bits (`42`) or 128 bits (`0x…`).

| Program | What it is for |
| :--- | :--- |
| `islwe_game` | The game. `--smoke`, `--verify-budgets` and `--determinism-check` test it without a player, and with `--walk` it plays itself and counts what a player would notice |
| `islwe_showcase` | Workbench with five tabs: world, 27 canonical objects and 12 materials, sound, voice and text, checks |
| `islwe_editor` | Editor: fly through a world, see why a place is as it is, carve rock and save it |
| `islwe_headless` | The simulation without graphics: `genesis`, `simulate`, `hash-geometry`, `stats`, `region`, `audit`, `record`, `replay` |
| `islwe_worldtool` | Save files: `diff`, `repair`, `compact`, `drop-caches`, `migrate`, `fork`; `census`, which counts what worlds are like; and `seedscan`, `conformance`, `slo` |
| `islwe_mediagen` | Writes the objects as `.obj` and the materials as `.bmp` |
| `islwe_assetc` | Packs and checks `.islwepak` packages. The game checks and mounts them, but uses nothing of them yet |
| `islwe_bench` | Measures the simulation, the meshing, the sound, memory and the picture |

---

## How It Is Made

- **The same world everywhere.** Everything that decides what happens runs on whole numbers and on floating-point arithmetic with fixed rules. 70 hashes over 5 seeds ([`golden_hashes.json`](tests/islwe_tests/golden_hashes.json)) are the same on Windows (MSVC), Linux (GCC and Clang) and ARM64. One thread and many give the same world too.
- **Its own code, and five libraries.** The core (`L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, `L6_audio`) uses no third-party code. Around it stand five pinned libraries, each used from one file only and checked by hash when a build is configured ([`third_party.lock.toml`](third_party/third_party.lock.toml), [notices](third_party/THIRD_PARTY_NOTICES.md)): `zstd 1.5.7` packs saves, `manifold 4.0.0` breaks rock into pieces, `joltphysics 5.7.0` lets them fall, `recastdetour 1.6.0` maps the ground that creatures walk on, and `meshoptimizer 1.3` builds meshes in steps of detail, which the game does not draw yet.
- **Rock as a field.** One function says for each point whether it is rock. Walls, floors and what you dig come from it, and so do the surface that you see and the ground that you stand on. Distances are whole millimetres.
- **Saves that survive a crash.** A save is added to its file and counts only when its last part is written. If the program or the computer stops before that, the file opens with the state before. It opens the worlds of 2.3.1 to 3.6.0: a world from an earlier version keeps its rock, its places and its openings as 3.6.0 showed them. Saves of 2.3 are converted into a new file for that; those of 2.2.0 are refused. A world begun in 3.7.0 does not open in 3.6.0. A save also keeps the creatures, things and heaps that differ from the plan of their room, and the moment of play.
- **Replays.** `--record-replay` writes the commands to the simulated world with checksums, and `--replay-file` runs them again and compares the results ([`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md)). This repeats the simulation, not a played game: the player and the creatures are not in it. The checksum (BLAKE3) has no key, so it finds damage and not forgery.
- **Out of scope:** playing together over a network, and scripts in packages.

### Tests

`ctest` runs the eight gates below and two groups of long walks and games taken out of gates 4 to 6. A *check* is a line of a test that can fail; an *assertion* is one run of it.

| Gate | What it tests | Checks | Assertions |
| :--- | :--- | :---: | :---: |
| `gate_1_crypto_math_config` | Hashes, random numbers, whole-number mathematics, text and settings against known values, and the C interface | `383` | `1,127` |
| `gate_2_spatial_and_predicates` | Places in millimetres, exact geometry, and the directions of the camera | `84` | `722` |
| `gate_3_sdf_surfacenets_portal_lattice` | Rock and its surface, seams, loading while you walk, digging, falling roofs, fights, and saving a running game | `653` | `124,638` |
| `gate_4_geology_hydro_gas_structure_dungeons` | Rocks, ores and caves, water, air and roofs, dungeons, mines, settlements, gates, and the ways of creatures | `1,256` | `117,700` |
| `gate_5_ecology_economy_epistemic_realization` | The simulated world with 1 to 8 threads, species, goods and recipes, the senses of creatures, and replays | `471` | `2,010` |
| `gate_6_persistence_crash_recovery_sandbox` | Saves: format, damage, breaking off at every step, converting, packages | `713` | `1,993` |
| `gate_7_media_audio_klatt_bidi` | Objects, materials, sound, music, voice, text, input, settings and autosave | `665` | `1,970` |
| `gate_8_vulkan_shadowed_ggx_screenshots` | The picture, against 23 reference pictures and with the Vulkan validation layers | `247` | `2,375` |
| **Gates 1 to 7** | Without a graphics card | **`4,225`** | **`250,160`** |
| **All** | | **`4,472`** | **`252,535`** |

CI runs on the free GitHub runners for Windows, Linux x64 and Linux ARM64. A full run has 15 jobs. Besides the gates they run ten fuzz targets, the address, leak, undefined-behaviour and thread sanitizers, static analysis and coverage, compare the hashes of all four builds, go through every gate of 200 worlds from both sides, and start and play the packaged game in a window. [`docs/VERIFICATION.md`](docs/VERIFICATION.md) lists the runs.

### Measurements

**What a player meets** is measured for each release: the game plays itself for an hour in each of three worlds, and a census counts what 200 worlds are like. The figures, and eight pictures from the same places, are in [`docs/walk/`](docs/walk/README.md).

**How fast it is:**

<!-- BENCH_TABLE_START -->
Generated from [`docs/benchmarks/ci_benchmarks.json`](docs/benchmarks/ci_benchmarks.json) via [`scripts/generate_bench_table.py`](scripts/generate_bench_table.py).

- **CI Source (commit `c69f530`):** [GitHub Actions run `53187455687`](https://github.com/mkduncan/Procedural-Dungeons/actions/runs/53187455687) on commit `c69f530`, version `3.7.0` (2027-01-01); median of `3` runs per runner. This is the last full run before the release; the timings of a release are in its notes.

| Metric | Spec Budget (§16.3.1) | CI Gate | Windows MSVC (`c69f530` CI) | Linux GCC 14 (`c69f530` CI) | Linux Clang 18 (`c69f530` CI) | Linux ARM64 (`c69f530` CI) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| 20 Hz sim tick 1T / NT (`islwe_bench`) | `<= 4.00 ms` | Yes (all 4) | `114 µs` / `113 µs` | `76 µs` / `76 µs` | `84 µs` / `82 µs` | `76 µs` / `76 µs` |
| Full-world 20 Hz tick (`--verify-budgets`, 4T + `R4` grids) | `<= 4.00 ms` | Yes (all 4) | `380 µs` | `294 µs` | `316 µs` | `206 µs` |
| Cold chunk `(0,0,0)` LOD0 Surface Nets | `<= 85.00 ms` (`NDEBUG`) | Yes (all 4, `NDEBUG`) | `60.94 ms` (`11,379` verts) | `47.99 ms` (`11,379` verts) | `50.72 ms` (`11,379` verts) | `44.76 ms` (`11,379` verts) |
| 48 kHz Early Reflections + 8-line FDN block (`islwe_bench`) | `<= 600 µs` | Yes (all 4) | `19 µs` | `12 µs` | `10 µs` | `13 µs` |
| Full-world working-set RAM (`--verify-budgets`) | `<= 640 MiB` | Yes (all 4) | `90.12 MiB` (`94,494,720 B`) | `294.41 MiB` (`308,707,328 B`) | `290.98 MiB` (`305,119,232 B`) | `295.91 MiB` (`310,284,288 B`) |
| Streamer estimated VRAM (`estimated_vram_bytes`, estimate) | `<= 512 MiB` | Yes (all 4) | `32.49 MiB` (`34,071,456 B`) | `33.73 MiB` (`35,365,520 B`) | `33.73 MiB` (`35,365,520 B`) | `33.73 MiB` (`35,365,136 B`) |
| Vulkan device-local VRAM (`VK_EXT_memory_budget`) | `<= 512 MiB` | No *(telemetry)* | — *(no GPU)* | `1131.58 MiB` (`1,186,545,664 B`) *(host RAM, Lavapipe)* | `1159.48 MiB` (`1,215,799,296 B`) *(host RAM, Lavapipe)* | `1056.08 MiB` (`1,107,382,272 B`) *(host RAM, Lavapipe)* |
| Main-thread synchronous mesh stalls (`--verify-budgets`) | `0` | Yes (all 4) | `0` | `0` | `0` | `0` |
| Offscreen `1280×720` static-scene CPU frame time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `239.88 ms` / `240.68 ms` / `240.70 ms` *(Lavapipe SW)* | `279.22 ms` / `280.33 ms` / `364.81 ms` *(Lavapipe SW)* | `529.87 ms` / `530.05 ms` / `530.05 ms` *(Lavapipe SW)* |
| Offscreen `1280×720` static-scene GPU timestamp time (`p50` / `p95` / `p99`) | `<= 16.6 ms` *(60 FPS HW target)* | No *(SW in CI)* | — *(no GPU)* | `239.57 ms` / `240.39 ms` / `240.39 ms` *(Lavapipe SW)* | `278.74 ms` / `279.86 ms` / `364.29 ms` *(Lavapipe SW)* | `529.58 ms` / `529.74 ms` / `529.77 ms` *(Lavapipe SW)* |

> **Caveat on CI Software Rasterizer & Budget Enforcement:** The four CI columns (`windows-2025`, `ubuntu-24.04`, and `ubuntu-24.04-arm`) are **commit `c69f530`** GitHub Actions runs on standard free runners, where all hard CPU, cold LOD0 Surface Nets (`<= 85 ms`), audio, RAM, estimated-VRAM, and mesh-stall budgets pass (`ok=true`). Linux CI executes offscreen Vulkan 1.3 rendering on **Mesa Lavapipe** (CPU software rasterizer), so CI frame times and `VK_EXT_memory_budget` (host RAM) do not represent discrete GPU performance. **CI budget enforcement:** all four determinism jobs (`Windows x64`, `Linux GCC 14`, `Linux Clang 18`, and `Linux ARM64`) enforce both `--verify-budgets` (including the separate `A0` `Low` check on `Linux GCC 14`) and `islwe_bench` with `set -o pipefail`, explicit boolean `ok == true` validation via `scripts/check_budget_json.py`, and `scripts/generate_bench_table.py --compare-current --tolerance 3.0` (both checkers run `--self-test` against failing inputs in CI). `Linux ARM64 (GCC 14 Determinism)` is not a required branch-protection check on `main`. Local laptop measurements are excluded from this table; CI runs are the evidence of record (Phase 10 A0 GPU timing is covered separately). The §1.3 / §16.3.1 `60 FPS` `High`-tier target on mid-range discrete desktop GPUs is **not verified**.
<!-- BENCH_TABLE_END -->

---

## Documents

- [`SPECIFICATION.md`](SPECIFICATION.md): what the game is to become, and by which rules.
- [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md): how much of it is there, requirement by requirement.
- [`docs/STATUS.md`](docs/STATUS.md): the same on one page.
- [`docs/walk/`](docs/walk/README.md): what a player meets in each release, measured.
- [`docs/VERIFICATION.md`](docs/VERIFICATION.md): every CI run, and the decisions.
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md): the libraries and how they depend on each other.
- [`docs/CONTROLS.md`](docs/CONTROLS.md), [`docs/REPLAY_FORMAT.md`](docs/REPLAY_FORMAT.md), [`CONTRIBUTING.md`](CONTRIBUTING.md), [`CHANGELOG.md`](CHANGELOG.md), [`SECURITY.md`](SECURITY.md).

## Development Approach

The repository's author designed and specified this project (`SPECIFICATION.md`). AI coding agents assist with implementation, review and audits. The evidence, the failures and the open gaps stand in [`docs/VERIFICATION.md`](docs/VERIFICATION.md) and [`docs/CONFORMANCE.md`](docs/CONFORMANCE.md).

## License

[MIT License](LICENSE). Copyright (c) 2026 Mike Duncan.
