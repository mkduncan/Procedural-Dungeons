# Controls & Workbench Reference

> **Platform Note:** Interactive windowed execution (`islwe_game --play`, `islwe_showcase`, `islwe_editor --ui`) is supported on **Windows x64** (`launch_game.cmd`, `launch_qa_showcase.cmd`, `launch_editor.cmd`).

## 1. Shipping First-Person Game (`islwe_game --play` / `launch_game.cmd`)

### Movement & 6-Mode Traversal
| Input | Action |
| :--- | :--- |
| `W` / `A` / `S` / `D` | Move horizontally (`Walk`, `Wade`, `Swim`, `Crawl`) or climb along ladder/rope holds |
| `Mouse` (or `Arrow Keys` / `RMB + Drag`) | First-person look (`Yaw` / `Pitch`) |
| `Space` | Jump (when grounded), ascend ladder/rope (`Climb`), or swim upward (`Swim` / `Dive`) |
| `Left Shift` | Sprint (increases exertion and O2 consumption) |
| `C` or `Left Ctrl` | Crouch / squeeze through low crawlways (`0.75 m` clearance; also avoids triggering `35 mm` stone pressure plates) or swim downward |
| `F` | Toggle developer Free-Fly inspection camera |

### Subterranean Equipment, Interaction & Navigation
| Input | Action |
| :--- | :--- |
| `E` | Contextual interact: talk with NPCs, operate sluice floodgates, ride counterweight mine hoist cages, inspect lore tablets, collect ore/fungi/crystals |
| `L` | Toggle Davy safety-lamp flame on/off (prevents `CH4` firedamp ignition above `5.0%` LEL while sacrificing illumination) |
| `R` or `Left Click` | Strike rock face with geologist hammer (excavates persistent `Dcal` SDF spheres, triggers Hoek-Brown over-mining check, harvests mineral veins) |
| `H` | Acoustic hammer tap & echolocation probe (estimates chamber distance and roof stability via return-echo timing) |
| `G` | Throw ignited magnesium flare / wedge iron piton into nearby pressure-plate mechanisms |
| `V` | Place forged iron climbing piton into rock wall (creates persistent climbable hold) |
| `K` | Drop / relocate **Checkpoint Breadcrumb Waystone** (sets active respawn anchor on death) |
| `X` | Toggle **Return Path Beacon** (projects glowing cyan-gold 3D floor chevrons back to your Breadcrumb strictly through explored/observed space) |

### Field Crafting, Radar & Persistence
| Input | Action |
| :--- | :--- |
| `1` | Craft & apply **Bioluminescent Poultice** (`+35 HP` health restoration) |
| `2` | Refine **Shale Lamp Oil** (replenishes safety-lamp fuel reserve) |
| `3` | Forge **Iron Pitons & Flares** from gathered ore |
| `[` / `]` | Inspect upper (`+dCY`) or lower (`-dCY`) vertical Z-level slice on the top-right subterranean radar |
| `Tab` | Cycle subterranean radar zoom radius (`5×5` vs. `7×7` chunks) |
| `F5` | Transactional Quick-Save (`quicksave.islwe` with dual-superblock CRC32C/BLAKE3 commit) |
| `F9` | Quick-Load latest committed snapshot from `quicksave.islwe` |
| `Esc` | Cleanly shut down audio, renderer, and exit |

---

## 2. Visual & Audio QA Workbench (`islwe_showcase` / `launch_qa_showcase.cmd`)

Provides a `1440×900` interactive Vulkan 1.3 viewport with five diagnostic tabs:

1. **`WORLD 3D`:** Live infinite $\mathbb{Z}^3$ cavern streaming, 7×7 click-to-teleport multi-slice radar, shade-mode selector (`Lit GGX PBR`, `Normals`, `Albedo`, `Depth`, `LOD Tiers`), `CH4` halo / silt turbidity / piezoelectric flash sliders, Breadcrumb (`K`) & Return Beacon (`X`) controls, and `+1,073 km` macro-province jump.
2. **`ASSETS & PBR`:** Interactive turntable for all **24 procedural 3D skeletal/rigid subjects** and **12 coupled PBR material classes** with live English, `en-XA` pseudo-locale, and shaped Right-to-Left Arabic (`ar`) HUD verification.
3. **`AUDIO & VOICE`:** Live 48 kHz 5-bus mixer telemetry, physical modal/waveguide SFX triggers, cultural DP music generator (`Delver`, `Deepfolk`, `Ironbound`), and natural 48 kHz + Klatt formant speech synthesis through Sabine 8-line Hadamard FDN cavern reverb.
4. **`GEOLOGY & HYDRO`:** Real-time lithology, depth regime, speleogenetic process, hydrothermal ore grade, chamber gas (`O2`/`CH4`/pH), and Hoek-Brown safety factor readout.
5. **`PERSISTENCE`:** Live `.islwe` V2 container checkpoint save, corruption injection, reverse-scan recovery, and compaction verification.

---

## 3. 3D Causal World Editor (`islwe_editor --ui` / `launch_editor.cmd`)

- **Viewport Navigation:** Hold `Right Mouse Button` + move mouse to look; `W`/`A`/`S`/`D` to fly horizontally; `E`/`Q` to ascend/descend.
- **Four Epistemic & Provenance Panels:**
  1. **Why Exists:** Causal lithology, crustal regime, speleogenesis process, and ore genesis model for the active chunk.
  2. **Provenance ($\Theta$):** Objective multi-century historical event ledger and artifact custody chain.
  3. **NPC $\mathcal{K}$ vs. $\Theta$:** Side-by-side comparison of subjective NPC beliefs (highlighting stale/distorted rumors) against objective world truth.
  4. **Simulated:** Live chamber gas concentrations, acid mine drainage pH, Hoek-Brown roof safety factor, faction holds, and ecological regions.
- **Reversible SDF Sculpting:** Click **`Carve Dcal`**, **`Undo`**, and **`Redo`** to sculpt persistent 3D rock geometry in real time.
