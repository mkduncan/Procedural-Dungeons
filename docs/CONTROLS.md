# Controls & Workbench Reference

> **Platform Support:** Interactive windowed execution (`islwe_game` [playable by default; `--smoke` runs the JSON smoke probe], `islwe_showcase`, `islwe_editor --ui`) runs on **Windows x64** (`launch_game.cmd`, `launch_qa_showcase.cmd`, `launch_editor.cmd` — Win32 Per-Monitor V2 DPI + HID raw mouse + XInput + WASAPI) and **Linux x64** (`./launch_game.sh`, `./launch_qa_showcase.sh`, `./launch_editor.sh` — native **`xdg-shell` Wayland** with `pointer-constraints-unstable-v1`/`relative-pointer-unstable-v1` + **XCB** fallback selectable via `ISLWE_PLATFORM_BACKEND=wayland|xcb` + modern `evdev` `/dev/input/event*` and legacy `/dev/input/js0` gamepad + ALSA `48 kHz` with `ISLWE_ALSA_DEVICE` override).

## 1. Shipping First-Person Game (`islwe_game`, `--play` optional, `--smoke` for JSON probe)

### Main Menu
- The game begins with a menu, before it makes a world: **Continue** (the expedition played last, if there is a save), **New Expedition**, **Expeditions** (the ten played last), **Settings**, **Controls & Key Rebinding** and **Leave**. With a save, `Enter` is enough to go on; if the newest save is damaged, the game takes the one before it and says so.
- **New Expedition** shows a seed of twelve digits from the random numbers of the system. **Begin** makes the world. Type digits for a seed of your own (`Backspace` takes the last one away), or take **Another Random Seed**. The same seed makes the same world. In play, the pause menu shows it, and `--seed` takes it on the command line.
- Arrow keys and `Enter`, the mouse, or the left stick and the south button (`A`) of a gamepad. `Esc` goes back, and on the first page to **Leave**.
- A start with `--seed`, `--world`, `--continue`, `--frames`, `--screenshot`, `--record-replay` or `--walk` plays at once, without the menu.
- Every expedition keeps its own saves, and a new one never overwrites an older one. To remove an expedition, delete its folder (`expedition_0001`, …) from the saves folder: `%LOCALAPPDATA%\ProceduralDungeons\saves` on Windows, `${XDG_DATA_HOME:-~/.local/share}/procedural-dungeons/saves` on Linux.

### Pause, Settings & In-Game Key Rebinding
- **Click** inside the game viewport (or press **`M`**) to capture the mouse for first-person look.
- Press **`Esc`** while the mouse is captured to release the cursor. Press **`Esc`** again while uncaptured to open/close the **Pause & Settings Menu**:
  - **Resume / Continue Latest Save / Quick-Save / Quick-Load / Quit**, and the seed of this world below them.
  - **Brightness** (`-2` to `+2` stops; also in the main menu) multiplies what your eyes are used to. Turn it until you can just see the left one of the three grey marks. It lights nothing that has no light
  - **Quality Tier** (`Low` / `Medium` / `High` / `Ultra`) — changes how fine the shadows are, how often the shadow of a light follows what moves, the size of the textures and the dust in the air, and nothing in the world itself. Beside it stand **Resolution Scale**, **Graphics Device**, **VSync** and **Display Mode**
  - **Field of View** (`60°–100°`; `settings.json` takes `55°–105°`), **four volumes** (master, music, effects, voice), **Mouse Sensitivity**, **Invert Look Y**, **UI Scale** (`1.00x`, `1.25x`, `1.50x`; `F2` also gives `1.75x`), **Frame Time Display** and **First Steps Guide**
  - **Controls & Key Rebinding** changes 15 keys: the four of walking, jump, crouch, interact, hammer, dig, lamp, flare, chalk, waystone, beacon and the frame time display. All other keys, the mouse buttons and the gamepad buttons can be changed only in the file `settings.json` (`%LOCALAPPDATA%\ProceduralDungeons` on Windows, `${XDG_DATA_HOME:-~/.local/share}/procedural-dungeons` on Linux) or with `--bindings`.

