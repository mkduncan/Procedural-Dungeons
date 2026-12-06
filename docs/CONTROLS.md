# Controls & Workbench Reference

> **Platform Support:** Interactive windowed execution (`islwe_game --play`, `islwe_showcase`, `islwe_editor --ui`) runs on **Windows x64** (`launch_game.cmd`, `launch_qa_showcase.cmd`, `launch_editor.cmd` — Win32 + HID raw mouse + XInput + WASAPI) and **Linux x64** (`./launch_game.sh`, `./launch_qa_showcase.sh`, `./launch_editor.sh` — native **`xdg-shell` Wayland** + **XCB** fallback selectable via `ISLWE_PLATFORM_BACKEND=wayland|xcb` + modern `evdev` `/dev/input/event*` and legacy `/dev/input/js0` gamepad + ALSA `48 kHz` with `ISLWE_ALSA_DEVICE` override; all three `.sh` launchers are verified live under headless **Weston** and **`Xvfb`** + Mesa Lavapipe + ALSA `null` in CI, while physical Linux speaker/desktop/gamepad hardware auditioning remains outside CI).

## 1. Shipping First-Person Game (`islwe_game --play`)

### Movement, Gamepad & 6-Mode Traversal
| Default Input | Action |
| :--- | :--- |
| `W` / `A` / `S` / `D` or `Left Stick` | Move horizontally (`Walk`, `Wade`, `Swim`, `Crawl`) or climb along ladder/rope holds |
| `Mouse` (`M` toggles capture) or `Right Stick` / `Arrow Keys` | First-person look (`Yaw` / `Pitch`, sensitivity & Y-inversion configurable via `--bindings`) |
| `Space` (Gamepad `A`) | Jump (when grounded), ascend ladder/rope (`Climb`), swim upward, or respawn when fallen |
| `Left Shift` | Sprint (increases exertion and O2 consumption; supports `--toggle-sprint` / `F4`) |
| `C` (Gamepad `B`) / `Left Ctrl` | Crouch (`1.20 m`) / Crawl (`0.68 m` clearance; safely crosses `35 mm` pressure plates) or dive underwater |
| `F` | Toggle developer Free-Fly inspection camera (`E` / `Q` ascend / descend) |

### Subterranean Equipment, Interaction & Navigation
| Default Input | Action |
| :--- | :--- |
| `E` (Gamepad `X`) | Contextual interact: talk with NPCs, operate sluice capstans & portcullis levers, ride counterweight mine hoist cages, wedge traps, harvest fungi/ore/maps |
| `L` (Gamepad `Y`) | Toggle Davy safety-lamp flame on/off (prevents `CH4` firedamp ignition; non-color-solely HUD badge shows `LAMP:OK[*]`, `LAMP:HALO[^]`, `LAMP:LOW-O2[v]`, `LAMP:LEL[!!]`, `LAMP:OUT[X]`) |
| `H` or `Left Click` (Gamepad `RB`) | Survey-hammer melee strike & `< 1.8 m` hollow-wall acoustic echolocation tap |
| `R` (Gamepad `LB`) | Excavate persistent `Dcal` rock spheres, breach concealed `SecretHollowVault` walls, harvest sulfide ore veins, and test Hoek-Brown roof stability |
| `G` | Throw ignited magnesium flare (illuminates shafts & dazzles photophobic lurkers; ignites `5%–15% CH4` pockets!) or acoustic echo stone |
| `B` / `T` / `Y` | Mark rock face with glowing mineral chalk blaze / Anchor forged steel piton & guideline cord / Inspect gyroscopic survey transit |
| `K` / `X` | Place **Checkpoint Breadcrumb Waystone** (respawn anchor) / Toggle **Explored-Only Return Path Beacon** |
| `V` (`Shift+V`) | Synthesize spoken safety status using built-in deterministic `Q16.16` Klatt speech (`Shift+V` or `--natural-voice` toggles optional offline Windows SAPI5 voice) |

