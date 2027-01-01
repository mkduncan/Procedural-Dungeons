# Architecture Overview

**Procedural-Dungeons** (*Infinite Subterranean Living-World Engine — ISLWE*) is a deterministic C++23 and Vulkan engine under the `§1.4` Two-Ring architecture: Ring-0 first-party engine kernels depend only on the C++ standard library, OS system libraries, and Vulkan, while surgical Ring-1 libraries (`zstd 1.5.7` in `v3.0.0`, `meshoptimizer 1.3` in `v3.1.0`, `manifold 4.0.0` and `joltphysics 5.7.0` in `v3.3.0`, `recastdetour 1.6.0` in `v3.5.0`) are vendored under `third_party/`, verified offline via BLAKE3-256 lockfiles, and isolated behind project-owned adapters.

For the full design blueprint, see [`SPECIFICATION.md`](../SPECIFICATION.md). This page describes the libraries and the code in them. What of it a player meets, [`STATUS.md`](STATUS.md) and the [README](../README.md) say: several parts are computed and not yet shown.

---

## 1. Strict Acyclic Library Graph (20 Static Targets)

The codebase is organized under the **`§2.2` `libs/` and `apps/` layout**: **18 engine libraries across 8 strict dependency layers (`libs/L0_core`–`libs/L7_*`, including pure-CPU `islwe_hud_canvas` at Layer 7)** plus **2 application-support static libraries (`Layer 8`: `islwe_debug_deck` hosted in `libs/L7_tools_common` and `libs/L8_runtime`)**, and **8 executables under `apps/islwe_*`**.

Every static library at Layer $L$ may depend **only** on targets at strictly lower Layers $< L$. Layers `0` through `5` and `islwe_headless` never include or link Vulkan, OS windowing, or audio-device backends, `islwe_game` and `islwe_headless` never link or include `islwe_debug_deck` (`ImmediateDeck`), and `islwe_debug_deck` is pure-CPU with zero `islwe_render_vk` or `vulkan.h` dependencies. These link and `#include` boundaries are enforced automatically at CMake configure time by [`cmake/VerifyLayering.cmake`](../cmake/VerifyLayering.cmake) across all 5 build configurations (`Debug`, `Dev`, `Release`, `Determinism`, `Sanitize`).

```mermaid
flowchart TD
    L8D["Layer 8 (App Support): islwe_debug_deck (L7_tools_common)"] --> L7H["Layer 7: L7_render_vk (islwe_hud_canvas)"]
    L8D --> L6T["Layer 6: L6_text (islwe_text)"]
    L8S["Layer 8 (App Support): L8_runtime (islwe_runtime)"] --> L7R["Layer 7: L7_render_vk (islwe_render_vk)"]
    L8S --> L5S["Layer 5: L5_simulation (islwe_simulation)"]
    L8S --> L5M["Layer 5: L5_media (islwe_media)"]
    L7R --> L7H
    L7R --> L6T
    L7R --> L6P["Layer 6: L6_platform (islwe_platform)"]
    L7H --> L6T
    L7H --> L0["Layer 0: L0_core"]
    L7T["Layer 7: L7_tools_common (islwe_tools_common)"] --> L6S["Layer 6: L6_release_support"]
    L7T --> L5S
    L7T --> L5M
    L7T --> L4P["Layer 4: L4_persistence"]
    L6A["Layer 6: L6_audio"] --> L5M
    L5S --> L4G["Layer 4: L4_generation"]
    L5S --> L4X["Layer 4: L4_physics"]
    L5S --> L4N["Layer 4: L4_navigation"]
    L5M --> L2G["Layer 2: L2_geometry"]
    L4G --> L3W["Layer 3: L3_world"]
    L4P --> L3W
    L4X --> L3W
    L4N --> L3W
    L3W --> L2G
    L3W --> L1C["Layer 1: L1_config"]
    L2G --> L1M["Layer 1: L1_math"]
    L1M --> L0["Layer 0: L0_core"]
    L1C --> L0
    L6T --> L0
    L6P --> L0
    L6S --> L0
```

### Engine Libraries (18 Targets, `libs/L0_core`–`libs/L7_*`)

