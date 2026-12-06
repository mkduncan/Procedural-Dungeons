# Architecture Overview

**Procedural-Dungeons** (*Infinite Subterranean Living-World Engine — ISLWE*) is a deterministic C++23 and Vulkan engine built with no third-party engine or middleware libraries (linking only the C++ standard library, OS system libraries, and Vulkan).

For the full design blueprint, see [`SPECIFICATION.md`](../SPECIFICATION.md). For an honest section-by-section breakdown of implementation status, CI verification coverage, and manual hardware boundaries, see [`STATUS.md`](STATUS.md).

---

## 1. Strict Acyclic Library Graph (19 Static Targets)

The codebase is organized into **17 engine libraries across 8 strict dependency layers (`Layers 0–7`)** plus **2 application-support static libraries (`Layer 8`)** — **19 static library targets in total**.

Every static library at Layer $L$ may depend **only** on targets at strictly lower Layers $< L$. Layers `0` through `5` and `islwe_headless` never include or link Vulkan, OS windowing, or audio-device backends, and `islwe_game` never links `islwe_debug_deck`. These invariants are enforced automatically at CMake configure time by [`cmake/VerifyLayering.cmake`](../cmake/VerifyLayering.cmake).

```mermaid
flowchart TD
    L8D["Layer 8 (App Support): islwe_debug_deck"] --> L7R["Layer 7: islwe_render_vk"]
    L8D --> L6T["Layer 6: islwe_text"]
    L8S["Layer 8 (App Support): islwe_infinite_streamer"] --> L7R
    L8S --> L5S["Layer 5: islwe_simulation"]
    L8S --> L5M["Layer 5: islwe_media"]
    L7R --> L6T
    L7R --> L6P["Layer 6: islwe_platform"]
    L7T["Layer 7: islwe_tools_common"] --> L6S["Layer 6: islwe_release_support"]
    L7T --> L5S
    L7T --> L5M
    L7T --> L4P["Layer 4: islwe_persistence"]
    L6A["Layer 6: islwe_audio"] --> L5M
    L5S --> L4G["Layer 4: islwe_generation"]
    L5S --> L4X["Layer 4: islwe_physics"]
    L5S --> L4N["Layer 4: islwe_navigation"]
    L5M --> L2G["Layer 2: islwe_geometry"]
    L4G --> L3W["Layer 3: islwe_world"]
    L4P --> L3W
    L4X --> L3W
    L4N --> L3W
    L3W --> L2G
    L3W --> L1C["Layer 1: islwe_config"]
    L2G --> L1M["Layer 1: islwe_math"]
    L1M --> L0["Layer 0: islwe_core"]
    L1C --> L0
    L6T --> L0
    L6P --> L0
    L6S --> L0
```

### Engine Libraries (17 Targets, Layers 0–7)