### Field Crafting, Accessibility, Session Replays & Persistence
| Input / CLI Flag | Action |
| :--- | :--- |
| `1` / `2` / `3` / `4` | Field craft & engineering: **Fungal-Sulfur Poultice** (`1`, `+35 HP`), **Fungal-Lipid Lamp Oil** (`2`, `+55%` oil), **Forged Pitons & Flares** (`3`, `+2` each from ore), **Mortised Timber Shoring Post** (`4`, floor-to-ceiling support `+0.60` Hoek-Brown roof `SF`) |
| `[` / `]` and `Tab` | Shift subterranean radar Z-slice (`dY = -2..+2`) / Toggle `5×5` vs. `7×7` radar zoom (with non-color-solely geometric icons: `+` shaft up, `-` shaft down, square Settlement keep, `!` gas) |
| `F2` / `F3` / `F4` | Cycle HUD UI scale (`1.00x` / `1.25x` / `1.50x` / `1.75x`) / Cycle HUD locale (`en` / `ar` / `en-XA`) / Toggle Hold-vs-Toggle stance, sprint & climb |
| `F5` / `F9` | Transactional Quick-Save (`quicksave.islwe` dual-superblock commit) / Quick-Load |
| `--bindings <file.json>` | Load custom JSON keymap, mouse/gamepad sensitivity, deadzone, and hold/toggle preferences |
| `--ui-scale <1.0..1.75>` / `--locale <en\|ar\|en-XA>` / `--flicker-cap <0..8>` | Set initial UI scale, localized RTL/LTR HUD language, and photophobia luminance modulation cap (`<= 8%`) |
| `--record-replay <out.replay.json>` / `--replay-file <in.replay.json>` | Record a BLAKE3-checksummed `ISLWE-REPLAY-V2` command-and-checkpoint session (see [`REPLAY_FORMAT.md`](REPLAY_FORMAT.md)) or verify bit-identical playback (supports `--no-gpu` on GPU-less hosts) |
| `--determinism-check [--seed <u64>] [--threads <n>]` / `--verify-budgets [--runs <n>] [--frames <n>] [--threads <n>] [--offscreen-render]` | Verify `1T == NT` parallel `step_world_tick` & chunk-meshing bit-identity for the requested seed, or enforce median CPU tick (`<= 4 ms`), working-set RAM (`<= 640 MiB`), estimated VRAM (`<= 512 MiB`), `0` main-thread mesh stalls, and optional offscreen GPU/CPU frame percentiles |
| `--natural-voice` / `--threads <n>` | Enable opt-in Windows offline SAPI5 voice on launch (default is deterministic `Q16.16` Klatt on all platforms) / set parallel simulation worker thread count |
| `--cx <x> --cy <y> --cz <z> [--dx <m> --dy <m> --dz <m>] [--yaw-deg <d>] [--pitch-deg <d>] [--width <w> --height <h>] [--capture-time <sec>]` | Start `--play` at chunk `(x, y, z)` with deterministic camera pose, resolution, and animation timestamp (used by `scripts/capture_screenshots.py`) |
| `--hash-geometry [--seed <u64>]` | Deterministically hash generated chunk SDFs and Surface Nets meshes (LOD 0, 1, 2) across `(0,0,0)`, `(1,0,0)`, `(0,-1,0)`, `(0,0,1)` |

---

## 2. Visual & Audio QA Workbench (`islwe_showcase`)

Provides a resizable `1440×900` interactive Vulkan 1.3 viewport with five diagnostic tabs:

1. **`WORLD 3D`:** Live infinite $\mathbb{Z}^3$ cavern streaming, 7×7 click-to-teleport multi-slice radar, shade-mode selector (`Lit GGX PBR`, `Normals`, `Albedo`, `Depth`, `LOD Tiers`), `CH4` halo / silt turbidity / piezoelectric flash sliders, Breadcrumb (`K`) & Return Beacon (`X`) controls, and `+1,073 km` macro-province jump.
2. **`ASSETS & PBR`:** Interactive turntable for all **27 procedural 3D skeletal/rigid subjects** and **12 coupled PBR material classes** with live English, `en-XA` pseudo-locale, and shaped Right-to-Left Arabic (`ar`) HUD verification.
3. **`AUDIO & VOICE`:** Live 48 kHz 5-bus mixer telemetry, physical modal/waveguide SFX triggers, cultural DP music generator (`Delver`, `Deepfolk`, `PluckedChamber`), and deterministic `Q16.16` Klatt formant speech (default; optional offline Windows SAPI5 mode) through Sabine 8-line Hadamard FDN cavern reverb.
4. **`GEOLOGY & HYDRO`:** Real-time lithology, depth regime, speleogenetic process, hydrothermal ore grade, chamber gas (`O2`/`CH4`/pH), and Hoek-Brown safety factor readout.
5. **`PERSISTENCE`:** Live `.islwe` V2 container checkpoint save, corruption injection, reverse-scan recovery, and compaction verification.

---

## 3. 3D Causal World Editor (`islwe_editor --ui`)

- **Viewport Navigation:** Hold `Right Mouse Button` + move mouse to look; `W`/`A`/`S`/`D` to fly horizontally; `E`/`Q` to ascend/descend (supports live window resize).
- **Four Epistemic & Provenance Panels:**
  1. **Why Exists:** Causal lithology, crustal regime, speleogenesis process, and ore genesis model for the active chunk.
  2. **Provenance ($\Theta$):** Objective multi-century historical event ledger and artifact custody chain.
  3. **NPC $\mathcal{K}$ vs. $\Theta$:** Side-by-side comparison of subjective NPC beliefs (highlighting stale/distorted rumors) against objective world truth.
  4. **Simulated:** Live chamber gas concentrations, acid mine drainage pH, Hoek-Brown roof safety factor, faction holds, and ecological regions.
- **Reversible SDF Sculpting:** Click **`Carve Dcal`**, **`Undo`**, and **`Redo`** to sculpt persistent 3D rock geometry in real time.