| Layer | Directory / Target | Direct `ISLWE::*` Dependencies | Core Responsibilities |
| :---: | :--- | :--- | :--- |
| **0** | `libs/L0_core` (`islwe_core`) | *(none)* | Checked 64/128-bit integer math (`WideInt128`, `isqrt64`/`isqrt128`), `120 kHz` time/`mK` temp, `FailureKind`, CRC32C, BLAKE3, Philox-4x32-10 (`u64`/`u32`), `StableIdRegistry`, 3D integer coordinates, canonical JSON/UTF-8, `JobSystem` (1–64 workers), `ScopedDeterministicFp`, C11 `upg_backend_v1.h` ABI |
| **1** | `libs/L1_math` (`islwe_math`) | `core` | `Q16.16` fixed-point arithmetic, Horner polynomial `sin`/`cos`/`exp`, CORDIC `atan2`, 3D gradient & Worley noise, exact 256-bit geometric predicates |
| **1** | `libs/L1_config` (`islwe_config`) | `core` | Typed rule catalog, 5 presets (`default`, `hardcore_karst`, `abyssal_expedition`, `peaceful_survey`, `determinism_reference`), JSON `InputBindings` remapping, UI scaling & quality-tier gameplay invariance |
| **2** | `libs/L2_geometry` (`islwe_geometry`) | `core`, `math` (+ private `ISLWE::vendor_meshoptimizer`, `ISLWE::vendor_manifold`) | Evaluable CSG/SDF DAG (`SdfGraph` with `SmoothMax` & `Warp` Lipschitz factors), certified sparse $16^3$ voxel bricks (`128 mm`, interval certification), 6-face `ALG-MESH-DUAL-CONTOUR-v3` QEF Surface Nets + `UNI-MESH-001..004` topology/enclosure verifier (`mesh_verifier`), isolated Ring-1 `meshoptimizer 1.3` Cluster DAGs + 64-bit VisBuffer bit-packing (`cluster_dag`), and isolated Ring-1 `manifold 4.0.0` (`manifold_adapter`) |
| **3** | `libs/L3_world` (`islwe_world`) | `core`, `math`, `config`, `geometry` | Authoritative 23-channel state ($\Omega.\text{branch\_id}, \Gamma, \mathcal{H}, H, L, T, \mathcal{D}, \Lambda, \Xi, \Theta, \mathcal{K}, \mathcal{E}$, `EventStub`, `FrontierContract`, `ActiveEntityIndex`, `FiredampBlast`), `UPGX`/`FluxReceipt` 86B `ConservationGate`, async 3D `StreamDirector`, `R0`–`R4` realization tiers, `.islwepak` path sandboxing |
| **4** | `libs/L4_generation` (`islwe_generation`) | `core`, `math`, `config`, `geometry`, `world` | 12-rock stratigraphy, plutons, dipping faults, 9 speleogenetic cave processes (incl. `IceCave`), 6-face $\mathbb{Z}^3$ spanning portal lattice, non-softlock dungeons, Hoek-Brown mines |
| **4** | `libs/L4_persistence` (`islwe_persistence`) | `core`, `world` (+ private `ISLWE::vendor_zstd`) | Transactional V3 `.islwe` container (`"IWR3"`, `WLD5`/`PLS4`), isolated Ring-1 `zstd 1.5.7` (`ZstdFrame`) & `LzBlock`/`FramedLzBlock`, `EventStubRecord`/`FluxLedgerRecord`, non-destructive `migrate_v2_to_v3`, dual 128-byte superblocks, reverse-scan crash recovery, online compaction |
| **4** | `libs/L4_physics` (`islwe_physics`) | `core`, `math`, `geometry`, `world` (+ private `ISLWE::vendor_joltphysics`) | Millimetre-resolved 6-mode character controller (`Stand`/`Crouch`/`Crawl`/`Climb`/`Swim`/`SubmergedDive`), telegraphed combat state machine, hollow-wall acoustic probe, 6-DOF rotational multi-body rigid dynamics (`QuatQ16`, `ang_vel_mrad_s`, `inertia_g_mm2`, `apply_impulse_at_offset_mm`, `quat_to_basis3`), XPBD rope/cable constraints, and isolated Ring-1 `joltphysics 5.7.0` (`jolt_adapter`) |
| **4** | `libs/L4_navigation` (`islwe_navigation`) | `core`, `math`, `geometry`, `world` (+ private `ISLWE::vendor_recastdetour`) | 3D navigation: macro $\mathbb{Z}^3$ portal A*, `Recast` tiles of the walkable ground with the engine's own search over them, and local `512 mm` 3D voxel/ledge/fluid A* |
| **5** | `libs/L5_simulation` (`islwe_simulation`) | `core`, `math`, `config`, `geometry`, `world`, `generation`, `physics`, `navigation` | Multi-century genesis, parallel deterministic `step_world_tick` (`1T == NT` via `JobSystem` + `resolve_proposals_deterministic`), coupled multi-chunk `FlashFloodGrid` surge hydrology & drag, 3-zone & `16×3×16` `SpatialGasGrid` buoyancy/advection (`O2`/`CO2`/`CH4`/`CO`/`H2S`/`SmokeSpores`), safety-lamp & firedamp rules, Hoek-Brown rockfall, 12-species ecology, 18-good/12-recipe gram-balanced economy, sensory AI, BLAKE3-checksummed `ISLWE-REPLAY-V4` command-and-checkpoint recorder & verifier |
| **5** | `libs/L5_media` (`islwe_media`) | `core`, `math`, `geometry` | `27` procedural skeletal/rigid 3D subject recipes, `12` coupled `64×64` PBR material classes, modal/waveguide/granular SFX, DP cultural music, `Q16.16` Klatt formant speech (`744`-word lexicon) |
| **6** | `libs/L6_audio` (`islwe_audio`) | `core`, `math`, `media` | Portal-graph diffraction, Sabine 8-line Hadamard FDN cavern reverb, echolocation, deterministic `Q16.16`-math 48 kHz binaural 5-bus mixer, offline spectral/hash audit (`run_offline_audio_audit`), Windows WASAPI & Linux non-blocking ALSA output (`ISLWE_ALSA_DEVICE` override + silent software fallback), cross-platform Klatt default + opt-in Windows offline SAPI5 speech |
| **6** | `libs/L6_text` (`islwe_text`) | `core` | Localization catalog (`en`, `en-XA`, `ar`, including all 9 HUD chunk archetype display names), UTF-8 NFC normalization, self-contained Arabic contextual shaper, UAX #9 Bidi, `512×512` R8 glyph atlas |
| **6** | `libs/L6_platform` (`islwe_platform`) | `core` | Cross-platform desktop windowing & input: Win32 + HID raw mouse + XInput on Windows; native `xdg-shell` Wayland (`wayland-client` + build-time `wayland-scanner`) + XCB (X11/XWayland fallback, `ISLWE_PLATFORM_BACKEND=wayland\|xcb`) + `GamepadEventReader` / `LinuxGamepadDecoder` supporting modern Linux `evdev` (`/dev/input/event*`) and legacy `/dev/input/js0`; monotonic microsecond clock |
| **6** | `libs/L6_release_support` (`islwe_release_support`) | `core` | Crash signal handler, structured support bundle writer, working-set RSS reporting (Win32 PSAPI & Linux `/proc/self/statm`), manifest integrity audit |
| **7** | `libs/L7_render_vk` (`islwe_hud_canvas`) | `render_types`, `text` | Pure-CPU 2D HUD canvas vertex/glyph builder shared by `islwe_render_vk` and dev-only `islwe_debug_deck` (zero Vulkan dependency). |
| **7** | `libs/L7_render_vk` (`islwe_render_vk`) | `core`, `text`, `platform`, `render_types`, `hud_canvas`, `Vulkan` | Direct Vulkan 1.3 renderer split across `renderer_internal.hpp` and `renderer_{init,frame}.cpp` (`vkCmdBeginRendering` dynamic rendering, `vkCmdPipelineBarrier2` synchronization2, `vkQueueSubmit2` with Vulkan 1.2 fallback, GPU timestamp queries, `VK_EXT_memory_budget` VRAM queries), optional Khronos validation layers (`ISLWE_VK_VALIDATION=1`), live swapchain/offscreen resize, Win32 / Wayland (`VK_KHR_wayland_surface`) / XCB (`VK_KHR_xcb_surface`) surfaces, multi-scattering GGX PBR, 6-face `512×512` lantern shadow cubemap, volumetric scatter, shipping 2D HUD, BMP readback |
| **7** | `libs/L7_tools_common` (`islwe_tools_common`) | `core`, `config`, `world`, `persistence`, `generation`, `simulation`, `media`, `release_support` | CLI parser (`get_i64`/`get_f64`), `.islwepak` builder/verifier, `.islwe` diff/repair/compact/seedscan/conformance/SLO runners |