| Layer | Target | Direct `ISLWE::*` Dependencies | Core Responsibilities |
| :---: | :--- | :--- | :--- |
| **0** | `islwe_core` | *(none)* | Checked 64/128-bit integer math (`WideInt128`, `isqrt64`/`isqrt128`), CRC32C, BLAKE3, Philox-4x32-10, 3D integer coordinates, canonical JSON/UTF-8, deterministic `JobSystem`, `ScopedDeterministicFp` |
| **1** | `islwe_math` | `core` | `Q16.16` fixed-point arithmetic, Horner polynomial `sin`/`cos`/`exp`, CORDIC `atan2`, 3D gradient & Worley noise, exact 256-bit geometric predicates |
| **1** | `islwe_config` | `core` | Typed rule catalog, 5 presets (`default`, `hardcore_karst`, `abyssal_expedition`, `peaceful_survey`, `determinism_reference`), JSON `InputBindings` remapping, UI scaling & quality-tier gameplay invariance |
| **2** | `islwe_geometry` | `core`, `math` | Evaluable CSG/SDF DAG (`SdfGraph`), sparse $16^3$ voxel bricks (`128 mm`), 6-face QEF-regularized Surface Nets at 3 LODs with Lipschitz interior acceleration |
| **3** | `islwe_world` | `core`, `math`, `config`, `geometry` | Authoritative typed channels ($\Omega, \Gamma, \mathcal{H}, \mathcal{D}, \Lambda, \Xi, \Theta, \mathcal{K}, \mathcal{E}$), async 3D `StreamDirector`, `R0`–`R4` realization tiers, `.islwepak` path sandboxing |
| **4** | `islwe_generation` | `core`, `math`, `config`, `geometry`, `world` | 12-rock stratigraphy, plutons, dipping faults, 8 piezometric speleogenesis regimes, 6-face $\mathbb{Z}^3$ spanning portal lattice, non-softlock dungeons, Hoek-Brown mines |
| **4** | `islwe_persistence` | `core`, `world` | Transactional V2 `.islwe` container, `LzBlock` / `FramedLzBlock` compression, dual 128-byte superblocks, reverse-scan crash recovery, online compaction |
| **4** | `islwe_physics` | `core`, `math`, `geometry`, `world` | Millimetre-resolved 6-mode character controller (`Stand`/`Crouch`/`Crawl`/`Climb`/`Swim`/`SubmergedDive`), telegraphed combat state machine, hollow-wall acoustic probe, 6-DOF rotational multi-body rigid dynamics (`QuatQ16`, `ang_vel_mrad_s`, `inertia_g_mm2`, `apply_impulse_at_offset_mm`, `quat_to_basis3`) & XPBD rope/cable constraints |
| **4** | `islwe_navigation` | `core`, `math`, `geometry`, `world` | Two-tier 3D navigation: macro $\mathbb{Z}^3$ portal A* and local `512 mm` 3D voxel/ledge/fluid A* |
| **5** | `islwe_simulation` | `core`, `math`, `config`, `geometry`, `world`, `generation`, `physics`, `navigation` | Multi-century genesis, parallel deterministic `step_world_tick` (`1T == NT` via `JobSystem` + `resolve_proposals_deterministic`), coupled multi-chunk `FlashFloodGrid` surge hydrology & drag, 3-zone & `16×3×16` `SpatialGasGrid` buoyancy/advection (`O2`/`CO2`/`CH4`/`CO`/`H2S`/`SmokeSpores`), safety-lamp & firedamp rules, Hoek-Brown rockfall, 12-species ecology, 18-good/12-recipe gram-balanced economy, sensory AI, BLAKE3-checksummed `ISLWE-REPLAY-V2` command-and-checkpoint recorder & verifier |
| **5** | `islwe_media` | `core`, `math`, `geometry` | `27` procedural skeletal/rigid 3D subject recipes, `12` coupled `64×64` PBR material classes, modal/waveguide/granular SFX, DP cultural music, `Q16.16` Klatt formant speech (`744`-word lexicon) |
| **6** | `islwe_audio` | `core`, `math`, `media` | Portal-graph diffraction, Sabine 8-line Hadamard FDN cavern reverb, echolocation, deterministic `Q16.16`-math 48 kHz binaural 5-bus mixer, offline spectral/hash audit (`run_offline_audio_audit`), Windows WASAPI & Linux non-blocking ALSA output (`ISLWE_ALSA_DEVICE` override + silent software fallback), cross-platform Klatt default + opt-in Windows offline SAPI5 speech |
| **6** | `islwe_text` | `core` | Localization catalog (`en`, `en-XA`, `ar`, including all 9 HUD chunk archetype display names), UTF-8 NFC normalization, self-contained Arabic contextual shaper, UAX #9 Bidi, `512×512` R8 glyph atlas |
| **6** | `islwe_platform` | `core` | Cross-platform desktop windowing & input: Win32 + HID raw mouse + XInput on Windows; native `xdg-shell` Wayland (`wayland-client` + build-time `wayland-scanner`) + XCB (X11/XWayland fallback, `ISLWE_PLATFORM_BACKEND=wayland\|xcb`) + `GamepadEventReader` / `LinuxGamepadDecoder` supporting modern Linux `evdev` (`/dev/input/event*`) and legacy `/dev/input/js0`; monotonic microsecond clock |
| **6** | `islwe_release_support` | `core` | Crash signal handler, structured support bundle writer, working-set RSS reporting (Win32 PSAPI & Linux `/proc/self/statm`), manifest integrity audit |
| **7** | `islwe_render_vk` | `core`, `text`, `platform`, `Vulkan` | Direct Vulkan 1.3 renderer split across `renderer_internal.hpp` and `renderer_{init,frame}.cpp` (`vkCmdBeginRendering` dynamic rendering, `vkCmdPipelineBarrier2` synchronization2, `vkQueueSubmit2` with Vulkan 1.2 fallback, GPU timestamp queries, `VK_EXT_memory_budget` VRAM queries), optional Khronos validation layers (`ISLWE_VK_VALIDATION=1`), live swapchain/offscreen resize, Win32 / Wayland (`VK_KHR_wayland_surface`) / XCB (`VK_KHR_xcb_surface`) surfaces, multi-scattering GGX PBR, 6-face `512×512` lantern shadow cubemap, volumetric scatter, shipping 2D HUD, BMP readback |
| **7** | `islwe_tools_common` | `core`, `config`, `world`, `persistence`, `generation`, `simulation`, `media`, `release_support` | CLI parser (`get_i64`/`get_f64`), `.islwepak` builder/verifier, `.islwe` diff/repair/compact/seedscan/conformance/SLO runners |

