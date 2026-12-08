# Contributing to Procedural Dungeons (ISLWE)

Thank you for your interest in contributing. This codebase is designed around strict bit-identical determinism, zero external engine or middleware dependencies (linking only the C++23 standard library, OS system libraries, and Vulkan), and clean acyclic library boundaries.

## Core Engineering Rules

1. **No third-party engine or middleware libraries:** Do not add external dependencies beyond the C++23 standard library, OS system APIs, and the Vulkan headers/SDK.
2. **Strict acyclic layering:** Every static library at Layer $L$ may depend only on targets at Layers $< L$. Layers `0`–`5` and `islwe_headless` must never link Vulkan, OS windowing, or audio backends, and `islwe_game` must never link `islwe_debug_deck`. `cmake/VerifyLayering.cmake` enforces the full 19-target graph (17 engine libraries in Layers `0–7` + 2 app-support libraries in Layer `8`) at configure time.
3. **Bit-identical determinism:**
   - Authoritative generation, simulation, navigation, physics, and persistence code must use checked integer arithmetic, `Q16.16` fixed-point math (`islwe_math`), or strict IEEE-754 `double` with `/fp:strict` (`-ffp-contract=off -fno-fast-math`).
   - Do not call `<cmath>` transcendental functions (`std::sin`, `std::cos`, `std::exp`, `std::pow`, `std::hypot`, etc.) or raw-memory `reinterpret_cast` on `StableId` in authoritative world-state paths. Both invariants are enforced automatically by `scripts/check_hygiene_and_determinism.py`.
   - Do not rely on `long long` literals matching `std::int64_t` in template calls (`std::min`/`std::max`/`std::clamp`) because `std::int64_t` is `long` on Linux LP64; qualify types explicitly (`std::min<std::int64_t>(...)`).
4. **File hygiene:** UTF-8 without BOM and LF (`\n`) line endings on all C++/header/shader/shell sources (`.cmd` scripts use CRLF; enforced by `.editorconfig`, `.gitattributes`, and `scripts/check_hygiene_and_determinism.py`).

## Building and Running Tests Locally

### Windows x64 (MSVC, full build + Gates 1–8)

```powershell
cmake --preset determinism
cmake --build --preset determinism
ctest --preset determinism --output-on-failure
```

On GPU-less Windows machines, pass `--skip-gpu` (which exits with CTest skip code `77`) or run `ctest --preset determinism -E gate_8`.

### Linux x64 (GCC 14+ or Clang 18+, full build + Gates 1–8 via Mesa Lavapipe)

```bash
# Full compile including shaders, Wayland xdg-shell, XCB, ALSA, and Gates 1-8 (via hardware GPU or Mesa Lavapipe)
cmake --preset determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Full-renderer Clang 18 ASan + LSan (driver-scoped Lavapipe suppressions) + UBSan across Gates 1-8
cmake --preset sanitizer \
  -DCMAKE_C_COMPILER=clang-18 \
  -DCMAKE_CXX_COMPILER=clang++-18 \
  -DCMAKE_CXX_FLAGS="-stdlib=libc++" \
  -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++"
cmake --build --preset sanitizer
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1 \
LSAN_OPTIONS=suppressions=tests/lsan_lavapipe.supp \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
ctest --preset sanitizer --output-on-failure
```

Pure zero-Vulkan/zero-window server builds are available via `cmake --preset headless`.

### Verifying Determinism, Golden Hashes & Documentation Sync

Before opening a pull request, verify determinism, golden hashes, specification sync, and code hygiene:

```powershell
# 1. Verify committed golden hashes across all 5 canonical seeds (42, 108, 777, 2026, 99999)
python scripts/verify_golden_hashes.py --build-dir build/determinism

# 2. Verify 1T vs 4T simulation + async chunk meshing for a specific 128-bit or 64-bit seed
.\build\determinism\apps\game\islwe_game.exe --determinism-check --seed 2026 --threads 4

# 3. Verify encoding hygiene, <cmath>/StableId lint, SPEC TOC/shader sync, citations & CONFORMANCE rollup
python scripts/check_hygiene_and_determinism.py
python scripts/sync_spec.py --check
python scripts/verify_doc_counts.py
```

If an intentional bug fix or algorithm change alters hashes, regenerate `tests/islwe_tests/golden_hashes.json` via `python scripts/verify_golden_hashes.py --build-dir build/determinism --update` and explain the cause in your PR description. If you modify any GLSL shader under `islwe_render_vk/shaders/` or headings in `SPECIFICATION.md`, run `python scripts/sync_spec.py --update`.

## Formatting and Static Analysis

- **Formatting:** Run `python scripts/check_format.py` (enforces `.clang-format` and `.editorconfig` using `clang-format-18`).
- **Static analysis:** Run `python scripts/run_clang_tidy.py` against a `compile_commands.json` build (`-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`; `.clang-tidy` documents every check suppression).
- **Warnings:** Zero warnings are required under `/W4 /permissive- /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Werror` (GCC and Clang) in `Determinism` builds.

## Save-Format Compatibility & Versioning Policy

- **Semantic Versioning (`MAJOR.MINOR.PATCH`):** Follows [SemVer 2.0.0](https://semver.org/spec/v2.0.0.html). `CMakeLists.txt` (`project(ISLWE VERSION ...)`) is the single source of truth for engine and Vulkan application versions (`--version` across all 8 tools).
  - **Patch (`2.2.x`):** Bug fixes, security hardening, and documentation updates preserving `.islwe` save compatibility and CLI contracts.
  - **Minor (`2.x.0`):** Backward-compatible feature additions, performance improvements, and schema extensions (`WLD4`/`PLS3`) that still load prior compatible minor-version saves.
  - **Major (`x.0.0`):** Breaking save-container, replay-schema, or CLI incompatibilities.
- **Save Compatibility:** Container Version 2 (`"ISLWEWLD"`) writes `WLD4` checkpoints and `PLS3` player-state segments (retaining backward-compatible reads of `WLD3`/`PLS1`/`PLS2`). Because terrain generation changed after `v2.2.0`, `SaveContainer::load_world_snapshot()` explicitly refuses legacy `v2.2.0` (`WLD2`) saves and containers with mismatched or all-zero `generator_bundle_hash` (`FailureKind::SchemaFailure`) to prevent silent terrain/edit corruption. Unsupported future container or schema versions fail closed with `FailureKind::SchemaFailure` rather than `ChecksumFailure`.

## Pull Request Checklist

- Branch from `main` with focused, logical commits.
- Confirm CI workflow checks (`format-and-tidy`, `windows-msvc`, `linux-gcc`, `linux-clang`, `linux-sanitizers` including libFuzzer smoke runs, `linux-tsan`, `cross-config-determinism` across `dev`/`release`/`determinism`/`headless`, `linux-coverage`, and `cross-compiler-determinism`) pass cleanly. *(Cross-architecture Linux ARM64 determinism verification is tracked as a post-2.3.0 portability milestone.)*
- Keep `docs/CONFORMANCE.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `SPECIFICATION.md`, and `README.md` accurate when changing behavior, CLI flags, or conformance status.
- Run `check_format.py`, `check_hygiene_and_determinism.py`, `sync_spec.py --check`, `verify_doc_counts.py`, `verify_golden_hashes.py`, and the full verification suite before requesting review.
