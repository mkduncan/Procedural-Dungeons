# Changelog

All notable changes to **Procedural-Dungeons (ISLWE)** are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- **Vulkan 1.3 Dynamic Rendering, Synchronization2 & Live Resize:** Enabled `VkPhysicalDeviceVulkan13Features::{dynamicRendering, synchronization2}` (`vkCmdBeginRendering`/`vkCmdEndRendering`, `vkCmdPipelineBarrier2`, pipeline creation via `VkPipelineRenderingCreateInfo` with zero `VkRenderPass`/`VkFramebuffer` objects on Vulkan 1.3 devices and automatic fallback on Vulkan 1.2), plus live swapchain and offscreen `VulkanRenderer::resize(width, height)` across `islwe_game`, `islwe_showcase`, and `islwe_editor`.
- **Full Linux Desktop, Gamepad, Vulkan WSI & ALSA Audio Support:** Implemented native XCB and Wayland windowing & keyboard/pointer mouselook in `islwe_platform`, Linux `/dev/input/js0` non-blocking gamepad polling, `VK_KHR_xcb_surface` and `VK_KHR_wayland_surface` creation in `islwe_render_vk`, non-blocking ALSA `48 kHz` `SND_PCM_FORMAT_FLOAT_LE` audio playback in `islwe_audio` (with automatic `POSIX-SilentSoftware` fallback), and executable `launch_{game,qa_showcase,editor}.sh` launchers.
- **Cryptographically Signed Deterministic Session Replay (`ISLWE-REPLAY-V2`):** Added canonical BLAKE3-signed replay serialization, tamper rejection, live gameplay session recording (`islwe_game --record-replay`, `islwe_headless record`), and fail-closed deterministic replay verification (`islwe_game --replay-file`, `islwe_headless replay --file`).
- **Multi-Chunk Coupled Fluid/Gas Advection & Millimetre XPBD Rigid-Body/Cable Physics:** Added Jacobi order-independent cross-chunk `FlashFloodGrid` boundary spillover (`1 mL` exact conservation), integer hydrodynamic surge drag ($\mathbf{F}_{\text{drag}}$), multi-chamber wind gas/smoke advection across `HydroConduitEdge`s (`1 µmol` conservation), and integer-micrometre multi-body rigid-body stacking + unilateral/bilateral XPBD rope/cable constraints in `islwe_physics`.
- **3D Subterranean Settlement Districts & Hydraulic Infrastructure:** Implemented `ChunkArchetype::SubterraneanSettlement` (`(0, 0, 1)` and procedural hold coordinates) featuring closed 2-manifold `CommonsHall`, `HydraulicForge` with a live rotating **Undershot Cavern Waterwheel** & oscillating trip-hammer, walkable **Parabolic Arched Stone Bridge** perpendicular across subterranean rivers, stepped `MushroomTerrace` beds, `Cistern` + **Inverted-U Pressurized Siphon Pipe**, `WatchBastion`, and `DeepObservatory`, plus settlement NPCs and live capture `docs/images/07_subterranean_settlement.png`.
- **Complete Accessibility & Input Remapping Suite:** Added `InputBindings` JSON key/gamepad remapping (`--bindings`), gamepad stick locomotion & camera look, hold-vs-toggle stance/sprint/climb (`F4` / `--toggle-*`), `1.0x–1.75x` HUD scaling (`F2` / `--ui-scale`), live `en`/`ar`/`en-XA` locale switching (`F3` / `--locale`), non-color-solely safety-lamp and radar geometric icons, `<= 8%` photophobia flicker cap, and standardized `[VOICE]`/`[ECHO]`/`[GAS]`/`[ROCK-STRESS]`/`[SURGE]` captions without mutating `identity_hash` or `gameplay_hash`.
- **Live GPU Verification in GitHub Actions CI:** Enabled `ISLWE_ENABLE_GPU_TESTS=ON` on `linux-gcc` and `linux-clang` using Mesa Lavapipe (Vulkan 1.3) and `Xvfb` windowed XCB swapchain tests so all 8 CTest gates (`162,214` runtime assertions) execute in CI alongside Windows MSVC, Clang ASan + UBSan, and 3-way cross-compiler world hash verification.

### Changed
- Split monolithic `apps/game/infinite_world.cpp` into five focused translation units (`planning`, `physics`, `entities`, `meshing`, `scene`) plus shared internal headers.
- Enforced strict acyclic 19-target library layering (`17` engine libraries across Layers `0..7` + `2` application-support static libraries in Layer `8`) via `cmake/VerifyLayering.cmake`.
- Brought all 20 parts of `docs/STATUS.md` to verified `Implemented` status and synchronized `README.md`, `docs/ARCHITECTURE.md`, `docs/CONTROLS.md`, and `SPECIFICATION.md`.

### Fixed
- Resolved LP64 `std::int64_t` vs. `long long` template deduction, GCC `-O2 -Werror=maybe-uninitialized`, and Clang 18 `libc++` C++23 `<expected>` / thread portability issues across Linux builds.

## [2.0.0] - 2026-12-04

### Added
- Initial public release of Procedural-Dungeons (ISLWE): 17 engine libraries across 8 dependency layers, 2 application-support static libraries (`islwe_debug_deck`, `islwe_infinite_streamer`), 8 executables (`islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless`, `islwe_worldtool`, `islwe_mediagen`, `islwe_assetc`, `islwe_bench`), and an 8-gate C++23 verification suite.