### Application-Support Static Libraries (2 Targets, Layer 8)

| Layer | Target | Direct `ISLWE::*` Dependencies | Purpose & Isolation Rules |
| :---: | :--- | :--- | :--- |
| **8** | `islwe_debug_deck` | `render_vk`, `text` | Immediate-mode developer/editor UI panels (`ImmediateDeck`). **Forbidden from linking into `islwe_game`** (enforced by `VerifyLayering.cmake`). |
| **8** | `islwe_infinite_streamer` | `core`, `math`, `geometry`, `world`, `generation`, `physics`, `simulation`, `media`, `text`, `render_vk` *(or header-only POD structs in `ISLWE_HEADLESS_ONLY` mode)* | Split across eight focused translation units (`infinite_world_{planning,spawning,sdf,physics,entities,interactions,meshing,scene}.cpp`) plus `loopback_server.cpp`; shared by `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_bench`, and `islwe_tests`. |

---

## 2. Exact Binary Spatial Hierarchy & Floating-Origin Streaming

All authoritative world positions use exact **1 millimetre** integer resolution across a three-tier power-of-two hierarchy (`islwe_core/include/islwe/core/spatial.hpp`):

- **`MacroCoord`** ($2^{30}\text{ mm} = 1,073.741824\text{ km}$ tectonic provinces)
- **`CellCoord`** ($2^{16}\text{ mm} = 65.536\text{ m}$ macro sub-cells; `2×2×2` chunks)
- **`ChunkCoord3D`** ($2^{15}\text{ mm} = 32.768\text{ m}$ streaming 3D chunks in $\mathbb{Z}^3$)
- **`Voxel Brick`** ($2^{11}\text{ mm} = 2.048\text{ m}$ $16^3$ sparse SDF bricks; `1,024 mm` LOD0 Surface Nets cells; `128 mm` fine voxel edits)

Floating-point (`float`) coordinates exist strictly inside a camera-relative origin-rebased window around `origin_chunk`, avoiding precision loss at arbitrary world coordinates.

---

## 3. Causal World Pipeline & Epistemic Separation ($\Theta$ vs. $\mathcal{K}$)

1. **Causal Generation Chain:** Tectonic province & crustal depth $\rightarrow$ 12-unit host lithology, intrusions & fault permeability $\rightarrow$ 3D piezometric water table & 8 speleogenetic cave regimes $\rightarrow$ 6-model ore genesis $\rightarrow$ historical mine excavation & Hoek-Brown roof stability $\rightarrow$ chemosynthetic & detrital ecology $\rightarrow$ factions, hydraulic works, dungeons, and pre-play history.
2. **Epistemic Split:**
   - **$\Theta$ (Objective History):** Immutable ledger of physical events, collapses, excavations, and single-custodian artifact provenance.
   - **$\mathcal{K}$ (Subjective Knowledge):** Per-NPC and per-faction belief records, rumors, and hand-drawn maps that may become stale relative to $\Theta$. Likewise, the player's **Explored-Only Return Path Beacon** (`Key X`) routes back to the active **Checkpoint Breadcrumb** (`Key K`) strictly through nodes recorded from physical traversal and line-of-sight observation.
