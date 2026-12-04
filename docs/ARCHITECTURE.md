# Architecture Overview

**Procedural-Dungeons** (*Infinite Subterranean Living-World Engine — ISLWE*) is a clean-room, deterministic C++23 and Vulkan 1.3 engine that synthesizes, simulates, renders, and persists an unbounded three-dimensional subterranean world without external C/C++ libraries, pre-authored asset packs, or neural inference.

For full mathematical, physical, and algorithmic contracts across all subsystems, see [`SPECIFICATION.md`](../SPECIFICATION.md).

---

## 1. Strict 8-Layer Acyclic Module Graph

Every library at Layer $L$ depends strictly on libraries at Layers $< L$. Layers `0` through `5` and `islwe_headless` never include Vulkan, OS windowing, or audio-device headers, enabling pure headless deterministic simulation and verification on servers without GPU or sound hardware.

```mermaid
flowchart TD
    L7["Layer 7: islwe_tools_common"] --> L6A["Layer 6: islwe_audio"]
    L7 --> L6T["Layer 6: islwe_text"]
    L7 --> L6P["Layer 6: islwe_platform"]
    L7 --> L6R["Layer 6: islwe_render_vk"]
    L7 --> L6S["Layer 6: islwe_release_support"]
    L6A --> L5M["Layer 5: islwe_media"]
    L6R --> L6T
    L6R --> L6P
    L5S["Layer 5: islwe_simulation"] --> L4G["Layer 4: islwe_generation"]
    L5S --> L4P["Layer 4: islwe_persistence"]
    L5S --> L4X["Layer 4: islwe_physics"]
    L5S --> L4N["Layer 4: islwe_navigation"]
    L5M --> L4G
    L4G --> L3W["Layer 3: islwe_world"]
    L4P --> L3W
    L4X --> L3W
    L4N --> L3W
    L3W --> L2G["Layer 2: islwe_geometry"]
    L2G --> L1M["Layer 1: islwe_math"]
    L2G --> L1C["Layer 1: islwe_config"]
    L1M --> L0["Layer 0: islwe_core"]
    L1C --> L0
```

| Layer | Target | Core Responsibilities |
| :---: | :--- | :--- |
| **0** | `islwe_core` | Checked 64/128-bit integer math (`WideInt128`, `isqrt64`/`isqrt128`), CRC32C, BLAKE3, Philox-4x32-10, 3D integer coordinates, canonical JSON/TOML, deterministic `JobSystem`, `ScopedDeterministicFp` |
| **1** | `islwe_math` | `Q16.16` fixed-point arithmetic, Horner polynomial `sin`/`cos`/`exp`, CORDIC `atan2`, 3D gradient & Worley noise, exact geometric predicates |
| **1** | `islwe_config` | Typed rule catalog, preset stack resolver (`default`, `determinism_reference`), quality-tier gameplay invariance (`identity_hash == gameplay_hash`) |
| **2** | `islwe_geometry` | Evaluable CSG/SDF DAG (`SdfGraph`), `SweepSegFrame`, sparse $16^3$ voxel bricks, 6-face Dual-Feature Surface Nets with interior Lipschitz acceleration, manifold mesh audit |
| **3** | `islwe_world` | Authoritative typed channels ($\Omega, \Gamma, \mathcal{H}, \mathcal{D}, \Lambda, \Xi, \Theta, \mathcal{K}, \mathcal{E}$), async 3D `StreamDirector`, `R0`–`R4` realization tiers, `.islwepak` path sandboxing |
| **4** | `islwe_generation` | 12-rock crustal stratigraphy, plutons, dipping faults, 8 piezometric speleogenesis regimes, 6-face $\mathbb{Z}^3$ portal lattice, non-softlockable multi-story dungeons, Hoek-Brown mines |
| **4** | `islwe_persistence` | Transactional V2 `.islwe` container, `LzBlock` / `FramedLzBlock` compression, dual 128-byte superblocks, reverse-scan crash recovery, compaction |
| **4** | `islwe_physics` | Millimetre-resolved 6-mode character controller (`Walk`, `Crouch/Crawl`, `Climb`, `Wading`, `Swim`, `Dive`), SDF/AABB swept collision, buoyancy & current drag |
| **4** | `islwe_navigation` | Macro 3D portal graph + local 3D walkable/climbable/swimmable voxel A* with line-of-sight string-pulling |
| **5** | `islwe_simulation` | Multi-century pre-play genesis, progressive sluice surge waves, 3-zone chamber gas (`O2`/`CO2`/`CH4`/`CO`/`H2S`), safety-lamp physics, Hoek-Brown rockfall, 12-species troglomorphic ecology, gram-balanced crafting, non-omniscient utility AI |
| **5** | `islwe_media` | 24 procedural skeletal/rigid 3D subject recipes, 12 coupled 64×64 PBR materials, modal/waveguide/granular SFX, dynamic-programming cultural music, `Q16.16` Klatt formant synthesis |
| **6** | `islwe_audio` | Portal-graph acoustic diffraction, Sabine 8-line Hadamard FDN cavern reverb, hammer echolocation, 48 kHz binaural 5-bus mixer, offline SAPI5 + Klatt speech synthesis |
| **6** | `islwe_text` | Localization catalog (`en`, `en-XA`, `ar`), UTF-8 NFC normalization, self-contained Arabic contextual shaper, UAX #9 Bidi, `512×512` R8 glyph atlas |
| **6** | `islwe_platform` | Native Win32 / POSIX-XCB windowing, raw mouse delta, XInput gamepad, monotonic microsecond clock |
| **6** | `islwe_render_vk` | Direct Vulkan 1.3 renderer, Turquin multi-scattering GGX PBR, 6-face `512×512` lantern shadow cubemap, volumetric methane/silt scatter, shipping 2D HUD (`islwe_debug_deck` isolated from `islwe_game`) |
| **6** | `islwe_release_support` | Unhandled crash signal handler, structured support bundle writer, runtime manifest audit |
| **7** | `islwe_tools_common` | CLI parser, `.islwepak` builder/verifier, `.islwe` container diff/repair/compact/seedscan/conformance/SLO runners |