### Movement, Gamepad & 6-Mode Traversal
| Default Input | Action |
| :--- | :--- |
| `W` / `A` / `S` / `D` or `Left Stick` | Move horizontally (`Walk`, `Wade`, `Swim`, `Crawl`) or climb along ladder/rope holds |
| `Mouse` (click viewport or `M` toggles capture; `Esc` releases; hold `RMB` looks uncaptured) or `Right Stick` / `Arrow Keys` | First-person look (`Yaw` / `Pitch`, sensitivity & Y-inversion configurable in Pause Menu or `--bindings`) |
| `Space` (Gamepad `A` / South) | Jump (when grounded), ascend ladder/rope (`Climb`), swim upward, or respawn when fallen |
| `Left Shift` | Sprint (increases exertion and O2 consumption; supports `--toggle-sprint` / `F4`) |
| `C` (Gamepad `B` / East) / `Left Ctrl` | Crouch (`1.20 m`) / Crawl (`0.68 m`) or dive underwater. Who crouches or crawls does not set off a pressure plate |
| `F` | Toggle developer Free-Fly inspection camera (`E` / `Q` ascend / descend) |

### Subterranean Equipment, Interaction & Navigation
| Default Input | Action |
| :--- | :--- |
| `E` or `Middle Click` (Gamepad `X` / West) | Contextual interact: talk with NPCs, operate sluice capstans & portcullis levers, ride counterweight mine hoist cages, wedge traps, harvest fungi/ore/maps |
| `L` (Gamepad `Y` / North or `LT`) | Light or put out the safety lamp. Its oil lasts `50` minutes: from `15` minutes on the flame is smaller, from `3` minutes on small. Key `2` makes oil from what fungi give. Its badge says what the flame shows: `LAMP:OK[*]`, `LAMP:HALO[^]` and `LAMP:HISS[!!]` (methane), `LAMP:LEL[!!]` (explosive air), `LAMP:LOW-O2[v]`, `LAMP:OUT[X]` |
| `H` or `Left Click` (Gamepad `RB` or `RT`) | Survey-hammer melee strike & `< 1.8 m` hollow-wall acoustic echolocation tap (while captured; first uncaptured Left Click captures the mouse) |
| `R` (Gamepad `LB`) | Excavate persistent `Dcal` rock spheres, breach concealed `0.85 m` `SecretHollowVault` walls, harvest sulfide ore veins, and test Hoek-Brown roof stability (`Right Click` defaults to hold-to-look) |
| `G` | Throw a burning flare, which lights the place and dazzles rock lurkers, or a stone when there are no flares left |
| `B` (`Shift+B` cycles 7 symbols) / `T` / `Y` | Mark rock face with glowing mineral chalk blaze / Drive a steel piton into the rock and pay out cord, `100 m` in all, drawn as a row of beads; beside a piton you can climb / Read the survey transit |
| `P` | Says in one line how many rooms your newest parchment map covers, and its note. The map itself is not drawn |
| `K` / `X` | Place **Checkpoint Breadcrumb Waystone** (respawn anchor) / Toggle **Explored-Only Return Path Beacon** |
| `V` (`Shift+V`) | Says what is in the air at your head, how much of it and what it does, and names firedamp that gathers under the roof above you. The words stand on the screen too. `Shift+V` or `--natural-voice` changes to a voice of Windows and back |