### Application-Support Static Libraries (2 Targets, Layer 8)

| Layer | Directory / Target | Direct `ISLWE::*` Dependencies | Purpose & Isolation Rules |
| :---: | :--- | :--- | :--- |
| **8** | `libs/L7_tools_common` (`islwe_debug_deck`) | `hud_canvas`, `text` | Immediate-mode developer/editor UI panels (`ImmediateDeck`), hosted in `libs/L7_tools_common` (`debug_deck_include/`, `debug_deck_src/`) as a pure-CPU isolated target separate from Ring-0 `islwe_tools_common` with zero `islwe_render_vk` or `vulkan.h` dependencies. **Forbidden from linking into `islwe_game` and `islwe_headless`** (enforced by `VerifyLayering.cmake`). |
| **8** | `libs/L8_runtime` (`islwe_runtime`) | `core`, `math`, `geometry`, `world`, `generation`, `physics`, `simulation`, `media`, `text` *(plus POD `render_types.hpp` include; zero Vulkan/platform links)* | Split across eight focused translation units (`infinite_world_{planning,spawning,sdf,physics,entities,interactions,meshing,scene}.cpp`) plus `loopback_server.cpp`; shared by `islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_bench`, `islwe_headless`, and `islwe_tests`. |

---

## 2. Exact Binary Spatial Hierarchy & Floating-Origin Streaming

