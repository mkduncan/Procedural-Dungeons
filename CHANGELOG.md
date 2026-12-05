# Changelog

All notable changes to **Procedural-Dungeons (ISLWE)** are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- GitHub Actions CI workflow (`.github/workflows/ci.yml`) covering Windows x64 MSVC, Linux x64 GCC 14, Linux x64 Clang 18, Linux ASan + UBSan headless tests, and byte-for-byte cross-compiler world hash verification across five fixed seeds (`42`, `108`, `777`, `2026`, `99999`).
- Tagged Windows x64 release packaging workflow (`.github/workflows/release.yml`) with SHA-256 checksums.
- Configure-time CMake target layering and isolation verification (`cmake/VerifyLayering.cmake`), plus `headless` and `sanitizer` CMake presets (`ISLWE_HEADLESS_ONLY`, `ISLWE_SANITIZE`, `ISLWE_ENABLE_GPU_TESTS`).
- Individual per-gate CTest registrations (`gate_1_crypto_math_config` through `gate_8_vulkan_shadowed_ggx_screenshots`) with `--gate <1..8>` selection and per-gate assertion summaries.
- Expanded automated tests for Tier-1/Tier-2 3D navigation (`islwe_navigation`), Surface Nets closed 2-manifold topology / non-degenerate triangles / cross-thread mesh determinism, and V2 `.islwe` dual-superblock fallback and corruption rejection.
- `--version` / `-V` support across all 8 executables and `islwe_tests` tied to CMake `PROJECT_VERSION`.
- Implementation status matrix (`docs/STATUS.md`), editor and showcase live Vulkan captures (`docs/images/`), `.editorconfig`, `.clang-format`, `.clang-tidy`, `CONTRIBUTING.md`, `SECURITY.md`, and GitHub issue/PR templates.

### Changed
- Split monolithic `apps/game/infinite_world.cpp` (`5,720` lines) into five focused translation units (`planning`, `physics`, `entities`, `meshing`, `scene`) plus shared internal headers with zero behavioral or hash drift.
- Moved `islwe_render_vk` to Layer 7 (strictly above its Layer 6 dependencies `islwe_text` and `islwe_platform`) and documented all 19 static library targets accurately (`17` engine libraries across Layers `0..7` + `2` application-support static libraries in Layer `8`).
- Updated `README.md` and `docs/ARCHITECTURE.md` to match verified platform support, Vulkan API usage, replay scope, measured test assertion counts, and current limitations.

### Fixed
- Resolved LP64 `std::int64_t` vs. `long long` template deduction errors in `islwe_generation/src/hydrology.cpp` and `islwe_simulation/src/hydro_gas_fire.cpp` on Linux GCC and Clang.
- Resolved Clang `-Wunused-private-field` warning in `apps/game/infinite_world.hpp` and unused `asound` library link on Linux in `islwe_audio/CMakeLists.txt`.
- Made non-Windows windowed initialization fail closed in `islwe_platform` and `islwe_render_vk`, added Linux `/proc/self/statm` RSS reporting in `islwe_release_support`, and removed non-functional Linux GUI launch scripts (`launch_game.sh`, `launch_editor.sh`, `launch_qa_showcase.sh`).

## [2.0.0] - 2026-12-04

### Added
- Initial public release of Procedural-Dungeons (ISLWE): 17 engine libraries across 8 dependency layers, 2 application-support static libraries (`islwe_debug_deck`, `islwe_infinite_streamer`), 8 executables (`islwe_game`, `islwe_showcase`, `islwe_editor`, `islwe_headless`, `islwe_worldtool`, `islwe_mediagen`, `islwe_assetc`, `islwe_bench`), and an 8-gate C++23 verification suite.
- Zero-third-party-library implementations of BLAKE3, CRC32C, Philox-4x32-10, Q16.16 fixed-point transcendentals, exact 256-bit geometric predicates, LZ/FramedLZ compression, V2 dual-superblock `.islwe` containers, QEF-regularized Surface Nets, procedural 3D meshes and PBR textures, Sabine 8-line Hadamard FDN cavern audio, Q16.16 Klatt formant speech synthesis, and self-contained Arabic contextual shaping + UAX #9 Bidi.