---

## 2. Exact Binary Spatial Hierarchy & Floating-Origin Streaming

All authoritative world positions are stored at exact **1 millimetre** integer resolution across a three-tier power-of-two coordinate hierarchy:

- **`MacroCoord`** ($2^{30}\text{ mm} = 1,073.741824\text{ km}$ tectonic provinces)
- **`ChunkCoord3D`** ($2^{15}\text{ mm} = 32.768\text{ m}$ streaming 3D chunks in $\mathbb{Z}^3$)
- **`Voxel Brick`** ($2^{11}\text{ mm} = 2.048\text{ m}$ $16^3$ sparse SDF bricks; `1,024 mm` LOD0 Surface Nets cells; `128 mm` fine detail)

Floating-point (`float`) coordinates exist strictly inside a camera-local origin-rebased window around the active observer chunk (`origin_chunk`), preventing precision degradation whether the player is $10\text{ m}$ or $1,000,000\text{ km}$ from $(0,0,0)$.

---

## 3. Causal World Pipeline & Epistemic Separation ($\Theta$ vs. $\mathcal{K}$)

1. **Causal Generation Chain:** Tectonic province & crustal depth $\rightarrow$ 12-unit host lithology, intrusions & fault permeability $\rightarrow$ 3D piezometric water table & 8 speleogenetic cave regimes $\rightarrow$ 6-model hydrothermal/magmatic ore genesis $\rightarrow$ historical mine excavation & Hoek-Brown roof stability $\rightarrow$ chemosynthetic & detrital cave ecology $\rightarrow$ factions, hydraulic sluices, multi-story dungeons, and pre-play history.
2. **Epistemic Split:**
   - **$\Theta$ (Objective History):** Immutable ledger of physical events, collapses, excavations, and single-custodian artifact provenance.
   - **$\mathcal{K}$ (Subjective Knowledge):** Per-NPC and per-faction belief records, rumors, and maps propagating across finite-speed social/acoustic links. NPCs never query $\Theta$ directly, and the player's **Explored-Only Return Path Beacon** (`Key X`) likewise restricts pathfinding strictly to chunks and corridors the player has physically traversed or observed.