All authoritative world positions use exact **1 millimetre** integer resolution across a three-tier power-of-two hierarchy (`libs/L0_core/include/islwe/core/spatial.hpp`):

- **`MacroCoord`** ($2^{30}\text{ mm} = 1,073.741824\text{ km}$ tectonic provinces)
- **`CellCoord`** ($2^{16}\text{ mm} = 65.536\text{ m}$ macro sub-cells; `2×2×2` chunks)
- **`ChunkCoord3D`** ($2^{15}\text{ mm} = 32.768\text{ m}$ streaming 3D chunks in $\mathbb{Z}^3$)
- **`Voxel Brick`** ($2^{11}\text{ mm} = 2.048\text{ m}$ $16^3$ sparse SDF bricks; `1,024 mm` LOD0 Surface Nets cells; `128 mm` fine voxel edits)

Floating-point (`float`) coordinates exist strictly inside a camera-relative origin-rebased window around `origin_chunk`, avoiding precision loss at arbitrary world coordinates.

---

## 3. Causal World Pipeline & Epistemic Separation ($\Theta$ vs. $\mathcal{K}$)

1. **Order of Generation:** Tectonic province & crustal depth $\rightarrow$ 12-unit host lithology, intrusions & fault permeability $\rightarrow$ 3D water table & 9 cave processes $\rightarrow$ 6-model ore genesis $\rightarrow$ the plan of the chunk (`ChunkPlan`): its room, its openings, and what kind of place it is $\rightarrow$ dungeon, mine or settlement inside the chunk $\rightarrow$ creatures and things. The regional cave networks of §6.1 are computed and not carved. History, factions, trade and ecology run beside it in `L5_simulation`, and do not decide what stands in a chunk.
2. **Epistemic Split:**
   - **$\Theta$ (Objective History):** Immutable ledger of physical events, collapses, excavations, and single-custodian artifact provenance.
   - **$\mathcal{K}$ (Subjective Knowledge):** Per-NPC and per-faction belief records, rumors, and hand-drawn maps that may become stale relative to $\Theta$. Likewise, the player's **Explored-Only Return Path Beacon** (`Key X`) routes back to the active **Checkpoint Breadcrumb** (`Key K`) strictly through nodes recorded from physical traversal and line-of-sight observation.