### Field Crafting, Accessibility, Diagnostics & CLI Flags
| Input / CLI Flag | Action |
| :--- | :--- |
| `1` / `2` / `3` / `4` | Make things from the stock of the hold, which what you pick up goes into: **poultice** (`1`, `+35 HP`, from a ration, sulfur salt and a crystal shard), **lamp oil** (`2`, `+55%`, from two rations), **pitons and flares** (`3`, four pitons from a steel ingot, two flares from ore), **timber post** (`4`, costs a piton or timber; a roof with a post holds `0.60` more) |
| `[` / `]` and `Tab` | Shift subterranean radar Z-slice (`dY = -2..+2`) / Toggle `5×5` vs. `7×7` radar zoom (with non-color-solely geometric icons: `+` shaft up, `-` shaft down, square Settlement keep, `!` gas) |
| `F7` | Show or hide the frame time display: last frame, median, 99th percentile and maximum of the last 600 frames, and frames per second. The choice is saved; Settings has it as **Frame Time Display**, and Controls & Key Rebinding can give it another key |
| `F2` / `F3` / `F4` / `F6` | Cycle HUD UI scale (`1.00x`, `1.25x`, `1.50x`, `1.75x`) / Cycle the language (`en` / `ar` / `en-XA`), which changes the name of the place and one line; all other text stays English / Toggle Hold-vs-Toggle stance, sprint & climb / Cycle diagnostic shade mode (`0=Lit GGX`, `1=Normals`, `2=Albedo`, `3=Depth`, `4=LOD Tiers`) |
| `F5` / `F9` / `Esc` | Transactional Quick-Save (`WLD5` + `PLS4` dual-superblock commit in per-user save dir) / Quick-Load / Release mouse capture (or Pause & Settings Menu when uncaptured); interactive play also writes rotating atomic background autosaves (`autosave_0..2.islwe`) every 30 s. All of them go to the folder of the current expedition, and `F9` loads that expedition's quick-save |
| `--continue` / `--autosave-interval-s <0\|5..600>` | Immediately resume the expedition played last from its newest valid save (skipping any corrupt newest save with a message) / Override background autosave interval in seconds (default `30`, `0` disables) |
| `--world <file.islwe> [--new]` | Play the world in this file (`--new` creates it). `F5`, `F9` and quitting use the file, so the same command goes on where you stopped. Only the autosaves, from 30 s of play on, go to an expedition folder; it then gets the save on quitting too, so that **Continue** can go on from there as well |
| `--seed <0xhex128\|u64>` | Full 128-bit hex seed (`0x`-prefixed or containing `a-f`, e.g. `0x0000000000000000000000000000002a`) or 64-bit decimal seed (`42`) across all 8 tools (ambiguous unprefixed 32-digit decimal strings are rejected) |
| `--tier\|--quality <low\|medium\|high\|ultra>` | Set presentation quality tier (`identity_hash` and `gameplay_hash` unchanged; invalid tier exits `2`; defaults to `low` on integrated GPUs, CPU devices, and software rasterizers) |
| *Options for one start* | `--tier`, `--quality`, `--hardware-tier`, `--rules-toml`, `--bindings`, `--toggle-*`, `--ui-scale`, `--locale` and `--flicker-cap` apply to one start. `settings.json` keeps your own values, until you change the setting in the game |
| `--mods-dir <path>` | Check and mount `.islwepak` packages. The game uses nothing of what is in them yet |
| `--bindings <file.json>` | Load custom JSON keyboard, mouse-button, and gamepad remapping, sensitivity, deadzone, and hold/toggle preferences |
| `--ui-scale <1.0..1.75>` / `--locale <en\|ar\|en-XA>` / `--flicker-cap <0..8>` | Set UI scale, language (see `F3`), and how much light may flicker (`<= 8%`) |
| `--record-replay <out.replay.json>` / `--replay-file <in.replay.json>` | Record a BLAKE3-checksummed `ISLWE-REPLAY-V4` command-and-checkpoint session (see [`REPLAY_FORMAT.md`](REPLAY_FORMAT.md)) or verify bit-identical playback (supports `--no-gpu`) |
| `--slice [--seed <s128>] [--chunk X Z \| --chunk3 X Y Z]` / `--inspect-presentation` | Emit canonical JSON `16×16` volumetric SDF cross-section or presentation/quality-tier diagnostic report |
| `--walk <seconds> [--walk-paced <seconds>] [--walk-out <dir>]` | The game plays itself with the keys and the mouse, for so many seconds of its time, and writes to the folder what a player would have noticed. The first part runs at the pace of the clock. [`docs/walk/`](walk/README.md) says what is counted, and has the other options of it |
| `--lamp-off` | Begin with the lamp off |
| `--determinism-check [--seed <s128>] [--threads <n>]` / `--verify-budgets [--runs <n>] [--frames <n>] [--threads <n>] [--offscreen-render]` | Verify `1T == NT` parallel `step_world_tick` & chunk-meshing bit-identity, or enforce the limits of §16.3.1 for the simulation, memory, estimated video memory, sound (`audio_underflows == 0`) and stalls of the main thread (`0`) |

