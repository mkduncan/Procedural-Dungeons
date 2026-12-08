# Infinite Subterranean Living-World Engine (ISLWE)
## Unified Self-Contained Engineering & Implementation Specification

**Document Identifier:** `ISLWE-UNIFIED-MONOLITHIC-SPEC`  
**Language Baseline:** ISO C++23 (`-std=c++23` / `/std:c++latest`)  
**Primary Runtime Targets:** 64-bit Desktop Operating Systems (Windows x64 primary; portable POSIX/Linux x64/ARM64 compatible)  
**Graphics & Audio Baseline:** Vulkan 1.3 3D Hardware Rendering (Cook-Torrance GGX PBR, Omnidirectional Depth-Cubemap Lantern Shadows, Volumetric Scatter) + 48,000 Hz Stereo Float32 Real-Time Physical & Binaural Cavern Audio

---

## Table of Contents

<!-- SPEC-TOC-START -->
- [**Infinite Subterranean Living-World Engine (ISLWE)**](#infinite-subterranean-living-world-engine-islwe)
  - [Unified Self-Contained Engineering & Implementation Specification](#unified-self-contained-engineering-implementation-specification)
- [**Part 1 — Product Vision, Normative Conventions, and Architectural Axioms**](#part-1-product-vision-normative-conventions-and-architectural-axioms)
  - [1.1 Product Definition](#11-product-definition)
  - [1.2 Self-Contained Normative Keywords](#12-self-contained-normative-keywords)
  - [1.3 Non-Negotiable Architectural Axioms](#13-non-negotiable-architectural-axioms)
- [**Part 2 — Repository Layout, Acyclic Module Graph, and CMake Build System**](#part-2-repository-layout-acyclic-module-graph-and-cmake-build-system)
  - [2.1 Compiler & Floating-Point Determinism Discipline](#21-compiler-floating-point-determinism-discipline)
  - [2.2 Required Directory Tree and Acyclic Library DAG](#22-required-directory-tree-and-acyclic-library-dag)
  - [2.3 CMake Build & Portable SPIR-V Header Embedding Contract](#23-cmake-build-portable-spir-v-header-embedding-contract)
- [**Part 3 — Foundational Types, Checked Numerics, Cryptographic Primitives, Randomness, Unbounded 3D Coordinates, Noise, and Serialization**](#part-3-foundational-types-checked-numerics-cryptographic-primitives-randomness-unbounded-3d-coordinates-noise-and-serialization)
  - [3.1 Core Status, Error, Cancellation, Job Pool, and Identity Types (`namespace islwe`)](#31-core-status-error-cancellation-job-pool-and-identity-types-namespace-islwe)
  - [3.2 Checked 64/128-Bit Arithmetic, Exact Integer Roots, and Canonical Floor Division](#32-checked-64128-bit-arithmetic-exact-integer-roots-and-canonical-floor-division)
  - [3.3 Fixed-Point `Q16.16` and Exact Overflow-Free Deterministic Transcendentals (`islwe_math`)](#33-fixed-point-q1616-and-exact-overflow-free-deterministic-transcendentals-islwemath)
  - [3.4 Self-Contained Cryptographic & Checksum Primitives](#34-self-contained-cryptographic-checksum-primitives)
  - [3.5 Master Seed Derivation and Counter-Based Randomness (`Philox-4x32-10`)](#35-master-seed-derivation-and-counter-based-randomness-philox-4x32-10)
  - [3.6 Exact Power-of-Two Unbounded 3D Spatial Hierarchy & Origin Rebasing](#36-exact-power-of-two-unbounded-3d-spatial-hierarchy-origin-rebasing)
  - [3.7 Multi-Scale 3D Lattice Noise, Worley Cellular Fields, and Exact Predicates](#37-multi-scale-3d-lattice-noise-worley-cellular-fields-and-exact-predicates)
  - [3.8 UTF-8 Validation, Canonical JSON, and Quality-Tier Config Stack (`islwe_config`)](#38-utf-8-validation-canonical-json-and-quality-tier-config-stack-islweconfig)
- [**Part 4 — True 3D Volumetric Signed Distance Fields (SDF), Sparse Bricks, and 6-Face Watertight Dual-Feature Surface Extraction**](#part-4-true-3d-volumetric-signed-distance-fields-sdf-sparse-bricks-and-6-face-watertight-dual-feature-surface-extraction)
  - [4.1 Coordinate Frame, Sign Convention, and Scoped 3D Volumetric Floor Rule](#41-coordinate-frame-sign-convention-and-scoped-3d-volumetric-floor-rule)
  - [4.2 Authoritative `SdfGraph` DAG and Conservative Pruning (`islwe_geometry`)](#42-authoritative-sdfgraph-dag-and-conservative-pruning-islwegeometry)
  - [4.3 Sparse Volumetric Page Table (`16 × 16 × 16` Bricks of `128 mm` Voxels)](#43-sparse-volumetric-page-table-16-16-16-bricks-of-128-mm-voxels)
  - [4.4 6-Face Haloed QEF-Regularized Dual-Feature Surface Nets (`extract_chunk_surface`)](#44-6-face-haloed-qef-regularized-dual-feature-surface-nets-extractchunksurface)
- [**Part 5 — Typed World State Channels and Multi-Scale Causal Architecture (`islwe_world`)**](#part-5-typed-world-state-channels-and-multi-scale-causal-architecture-islweworld)
  - [5.1 Typed Channel Registry](#51-typed-channel-registry)
  - [5.2 Deterministic Concurrent Proposal & Tick Barrier Protocol](#52-deterministic-concurrent-proposal-tick-barrier-protocol)
- [**Part 6 — Causal 3D Geology, 12-Unit Stratigraphy, 6 Crustal Depth Regimes, Magmatic Intrusions, Dipping Faults, Magnetite/Piezoelectric Geochemistry, and 6-Model Ore Genesis**](#part-6-causal-3d-geology-12-unit-stratigraphy-6-crustal-depth-regimes-magmatic-intrusions-dipping-faults-magnetitepiezoelectric-geochemistry-and-6-model-ore-genesis)
  - [6.1 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`islwe_generation::geology`)](#61-3d-voronoi-tectonic-provinces-6-crustal-depth-regimes-islwegenerationgeology)
  - [6.2 Embedded Reference Catalog of All 12 Canonical `RockUnit`s](#62-embedded-reference-catalog-of-all-12-canonical-rockunits)
  - [6.3 3D Folded Stratigraphy, Magmatic Intrusions (`sample_intrusion`), Dipping Faults, and Geophysical Anomalies](#63-3d-folded-stratigraphy-magmatic-intrusions-sampleintrusion-dipping-faults-and-geophysical-anomalies)
  - [6.4 Causal 6-Model Ore & Coal Seam Dispatcher (`dispatch_ore`)](#64-causal-6-model-ore-coal-seam-dispatcher-dispatchore)
- [**Part 7 — Piezometric Speleogenesis, 3D Topological Weaving, 8-Class Grounded Speleothems, and Proven $\mathbb{Z}^3$ Spanning Portal Lattice**](#part-7-piezometric-speleogenesis-3d-topological-weaving-8-class-grounded-speleothems-and-proven-z3-spanning-portal-lattice)
  - [7.1 Piezometric Water-Table Speleogenesis (`ALG-CAVE-DISPATCH-v2`)](#71-piezometric-water-table-speleogenesis-alg-cave-dispatch-v2)
  - [7.2 3D `CaveSkeleton` Weaving & Capability Connectivity Graphs](#72-3d-caveskeleton-weaving-capability-connectivity-graphs)
  - [7.3 Mathematically Proven Single-Component $\mathbb{Z}^3$ Spanning Portal Lattice (`compute_shared_portal_3d`)](#73-mathematically-proven-single-component-z3-spanning-portal-lattice-computesharedportal3d)
  - [7.4 Eight-Class Grounded Speleothem Mineralogy (Zero Floating Geometry)](#74-eight-class-grounded-speleothem-mineralogy-zero-floating-geometry)
- [**Part 8 — Conserved Hydrology, Local Flash-Flood Surge Waves, 3-Zone Buoyancy Gas Stratification, Safety-Lamp Diagnostics, Barometric Wind, Fire, Acid Mine Drainage, and Hoek-Brown Rock Mechanics**](#part-8-conserved-hydrology-local-flash-flood-surge-waves-3-zone-buoyancy-gas-stratification-safety-lamp-diagnostics-barometric-wind-fire-acid-mine-drainage-and-hoek-brown-rock-mechanics)
  - [8.1 Conserved `HydroGraph`, Siphon Air-Bells, Local Surge Waves, and Acid Mine Drainage (`islwe_generation::hydrology`, `islwe_simulation`)](#81-conserved-hydrograph-siphon-air-bells-local-surge-waves-and-acid-mine-drainage-islwegenerationhydrology-islwesimulation)
  - [8.2 Three-Zone Buoyancy Gas Stratification, Safety-Lamp Diagnostics, Barometric Wind, and Fire](#82-three-zone-buoyancy-gas-stratification-safety-lamp-diagnostics-barometric-wind-and-fire)
  - [8.3 Hoek-Brown / Voussoir Arch Rock Mechanics & Deep Rockbursts (`islwe_simulation::structure`)](#83-hoek-brown-voussoir-arch-rock-mechanics-deep-rockbursts-islwesimulationstructure)
- [**Part 9 — Constructed Spaces: Multi-Story Subterranean Dungeons, Historical Mines, Hydraulic Works, Rail/Hoist Networks, Diegetic Surveying, and Settlements**](#part-9-constructed-spaces-multi-story-subterranean-dungeons-historical-mines-hydraulic-works-railhoist-networks-diegetic-surveying-and-settlements)
  - [9.1 Multi-Story Ancient Subterranean Dungeon Generator (`ALG-DUNGEON-GRAMMAR-v2`)](#91-multi-story-ancient-subterranean-dungeon-generator-alg-dungeon-grammar-v2)
  - [9.2 Historical Mine Optimization Planner (`ALG-MINE-HISTORICAL-OPT-v2`)](#92-historical-mine-optimization-planner-alg-mine-historical-opt-v2)
  - [9.3 Subterranean Hydraulic Infrastructure, Diegetic Surveying Tools, and Settlements](#93-subterranean-hydraulic-infrastructure-diegetic-surveying-tools-and-settlements)
- [**Part 10 — Pre-Play World History, Archaeology, 12-Species Troglomorphic Ecology, 18-Good Mass-Balanced Economy, Factions, Sensory AI, Epistemic Cartography, and Multi-Tier Realization**](#part-10-pre-play-world-history-archaeology-12-species-troglomorphic-ecology-18-good-mass-balanced-economy-factions-sensory-ai-epistemic-cartography-and-multi-tier-realization)
  - [10.1 Epochal World History ($\Theta$) & Retrospective Archaeology](#101-epochal-world-history-theta-retrospective-archaeology)
  - [10.2 Sunlight-Free Stratified Troglomorphic Biosphere (`Lambda`, 12 Reference Species)](#102-sunlight-free-stratified-troglomorphic-biosphere-lambda-12-reference-species)
  - [10.3 Strictly Gram-Conserved Economy & Physical Logistics (`Xi`)](#103-strictly-gram-conserved-economy-physical-logistics-xi)
  - [10.4 Cultural Grammars, Light/Sound/Scent Sensory AI (`Sigma`), Rescue Expeditions, and Epistemic Cartography (`Kappa`)](#104-cultural-grammars-lightsoundscent-sensory-ai-sigma-rescue-expeditions-and-epistemic-cartography-kappa)
  - [10.5 Five Realization Tiers (`R0`–`R4`), Parallel Fixed-Step Ticks & Clock Drivers](#105-five-realization-tiers-r0r4-parallel-fixed-step-ticks-clock-drivers)
- [**Part 11 — Authoritative Millimetre Physics, 6-Mode Locomotion, Silt-Out Siphon Diving, Combat, and Hierarchical 3D Navigation**](#part-11-authoritative-millimetre-physics-6-mode-locomotion-silt-out-siphon-diving-combat-and-hierarchical-3d-navigation)
  - [11.1 Six-Mode Millimetre Character Controller (`PhysicsWorld::move_character`)](#111-six-mode-millimetre-character-controller-physicsworldmovecharacter)
  - [11.2 Telegraphed Combat, Hammer-Tap Echolocation, and Two-Tier $\mathbb{Z}^3$ Navigation](#112-telegraphed-combat-hammer-tap-echolocation-and-two-tier-z3-navigation)
  - [11.3 Millimetre Rotational Multi-Body Rigid Dynamics, XPBD Cable Tethers, Hydrodynamic Drag & Subterranean Thermoregulation](#113-millimetre-rotational-multi-body-rigid-dynamics-xpbd-cable-tethers-hydrodynamic-drag-subterranean-thermoregulation)
- [**Part 12 — Transactional V2 Binary Persistence, Exact `LzBlock` & `FramedLzBlock` Codecs, Crash Recovery, and Append-Log Compaction (`islwe_persistence`)**](#part-12-transactional-v2-binary-persistence-exact-lzblock-framedlzblock-codecs-crash-recovery-and-append-log-compaction-islwepersistence)
  - [12.1 `.islwe` V2 Container Wire Format (Exact Verified Byte Layouts)](#121-islwe-v2-container-wire-format-exact-verified-byte-layouts)
  - [12.2 Verbatim Self-Contained `LzBlock` Compressor, Decompressor, and `FramedLzBlock`](#122-verbatim-self-contained-lzblock-compressor-decompressor-and-framedlzblock)
- [**Part 13 — Deterministic Non-ML Procedural 3D Asset (27 Recipes) & Coupled PBR Material (12 Classes) Synthesis**](#part-13-deterministic-non-ml-procedural-3d-asset-27-recipes-coupled-pbr-material-12-classes-synthesis)
  - [13.1 Procedural 3D Mesh Data Structures & Compilation Solvers (`islwe_media::geometry`)](#131-procedural-3d-mesh-data-structures-compilation-solvers-islwemediageometry)
  - [13.2 Embedded Catalog of All 27 Canonical 3D Subject Recipes](#132-embedded-catalog-of-all-27-canonical-3d-subject-recipes)
  - [13.3 Twelve Coupled Procedural PBR Material Classes (`islwe_media::materials`)](#133-twelve-coupled-procedural-pbr-material-classes-islwemediamaterials)
- [**Part 14 — Procedural 48 kHz Physical Audio, Sabine 8-Line Hadamard FDN Acoustics, Echolocation, Adaptive Music, Unity-DC Klatt Speech, and Self-Contained Shaped Bidi Text**](#part-14-procedural-48-khz-physical-audio-sabine-8-line-hadamard-fdn-acoustics-echolocation-adaptive-music-unity-dc-klatt-speech-and-self-contained-shaped-bidi-text)
  - [14.1 Physical Audio Synthesis (`islwe_media::audio`, $f_s = 48{,}000\text{ Hz}$)](#141-physical-audio-synthesis-islwemediaaudio-fs-48000-hz)
  - [14.2 Sabine-Calibrated 8-Line Hadamard FDN Reverb, Binaural Spatialization, and Echolocation (`islwe_audio`)](#142-sabine-calibrated-8-line-hadamard-fdn-reverb-binaural-spatialization-and-echolocation-islweaudio)
  - [14.3 Adaptive Cultural Music Composer (`ALG-MUSIC-DP-v1`)](#143-adaptive-cultural-music-composer-alg-music-dp-v1)
  - [14.4 Pure-`Q16.16` Unity-DC Klatt Formant Cascade Speech Synthesis (`islwe_media::voice`)](#144-pure-q1616-unity-dc-klatt-formant-cascade-speech-synthesis-islwemediavoice)
  - [14.5 Self-Contained Multilingual Catalog, Contextual Arabic Shaper, Bidi Resolver, and `R8` Glyph Atlas (`islwe_text`)](#145-self-contained-multilingual-catalog-contextual-arabic-shaper-bidi-resolver-and-r8-glyph-atlas-islwetext)
- [**Part 15 — Real-Time Asynchronous Infinite 3D Volumetric Chunk Streamer (`3×3×3` LOD0 + `5×5×5` Megachamber LOD1) and Floating-Origin Runtime**](#part-15-real-time-asynchronous-infinite-3d-volumetric-chunk-streamer-333-lod0-555-megachamber-lod1-and-floating-origin-runtime)
  - [15.1 Unbounded 3D Chunk Lattice `(cx, cy, cz)`, Async Worker Meshing, and `StreamDirector`](#151-unbounded-3d-chunk-lattice-cx-cy-cz-async-worker-meshing-and-streamdirector)
  - [15.2 Per-Chunk Causal 3D Plan (`ChunkPlan`) & True 3D Volumetric SDF (`eval_world_sdf_3d`)](#152-per-chunk-causal-3d-plan-chunkplan-true-3d-volumetric-sdf-evalworldsdf3d)
  - [15.3 3D Floating-Origin Rebasing, Dynamic 16-Light Gather, and Multi-Slice Radar](#153-3d-floating-origin-rebasing-dynamic-16-light-gather-and-multi-slice-radar)
  - [15.4 Extended Volumetric LOD (`LOD2`), Flooded-Hole Waterfalls, Survival/Respawn, and Epistemic Checkpoint Beacon](#154-extended-volumetric-lod-lod2-flooded-hole-waterfalls-survivalrespawn-and-epistemic-checkpoint-beacon)
- [**Part 16 — Production Vulkan 1.3 GGX PBR Renderer, 6-Face Point-Light Depth Cubemap Shadows, Verbatim GLSL 460 Shaders, and UTF-8/Arabic 2D HUD (`islwe_render_vk`)**](#part-16-production-vulkan-13-ggx-pbr-renderer-6-face-point-light-depth-cubemap-shadows-verbatim-glsl-460-shaders-and-utf-8arabic-2d-hud-islwerendervk)
  - [16.1 Swapchain SRGB Rule, 6-Face Omnidirectional Lantern Shadow Cubemap, Legacy Fallback, and 48-Byte Vertex](#161-swapchain-srgb-rule-6-face-omnidirectional-lantern-shadow-cubemap-legacy-fallback-and-48-byte-vertex)
  - [16.2 Perspective Matrix, 128-Byte Push Constants, and Descriptor Set `0` Layout](#162-perspective-matrix-128-byte-push-constants-and-descriptor-set-0-layout)
  - [16.3 Verbatim GLSL 460 Shadow & Cook-Torrance GGX 3D Presentation Shaders](#163-verbatim-glsl-460-shadow-cook-torrance-ggx-3d-presentation-shaders)
  - [16.4 Vulkan Memory Selector, Atlas + `5×7` 2D HUD Pipeline, `ImmediateDeck`, and BMP Readback](#164-vulkan-memory-selector-atlas-57-2d-hud-pipeline-immediatedeck-and-bmp-readback)
- [**Part 17 — Platform Windowing, Input Mapping, Loopback Automation Protocol, and Queue-Paced Audio Output**](#part-17-platform-windowing-input-mapping-loopback-automation-protocol-and-queue-paced-audio-output)
  - [17.1 `islwe::platform::Platform` Windowing & Input Mapping](#171-islweplatformplatform-windowing-input-mapping)
  - [17.2 `islwe::audio::AudioDevice` Queue-Paced Audio Output](#172-islweaudioaudiodevice-queue-paced-audio-output)
  - [17.3 Loopback NDJSON QA Server (`--input-listen [port]`)](#173-loopback-ndjson-qa-server-input-listen-port)
- [**Part 18 — Shipping Applications, Interactive Visual & Audio QA Showcase, 3D Causal World Editor, and CLI Tooling**](#part-18-shipping-applications-interactive-visual-audio-qa-showcase-3d-causal-world-editor-and-cli-tooling)
  - [18.1 `islwe_game` — Shipping Interactive 3D Subterranean Universe](#181-islwegame-shipping-interactive-3d-subterranean-universe)
  - [18.2 `islwe_showcase` — Interactive Visual & Audio QA Workbench (`launch_qa_showcase.cmd` / `.sh`)](#182-islweshowcase-interactive-visual-audio-qa-workbench-launchqashowcasecmd-sh)
  - [18.3 `islwe_editor` and Deterministic CLI Suite](#183-islweeditor-and-deterministic-cli-suite)
- [**Part 19 — Mod Sandboxing, Input Security, Performance Budgets, Quality-Tier Invariance, and Accessibility**](#part-19-mod-sandboxing-input-security-performance-budgets-quality-tier-invariance-and-accessibility)
  - [19.1 Mod Sandboxing & Parser Hardening](#191-mod-sandboxing-parser-hardening)
  - [19.2 Desktop Reference Performance & Memory Budgets (`Release` / `Determinism` x64)](#192-desktop-reference-performance-memory-budgets-release-determinism-x64)
  - [19.3 Accessibility](#193-accessibility)
- [**Part 20 — Known-Answer Test Oracles, Verification Suite, and Greenfield Implementation Sequence**](#part-20-known-answer-test-oracles-verification-suite-and-greenfield-implementation-sequence)
  - [20.1 Mandatory Automated Verification Suite (`islwe_tests`)](#201-mandatory-automated-verification-suite-islwetests)
  - [20.2 Recommended 10-Phase Implementation Sequence for an Autonomous C/C++ Agent](#202-recommended-10-phase-implementation-sequence-for-an-autonomous-cc-agent)
<!-- SPEC-TOC-END -->

---

# Part 1 — Product Vision, Normative Conventions, and Architectural Axioms

## 1.1 Product Definition

The **Infinite Subterranean Living-World Engine (ISLWE)** is a complete, deterministic, offline-first, procedurally generated, persistent, causally simulated three-dimensional subterranean universe engine, playable first-person underground exploration and survival game, interactive visual/audio quality-assurance showcase, 3D causal world inspector, and headless simulation/tooling suite written in ISO C++23.

Unlike surface-terrain engines or flat planar dungeon generators, ISLWE models an **effectively unbounded three-dimensional underground universe** spanning horizontal tectonic provinces and multi-kilometre vertical crustal depths—with no skybox, no surface horizon, and no artificial horizontal or vertical world boundary. Every vadose canyon, abyssal vertical pitch shaft, fluctuating water-table keyhole passage, flooded phreatic siphon, hypogene sulfuric-acid megachamber, giant hydrothermal selenite geode, dipping fault breccia zone, historical timbered mine, hydraulic sluiceway, carved ashlar dungeon, subterranean hold, sunlight-free chemolithoautotrophic and radiolytic food web, gram-balanced trade route, NPC-authored parchment map, 3D prop/creature mesh, coupled PBR texture set, 48 kHz physical sound effect, Sabine-calibrated cavern reverb, adaptive musical phrase, and Klatt formant voice line is generated deterministically from a 128-bit master seed using **first-principles physical, mathematical, geological, geochemical, biological, and historical causality**—never neural networks, never external asset downloads, and never unseeded nondeterminism.

When a user launches `islwe_game` or `islwe_showcase`, they stand inside a richly shadowed, depth-buffered 3D Vulkan 1.3 subterranean cavern and dungeon network with real-time 48 kHz binaural adaptive music, dripping Minnaert water bubbles, 8-line Hadamard FDN cavern acoustics, survey-hammer echolocation, hollow-wall drumminess resonance, safety-lamp methane/chokedamp flame diagnostics, and a live multi-elevation subterranean radar map—able to walk, sprint, crouch, crawl through karst squeezes, climb piton ropes, swim underground rivers, dive flooded siphons along spooled guidelines into trapped air-bells, or fly seamlessly across **unbounded $32.768\text{ m} \times 32.768\text{ m} \times 32.768\text{ m}$ 3D chunks and $1{,}073.74\text{ km}$ tectonic macro-provinces** in any three-dimensional direction forever without boundary cracks, frame hitches, or floating-point precision degradation.

## 1.2 Self-Contained Normative Keywords

This specification is completely self-contained and requires zero external documents, standards, or files. Within this document, capitalized requirement keywords carry the following strict meanings:

- **`MUST` / `REQUIRED` / `SHALL`**: An absolute, non-negotiable requirement of a conformant implementation.
- **`MUST NOT` / `SHALL NOT`**: An absolute prohibition.
- **`SHOULD` / `RECOMMENDED`**: A strong engineering default that `MUST` be followed unless a platform limitation prevents it and an explicit structured diagnostic reports the fallback.
- **`SHOULD NOT`**: A practice discouraged unless strictly necessary under documented constraints.
- **`MAY` / `OPTIONAL`**: A discretionary behavior whose presence or absence `MUST NOT` alter authoritative world-state hashes.

## 1.3 Non-Negotiable Architectural Axioms

1. **Procedural Causality, Not Procedural Noise:**
   - Noise functions `MUST` act strictly as bounded perturbations inside causal physical and historical solvers, never as sole world authority.
   - 3D tectonic provinces and crustal depth regimes govern lithology, pluton intrusions, geothermal gradient, magnetic susceptibility, and in-situ rock stress $\rightarrow$ stratigraphy, intrusions, and dipping faults govern host rocks, permeability, and fracture aperture $\rightarrow$ rock solubility, fractures, and the 3D piezometric water table govern vadose, epiphreatic, phreatic, hypogene, selenite-geode, tectonic-fissure, lava-tube, and talus speleogenesis $\rightarrow$ host rocks, contact aureoles, and hydrothermal pathways govern 6-model ore and coal genesis $\rightarrow$ ore grade, vertical hoist cost, acid mine drainage, and Hoek-Brown roof stability govern historical mine excavation $\rightarrow$ sulfide/$\text{H}_2$ chemosynthesis, water radiolysis, and detrital flux govern sunlight-free troglomorphic ecology $\rightarrow$ water, resources, acoustic shelter, and $G_{\text{walk}}$ connectivity govern settlements, hydraulic works, dungeons, factions, trade, and pre-play history.
2. **Exact Power-of-Two Unbounded 3D Integer Spatial Identity + Floating-Origin Presentation:**
   - Authoritative global spatial coordinates `MUST` be stored as hierarchical signed integers at exact $1\text{ mm}$ resolution (`WorldPosition`: `MacroCoord` [$2^{30}\text{ mm}$] $\times$ `CellCoord` [$2^{16}\text{ mm}$] $\times$ `LocalMillimeters` [$1\text{ mm}$]), with exact binary sub-partitioning into `32,768 mm` ($2^{15}\text{ mm}$) 3D chunks, `2,048 mm` ($2^{11}\text{ mm}$) $16^3$ voxel bricks, `1,024 mm` ($2^{10}\text{ mm}$) Surface Nets cells, and `128 mm` ($2^7\text{ mm}$) voxels—eliminating fractional seams across every scale boundary. Local physics and kinematics inside an active macro-province operate in exact signed 64-bit integer millimetres (`QuantizedWorldPoint { int64_t x_mm, y_mm, z_mm }`) paired with the active `MacroCoord` province shift (§3.6, §11.1).
   - Floating-point (`float` / `double`) coordinates `MUST` exist only inside bounded origin-rebased local windows around an observer (`[-49.152, +81.920)\text{ m}$ active $3 \times 3 \times 3$ LOD0 GPU cube or `[-81.920, +114.688)\text{ m}$ LOD1/LOD2 horizon shells) and `MUST NEVER` be persisted as global world coordinates.
3. **Strict Separation of Objective History ($\Theta$) and Subjective Knowledge ($\Kappa$):**
   - $\Theta$ records objective world truth (immutable committed events and physical deltas).
   - $\Kappa$ records per-agent and per-faction beliefs, hand-drawn cartographic maps, rumors, and inscriptions that propagate at finite speed across acoustic or social links and `MAY` decay or distort without ever mutating $\Theta$. Zero non-player agents `SHALL` read $\Theta$ directly to make decisions (zero omniscient AI).
4. **Strict Biogeochemical, Hydraulic, Economic, and Artifact Conservation:**
   - Closed-basin water (`mL`), local surge waves, stratified chamber gas species (`µmol`), ecological biomass Stocks (`mg`), industrial crafting inputs/outputs (`g` + conserved `Hcal` vapor/exhaust sinks), currency, and unique historical artifacts (`ProvenanceRecord`) `MUST` obey exact integer conservation laws across every tick and across every `R0 <-> R4` realization transition.
5. **Bit-Identical Cross-Build & Cross-Platform Semantic Determinism:**
   - Given identical `Seed128`, rule preset, and ordered input commands, `Dev`, `Release`, and `Determinism` builds across x86_64 and ARM64 `MUST` produce bit-identical authoritative state hashes, canonical JSON reports, and `.islwe` save checkpoints.
   - Rendering frame rate, worker thread scheduling, GPU vendor, audio hardware presence/absence, UI locale, and graphics quality tier (`Low` / `Medium` / `High` / `Ultra`) `MUST NOT` alter authoritative gameplay or simulation state (both `identity_hash` and `gameplay_hash` remain unchanged across tiers and locales).
6. **Zero-ML, Offline-First Hermetic Execution:**
   - All 3D geometry, PBR textures, physical SFX, cavern acoustics, adaptive music, speech synthesis, and shaped glyph rendering `MUST` execute locally via deterministic non-neural mathematical and physical algorithms with zero external asset downloads and zero network calls.
7. **First-Party Shipping UI Independence:**
   - The shipping game (`islwe_game`) `MUST` render its player HUD, diegetic instruments, and menus exclusively through its first-party Vulkan 2D overlay pipeline and `MUST NOT` link developer/editor debug UI translation units.

---

# Part 2 — Repository Layout, Acyclic Module Graph, and CMake Build System

## 2.1 Compiler & Floating-Point Determinism Discipline

- **C++ Standard:** ISO C++23 (`CMAKE_CXX_STANDARD 23`, `CMAKE_CXX_STANDARD_REQUIRED ON`, `CMAKE_CXX_EXTENSIONS OFF`).
- **Character Encoding:** All source files and string literals `MUST` be UTF-8 without BOM with LF (`\n`) line endings. On MSVC, `/utf-8` `MUST` be enabled on all targets.
- **Authoritative Numeric & Hardware Control-Word Discipline:**
  - Authoritative world generation, persistence, physics, collision (`eval_collision_sdf_mm` over exact signed 64-bit millimetre `Vec3Mm` coordinates and `binary64` collider distances), and simulation `MUST` execute in checked 64/128-bit integers, fixed-point `Q16.16`, or deterministic `double` (`binary64`, 53-bit significand, 11-bit exponent) arithmetic with fused multiply-add contraction and fast-math optimizations disabled (`/fp:strict` on MSVC; `-ffp-contract=off -fno-fast-math` on Clang/GCC).
  - Single-precision `binary32` (`float`) is permitted **only** in non-authoritative visual/audio rendering (`islwe_media` audio/mesh builders, `islwe_audio`, `islwe_render_vk`) and bounded chunk-local Surface Nets mesh extraction whose dual vertices are snapped to exact integer millimetres before cross-chunk welding, compiled with strict rounding and contraction disabled. Authoritative paths `MUST` use the integer and fixed-point evaluators defined in §3.3 (`sin_q16`, `cos_q16`, `atan2_q16`, `exp2_q16`, `exp_q16`, `isqrt64`, `isqrt128`) and `MUST NEVER` call C standard library `<cmath>` transcendental functions (`std::sin`, `std::cos`, `std::tan`, `std::atan2`, `std::exp`, `std::log`, `std::pow`, `std::hypot`).
  - Because third-party graphics or audio drivers occasionally mutate calling-thread FPU status registers, every authoritative tick and background generation worker `MUST` instantiate an RAII `ScopedDeterministicFp` guard at entry that sets hardware rounding to round-to-nearest-even (`std::fesetround(FE_TONEAREST)`) and clears Flush-To-Zero and Denormals-Are-Zero control bits (`_MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_OFF)` and `MXCSR` bit `6 = 0` on x86_64; `FPCR` bit `24 = 0` on ARM64), restoring previous thread flags on scope exit.
- **Warning Discipline:** `/W4 /permissive-` (MSVC) or `-Wall -Wextra -Wpedantic` (Clang/GCC). In the `Determinism` configuration, warnings `MUST` be treated as errors (`/WX` / `-Werror`). Code `MUST` never apply unary `-` to unsigned integer types (avoiding MSVC warning `C4146`; always write `0u - x`).

## 2.2 Required Directory Tree and Acyclic Library DAG

An implementation generated from this specification `MUST` organize its repository into the following clean, strictly acyclic layered structure:

```text
Procedural-Dungeons/
├── .github/workflows/                # CI matrix (MSVC, GCC, Clang, ASan+UBSan, hash check) & release
├── CMakeLists.txt
├── CMakePresets.json
├── CHANGELOG.md
├── CONTRIBUTING.md
├── LICENSE                           # MIT License
├── README.md                         # Public repository overview, quick-start & architecture guide
├── SECURITY.md
├── SPECIFICATION.md                  # Authoritative mathematical, physical & systems specification
├── .clang-format
├── .clang-tidy
├── .editorconfig
├── .gitignore
├── .gitattributes
├── cmake/
│   ├── CompileSpirvHeader.cmake      # Portable GLSL 460 -> constexpr uint32_t[] SPIR-V embedder
│   ├── FindOrSynthesizeVulkan.cmake  # Portable Vulkan SDK / build-tree import library resolver
│   └── VerifyLayering.cmake          # Configure-time strict acyclic layer & isolation checker
├── docs/
│   ├── ARCHITECTURE.md               # 19-target acyclic module graph & spatial/causal architecture
│   ├── CONTROLS.md                   # First-person gameplay, QA workbench & causal editor reference
│   ├── STATUS.md                     # Section-by-section specification conformance matrix
│   └── images/                       # Verified Vulkan live engine screenshots
├── launch_game.cmd                   # Windows shipping game launcher (islwe_game --play)
├── launch_editor.cmd                 # Windows 3D causal world editor launcher (islwe_editor --ui)
├── launch_qa_showcase.cmd            # Windows QA workbench launcher preferring Determinism build
├── islwe_core/                       # Layer 0: Types, checked 64/128 math, CRC32C, BLAKE3, Philox, 3D coords, JSON/TOML, jobs
├── islwe_math/                       # Layer 1: Q16.16 fixed-point, Horner trig/exp, CORDIC atan2, 3D noise/Worley, exact predicates
├── islwe_config/                     # Layer 1: Rule catalog, preset stack resolver, quality-tier invariance
├── islwe_geometry/                   # Layer 2: SdfGraph DAG, SweepSegFrame, sparse 16^3 bricks, 6-face Dual-Feature Surface Nets
├── islwe_world/                      # Layer 3: Typed channels, async 3D StreamDirector, realization index, mod sandboxing
├── islwe_generation/                 # Layer 4: 12-rock geology, intrusions, piezometric caves, Z^3 portals, hydro, dungeons, mines
├── islwe_persistence/                # Layer 4: V2 .islwe container, LzBlock/FramedLzBlock, 128B superblocks, recovery, compaction
├── islwe_physics/                    # Layer 4: Millimetre 6-mode controller (walk/crawl/climb/swim/dive), SDF/AABB collision
├── islwe_navigation/                 # Layer 4: 3D macro portal graph + local 3D walkable/climbable/swimmable voxel A*
├── islwe_simulation/                 # Layer 5: History, surge hydro, 3-zone gas/fire/AMD, Hoek-Brown, 12-species ecology, economy, AI
├── islwe_media/                      # Layer 5: 24 procedural 3D subjects, 12 coupled PBR maps, physical SFX, DP music, Klatt TTS
├── islwe_audio/                      # Layer 6: Portal diffraction, Sabine 8-line Hadamard FDN, echolocation, binaural 5-bus mixer
├── islwe_text/                       # Layer 6: Localization catalog, UTF-8 NFC, self-contained Arabic shaper, Bidi, R8 glyph atlas
├── islwe_platform/                   # Layer 6: Native OS windowing (Win32 / XCB), raw mouse, gamepad, high-res timing
├── islwe_render_vk/                  # Layer 7: Vulkan 1.3 GGX PBR, 6-face lantern shadow cubemap, volumetric scatter, 2D HUD, BMP
├── islwe_release_support/            # Layer 6: Crash signal handler, structured support bundle writer, manifest integrity audit
├── islwe_tools_common/               # Layer 7: CLI parser, .islwepak packager, world diff/repair/compact/seedscan helpers
├── apps/
│   ├── game/                         # Layer 8 static lib `islwe_infinite_streamer` + `islwe_game` shipping app & loopback QA
│   ├── showcase/                     # Layer 8 static lib `islwe_debug_deck` (`ImmediateDeck`) + `islwe_showcase` QA workbench
│   ├── editor/                       # islwe_editor (3D viewport + 4-panel causal provenance & epistemic inspector)
│   ├── headless/                     # islwe_headless (zero-GPU/zero-window genesis, simulate, audit, replay)
│   ├── worldtool/                    # islwe_worldtool (diff, repair, compact, seedscan, conformance, SLO)
│   ├── mediagen/                     # islwe_mediagen (procedural 3D subject & PBR compiler + .obj/.bmp exporter)
│   ├── assetc/                       # islwe_assetc (.islwepak content packager)
│   └── bench/                        # islwe_bench (deterministic throughput & memory benchmark runner)
└── tests/
    └── islwe_tests/                  # Unified native C++23 verification runner covering all subsystems & KAT vectors
```

### Strict Dependency Layering Invariant

A library at Layer $L$ `MUST NOT` `#include` headers from or link against any library at Layer $> L$, nor create dependency cycles within Layer $L$:
- Layers $0\text{–}5$ (`islwe_core` through `islwe_media`) and `islwe_headless` `MUST NOT` include Vulkan, OS windowing, or audio-device headers, guaranteeing pure headless compilation and execution on servers without graphics or sound hardware.
- `islwe_render_vk` `MUST NOT` depend on `islwe_media` or `islwe_simulation`; CPU mesh, texture, shadow, light, and HUD upload structures reside in `islwe::render`.

## 2.3 CMake Build & Portable SPIR-V Header Embedding Contract

No third-party engine or middleware C/C++ libraries are permitted; targets `MUST` link only the C++23 standard library, OS system libraries, and Vulkan. The root `CMakeLists.txt` `MUST` define `Dev`, `Release`, and `Determinism` configurations and expose all 17 `islwe_*` engine static libraries (Layers 0–7) via `ISLWE::<name>` alias targets plus 2 Layer-8 application-support static libraries (`islwe_infinite_streamer`, `islwe_debug_deck`) verified as a 19-target acyclic graph by `cmake/VerifyLayering.cmake`. Platform system link libraries on Windows x64 are `vulkan-1`, `user32`, `gdi32`, `ole32`, `mmdevapi`, `uuid`, `xinput`, `ws2_32`, `dbghelp`, and `psapi` (on Linux/POSIX: `vulkan`, `pthread`, `dl`, `wayland-client`, `xcb`, `asound`).

`cmake/CompileSpirvHeader.cmake` `MUST` compile verbatim GLSL 460 `.vert`/`.frag` shaders (§16.3–§16.4) at build time into raw `.spv` binaries using whichever Vulkan SDK compiler is present (`glslc --target-env=vulkan1.3 -O -o <out.spv> <in>` or `glslangValidator -V --target-env vulkan1.3 -o <out.spv> <in>`), and convert the `.spv` binary via a self-contained CMake script (`file(READ "${SPV}" HEX_BYTES HEX)` grouped into little-endian 32-bit hex words `0x07230203u, ...`) into a generated C++ header containing `inline constexpr std::uint32_t <symbol>[] = { ... };`.

---

# Part 3 — Foundational Types, Checked Numerics, Cryptographic Primitives, Randomness, Unbounded 3D Coordinates, Noise, and Serialization

## 3.1 Core Status, Error, Cancellation, Job Pool, and Identity Types (`namespace islwe`)

```cpp
namespace islwe {

enum class StatusCode : std::uint8_t {
    Ok = 0,
    InvalidArgument = 1,
    OutOfRange = 2,
    Overflow = 3,
    NotFound = 4,
    AlreadyExists = 5,
    Cancelled = 6,
    CorruptedData = 7,
    Unsupported = 8,
    Unavailable = 9,
    MissingDependency = 10,
    BackendFailure = 11,
};

struct Status {
    StatusCode code{StatusCode::Ok};
    const char* message{""};
    [[nodiscard]] constexpr bool ok() const noexcept { return code == StatusCode::Ok; }
};
inline constexpr Status kStatusOk{StatusCode::Ok, ""};

enum class FailureKind : std::uint8_t {
    None = 0,
    InputValidationFailure = 1,
    OverflowFailure = 2,
    ParserBoundFailure = 3,
    Utf8Failure = 4,
    SchemaFailure = 5,
    ChecksumFailure = 6,
    CancelledFailure = 7,
    ResourceExhaustedFailure = 8,
    InternalInvariantFailure = 9,
};

struct Error {
    FailureKind kind{FailureKind::InternalInvariantFailure};
    std::string message;
    std::string origin_algorithm;
};

template <typename T>
using Result = std::expected<T, Error>;

class CancellationToken {
public:
    void request_stop() noexcept { stopped_.store(true, std::memory_order_relaxed); }
    [[nodiscard]] bool stop_requested() const noexcept {
        return stopped_.load(std::memory_order_relaxed);
    }
private:
    std::atomic<bool> stopped_{false};
};

// Canonical 128-bit Stable Identity (lexicographically ordered by hi, then lo).
struct StableId {
    std::uint64_t hi{};
    std::uint64_t lo{};
    [[nodiscard]] constexpr std::uint64_t high() const noexcept { return hi; }
    [[nodiscard]] constexpr std::uint64_t low() const noexcept { return lo; }
    [[nodiscard]] constexpr bool is_null() const noexcept { return hi == 0 && lo == 0; }
    friend constexpr bool operator==(StableId, StableId) noexcept = default;
    friend constexpr auto operator<=>(StableId, StableId) noexcept = default;
};

using ObjectId   = StableId;
using WorldId    = StableId;
using ProvinceId = StableId;
using Blake3Hash = std::array<std::uint8_t, 32>;
using Seed128    = std::array<std::uint8_t, 16>;
using WorldKey   = std::array<std::uint8_t, 32>;

struct WorldTime {
    std::int64_t ticks{}; // 1 tick = 1 ms of authoritative simulation time (1,000 ticks = 1.0 s)
    friend constexpr bool operator==(WorldTime, WorldTime) noexcept = default;
    friend constexpr auto operator<=>(WorldTime, WorldTime) noexcept = default;
};

} // namespace islwe
```

- **Endianness Rule:** All multi-byte integers hashed or persisted to disk `MUST` be encoded in explicit two's-complement **little-endian** byte order (`encode_u16_le`, `encode_u32_le`, `encode_u64_le`). `StableId` serializes as `encode_u64_le(hi) || encode_u64_le(lo)` (16 bytes).
- **Deterministic Worker Pool (`islwe::JobSystem`):** Provides a fixed-size `std::jthread` pool. When `requested_threads == 0`, default worker count is `1` if `std::thread::hardware_concurrency() <= 1`, otherwise `min(8u, hardware_concurrency() - 1u)`. An explicit `--threads N` request `MUST` clamp to `[1, 8]` (`1` executes synchronously on the caller thread without spawning worker threads). Parallel batch dispatch `parallel_for_deterministic(count, fn, commit_fn)` `MUST` assign deterministic work indices `0 .. count - 1`, propagate worker exceptions safely across the join barrier, and commit outputs strictly in ascending index order at the join barrier (via `commit_fn` or post-barrier ordered reduction) so thread timing never affects state hashes.

## 3.2 Checked 64/128-Bit Arithmetic, Exact Integer Roots, and Canonical Floor Division

Signed C++ integer overflow is undefined behavior and `MUST NEVER` occur:

1. **Checked 64-Bit Operations (`checked_add`, `checked_sub`, `checked_mul`, `checked_neg`):** Compute arithmetic in `std::uint64_t` (or `WideInt128` for multiplication) and return `false` without mutating the output pointer if the mathematical value falls outside `[-9223372036854775808, +9223372036854775807]`.
2. **`WideInt128` & Exact Integer Square Roots (`isqrt64`, `isqrt128`):**
   - `WideInt128 { std::uint64_t lo; std::uint64_t hi; }` (two's complement, negative iff `(hi >> 63) != 0`) implements exact `wide_add`, `wide_sub`, `wide_mul_u64`, `wide_mul_i64` (via four 32×32 partial products or `_umul128` / `__uint128_t`), `wide_divmod_u`, `wide_div_u`, and `wide_div_s` (128-step binary shift-subtract restoring division; division by zero returns `{0, 0}` with zero remainder and never invokes UB).
   - `isqrt64(std::uint64_t x) -> std::uint32_t` and `isqrt128(WideInt128 x) -> std::uint64_t` compute exact $\lfloor \sqrt{x} \rfloor$ via digit-by-digit binary square root (`bit` shifting down by 2 from bit `62` or `126` to `0`):
     ```cpp
     constexpr std::uint32_t isqrt64(std::uint64_t x) noexcept {
         std::uint64_t rem = x, res = 0, bit = 1ull << 62;
         while (bit > rem) bit >>= 2;
         while (bit != 0) {
             if (rem >= res + bit) { rem -= res + bit; res = (res >> 1) + bit; }
             else { res >>= 1; }
             bit >>= 2;
         }
         return static_cast<std::uint32_t>(res);
     }
     ```
3. **Canonical Floor Division & Modulus ($m > 0$):**
   $$\operatorname{floor\_div}(a, m) = \left\lfloor \frac{a}{m} \right\rfloor, \qquad \operatorname{floor\_mod}(a, m) = a - m \cdot \operatorname{floor\_div}(a, m) \in [0, m)$$
   ```cpp
   constexpr std::int64_t floor_div(std::int64_t a, std::int64_t m) noexcept {
       const std::int64_t q = a / m, r = a % m;
       return (r < 0) ? (q - 1) : q;
   }
   constexpr std::int64_t floor_mod(std::int64_t a, std::int64_t m) noexcept {
       const std::int64_t r = a % m;
       return (r < 0) ? (r + m) : r;
   }
   ```
   Truncating `/` and `%` `MUST NEVER` be used directly for spatial grid partitioning.

## 3.3 Fixed-Point `Q16.16` and Exact Overflow-Free Deterministic Transcendentals (`islwe_math`)

1. **`FixedRatioQ16_16` & `UnitRatioU16`:**
   - `FixedRatioQ16_16` stores signed `raw` (`65536 == 1.0`). Rounded multiplication:
     ```cpp
     constexpr std::int64_t mul_q16(std::int64_t a, std::int64_t b) noexcept {
         return floor_div(a * b + 32768LL, 65536LL);
     }
     ```
   - `UnitRatioU16` stores `std::uint16_t raw` $\in [0, 65535]$ representing $\text{raw} / 65535$.
2. **Overflow-Free Minimax Horner `sin_q16` & `cos_q16`:**
   - Constants: `kPiQ16 = 205887`, `kTwoPiQ16 = 411775`, `kHalfPiQ16 = 102944`.
   - Exact algorithm (max error $7.95\text{ LSB} = 1.21 \times 10^{-4}$ measured across $[-411775, +411775]$ against IEEE-754 `binary64` $\sin(\text{angle\_q16} \cdot 2\pi / 411775) \cdot 65536$, hitting exact `0` and `±65536` at all cardinal axes):
     ```cpp
     constexpr std::int64_t sin_q16(std::int64_t angle_q16) noexcept {
         std::int64_t a = floor_mod(angle_q16 + 205887LL, 411775LL) - 205887LL;
         if (a > 102944LL) a = 205887LL - a;
         else if (a < -102944LL) a = -205887LL - a;
         const std::int64_t x2 = mul_q16(a, a);          // <= 161,804 (zero overflow)
         std::int64_t p = 542LL - mul_q16(x2, 11LL);
         p = 10922LL - mul_q16(x2, p);
         p = 65536LL - mul_q16(x2, p);
         return std::clamp<std::int64_t>(mul_q16(a, p), -65536LL, 65536LL);
     }
     constexpr std::int64_t cos_q16(std::int64_t angle_q16) noexcept {
         return sin_q16(angle_q16 + 102944LL);
     }
     ```
   - **Known-Answer Vectors:** `sin_q16(0) == 0`, `sin_q16(34315) == 32768`, `sin_q16(102944) == 65536`, `cos_q16(0) == 65536`, `cos_q16(102944) == 0`, `cos_q16(205887) == -65536`.
3. **Single Canonical 16-Iteration Integer CORDIC `atan2_q16(y, x)` (`INT64_MIN`-Safe):**
   ```cpp
   inline constexpr std::int64_t kCordicAtanQ16[16] = {
       51472, 30386, 16055, 8150, 4091, 2047, 1024, 512, 256, 128, 64, 32, 16, 8, 4, 2
   };
   constexpr std::int64_t atan2_q16(std::int64_t y, std::int64_t x) noexcept {
       if (x == 0 && y == 0) return 0;
       const std::uint64_t ax = (x < 0) ? (0ull - static_cast<std::uint64_t>(x)) : static_cast<std::uint64_t>(x);
       const std::uint64_t ay = (y < 0) ? (0ull - static_cast<std::uint64_t>(y)) : static_cast<std::uint64_t>(y);
       const int bw = std::bit_width(std::max(ax, ay));
       const int shift = (bw > 30) ? (bw - 30) : 0;
       std::int64_t u = static_cast<std::int64_t>(ax >> shift) << 16;
       std::int64_t v = static_cast<std::int64_t>(ay >> shift) << 16;
       std::int64_t z = 0;
       for (int i = 0; i < 16 && v != 0; ++i) {
           const std::int64_t du = (v < 0) ? -((-v) >> i) : (v >> i);
           const std::int64_t dv = u >> i;
           if (v > 0) { u += du; v -= dv; z += kCordicAtanQ16[i]; }
           else       { u -= du; v += dv; z -= kCordicAtanQ16[i]; }
       }
       if (x < 0) z = 205887LL - z;
       return (y < 0) ? -z : z;
   }
   ```
   - **Known-Answer Vectors:** `atan2_q16(65536, 65536) == 51472`, `atan2_q16(32768, 56756) == 34315`, `atan2_q16(0, -100) == 205887`.
4. **Octave-Continuous `exp2_q16` & `exp_q16`:**
   ```cpp
   constexpr std::int64_t exp2_q16(std::int64_t x_q16) noexcept {
       if (x_q16 <= -1048576LL) return 0;
       if (x_q16 >= 983040LL)   return 0x7FFFFFFFLL;
       const std::int64_t n = floor_div(x_q16, 65536LL);
       const std::int64_t f = floor_mod(x_q16, 65536LL);
       std::int64_t p = 11LL;
       p = 87LL    + mul_q16(f, p);
       p = 630LL   + mul_q16(f, p);
       p = 3638LL  + mul_q16(f, p);
       p = 15744LL + mul_q16(f, p);
       p = 45426LL + mul_q16(f, p);
       const std::int64_t val = 65536LL + mul_q16(f, p); // 65536..131071 continuous across octaves
       return (n >= 0) ? (val << n) : (val >> (-n));
   }
   constexpr std::int64_t exp_q16(std::int64_t x_q16) noexcept {
       return exp2_q16(mul_q16(x_q16, 94548LL)); // log2(e) * 65536 = 94548
   }
   ```
   - **Known-Answer Vectors:** `exp2_q16(0) == 65536`, `exp2_q16(65535) == 131071`, `exp2_q16(65536) == 131072`.

## 3.4 Self-Contained Cryptographic & Checksum Primitives

### 3.4.1 Warning-Clean CRC-32C (Castagnoli)

```cpp
constexpr std::uint32_t crc32c(std::span<const std::uint8_t> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t byte : data) {
        crc ^= static_cast<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0u - (crc & 1u); // Zero unsigned-negation warnings under /WX
            crc = (crc >> 1) ^ (0x82F63B78u & mask);
        }
    }
    return ~crc;
}
```
- **Known-Answer Vector:** ASCII `"123456789"` (9 bytes) $\rightarrow$ `0xE3069283u`.

### 3.4.2 Complete BLAKE3-256 (`blake3_hash`, `blake3_keyed_hash`, `blake3_derive_key`)

- **Initialization Vector (`kBlake3IV[8]`):**
  `{0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au, 0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u}`.
- **Domain Flags:** `CHUNK_START = 1u`, `CHUNK_END = 2u`, `PARENT = 4u`, `ROOT = 8u`, `KEYED_HASH = 16u`, `DERIVE_KEY_CONTEXT = 32u`, `DERIVE_KEY_MATERIAL = 64u`.
- **Constants:** Block size $= 64\text{ B}$; Chunk size $= 1024\text{ B}$ (16 blocks); Output length $= 32\text{ B}$.
- **Message Permutation (`kMsgPerm[16]`):** `{2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8}`.
- **Quarter-Round `G(v, a, b, c, d, mx, my)`:**
  ```cpp
  v[a] = v[a] + v[b] + mx;  v[d] = std::rotr(v[d] ^ v[a], 16);
  v[c] = v[c] + v[d];       v[b] = std::rotr(v[b] ^ v[c], 12);
  v[a] = v[a] + v[b] + my;  v[d] = std::rotr(v[d] ^ v[a], 8);
  v[c] = v[c] + v[d];       v[b] = std::rotr(v[b] ^ v[c], 7);
  ```
- **Block Compression `compress(cv[8], block_words[16], counter_u64, block_len, flags)`:**
  1. Initialize `v[0..7] = cv[0..7]`, `v[8..11] = kBlake3IV[0..3]`, `v[12] = uint32_t(counter_u64)`, `v[13] = uint32_t(counter_u64 >> 32)`, `v[14] = block_len`, `v[15] = flags`.
  2. Copy `m[0..15] = block_words[0..15]`. Execute **7 rounds**: apply `G` to columns `(0,4,8,12; m[0],m[1])`, `(1,5,9,13; m[2],m[3])`, `(2,6,10,14; m[4],m[5])`, `(3,7,11,15; m[6],m[7])` and diagonals `(0,5,10,15; m[8],m[9])`, `(1,6,11,12; m[10],m[11])`, `(2,7,8,13; m[12],m[13])`, `(3,4,9,14; m[14],m[15])`. Between rounds $r = 0 \dots 5$, permute `m_next[i] = m[kMsgPerm[i]]`.
  3. Return `out[i] = v[i] ^ v[i + 8]` for $i \in [0, 7]$.
- **Merkle Tree Reduction:**
  - Partition input into 1024-byte chunks (empty input $= 1$ chunk of `0` bytes at `counter = 0`).
  - Within chunk $c$, compress 64-byte little-endian word blocks sequentially (`CHUNK_START` on block `0`, `CHUNK_END` on the last block of the chunk, final partial block zero-padded to 64 bytes with `block_len` equal to actual unpadded byte count).
  - If input $\le 1024\text{ B}$ (single chunk), OR `ROOT` into the final block's `flags` and serialize `out[0..7]` little-endian.
  - Otherwise push each completed chunk's `cv` onto a stack of 32-byte chaining values: after pushing chunk $c$ (for $c + 1 < N_{\text{chunks}}$), let `total = c + 1`; while `(total & 1u) == 0`, pop `right_cv`, pop `left_cv`, compress `left_cv || right_cv` (`counter = 0, block_len = 64, flags = base_flags | PARENT`), push parent `cv`, and shift `total >>= 1`. After pushing the final chunk $N_{\text{chunks}} - 1$, merge remaining stack entries right-to-left using `PARENT`, setting `PARENT | ROOT` on the final merge producing a single root.
- **Modes:**
  - `blake3_hash(data)`: `key_words = kBlake3IV`, `base_flags = 0`.
  - `blake3_keyed_hash(key32, data)`: `key_words = decode_8x_u32_le(key32)`, `base_flags = KEYED_HASH`.
  - `blake3_derive_key(context_ascii, key_material)`:
    1. Hash `context_ascii` with `key_words = kBlake3IV`, `base_flags = DERIVE_KEY_CONTEXT` $\rightarrow$ `ctx_words[8]`.
    2. Hash `key_material` with `key_words = ctx_words`, `base_flags = DERIVE_KEY_MATERIAL` $\rightarrow$ 32-byte derived key.
- **Known-Answer Vector:** `blake3_hash("")` $\rightarrow$ hex `af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262`.

## 3.5 Master Seed Derivation and Counter-Based Randomness (`Philox-4x32-10`)

1. **`WorldKey` Derivation:**
   $$\text{WorldKey} = \operatorname{blake3\_derive\_key}(\text{"ISLWE/MASTER-SEED-KEY/v1"},\; \text{master\_seed})$$
2. **Domain-Addressed Stream Derivation:**
   Construct `domain_tag_ascii || 0x00 || scope_bytes || encode_u32_le(sample_ordinal)`, compute `d = blake3_keyed_hash(WorldKey, buffer)`, and extract `PhiloxKey k = { u32_le(d[0..4]), u32_le(d[4..8]) }` and `PhiloxCounter c = { u32_le(d[8..12]), u32_le(d[12..16]), u32_le(d[16..20]), u32_le(d[20..24]) }`.
3. **Exact `philox4x32_10(c, k)` Bijection:**
   ```cpp
   constexpr std::array<std::uint32_t, 4> philox4x32_10(
       std::array<std::uint32_t, 4> c, std::array<std::uint32_t, 2> k) noexcept
   {
       for (int r = 0; r < 10; ++r) {
           if (r > 0) { k[0] += 0x9E3779B9u; k[1] += 0xBB67AE85u; }
           const std::uint64_t p0 = static_cast<std::uint64_t>(c[0]) * 0xD2511F53ull;
           const std::uint64_t p1 = static_cast<std::uint64_t>(c[2]) * 0xCD9E8D57ull;
           const auto hi0 = static_cast<std::uint32_t>(p0 >> 32), lo0 = static_cast<std::uint32_t>(p0);
           const auto hi1 = static_cast<std::uint32_t>(p1 >> 32), lo1 = static_cast<std::uint32_t>(p1);
           c = { hi1 ^ c[1] ^ k[0], lo1, hi0 ^ c[3] ^ k[1], lo0 };
       }
       return c;
   }
   ```
   - **Known-Answer Vector:** `philox4x32_10({0,0,0,0}, {0,0}) == {0x6627E8D5u, 0xE169C58Du, 0xBC57AC4Cu, 0x9B00DBD8u}`.
4. **Single-Formula Canonical Sampling Bijections:**
   - **128-Bit Counter Carry (`increment_philox_counter`):** Increment `c[0]`; if `c[0] == 0`, increment `c[1]`; if `c[1] == 0`, increment `c[2]`; if `c[2] == 0`, increment `c[3]`.
   - **`uniform_int(bound, c, k)` ($bound > 0$):** Always consumes at least one Philox block (`w = philox4x32_10(c, k)` followed by `increment_philox_counter(c)`). For `bound == 1`, consumes 1 block, advances `c` by 1, and returns `0`. For `bound > 1`, forms `x = uint64_t(w[0]) | (uint64_t(w[1]) << 32)`, computes 128-bit `(hi, lo) = x * uint64_t(bound)`, threshold `t = (0ull - uint64_t(bound)) % uint64_t(bound)`; while `lo < t`, draws the next block at `c` and increments `c` again; returns `uint32_t(hi)` with `c` positioned immediately after the accepted block.
   - **`bernoulli(UnitRatioU16 p, block)`:** Pure function over caller-supplied `block` (does not mutate any counter). If `p.raw == 0` return `false`; if `p.raw == 65535` return `true`; else return `((static_cast<std::uint64_t>(block[0]) * 65535ull) >> 32) < static_cast<std::uint64_t>(p.raw)` (**strict single canonical formula**).

## 3.6 Exact Power-of-Two Unbounded 3D Spatial Hierarchy & Origin Rebasing

Every spatial unit in ISLWE is an exact integer power of two in millimetres, guaranteeing **zero fractional remainders** across voxels, bricks, Surface Nets cells, 3D chunks, cells, and planetary macro-provinces:

```cpp
inline constexpr std::int32_t kBrickVoxelMm       = 128;             // 2^7  mm (0.128 m)
inline constexpr std::int32_t kSurfaceNetCellMm   = 1'024;           // 2^10 mm (1.024 m = 32^3 per chunk)
inline constexpr std::int32_t kBrickExtentMm      = 2'048;           // 2^11 mm (2.048 m = 16^3 voxels)
inline constexpr std::int32_t kChunkExtentMm      = 32'768;          // 2^15 mm (32.768 m = 16^3 bricks)
inline constexpr std::int32_t kCellExtentMm       = 65'536;          // 2^16 mm (65.536 m = 2^3 chunks)
inline constexpr std::int32_t kChunksPerMacroAxis = 32'768;          // 2^15 chunks per macro axis
inline constexpr std::int32_t kCellsPerMacroAxis  = 16'384;          // 2^14 cells per macro axis
inline constexpr std::int64_t kMacroExtentMm      = 1'073'741'824LL; // 2^30 mm (~1,073.74 km province)

struct MacroCoord       { std::int64_t x{}, y{}, z{}; }; // Unbounded signed 64-bit 3D macro-grid
struct ChunkCoord3D     { std::int64_t x{}, y{}, z{}; }; // Unbounded signed 64-bit 3D chunk lattice
struct CellCoord        { std::int32_t x{}, y{}, z{}; }; // Canonical range [0, 16384)
struct LocalMillimeters { std::int32_t x{}, y{}, z{}; }; // Canonical range [0, 65536)
struct WorldPosition    { MacroCoord macro; CellCoord cell; LocalMillimeters local_mm; };
```

- **Normalization (`normalize_world_position`):** For each axis $a \in \{x, y, z\}$:
  `carry_cell = floor_div(local_mm.a, 65536)`, `out.local_mm.a = floor_mod(local_mm.a, 65536)`, `tot_cell = checked_add(cell.a, carry_cell)`, `carry_macro = floor_div(tot_cell, 16384)`, `out.cell.a = floor_mod(tot_cell, 16384)`, `out.macro.a = checked_add(macro.a, carry_macro)`.
- **Exact Integer `chunk_to_world_center(MacroCoord m_base, ChunkCoord3D c)` & Origin Rebasing (`rebase_origin_mm`):**
  For each axis $a \in \{x, y, z\}$, `cell_a = floor_div(c.a, 2LL)`, `half_a = floor_mod(c.a, 2LL)`, `local_a = int32_t(half_a * 32768LL + 16384LL)`, normalized via `normalize_world_position`. Zero floating-point or `<cmath>` operations occur. `rebase_origin_mm(origin, target)` computes exact signed 64-bit millimetre delta `target - origin` (failing closed on overflow if macro distance exceeds $\pm 2^{33}$ provinces) for bounded observer-window rendering (see §15.3 for live 3D chunk-origin rebasing).

## 3.7 Multi-Scale 3D Lattice Noise, Worley Cellular Fields, and Exact Predicates

1. **3D Gradient, Value & Analytical-Derivative Noise (`Q16.16`):**
   - Lattice indices $i_a = \operatorname{floor\_div}(a, W_{\text{mm}})$, fractional $u_a = \lfloor \operatorname{floor\_mod}(a, W_{\text{mm}}) \cdot 65536 / W_{\text{mm}} \rfloor$.
   - **Lattice Hash (`lattice_hash`):** Keyed `PhiloxKey pk = derive_philox_stream(key, "ISLWE/NOISE", salt)` evaluated with 128-bit counter `{ uint32(ix), uint32(iy), uint32(iz), uint32((ux>>32) ^ ((uy>>32)*0x85EBCA6Bu) ^ ((uz>>32)*0xC2B2AE35u)) }`.
   - Quintic $C^2$ fade $s(u) = u^3(6u^2 - 15u + 10)$ and analytical derivative $s'(u) = 30u^2(u - 1)^2$ in `Q16.16`.
   - **`grad_noise3_q16`:** Selects among 12 cube-edge gradient vectors `{ (±1,±1,0), (±1,0,±1), (0,±1,±1) }` by `h[0] % 12`, returning `{ value_q16, dx_q16, dy_q16, dz_q16 }`.
   - **`value_noise3_q16`:** Maps `h[0]` to `clamp(int64(h[0] >> 15) - 65536, -65536, +65536)` at the 8 cell corners and trilinearly interpolates with `s(u)`.
   - **`fbm_gradient_noise3`:** Sums $k = \operatorname{clamp}(\text{octaves}, 1, 8)$ octaves with lacunarity `2` (`wave = max(1, wave >> 1)`), per-octave salt `salt + i * 7919u`, default `persistence_q16 = 32768`, normalized by `div_q16(sum, norm)`.
   - **3D Worley Cellular Noise (`worley3_q16`):** Jitters one feature point per neighbor in $[-1, +1]^3$ strictly into `[8192, 57344]` (`[0.125, 0.875]` cell: `8192 + ((h[axis] >> 16) * 49152) / 65536`), returning `{ f1_q16 = isqrt64(best1_sq), f2_minus_f1_q16, cell_hash = h[3] }` for hexagonal basalt jointing, fault breccia clasts, and alligator-cracked crusts. Deterministic known-answer continuity & derivative vectors for all four evaluators are verified in Gate 1 (§20.1).
2. **Exact Integer Orientation Predicates (`orient2d_mm`, `orient3d_mm`):**
   - `orient2d_mm(A, B, C)` computes exact `WideInt128` determinant $(B_x - A_x)(C_y - A_y) - (B_y - A_y)(C_x - A_x)$ returning $\{-1, 0, +1\}$.
   - `orient3d_mm(A, B, C, D)` computes the exact $3 \times 3$ determinant in 4-limb signed 256-bit integer arithmetic (`int64[4]`) with zero floating-point roundoff.

## 3.8 UTF-8 Validation, Canonical JSON, and Quality-Tier Config Stack (`islwe_config`)

1. **Strict UTF-8 Validation (`utf8_is_well_formed`):** Accepts 1-byte (`0x00..0x7F`), 2-byte (`0xC2..0xDF`, trail `0x80..0xBF`), 3-byte (`0xE0` with first trail `0xA0..0xBF`; `0xED` with first trail `0x80..0x9F` rejecting UTF-16 surrogates `U+D800..U+DFFF`; `0xE1..0xEC, 0xEE..0xEF` with trails `0x80..0xBF`), and 4-byte (`0xF0` with first trail `0x90..0xBF`; `0xF1..0xF3` with `0x80..0xBF`; `0xF4` with first trail `0x80..0x8F` rejecting `> U+10FFFF`). All overlong, truncated, or lone-continuation byte sequences `MUST` fail closed.
2. **Canonical JSON (`JsonValue::to_canonical_json` & `parse_json`):** Zero insignificant whitespace, object keys sorted strictly by raw UTF-8 byte lexicographic order, base-10 signed 64-bit integers without `+` or leading zeros (floating-point literals, duplicate object keys, and trailing tokens rejected by `parse_json`), and minimal string escapes: escape only `\"`, `\\`, `\b`, `\f`, `\n`, `\r`, `\t`, and lowercase `\u00xx` for remaining control bytes `0x00..0x1F` (never escape `/` or valid UTF-8 code points `>= 0x20`).
3. **Disjoint Configuration Hashes:** Partitioned into `Identity` $\to$ `identity_hash`, `Gameplay` (+ `Identity`) $\to$ `gameplay_hash`, and `Presentation` $\to$ `presentation_hash`. Calling `apply_quality_tier(stack, Low|Medium|High|Ultra)` `MUST` mutate **only** `presentation_hash` and leave `identity_hash` and `gameplay_hash` bit-identical.

---

# Part 4 — True 3D Volumetric Signed Distance Fields (SDF), Sparse Bricks, and 6-Face Watertight Dual-Feature Surface Extraction

## 4.1 Coordinate Frame, Sign Convention, and Scoped 3D Volumetric Floor Rule

- **Coordinate Frame:** Right-handed Cartesian space ($+X$ East, $-X$ West, $+Y$ Up/Zenith, $-Y$ Down/Abyssal Crustal Depth, $+Z$ South, $-Z$ North; camera forward at `yaw = 0, pitch = 0` is $(0, 0, -1)$).
- **Signed Distance Sign Convention:**
  - $d(\mathbf{p}) < 0$: **Open Traversable Subterranean Void / Fluid-Accessible Space**.
  - $d(\mathbf{p}) = 0$: **Rock / Masonry / Floor / Ceiling Isosurface**.
  - $d(\mathbf{p}) > 0$: **Solid Host Rock / Masonry**.
- **Critical True-3D Scoped Floor Rule (No Global Half-Space Sealing):**
  - Uncarved background space across all $\mathbb{R}^3$ initializes to solid host rock $d_{\text{bg}}(\mathbf{p}) = +d_{\max}$ (`+16,384 mm`).
  - Walkable flat, terraced, or stream-incised floors `MUST` be applied **locally inside each individual chamber or horizontal passage primitive** BEFORE uniting into the global void field:
    $$d_{\text{chamber}}(\mathbf{p}) = \max\!\left(d_{\text{shell}}(\mathbf{p}),\; y_{\text{local\_floor}}(p_x, p_z) - p_y\right)$$
    Because $d_{\text{shell}}(\mathbf{p}) > 0$ outside that chamber's bounded 3D ellipsoid/box, uniting $\min(d_{\text{world}}, d_{\text{chamber}}(\mathbf{p}))$ flattens **only** that chamber's floor while leaving all deeper chunks $(c_x, c_y - k, c_z)$ completely unsealed!
  - **Vertical Shafts, Vadose Pitch Series, Winzes, and Hoist Shafts** evaluate $d_{\text{shaft}}(\mathbf{p})$ without a floor plane and unite via $\operatorname{smin}(d_{\text{world}}, d_{\text{shaft}}(\mathbf{p}), k)$ **after** local chamber floor cuts, punching uninterrupted vertical openings cleanly through chamber floors and ceilings across adjacent $c_y$ layers!

## 4.2 Authoritative `SdfGraph` DAG and Conservative Pruning (`islwe_geometry`)

1. **Primitive Nodes:** `Plane`, `Sphere`, `Box`, `Ellipsoid`, `Capsule` (linearly interpolated endpoint radii), `Torus`, `HexPrism` (columnar basalt & hexagonal crystals), and `SweepOp` (3D cubic B-spline centerline with cross-section profile `PhreaticTube`, `Keyhole`, `Canyon`, `LavaTube`, `AngularFracture`, or `AshlarVault`).
   - **Mandatory `SweepSegFrame` Precomputation:** `add_sweep()` `MUST` precompute per-segment parallel-transport frames `{ Vec3Mm tan, nrm, bin; int64_t seg_len_mm; AabbMm seg_bounds; }` at graph construction time—`evaluate()` `MUST NEVER` allocate heap memory or recompute orthonormal frames per sample!
2. **Combinators & Conservative AABB Lower-Bound Pruning:**
   - `UnionOp(A, B)` ($\min(d_A, d_B)$): Each node stores a conservative `AabbMm` enclosing its negative/influence region. If Euclidean/Manhattan point-to-AABB distance to child `B` exceeds `best_d` from child `A`, child `B` `MUST` be skipped without traversal (preserving bit-identical output at $>100\times$ speed).
   - `IntersectOp` ($\max$), `SubtractOp` ($\max(d_A, -d_B)$), `SmoothMin` ($\operatorname{smin}(a,b,k)$), `ChamferMin` ($\min(\min(a,b), (a + b - k)\sqrt{1/2})$ for chiseled ashlar & crystal facets), and `WarpOp`.

## 4.3 Sparse Volumetric Page Table (`16 × 16 × 16` Bricks of `128 mm` Voxels)

Each $32.768\text{ m}$ 3D chunk partitions into a $16 \times 16 \times 16$ table of `2,048 mm` bricks, each holding $16^3 = 4{,}096$ voxels of `128 mm` (`int16_t dist_mm` + `uint16_t mat_id`). Unmodified bricks store zero-allocation tags (`HomogeneousSolid`, `HomogeneousVoid`, `ProceduralImplicit`). Dynamic gameplay mining, tunnel boring, roof collapse talus, chalk wall blazes, and masonry placement append ordered `SdfEditDelta` records to channel `Dcal` and materialize only touched bricks.

## 4.4 6-Face Haloed QEF-Regularized Dual-Feature Surface Nets (`extract_chunk_surface`)

To extract a 100% watertight, strictly 2-manifold, crack-free 3D mesh across all 6 faces (`±X, ±Y, ±Z`) of chunk $(c_x, c_y, c_z)$ covering $[\mathbf{O}, \mathbf{O} + 32{,}768\text{ mm})^3$ at `LOD0` ($N = 32$ cells/axis, $\Delta = 1{,}024\text{ mm} = 1.024\text{ m}$ exact; `LOD1` uses $N = 16, \Delta = 2{,}048\text{ mm}$; `LOD2` uses $N = 8, \Delta = 4{,}096\text{ mm}$):

1. **Full 3D 2-Cell Border Halo (`37 × 37 × 37` Corner Lattice at `LOD0`, `21³` at `LOD1`, `13³` at `LOD2`):**
   - Sample $f(\mathbf{p})$ on corners $(i, j, k) \in [0, N + 4]^3$ ($C = N + 5$) at exact global integer millimetre positions:
     $$\mathbf{p}_{i,j,k} = \mathbf{O} + \big((i - 2)\Delta,\; (j - 2)\Delta,\; (k - 2)\Delta\big)$$
   - Because $f(\mathbf{p})$ evaluates across the $3 \times 3 \times 3$ neighbor `ChunkPlan`s using identical global coordinates, border samples and cell-local trilinear central-difference gradients (`sample_grid_rel`, `grad_grid_rel` at offset `h = 0.45` grid units) on all 6 faces, 12 edges, and 8 corners match adjacent chunks **bit-for-bit (0 ULP)**.
2. **Hermite QEF-Regularized Dual Vertex Placement, Exact Bilinear Asymptotic Decider & Lattice Gradients:**
   - For each active cell $(x, y, z) \in [0, N + 1]^3$ ($0 < \text{mask} < 255$):
     - Compute linear root crossings $\mathbf{p}_e$ and cell-local lattice central-difference unit gradients $\mathbf{g}_e = \operatorname{normalize}(\nabla_{\text{grid}} f(\mathbf{p}_e))$ across all sign-changing cube edges $e \in E$.
     - Whenever a cube sign mask may split into multiple edge components or contains a checkerboard saddle face (`4` sign-changing edges on any face), resolve each checkerboard face using the exact bilinear **Asymptotic Decider** (`prod_02 = double(d00)*double(d11)` vs. `prod_13 = double(d10)*double(d01)`, symmetric across all 8 face symmetries) to partition active edges into disjoint topological components and emit one dual vertex per component.
     - For each component, compute mass point $\bar{\mathbf{p}} = \frac{1}{|E_c|}\sum_{e \in E_c} \mathbf{p}_e$. When normal variance $1 - \|\frac{1}{|E_c|}\sum_e \mathbf{g}_e\|_2 > 0.12$ (`LOD0`/`LOD1`), execute 4 deterministic Tikhonov-regularized Jacobi steps minimizing $\sum_{e \in E_c} (\mathbf{g}_e \cdot (\mathbf{v} - \mathbf{p}_e))^2 + \lambda \|\mathbf{v} - \bar{\mathbf{p}}\|_2^2$ ($\lambda = 0.08$), clamped to `[0, delta_m]^3` and snapped to exact integer millimetres inside `[2 mm, delta_mm - 2 mm]^3` so distinct cells never collapse onto shared corners while shared chunk halo cells stay 0-ULP identical.
     - Compute smooth inward-pointing vertex normal $\mathbf{n}(\mathbf{v}) = -\nabla_{\text{grid}} f(\mathbf{v}) / \max(\|\nabla_{\text{grid}} f(\mathbf{v})\|_2, 10^{-5})$ (pointing into the $f < 0$ void!) and 4-ray hemispherical lattice SDF ambient occlusion $ao \in [0.18, 1.0]$.
3. **Asymptotic-Decider Quad Ownership, Saddle-Pinch Resolution & Coherent Triangulation:**
   - For ultra-rare saddle-through-saddle checkerboard faces where both adjacent cells reconnect both face contours (`vA1 == vA2 && vB1 == vB2`), insert two distinct face-contour midpoint vertices (`vF1`, `vF2`) and fan affected dual quads from a unique quad-center vertex so every interior edge across single chunks and welded 27-chunk neighborhoods is **strictly 2-manifold (`0` non-manifold edges)**.
   - Iterate owned grid edges $(x, y, z) \in [1, N]^3$ on `LOD0` (0-overlap exact partition) and `[1, N + 1]^3` on `LOD1`/`LOD2` (1-cell coarse overlap):
     - **+X edge** $(x,y,z) \to (x+1,y,z)$: emit quad `(x, y-1, z-1), (x, y, z-1), (x, y, z), (x, y-1, z)`.
     - **+Y edge** $(x,y,z) \to (x,y+1,z)$: emit quad `(x-1, y, z-1), (x-1, y, z), (x, y, z), (x, y, z-1)`.
     - **+Z edge** $(x,y,z) \to (x,y,z+1)$: emit quad `(x-1, y-1, z), (x, y-1, z), (x, y, z), (x-1, y, z)`.
   - Orient winding toward the $f < 0$ endpoint and split along the normal-coherent diagonal (`dot(n0, n2) >= dot(n1, n3)` with exact 256-bit `orient3d_mm` tie-breaker when `|d02 - d13| < 0.05`).
4. **Two-Tier Hierarchical Interior Cell Culling & Inter-LOD Flange Skirts:**
   - Strictly interior corner lattices (`[7, C - 8]^3` on `LOD0` and `[6, C - 7]^3` on `LOD0`/`LOD1`) probe `4 × 4 × 4` (`macro_skip_d = 4.95 * delta_m + 1.10`) and `2 × 2 × 2` (`interior_skip_d = 2.68 * delta_m + 0.62`) block centers first, pruning deep solid rock and open cavern air while directly evaluating every outer seam/halo skin cell (`[0..4]` and `[C - 5..C - 1]`) so all 6 boundary halo faces stay bit-for-bit identical across adjacent chunks. `LOD1`/`LOD2` extend one coarse cell past chunk bounds (`[1, N + 1]^3`) and emit `1.05 * delta_m` rock-inward boundary flange skirts sealing coarse-to-fine LOD transitions.

---

# Part 5 — Typed World State Channels and Multi-Scale Causal Architecture (`islwe_world`)

## 5.1 Typed Channel Registry

All world state `MUST` reside in 20 strongly typed channels owned by `islwe::world::World`:

| Symbol | Channel Name | Scope | State Class | Contents |
|---|---|---|---|---|
| `Omega` | World Context | Global | Authoritative | `WorldId`, `Seed128`, `WorldKey`, rule preset, `WorldTime` tick |
| `Gcal` | Geology & Crust | Macro / Cell | Derivable | 12-unit stratigraphy, 6 depth regimes, `IntrusionSample`, dipping `FaultRecord`, magnetic/piezo fields, 6-model `OreSample` |
| `Phi` | Implicit Fields | Chunk 3D | Derivable | Composed 3D `WorldSdf` layers (`geology`, `natural_void`, `constructed_void`, `water_surface`) |
| `Gamma` | Topology Graphs | Region / Chunk | Derivable | 3D `CaveSkeleton`, $\mathbb{Z}^3$ `PortalGraph`, $G_{\text{walk}}$, $G_{\text{traverse}}$, $G_{\text{fluid}}$ |
| `Hcal` | Hydro, Surge & Gas | Basin / Chamber | Authoritative | `HydroGraph` (`mL`, `pH`), local `FlashFloodGrid`, dive `silt_turbidity`, 3-zone gases (`µmol`), barometric/chimney wind |
| `V` | Sparse Volumes | $16^3$ Brick | Reconstructible | Modified `128 mm` SDF bricks & local fluid/gas/soot occupancy caches |
| `Dcal` | Persistent Deltas | Chunk / Object | Irreversible | Ordered `SdfEditDelta`s (mining, talus collapse, sluice/door/piton/guideline/chalk-blaze states) |
| `A` | Spatial Anchors | Region / Chunk | Authoritative | Exclusive 3D `AabbMm` reservations preventing dungeon/mine/aqueduct overlap |
| `E` | Realized Entities | Chunk / Global | Authoritative | Active NPCs, troglomorphic fauna, minecarts, hoist cages, items, guideline reels, player |
| `Theta` | Event History | Global Append | Irreversible | Immutable causal event log (`WorldEvent` + unbroken `ProvenanceRecord` artifact chains) |
| `Kappa` | Epistemic Lore | Agent / Faction | Authoritative | `BeliefRecord`s, `RumorPacket`s, NPC-authored `ParchmentMap` items, survey logs, inscriptions |
| `Lambda` | Deep Ecology | Region / Chunk | Authoritative | Chemosynthetic/serpentinization/radiolytic/detrital flux, 12-species biomass (`mg`), mycelial web |
| `Xi` | Conserved Economy | Hold / Route | Authoritative | 18 conserved goods (`g`), 12 gram-balanced recipes, market books, physical caravans |
| `Sigma` | Social & Factions | Faction / Agent | Authoritative | 3 cultural grammars, guild charters, rescue expeditions, light/sound/scent AI |
| `Rho` | Stress & Decay | Chunk / Span | Authoritative | Hoek-Brown GSI roof safety factor, rockburst hoop stress, shoring rot, fire, AMD corrosion |
| `N` | 3D Navigation | Region / Chunk | Derivable | $\mathbb{Z}^3$ portal routing graph + local 3D walk/climb/swim/dive voxel tiles |
| `M` | Surface State | Chunk / Surface | Derivable | Wetness, yellowboy ochre crust, soot, oxidation, calcite flowstone sheen, wear |
| `Psi` | Cavern Acoustics | Region / Local | Presentation | Sabine $\text{RT}_{60}$, 8-line Hadamard FDN state, portal diffraction loss, echolocation & drumminess |
| `S` | Cultural Style | Region / Faction | Derivable | Masonry motifs, musical mode/Euclidean meter, phonotactic naming grammars |
| `Rcal` | Realization Index | Global / Region | Authoritative | Tier (`R0`–`R4`) and conserved stock summaries of every 3D region and cohort |

- **Authoritative vs. Deterministically Reconstructible Channels (`compute_authoritative_hash` & `WLD4`):** All 20 typed channels are mandatory members of `World`. The 12 `Authoritative` / `Irreversible` channels (`Omega`, `Hcal` [chambers, conduits, `FlashFloodGrid`, `SpatialGasGrid`, scent plumes], `Dcal` [ordered `sdf_edits`, `shoring_posts`, sluice/door/guideline/stela/piton states], `A`, `E`, `Theta` [events + `ProvenanceRecord`], `Kappa` [beliefs, rumors, faction knowledge, maps], `Lambda` [regions + conservation ledger], `Xi` [holds, recipes, caravans, active jobs], `Sigma` [factions, charters, expeditions], `Rho` [spans, fault strain, active fires], `Rcal`) are serialized in `WLD4` checkpoints and covered by `World::compute_authoritative_hash()`. The 8 `Derivable` / `Reconstructible` / `Presentation` channels (`Gcal`, `Phi`, `Gamma`, `V`, `N`, `M`, `Psi`, `S`) are populated on chunk streaming (`sync_chunk_to_world`), deterministically reconstructible from `WorldKey` and authoritative state (verified by drop-and-rebuild parity in Gate 6), and safely droppable from `.islwe` archives via `drop_derivable_caches()` without altering `world_checkpoint_hash`.

## 5.2 Deterministic Concurrent Proposal & Tick Barrier Protocol

Worker threads (`JobSystem::parallel_for_deterministic`, with caller-thread work stealing and work-granularity thresholds: `>= 2` items/grids so multi-threaded execution exercises concurrency even on small worlds) evaluate immutable tick snapshots in parallel under `ScopedDeterministicFp` using per-index scratch buffers (`evals[i]`) and emit `StateProposal { StableId proposer_id, StableId scope_id, uint32_t priority, uint64_t sequence, bool exclusive, AabbMm conflict_aabb, std::string payload }`. At the tick barrier (`world::resolve_proposals_deterministic`):
1. Stable-sort all proposals strictly by `(priority DESC, proposer_id ASC, sequence ASC)`.
2. Accept each proposal whose `conflict_aabb` does not intersect an already-accepted `exclusive` reservation (rejecting both conflicting exclusive and non-exclusive overlaps against accepted exclusive bounds); record deterministic conflict telemetry (`Rho.last_tick_accepted_proposals`, `Rho.last_tick_rejected_proposals`).
3. Commit accepted proposals to authoritative channels in deterministic sorted order and advance `Omega.now`, guaranteeing bit-identical world hashes across `1` to `N` worker threads (`1T == NT`).

---

# Part 6 — Causal 3D Geology, 12-Unit Stratigraphy, 6 Crustal Depth Regimes, Magmatic Intrusions, Dipping Faults, Magnetite/Piezoelectric Geochemistry, and 6-Model Ore Genesis

## 6.1 3D Voronoi Tectonic Provinces & 6 Crustal Depth Regimes (`islwe_generation::geology`)

1. **3D Jittered Voronoi Tectonic Provinces:**
   Each `MacroCoord` ($1{,}073.74\text{ km}$ cube) generates one Philox-jittered tectonic site $\mathbf{s}(M) = M \cdot E_{\text{macro}} + (\frac{1}{4}E_{\text{macro}} + \text{jitter}_{x,y,z})$. Querying the $3 \times 3 \times 3 = 27$ neighboring `MacroCoord` cells via exact `WideInt128` squared Euclidean distance yields `ProvinceSample { ProvinceId id, LithologyClass {CratonicShield, CarbonateKarstBasin, EvaporiteCoalRift, VolcanicArc}, uint8_t fabric_axis, int32_t geothermal_grad_mK_per_m [22..65], uint64_t province_age_yr }`.
2. **Six Vertical Crustal Depth Regimes (Driven by Global Depth $Z_{\text{depth}} = -Y$; elevations $Y > +200\text{ m}$ clamp into Regime 0):**
   Local temperature evaluates as $T(Y) = 284{,}000 + g_{\text{prov}} \cdot \max(0, \lfloor -Y_{\text{mm}} / 1000 \rfloor) + \Delta T_{\text{plume}}\text{ mK}$ where $g_{\text{prov}} \in [22, 65]\text{ mK/m}$ (`RuleConfig::identity.geothermal_bias_mK_per_m` adds a deterministic bias) and $\Delta T_{\text{plume}}$ is `IntrusionSample::thermal_plume_mK`:
   - **Regime 0 — Epikarst & Vadose Threshold ($Y \ge -180\text{ m}$, typical surface/epikarst up to $+200\text{ m}$):** Percolating meteoric water, organic detritus influx, vertical vadose canyons/shafts, cool cave air ($284\text{–}290\text{ K}$ at typical gradient).
   - **Regime 1 — Epiphreatic Karst & Coal Measures ($Y \in (-180\text{ m}, -650\text{ m}]$):** Fluctuating piezometric water table, keyhole river caves, interbedded anthracite coal seams (`CH4` firedamp), historical delver mines and holds.
   - **Regime 2 — Deep Phreatic & Hypogene Sulfuric Belt ($Y \in (-650\text{ m}, -1{,}800\text{ m}]$):** Pressurized flooded siphon loops, upwelling $\text{H}_2\text{S}$ sulfuric-acid cupola megachambers, halite/gypsum evaporite domes.
   - **Regime 3 — Mesothermal Metamorphic & Skarn Aureole ($Y \in (-1{,}800\text{ m}, -4{,}000\text{ m}]$):** Folded marble/schist, magnetite-copper contact skarns (inducing compass anomalies), giant hydrothermal selenite crystal geodes ($312\text{–}342\text{ K}$ at typical gradient).
   - **Regime 4 — Cratonic High-Stress & Radiolytic Basement ($Y \in (-4{,}000\text{ m}, -7{,}500\text{ m}]$):** Brittle granite, high hoop-stress rockburst spalling, piezoelectric quartz veins, ancient hypersaline radiolytic brines ($\text{H}_2$ + trace radon).
   - **Regime 5 — Abyssal Ultramafic & Magmatic Root ($Y < -7{,}500\text{ m}$):** Serpentinizing peridotite venting abiotic $\text{H}_2$ and $\text{CH}_4$, active basaltic sills, hyperthermophilic lithotrophic vents ($> 355\text{ K}$).

## 6.2 Embedded Reference Catalog of All 12 Canonical `RockUnit`s

| ID | `logical_id` | Density ($\text{kg/m}^3$) | Mohs (`Q16.16`) | $\sigma_{ci}$ (MPa) | Base `GSI` | Porosity (`U16`) | Solubility (`U16`) | Causal Role & Flags |
|---|---|---|---|---|---|---|---|---|
| `1` | `rock.granite` | `2700` | `425984` (6.50) | `140` | `78` | `655` | `150` | `is_intrusion=true, piezo_quartz=true`, rockburst-prone at depth |
| `2` | `rock.limestone` | `2600` | `196608` (3.00) | `55` | `68` | `5243` | `42000` | `soluble_for_karst=true, stratiform_host=true, fossil_bearing=true` |
| `3` | `rock.shale` | `2400` | `196608` (3.00) | `28` | `42` | `8500` | `800` | Low-GSI aquitard; roof-collapse talus prone |
| `4` | `rock.sandstone` | `2320` | `262144` (4.00) | `48` | `64` | `16500` | `1400` | `sediment_host=true`, permeable aquifer reservoir |
| `5` | `rock.organic_mudstone` | `2150` | `131072` (2.00) | `20` | `38` | `12000` | `400` | `stratiform_host=true`, pyrite/organic-rich |
| `6` | `rock.hydrothermal_skarn` | `2950` | `360448` (5.50) | `110` | `72` | `7500` | `2200` | `magnetic_suscept=true`, contact-metasomatic ore aureole |
| `7` | `rock.basalt` | `2900` | `393216` (6.00) | `130` | `74` | `3200` | `300` | `lava_tube_host=true`, hexagonal columnar jointing |
| `8` | `rock.dolostone` | `2840` | `245760` (3.75) | `75` | `70` | `6200` | `26000` | `soluble_for_karst=true, stratiform_host=true` |
| `9` | `rock.evaporite_gypsum` | `2300` | `131072` (2.00) | `18` | `50` | `4000` | `62000` | `soluble_for_karst=true`, hyper-soluble karst & giant selenite geodes |
| `10` | `rock.anthracite_coal` | `1550` | `147456` (2.25) | `16` | `36` | `9500` | `200` | `combustible_seam=true`, adsorbed `CH4` firedamp source |
| `11` | `rock.marble_schist` | `2750` | `262144` (4.00) | `95` | `75` | `1400` | `18000` | `soluble_for_karst=true`, metamorphic contact/deep sanctum stone |
| `12` | `rock.peridotite_serpentinite` | `3100` | `327680` (5.00) | `115` | `62` | `2800` | `500` | `magnetic_suscept=true, h2_serpentinizing=true` |

## 6.3 3D Folded Stratigraphy, Magmatic Intrusions (`sample_intrusion`), Dipping Faults, and Geophysical Anomalies

1. **Magmatic Pluton Stocks & Feeder Dikes (`sample_intrusion`):**
   - Every $16 \times 16 \times 16$-cell block (`1,048.576 m` cube) hashes `(WorldKey, "ISLWE/GEO/PLUTON", block_coord)` to place an optional 3D ellipsoidal stock (`Granite` `1` or `Basalt` `7`, radii $120\text{–}420\text{ m}$) and $1\text{–}3$ radial planar dikes (`thickness 1.8–6.0 m`).
   - Points inside the stock return the intrusive `RockUnit` (`is_intrusion = true`). Points within `kContactAureoleMm = 85,000` ($85\text{ m}$ around local stocks, or $25\text{ km}$ around macro batholith cores) set `in_contact_aureole = true`, thermally metamorphosing carbonate beds into `Hydrothermal Skarn` (`6`) or `Marble` (`11`)!
2. **Dipping Faults, Riedel Breccia Halos, and Folded Horizons (`sample_stratum`):**
   - Faults are tiled on a macro-continuous `2,097.152 m` grid (`kFaultGridMm = 2,097,152`, `512` exact tiles per macro province, 2 candidate slots/tile) anchored vertically at `-3.8 km` (`7 × 7` tile neighborhood search guaranteeing zero tile-boundary discontinuities across all 6 crustal depth regimes). Each fault carries horizontal strike normal $\mathbf{n}_s$, realistic dip angle $\delta \in [48^\circ, 78^\circ]$ (`dip_q16`), oblique slip throw `slip_mm` $\in [8{,}000, 32{,}000]\text{ mm}$, and a **fault-core gouge & Riedel breccia halo** of half-width $w_{\text{dmg}} = \max(1{,}500\text{ mm}, \lfloor 0.08 \cdot \text{slip\_mm} \rfloor)$ where `GSI` decreases by $-25$ and hydraulic permeability increases $10\times$.
   - Hanging-wall coordinates unfault along both horizontal and vertical components of the dipping plane before evaluating 3D folded stratigraphic horizons $y_{\text{base}}(x, z) = y_{\text{prov}} + \operatorname{tilt}(x, z) + \operatorname{fold}(x, z) + \operatorname{fbm}(x, z)$ where $y_{\text{prov}}$ is `ProvinceSample::datum_y_mm` ($\in [-18\text{ m}, +18\text{ m}]$), `fold` is a `68 m`-amplitude sinusoidal wave along strike (`wavelength ≈ 3.8 km`, `phase = floor_div((3x + 2z) * 32, 1000)`), and `fbm` adds 3-octave `fbm_gradient_noise3` (`262.144 m` base wavelength, `42 m` amplitude, combined relief up to `110 m`), so horizontal movement (`cy = const`) naturally crosses tilted formations while vertical movement (`cy` varying) traverses the full crustal column!
3. **Episodic Micro-Seismicity, Piezoelectric Flashes, and Magnetite Compass Anomalies:**
   - Faults accumulate tectonic shear strain over `WorldTime`; crossing threshold emits a deterministic `MicroTremor` in $\Theta$, propagating sub-bass rumble through `Psi`, testing marginal `SF < 1.08` spans in `Rho`, and triggering transient **piezoelectric luminescence flashes** along exposed quartz-rich granite/vein walls!
   - Magnetite-bearing bodies (`rock.hydrothermal_skarn`, `rock.peridotite_serpentinite`) induce a deterministic dipole magnetic anomaly $\mathbf{B}_{\text{anom}}(\mathbf{p}) \propto r^{-3}$, deflecting handheld magnetic compass needles by $\Delta \psi_{\text{mag}} \in [-65^\circ, +65^\circ]$ so players and NPC surveyors rely on chalk blazes, gyroscopic transits, or acoustic bearings near skarns!

## 6.4 Causal 6-Model Ore & Coal Seam Dispatcher (`dispatch_ore`)

Ore bodies `MUST NEVER` spawn without host-rock and structural causality:
1. **`mineral.hydrothermal_vein` (`Au-Ag-Quartz-Chalcopyrite`, `1,200–18,000 ppm`):** Requires `dist_to_fault_mm <= w_dmg && fault.aperture_mm > 120 && fracture.accepted`.
2. **`mineral.contact_skarn` (`Cu-W-Magnetite`, `2,500–24,000 ppm`):** Requires `in_contact_aureole && !rock.is_intrusion && (rock == Limestone || rock == Dolostone || rock == HydrothermalSkarn)`.
3. **`mineral.bedded_sulfide` (`Pyrite-Sphalerite-Galena`, `3,000–16,000 ppm`):** Requires `rock.stratiform_host == true` and syngenetic basin horizon; oxidizes in oxygenated water to generate Acid Mine Drainage.
4. **`mineral.karst_precipitate` (`Fluorite-Barite-Amethyst`, `1,500–12,000 ppm`):** Requires `rock.soluble_for_karst == true` and hydrothermal fluid mixing interface.
5. **`mineral.placer_heavy` (`Cassiterite-NativeGold`, `800–6,500 ppm`):** Requires `rock == Sandstone` or low-velocity point-bar traps along active underground riverbeds.
6. **`mineral.coal_seam_measure` (`Anthracite + Adsorbed CH4`, `100,000–650,000 ppm`):** Interbedded between `Shale` and `Sandstone` in Regime 1; desorbs conserved `CH4` firedamp into `Hcal` when mined!

---

# Part 7 — Piezometric Speleogenesis, 3D Topological Weaving, 8-Class Grounded Speleothems, and Proven $\mathbb{Z}^3$ Spanning Portal Lattice

## 7.1 Piezometric Water-Table Speleogenesis (`ALG-CAVE-DISPATCH-v2`)

Each regional watershed basin (smoothly interpolated from `ProvinceSample` elevation + `fbm_gradient_noise3` at `256 m` wavelength) evaluates a continuous `Q16.16` **Piezometric Water-Table Surface** $W(x, z)$ interpolating regional hydraulic head. Cave genesis and passage profiles adapt causally to $\Delta y_w = y - W(x, z)$. When multiple activation conditions overlap, `sample_cave` evaluates in strict deterministic precedence order: `EvaporiteGeode` $>$ `LavaTube` $>$ `HypogeneSulfuric` $>$ soluble karst (`VadoseKarst` / `EpiphreaticKeyhole` / `PhreaticConduit`) $>$ `TalusCollapse` $>$ `TectonicFissure` (returning `causal_cave_present = false` in intact non-soluble unfractured rock):

| `CaveProcess` | Component ID | Causal Activation Condition | Characteristic 3D Morphology & `PassageProfile` |
|---|---|---|---|
| `VadoseKarst` | `ALG-CAVE-VADOSE-v2` | `rock.soluble_for_karst && dy_w > +4.0m` | Tall meandering `Canyon`s + vertical waterfall `PitchShaft`s |
| `EpiphreaticKeyhole` | `ALG-CAVE-KEYHOLE-v2` | `rock.soluble_for_karst && abs(dy_w) <= 4.0m` | Classic `Keyhole` (elliptical phreatic tube + incised floor canyon) |
| `PhreaticConduit` | `ALG-CAVE-PHREATIC-v2` | `rock.soluble_for_karst && dy_w < -4.0m` | Pressurized smooth `PhreaticTube`s, 3D anastomotic loops & siphons |
| `HypogeneSulfuric` | `ALG-CAVE-HYPOGENE-v2` | `dy_w < -12.0m && H2S_upwelling` | Colossal cupola `MegaChamber`s (up to $64\text{ m}$) + gypsum rinds |
| `EvaporiteGeode` | `ALG-CAVE-SELENITE-v2` | `rock == EvaporiteGypsum && thermal_plume` | Flooded/drained crystal vugs spanned by giant selenite beams |
| `TectonicFissure` | `ALG-CAVE-FISSURE-v2` | `dist_to_fault <= w_dmg || fracture.accepted` | Inclined `AngularFracture` rifts aligned with fault dip $\delta$ |
| `LavaTube` | `ALG-CAVE-LAVA-TUBE-v2` | `rock == Basalt` | Flat-floored `LavaTube` tunnels, stacked braided tubes & cooling benches |
| `TalusCollapse` | `ALG-CAVE-TALUS-v2` | `rock.gsi < 45` (`Shale` / `Mudstone`) | Breakout dome vault above conserved boulder scree floor |

## 7.2 3D `CaveSkeleton` Weaving & Capability Connectivity Graphs

- `CaveSkeleton` synthesizes $12\text{–}36$ `CaveNode`s, uniform clamped cubic B-spline `CaveEdge`s ($B_0(t)=\frac{(1-t)^3}{6}, B_1(t)=\frac{3t^3-6t^2+4}{6}, B_2(t)=\frac{-3t^3+3t^2+3t+1}{6}, B_3(t)=\frac{t^3}{6}$), vertical shafts, and **3D grade-separated overpasses/underpasses** (maintaining $\ge 2.4\text{ m}$ intact rock septum when $|\Delta y| \ge r_{v,1} + r_{v,2} + 2.4\text{ m}$, or merging at an explicit junction node / karst piracy skylight).
- Maintains three capability graphs:
  1. $G_{\text{walk}}$: Upright passages ($\text{width} \ge 0.9\text{ m}, \text{height} \ge 1.8\text{ m}, \text{slope} \le 38^\circ, \text{water} \le 0.6\text{ m}$).
  2. $G_{\text{traverse}}$: Adds crouch/crawl tubes ($\ge 0.68\text{ m}$), climbable shafts/piton pitches, jumpable chasms ($\le 3.2\text{ m}$), and swimmable/divable siphons.
  3. $G_{\text{fluid}}$: All hydraulically, acoustically, and atmospherically open conduits ($\ge 0.10\text{ m}$).

## 7.3 Mathematically Proven Single-Component $\mathbb{Z}^3$ Spanning Portal Lattice (`compute_shared_portal_3d`)

Across the unbounded 3D chunk lattice $(c_x, c_y, c_z) \in \mathbb{Z}^3$ (`axis = 0`: East/West face between $(i_x - 1, i_y, i_z)$ and $(i_x, i_y, i_z)$; `axis = 1`: Up/Down vertical shaft face between $(i_x, i_y - 1, i_z)$ and $(i_x, i_y, i_z)$; `axis = 2`: North/South face between $(i_x, i_y, i_z - 1)$ and $(i_x, i_y, i_z)$), shared boundary portals `MUST` be evaluated purely from `(WorldKey, ix, iy, iz, axis)` so adjacent chunks agree bit-for-bit with zero inter-chunk communication:

```cpp
constexpr bool is_forced_spanning_portal_3d(
    std::int64_t ix, std::int64_t iy, std::int64_t iz, int axis) noexcept
{
    const std::int64_t y_par = floor_mod(iy, 2LL);
    if (axis == 0) { // X-face between lx = ix - 1 and ix on plane iy
        if (iy == 0 && iz == 0 && (ix == 0 || ix == 1)) return true;
        const std::int64_t lx = ix - 1;
        const std::int64_t u  = (lx - iz) + y_par;
        if (floor_mod(u, 2LL) == 0) return true;            // Intra-ribbon meandering step (2m -> 2m+1)
        const std::int64_t m  = floor_div(u, 2LL);
        return floor_mod(lx + iz + 2LL * m + iy, 4LL) == 1; // Inter-ribbon bridge (2m+1 -> 2m+2) for EVERY m & iy!
    }
    if (axis == 2) { // Z-face between tz = iz - 1 and iz on plane iy
        if (iy == 0 && ix == 0 && (iz == 0 || iz == 1)) return true;
        const std::int64_t tz = iz - 1;
        const std::int64_t u  = (ix - tz) + y_par;
        if (floor_mod(u, 2LL) != 0) return true;            // Intra-ribbon meandering step (2m+1 -> 2m)
        const std::int64_t m  = floor_div(u, 2LL);
        return floor_mod(ix + tz + 2LL * m + 3LL * iy, 8LL) == 2; // Secondary cross-ribbon loop
    }
    if (axis == 1) { // Y-face (vertical vadose shaft / stair / winze) between by = iy - 1 and iy
        if (ix == 0 && iz == 0 && (iy == 0 || iy == 1)) return true;
        const std::int64_t by = iy - 1;
        return (floor_mod(ix + 2LL * by, 4LL) == 0) && (floor_mod(iz + 3LL * by, 4LL) == 0);
    }
    return false;
}
```
- Non-forced horizontal faces open with causal probability $p_{\text{horiz}} = 0.40$; non-forced vertical faces open with causal vadose/fault shaft probability $p_{\text{vert}} = 0.16$.
- **Proof of 100% $\mathbb{Z}^3$ & Per-Layer $\mathbb{Z}^2$ Single-Component Connectivity:**
  On every horizontal layer $i_y \in \mathbb{Z}$ (both even and odd!), the intra-ribbon rules partition $\mathbb{Z}^2$ into 2-wide meandering diagonal ribbons $R_m(i_y) = \{(x,z) : \lfloor ((x - z) + (i_y \bmod 2)) / 2 \rfloor = m\}$. For every ribbon $m$, along its $u = 2m + 1$ edge where $l_x - i_z = 2m + 1 - y_{\text{par}}$, the sum $l_x + i_z + 2m + i_y = 2 i_z + 4m + 1 + (i_y - y_{\text{par}})$ is odd and advances by $+2 \pmod 4$ on every consecutive diagonal step, hitting residue $1 \pmod 4$ once every two diagonal periods to bridge $R_m(i_y) \leftrightarrow R_{m+1}(i_y)$ across all $m \in \mathbb{Z}$, while `axis == 2` adds staggered odd-cycle loops every four diagonal periods and `axis == 1` links $(c_x, c_y - 1, c_z) \leftrightarrow (c_x, c_y, c_z)$ once per $4 \times 4$ column—achieving **100% single-component reachability across $\mathbb{Z}^3$ (`1,331 / 1,331` in $[-5,5]^3$ and `121 / 121` on every horizontal plane $c_y \in \mathbb{Z}$ within a 1-chunk collar)** using forced portals alone!

## 7.4 Eight-Class Grounded Speleothem Mineralogy (Zero Floating Geometry)

Every speleothem verifies solid host-rock overburden and buries its root inside positive SDF rock ($f > 0$):
1. **Conical Stalactites & Soda Straws:** Ray-marched upward to ceiling $f(x, y_{\text{ceil}}, z) \ge 0$, overburden verified at $+0.90\text{ m}$, conical root buried $+1.45\text{ m}$ upward into ceiling rock; active tips emit Minnaert water droplets into `Psi`/`Hcal`.
2. **Flared Stalagmites:** Placed directly beneath ceiling drip vectors on dry solid floor clear of walkways, flared base buried $-0.65\text{ m}$ downward into solid floor.
3. **Joined Calcite Columns:** Continuous floor-to-ceiling fluted pillars formed where stalactite and stalagmite meet, contributing structural roof support $S_k$ to `Rho`!
4. **Inclined Ceiling Draperies ("Bacon-Rind" Curtains):** Thin translucent undulating calcite fins swept along inclined ceilings ($15^\circ\text{–}65^\circ$), rendered with subsurface wrap lighting (`sss = 0.45`).
5. **Wet Flowstone Cascades:** Ribbed calcium-carbonate wall sheets below fracture seeps (`mat_id = 7`, `roughness = 0.16`).
6. **Terraced Rimstone Dams (Gours):** Stair-stepped sinusoidal calcite micro-weirs across gentle stream slopes impounding reflective shallow pools.
7. **Capillary Helictites:** Twisting micro-crystalline aragonite/calcite twigs along low-draft fractures.
8. **Giant Hydrothermal Selenite Megacrystals:** Translucent hexagonal gypsum beams up to $11\text{ m}$ long spanning `EvaporiteGeode` chambers (`mat_id = 4`, `sss = 0.65`).

---

# Part 8 — Conserved Hydrology, Local Flash-Flood Surge Waves, 3-Zone Buoyancy Gas Stratification, Safety-Lamp Diagnostics, Barometric Wind, Fire, Acid Mine Drainage, and Hoek-Brown Rock Mechanics

## 8.1 Conserved `HydroGraph`, Siphon Air-Bells, Local Surge Waves, and Acid Mine Drainage (`islwe_generation::hydrology`, `islwe_simulation`)

1. **Exact 128-Bit Chamber Capacity (`sphere_capacity_mL`):**
   For effective cavity radius $r_{\text{mm}} > 0$ and cap $V_{\max} = 4{,}000{,}000{,}000{,}000\text{ mL}$ ($4 \times 10^{12}\text{ mL}$), compute exact `WideInt128` volume:
   $$V_{\text{mL}} = \min\!\left(V_{\max},\; \max\!\left(1,\; \left\lfloor \frac{4189 \cdot r_{\text{mm}}^3}{1{,}000{,}000} \right\rfloor\right)\right)$$
2. **Hydraulic Conductance Edge Models (`HydraulicEdgeModelId`):**
   All heads $H_i, h_{\text{up}}, z_{\text{crest}}$ are integer millimetres (`mm`); conductance coefficients $C_w, C_o, C_p, C_g$ carry units yielding integer flow $Q$ in `mL/s` (`dt_ms` transfer $\Delta V = \lfloor Q \cdot \Delta t_{\text{ms}} / 1000 \rfloor$, clamped to donor stock and receiver headroom), evaluating $\sqrt{|\Delta H|}$ via exact `isqrt64` and $h^{3/2} = \lfloor h \cdot \operatorname{isqrt64}(h) \rfloor$:
   - `FreeSurfaceWeir`: $Q = C_w \cdot \max(0, h_{\text{up}} - z_{\text{crest}})^{3/2}$
   - `SubmergedOrifice` (siphon / phreatic window): $Q = C_o \cdot \operatorname{sgn}(\Delta H)\sqrt{|\Delta H|}$
   - `PressurizedPipe`: $Q = C_p \cdot \operatorname{sgn}(\Delta H)\sqrt{|\Delta H|}$
   - `SluiceGate`: $Q = \lfloor (C_g \cdot \text{aperture\_u16}) / 65535 \rfloor \cdot \operatorname{sgn}(\Delta H)\sqrt{|\Delta H|}$
   where total piezometric head is $H_i = z_i + h_{\text{water},i} + P_{\text{gas},i} / (\rho g)$.
3. **Boyle's-Law Sealed Air-Bells & Millilitre Conservation:**
   - Sealed chambers (`sealed == true && !vented`) track compressible headspace $P_{\text{gas}} = n_{\text{tot}} R T_{\text{mK}} / \max(V_{\text{gross}} - V_{\text{water}}, V_{\text{gas,min}})$, creating pressurized **air-bell pockets** beyond flooded phreatic siphons.
   - Across every tick with zero external boundary source/sink: $\sum_i V_{\text{water},i}(t + \Delta t) \equiv \sum_i V_{\text{water},i}(t)$ **to the exact millilitre**.
### 8.1.4 Coupled Local 2.5D Shallow-Water Surge Waves (`FlashFloodGrid`)
   - Whenever a `SluiceGate` opens, mining breaches an adjacent water-filled chamber ($\Delta h > 0.35\text{ m}$), or an `AquiferFlood` triggers in an `R4` chunk, conserved transfer volume $\Delta V_{\text{mL}}$ injects into a chunk-local `32 × 32` (`1.024 m` cell, area $1.048576\text{ m}^2$) hydrostatic pipe-model shallow-water grid storing exact integer millilitres per cell (`water_mL[x][z]`, `flux_n/s/e/w_mL`):
     - Water cascades visibly down stairs, drifts, and canyons at gravity wave speed $c = \sqrt{g h}$, applying drag impulse $\mathbf{F}_{\text{drag}} = \frac{1}{2}\rho C_d A \|\mathbf{v}_w - \mathbf{v}_e\|(\mathbf{v}_w - \mathbf{v}_e)$ to loose items, crates, and wading characters, extinguishing floor-level flames with steam hiss, and draining conservatively into the receiving `HydroGraph` sump node!
5. **Exothermic Pyrite Acid Mine Drainage (`AMD`):**
   - Oxygenated water contacting exposed `mineral.bedded_sulfide` or `rock.anthracite_coal` oxidizes pyrite ($\text{FeS}_2 + \frac{15}{4}\text{O}_2 + \frac{7}{2}\text{H}_2\text{O} \to \text{Fe(OH)}_3\downarrow + 2\text{H}_2\text{SO}_4 + \Delta H$), lowering `pH_q8` from neutral `1894` (`7.40`) down to `563–1024` (`2.20–4.00`), precipitating rust-ochre `yellowboy` (`SulfurOchreCrust`) onto `M`, releasing exothermic heat into chamber air, and accelerating `Rho` iron rail/portcullis corrosion $6\times$.

## 8.2 Three-Zone Buoyancy Gas Stratification, Safety-Lamp Diagnostics, Barometric Wind, and Fire

### 8.2.1 Three-Zone Vertical Gas Column per Chamber (`gas_umol[3][8]`)
   Each chamber divides its vertical height $H = y_{\text{ceil}} - y_{\text{floor}}$ into three buoyancy-coupled molar zones across species `N2`, `O2`, `CO2` ($44\text{ g/mol}$), `CH4` ($16\text{ g/mol}$), `CO` ($28\text{ g/mol}$), `H2S` ($34\text{ g/mol}$), `RadonTrace`, and `SmokeSpores`:
   - **Zone 0 — Floor Sump ($[y_{\text{floor}}, y_{\text{floor}} + 0.25 H]$):** Pools dense **$\text{CO}_2$ chokedamp**, **$\text{H}_2\text{S}$ stinkdamp**, and heavy **Radon** in unventilated pits and crawlways. Crawling (`eye_mm = 520`) samples Zone 0 directly—so a low crawlway can be hypoxic even while standing air above is breathable.
   - **Zone 1 — Breathable Mid-Column ($[y_{\text{floor}} + 0.25 H, y_{\text{floor}} + 0.78 H]$):** Primary standing breathing and hand-lantern zone.
   - **Zone 2 — Ceiling Dome Crown ($[y_{\text{floor}} + 0.78 H, y_{\text{ceil}}]$):** Pools buoyant **$\text{CH}_4$ firedamp**, warm **$\text{CO}$ whitedamp**, and geothermal steam in roof cupolas and high stopes.
   - Bulk dry-air constituents (`N2` and `O2`) are **explicitly exempt** from gravitational buoyant sorting (preventing unphysical air demixing). Quiescent ticks relax only trace hazard species (`CO2`, `H2S`, `RadonTrace` downward; `CH4`, `CO`, `SmokeSpores` upward) by molar-mass buoyancy rate $k_b \propto |M_s - 28.97|$. Ventilation airflow $Q_{\text{wind}}$ turbulently mixes all three zones whenever conduit Reynolds number $\text{Re} = \lfloor v_{\text{air,mm/s}} \cdot 2{,}000 / 15 \rfloor > 2{,}300$ with shear rate $\sqrt{\text{Re} / 2{,}300}$ attenuated above the Miles-Howard stability threshold ($\text{Ri} > 0.25$) by $1 / (1 + 4\max(0, \text{Ri} - 0.25))$ while conserving every species to the exact micromole.

### 8.2.2 Stoichiometric Combustion & `5%–15%` Firedamp Deflagration
   - Standard fire (`step_fire`) requires `fuel_g > 0`, $1000\,X_{\text{O2}} \ge 120$, and `ActiveFire::temperature_mK >= 520,000` (`520 K`); consumes stoichiometric $\text{O}_2$ and fuel (at reduced rate for contained braziers `< 800 K` vs. uncontrolled blazes `>= 900 K`), emits heat + $\text{CO}_2$ + $\text{CO}$ + `SmokeSpores`, and self-extinguishes below $12\%\text{ O}_2$.
   - **Explosive Firedamp Envelope:** If an unshielded flame (`brazier`, `torch`, flint spark, or shattered lantern, `shielded_safety_lamp == false`) enters a zone with integer permille $1000\,X_{\text{CH4}} \in [50, 150]$ (`5.0%–15.0%` inclusive LEL–UEL) and $1000\,X_{\text{O2}} \ge 120$, trigger stoichiometric **Firedamp Deflagration** ($\text{CH}_4 + 2\text{O}_2 \to \text{CO}_2 + 2\text{H}_2\text{O}$): instant overpressure wave $\Delta P$ across `G_fluid`, flash temperature spike, shockwave impulse in `Psi`, and structural blast damage to nearby `Rho` timber shoring and brattices.

### 8.2.3 Shielded Davy/Geordie Miner's Safety Lamp (`item.miners_safety_lamp`)
   - Its fine brass/iron wire-gauze cylinder cools flame fronts below $\text{CH}_4$ ignition temperature (never triggering deflagration while intact) and provides diegetic real-time gas diagnostics (evaluated in integer permille $\lfloor 1000 \cdot n_s / n_{\text{tot}} \rfloor$):
     - **$1000\,X_{\text{CH4}} \in [10, 49]$ (`1.0%` up to `< 5.0%`, abutting the `5.0%` explosive threshold with zero gap):** A **pale-blue methane aureole cap ("gas halo")** rises above the yellow wick flame (`uLights.env_params.z` shifts halo height & cyan-blue tint proportionally); at `>= 5.0%` the halo fills the gauze and flashes explosive warning.
     - **$1000\,X_{\text{O2}} < 165$ (`< 16.5%`):** Flame dims, reddens, and **extinguishes at $1000\,X_{\text{O2}} < 125$ (`< 12.5%`)**, giving unmistakable advance warning of chokedamp before player hypoxia ($X_{\text{O2}} < 0.100$).

### 8.2.4 Barometric Tide & Thermal Chimney-Effect Cave Wind
   - Conduit air draft solves $Q_{ij} = G_{ij}\operatorname{sgn}(\Delta P_{\text{draft}})\sqrt{|\Delta P_{\text{draft}}|}$ driven by slow planetary barometric oscillation $\Delta P_{\text{baro}}(t) = \operatorname{mul\_q16}(\operatorname{sin\_q16}(\lfloor t_{\text{ticks}} / 100 \rfloor \bmod 411{,}775), 180)\text{ Pa}$ (`±180 Pa` amplitude, period `41,177,500` ticks $\approx 11.44\text{ h}$) applied strictly to surface-linked epikarst chambers (`vented && !sealed && ceil_y_mm >= -180,000`) and thermal buoyancy head $\Delta P_{\text{chimney}} = \lfloor (\bar{T}_{\text{K}} - 286)\cdot \Delta z_{\text{m}} / 25 \rfloor$ above deep geothermal vents—evaluated antisymmetrically (node-order invariant) and advecting smoke, spores, steam, and olfactory scent trails across `Gamma`.

### 8.2.5 Resident Spatial 3D Gas Advection-Diffusion Grid (`SpatialGasGrid`)
   - Active `R4` chunks optionally materialize a chunk-local `16 × 3 × 16` (`2.048 m` horizontal × 3 vertical buoyancy strata) integer micromole grid (`Hcal.gas_grids`) stepped in parallel by `step_spatial_gas_grids`:
     - Applies molar-mass vertical buoyancy (light `CH4` rising to crown layer `y=2`, dense `CO2`/`H2S` settling into floor sump `y=0`), horizontal Fickian diffusion, wind-driven upwind advection, and seamless cross-chunk boundary exchange across adjacent `R4` grids while conserving every species to the exact micromole (`1 µmol`).
     - Interactive safety-lamp and breathing diagnostics (`sample_spatial_gas_lamp`) sample the active `SpatialGasGrid` at the player's `(x, y, z)` cell (falling back to chamber 3-zone column values outside resident grids).

## 8.3 Hoek-Brown / Voussoir Arch Rock Mechanics & Deep Rockbursts (`islwe_simulation::structure`)

### 8.3.1 Rock-Mass Flexural & Voussoir Arch Safety Factor (`SF`)
   - Given intact uniaxial strength $\sigma_{ci}$ (Pa), local `GSI` $\in [15, 90]$ (degraded by fault breccia, blast shock, and high pore pressure), effective unsupported span $L_{\text{eff}} = \max(0.5\text{ m}, L_{\text{raw}} - \sum S_{\text{pillars/columns/shoring}})$, and arch roof thickness $t_{\text{arch}}$:
     - Rock-mass flexural/arch capacity (evaluated deterministically via `exp_q16`):
       $$\sigma_{\text{rm}} = \left\lfloor \frac{\sigma_{ci}}{10} \cdot \frac{\operatorname{exp\_q16}\!\big(\lfloor (\text{GSI} - 100) \cdot 65536 / 28 \rfloor\big)}{65536} \right\rfloor$$
     - Bending + loosened dead-load stress ($q_{\text{loose}} = 0.35 \rho g L_{\text{eff}}$):
       $$\sigma_{\text{demand}} = \frac{(\rho g t_{\text{arch}} + q_{\text{loose}}) L_{\text{eff}}^2}{2 t_{\text{arch}}^2}, \qquad \text{SF}_{\text{q16}} = \left\lfloor \frac{\sigma_{\text{rm}} \cdot 65536}{\max(1, \sigma_{\text{demand}})} \right\rfloor$$
   - **Precursor Fair Telegraphing:** When $1.00 \le \text{SF} < 1.25$, emit periodic audible rock-stress micro-fracture pops (`synthesize_modal`) and falling dust/grit wisps. When $\text{SF} < 1.00$ (from over-mining a pillar, fire burning oak shoring, or seismic slip), append `RoofCollapse` to $\Theta$, apply a volume-conserved `CollapseTalus` `SdfEditDelta` to `Dcal` (caving ceiling upward into a stable breakout arch while depositing conserved rubble scree on the floor below), and propagate a shockwave.

### 8.3.2 Deep-Crustal Hoop-Stress Rockbursts ($Z_{\text{depth}} > 2{,}500\text{ m}$)
   - In brittle high-modulus rock (`Granite`, `Basalt`, `Peridotite`), tangential wall stress $\sigma_\theta = 2.4 \rho g Z_{\text{depth}}$ exceeding $0.45 \sigma_{ci}$ without yielding iron rock-bolting/shoring (`shoring_support_mm >= 1,500 mm`) triggers sudden brittle slab spalling with sharp rifle-crack acoustics and piezoelectric quartz flashes.

---

# Part 9 — Constructed Spaces: Multi-Story Subterranean Dungeons, Historical Mines, Hydraulic Works, Rail/Hoist Networks, Diegetic Surveying, and Settlements

## 9.1 Multi-Story Ancient Subterranean Dungeon Generator (`ALG-DUNGEON-GRAMMAR-v2`)

### 9.1.1 3D Spatial BSP + Architectural Room Grammar (`generate_dungeon`)
   - Recursively partitions the 3D `AabbMm` volume (`min room 6.0m × 4.2m × 6.0m`, $8\text{–}32$ multi-level rooms) and assigns causal roles: `EntryVestibule` $\to$ `PillaredNave` / `SpiralStepwellShaft` / `BridgeCrossing` $\to$ `Guardroom` / `CatacombCrypt` / `HydraulicSluiceChamber` $\to$ `SanctumAltar` + `SecretHollowVault` (concealed behind a $0.85\text{ m}$ ashlar wall detectable via survey-hammer acoustic drumminess) + one-way loop-back barred shortcut.

### 9.1.2 Mathematically Non-Softlockable Lock, Lever & Sluice Planner (`LockKeyPlan`)
   - Constructs the dominator tree from `entry` to `sanctum`.
   - **Strict Non-Softlock Invariant:** Every gate on cut edge $(u \to v)$ is unlocked by a **non-consumable persistent `KeyRing` emblem, mechanical counterweight lever, or hydraulic water-level sluice wheel** placed strictly inside `visited_without_edge(entry, u->v)`. Full state-space reachability (`verify_no_softlock_states`) `MUST` prove that from **every** reachable `(player_room, gate_bitmask, water_level_state)` tuple, `sanctum` and `exit` remain 100% reachable—eliminating consumable-key softlocks completely.

### 9.1.3 3D Architectural & Fair-Trap Realization
   - Running-bond ashlar walls/vaults (`mat_id = 1`), fluted 8-sided pillars on stepped plinths, semicircular ribbed voussoir arches with protruding keystones and forged-iron portcullises (`mat_id = 3`), stepped octagonal sanctum daises, XPBD cloth banners, flickering braziers, and **physically telegraphed traps** (protruding 35 mm stone pressure plates, visible wall dart embrasures, audible tensioned tripwires, and floor scorch/acid wear decals—zero invisible instant-kill triggers).

## 9.2 Historical Mine Optimization Planner (`ALG-MINE-HISTORICAL-OPT-v2`)

Mines `MUST` solve a historical economic optimization over real 3D `Gcal` ore and coal grades (`plan_mine`):

### 9.2.1 3D Extraction Block Economic Objective
   - Evaluate candidate 3D extraction blocks $b_k$:
     $$J(b_k) = V_{\text{mineral}}(b_k) - C_{\text{excavate}}(\text{Mohs}) - C_{\text{hoist}}(\text{dist}, \Delta y_{\text{lift}}) - C_{\text{shoring}}(\text{GSI}, \text{span}) - C_{\text{drainage}}(Q_{\text{water}}, \text{AMD})$$

### 9.2.2 Vertical Hoist Shafts, Haulage Rails, Drainage Soughs & Timber Shoring
   - Connect profitable blocks ($J > 0$, plus bounded exploratory crosscuts) via:
     - **Vertical Hoist Shafts** equipped with operable **Counterweight Cage Lifts** (`HoistEntity`) and ladderways.
     - **Graded Haulage Drifts** laid with **Iron Minecart Rails** (`MinecartEntity` rolling on conserved momentum + brake levers).
     - **Gravity Drainage Soughs** draining water to lower valleys, **Wooden Ventilation Brattices** directing `Hcal` air past gassy coal faces, and **Mortise-and-Tenon Oak Timber Shoring** (`mat_id = 2`).

### 9.2.3 Depletion & Abandonment Transitions
   - Depletion ($J \le 0$), unpumpable aquifer breach, firedamp blast, or haulage collapse transitions the mine to `abandoned = true`, leaving authentic industrial archaeology, tools, and uncollected ore piles.

## 9.3 Subterranean Hydraulic Infrastructure, Diegetic Surveying Tools, and Settlements

### 9.3.1 Hydraulic Engineering
   - Settlements and dungeons along underground rivers construct **Parabolic Arched Stone Bridges** (oriented strictly perpendicular to river channels with $\ge 3.2\text{ m}$ clear approaches), **Operable Capstan Sluice Gates**, **Inverted-U Pressurized Siphon Pipes**, and **Undershot Cavern Waterwheels** driving forge trip-hammers, ore stamp mills, and ventilation bellows.

### 9.3.2 Diegetic Subterranean Surveying & Darkness Navigation Tools
   - **Chalk & Mineral Wall Blazes (`Dcal` Surface Marks):** Players and NPC surveyors can mark rock/masonry faces with directional arrows, hazard crosses (`GAS`, `SUMP`, `UNSTABLE`), and clan runes persisted in `Dcal`.
   - **Spooling Guideline Reel (`good.rope_coil`):** Anchors to a piton or stalagmite and pays out taut physical line (`100 m` per coil) through complex mazes and zero-visibility silt-out siphons.
   - **Optical/Gyroscopic Survey Transit (`item.survey_transit`):** Immune to magnetite skarn compass deviation; measures exact inclination, azimuth, and acoustic/optical range to record accurate chunk entries into $\Kappa$.

### 9.3.3 Multi-Chunk Subterranean Settlements
   - Grow organically along $G_{\text{walk}}$ from water + ore/chemosynthetic anchors across 7 non-overlapping 3D `AabbMm` plots (`CommonsHall`, `HydraulicForge`, `MushroomTerrace`, `Cistern`, `WatchBastion`, `LiftHeadframe`, `DeepObservatory`) reserved into authoritative `World::A` (`plan_settlement`) and spanning adjacent district chunks (e.g., primary hold `(0,0,1)` with arched bridge and undershot waterwheel forge linked via a shared vaulted canal arcade into the East Annex `(1,0,1)` housing market terraces, canal quays, granary silos, and bastion pillars, alongside causally placed historical holds in `run_world_genesis`).

---

# Part 10 — Pre-Play World History, Archaeology, 12-Species Troglomorphic Ecology, 18-Good Mass-Balanced Economy, Factions, Sensory AI, Epistemic Cartography, and Multi-Tier Realization

## 10.1 Epochal World History ($\Theta$) & Retrospective Archaeology

During `genesis`, simulate $100\text{–}500\text{ years}$ of coarse causal epochs across 10 `WorldEvent` types (`0=ExpeditionFounded`, `1=OreVeinDiscovered`, `2=MineExcavated`, `3=SettlementFounded`, `4=ArtifactForged`, `5=CustodyTransferred`, `6=TreatyOrTrade`, `7=SiegeOrSkirmish`, `8=AquiferFlood`, `9=RoofCollapse`). Before play starts, project $\Theta$ into local spaces (`Dcal` & `M`): flood mineral watermarks, firedamp blast-soot fans, collapsed drift barricades, carved stelae recounting real $\Theta$ treaties/sieges, and single-custodian unique artifacts (`ProvenanceRecord`) placed at their exact final historical coordinates.

## 10.2 Sunlight-Free Stratified Troglomorphic Biosphere (`Lambda`, 12 Reference Species)

Zero solar photosynthesis exists anywhere in ISLWE. Regional primary productivity $E_{\text{in}}$ derives strictly from geochemical and detrital fluxes:
$$E_{\text{in}} = E_{\text{sulfide\_iron}} + E_{\text{serpentinization\_H2}} + E_{\text{radiolysis}} + E_{\text{detritus}}$$
Trophic transfer obeys $\eta \le 0.15$ over integer milligram stocks (`mg` $\ge 0$):

| # | `species_id` | Trophic | Adult Mass (`mg`) | Regimes | Troglomorphic Biology & Systemic Gameplay Coupling |
|---|---|---|---|---|---|
| 1 | `species.chemo_mat` | `0` | `1,000` | `0–4` | Sulfide/iron-oxidizing bacterial biofilm mats on wet rock walls |
| 2 | `species.abyssal_lithotroph` | `0` | `800` | `4–5` | Hyperthermophilic $\text{H}_2$/radiolytic archaeal crust on deep vents |
| 3 | `species.glow_fungus` | `0` | `25,000` | `0–3` | Cyan/emerald bioluminescent saprotrophic gill-mushrooms (`mat_id = 6`) |
| 4 | `species.mycelial_cord` | `0` | `15,000` | `1–3` | Conductive floor rhizomorph web; stepping on cords sends vibration waves $20\text{ m}$ to alert fauna! |
| 5 | `species.cave_isopod` | `1` | `1,800` | `0–3` | Depigmented amphibious detritivore grazing `HydroGraph` gours & pools |
| 6 | `species.cave_cricket` | `1` | `3,200` | `0–2` | Saltatorial wall jumper; ambient stridulation falls silent when predators approach! |
| 7 | `species.blind_cavefish` | `1` | `18,000` | `1–3` | Eyeless lateral-line pressure-sensing fish in underground rivers & siphons |
| 8 | `species.vent_tubeworm` | `1` | `140,000` | `3–5` | Giant crimson-plumed chemosymbiotic worm clustering hydrothermal fissures |
| 9 | `species.snare_glowworm` | `2` | `4,500` | `0–2` | Ceiling-vault *Arachnocampa* colonies hanging sticky mucilage threads lit by starry blue-green lures |
| 10 | `species.cave_salamander` | `2` | `42,000` | `0–3` | Eyeless electroreceptive olm ambush predator hunting shallow riverbanks |
| 11 | `species.cave_bat` | `2` | `28,000` | `0–1` | High-vault colonial insectivore navigating via echolocation click trains |
| 12 | `species.echo_stalker` | `2` | `950,000` | `2–4` | Blind chitinous apex predator; hunts strictly by sound/scent and mimics water drips or distant voice formants! |

## 10.3 Strictly Gram-Conserved Economy & Physical Logistics (`Xi`)

Every good in `Xi` carries an exact integer `unit_mass_g`, and every recipe conserves **100% of input mass to the exact gram** across registered output goods plus explicit `Hcal` water-vapor (`mL` $= \text{g}$) and $\text{CO}_2$ exhaust (`g` $\to \mu\text{mol}$) sinks:

### Embedded Catalog of 18 Canonical Reference Goods (`GoodId` `0..17`)

| ID | `good_id` | Base Credits | `unit_mass_g` | Description |
|---|---|---|---|---|
| `0` | `good.water` | `4` | `1000` | Potable cavern water (`1,000 mL`) |
| `1` | `good.organic_substrate` | `6` | `500` | Composted detritus & mycelial substrate brick |
| `2` | `good.rations` | `12` | `500` | Preserved subterranean fungal & protein ration |
| `3` | `good.timber` | `14` | `4000` | Seasoned shoring / structural beam |
| `4` | `good.wood_scrap` | `2` | `500` | Wood shavings, kindling & compostable trim |
| `5` | `good.coal_lump` | `16` | `2000` | Anthracite coal fuel |
| `6` | `good.ore_lump` | `20` | `3000` | Raw metalliferous sulfide/oxide cobble |
| `7` | `good.slag` | `2` | `500` | Vitrified furnace slag & crushed mineral Aggregate |
| `8` | `good.iron_ingot` | `52` | `2000` | Smelted wrought/pig iron bar |
| `9` | `good.steel_ingot` | `90` | `2000` | High-carbon crucible steel bar |
| `10` | `good.lamp_oil` | `24` | `500` | Pressed fungal-lipid lamp oil flask |
| `11` | `good.tools` | `80` | `2500` | Forged pickaxe, survey hammer & drill kit |
| `12` | `good.broken_tool` | `15` | `2500` | Fractured/worn tool awaiting forge salvage |
| `13` | `good.climb_piton` | `35` | `500` | Forged steel rock piton + anchor ring |
| `14` | `good.rope_coil` | `38` | `1000` | Braided high-tensile mycelial climbing/guideline rope |
| `15` | `good.sulfur_salt` | `28` | `500` | Crystalline sulfur & alum chemical salt |
| `16` | `good.medicine` | `65` | `250` | Antiseptic fungal-sulfur poultice |
| `17` | `good.crystal_shard` | `95` | `500` | Piezoelectric/optical quartz or amethyst prism |

### Embedded Catalog of 12 Exact Gram-Balanced Production Recipes

| # | `recipe_id` | Inputs (Exact Mass) | Outputs + Conserved `Hcal` Sink (Exact Mass) | Ticks |
|---|---|---|---|---|
| 1 | `recipe.cultivate_rations` | `1 water (1000g) + 2 organic_substrate (1000g)` = **`2000g`** | `3 rations (1500g)` + **`500g` `Hcal` transpired $\text{H}_2\text{O}$** = **`2000g`** | `40,000` |
| 2 | `recipe.compost_substrate` | `2 wood_scrap (1000g) + 1 water (1000g)` = **`2000g`** | `4 organic_substrate (2000g)` = **`2000g`** | `20,000` |
| 3 | `recipe.smelt_iron` | `2 ore_lump (6000g) + 1 coal_lump (2000g)` = **`8000g`** | `2 iron_ingot (4000g) + 6 slag (3000g)` + **`1000g` `Hcal` $\text{CO}_2$** = **`8000g`** | `30,000` |
| 4 | `recipe.smelt_iron_charcoal`| `2 ore_lump (6000g) + 1 timber (4000g)` = **`10000g`** | `1 iron_ingot (2000g) + 12 slag (6000g)` + **`1000g` $\text{H}_2\text{O}$ + `1000g` $\text{CO}_2$** = **`10000g`** | `35,000` |
| 5 | `recipe.refine_steel` | `1 iron_ingot (2000g) + 1 coal_lump (2000g)` = **`4000g`** | `1 steel_ingot (2000g) + 2 slag (1000g)` + **`1000g` `Hcal` $\text{CO}_2$** = **`4000g`** | `35,000` |
| 6 | `recipe.forge_tools` | `1 iron_ingot (2000g) + 1 timber (4000g)` = **`6000g`** | `2 tools (5000g) + 2 wood_scrap (1000g)` = **`6000g`** | `25,000` |
| 7 | `recipe.forge_pitons` | `1 steel_ingot (2000g)` = **`2000g`** | `4 climb_piton (2000g)` = **`2000g`** | `18,000` |
| 8 | `recipe.braid_rope` | `3 organic_substrate (1500g)` = **`1500g`** | `1 rope_coil (1000g) + 1 wood_scrap (500g)` = **`1500g`** | `16,000` |
| 9 | `recipe.press_lamp_oil` | `2 rations (1000g)` = **`1000g`** | `1 lamp_oil (500g) + 1 organic_substrate (500g)` = **`1000g`** | `20,000` |
| 10 | `recipe.extract_sulfur` | `1 ore_lump (3000g)` = **`3000g`** | `2 sulfur_salt (1000g) + 4 slag (2000g)` = **`3000g`** | `24,000` |
| 11 | `recipe.brew_medicine` | `1 rations (500g) + 1 sulfur_salt (500g) + 1 crystal_shard (500g)` = **`1500g`** | `4 medicine (1000g) + 1 slag (500g)` = **`1500g`** | `32,000` |
| 12 | `recipe.salvage_broken_tool`| `1 broken_tool (2500g)` = **`2500g`** | `1 iron_ingot (2000g) + 1 wood_scrap (500g)` = **`2500g`** | `12,000` |

- Inter-hold trade moves physical `CaravanEntity` and `MinecartEntity` inventories over $G_{\text{walk}}$ in real travel ticks—zero instantaneous stock teleportation!

## 10.4 Cultural Grammars, Light/Sound/Scent Sensory AI (`Sigma`), Rescue Expeditions, and Epistemic Cartography (`Kappa`)

1. **Three Embedded Cultural Profiles (`kReferenceCultures`):**
   - `culture.delver`: Ashlar arches + oak shoring, 4/4 Dorian music, CVC clan names (`"Khar-Dum"`, `"Varn-Hold"`), high mining/metallurgy affinity.
   - `culture.deepfolk`: Carved flowstone terraces + selenite shrines, 5/4 Euclidean music, liquid/vowel names (`"Sael-Vora"`, `"Thul-Nai"`), high ecology/hydrology affinity.
   - `culture.wardens`: Fortified portcullis bastions + hydraulic locks, 3/4 chamber music, compound watch-names (`"Ironwatch"`, `"Deepgate"`), high garrison/rescue/survey affinity.
2. **Tri-Modal Subterranean Sensory AI (Zero Omniscience):**
   - **Photonic Sight:** Scales strictly with local illuminance on the target ($E_{\text{lux}}$). Dousing one's lantern in an unlit cavern reduces visual detection range by sighted agents to $0.0\text{ m}$ (while blind troglomorphic predators remain completely unaffected!).
   - **Topological Hearing:** Evaluates portal-attenuated dB levels from footsteps, wading splashes, mycelial cord vibrations, hammer strikes, and speech.
   - **Advected Olfaction:** Carries scent plumes downwind along `Hcal` barometric/chimney draft edges!
3. **Emergent Guild Shifts & Overdue Rescue Expeditions:**
   - Holds schedule mining shifts, fungal harvests, caravan runs, and deep survey charters with an `expected_return_tick` recorded in the hold's ledger ($\Kappa_{\text{hold}}$). If an expedition is trapped by a `RoofCollapse`, flood, or predator lair past `expected_return_tick + grace_ticks`, the hold automatically commissions a **Rescue Expedition** carrying `miners_safety_lamp`, `climb_piton`, `rope_coil`, and `medicine` toward the party's last filed survey route!
4. **Epistemic Parchment Maps (`item.parchment_map`):**
   - Generated directly from the authoring NPC's subjective $\Kappa_a$ chunk records—displaying discovered passages, chalk blazes, and rumored sanctums, while naturally omitting unvisited branches or depicting pre-collapse drifts that have since caved in!

## 10.5 Five Realization Tiers (`R0`–`R4`), Parallel Fixed-Step Ticks & Clock Drivers

- `R0` (Latent seed + `Theta`/`Dcal`), `R1` (Statistical basin/hold aggregates), `R2` (Abstract graph cohorts/caravans), `R3` (3D millimetre kinematics within $2\text{–}4$ chunks), `R4` (Full physical, 48-byte GGX mesh, 16-light + cubemap shadow GPU, 48 kHz FDN audio in the active $3 \times 3 \times 3$ 3D chunk cube). Runtime exploration dynamically promotes active chunk regions into `R4` and demotes distant regions via `transition_region_tier`, conserving exact integer mass, currency, biomass, and unique artifact custody.
- `step_world_tick(World& w, std::int64_t dt_ms = 50, JobSystem* jobs = nullptr)` executes hydrology (`FlashFloodGrid` + AMD), atmospheric physics (`SpatialGasGrid` + 3-zone gas + wind + fire), rock mechanics (`StateProposal` + `resolve_proposals_deterministic`), and ecology deterministically across `jobs` (`1T == NT` bit-identical), passing clamped `std::int32_t dt_ms` into per-subsystem step functions.
- `ClockSession` implements three clock driver kinds (`ClockDriverKind::RealTime` at $20\text{ Hz}$ / $50\text{ ms}$ fixed authoritative step with sub-millisecond remainder carry and a maximum of `5` catch-up ticks per frame; `ClockDriverKind::TurnBased` via `advance_turn`; and `ClockDriverKind::Replay` consuming recorded command ticks).

---

# Part 11 — Authoritative Millimetre Physics, 6-Mode Locomotion, Silt-Out Siphon Diving, Combat, and Hierarchical 3D Navigation

## 11.1 Six-Mode Millimetre Character Controller (`PhysicsWorld::move_character`)

Live player locomotion in `islwe_game` executes directly through authoritative `PhysicsWorld::move_character` in exact signed 64-bit integer millimetres (`QuantizedWorldPoint { int64_t x_mm, y_mm, z_mm }` within the active `MacroCoord` province; floor search initialized to `INT64_MIN / 2`, **never `0`**):
1. **`Stand` (`1,800 mm` clearance, `1,720 mm` eye):** `3,200–5,400 mm/s`, step-up `450 mm`, independent X/Z wall and pillar sliding, breathing `Zone 1` gas.
2. **`Crouch` (`1,200 mm` clearance, `1,100 mm` eye):** `1,850 mm/s`, stealth footstep emission ($-12\text{ dB}$); uncrouching checks ceiling SDF clearance before standing.
3. **`Crawl` (`680 mm` clearance, `520 mm` eye):** `950 mm/s` through tight karst squeeze tubes; breathes **`Zone 0` (Floor Sump)** gas!
4. **`Climb` & `Mantle` (`Vertical Shafts, Ladders, Pitons & Ropes`):**
   - Engages on ladders, anchored `good.climb_piton` + `good.rope_coil` lines, hoist cages, or rough rock faces (`Mohs >= 3.0 && slope_deg in [65, 92] && stamina > 0`) at `1,400 mm/s`; reaching a ledge $\le 1,350\text{ mm}$ above feet with `1,800 mm` standing headroom triggers smooth `250 ms` multi-tick `Mantle` vaulting.
5. **`Swim` (`1,560 mm` height, `1,480 mm` eye, Free Water Surface):** Engages when `water_depth_mm > 1,150`; `dt_ms`-proportional Archimedes buoyancy holds eyes $+280\text{ mm}$ above `water_y_mm` (feet at `water_y - 1,200 mm`, strictly deeper than the `1,150 mm` entry threshold to prevent surface chatter) at `2,200 mm/s` plus `FlashFloodGrid` current drift.
6. **`SubmergedDive` (`900 mm` height, `500 mm` eye, Flooded Phreatic Siphons & Silt-Out Mechanics):**
   - Submerges into 3D underwater conduits (`G_fluid`) and flooded passages (`water_depth_mm > 1,150 && want_dive`). Tracks `pulmonary_o2_ms` (`45,000 ms` baseline, replenished immediately upon surfacing in a sealed **siphon air-bell** where `Zone 1` $X_{\text{O2}} \ge 0.140$).
   - **Silt-Out Turbidity Plume:** Swimming within `650 mm` of a sediment/mud/ochre floor (`sprinting || kick_impulse`) injects `silt_turbidity_q16` (capped at `121,242`) into the active `Hcal` chamber and `M` ochre surface state, raising underwater exponential fog density from `0.08` to `1.85` via `silt_turbidity_to_underwater_fog_density` (visibility $< 0.6\text{ m}$ until advected/settled over `25,000` ticks, unless disabled via `enable_silt_out`), rewarding calm trim and spooled `rope_coil` guidelines!

## 11.2 Telegraphed Combat, Hammer-Tap Echolocation, and Two-Tier $\mathbb{Z}^3$ Navigation

- **Combat & Survey Strikes:** Explicit windup $\to$ active-arc $\to$ recovery `WorldTime` windows (`CombatSwingState::ActiveArc`). A primary survey-hammer tap (`LMB` / `H`) strikes melee foes/physics props or emits a bisected ($\le 1\text{ mm}$ accuracy) **echolocation impulse** (`Psi`) returning exact acoustic distance to shaft bottoms/walls and flexural **drumminess** pitch shift when a `SecretHollowVault` or cave lies $< 1.8\text{ m}$ behind solid stone; an excavation strike (`R` / excavate mode) carves a `1,150 mm` sphere recorded as an exact hit-chunk `SdfEditDelta` in `Dcal`/`SparseChunkVolume`, degrading `Rho` spans and triggering volume-conserved `DepositTalus` roof breakout if `SF < 1.00`.
- **Two-Tier 3D Navigation (`NavigationRuntime`):** Tier 1 A* over $\mathbb{Z}^3$ `PortalGraph` filtered by capability mask (`Walk | Crawl | Climb | Swim | Dive | Fly`); Tier 2 3D voxel/ledge/fluid A* (`512 mm` cell) inside resident chunks.

## 11.3 Millimetre Rotational Multi-Body Rigid Dynamics, XPBD Cable Tethers, Hydrodynamic Drag & Subterranean Thermoregulation

1. **Exact Micrometre Substepped 6-DOF Rigid-Body & XPBD Cable Solver (`PhysicsWorld::step_rigid_bodies_and_constraints`):**
   - Integrates `RigidBodyMm` (`Box` / `Sphere`, mass `g`, principal inertia `inertia_g_mm2` from `compute_principal_inertia_g_mm2`, pure-integer unit quaternion `QuatQ16 orient_q16`, angular velocity `ang_vel_mrad_s`, Archimedes displaced water volume `mL`, quadratic fluid drag, restitution, Coulomb friction) and `XpbdDistanceConstraintMm` (unilateral rope / bilateral strut, compliance `mm/kN`, live `tension_mN` telemetry) across 4 substeps in integer micrometres (`1 mm = 1,000 µm`) with 6 Gauss-Seidel iterations per substep.
   - Off-center linear impulses (`apply_impulse_at_offset_mm`) apply exact 128-bit torque $\boldsymbol{\tau} = \mathbf{r} \times \mathbf{J}$; spheres couple rolling ground motion ($\boldsymbol{\omega} = (\hat{\mathbf{n}} \times \mathbf{v}) / R$ with low rolling resistance), boxes damp angular velocity upon floor contact, XPBD ceiling tethers apply pendulum orientation-alignment torque, `orient_q16` integrates and renormalizes via pure-integer `isqrt64`, and presentation builds oriented 3×3 bases via `quat_to_basis3`.
   - Streamed chunks materialize interactive `LivePhysicsProp` instances: ceiling-tethered `HangingLantern`s on `1,350 mm` forged-iron XPBD chains (swinging and tilting under hammer strikes, cave drafts, and blast waves while driving moving shadow-casting point lights), stacked `SupplyCrate`s (climbable, pushable, and rotatable), and rolling/tumbling `SpallBoulder`s spawned by Hoek-Brown roof collapses.
2. **Quadratic River/Millrace Drag, Subterranean Thermoregulation & Constructive Timber Shoring (`Key 4`):**
   - Wading and swimming couple quadratic relative-velocity drag $\mathbf{F}_{\text{drag}} = \frac{1}{2}\rho_w C_d A_{\perp}\|\mathbf{v}_{\text{rel}}\|\mathbf{v}_{\text{rel}}$ from millraces (`SubterraneanSettlement`), river channels, and sluice surges.
   - `FpsControllerState` tracks core `body_temp_c` (`37.0 °C` normothermia; hypothermia stamina/shivering onset $< 35.0\text{ }^\circ\text{C}$) and clothing `wetness` (`0–100%`), cooled by `9.2 °C` karst water and warmed/dried by `26–28.5 °C` hydrothermal vents and inverse-square radiant heat from braziers, forge hearths, flares, and the lit safety lamp.
   - Pressing `Key 4` (`erect_timber_shoring`) erects a solid mortised floor-to-ceiling **Timber Shoring Post**, increasing the active chunk's Hoek-Brown roof `safety_factor` by `+0.60`.

---

# Part 12 — Transactional V2 Binary Persistence, Exact `LzBlock` & `FramedLzBlock` Codecs, Crash Recovery, and Append-Log Compaction (`islwe_persistence`)

## 12.1 `.islwe` V2 Container Wire Format (Exact Verified Byte Layouts)

### 12.1.1 192-Byte File Header (`FileHeaderV2`, Offset `0x000`–`0x0BF`)

| Byte Offset | Size | Type | Field & Required Value |
|---|---|---|---|
| `0x000` | `8` | `uint8[8]` | Magic ASCII `"ISLWEWLD"` (`49 53 4C 57 45 57 4C 44`) |
| `0x008` | `4` | `uint32_le` | `container_version` $= 2$ |
| `0x00C` | `4` | `uint32_le` | `header_size` $= 192$ (`0x000000C0`) |
| `0x010` | `4` | `uint32_le` | `flags` (default `0`) |
| `0x014` | `4` | `uint32_le` | `endian_marker` $= \text{0x01020304}$ |
| `0x018` | `16` | `uint8[16]` | `world_id` (`StableId` `hi_le || lo_le`) |
| `0x028` | `16` | `uint8[16]` | `master_seed` (`Seed128`) |
| `0x038` | `32` | `uint8[32]` | `content_manifest_hash` (BLAKE3-256) |
| `0x058` | `32` | `uint8[32]` | `generator_bundle_hash` (BLAKE3-256) |
| `0x078` | `8` | `uint64_le` | `superblock_a_offset` (`0` if unused) |
| `0x080` | `8` | `uint64_le` | `superblock_a_generation` |
| `0x088` | `8` | `uint64_le` | `superblock_b_offset` (`0` if unused) |
| `0x090` | `8` | `uint64_le` | `superblock_b_generation` |
| `0x098` | `32` | `uint8[32]` | Reserved — `MUST` be all `0x00` (non-zero rejected) |
| `0x0B8` | `4` | `uint32_le` | `header_crc32c` = `crc32c(bytes[0x000 .. 0x0B7])` |
| `0x0BC` | `4` | `uint32_le` | Reserved trailer — `MUST` be `0x00000000` |

### 12.1.2 64-Byte Framed Record Header (`RecordHeaderV2`, 8-Byte Aligned)

| Byte Offset | Size | Type | Field & Meaning |
|---|---|---|---|
| `0x00` | `4` | `uint32_le` | `record_magic` $= \text{0x32525749}$ (ASCII `"IWR2"`) |
| `0x04` | `2` | `uint16_le` | `record_type`: `1=TxBegin, 2=Segment, 3=TxCommit, 4=Directory, 5=Superblock, 6=Tombstone` |
| `0x06` | `2` | `uint16_le` | `header_bytes` $= 64$ |
| `0x08` | `4` | `uint32_le` | `schema_version` $= 1$ |
| `0x0C` | `4` | `uint32_le` | `flags` (`bit 0 = SafeToSkip`) |
| `0x10` | `8` | `uint64_le` | `record_sequence` ($1, 2, 3, \dots$) |
| `0x18` | `8` | `uint64_le` | `payload_bytes` (stored byte length) |
| `0x20` | `8` | `uint64_le` | `raw_bytes` (uncompressed byte length) |
| `0x28` | `4` | `uint32_le` | `codec_id`: `0 = None`, `1 = LzBlock`, `2 = FramedLzBlock` |
| `0x2C` | `4` | `uint32_le` | `payload_crc32c` = `crc32c(stored_payload)` |
| `0x30` | `16` | `uint8[16]` | `payload_hash_prefix` = `blake3_hash(stored_payload)[0..15]` |

- **Header Integrity, `SafeToSkip`, and `Tombstone` Semantics:** `RecordHeaderV2` has no separate header-only checksum; record validity is enforced by structural field checks (`record_magic == "IWR2"`, `header_bytes == 64`, `schema_version == 1`, `payload_bytes`/`raw_bytes` within `ParserLimits`, subtraction-safe EOF bounds) combined with payload `payload_crc32c` and 16-byte `payload_hash_prefix` (and superblock/directory chaining). Setting `flags & 1` (`kRecordFlagSafeToSkip`) marks non-critical or future extension records that readers safely skip during log scan and preserve across `compact()`; `record_type == 6` (`Tombstone`, 28 bytes: `segment_type(u32) || scope_id(16B) || tx_seq(u64)`) appends an auditable deletion record whose matching `(segment_type, scope_id)` entry is removed from the transaction's rewritten `Directory` (and reclaimed during `compact()`).

### 12.1.3 116-Byte `DirectoryEntryV2`, `SuperblockPayloadV2`, `WLD4` Checkpoint & `PLS3` PlayerState

- **`Directory` Payload:** `uint32_le entry_count` ($\le 262{,}144$), followed by `entry_count × 116-byte` `DirectoryEntryV2` records:
  `0x00` `segment_type (u32)` [`1=EventArchive, 2=DeltaArchive, 3=Checkpoint, 4=DerivedCache, 5=PhysicalProjection, 6=Provenance, 7=MigrationEpoch, 8=AutosaveMarker, 9=RuleConfig, 10=PlayerState`] | `0x04` `scope_id (16B)` | `0x14` `logical_sequence (u64)` | `0x1C` `record_offset (u64)` | `0x24` `record_length (u64)` | `0x2C` `payload_hash (32B)` | `0x4C` `state_class (u8)` | `0x4D` `pad[3]=0` | `0x50` `flags (u32)` | `0x54` `semantic_hash (32B)` (**Total $= 116\text{ B}$**).
- **`SuperblockPayloadV2` (Exact 128 Bytes):**
  `0x00` `generation (u64)` | `0x08` `committed_tx_seq (u64)` | `0x10` `committed_tx_hash (32B)` | `0x30` `directory_record_offset (u64)` | `0x38` `directory_hash (32B)` | `0x58` `prev_superblock_offset (u64)` | `0x60` `world_checkpoint_hash (32B)` (**Total $= 8+8+32+8+32+8+32 = 128\text{ B}$**).
  `directory_hash` hashes the raw uncompressed `Directory` payload bytes; `world_checkpoint_hash` computes `blake3_hash` over `u64_le(canonical_count)` followed by every non-`Derivable` and non-`Presentation` directory entry sorted by `(segment_type, scope_id, logical_sequence)`, each serialized as `segment_type(u32) || scope_id(16B) || logical_sequence(u64) || state_class(u8) || flags(u32) || semantic_hash(32B)` (65 bytes/entry), so `drop_derivable_caches()` preserves `world_checkpoint_hash` bit-identically.
- **`TxBegin` / `TxCommit`, `WLD4` Checkpoint & `PLS3` PlayerState Payloads:** `TxBegin` is 116 bytes: `tx_seq(u64) || op_count(u64) || "IWID"(u32) || world_id(16B) || master_seed(16B) || content_manifest_hash(32B) || generator_bundle_hash(32B)` (enabling authenticated identity recovery if the 192-byte file header is torn); `TxCommit` is 40 bytes: `tx_seq(u64) || tx_hash(32B)` where `tx_hash = blake3_hash(tx_seq(u64) || blake3(each tombstone raw) || blake3(each segment raw))`. `Checkpoint` segments serialize `WLD4` (all authoritative channels `Omega, Hcal, Dcal` [including `Dcal.shoring_posts` player-placed timber posts: `count(u64)` × `{id(16B), chunk(3×i64), base_mm(3×i64), ceil_y_mm(i64)}` = 72 B/record], `A, E, Theta, Kappa, Lambda, Xi, Sigma, Rho, Rcal`; readers retain backward compatibility with `WLD3` checkpoints and refuse legacy `WLD2` or mismatched/all-zero `generator_bundle_hash` saves by default on `load_world_snapshot` to prevent silent terrain corruption), while `PlayerState` segments serialize `PLS3` (extending `PLS2` [`macro_shift`, `origin_chunk`, eye position/orientation, stance/vitals/lamp/thermoregulation, inventory/charges, checkpoint breadcrumb, explored `visited_chunks`] with exact authoritative integer-mm `CharacterBody` state: `auth_body_pos(3×i64) || auth_body_vel_mm_s(3×i64) || auth_eye_offset_mm(i32) || auth_grounded(u8)` = +53 B; readers retain backward compatibility with `PLS1`/`PLS2`).

## 12.2 Verbatim Self-Contained `LzBlock` Compressor, Decompressor, and `FramedLzBlock`

1. **Deterministic Hash-Table `LzBlock` Compressor (`lz_block_compress`):**
   ```cpp
   inline constexpr std::size_t kLzBlockMaxMatchLen = 180u;

   inline std::vector<std::uint8_t> lz_block_compress(std::span<const std::uint8_t> raw) {
       std::vector<std::uint8_t> out;
       if (raw.empty()) return out;
       std::array<std::int32_t, 4096> htab;
       htab.fill(-1);
       auto append_ext = [&](std::size_t rem) {
           while (rem >= 255) { out.push_back(255u); rem -= 255; }
           out.push_back(static_cast<std::uint8_t>(rem));
       };
       std::size_t anchor = 0, pos = 0;
       while (pos + 4 <= raw.size()) {
           const std::uint32_t w = static_cast<std::uint32_t>(raw[pos])
               | (static_cast<std::uint32_t>(raw[pos + 1]) << 8)
               | (static_cast<std::uint32_t>(raw[pos + 2]) << 16)
               | (static_cast<std::uint32_t>(raw[pos + 3]) << 24);
           const std::uint32_t h = (w * 2654435761u) >> 20;
           const std::int32_t ref = htab[h];
           htab[h] = static_cast<std::int32_t>(pos);
           if (ref >= 0 && (pos - static_cast<std::size_t>(ref)) <= 65535u &&
               std::memcmp(raw.data() + ref, raw.data() + pos, 4) == 0)
           {
               const std::size_t lit_len = pos - anchor;
               const std::size_t offset  = pos - static_cast<std::size_t>(ref);
               std::size_t mlen = 4;
               while (mlen < kLzBlockMaxMatchLen && pos + mlen < raw.size() &&
                      raw[static_cast<std::size_t>(ref) + mlen] == raw[pos + mlen])
                   ++mlen;
               const std::uint8_t t_lit = static_cast<std::uint8_t>(std::min<std::size_t>(lit_len, 15));
               const std::uint8_t t_mat = static_cast<std::uint8_t>(std::min<std::size_t>(mlen - 4, 15));
               out.push_back(static_cast<std::uint8_t>((t_lit << 4) | t_mat));
               if (lit_len >= 15) append_ext(lit_len - 15);
               out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor),
                          raw.begin() + static_cast<std::ptrdiff_t>(pos));
               out.push_back(static_cast<std::uint8_t>(offset & 0xFFu));
               out.push_back(static_cast<std::uint8_t>((offset >> 8) & 0xFFu));
               if (mlen - 4 >= 15) append_ext((mlen - 4) - 15);
               pos += mlen;
               anchor = pos;
           } else {
               ++pos;
           }
       }
       const std::size_t tail_len = raw.size() - anchor;
       out.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(tail_len, 15) << 4));
       if (tail_len >= 15) append_ext(tail_len - 15);
       out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(anchor), raw.end());
       return out;
   }
   ```
2. **Exact Hardened `LzBlock` Decompressor (`lz_block_decompress`):**
   ```cpp
   inline Result<std::vector<std::uint8_t>> lz_block_decompress(
       std::span<const std::uint8_t> src, std::size_t raw_bytes, const ParserLimits& limits = {})
   {
       if (raw_bytes > limits.max_record_raw_bytes)
           return std::unexpected(Error{FailureKind::ParserBoundFailure, "raw_bytes", "lz"});
       if (raw_bytes == 0) {
           if (!src.empty()) return std::unexpected(Error{FailureKind::ChecksumFailure, "non_empty_zero_raw", "lz"});
           return std::vector<std::uint8_t>{};
       }
       if (src.empty()) return std::unexpected(Error{FailureKind::ChecksumFailure, "empty_src", "lz"});
       if (limits.max_decompression_ratio > 0) {
           const std::size_t ratio = static_cast<std::size_t>(limits.max_decompression_ratio);
           const std::size_t max_allowed = (src.size() > std::numeric_limits<std::size_t>::max() / ratio)
                                               ? std::numeric_limits<std::size_t>::max()
                                               : (src.size() * ratio);
           if (raw_bytes > max_allowed)
               return std::unexpected(Error{FailureKind::ParserBoundFailure, "decompression_ratio", "lz"});
       }
       std::vector<std::uint8_t> out;
       out.reserve(raw_bytes);
       std::size_t pos = 0;
       while (pos < src.size()) {
           const std::uint8_t token = src[pos++];
           std::size_t lit_len = token >> 4;
           if (lit_len == 15) {
               std::uint8_t b = 0;
               do {
                   if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumFailure, "eof", "lz"});
                   b = src[pos++];
                   if (lit_len > raw_bytes - out.size() || b > raw_bytes - out.size() - lit_len)
                       return std::unexpected(Error{FailureKind::ChecksumFailure, "lit_bounds", "lz"});
                   lit_len += b;
               } while (b == 255);
           }
           if (lit_len > src.size() - pos || lit_len > raw_bytes - out.size())
               return std::unexpected(Error{FailureKind::ChecksumFailure, "lit_bounds", "lz"});
           out.insert(out.end(), src.begin() + static_cast<std::ptrdiff_t>(pos),
                      src.begin() + static_cast<std::ptrdiff_t>(pos + lit_len));
           pos += lit_len;
           if (pos == src.size()) break;
           if (src.size() - pos < 2u) return std::unexpected(Error{FailureKind::ChecksumFailure, "off_eof", "lz"});
           const std::size_t offset = static_cast<std::size_t>(src[pos]) | (static_cast<std::size_t>(src[pos + 1]) << 8);
           pos += 2;
           if (offset == 0 || offset > out.size())
               return std::unexpected(Error{FailureKind::ChecksumFailure, "bad_offset", "lz"});
           std::size_t mlen = 4 + (token & 0x0Fu);
           if ((token & 0x0Fu) == 15) {
               std::uint8_t b = 0;
               do {
                   if (pos >= src.size()) return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_eof", "lz"});
                   b = src[pos++];
                   if (mlen > raw_bytes - out.size() || b > raw_bytes - out.size() - mlen)
                       return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_bounds", "lz"});
                   mlen += b;
               } while (b == 255);
           }
           if (mlen > raw_bytes - out.size())
               return std::unexpected(Error{FailureKind::ChecksumFailure, "mat_bounds", "lz"});
           for (std::size_t i = 0; i < mlen; ++i) out.push_back(out[out.size() - offset]);
       }
       if (out.size() != raw_bytes) return std::unexpected(Error{FailureKind::ChecksumFailure, "size_mismatch", "lz"});
       return out;
   }
   ```
3. **`FramedLzBlock` (`codec_id = 2`) & `ParserLimits` Alignment:** Encodes `lz_block_compress(raw) || encode_u32_le(crc32c(raw))` with compressor match length capped at `kLzBlockMaxMatchLen = 180` (keeping worst-case valid expansion strictly within `max_decompression_ratio = 64`; writers fall back to `codec_id = 0` `None` if compressed ratio would exceed the limit). Decompression enforces `ParserLimits { max_record_raw_bytes = 64 MiB, max_decompression_ratio = 64, max_directory_entries = 262,144 }`, strips the 4-byte footer, runs `lz_block_decompress`, and verifies `crc32c(out) == raw_crc32c_footer`.
4. **7-Phase Atomic Commit, Reverse-Scan Recovery & Compaction:** Every save transaction executes seven explicit durability phases:
   1. Append `TxBegin` record (`"IWID"` + identity frame);
   2. Append one or more `Segment` records (`RuleConfig`, `Checkpoint`, `PlayerState`, `DerivedCache`, etc.);
   3. Append `TxCommit` record;
   4. Append `Directory` record (`entry_count × 116B`);
   5. Append 128-byte `Superblock` record pointing to the new `Directory`;
   6. Durable `fsync` / `_commit` of the appended log tail;
   7. Write the alternating `FileHeaderV2` superblock slot (`A` / `B`) with fresh `header_crc32c` and issue final `fsync` / `_commit`.
   Torn headers recover via 8-byte-aligned reverse scan from EOF for `"IWR2"` `Superblock` records (authenticating `world_id`/`master_seed` from `RuleConfig`/`WLD3`/`TxBegin` and failing closed if identity is unknown); `SaveContainer::compact()` rewrites live segments into a fresh `.islwe.tmp` container and performs atomic replacement (`MoveFileExW(MOVEFILE_REPLACE_EXISTING)` on Windows; `rename` + parent-dir `fsync` on POSIX) while preserving `world_checkpoint_hash`.

---

# Part 13 — Deterministic Non-ML Procedural 3D Asset (27 Recipes) & Coupled PBR Material (12 Classes) Synthesis

## 13.1 Procedural 3D Mesh Data Structures & Compilation Solvers (`islwe_media::geometry`)

- `MeshVertex` stores millimetre `Vec3Mm p`, smooth analytical/averaged `nx_q16, ny_q16, nz_q16`, `u_q16, v_q16`, and 4-bone weights (`bone_idx[4]`, `bone_w_u16[4]` summing to `65535`).
- **Required Solvers:** Revolved `add_lathe` (with optional radial fluting), signed-power `add_superquadric`, `add_hex_crystal`, Frenet swept tubes, **Hermite Dual-Contouring Manifold Boolean CSG** (self-intersection-free union/subtract/chamfer), Catmull-Clark/Loop subdivision, 64-iteration Conjugate-Gradient LSCM conformal UV unwrapping + deterministic Skyline rectangle packing, 32-iteration screened-Poisson 4-bone heat skinning, 24-iteration XPBD cloth draping, 3D bracketed L-system flora, and Voronoi corner-chipping / plastic dent damage.

## 13.2 Embedded Catalog of All 27 Canonical 3D Subject Recipes

*(Preserves all baseline `(AssetFamily, subject_id)` entries and subterranean survival, infrastructure, ecology, cloth, and damaged variants for a total of 27 addressable `(AssetFamily, subject_id)` recipes returned by `canonical_subject_recipes()`.)*

| # | `AssetFamily` | `subject_id` | Constructive 3D Recipe & Semantic Anchors |
|---|---|---|---|
| 1 | `Manufactured` | `item.lantern` | Octagonal forged-iron cage, 4 guard struts, glowing oil core (`emissive >= 0.35`, `hang_ring`) |
| 2 | `Manufactured` | `item.miners_safety_lamp` | Brass oil vessel + fine Davy wire-gauze flame arrestor cylinder + diagnostic wick (`gauze_top`) |
| 3 | `Manufactured` | `""` (Ceramic Mug) | Revolved stoneware cylinder with Dual-Contouring hollowed interior + swept handle (`grip`) |
| 4 | `Manufactured` | `item.survey_hammer` | Turned ash shaft + beveled forged-steel cross-peen pick head (`grip`, `strike_face`) |
| 5 | `Manufactured` | `item.survey_transit` | Brass azimuthal/clinometer transit scope on collapsible 3-leg tripod (`eyepiece`, `plumb_hook`) |
| 6 | `Manufactured` | `item.votive_amulet` | Carved octagonal stone/bronze medallion + faceted mineral cabochon (`cord_loop`, `gem_core`) |
| 7 | `Manufactured` | `good.lamp_oil` | Bulbous stoneware/glass flask + narrow neck + flanged cork stopper (`pour_lip`) |
| 8 | `Manufactured` | `good.climb_piton` | Forged steel blade spike + offset carabiner eye ring (`eye_ring`, `tip`) |
| 9 | `Manufactured` | `item.parchment_map` | Rolled vellum scroll + embossed guild wax seal + tie cord (`seal`) |
| 10 | `Manufactured` | `structure.sluice_wheel` | Cast-iron spoked capstan handwheel + worm-gear pedestal (`axle`, `rim_grip`) |
| 11 | `Manufactured` | `structure.minecart` | Riveted sheet-iron ore tub + oak chassis + 4 flanged rail wheels (`bed_center`, `brake_lever`) |
| 12 | `Geological` | `material.crystal` | Cluster of 5–7 tilted hexagonal quartz/amethyst prisms (`emissive >= 0.55`) |
| 13 | `Geological` | `material.selenite_beam` | Giant translucent gypsum twin-blade megacrystal with internal cleavage planes |
| 14 | `Geological` | `material.basalt` | 6-sided columnar jointing prism with cup-and-ball conchoidal fracture step |
| 15 | `Geological` | `material.sandstone` | Cross-bedded tabular slab with ripple-marked sedimentary ledges |
| 16 | `Geological` | `good.ore_lump` | Craggy host cobble studded with iridescent chalcopyrite/galena nodules |
| 17 | `Plant` | `""` (Bioluminescent Flora) | Clustered gill-cap mushrooms + L-system spore fronds (`emissive >= 0.50`) |
| 18 | `Plant` | `species.mycelial_cord` | Anastomosing conductive rhizomorph floor web with bioluminescent nodes |
| 19 | `Creature` | `species.cave_bat` | Superquadric torso + acoustic pinnae + 4-bone skinned membrane wings (`root`, `wing_l`, `wing_r`) |
| 20 | `Creature` | `species.cave_salamander` | 6-segment blind amphibian spine + external feathery gills + flattened paddle tail |
| 21 | `Creature` | `species.cave_cricket` | Arched chitinous thorax + long saltatorial femora + sweeping sensory antennae |
| 22 | `Creature` | `species.cave_isopod` | 7 articulated overlapping dorsal tergite plates + ventral pereopods |
| 23 | `Creature` | `species.blind_cavefish` | Streamlined depigmented fusiform body + translucent fins (`tail_fin`) |
| 24 | `Creature` | `species.snare_glowworm` | Translucent ceiling larva + hanging beaded mucilage silk snare threads |
| 25 | `Cloth` | `""` (Expedition Banner) | Forged iron crossbar + 24-iteration XPBD swallowtail clan pennant |
| 26 | `Damaged` | `material.limestone` | Voronoi-chipped ashlar limestone block |
| 27 | `Damaged` | `material.metal` | Impact-dented & torn forged iron plate |

## 13.3 Twelve Coupled Procedural PBR Material Classes (`islwe_media::materials`)

Each class generates `PbrMaps` (`64×64` or `128×128` texels of `Q16.16` `albedo RGB, normal XY, roughness, metallic, ao, height`), packed into **two `RGBA8` GPU textures** (`uAlbedoAo`: `R,G,B = sRGB/linear albedo, A = ao`; `uNormalRoughMetal`: `R,G = normal XY in [0,1], B = roughness, A = metallic`) so every synthesized channel drives real-time Vulkan shading. Both `islwe_game` (via a 4×3 12-class GPU PBR atlas sampled in `presentation.frag`) and `islwe_showcase` `MUST` bind and render all 12 coupled material classes:
1. `Stone`, 2. `Wood`, 3. `Metal`, 4. `OxidizedMetal` (crevice-coupled rust/verdigris dropping `metallic` to `0.08` and raising `roughness` to `0.85`), 5. `Fabric`, 6. `Leather`, 7. `Masonry`, 8. `Biological`, 9. `WetFlowstone` (`roughness = 0.16`), 10. `EvaporiteSelenite` (`roughness = 0.09`), 11. `AnthraciteCoal` (`roughness = 0.24`), 12. `SulfurOchreCrust` (acid-drainage `yellowboy` + sulfur crystals).

---

# Part 14 — Procedural 48 kHz Physical Audio, Sabine 8-Line Hadamard FDN Acoustics, Echolocation, Adaptive Music, Unity-DC Klatt Speech, and Self-Contained Shaped Bidi Text

## 14.1 Physical Audio Synthesis (`islwe_media::audio`, $f_s = 48{,}000\text{ Hz}$)

All synthesizers output finite `[-1.0f, +1.0f]` float32 PCM (zero `NaN`/`Inf`):
1. **Modal Resonator Bank (`synthesize_modal`):** 12 dispersive Euler-Bernoulli modes $f_m = \min(0.45 f_s, \frac{\sqrt{E/\rho}}{2L} m \sqrt{1 + 0.018 m^2})$, $\alpha_m = \pi f_m \eta (1 + 0.15 m)$ for *Stone Footsteps*, *Iron Clanks*, *Crystal Chimes*, *Rock-Stress Micro-Pops*, and **Hollow-Wall Drumminess** (when solid stone thickness $t_{\text{wall}} < 1.8\text{ m}$ in front of a `SecretHollowVault` or cave, flexural stiffness scales $f_1$ by $\max(0.42, t_{\text{wall}} / 1.8\text{ m})$ and damping $\eta$ by $0.55\times$, yielding an audible low hollow boom!).
2. **1D Digital Waveguide Shaft (`synthesize_waveguide`):** Bidirectional delay lines $N = \operatorname{clamp}(\lfloor 2 L f_s / 343.0 \rfloor, 16, 8192)$ with wall reflection filter $R(z) = -0.94(0.7 + 0.3z^{-1})$.
3. **Minnaert Bubble & Stream Synthesis (`synthesize_water`):** Upward-chirping Minnaert air bubbles $f_b = 3.26 / r_b$ ($r_b \in [0.8, 5.5]\text{ mm}$) over pink-filtered stream turbulence.
4. **Additional Physical Models:** 3-cavity Helmholtz `synthesize_wind`, roaring/ember-snapping `synthesize_fire`, stick-slip `synthesize_scrape`, FM syrinx/stridulation/echolocation `synthesize_organic`, and 7 click-free `1,024`-frame crossfaded **NHPP Ambience Families** (`Hydrology, Airflow, Ecology, Settlement, Machinery, Fire, Geology`).

## 14.2 Sabine-Calibrated 8-Line Hadamard FDN Reverb, Binaural Spatialization, and Echolocation (`islwe_audio`)

1. **Topological Portal Diffraction & Low-Pass Occlusion:**
   $$L_{\text{dB}} = L_0 - 20\log_{10}(\max(1.0, d_{\text{path}})) - \sum_{\text{bends}} 4.5\text{ dB} - \sum_{\text{closed\_doors}} 18.0\text{ dB}, \qquad f_c = \operatorname{clamp}\!\left(18{,}000 \cdot 2^{-0.65 (N_{\text{bends}} + 2 N_{\text{closed\_doors}})},\; 350,\; 18{,}000\right)\text{ Hz}$$
2. **Binaural ITD/ILD 5-Bus Mixer, Head/Pinna Rear Cueing & 6-Tap Early Reflections (`256` Stereo Frames $= 5.33\text{ ms}$):**
   - Buses: `Master, Music, Ambience, Sfx, Dialogue`. Supports mono and interleaved stereo voices, priority stealing (`Dialogue > Sfx > Ambient`), interaural time delay $\Delta n_{\text{ITD}} = \lfloor 0.00062 f_s \sin\theta_{\text{az}} \rfloor$ ($\pm 30$ samples), constant-power head-shadow panning, and outer-ear **head/pinna rear-hemisphere diffraction cueing** ($f_{\text{pinna}} = 1{,}650 + 18{,}350\,u_{\text{front}}^2\text{ Hz}$ where $u_{\text{front}} = \frac{1}{2}(1 + \cos\theta_{\text{az}})$, rolling off rear sources above $c / D_{\text{head}} \approx 1.65\text{ kHz}$).
   - **6-Tap Image-Source Cavern Early Reflections (`EarlyReflections`):** Precedes the diffuse FDN tail with 6 lateral, floor, and ceiling discrete reflection taps scaled from the chamber mean free path $\bar{\ell} = 4V / S$ (`[1.8, 28.0] m`).
3. **Sabine-Calibrated 8-Line Walsh-Hadamard Feedback Delay Network (`FdnReverb`):**
   - Prime delay lines $L_k \in \{1481, 1877, 2311, 2803, 3371, 4007, 4793, 5653\}$ frames coupled via orthogonal normalized Walsh-Hadamard matrix $\frac{1}{\sqrt{8}}\mathbf{H}_8$ with one-pole high-frequency rock-wall absorption.
   - Dynamically driven by local chamber volume $V$ and rock absorption $\bar{\alpha}$ (`0.03` wet flowstone $\to$ `0.18` mudstone/timber):
     $$\text{RT}_{60} = \operatorname{clamp}\!\left(\frac{0.161 V}{\max(1.0, S \bar{\alpha})},\; 0.14\text{ s},\; 4.80\text{ s}\right), \qquad g_k = 10^{-3 L_k / (f_s \cdot \text{RT}_{60})}$$
4. **Hammer-Tap Echolocation Early Reflection:** Emits a discrete primary reflection tap at $\tau_{\text{echo}} = 2 d_{\text{ray}} / 343.0\text{ s}$ from the nearest facing chasm/shaft surface so players can gauge pit depth by ear in pitch blackness!

## 14.3 Adaptive Cultural Music Composer (`ALG-MUSIC-DP-v1`)

3 cultural grammars (`Delver` 4/4 Dorian above D3 `MIDI 50`, `bar_steps = 8`, pulses `5` or `7`; `Deepfolk` 5/4 Phrygian above E3 `MIDI 52`, `bar_steps = 10`, pulses `5` or `7`; `Plucked Chamber` 3/4 Aeolian above A2 `MIDI 45`, `bar_steps = 6`, pulses `4` or `5`) solved via deterministic Dynamic Programming voice-leading (`compose_adaptive_music(key, culture, now, section_id, tension_q16, danger_q16, duration_ms)`):
- **Inputs & Phrase Geometry:** `num_bars = clamp(duration_ms / 2400, 1, 6)`, `steps = bar_steps * num_bars`. `FastPrng(key, "ISLWE/AUDIO/MUSIC", section_id * 7919 + now.ticks / 2000)` rotates per-bar Bjorklund Euclidean rhythms $E(\text{bar\_pulses}, \text{bar\_steps})$ (leaving breathing cadence rests when `danger_q16 < 24000`) and seeds melodic arch targets across `10` scale degrees (`1.5` octaves, `target_deg[0] = (section_id % 2 == 0) ? 0 : 4`, `target_deg[steps - 1] = (section_id % 3 == 2) ? 0 : 2`).
- **DP State Space & Cost Function:** State `dp[t][d]` for step $t \in [0, \text{steps})$ and degree $d \in [0, 9]$ initializes `dp[0][d] = |d - target_deg[0]| * 10` and transitions via:
  $$\text{cost}(p \to d) = dp[t-1][p] + \text{repeat\_pen}(p == d ? 6 : 0) + \text{leap\_pen}(|d - p|, \text{tension\_q16}) + 4\,|d - \text{target\_deg}[t]|$$
  where $\text{leap\_pen}(\ell) = 3\ell$ for $\ell \le 2$ else $\ell \cdot (\text{tension\_q16} > 32768 ? 5 : 9)$. Backtracking the minimum-cost terminal state emits deterministic `midi_notes` verified for repeat determinism, scale membership, and tension/danger response across all 3 cultures in Gate 7 (§20.1).

## 14.4 Pure-`Q16.16` Unity-DC Klatt Formant Cascade Speech Synthesis (`islwe_media::voice`)

### 14.4.1 Honest Disclosure
   - Reports `VoiceClaim::DiagnosticParametricFormant` (`"VOICE-KLATT-DIAGNOSTIC-v2"`).

### 14.4.2 G2P & Explicit Formant/Bandwidth Table ($F_1, B_1, F_2, B_2, F_3, B_3$ in Hz, `canonical_klatt_formant_table`)
   - `AA:(720,92, 1090,105, 2440,145)` | `AE:(655,88, 1720,112, 2410,145)` | `AH:(590,88, 1220,108, 2390,145)` | `AO:(565,88, 845,95, 2410,145)`
   - `EH:(530,84, 1840,114, 2480,145)` | `ER:(480,88, 1345,108, 1685,132)` | `EY:(diphthong EH->IY)` | `IH:(395,80, 1985,114, 2555,150)`
   - `IY:(285,74, 2295,114, 3010,158)` | `OW:(diphthong AO->UW)` | `UW:(315,78, 870,94, 2240,135)`
   - `L:(365,88, 1060,115, 2660,155)` | `R:(415,88, 1280,115, 1625,138)` | `M:(260,110, 980,150, 2250,175)` | `N:(270,110, 1680,155, 2530,180)` (nasals coupled with `270 Hz` nasal pole `r_np` / `465 Hz` nasal zero `z_nz`)
   - Parallel frication (`2200–5800 Hz`) for `S/SH/F/TH/HH/V/DH/Z` and `25 ms` closure (`1,200` samples) + burst for `P/T/K/B/D/G`.

### 14.4.3 Deterministic Fixed-Point Unity-DC Cascade Filter (Zero `-41 dB` Attenuation & Zero `<cmath>`)
   The vocal tract runs a 5-formant unity-DC cascade `r1..r5` (`F1..F3` phoneme-driven + vocal-tract-scaled `F4 = 3480 Hz / B4 = 215 Hz`, `F5 = 4150 Hz / B5 = 280 Hz`), fed by pre-cascade subglottal chest warmth (`r_chest = 165 Hz / 130 Hz`) and a cross-faded nasal pole-zero branch (`r_np = 270 Hz / 105 Hz`, `AntiResonatorQ16 z_nz = 465 Hz / 175 Hz` with anticipatory/carryover vowel nasalization), plus parallel `p2`/`p3` articulation and a 3-band consonant frication bank (`2400 / 3250 / 5150 Hz`). Each `CascadeResonatorQ16` computes pure-integer `Q30` Taylor `exp_neg_q30_small` and `cos_q30_small` coefficients quantized to internal `Q28` (`r2_q28`, `b1_q28`, `a_q28 = 2^28 - b1_q28 + r2_q28`) and steps `Q24` filter state (`y_q24 = round((a_q28 * x_q24 + b1_q28 * y1_q24 - r2_q28 * y2_q24) / 2^28)`) while exposing exact unity-DC public `Q16.16` coefficients (`a_q16 + b1_q16 - r2_q16 == 65536` identically), followed by exact lip radiation `y_out[n] = y_5[n] - mul_q16(62915LL, y_5[n-1])`. Subtitles `MUST` always derive directly from `plan.surface_nfc`.
   - **Expressive Per-Clause ToBI Prosody, 744-Word ARPAbet Lexicon & Connected-Speech Allophony:** Segments text at punctuation/conjunctions into `ClauseSpan` intonation phrases (`CommaContinuation` `L-H%` pre-boundary rise + fresh F0 reset, `DeclarativeStop` `!H*` downstepped nuclear accents + `L-L%` cadence, `YesNoQuestion` `L* H-H%` interrogative rise, `WhQuestion` early focus peak, and `Exclamation` `H*!` expanded register); resolves primary/secondary/unstressed lexical stress (`0` schwa reduction vs. `1` nuclear prominence) via a 744-word ARPAbet stress lexicon (provenance unconfirmed; licensing audit pending) plus morphological prefix/suffix rules; applies `28 ms` voiced intervocalic alveolar flapping (`P_DX` `[ɾ]` in `"water"`, `"steady"`, cross-word sandhi), post-`/s/` stop de-aspiration, softened coda stops, dynamic Fant-LF open quotient (`OQ`), segmental microprosody, and pre-phrase inhalation whispers.

### 14.4.4 Optional Presentation-Layer Offline OS Speech Extension (`islwe_audio::synthesize_speech_48k`)
   - Built-in deterministic `islwe_media::voice::synthesize_klatt_speech` (`VOICE-KLATT-DIAGNOSTIC-v2`, `744`-word lexicon) `MUST` be the default voice backend on all platforms (including Windows). Alongside it, interactive presentation (`Layer 6`, `islwe_audio`) `MAY` expose opt-in `VoiceEngineMode::NaturalOfflineOs` (`"VOICE-SAPI5-OFFLINE-48KHZ"` on Windows via `Shift+V` or `--natural-voice`, using built-in offline COM `ISpVoice` enumerating `Speech_OneCore\Voices` + `SPCAT_VOICES` to match gender/persona from `pitch_hz` & `voice_seed`, driving clause-by-clause SAPI5 `<rate>`/`<pitch>`/`<volume>`/`<emph>`/`<silence>` prosody contours into `CreateStreamOnHGlobal` at `48,000 Hz` PCM with `175 Hz` vocal-chest warmth and dynamic `>4.8 kHz` sibilance de-essing, zero external libraries, zero network calls, zero temporary files).
   - Output is routed directly through per-voice binaural ITD/ILD spatialization, portal low-pass occlusion, and Sabine 8-line Walsh-Hadamard FDN cavern reverb, with live user toggle (`Shift+V` / Showcase `VOICE` selector) and automatic deterministic fallback to `VOICE-KLATT-DIAGNOSTIC-v2` on headless/POSIX hosts without altering `identity_hash` or `gameplay_hash`.

## 14.5 Self-Contained Multilingual Catalog, Contextual Arabic Shaper, Bidi Resolver, and `R8` Glyph Atlas (`islwe_text`)

To render `en` (English LTR), `en-XA` (accented $+35\%$ pseudo-locale), and `ar` (Arabic RTL) with **zero external `.ttf` font files or font libraries**:

1. **Embedded Locales:** `en` (`"ui.ok"->"OK"`, `"ui.new_world"->"New Subterranean World"`, `"ui.pause"->"Paused"`), `ar` (`"ui.ok"->"موافق"`, `"ui.new_world"->"عالم جوفي جديد"`, `"ui.pause"->"متوقف مؤقتا"`), and `en-XA` (`"[!! ÓĶ !!]"`).
2. **Self-Contained Accented Latin Diacritic Composer (`U+00C0`–`U+017F`, `U+1E7D`, `U+2014`):**
   Maps all 64 Latin-1 Supplement (`U+00C0..U+00FF`) and all 128 Latin Extended-A (`U+0100..U+017F`, including `Ć/ć` `U+0106/0107`) code points—plus `ṽ` (`U+1E7D`) and em-dash `—` (`U+2014`)—to `(base_ascii_upper, AccentKind::{None, Acute, Grave, Circumflex, Diaeresis, Tilde, Ring, Cedilla, Macron, Breve, DotAbove, Ogonek, Caron, DoubleAcute, Stroke})`, blitting the `5×7` ASCII base glyph into rows `4..10` of an `8 × 14` atlas cell and blitting diacritic marks above (`Acute={0x04,0x02}`, `Grave={0x02,0x04}`, `Circumflex={0x04,0x0A}`, `Diaeresis={0x0A,0x00}`, `Tilde={0x05,0x0A}`, `Ring`: 3-row hollow diamond at `(3,0),(2,1),(4,1),(3,2)`) or below (`Cedilla={0x04,0x0C}` at rows `11..12`).
3. **Self-Contained Arabic Contextual Joining & `8 × 12` Glyph Synthesis (`U+0621`–`U+064A`):**
   - **Joining Classification:**
     - `NonJoining`: `0x0621` (Hamza `ء`).
     - `RightJoining` (joins preceding dual-joining letter only, never following): `0x0622..0x0625, 0x0627` (Alef forms `آ أ ؤ إ ا`), `0x0629` (Teh Marbuta `ة`), `0x062F..0x0632` (`د ذ ر ز`), `0x0648` (Waw `و`), and `0x0649` (Alef Maksura `ى`, modeled as final/isolated right-joining in standard orthographic position).
     - `DualJoining` (joins both right and left neighbors): `0x0626` (`ئ`), `0x0628` (`ب`), `0x062A..0x062E` (`ت ث ج ح خ`), `0x0633..0x063A` (`س ش ص ض ط ظ ع غ`), `0x0641..0x0647` (`ف ق ك ل م ن ه`), `0x064A` (`ي`), with `0x0640` (`ـ` Tatweel) extending baseline row `8`. Mandatory ligature: `Lam (0x0644) + Alef (0x0622/23/25/27)` combines into single `LamAlef` glyph (`لا`).
   - **Contextual Form Selection:** Given previous non-transparent char $P$, current char $C$, and next $N$: `joins_prev = (C is RightJoining || C is DualJoining) && (P is DualJoining)`, `joins_next = (C is DualJoining) && (N is RightJoining || N is DualJoining)` $\to$ `0=Isolated (!joins_prev && !joins_next)`, `1=Final (joins_prev && !joins_next)`, `2=Initial (!joins_prev && joins_next)`, `3=Medial (joins_prev && joins_next)`.
   - **Procedural `8 × 12` Stroke-Grid Rasterizer:** Each Arabic base letter is defined in code with distinct stroke geometry and dot patterns (`0, 1_above, 2_above, 3_above, 1_below, 2_below`):
     - `Alef`: vertical stem col `4` rows `1..8`; `Beh/Teh/Theh/Noon/Yeh`: shallow boat cup rows `6..8` + corresponding `1_below / 2_above / 3_above / 1_above / 2_below` dots; `Jeem/Hah/Khah`: eyebrow arch rows `4..6` + C-bowl `7..10` + dot; `Dal/Thal`: compact baseline angular hook rows `5..8` (no descender, `Thal` adds `1_above`); `Reh/Zain`: sweeping diagonal crescent descending below baseline rows `6..11` (`Zain` adds `1_above`, visually distinct from `Dal/Thal`); `Seen/Sheen`: 3-tooth comb rows `6..8` + bowl; `Sad/Dad/Tah/Zah`: oval loop cols `2..5` rows `5..8`; `Ain/Ghain`: upper c-hook + lower loop; `Feh/Qaf`: small upper loop rows `4..6` + baseline bowl + `1_above/2_above` dots; `Kaf`: tall stem + inner mini-stroke; `Lam`: tall stem col `5` rows `1..8` + left hook; `Meem`: closed circle rows `6..8` + tail; `Heh/TehMarbuta`: closed loop rows `5..8`; `Waw`: upper loop rows `5..7` + descending tail `8..10`.
     - When `joins_prev == true`, draw right-side baseline connector pixel run on row `8` (`cols 5..7`); when `joins_next == true`, draw left-side baseline connector on row `8` (`cols 0..2`) and suppress terminal left bowl!
4. **UAX #9 Bidi Visual Reordering (Supported Script Repertoire) & `512 × 512` `VK_FORMAT_R8_UNORM` Atlas:** `resolve_bidi` implements the UAX #9 Bidirectional Algorithm across all 23 `BidiClass` categories over the engine's supported script repertoire—ASCII/Latin (`U+0000`–`U+024F`, `U+1E00`–`U+1EFF`), Greek/Cyrillic (`U+0370`–`U+058F`), Hebrew (`U+0590`–`U+05FF`, `U+FB1D`–`U+FB4F`), Arabic (`U+0600`–`U+06FF`, `U+0750`–`U+077F`, `U+08A0`–`U+08FF`, `U+FB50`–`U+FDFF`, `U+FE70`–`U+FEFC`), combining diacritics/Hebrew/Arabic NSMs, common punctuation/currency/separators (`U+060C` `CS`, `U+066B`/`U+066C`/`U+0600`–`U+0605` `AN`, `U+066A`/`U+00B0`/`U+00B1` `ET`, `U+00A0` `CS`, `U+2212` `ES`, `LRM`/`RLM`/`ALM`, `BN`), explicit bidi controls, and 15 BD16 paired brackets (`()`, `[]`, `{}`, `U+2329`/`U+232A` canonically mapped to `U+3008`/`U+3009`, `U+27E8`/`U+27E9`, `U+3008`–`U+301B`, `U+FD3E`/`U+FD3F`); code points outside this repertoire default to `ON` rather than bundling the full Unicode `DerivedBidiClass.txt`/`BidiBrackets.txt` tables. Algorithm stages: paragraph splitting & first-strong detection (`P1`–`P3`), explicit embeddings/overrides/isolates with 125-depth status stack & overflow counters (`X1`–`X8`), explicit removal (`X9`), level runs & isolating run sequences (`X10`), weak-type & numeric resolution (`W1`–`W7`), BD16 paired-bracket resolution with 63-opener limit & NSM propagation (`N0`), neutral/isolate resolution (`N1`–`N2`), implicit levels (`I1`–`I2`), full `S`/`B`/trailing whitespace+isolate level reset (`L1`), contiguous run reversal (`L2`), and odd-level bracket mirroring (`L4`, 18 bracket/chevron pairs). Rasterized glyphs pack into the `512 × 512` `R8_UNORM` GPU atlas rendered by `hud_pipeline`.

---

# Part 15 — Real-Time Asynchronous Infinite 3D Volumetric Chunk Streamer (`3×3×3` LOD0 + `5×5×5` Megachamber LOD1) and Floating-Origin Runtime

## 15.1 Unbounded 3D Chunk Lattice `(cx, cy, cz)`, Async Worker Meshing, and `StreamDirector`

The interactive subterranean universe partitions $\mathbb{R}^3$ into unbounded signed 64-bit 3D chunk coordinates $(c_x, c_y, c_z) \in \mathbb{Z}^3$ of exact binary extent $S = 32.768\text{ m}$ (`32,768 mm`), paired with unbounded `MacroCoord` shifts ($1{,}073.74\text{ km}$ per macro step):

1. **Exact Integer `chunk_world_position(cx, cy, cz)`:**
   Calls `chunk_to_world_center(macro_shift, {cx, cy, cz})` (§3.6)—100% integer `floor_div`/`floor_mod` arithmetic with **zero `<cmath>` calls**. Because `sample_stratum` folds and faults in 3D (§6.3), horizontal exploration (`cy = 0`) traverses tilted formations while vertical descent (`cy < 0` via vadose shafts, dungeon stepwells, and mine hoists) plunges across all 6 crustal depth regimes!
   *(CLI two-argument `--chunk X Z` maps to `(X, 0, Z)`, while `--chunk3 X Y Z` targets any 3D coordinate directly.)*
2. **Three-Tier Volumetric Residency & Eviction Policy (`LOD0` + `LOD1` + `LOD2`):**
   - **Inner `3 × 3 × 3` Cube (`27` chunks, `98.304 m` edge):** Pinned at full `LOD0` (`32³` `1.024 m` cells) with full `R4` entity collision, point lights, shadow casters, and interactive props; never evicted while inside the active `3³` cube.
   - **Outer `5 × 5 × 5` Horizon Shell (`98` shell slots out to `163.840 m`):** Scheduled selectively at coarse `LOD1` (`16³` `2.048 m` cells) for sightline-connected chunks across every quality tier (never collapsed by quality-tier cache scaling) and prioritized below `LOD0` during LRU eviction.
   - **Far `7 × 7 × 7` Megachamber Horizon (`LOD2`, `8³` `4.096 m` cells):** Scheduled for long sightlines within the active quality-tier cache budget (`kMaxCachedChunkMeshes = 96` default for `High`, scaled across tiers: `Low = 48`, `Medium = 64`, `High = 96`, `Ultra = 160`; `kMaxCachedChunkPlans = 320`); evicted first in strict LRU order (`LOD2` $\to$ non-pinned `LOD1` $\to$ out-of-cube `LOD0`).
3. **Asynchronous `StreamDirector` State Machine (`islwe_world::streaming`) & Static Per-Chunk GPU Buffers:**
   - Tracks `StreamItemKey { StreamableKind, RegionId, ChunkCoord3D, uint8_t lod }` across `Unrequested -> Queued -> Loading -> ReadyToCommit -> Resident -> Unloaded`.
   - Background worker threads (`JobSystem`) execute `ensure_plan` and `extract_chunk_surface` off the render thread; completed chunk meshes upload once into per-chunk `DEVICE_LOCAL` static GPU vertex/index buffers keyed by full 64-bit `(macro_x/y/z, cx/cy/cz, lod)` (`VulkanRenderer::upload_chunk_mesh` / `evict_chunk_mesh`, rendered with instanced per-chunk observer-relative offset in vertex binding `1`) and are evicted in lockstep with CPU cache LRU eviction, `Dcal` edits, and `shift_macro`.
   - `commit_barrier()` atomically promotes completed chunks to `Resident` at the start of a frame with **zero main-thread stalls** (`main_thread_mesh_stalls == 0`).
   - `prefetch(PrefetchQuery)` projects 3D velocity `(vx, vy, vz)` up to `6` chunks ahead along open $\mathbb{Z}^3$ portals; `evict_to_budget()` evicts non-pinned LRU meshes to the active tier cache budget (`48`–`160`, `320` plans).

## 15.2 Per-Chunk Causal 3D Plan (`ChunkPlan`) & True 3D Volumetric SDF (`eval_world_sdf_3d`)

When `ensure_plan(cx, cy, cz)` executes for chunk $(c_x, c_y, c_z)$:
1. **Invoke Real Engine Generators:**
   - Query `geo = sample_geology(geo_ctx, world_pos)`, `cq = sample_cave(cave_ctx, world_pos)`, `hq = sample_hydrology(hydro_ctx, world_pos)`, and all 6 shared faces (`±X, ±Y, ±Z`) via `compute_shared_portal_3d` (§7.3).
   - Select causal `ChunkArchetype` $\in \{ \text{NaturalCavern}, \text{AncientDungeon}, \text{DelverMine}, \text{CrystalRift}, \text{SeleniteGeode}, \text{FloodedGrotto}, \text{LavaTubeGallery}, \text{AbyssalVentChamber}, \text{SubterraneanSettlement} \}$ from geology/hydrology/portal rules (with optional origin-crossroads landmark presets, e.g., `(0,0,0)` `AncientDungeon`, `(1,0,0)` `DelverMine`, `(-1,0,0)` `CrystalRift`, `(0,-1,0)` `FloodedGrotto`, `(0,0,1)`/`(1,0,1)` `SubterraneanSettlement`).
   - Run `generate_dungeon`, `plan_mine`, `generate_cave_skeleton`, or `plan_settlement` when applicable, compile constructed chambers/passages/alcoves into a balanced binary `SdfGraph` BVH, and map all 12 `RockUnit`s and 8 `CaveProcess`es to physically grounded linear rock albedos, wetness, iridescence, and bioluminescent/crystal spectra.
2. **Unified Chunk-Local Volumetric SDF Evaluation (`eval_world_sdf_3d` / `ChunkEvalAccelerator::eval_plans_mm` & Exact-mm `eval_collision_sdf_mm`):**
   Both authoritative collision/physics (`eval_collision_sdf_mm`, uniting exact signed 64-bit millimetre `Vec3Mm` terrain evaluation with `binary64` prop/entity/talus/shoring colliders) and Surface Nets meshing (`extract_chunk_surface`) evaluate the **single unified world field** in chunk-relative integer millimetres across the $3 \times 3 \times 3$ neighbor `ChunkPlan`s (eliminating global float32 precision loss even at `cx = 30,000`):
   ```cpp
   // Conceptual architecture of eval_world_sdf_3d / eval_world_sdf_mm over 3x3x3 neighbor ChunkPlans:
   float d_void = +16.384f; // Background is 100% solid host rock everywhere in R^3!
   for (const ChunkPlan* nb : neighbor_plans_3x3x3) {
       if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
       // 1. Central chamber shell + compiled SdfGraph WITH SCOPED LOCAL FLOOR (never seals cy - 1!):
       float d_ch = eval_chamber_and_sdf_graph(*nb, wx, wy, wz);
       float y_fl = nb->local_floor_y(wx, wz); // Depressed smoothly across river channels
       d_ch = std::max(d_ch, y_fl - wy);       // Scoped strictly inside d_ch < 0!
       d_void = smin(d_void, d_ch, 1.25f);
       // 2. Horizontal N/S/E/W portal & skeleton capsules (+3.2 m border overlap, local floor cut):
       for (const SdfCapsule& cap : nb->horiz_capsules) {
           if (!cap.bounds.contains(wx, wy, wz)) continue;
           float h_param = 0.0f;
           float dc = eval_capsule(cap, wx, wy, wz, h_param);
           float cap_fl = std::lerp(cap.floor_a, cap.floor_b, h_param);
           dc = std::max(dc, cap_fl - wy);
           d_void = smin(d_void, dc, 1.15f);
       }
   }
   // 3. Vertical Up/Down shafts, pitch series & hoist shafts (applied AFTER chamber floors
   //    so vertical shafts punch cleanly through floors between cy and cy - 1!):
   for (const ChunkPlan* nb : neighbor_plans_3x3x3) {
       if (!nb || !nb->expanded_bounds_3d.contains(wx, wy, wz)) continue;
       for (const SdfCapsule& shaft : nb->vertical_shafts) {
           if (!shaft.bounds.contains(wx, wy, wz)) continue;
           float h_unused = 0.0f;
           d_void = smin(d_void, eval_capsule(shaft, wx, wy, wz, h_unused), 0.85f);
       }
   }
   // 4. Apply sparse Dcal brick overrides (mining, collapse talus) + interior-rock fast early-out:
   d_void = apply_sparse_dcal_edits(d_void, g_mm);
   if (d_void > 2.4f || d_void < -3.2f) return d_void; // Exact at d == 0 isosurface!
   // 5. Add deterministic WorldKey-keyed Q16.16 rock fracture/strata relief (zero <cmath>):
   return d_void + rock_geological_relief_mm(world_key, g_mm);
   ```

## 15.3 3D Floating-Origin Rebasing, Dynamic 16-Light Gather, and Multi-Slice Radar

1. **3D Floating-Origin Rebasing (`update_player`):**
   Player coordinates `(lx, ly, lz)` are maintained relative to `(origin_cx * 32.768f, origin_cy * 32.768f, origin_cz * 32.768f)`. Whenever `dcx = floor(lx / 32.768f)`, `dcy = floor(ly / 32.768f)`, or `dcz = floor(lz / 32.768f)` is non-zero, `origin_c += dc` and `l -= float(dc) * 32.768f` across all three axes `(X, Y, Z)`, shifting active `LOD0`/`LOD1` meshes and lights seamlessly on that frame.
2. **Dynamic 16-Light Gather:** Sorts point lights across the active $3 \times 3 \times 3$ chunks by distance + frustum visibility and uploads the closest `16` lights to `SceneLights`.
3. **Multi-Slice 2D/3D Underground Radar (`map_snapshot(radius, slice_dy)`):** Returns `(2*radius + 1)^2` `ChunkMapEntry` records at elevation `origin_cy + slice_dy`, exposing `(cx, cy, cz, archetype, portal_n/s/e/w/up/down, resident, has_water, has_ore, gas_hazard, rock_name)`.

## 15.4 Extended Volumetric LOD (`LOD2`), Flooded-Hole Waterfalls, Survival/Respawn, and Epistemic Checkpoint Beacon

1. **Three-Tier Volumetric Horizon (`LOD0` $3^3$, `LOD1` $5^3$, `LOD2` $7^3$) & Frontier Bulkheads:** Outer `7×7×7` chunks (`4.096 m` cells) extend cavern sightlines to `229 m`, while `PortalBulkheadCap` seals any open portal bordering a non-resident chunk so empty void is never exposed.
2. **Polar-Snapped Flooded-Hole Waterfalls:** In phreatic/sump chunks ($c_y < 0$) with open `portal_down`, water grid vertices within $R_{\text{stitch}}$ snap radially onto a circular weir stitched to a 5-ring polar meniscus and plunging 3D cylindrical waterfall into $(c_x, c_y - 1, c_z)$.
3. **Lethal Survival Physiology, Checkpoint Breadcrumbs (`Key K`), and Explored-Only Return Beacon (`Key X`):**
   - Fall trauma, predator attacks, drowning, chokedamp asphyxiation, pressure-plate dart traps, firedamp blasts, and Hoek-Brown over-mining roof spalls reduce player health down to `0 HP`, triggering automatic (or `Space` instant) `100% HP` respawn at the active **Checkpoint Breadcrumb Waystone** (or `(0,0,0)` Sanctum if unset).
   - `record_player_exploration` builds an epistemic navigation graph strictly from physically traversed positions and short line-of-sight (`<= 6.5 m`) observed floor nodes. Activating the **Return Path Beacon** (`Key X`) runs A* exclusively over this explored graph with directed reverse-traversability checks (refusing to route across unexplored chunks or up sheer vertical drops lacking a climbable shaft ladder/rope) and renders a glowing 3D directional chevron trail back to the Breadcrumb.
4. **Interactive Hoists, Telegraphed Traps, Sluice Surges, XPBD Props, Timber Shoring & Hoek-Brown Collapse:** Includes operable `HoistLift` shaft cages in `DelverMine` shafts, visibly protruding `35 mm` bronze-rimmed `PressureTrap` plates (crouch-safe & piton-wedgeable), continuous `SluiceWheel` hydrodynamic water surges with current drag, swinging XPBD `HangingLantern`s & stacked `SupplyCrate`s, player-erected `TimberShoringPost`s (`Key 4`), hammer-impact ballistic sparks, waterfall spray mist, and over-excavation `Hoek-Brown` roof breakout arches depositing solid `TalusMound` rubble piles and tumbling `SpallBoulder`s.
5. **Wet Dielectric Clearcoat PBR, 12-Tap Contact-Hardening Cubemap PCF & Snell's Window (`presentation.frag`):** As listed verbatim in §16.3 (synchronized directly from `islwe_render_vk/shaders/presentation.frag` via `scripts/sync_spec.py`), the production fragment shader implements an energy-conserving dielectric water-film clearcoat lobe (`F0 = 0.021`, `roughness = 0.056`) over damp rock/masonry/timber/flowstone, 12-tap spatially-rotated isotropic disk cubemap PCF with radial contact hardening, multi-light specular mirror glints across rippled water, 4×3 12-class PBR atlas sampling, and underwater **Snell's Window (`48.6°` critical angle)** total internal reflection.

---

# Part 16 — Production Vulkan 1.3 GGX PBR Renderer, 6-Face Point-Light Depth Cubemap Shadows, Verbatim GLSL 460 Shaders, and UTF-8/Arabic 2D HUD (`islwe_render_vk`)

## 16.1 Swapchain SRGB Rule, 6-Face Omnidirectional Lantern Shadow Cubemap, Legacy Fallback, and 48-Byte Vertex

1. **Swapchain, Vulkan 1.3 Dynamic Rendering & Legacy Vulkan 1.1/1.2 Fallback:**
   - Primary path uses Vulkan 1.3 `VK_KHR_dynamic_rendering` (`vkCmdBeginRendering`) and `VK_KHR_synchronization2` (`vkCmdPipelineBarrier2`, `vkQueueSubmit2`). When running on a Vulkan 1.1/1.2 driver lacking `dynamicRendering` or `synchronization2` (or when `RendererInitOptions::force_legacy_render_pass == true` for automated verification), the renderer automatically falls back to explicit `VkRenderPass` + `VkFramebuffer` subpass synchronization with identical shader pipelines and draw commands.
   - Prefer `VK_FORMAT_B8G8R8A8_SRGB` or `VK_FORMAT_R8G8B8A8_SRGB` (`is_srgb = true`), `VK_PRESENT_MODE_FIFO_KHR`, `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT`, cave-black linear clear `{0.0015f, 0.0022f, 0.0045f, 1.0f}`, and `VK_FORMAT_D32_SFLOAT` main depth buffer (`VK_COMPARE_OP_LESS`).
   - Output linear ACES-tonemapped RGB directly when `is_srgb == true`, applying `pow(mapped, 1.0 / 2.2)` **only** when `is_srgb == false`.
2. **6-Face Omnidirectional Point-Light Depth Cubemap (`uLanternShadow`):**
   - Allocates a 6-layer cube-compatible depth image (`512 × 512 × 6` default, quality-tier configurable via `reconfigure_shadow_cubemap` down to `256²` Medium or `1×1×6` pre-cleared `1.0f` on Low, `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`, `VK_FORMAT_D16_UNORM`, viewed as `VK_IMAGE_VIEW_TYPE_CUBE` at `binding = 2` via `samplerCube`).
   - Before the main pass, renders nearby shadow-casting geometry into the 6 standard $90^\circ$-FOV linear perspective cubemap faces (`±X, ±Y, ±Z`, near plane `0.10 m`, far plane `max_shadow_r = max(light_pos_radius.w * 2.0, 10.0)`) centered at `light_pos_radius.xyz`, writing normalized linear radial distance `gl_FragDepth = clamp(length(v_world_pos - light_pos) / max_shadow_r, 0.0, 1.0);`—eliminating paraboloid nonlinear triangle-warping artifacts completely! (`QualityTier::Low` binds the pre-cleared `1×1×6` `1.0f` cubemap and skips the 6-face shadow render pass completely without touching `gameplay_hash`.)
3. **48-Byte Smooth-Normal `GpuPresentationVertex` + Per-Chunk Instanced Offset (Binding `1`):**
   ```cpp
   struct GpuPresentationVertex {
       float x, y, z;       // location 0: VK_FORMAT_R32G32B32_SFLOAT    (offset 0)  - chunk/local meters
       float nx, ny, nz;    // location 1: VK_FORMAT_R32G32B32_SFLOAT    (offset 12) - analytical smooth normal
       float u, v;          // location 2: VK_FORMAT_R32G32_SFLOAT       (offset 24) - UV or (100+mat_id+20*lod_tier, ao)
       float r, g, b, a;    // location 3: VK_FORMAT_R32G32B32A32_SFLOAT (offset 32) - RGB/emissive, A=wetness/SSS
   }; // sizeof(GpuPresentationVertex) == 48 bytes
   ```
   Vertex binding `1` supplies per-instance `vec3 in_chunk_offset` (`location = 4`, `{0,0,0}` for dynamic draws and observer-relative chunk offset for static `DEVICE_LOCAL` chunk buffers). World material tags encode `u = 100.0f + mat_id + 20.0f * lod_tier` (`lod_tier in {0, 1, 2}`): `0 = Strata Rock`, `1 = Ashlar Masonry`, `2 = Mine Timber`, `3 = Forged Iron`, `4 = Translucent Crystal/Selenite`, `5 = Caustic Refractive Water`, `6 = Bioluminescent Flora/Glowworm`, `7 = Wet Calcite Flowstone`, `8 = Iridescent Sulfide Ore`, `9 = Gold/Brass Safety-Lamp Hardware`, `10 = Translucent Calcite Drapery`.

## 16.2 Perspective Matrix, 128-Byte Push Constants, and Descriptor Set `0` Layout

1. **Right-Handed Vulkan `[0, 1]` Y-Flipped Perspective Matrix (`column-major float m[16]`):**
   $f = 1 / \tan(\theta_y / 2)$, $a = W / H$, $z_n = 0.10\text{ m}$, $z_f = 256.0\text{ m}$:
   $P_{0,0} = f / a$, $P_{1,1} = -f$, $P_{2,2} = z_f / (z_n - z_f)$, $P_{2,3} = -1$, $P_{3,2} = z_n z_f / (z_n - z_f)$.
2. **128-Byte Push Constants:** `mat4 mvp` (64B), `vec4 camera_pos_mode` (16B: `xyz` eye, `w = 1.0` world vertex-tagged else `0.0` UV PBR), `vec4 light_pos_radius` (16B), `vec4 fog_color_density` (16B), `vec4 key_color_shade` (16B).
3. **Descriptor Set `0` Layout (Full Multi-Channel PBR + Lights + Cubemap Shadows):**
   - `binding = 0`: `sampler2D uAlbedoAo` (`RGBA8`: `RGB = albedo, A = ao` from `islwe_media::materials`)
   - `binding = 1`: `std140 uniform SceneLights` (**exact `544` bytes**: `vec4 meta` `[0..15]`, `vec4 env_params` `[16..31: dust_scatter, piezo_flash, ch4_halo, silt_turbidity]`, `vec4 pos_rad[16]` `[32..287]`, `vec4 col_int[16]` `[288..543]`)
   - `binding = 2`: `samplerCube uLanternShadow` (`512×512×6` linear radial depth cubemap)
   - `binding = 3`: `sampler2D uNormalRoughMetal` (`RGBA8`: `RG = tangent normal XY, B = roughness, A = metallic` from `islwe_media::materials`).

## 16.3 Verbatim GLSL 460 Shadow & Cook-Torrance GGX 3D Presentation Shaders

*(All six GLSL 460 shader listings below are synchronized verbatim from `islwe_render_vk/shaders/` and checked automatically by `scripts/sync_spec.py --check`.)*

### Lantern Shadow Cubemap Vertex Shader (`shadow_cube.vert`)

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/shadow_cube.vert -->
```glsl
#version 460
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_offset;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
layout(location = 0) out vec3 v_world_pos;
void main() {
    vec3 world_pos = in_pos + in_offset;
    v_world_pos = world_pos;
    gl_Position = spc.face_vp * vec4(world_pos, 1.0);
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/shadow_cube.vert -->

### Lantern Shadow Cubemap Fragment Shader (`shadow_cube.frag`)

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/shadow_cube.frag -->
```glsl
#version 460
layout(location = 0) in vec3 v_world_pos;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
void main() {
    gl_FragDepth = clamp(length(v_world_pos - spc.light_pos_maxr.xyz) / spc.light_pos_maxr.w, 0.0, 1.0);
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/shadow_cube.frag -->

### Main 3D Vertex Shader (`presentation.vert`)

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/presentation.vert -->
```glsl
#version 460
invariant gl_Position;
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_rgba;
layout(location = 4) in vec3 in_offset;
layout(push_constant) uniform Push {
    mat4 mvp;
    vec4 camera_pos_mode;
    vec4 light_pos_radius;
    vec4 fog_color_density;
    vec4 key_color_shade;
} pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_rgba;
layout(location = 2) out vec3 v_world_pos;
layout(location = 3) out vec3 v_world_nrm;
layout(location = 4) flat out float v_mat_tag;
void main() {
    vec3 world_pos = in_pos + in_offset;
    gl_Position = pc.mvp * vec4(world_pos, 1.0);
    v_uv = in_uv;
    v_rgba = in_rgba;
    v_world_pos = world_pos;
    v_world_nrm = in_nrm;
    v_mat_tag = in_uv.x;
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/presentation.vert -->

### Main 3D Fragment Shader (`presentation.frag`)

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/presentation.frag -->
```glsl
#version 460
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_rgba;
layout(location = 2) in vec3 v_world_pos;
layout(location = 3) in vec3 v_world_nrm;
layout(location = 4) flat in float v_mat_tag;

layout(push_constant) uniform Push {
    mat4 mvp;
    vec4 camera_pos_mode;
    vec4 light_pos_radius;
    vec4 fog_color_density;
    vec4 key_color_shade;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uAlbedoAo;
layout(set = 0, binding = 1, std140) uniform SceneLights {
    vec4 meta;          // x=count, y=time_s, z=water_y_m, w=flags (bit0=is_srgb, bit1=shadows_on)
    vec4 env_params;    // x=dust_scatter, y=piezo_flash, z=ch4_halo, w=silt_turbidity
    vec4 pos_rad[16];
    vec4 col_int[16];
} uLights;
layout(set = 0, binding = 2) uniform samplerCube uLanternShadow;
layout(set = 0, binding = 3) uniform sampler2D uNormalRoughMetal;

layout(location = 0) out vec4 out_color;

const float PI = 3.14159265359;

float hash31(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

vec3 hash33(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

float vnoise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash31(i), hash31(i + vec3(1,0,0)), f.x),
                   mix(hash31(i + vec3(0,1,0)), hash31(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash31(i + vec3(0,0,1)), hash31(i + vec3(1,0,1)), f.x),
                   mix(hash31(i + vec3(0,1,1)), hash31(i + vec3(1,1,1)), f.x), f.y), f.z);
}

const mat3 FBM_ROT = mat3(
     0.00,  0.80,  0.60,
    -0.80,  0.36, -0.48,
    -0.60, -0.48,  0.64
);
const mat3 FBM_ROT_T = mat3(
     0.00, -0.80, -0.60,
     0.80,  0.36, -0.48,
     0.60, -0.48,  0.64
);

// 3D value noise with exact analytical gradient (val, d/dx, d/dy, d/dz) in one 8-tap pass
vec4 vnoise_d(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    vec3 du = 6.0 * f * (1.0 - f);
    float a = hash31(i);
    float b = hash31(i + vec3(1.0, 0.0, 0.0));
    float c = hash31(i + vec3(0.0, 1.0, 0.0));
    float d = hash31(i + vec3(1.0, 1.0, 0.0));
    float e = hash31(i + vec3(0.0, 0.0, 1.0));
    float g = hash31(i + vec3(1.0, 0.0, 1.0));
    float h = hash31(i + vec3(0.0, 1.0, 1.0));
    float k = hash31(i + vec3(1.0, 1.0, 1.0));
    float k1 = b - a;
    float k2 = c - a;
    float k3 = e - a;
    float k4 = a - b - c + d;
    float k5 = a - c - e + h;
    float k6 = a - b - e + g;
    float k7 = -a + b + c - d + e - g - h + k;
    float val = a + k1 * u.x + k2 * u.y + k3 * u.z
              + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z;
    vec3 grad = du * vec3(
        k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
        k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
        k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y
    );
    return vec4(val, grad);
}

// 2-octave domain-rotated FBM (scalar & analytical gradient variants)
float fbm2(vec3 p) {
    float s = 0.50 * vnoise(p);
    p = FBM_ROT * p * 2.06 + vec3(13.7, 29.3, 19.1);
    s += 0.25 * vnoise(p);
    return s * (1.0 / 0.75);
}

vec4 fbm2_d(vec3 p) {
    vec4 n0 = vnoise_d(p);
    p = FBM_ROT * p * 2.06 + vec3(13.7, 29.3, 19.1);
    vec4 n1 = vnoise_d(p);
    float s = 0.50 * n0.x + 0.25 * n1.x;
    vec3 g = 0.50 * n0.yzw + (0.25 * 2.06) * (FBM_ROT_T * n1.yzw);
    return vec4(s, g) * (1.0 / 0.75);
}

// 3-octave domain-rotated FBM with exact analytical gradient (replaces 6x central finite differences)
vec4 fbm3_d(vec3 p) {
    float a = 0.50;
    float s = 0.0;
    vec3 g = vec3(0.0);
    mat3 m = mat3(1.0);
    for (int i = 0; i < 3; ++i) {
        vec4 n = vnoise_d(p);
        s += a * n.x;
        g += a * (m * n.yzw);
        p = FBM_ROT * p * 2.06 + vec3(13.7, 29.3, 19.1);
        m = m * FBM_ROT_T * 2.06;
        a *= 0.50;
    }
    return vec4(s, g) * (1.0 / 0.875);
}

float fbm3(vec3 p) {
    float a = 0.50;
    float s = 0.0;
    for (int i = 0; i < 3; ++i) {
        s += a * vnoise(p);
        p = FBM_ROT * p * 2.06 + vec3(13.7, 29.3, 19.1);
        a *= 0.50;
    }
    return s * (1.0 / 0.875);
}

// Exact 3x3x3 jittered 3D Voronoi returning (F1, F2 - F1) for rock fractures & ore veins (N11)
vec2 voronoi3(vec3 x) {
    vec3 n = floor(x);
    vec3 f = fract(x);
    float f1 = 8.0;
    float f2 = 8.0;
    for (int k = -1; k <= 1; ++k) {
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                vec3 g = vec3(float(i), float(j), float(k));
                vec3 o = 0.14 + 0.72 * hash33(n + g);
                vec3 r = g + o - f;
                float d = dot(r, r);
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                } else if (d < f2) {
                    f2 = d;
                }
            }
        }
    }
    float s1 = sqrt(f1);
    float s2 = sqrt(f2);
    return vec2(s1, s2 - s1);
}

// 2D Cellular Voronoi web for organic optical water caustics
float voronoi2_caustic(vec2 x, float t) {
    vec2 n = floor(x);
    vec2 f = fract(x);
    float md = 8.0;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 g = vec2(float(i), float(j));
            vec2 o = hash22(n + g);
            o = 0.5 + 0.44 * sin(t + 6.2831 * o);
            vec2 r = g + o - f;
            md = min(md, dot(r, r));
        }
    }
    return sqrt(md);
}

// Triplanar carved ashlar stone block evaluator returning (mortar_mask, block_tint, bevel_dx, bevel_dy)
vec4 eval_ashlar_2d(vec2 uv, float row_h, float col_w) {
    float row_i = floor(uv.y / row_h);
    float stagger = mod(row_i, 2.0) * 0.5 * col_w + (hash31(vec3(row_i, 7.1, 3.3)) - 0.5) * 0.14 * col_w;
    float col_i = floor((uv.x + stagger) / col_w);
    float fx = fract((uv.x + stagger) / col_w);
    float fy = fract(uv.y / row_h);
    float edge_x = min(fx, 1.0 - fx);
    float edge_y = min(fy, 1.0 - fy);
    float m_x = smoothstep(0.018, 0.068, edge_x);
    float m_y = smoothstep(0.026, 0.088, edge_y);
    float mortar = m_x * m_y;
    float b_hash = hash31(vec3(col_i, row_i, 11.7));
    float grad_x = (fx < 0.08 ? -1.0 : (fx > 0.92 ? 1.0 : 0.0)) * (1.0 - m_x);
    float grad_y = (fy < 0.10 ? -1.0 : (fy > 0.90 ? 1.0 : 0.0)) * (1.0 - m_y);
    return vec4(mortar, b_hash, grad_x, grad_y);
}

vec3 aces_tonemap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 perturb_normal_cotangent(vec3 n, vec3 wp, vec2 uv, vec2 t_xy) {
    vec3 dp1 = dFdx(wp), dp2 = dFdy(wp);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(t, t), dot(b, b)) + 1e-8);
    vec3 tn = vec3(t_xy * 2.0 - 1.0, sqrt(max(0.0, 1.0 - dot(t_xy * 2.0 - 1.0, t_xy * 2.0 - 1.0))));
    return normalize(mat3(t * invmax, b * invmax, n) * tn);
}

vec3 eval_ggx_direct(vec3 n, vec3 v, vec3 l, vec3 albedo, float rough, float metal, float sss, float wet_coat) {
    vec3 h = normalize(v + l);
    float ndotl = max(dot(n, l), 0.0);
    float ndotv = max(dot(n, v), 1e-4);
    float ndoth = max(dot(n, h), 0.0);
    float vdoth = max(dot(v, h), 0.0);
    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denom * denom, 1e-6);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float G = (ndotl / (ndotl * (1.0 - k) + k)) * (ndotv / (ndotv * (1.0 - k) + k));
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdoth, 5.0);
    // Turquin (2019) energy-conserving multi-scattering GGX compensation for realistic rough metals & wet stone.
    float ess = clamp(1.0 - rough * (0.42 + 0.35 * (1.0 - ndotv)), 0.25, 1.0);
    vec3 multi_scatter = vec3(1.0) + F0 * ((1.0 - ess) / ess);
    vec3 spec = ((D * G * F) / max(4.0 * ndotv * ndotl, 1e-4)) * multi_scatter;
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    float wrap_diff = sss > 0.01 ? max((dot(n, l) + sss) / (1.0 + sss), 0.0) : ndotl;
    vec3 base_brdf = kD * albedo * (wrap_diff / PI) + spec * ndotl;

    // Physical Dielectric Water-Meniscus Clearcoat (IOR=1.333 => F0=0.021, alpha_c=0.055) on wet subterranean surfaces.
    if (wet_coat > 0.02) {
        const float ac = 0.0032; // rough_c ~ 0.056
        float dc_den = ndoth * ndoth * (ac - 1.0) + 1.0;
        float Dc = ac / max(PI * dc_den * dc_den, 1e-6);
        const float kc = 0.140;
        float Gc = (ndotl / (ndotl * (1.0 - kc) + kc)) * (ndotv / (ndotv * (1.0 - kc) + kc));
        float Fc = (0.021 + 0.979 * pow(1.0 - vdoth, 5.0)) * wet_coat;
        float coat_spec = (Dc * Gc * Fc) / max(4.0 * ndotv * ndotl, 1e-4);
        base_brdf = base_brdf * (1.0 - Fc * 0.85) + vec3(coat_spec * ndotl);
    }
    return base_brdf;
}

// 12-tap spatially-rotated isotropic sphere PCF omnidirectional cubemap shadow filter with normal-slope bias
float sample_cube_shadow_pcf(vec3 light_to_frag, float max_r, float ndotl, vec3 wp) {
    float dist = length(light_to_frag);
    if (dist <= 0.18 || dist >= max_r) return 1.0;
    vec3 dir = light_to_frag / dist;
    float bias = 0.038 + 0.038 * (1.0 - clamp(ndotl, 0.0, 1.0));
    float ref_d = (dist - bias) / max_r;
    // Distance-proportional contact-hardening penumbra radius
    float r_tap = clamp(0.0055 + dist * 0.00065, 0.0055, 0.022);
    vec3 up_ref = abs(dir.y) < 0.92 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t1 = normalize(cross(up_ref, dir));
    vec3 t2 = cross(dir, t1);
    float rot_a = hash31(floor(wp * 128.0)) * 6.2831853;
    float ca = cos(rot_a), sa = sin(rot_a);
    vec3 b1 = t1 * ca + t2 * sa;
    vec3 b2 = -t1 * sa + t2 * ca;

    const vec2 disk[12] = vec2[12](
        vec2( 0.00,  0.00), vec2( 0.52,  0.18), vec2(-0.44,  0.42), vec2(-0.18, -0.58),
        vec2( 0.48, -0.46), vec2( 0.88,  0.22), vec2(-0.82,  0.34), vec2(-0.68, -0.58),
        vec2( 0.14,  0.92), vec2( 0.24, -0.90), vec2( 0.76,  0.64), vec2(-0.92, -0.14));
    float vis = 0.0;
    for (int i = 0; i < 12; ++i) {
        vec3 sample_dir = normalize(dir + (b1 * disk[i].x + b2 * disk[i].y) * r_tap);
        float occ = texture(uLanternShadow, sample_dir).r;
        vis += (ref_d <= occ + 0.0028) ? 1.0 : 0.10;
    }
    return vis * (1.0 / 12.0);
}

// End of helper functions (rock micro-relief uses analytical fbm3_d / fbm2_d gradients in main)

void main() {
    vec3 wp = v_world_pos;
    vec3 to_cam = pc.camera_pos_mode.xyz - wp;
    float cam_dist = length(to_cam);
    vec3 view_dir = cam_dist > 1e-4 ? (to_cam / cam_dist) : vec3(0.0, 0.0, 1.0);

    vec3 raw_nrm = length(v_world_nrm) > 1e-4 ? normalize(v_world_nrm)
                 : normalize(cross(dFdx(wp), dFdy(wp)));
    vec3 n_geom = (dot(raw_nrm, view_dir) < 0.0) ? -raw_nrm : raw_nrm;
    vec3 n = n_geom;

    int flags = int(uLights.meta.w + 0.5);
    bool is_srgb = (flags & 1) != 0;
    bool shadows_on = (flags & 2) != 0;
    bool has_flicker_cap = (flags & 4) != 0;
    float flick_amp = has_flicker_cap ? min(0.055, float((flags >> 3) & 127) * 0.001) : 0.055;
    float time_s = uLights.meta.y, water_y = uLights.meta.z;

    // Decode non-interpolated flat material tag + encoded LOD tier (zero rainbow stripes across transitions)
    bool tagged = (pc.camera_pos_mode.w > 0.5) && (v_mat_tag >= 99.5) && (v_mat_tag <= 155.5);
    int tag_raw = tagged ? int(floor(v_mat_tag - 100.0 + 0.5)) : 0;
    int lod_tier = clamp(tag_raw / 20, 0, 2);
    int mat_id = clamp(tag_raw - lod_tier * 20, 0, 12);
    float ao = tagged ? clamp(v_uv.y, 0.18, 1.0) : 1.0;

    vec3 v_color = v_rgba.rgb;
    float max_c = max(max(v_color.r, v_color.g), v_color.b);
    bool is_emissive = max_c > 1.05;

    float roughness = 0.80, metallic = 0.0, sss = 0.0, wet_coat = 0.0;
    vec3 albedo = pow(clamp(v_color, 0.0, 1.0), vec3(2.2));
    float water_wet_band = exp(-max(wp.y - water_y, 0.0) * 1.15);
    float detail_fade = 1.0 - smoothstep(20.0, 44.0, cam_dist);
    bool cam_underwater = (water_y > -90.0) && (pc.camera_pos_mode.y < water_y);

    if (tagged) {
        if (is_emissive) {
            albedo = pow(clamp(v_color * 0.52, 0.0, 1.0), vec3(2.0));
            roughness = 0.24; sss = 0.55;
        } else if (mat_id == 5) { // Realistic Optical Subterranean Water + 3D Plunging Waterfall Curtains.
            float cascade = 1.0 - abs(n_geom.y); // 0 on flat pool, 1 on vertical waterfall shaft wall.
            float foam_hint = clamp(v_rgba.a, 0.0, 1.0);
            vec2 flow_uv = (cascade > 0.22)
                ? vec2(atan(n_geom.z, n_geom.x) * 2.4, wp.y * 1.45 + time_s * 4.8)
                : (wp.xz * 0.85);
            float w1 = fbm3(vec3(flow_uv.x * 1.9 + time_s * 0.45, flow_uv.y * 1.9 - time_s * (0.35 + cascade * 3.2), time_s * 0.25));
            float w2 = fbm2(vec3(flow_uv.x * 3.8 - time_s * 0.62, flow_uv.y * 3.8 + time_s * (0.50 - cascade * 4.4), time_s * 0.33 + 7.0));
            vec3 rip = vec3((w1 - 0.5) * 0.16 + (w2 - 0.5) * 0.09,
                            (w1 - w2) * 0.08 * cascade,
                            (w2 - 0.5) * 0.16 - (w1 - 0.5) * 0.09);
            n = normalize(n_geom + (rip - n_geom * dot(rip, n_geom)));
            float c1 = voronoi2_caustic(flow_uv * 1.85 + vec2(time_s * 0.28, -time_s * 0.21), time_s * 1.15);
            float c2 = (cam_dist < 26.0)
                ? voronoi2_caustic(flow_uv * 2.40 + vec2(-time_s * 0.22, time_s * 0.31) + 4.3, time_s * 0.95)
                : c1;
            float caust_web = pow(clamp(min(c1, c2) * 1.35, 0.0, 1.0), 3.4);
            // Expanding concentric ceiling-drip capillary rings on calm pools.
            float drip_ring = 0.0;
            if (cascade < 0.20) {
                vec2 cell_id = floor(wp.xz * 0.25);
                vec2 cell_uv = fract(wp.xz * 0.25) - 0.5;
                float phase = fract(time_s * 0.42 + hash31(vec3(cell_id, 5.1)));
                float rad_d = length(cell_uv) * 4.0;
                drip_ring = exp(-abs(rad_d - phase * 1.8) * 14.0) * (1.0 - phase) * 0.45;
                vec2 d_dir = length(cell_uv) > 1e-3 ? normalize(cell_uv) : vec2(1.0, 0.0);
                n = normalize(n + vec3(d_dir.x, 0.0, d_dir.y) * drip_ring * 0.14);
            }
            float ang_streak = pow(sin(atan(n_geom.z, n_geom.x) * 16.0 + w1 * 4.5) * 0.5 + 0.5, 2.2) * w2;
            float lip_crest = clamp(cascade * (1.0 - cascade) * 3.1, 0.0, 1.0);
            float depth_shade = (cascade > 0.75) ? clamp(1.0 - foam_hint * 0.48, 0.38, 1.0) : 1.0;
            float foam = clamp(lip_crest * (0.42 + 0.50 * w1) + cascade * ang_streak * 0.78 + (1.0 - cascade) * (foam_hint * 0.35 + drip_ring * 0.55), 0.0, 0.88);
            vec3 pool_col = mix(vec3(0.010, 0.046, 0.064), vec3(0.068, 0.235, 0.275), caust_web) * depth_shade;
            albedo = mix(pool_col, vec3(0.32, 0.52, 0.56) * depth_shade, foam);
            roughness = mix(0.036, 0.28, foam);
            sss = mix(0.18, 0.54, foam);
            wet_coat = 1.0 - foam * 0.65;
            // Underwater Snell's Window (48.6 deg critical angle, cos_crit = 0.661): Total Internal Reflection outside cone.
            if (cam_underwater && raw_nrm.y < -0.5) {
                float cos_inc = max(dot(n, view_dir), 0.0);
                float tir = 1.0 - smoothstep(0.58, 0.72, cos_inc);
                albedo = mix(albedo * 1.35 + vec3(0.06, 0.18, 0.22), vec3(0.015, 0.095, 0.125) + caust_web * 0.18, tir);
                roughness = mix(0.05, 0.025, tir);
            }
        } else if (mat_id == 1) { // True Triplanar Carved Ashlar Masonry (Zero Vault Stretching)
            vec3 tw = pow(abs(n_geom), vec3(6.0));
            tw /= (tw.x + tw.y + tw.z + 1e-5);
            vec4 ax = eval_ashlar_2d(vec2(wp.z, wp.y), 0.46, 0.94);
            vec4 ay = eval_ashlar_2d(vec2(wp.x, wp.z), 0.82, 0.88);
            vec4 az = eval_ashlar_2d(vec2(wp.x, wp.y), 0.46, 0.94);
            float mortar = ax.x * tw.x + ay.x * tw.y + az.x * tw.z;
            float b_var  = ax.y * tw.x + ay.y * tw.y + az.y * tw.z;
            vec3 stone_tint = mix(vec3(0.76, 0.74, 0.71), vec3(1.12, 1.04, 0.92), b_var);
            vec4 chisel_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm3_d(wp * 6.2) : vec4(fbm2(wp * 6.2), 0.0, 0.0, 0.0);
            float chisel = chisel_d.x;
            float macro_stain = fbm2(wp * 0.55);
            float grit = (detail_fade > 0.08) ? vnoise(wp * 26.0) : 0.5;
            // Bump-map recessed mortar bevels + analytical chiseled stone surface relief
            vec3 bevel_n = vec3(az.z * tw.z + ay.z * tw.y,
                                ax.w * tw.x + az.w * tw.z,
                                ax.z * tw.x + ay.w * tw.y);
            if (detail_fade > 0.02 && lod_tier == 0) {
                vec3 cg = chisel_d.yzw * 0.14;
                n = normalize(n - bevel_n * 0.48 - (cg - n * dot(cg, n)) * (1.15 * detail_fade));
            } else {
                n = normalize(n - bevel_n * 0.35);
            }
            float damp = clamp(v_rgba.a * 0.45 + water_wet_band * 0.72, 0.0, 1.0);
            float lichen = smoothstep(0.62, 0.82, fbm2(wp * 1.45)) * damp * 0.52;
            vec3 mortar_col = vec3(0.11, 0.10, 0.095);
            vec3 stone_col = albedo * stone_tint * mix(0.74, 1.14, chisel) * mix(0.84, 1.12, macro_stain) * mix(0.90, 1.10, grit);
            stone_col = mix(stone_col, stone_col * vec3(0.52, 0.72, 0.52), lichen);
            albedo = mix(mortar_col, stone_col, mortar) * mix(1.0, 0.62, damp);
            roughness = mix(0.95, mix(0.82, 0.28, damp), mortar);
            wet_coat = damp * mortar * 0.75;
            ao *= mix(0.60, 1.0, mortar);
        } else if (mat_id == 2) { // Aged Mine Timber (Crisp Longitudinal Wood Fiber Grain + Damp Base Rot)
            // Orient grain fibers longitudinally along post/beam axis
            vec3 gpos = (abs(n_geom.y) > 0.65) ? vec3(wp.x * 2.2, wp.y * 14.0, wp.z * 18.0)
                                               : vec3(wp.x * 16.0, wp.y * 2.4, wp.z * 16.0);
            vec4 fib_d = fbm3_d(gpos);
            float fiber = fib_d.x;
            float ring = sin(length(gpos.xz * 1.15) + fiber * 4.5) * 0.5 + 0.5;
            float fine_grain = (detail_fade > 0.08) ? vnoise(gpos * 2.6) : 0.5;
            vec3 wg = fib_d.yzw * vec3(0.45, 0.14, 0.45);
            n = normalize(n - (wg - n * dot(wg, n)) * 0.90);
            float damp = clamp(v_rgba.a * 0.5 + water_wet_band * 0.65, 0.0, 1.0);
            vec3 wood_tint = mix(vec3(0.68, 0.56, 0.44), vec3(1.16, 1.04, 0.88), mix(fiber, ring, 0.35));
            albedo *= wood_tint * mix(0.86, 1.12, fine_grain) * mix(1.0, 0.60, damp);
            roughness = mix(0.86, 0.44, damp);
            wet_coat = damp * 0.55;
        } else if (mat_id == 3) { // Hammered Forged Iron + Crevice Rust Patina
            float ham = fbm2(wp * 14.0);
            float rust = smoothstep(0.62, 0.82, fbm2(wp * 4.2 + vec3(3.1, 7.4, 2.2)));
            vec3 iron_col = albedo * mix(0.72, 1.22, ham);
            albedo = mix(iron_col, vec3(0.24, 0.09, 0.03), rust * 0.55);
            metallic = mix(0.90, 0.18, rust * 0.65);
            roughness = mix(0.26, 0.82, rust * 0.70);
        } else if (mat_id == 4) { // Faceted Translucent Quartz / Selenite Crystal + View-Dependent Micro-Glints
            float striations = sin(wp.y * 18.0 + fbm2(wp * 4.5) * 3.0) * 0.5 + 0.5;
            float internal = fbm2(wp * 3.8);
            vec3 facet_cell = floor(wp * 28.0);
            vec3 facet_n = normalize(n_geom + (hash33(facet_cell) - 0.5) * 0.45);
            float glint = pow(max(dot(reflect(-view_dir, facet_n), view_dir), 0.0), 24.0) * detail_fade;
            albedo *= mix(0.82, 1.24, mix(striations, internal, 0.55));
            albedo += vec3(0.45, 0.62, 0.78) * glint;
            roughness = 0.065;
            sss = 0.65; // §7.4 #8 Selenite crystal subsurface scattering (AP3-B10)
        } else if (mat_id == 10) { // Translucent Calcite Ceiling Drapery ("Bacon-Rind", §7.4 #4, AP3-B10)
            float band = sin(wp.y * 14.0 + fbm2(wp * 3.2) * 4.0) * 0.5 + 0.5;
            float rib = fbm2(wp * 8.5);
            albedo *= mix(vec3(0.74, 0.58, 0.44), vec3(1.16, 1.08, 0.96), mix(band, rib, 0.35));
            roughness = 0.24;
            sss = 0.45; // §7.4 #4 Drapery subsurface scattering
            wet_coat = 0.48;
        } else if (mat_id == 6) { // Bioluminescent Cave Flora, Mycelial Cords & Glowworm Snares (flicker-capped, D12)
            float gill = fbm2(wp * 11.0);
            float pulse = 1.0 + flick_amp * sin(time_s * 2.3 + wp.x * 1.7 + wp.z * 1.3);
            albedo *= mix(0.74, 1.28, gill) * pulse;
            roughness = 0.38;
            sss = 0.68;
        } else if (mat_id == 9) { // Wet Chitinous Predator Carapace & Troglomorphic Bio-Skin
            float pore = fbm2(wp * 16.0);
            float plate = sin((wp.x + wp.z) * 12.0 + wp.y * 8.0 + pore * 2.5) * 0.5 + 0.5;
            float iri = pow(1.0 - max(dot(n_geom, view_dir), 0.0), 3.0);
            albedo *= mix(0.76, 1.20, mix(pore, plate, 0.45));
            albedo += vec3(0.03, 0.07, 0.09) * iri;
            roughness = mix(0.18, 0.42, pore);
            metallic = 0.08;
            sss = 0.32;
        } else { // Natural Stratified Geological Cave Rock (0), Lustrous Calcite Flowstone (7), & Metallic Ore Rock (8)
            // Single-pass analytical FBM derivatives (replaces 6x central-difference heightfield evaluations)
            vec4 lo_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm3_d(wp * 0.36) : vec4(fbm2(wp * 0.36), 0.0, 0.0, 0.0);
            float warp_lo = lo_d.x;
            float xz_wave = wp.x * 0.15 + wp.z * 0.15;
            float strata_phase = wp.y * 3.1 + warp_lo * 3.6 + sin(xz_wave) * 1.55;
            float strata_wave = sin(strata_phase);

            vec4 hi_d = (detail_fade > 0.02)
                ? ((lod_tier == 0) ? fbm3_d(wp * 1.38 + vec3(warp_lo * 0.85)) : vec4(fbm2(wp * 1.38 + vec3(warp_lo * 0.85)), 0.0, 0.0, 0.0))
                : vec4(0.5, 0.0, 0.0, 0.0);
            float warp_hi = hi_d.x;
            float crag_s = warp_hi * 2.0 - 1.0;
            float crag = 1.0 - abs(crag_s);

            vec4 gr_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm2_d(wp * 5.6) : vec4(0.5, 0.0, 0.0, 0.0);
            float h_c = strata_wave * 0.28 + crag * 0.34 + gr_d.x * 0.38;

            if (detail_fade > 0.02 && lod_tier == 0) {
                float cs_xz = cos(xz_wave) * (1.55 * 0.15);
                vec3 strata_g = cos(strata_phase) * (vec3(cs_xz, 3.1, cs_xz) + lo_d.yzw * (0.36 * 3.6));
                vec3 crag_g = -sign(crag_s) * 2.0 * (hi_d.yzw * 1.38);
                vec3 grain_g = gr_d.yzw * 5.6;
                // Scale analytical gradient to match eps=0.042 central-difference amplitude (~2*eps = 0.084)
                vec3 rg = (strata_g * 0.28 + crag_g * 0.32 + grain_g * 0.24) * 0.068;
                float bump_amp = ((mat_id == 7) ? 1.35 : 2.15) * detail_fade;
                n = normalize(n - (rg - n * dot(rg, n)) * bump_amp);
            }

            float strata = smoothstep(-0.75, 0.75, strata_wave);
            float thin_bed = smoothstep(0.65, 0.95, abs(sin(wp.y * 9.5 + warp_lo * 5.2)));
            float grit = (detail_fade > 0.08) ? vnoise(wp * 24.0) : 0.5;
            float speck = (mat_id == 7 && detail_fade > 0.12) ? smoothstep(0.74, 0.92, vnoise(wp * 42.0)) : 0.0;

            float hairline = 1.0;
            if (lod_tier == 0 && cam_dist < 18.0) {
                float h_fade = 1.0 - smoothstep(10.0, 18.0, cam_dist);
                vec3 f_warp = vec3(warp_lo, warp_hi, gr_d.x) * 1.05;
                vec2 vor = voronoi3(wp * 0.48 + f_warp);
                hairline = mix(1.0, mix(0.76, 1.0, smoothstep(0.008, 0.042, vor.y)), h_fade);
            }

            // Realistic mineral color palettes (sedimentary ochre/slate vs wet calcite travertine flowstone)
            vec3 band_lo = (mat_id == 7) ? vec3(0.56, 0.64, 0.68) : vec3(0.52, 0.48, 0.44);
            vec3 band_hi = (mat_id == 7) ? vec3(1.14, 1.18, 1.22) : vec3(1.16, 1.08, 0.95);
            vec3 iron_stain = vec3(0.86, 0.66, 0.48);
            vec3 mineral = mix(band_lo, band_hi, strata);
            mineral = mix(mineral, mineral * 0.82, thin_bed * 0.38);
            mineral = mix(mineral, mineral * iron_stain, smoothstep(0.55, 0.85, warp_hi) * 0.35);
            mineral *= mix(0.82, 1.14, h_c * 0.5 + 0.5) * mix(0.91, 1.09, grit) * hairline;
            ao *= mix(0.82, 1.0, hairline);

            // Vertical mineral drip / flowstone curtain streaks & capillary moisture near water
            float drip = smoothstep(0.48, 0.84, fbm2(vec3(wp.x * 1.9, wp.y * 0.28, wp.z * 1.9)));
            float wet = clamp(max(v_rgba.a * 0.65 + drip * 0.32, water_wet_band * 0.95), 0.0, 1.0);
            if (mat_id == 7) {
                // Ribbed lustrous wet travertine / calcite sheen with subtle crystal micro-sparkle
                float rib = sin((wp.x + wp.z) * 5.2 + warp_hi * 4.5) * 0.5 + 0.5;
                mineral *= mix(0.86, 1.12, rib);
                mineral += vec3(0.18, 0.24, 0.28) * speck * wet;
            }
            albedo *= mineral * mix(1.0, 0.58, wet);
            roughness = (mat_id == 7) ? 0.16 : mix(0.92, 0.24, wet); // §7.4 #5 Flowstone roughness = 0.16 (AP3-B10)
            sss = (mat_id == 7) ? 0.22 : 0.0;
            wet_coat = (mat_id == 7) ? clamp(0.45 + wet * 0.55, 0.0, 1.0) : (wet * 0.85);

            // Subtle shoreline meniscus & underwater refracted caustics on submerged basin rock.
            if (water_y > -90.0) {
                float shore_meniscus = exp(-abs(wp.y - water_y) * 18.0);
                albedo = mix(albedo, albedo + vec3(0.08, 0.14, 0.16), shore_meniscus * 0.55);
                if (wp.y < water_y && detail_fade > 0.05) {
                    float sub_c = voronoi2_caustic(wp.xz * 1.65 + vec2(time_s * 0.25, -time_s * 0.19), time_s * 1.05);
                    albedo += vec3(0.03, 0.11, 0.14) * pow(clamp(sub_c * 1.3, 0.0, 1.0), 3.4) * exp(-(water_y - wp.y) * 0.7);
                }
            }

            // Fine branching metallic sulfide & quartz ore veins naturally emerging on mine walls (mat_id == 8)
            if (mat_id == 8 && lod_tier <= 1 && detail_fade > 0.08) {
                float wall_mask = smoothstep(0.68, 0.28, abs(n_geom.y));
                vec3 ov_warp = vec3(warp_lo, warp_hi, gr_d.x) * 0.85;
                vec2 ov = voronoi3(wp * 0.44 + ov_warp);
                float vein_core = (1.0 - smoothstep(0.010, 0.044, ov.y)) * wall_mask;
                float quartz_rim = (1.0 - smoothstep(0.036, 0.088, ov.y)) * (1.0 - vein_core) * wall_mask;
                float iri = dot(n, view_dir) * 4.6 + gr_d.x * 3.5;
                vec3 ore_col = vec3(0.78 + 0.20 * sin(iri), 0.60 + 0.18 * sin(iri + 1.4), 0.24 + 0.16 * sin(iri + 3.6));
                albedo = mix(albedo, vec3(0.72, 0.70, 0.66), quartz_rim * 0.52);
                albedo = mix(albedo, ore_col, vein_core);
                metallic = mix(metallic, 0.88, vein_core);
                roughness = mix(roughness, 0.18, vein_core);
            }
        }
    } else { // Full Multi-Channel Synthesized PBR Material Sampling (uAlbedoAo + uNormalRoughMetal)
        vec4 aa = texture(uAlbedoAo, v_uv);
        vec4 nrm_rm = texture(uNormalRoughMetal, v_uv);
        vec3 tex_alb = pow(clamp(aa.rgb, 0.0, 1.0), vec3(2.2));
        if (pc.camera_pos_mode.w > 0.5) {
            albedo = is_emissive ? pow(clamp(v_color * 0.52, 0.0, 1.0), vec3(2.0))
                                 : mix(tex_alb, tex_alb * clamp(albedo * 1.45, 0.25, 1.65), 0.65);
        } else {
            albedo = tex_alb;
        }
        ao = clamp(aa.a, 0.12, 1.0);
        n = perturb_normal_cotangent(n, wp, v_uv, nrm_rm.rg);
        roughness = is_emissive ? 0.24 : clamp(nrm_rm.b, 0.05, 1.0);
        metallic = is_emissive ? 0.0 : clamp(nrm_rm.a, 0.0, 1.0);
        if (is_emissive) sss = 0.55;
    }

    float shade_mode = pc.key_color_shade.w;
    if (shade_mode > 0.5 && shade_mode < 1.5) {
        vec3 nc = n * 0.5 + 0.5;
        out_color = vec4(is_srgb ? pow(nc, vec3(2.2)) : nc, 1.0); return;
    }
    if (shade_mode >= 1.5 && shade_mode < 2.5) {
        vec3 ac = clamp(albedo, 0.0, 1.0);
        out_color = vec4(is_srgb ? ac : pow(ac, vec3(1.0 / 2.2)), 1.0); return;
    }
    if (shade_mode >= 2.5 && shade_mode < 3.5) {
        vec3 dc = vec3(exp(-cam_dist * 0.042));
        out_color = vec4(is_srgb ? pow(dc, vec3(2.2)) : dc, 1.0); return;
    }
    if (shade_mode >= 3.5) { // Shade Mode 4: Real-Time 3-Tier LOD Visualizer (LOD0=Emerald, LOD1=Amber, LOD2=Azure)
        vec3 lod_c = (lod_tier == 0) ? vec3(0.16, 0.85, 0.42)
                   : ((lod_tier == 1) ? vec3(0.95, 0.68, 0.16)
                                      : vec3(0.22, 0.56, 0.96));
        float lam = 0.35 + 0.65 * max(dot(n, normalize(vec3(0.4, 0.8, 0.4))), 0.0);
        vec3 c = lod_c * lam * ao;
        out_color = vec4(is_srgb ? pow(c, vec3(2.2)) : c, 1.0); return;
    }

    // Primary Player Lantern + 6-Face Omnidirectional Cubemap 12-Tap Vogel PCF Shadow
    vec3 to_light = pc.light_pos_radius.xyz - wp;
    float ldist = length(to_light);
    vec3 ldir = ldist > 1e-4 ? (to_light / ldist) : vec3(0.0, 1.0, 0.0);
    float max_sh_r = max(pc.light_pos_radius.w * 2.0, 10.0);
    float r_norm = ldist / max(pc.light_pos_radius.w, 4.0);
    float atten = 1.0 / (1.0 + 4.4 * r_norm * r_norm);
    float ndotl_key = max(dot(n, ldir), 0.0);
    vec3 lamp_col = mix(pc.key_color_shade.rgb, vec3(0.25, 0.65, 1.85), clamp(uLights.env_params.z, 0.0, 0.65));
    vec3 direct = vec3(0.0);
    if (ndotl_key > 0.001 || sss > 0.01) {
        float sh = shadows_on ? sample_cube_shadow_pcf(-to_light, max_sh_r, ndotl_key, wp) : 1.0;
        direct = eval_ggx_direct(n, view_dir, ldir, albedo, roughness, metallic, sss, wet_coat) * lamp_col * (atten * sh * PI);
    }

    // 16 Dynamic World Lights (Braziers, XPBD Hanging Lanterns, Crystals, Bioluminescence, Forges) + Rippled Water Mirror Glints
    vec3 water_refl_accum = vec3(0.0);
    vec3 refl_view = reflect(-view_dir, n);
    int n_lights = clamp(int(uLights.meta.x + 0.5), 0, 16);
    for (int i = 0; i < n_lights; ++i) {
        vec3 dl = uLights.pos_rad[i].xyz - wp;
        float lr = max(uLights.pos_rad[i].w, 1.5);
        float max_d = lr * 2.3;
        float d2 = dot(dl, dl);
        if (d2 < max_d * max_d) {
            float ld = sqrt(d2);
            vec3 li_dir = ld > 1e-4 ? (dl / ld) : vec3(0.0, 1.0, 0.0);
            float ndl_i = dot(n, li_dir);
            if (ndl_i <= 0.0 && sss <= 0.01 && mat_id != 5) continue;
            float wn = ld / lr;
            float sc = clamp(1.0 - wn * wn * 0.19, 0.0, 1.0);
            float la = (sc * sc) / (1.0 + 5.6 * wn * wn);
            vec3 lcol = uLights.col_int[i].rgb;
            float flick = 1.0 + step(lcol.b * 1.35, lcol.r) * (flick_amp * sin(time_s * 7.3 + float(i) * 2.1));
            if (ndl_i > 0.0 || sss > 0.01) {
                direct += eval_ggx_direct(n, view_dir, li_dir, albedo, roughness, metallic, sss, wet_coat)
                        * lcol * (uLights.col_int[i].w * la * flick * PI);
            }
            if (mat_id == 5) {
                float spec_mir = pow(max(dot(refl_view, li_dir), 0.0), 42.0);
                water_refl_accum += lcol * (uLights.col_int[i].w * la * flick * spec_mir * 1.85);
            }
        }
    }

    float fresnel = pow(1.0 - max(dot(n, view_dir), 0.0), 5.0);
    vec3 ambient = albedo * mix(vec3(0.010, 0.011, 0.016), vec3(0.022, 0.032, 0.048), n.y * 0.5 + 0.5) * ao;
    if (mat_id == 5) {
        float f_water = 0.021 + 0.979 * fresnel;
        ambient += (vec3(0.022, 0.082, 0.112) + water_refl_accum) * (0.28 + 1.15 * f_water);
    } else if (mat_id == 4) {
        ambient += albedo * (0.30 + 0.82 * fresnel);
    }

    vec3 piezo = (uLights.env_params.y > 0.0001)
               ? (vec3(0.32, 0.48, 1.95) * (uLights.env_params.y * pow(fbm2(wp * 3.5), 4.0)))
               : vec3(0.0);
    // 4-step Volumetric Shadow-Masked Cave Mist & Dust Mie Scattering (skipped when dust_scatter <= 0)
    float vol_scatter = 0.0;
    if (uLights.env_params.x > 0.0001) {
        float ray_max = min(cam_dist, 15.0);
        float vol_acc = 0.0;
        const float t_fracs[4] = float[4](0.18, 0.42, 0.66, 0.88);
        vec3 cam_p = pc.camera_pos_mode.xyz;
        vec3 ray_d = -view_dir;
        for (int s = 0; s < 4; ++s) {
            vec3 sp = cam_p + ray_d * (ray_max * t_fracs[s]);
            vec3 l_vec = sp - pc.light_pos_radius.xyz;
            float ld_s = length(l_vec);
            float att_s = 1.0 / (1.0 + 0.16 * ld_s * ld_s);
            float sh_s = 1.0;
            if (shadows_on && ld_s > 0.25 && ld_s < max_sh_r) {
                float occ_s = texture(uLanternShadow, l_vec / ld_s).r;
                sh_s = ((ld_s / max_sh_r) <= occ_s + 0.008) ? 1.0 : 0.08;
            }
            vol_acc += att_s * sh_s;
        }
        vol_scatter = uLights.env_params.x * 0.048 * (vol_acc * 0.25) * (ray_max / 15.0);
    }
    vec3 emissive = is_emissive ? pow(v_color / max(max_c, 1.0), vec3(1.6)) * clamp((max_c - 1.0) * 1.35, 0.25, 2.4) : vec3(0.0);
    vec3 lit = direct * mix(0.24, 1.0, ao) + ambient + emissive + piezo + lamp_col * vol_scatter;

    // Distance-matched subterranean depth fog + single-application underwater Beer-Lambert absorption & silt-out turbidity (D11).
    float eff_fog_d = max(pc.fog_color_density.w, 0.0);
    vec3 eff_fog_c = pc.fog_color_density.rgb;
    if (cam_underwater) {
        vec3 beer = exp(-cam_dist * vec3(0.26, 0.085, 0.068));
        lit *= beer;
        eff_fog_d = max(eff_fog_d, 0.11 + uLights.env_params.w * 0.95);
        eff_fog_c = mix(vec3(0.008, 0.048, 0.064), vec3(0.09, 0.072, 0.042), clamp(uLights.env_params.w, 0.0, 0.90));
    }
    float horizon_veil = 1.0 - smoothstep(64.0, 96.0, cam_dist);
    float fog_t = clamp(exp(-cam_dist * eff_fog_d) * horizon_veil, 0.0, 1.0);
    vec3 fogged = mix(eff_fog_c, lit, fog_t);
    vec3 mapped = aces_tonemap(fogged * 0.96);
    out_color = vec4(is_srgb ? mapped : pow(mapped, vec3(1.0 / 2.2)), 1.0);
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/presentation.frag -->

## 16.4 Vulkan Memory Selector, Atlas + `5×7` 2D HUD Pipeline, `ImmediateDeck`, and BMP Readback

1. **Zero-Dependency Vulkan Memory Selector (`find_memory_type`):**
   ```cpp
   inline std::uint32_t find_memory_type(const VkPhysicalDeviceMemoryProperties& mp,
                                         std::uint32_t type_bits, VkMemoryPropertyFlags req) noexcept {
       for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
           if (((type_bits >> i) & 1u) != 0 && (mp.memoryTypes[i].propertyFlags & req) == req) return i;
       }
       return 0xFFFFFFFFu;
   }
   ```
2. **Atlas-Backed + Solid-Geometry 2D HUD Pipeline (`hud_pipeline`):**
   - Vertex `HudVertex { float x, y, u, v, r, g, b, a; }` in NDC `[-1, +1]^2` (`depthTestEnable = VK_FALSE`, alpha blend `SRC_ALPHA, ONE_MINUS_SRC_ALPHA`, `set = 0, binding = 0` bound to the `512 × 512` `VK_FORMAT_R8_UNORM` glyph atlas). Because `HudCanvas` authors UI colors in sRGB space, `VulkanRenderer::render_frame` decodes `HudVertex` RGB from sRGB to linear via the IEC 61966-2-1 EOTF during VBO upload whenever `is_srgb == true` (while `hud.frag` outputs `v_rgba.rgb` directly), keeping HUD dark backdrops (`< 55` luma) and crisp foreground text (`> 165` luma) consistent on both `_SRGB` and `_UNORM` color targets:

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/hud.vert -->
```glsl
#version 460
layout(location = 0) in vec2 in_ndc;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_rgba;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_rgba;
void main() {
    gl_Position = vec4(in_ndc, 0.0, 1.0);
    v_uv = in_uv;
    v_rgba = in_rgba;
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/hud.vert -->

<!-- SHADER-SYNC-START: islwe_render_vk/shaders/hud.frag -->
```glsl
#version 460
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_rgba;
layout(set = 0, binding = 0) uniform sampler2D uGlyphAtlas;
layout(location = 0) out vec4 out_rgba;
void main() {
    float cov = (v_uv.x < 0.0) ? 1.0 : texture(uGlyphAtlas, v_uv).r;
    out_rgba = vec4(v_rgba.rgb, v_rgba.a * cov);
}
```
<!-- SHADER-SYNC-END: islwe_render_vk/shaders/hud.frag -->

     Untextured quads, lines, oscilloscopes, and radar cells pass `uv = (-1.0f, -1.0f)`; UTF-8 Latin, accented `en-XA`, and shaped Arabic (`ar`) glyphs sample `uGlyphAtlas`.
   - **Minimum Canonical `5 × 7` Base Glyph Table (`hud_glyph_cols` — 52-Glyph Boot Fallback & Base Latin Raster Seed; extended punctuation/symbols reside in `islwe_text`):**
     ```cpp
     constexpr std::array<std::uint8_t, 5> hud_glyph_cols(char ch) noexcept {
         if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
         switch (ch) {
         case 'A': return {0x7E,0x11,0x11,0x11,0x7E}; case 'B': return {0x7F,0x49,0x49,0x49,0x36};
         case 'C': return {0x3E,0x41,0x41,0x41,0x22}; case 'D': return {0x7F,0x41,0x41,0x22,0x1C};
         case 'E': return {0x7F,0x49,0x49,0x49,0x41}; case 'F': return {0x7F,0x09,0x09,0x09,0x01};
         case 'G': return {0x3E,0x41,0x49,0x49,0x7A}; case 'H': return {0x7F,0x08,0x08,0x08,0x7F};
         case 'I': return {0x00,0x41,0x7F,0x41,0x00}; case 'J': return {0x20,0x40,0x41,0x3F,0x01};
         case 'K': return {0x7F,0x08,0x14,0x22,0x41}; case 'L': return {0x7F,0x40,0x40,0x40,0x40};
         case 'M': return {0x7F,0x02,0x0C,0x02,0x7F}; case 'N': return {0x7F,0x04,0x08,0x10,0x7F};
         case 'O': return {0x3E,0x41,0x41,0x41,0x3E}; case 'P': return {0x7F,0x09,0x09,0x09,0x06};
         case 'Q': return {0x3E,0x41,0x51,0x21,0x5E}; case 'R': return {0x7F,0x09,0x19,0x29,0x46};
         case 'S': return {0x46,0x49,0x49,0x49,0x31}; case 'T': return {0x01,0x01,0x7F,0x01,0x01};
         case 'U': return {0x3F,0x40,0x40,0x40,0x3F}; case 'V': return {0x1F,0x20,0x40,0x20,0x1F};
         case 'W': return {0x3F,0x40,0x38,0x40,0x3F}; case 'X': return {0x63,0x14,0x08,0x14,0x63};
         case 'Y': return {0x07,0x08,0x70,0x08,0x07}; case 'Z': return {0x61,0x51,0x49,0x45,0x43};
         case '0': return {0x3E,0x51,0x49,0x45,0x3E}; case '1': return {0x00,0x42,0x7F,0x40,0x00};
         case '2': return {0x42,0x61,0x51,0x49,0x46}; case '3': return {0x21,0x41,0x45,0x4B,0x31};
         case '4': return {0x18,0x14,0x12,0x7F,0x10}; case '5': return {0x27,0x45,0x45,0x45,0x39};
         case '6': return {0x3C,0x4A,0x49,0x49,0x30}; case '7': return {0x01,0x71,0x09,0x05,0x03};
         case '8': return {0x36,0x49,0x49,0x49,0x36}; case '9': return {0x06,0x49,0x49,0x29,0x1E};
         case ':': return {0x00,0x36,0x36,0x00,0x00}; case '.': return {0x00,0x60,0x60,0x00,0x00};
         case ',': return {0x00,0x50,0x30,0x00,0x00}; case '-': return {0x08,0x08,0x08,0x08,0x08};
         case '+': return {0x08,0x08,0x3E,0x08,0x08}; case '/': return {0x20,0x10,0x08,0x04,0x02};
         case '|': return {0x00,0x00,0x7F,0x00,0x00}; case '=': return {0x14,0x14,0x14,0x14,0x14};
         case '[': return {0x00,0x7F,0x41,0x41,0x00}; case ']': return {0x00,0x41,0x41,0x7F,0x00};
         case '(': return {0x00,0x1C,0x22,0x41,0x00}; case ')': return {0x00,0x41,0x22,0x1C,0x00};
         case '!': return {0x00,0x00,0x5F,0x00,0x00}; case '?': return {0x02,0x01,0x51,0x09,0x06};
         case '_': return {0x40,0x40,0x40,0x40,0x40}; case '%': return {0x23,0x13,0x08,0x64,0x62};
         default:  return {0x00,0x00,0x00,0x00,0x00};
         }
     }
     ```
3. **Self-Contained Immediate-Mode Debug Deck (`islwe::ui::ImmediateDeck` for `islwe_showcase` & `islwe_editor` Only):**
   Emits `HudVertex` primitives from cursor state `(mouse_x, mouse_y, lmb_down, lmb_pressed, active_id)` implementing `begin_panel`, `tab_bar`, `button`, `same_line`, `checkbox`, `slider_float`, `slider_int`, `combo_cycle`, and `plot_lines`. `islwe_game` `MUST NOT` link `ImmediateDeck`.
4. **24-Bit `.BMP` Render-Target Readback (`capture_screenshot_bmp`):**
   Validates `TRANSFER_SRC` usage and supported BGRA/RGBA format via `validate_screenshot_readback`; in offscreen mode copies directly from the application-owned offscreen color image (`TRANSFER_SRC_OPTIMAL`), and in windowed mode transitions the last-presented swapchain image `PRESENT_SRC_KHR -> TRANSFER_SRC_OPTIMAL -> PRESENT_SRC_KHR` when `TRANSFER_SRC` is granted, swizzles `BGRA`/`RGBA` (preserving `_SRGB` bytes directly without double gamma), and writes a verified 54-byte header 24-bit bottom-up `.bmp`.

---

# Part 17 — Platform Windowing, Input Mapping, Loopback Automation Protocol, and Queue-Paced Audio Output

## 17.1 `islwe::platform::Platform` Windowing & Input Mapping

- **Windows:** Native Win32 (`RegisterClassExW`, `CreateWindowExW`, Per-Monitor V2 DPI awareness, `WM_INPUT` HID `0x01/0x02` raw mouse deltas, XInput gamepad via shared `decode_xinput_gamepad_state` with tracked release state `pad_keys_down`, `vkCreateWin32SurfaceKHR`).
- **Linux:** Native **`xdg-shell` Wayland** (`wayland-client` + build-time `wayland-scanner` codegen for `xdg-shell`, `pointer-constraints-unstable-v1`, and `relative-pointer-unstable-v1`, non-blocking `wl_display_prepare_read` + `poll`, `vkCreateWaylandSurfaceKHR`) alongside **XCB** (`vkCreateXcbSurfaceKHR`, X11 and XWayland fallback) and Linux gamepad input (`/dev/input/event*` evdev and `/dev/input/js0` joystick interfaces via an injectable event reader). Automatically selects Wayland when `WAYLAND_DISPLAY` is set (falling back to XCB if unavailable) and honors `ISLWE_PLATFORM_BACKEND=wayland|xcb` override; cleanly bypasses window creation when `video == false`.
- **Canonical Cross-Backend Input Mapping Table (`map_win32_vk`, `map_evdev_key_to_vk`, `map_x11_keysym_to_vk`, `GamepadButtonMap`):**

| Logical Action / Key | Canonical VK (`InputBindings`) | Win32 VK | Linux evdev | X11 KeySym | Default Gamepad (`GamepadButtonMap`) |
|---|---|---|---|---|---|
| Move (`W/A/S/D`) | `'W','A','S','D'` | `0x57,0x41,0x53,0x44` | `KEY_W/A/S/D` | `XK_w/a/s/d` | Left Stick (`move_x/move_y`) |
| Jump / Ascend | `0x20` (`Space`) | `VK_SPACE` | `KEY_SPACE` | `XK_space` | South (`A` / Cross -> `0x20`) |
| Crouch / Crawl | `'C'` / `0x11` (`Ctrl`) | `0x43` / `VK_CONTROL` | `KEY_C` / `KEY_LEFTCTRL` | `XK_c` / `XK_Control_L` | East (`B` / Circle -> `'C'`) |
| Sprint | `0x10` (`Shift`) | `VK_SHIFT` | `KEY_LEFTSHIFT` | `XK_Shift_L` | Unmapped by default |
| Interact / Pick up | `'E'` / MMB (`mouse_btn_interact = 3`) | `0x45` / `WM_MBUTTONDOWN` | `KEY_E` / `BTN_MIDDLE` | `XK_e` / `Button2` | West (`X` / Square -> `'E'`) |
| Lantern Toggle | `'L'` | `0x4C` | `KEY_L` | `XK_l` | North (`Y` / Triangle) & `LT >= 120/255` -> `'L'` |
| Survey Hammer / Attack | `'H'` / LMB (`mouse_btn_hammer = 1`) | `0x48` / `WM_LBUTTONDOWN` | `KEY_H` / `BTN_LEFT` | `XK_h` / `Button1` | `RB` & `RT >= 120/255` -> `'H'` |
| Excavate Rock | `'R'` | `0x52` | `KEY_R` | `XK_r` | `LB` -> `'R'` |
| Look Hold / Free-Fly | RMB (`mouse_btn_look = 2`) / `'F'` | `WM_RBUTTONDOWN` / `0x46` | `BTN_RIGHT` / `KEY_F` | `Button3` / `XK_f` | Right Stick (`look_x/look_y`) |
| Radar Slice `[` / `]` | `0xDB` / `0xDD` | `VK_OEM_4` / `VK_OEM_6` (`VK_LWIN` unmapped) | `KEY_LEFTBRACE` / `KEY_RIGHTBRACE` | `XK_bracketleft` / `XK_bracketright` | Keyboard only |
| Pause / Settings Menu | `0x1B` (`Esc`) | `VK_ESCAPE` | `KEY_ESC` | `XK_Escape` | Keyboard only |
| Mouse Capture Toggle | `'M'` | `WM_INPUT` + `ClipCursor` | `zwp_locked_pointer_v1` + `relative_pointer` | `xcb_grab_pointer` + warp | Right Stick (`look_x/look_y`) |

## 17.2 `islwe::audio::AudioDevice` Queue-Paced Audio Output

- Lock-free SPSC queue-paced `48,000 Hz` 2-channel interleaved `float32` output (WASAPI shared-mode `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM` on Windows; non-blocking ALSA `SND_PCM_FORMAT_FLOAT_LE` on Linux, honoring optional `ISLWE_ALSA_DEVICE` device override such as `null` for headless PCM verification), pumping `Mixer::render_block` until `queued_bytes() >= 38,400` (`100 ms`) with zero frame-rate pitch coupling.
- **Graceful Silent Mixing on Hardware-Free Hosts:** When no physical audio endpoint is available (`audio_hardware_present == false`), `AudioDevice::pump()` advances a monotonic synthetic 48 kHz playback clock and pulls `Mixer::render_block` at exact real-time cadence (`256` stereo frames / `5.333 ms`), incrementing `audio_underflows` whenever elapsed real time drains the `100 ms` synthetic ring buffer before the caller pumps again (verified by fault injection in Gate 7), keeping audio DSP timing, mixer state, and underflow accounting active and deterministic without failing initialization.

## 17.3 Loopback NDJSON QA Server (`--input-listen [port]`)

- **Binding & Transport Limits:** Binds strictly to `127.0.0.1` (`SO_EXCLUSIVEADDRUSE` on Windows; `MSG_NOSIGNAL` on Linux; default port `19777`, valid CLI port range `1..65535`). Accepts one active client at a time, automatically recovering to accept subsequent clients after peer close or `RST`, handles partial TCP sends/reads, and rejects lines exceeding `65,536` bytes (`64 KiB` cap).
- **Request & Reply Protocol (newline-delimited canonical JSON, `runtime::dispatch_qa_command`):**
  - `{"op":"move","dx":<i64_mm>,"dy":<i64_mm>,"dz":<i64_mm>}` (each axis clamped to `[-32768, +32768]` mm and synced into `auth_char_body_`),
  - `{"op":"look","dyaw_mrad":<i64>,"dpitch_mrad":<i64>}` (milliradians; pitch clamped to `[-1.42, +1.42]` rad),
  - `{"op":"stance","mode":"walk|crouch|crawl"}` (persisted across fixed-step ticks via `qa_stance_override`),
  - `{"op":"pause"}` (toggles pause), `{"op":"hammer_tap"}` (adds `"hammer_echo_mm"`, `"hollow_behind"`), `{"op":"sluice"}` (adds `"sluice_toggled"`), `{"op":"interact"}` (adds `"interacted"`), `{"op":"blaze"}` (adds `"blaze_placed"`), and `{"op":"status"}` (default when `"op"` omitted).
  - Valid commands return canonical JSON containing `{"ok":true,"op":"<op>","cx":<i64>,"cy":<i64>,"cz":<i64>,"lx_mm":<i64>,"ly_mm":<i64>,"lz_mm":<i64>,"yaw_mrad":<i64>,"tick":<i64>,"paused":<bool>,"stance":"<walk|crouch|crawl>","hp":<i64>,"entities":<i64>}` plus op-specific fields; malformed JSON returns `{"ok":false,"error":"invalid_ndjson"}` and unknown ops return `{"ok":false,"error":"unknown_op",...}`.

---

# Part 18 — Shipping Applications, Interactive Visual & Audio QA Showcase, 3D Causal World Editor, and CLI Tooling

## 18.1 `islwe_game` — Shipping Interactive 3D Subterranean Universe

- **`--play [--windowed] [--offscreen] [--no-gpu] [--new] [--world <path.islwe>] [--preset <stack_id>] [--bindings <keymap.json>] [--ui-scale <1.0..1.75>] [--locale <en|ar|en-XA>] [--flicker-cap <0..8>] [--toggle-crouch] [--toggle-sprint] [--toggle-climb] [--natural-voice] [--threads <n>] [--record-replay <out.replay.json>] [--input-listen [port]]`:**
  Launches the live 3D Vulkan 1.3 subterranean universe (`vkCmdBeginRendering` + `vkCmdPipelineBarrier2` + `vkQueueSubmit2`, live window resize) across Ancient Dungeons, Delver Mines, Crystal Rifts, Flooded Grottoes, and multi-chunk 3D `SubterraneanSettlement` holds (`(0,0,1)` primary hold linked to `(1,0,1)` East Annex) with async $3 \times 3 \times 3$ `LOD0` + `LOD1`/`LOD2` `InfiniteWorldStreamer`, parallel `step_world_tick` simulation, runtime `R0 <-> R4` tier synchronization, `SpatialGasGrid` and `FlashFloodGrid` coupling, 6-face cubemap lantern shadows, multi-scattering GGX PBR, top-right multi-slice subterranean radar & magnetic/gyro compass (`[`/`]` slice, `Tab` zoom, non-color-solely geometric icons), lamp-oil/stamina/HP survival gauges, mass-balanced field crafting (`1` Fungal Poultice, `2` Lamp Oil Press, `3` Piton/Flare Forge, `4` Timber Shoring), Checkpoint Breadcrumb & Explored-Only Return Beacon (`K`/`X`), live V2 `.islwe` transactional quick-save/load (`F5`/`F9`), hammer-tap echolocation, chalk blazes, guideline reels, adaptive 48 kHz music, Hadamard FDN cavern acoustics, and deterministic `Q16.16` Klatt speech by default (with opt-in Windows SAPI5 via `Shift+V` / `--natural-voice`) plus synchronous captions. Fails closed if `--world` is missing without `--new` or `--preset` is invalid.
- **`--replay-file <in.replay.json>`:** Verifies the BLAKE3 integrity checksum (`session_blake3`), `identity_hash`, `gameplay_hash`, and intermediate `checkpoints[]` of a recorded `ISLWE-REPLAY-V2` command-and-checkpoint session, replays all recorded commands deterministically, and exits `0` iff all checkpoints and the final `authoritative_hash` match (`exit 2` on tamper or mismatch).
- **`--smoke`, `--determinism-check [--threads <n>]`, `--verify-budgets [--frames <n>] [--threads <n>]`, `--hash-geometry [--seed <0xhex128|u64>]`, `--inspect-presentation [--screenshot <out.bmp>]`, `--slice [--seed <0xhex128|u64>] [--chunk X Z | --chunk3 X Y Z]`:** Headless/verification modes printing canonical JSON (`exit 0` iff `"ok":true`, `exit 2` on invalid arguments or verification failure). `--slice` outputs a `16 × 16` horizontal volumetric SDF cross-section (`ok`, `mode`, `seed_hex`, `cx`, `cy`, `cz`, `archetype`, `rock_unit`, `depth_regime`, `slice_y_mm`, `has_water`, `gas_hazard`, `portals`, `air_cells`, `solid_cells`, `water_cells`, `grid_16x16`); `--inspect-presentation` renders an offscreen `1280×720` GGX+shadow+HUD frame (optionally saving `--screenshot`) and outputs `ok`, `mode`, `vulkan_ok`, `rendered`, and `captured`.

## 18.2 `islwe_showcase` — Interactive Visual & Audio QA Workbench (`launch_qa_showcase.cmd` / `.sh`)

Opens a `1440 × 900` Vulkan 3D + 48 kHz Audio workbench (`Tab` / `F1` toggles UI; supports `--frames <n>` for scripted smoke runs) with **5 interactive tabs**:
1. **`Universe`:** Live $7 \times 7$ Underground Radar Map with **Elevation Slice Selector (`dCY = -2..+2`)**, Up/Down vertical shaft icons, click-to-teleport, `--chunk X Z` & `--chunk3 X Y Z` jump inputs, `Macro ±1024 km`, Crustal Depth Regime & Piezometric Water-Table readouts, Gas/Safety-Lamp/Silt simulator, lighting rigs, and shading modes (`Lit GGX PBR`, `Normals`, `Albedo`, `Depth`).
2. **`Assets`:** Orbiting 3-point GGX studio turntable for all **27 canonical procedural 3D recipes** and **12 coupled PBR materials** (`uAlbedoAo` + `uNormalRoughMetal`), plus one-click `.OBJ` export.
3. **`Audio`:** Live L/R stereo oscilloscope (`512` samples), 9 physical SFX + **Hollow-Wall Drumminess & Shaft Echolocation tester**, 7 NHPP ambiences, 3-culture DP music composer, and Sabine 8-line Hadamard FDN controls.
4. **`TTS/UX`:** Pure-`Q16.16` Klatt unity-DC speech studio (default on all platforms; optional Windows SAPI5 toggle), live `en`/`ar`/`en-XA` shaped Bidi rendering proof, and `Low`/`Medium`/`High`/`Ultra` invariance proof (verifying both `identity_hash` and `gameplay_hash` remain unchanged across all 4 tiers).
5. **`QA`:** Vulkan/WASAPI/ALSA telemetry + V2 `.islwe` (`128B` superblock) create/save/compact/reload round-trip verifier.
- **`--smoke` Canonical JSON Contract:** Walks North across `(0,0,0) -> (0,0,-1)` (`walked_chunk_z == -1`, `walk_rebase_events >= 1`), traverses vertical shaft `(0,-1,0)`, generates $\ge 28$ chunks with LRU eviction (`deep_chunks_evicted >= 1`), shifts `MacroCoord`, mixes 16 stereo blocks, and prints canonical JSON with `"ok":true`.

## 18.3 `islwe_editor` and Deterministic CLI Suite

- **`islwe_editor [--ui] [--world <in.islwe>] [--save-out <out.islwe>] [--frames <n>]`:** 3D Vulkan viewport + 4 causal inspection panels bound to the camera's active chunk (*"Why Does This Exist?"* showing lithology, speleogenesis, `dungeon_plan`/`mine_plan`/`settlement_district_role`, and `SdfGraph` nodes; *"Where Did This Come From?"*; *"What Does This NPC Know?"* comparing $\Kappa_a$ parchment maps vs. $\Theta$ truth; and *"What Is Simulated Here?"* inspecting active `Rcal` tier, 3-zone & spatial gases, Hoek-Brown `SF`, `HydroGraph`, `Lambda`, and `Xi`) + reversible `Dcal` carve/deposit undo/redo and live `.islwe` world load/save (`--world`, `--save-out`, UI `"Save World"`).
- **CLI Executables & Exit-Code Contract (`0` = success, `1` = runtime/I/O error, `2` = invalid CLI args, schema error, or verification mismatch; all 8 tools support `--help` exiting `0` and `--seed` accepting 32-hex 128-bit or 64-bit decimal seeds):**
  - `islwe_headless`: `genesis`, `simulate [--ticks N] [--threads N] [--turn-based --turn-ms M]`, `hash-geometry`, `stats`, `region`, `audit`, `record`, `replay [--file <in.replay.json>]` (canonical JSON with `ok`, `seed`, `authoritative_hash`, `geometry_hash`, or `audio_hash`).
  - `islwe_worldtool`: `diff <a.islwe> <b.islwe>`, `repair <in.islwe>`, `compact <in.islwe>`, `drop-caches <in.islwe>`, `seedscan [--count N]`, `conformance`, `slo` (canonical JSON with `ok`, `world_checkpoint_hash`, and command-specific diagnostics).
  - `islwe_mediagen`: exports all 27 canonical procedural 3D subjects (`.obj`) and 12 coupled PBR maps (`.bmp`) plus canonical JSON summary.
  - `islwe_assetc`: `pack <dir> <out.islwepak>`, `verify <in.islwepak>` (enforces `ParserLimits` and mod sandbox path rules).
  - `islwe_bench`: `[--runs N] [--frames N] [--offscreen-render]` reporting `sim_tick_avg_us`, `sim_parallel_tick_avg_us`, `audio_block_avg_us`, `audio_underflows`, `chunk_lod0_mesh_us`, `working_set_bytes`, `estimated_vram_bytes`, optional GPU pass timestamps, and `"ok":true/false`.

---

# Part 19 — Mod Sandboxing, Input Security, Performance Budgets, Quality-Tier Invariance, and Accessibility

## 19.1 Mod Sandboxing & Parser Hardening
   - Deterministic `(explicit_load_rank ASC, package_id_utf8 ASC)` `.islwepak` mounting; strict rejection of `..`, leading `/` or `\`, drive letters, NUL bytes, symlink escapes, executable DLLs, and payloads exceeding `ParserLimits` (`max_record_raw_bytes = 64 MiB`, `max_decompression_ratio = 64`, `max_directory_entries = 262,144`).

## 19.2 Desktop Reference Performance & Memory Budgets (`Release` / `Determinism` x64)
   - Interactive GPU frame rate (`1440×900` / `1080p`, $3 \times 3 \times 3$ `LOD0` + `LOD1` shell, 16 GGX lights + 6-face lantern shadow cubemap): target $\ge 60\text{ FPS}$ (`16.6 ms` frame budget on desktop GPU hardware) with **`0` main-thread meshing stalls**.
   - Authoritative `20 Hz` background simulation tick: $\le 4.0\text{ ms}$ per `50 ms` step.
   - Single-chunk cold `LOD0` Surface Nets extraction (`chunk_lod0_mesh_us` in `NDEBUG`): $\le 85\text{ ms}$.
   - Resident 3D chunk & brick memory (`96` cached meshes default / up to `160` Ultra + `320` plans + sparse `128 mm` bricks): $\le 640\text{ MiB}$ RAM, $\le 512\text{ MiB}$ VRAM (real `VulkanRenderer::allocated_vram_bytes` + mesh accounting, or `VK_EXT_memory_budget` where supported).
   - Real-time audio DSP (`256` stereo frames @ `48 kHz` + 8-line Hadamard FDN): $\le 0.6\text{ ms}$ CPU per `5.33 ms` block; `0` underflows (`audio_underflows == 0` gated).
   - **Continuous Automated Verification (`islwe_game --verify-budgets` & `islwe_bench`):** CI and local verification enforce `sim_tick_avg_us <= 4000`, `chunk_lod0_mesh_us <= 85000` (in `NDEBUG`), `working_set_bytes <= 640 MiB`, `estimated_vram_bytes <= 512 MiB`, `main_thread_mesh_stalls == 0`, `audio_block_avg_us <= 600`, and `audio_underflows == 0` on every build, and measure CPU + Vulkan timestamp GPU frame-time percentiles (`p50`/`p95`/`p99`) in offscreen render runs (hardware `60 FPS` pacing remains hardware-dependent).

## 19.3 Accessibility
   - Complete keyboard/mouse/gamepad remapping, hold-to-toggle stance/climb/sprint options, scalable UTF-8/Arabic UI (`1.0x–1.75x`), non-color-solely safety-lamp & radar iconography, $\le 8\%$ flicker amplitude cap, and synchronous surface-derived captions (`[VOICE]`, `[ECHO]`, `[GAS]`, `[ROCK-STRESS]`, `[SURGE]`).

---

# Part 20 — Known-Answer Test Oracles, Verification Suite, and Greenfield Implementation Sequence

## 20.1 Mandatory Automated Verification Suite (`islwe_tests`)

A conformant implementation `MUST` ship a self-contained C++23 `islwe_tests` executable passing **100%** of the following verification gates:

1. **Cryptographic, PRNG & Fixed-Point Transcendental Oracles:**
   - `crc32c("123456789") == 0xE3069283u` (compiled cleanly with zero warnings under `/W4 /WX` / `-Werror`).
   - `blake3_hash("") == af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262` (plus multi-chunk $> 2048\text{ B}$ and `blake3_derive_key` vectors).
   - `philox4x32_10({0,0,0,0}, {0,0}) == {0x6627E8D5u, 0xE169C58Du, 0xBC57AC4Cu, 0x9B00DBD8u}`.
   - `sin_q16(0) == 0`, `sin_q16(34315) == 32768`, `sin_q16(102944) == 65536`, `cos_q16(0) == 65536`, `cos_q16(102944) == 0`, `cos_q16(205887) == -65536`.
   - `atan2_q16(65536, 65536) == 51472`, `atan2_q16(32768, 56756) == 34315`, `atan2_q16(0, -100) == 205887`, and `atan2_q16(INT64_MIN, INT64_MIN) == -154415` (zero UB).
   - `exp2_q16(0) == 65536`, `exp2_q16(65535) == 131071`, `exp2_q16(65536) == 131072`.
2. **Power-of-Two 3D Spatial Hierarchy & Exact Predicate Oracles:**
   - Assert exact binary divisibility (`kMacroExtentMm == 32768LL * kChunkExtentMm`, `kCellExtentMm == 2 * kChunkExtentMm`, `kChunkExtentMm == 32 * kSurfaceNetCellMm == 16 * kBrickExtentMm`), negative `floor_div`/`floor_mod` carry-borrow, 3D `(X, Y, Z)` `rebase_origin`, and exact `orient2d_mm`/`orient3d_mm` determinants.
3. **True 3D Volumetric SDF, 6-Face Surface Nets, Multi-Chunk Settlements & Proven $\mathbb{Z}^3$ Portal Lattice Gates:**
   - Assert `eval_world_sdf_3d` carves open walkable chambers at negative vertical chunk indices (`cy = -1, -3, -10`) without upper-layer floors sealing lower chunks, while vertical shafts connect `(0, 0, 0)` cleanly to `(0, -1, 0)`.
   - Extract 3D neighbor chunks across all 6 faces (`±X, ±Y, ±Z`, including `(0,0,1) <-> (1,0,1)` and `cy <= -3` across `>= 20` seeds) and assert **zero boundary cracks ($< 10^{-6}\text{ m}$ measured in `binary64` metres over exact integer-millimetre snapped chunk-relative vertices)**, unit-length smooth normals, strictly 2-manifold interior topology across single chunks and welded 27-chunk `[-1,1]^3` neighborhoods (`0` non-manifold edges), and wired `dungeon_plan` / `mine_plan` / `SdfGraph` integration.
   - Run BFS over `is_forced_spanning_portal_3d` within ambient collar `[-6, 6]^3` and assert **100% reachability of all `1,331 / 1,331` chunks in `[-5, 5]^3` from `(0,0,0)` AND `121 / 121` chunks on every horizontal plane `cy in [-5, 5]` (both even and odd `cy`!) from `(0, cy, 0)`**.
4. **Causal 12-Unit Geology, Piezometric Caves, Surge Hydrology, 3-Zone + Spatial 3D Gas, Rotational Rigid Bodies & Hoek-Brown Structure:**
   - Verify all 12 `RockUnit`s, `sample_intrusion` contact skarn aureoles, dipping faults, magnetite compass deviation, Vadose/Keyhole/Phreatic transition across $W(x,z)$, exact millilitre `HydroGraph` + `FlashFloodGrid` conservation, `CO2` floor-sump / `CH4` dome buoyancy stratification (both chamber 3-zone and `16×3×16` `SpatialGasGrid` cross-chunk advection with exact `1 µmol` conservation), `5%–15%` LEL firedamp deflagration, safety-lamp diagnostic thresholds, rotational 6-DOF rigid-body dynamics (`QuatQ16`, principal inertia, off-center torque impulses, rolling sphere coupling), realistic Hoek-Brown collapse (`SF < 1.0` on thin wide-span shale; `SF > 2.0` on thick limestone vaults), and 100% state-space non-softlock dungeon verification.
5. **12-Species Troglomorphic Ecology, 18-Good / 12-Recipe Gram Balance, Parallel `1T == NT` Ticks & Epistemic Separation:**
   - Assert zero solar input in `Lambda`, **exact integer gram equality (`inputs_g == outputs_g + Hcal_H2O_g + Hcal_CO2_g`) across all 12 crafting recipes**, single-custodian artifact invariance across `R0 <-> R4`, overdue expedition rescue dispatch, strict $\Kappa \neq \Theta$, order-invariant `resolve_proposals_deterministic`, and bit-identical `1T == 4T` parallel `step_world_tick` hashes across multi-chamber/multi-grid worlds.
6. **V2 Persistence (`128B` Superblock), `LzBlock` Round-Trip, Crash Recovery & Compaction:**
   - Assert `sizeof(FileHeaderV2) == 192`, `sizeof(RecordHeaderV2) == 64`, `sizeof(DirectoryEntryV2) == 116`, and `sizeof(SuperblockPayloadV2) == 128`; verify `lz_block_decompress(lz_block_compress(buf)) == buf` and `FramedLzBlock` bit-flip rejection; simulate torn writes across all **7 numbered commit phases** (`1: TxBegin`, `2: Segment`, `3: TxCommit`, `4: Directory`, `5: Superblock`, `6: log fsync`, `7: FileHeaderV2 A/B slot update`) and verify reverse-scan recovery; verify `drop_derivable_caches()` and `SaveContainer::compact()` preserve `world_checkpoint_hash` bit-identically.
7. **27 Procedural 3D Subject Recipes, 12 Coupled PBR Maps, Sabine FDN Audio, `Q16.16` Klatt TTS & Shaped Bidi:**
   - Compile all 27 `(AssetFamily, subject_id)` recipes (`sum(bone_w_u16) == 65535`) and all 12 PBR classes (`uAlbedoAo` + `uNormalRoughMetal`); verify hollow-wall drumminess frequency shift, echolocation delay tap, Sabine 8-line Hadamard FDN stability, 3 DP music cultures, pure-`Q16.16` Klatt unity-DC speech (`max_abs > 1e-3f`, zero `NaN`/`Inf`), and `en`/`ar`/`en-XA` shaped Bidi glyph atlas rendering.
8. **Cross-Build Determinism & Shadowed GGX Vulkan Render Gate:**
   - Verify bit-identical canonical JSON stdout between `Dev` and `Determinism` builds (`--threads 1` vs `--threads 4`), and capture $\ge 8$ multi-chunk/multi-depth Vulkan `.bmp` screenshots verifying smooth-normal GGX lighting, 6-face cubemap lantern shadows, and readable HUD text.

## 20.2 Recommended 10-Phase Implementation Sequence for an Autonomous C/C++ Agent

1. **Phase 1 — Foundation (`islwe_core`, `islwe_math`, `islwe_config`):** `Status`/`Result`, `JobSystem`, checked 64/128 math, `isqrt64`/`isqrt128`, `floor_div`/`floor_mod`, warning-clean `CRC-32C`, full `BLAKE3-256`, `Philox-4x32-10`, power-of-two 3D `WorldPosition`, minimax `Q16.16` trig/exp & CORDIC `atan2`, 3D noise/Worley, exact 256-bit predicates, `ScopedDeterministicFp`, UTF-8, Canonical JSON, and Quality-Tier config stack.
2. **Phase 2 — Volumetric SDF & 6-Face Surface Extraction (`islwe_geometry`):** `SdfGraph`, `SweepSegFrame`, AABB-pruned CSG, sparse `128 mm` $16^3$ bricks, and 6-face haloed (`37³` at `LOD0`) Asymptotic-Decider QEF Dual-Feature Surface Nets with lattice SDF normals.
3. **Phase 3 — Typed Channels & V2 Persistence (`islwe_world`, `islwe_persistence`):** 20 typed channels, async 3D `StreamDirector`, 192B header, 64B records, verbatim `LzBlock` compressor/decompressor + `FramedLzBlock`, 116B directory, **128B superblock**, reverse-scan recovery, and `compact()`.
4. **Phase 4 — Causal 3D Subterranean Generation (`islwe_generation`):** 12-unit geology, 6 depth regimes, pluton intrusions, dipping faults, magnetite/piezo fields, 6-model ore/coal genesis, piezometric speleogenesis, proven $\mathbb{Z}^3$ spanning portal lattice, 8 speleothem classes, conserved `HydroGraph` + AMD, non-softlock dungeons, hydraulic sluices/waterwheels, and historical mines.
5. **Phase 5 — Living-World Simulation, 6-Mode Physics & 3D Navigation (`islwe_simulation`, `islwe_physics`, `islwe_navigation`):** Epochal $\Theta$ history & archaeology, `FlashFloodGrid` surge waves, 3-zone gas buoyancy/safety-lamp/barometric wind/fire, Hoek-Brown `SF` + deep rockbursts, 12-species troglomorphic ecology, 18 goods & 12 gram-balanced recipes, rescue expeditions, epistemic $\Kappa$ parchment maps, light/sound/scent AI, `R0`–`R4` tiers, walk/crawl/climb/swim/silt-out siphon-dive physics, and $\mathbb{Z}^3$ A* navigation.
6. **Phase 6 — Procedural 3D Media, Sabine FDN Audio, `Q16.16` Klatt TTS & Shaped Bidi (`islwe_media`, `islwe_audio`, `islwe_text`):** All 27 3D subject recipes, 12 coupled PBR materials, physical SFX + echolocation/drumminess, DP music, `Q16.16` Klatt unity-DC TTS, Sabine 8-line Hadamard FDN binaural mixer, and self-contained diacritic + Arabic-shaped Bidi `R8_UNORM` glyph atlas.
7. **Phase 7 — Platform & Vulkan 1.3 GGX Renderer (`islwe_platform`, `islwe_render_vk`, `islwe_release_support`):** Win32/POSIX windowing + WASAPI/ALSA queue-paced audio, 48-byte smooth-normal GGX pipeline, 6-face omnidirectional lantern shadow cubemap, full PBR texture binding, atlas-backed 2D HUD + `ImmediateDeck`, and 24-bit `.bmp` capture.
8. **Phase 8 — Async Infinite 3D Volumetric World Streamer (`InfiniteWorldStreamer`):** Background worker meshing across $3 \times 3 \times 3$ `LOD0` + $5 \times 5 \times 5$ `LOD1` megachamber shells, true 3D scoped-floor SDF + vertical shaft carving, 3D `(X, Y, Z)` floating-origin rebasing, 16-light gather, and multi-slice radar.
9. **Phase 9 — Shipping Applications & Tooling (`islwe_game`, `islwe_showcase`, `islwe_editor`, CLI tools, launchers):** Full playable game loop + diegetic surveying/safety-lamp/guideline gameplay, loopback QA server, 5-tab showcase workbench, 4-panel causal provenance editor, and CLI suite.
10. **Phase 10 — Determinism & Multi-Depth Certification:** Pass 100% of `islwe_tests` across `Dev` and `Determinism` (`/W4 /WX`, `/fp:strict`), verify bit-identical single-thread vs. multi-thread and cross-build JSON/checkpoint hashes, and inspect shadowed multi-depth Vulkan screenshots and 48 kHz binaural audio.