---

## 2. Visual & Audio QA Workbench (`islwe_showcase`)

Opens a resizable `1440×900` interactive Vulkan 1.3 + 48 kHz Audio workbench (`Tab` / `F1` toggles UI; `--smoke` verifies stepped vertical shaft traversal and eviction; `LMB` clicks on the 3D viewport swing the Survey Hammer directly on the `Universe` tab or with UI hidden without needing mouse capture) with five diagnostic tabs:

1. **`Universe`:** Live infinite $\mathbb{Z}^3$ cavern streaming, 7×7 click-to-teleport multi-slice radar (`dCY = -2..+2`), `--chunk` / `--chunk3` jumps, `Macro ±1024 km`, Depth Regime & Piezometric Water-Table readouts, live `make_hydro_chamber` + `evaluate_safety_lamp` gas/silt simulator, lighting rigs, and shading modes (`Lit GGX PBR`, `Normals`, `Albedo`, `Depth`, `LOD Tiers`).
2. **`Assets`:** Orbiting 3-point GGX studio turntable for all **27 canonical procedural 3D recipes** and **12 coupled PBR material classes** (`uAlbedoAo` + `uNormalRoughMetal`), plus one-click `.OBJ` export.
3. **`Audio`:** Live L/R stereo oscilloscope (`512` samples), 9 physical SFX + Hollow-Wall Drumminess & Shaft Echolocation tester (`Wall Thick` / `Echo Dist`), 7 NHPP ambience families, 3-culture DP music composer, and live Sabine 8-line Hadamard FDN controls.
4. **`TTS/UX`:** Pure-`Q16.16` Klatt unity-DC speech studio (cyclable lines; optional Windows SAPI5 toggle), live `en`/`ar`/`en-XA` shaped Bidi proof, and live `Low`/`Medium`/`High`/`Ultra` quality-tier invariance proof.
5. **`QA`:** Vulkan/WASAPI/ALSA telemetry + live V2 `.islwe` (`128B` superblock) create/save/compact/reload PASS/FAIL verifier.

---

## 3. 3D Causal World Editor (`islwe_editor --ui [--world <in.islwe>] [--save-out <out.islwe>]`)

- **Viewport Navigation:** Hold `Right Mouse Button` + move mouse to look; `W`/`A`/`S`/`D` to fly horizontally; `E`/`Q` to ascend/descend (supports live window resize).
- **Four Epistemic & Provenance Panels (bound to the camera's active chunk):**
  1. **Why Exists:** Causal lithology, crustal regime, speleogenesis process, `dungeon_plan`/`mine_plan`/`settlement_district_role`, and `SdfGraph` nodes for the active chunk.
  2. **Provenance ($\Theta$):** Objective multi-century historical event ledger and single-custodian artifact chain.
  3. **NPC $\mathcal{K}$ vs. $\Theta$:** Side-by-side comparison of real $\Theta$ truth against subjective `author_npc_parchment_map` beliefs.
  4. **Simulated:** Live chamber gas concentrations, acid mine drainage pH, Hoek-Brown roof safety factor, faction holds, and ecological regions.
- **Persistent `.islwe` Sculpting:** Click **`Carve Dcal`**, **`Undo`**, **`Redo`**, and **`Save World`** (or pass `--world <in.islwe>` / `--save-out <out.islwe>`) to persist sculpted 3D rock edits across sessions.
