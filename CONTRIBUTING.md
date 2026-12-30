# Contributing to Procedural Dungeons (ISLWE)

Thank you for your interest in contributing. This codebase targets **`ISLWE-MONO-SPEC-3.0 (version 3.0.6)`** ([`SPECIFICATION.md`](SPECIFICATION.md)) with strict bit-identical determinism, a zero-third-party Ring-0 kernel, a surgical pinned Ring-1 library policy (`§1.4`, `§1.4.1`; `zstd 1.5.7` in `v3.0.0`, `meshoptimizer v1.3` in `v3.1.0`, `manifold 4.0.0` and `joltphysics 5.7.0` in `v3.3.0` Phase 5, `recastdetour 1.6.0` in `v3.5.0`, locked in `third_party/third_party.lock.toml`), and clean acyclic library boundaries.

## Core Engineering Rules

1. **Two-ring dependency discipline (`§1.4`, `§1.4.1`):** Keep Ring-0 first-party libraries (`L0_core`, `L1_math`, `L1_config`, `L3_world`, `L4_generation`, `L5_simulation`, `L6_audio`, and `L4_persistence` outside `zstd_codec.cpp`) free of third-party code. Only libraries pinned in `third_party/third_party.lock.toml` and verified by `VerifyDependencyLock.cmake` may live in Ring-1.
2. **Strict acyclic layering (`§2.2`):** Every static library at Layer $L$ may depend only on targets at Layers $< L$. Layers `0`–`5` and `islwe_headless` must never link Vulkan, OS windowing, or audio backends, and `islwe_game` must never link `islwe_debug_deck` / `ImmediateDeck`. `cmake/VerifyLayering.cmake` enforces both `#include` boundaries and target link rules across the `libs/L0_core`–`libs/L8_runtime` + `apps/islwe_*` layout at configure time.
3. **Bit-identical determinism:**
   - Authoritative generation, simulation, navigation, physics, and persistence code must use checked integer arithmetic, `Q16.16` fixed-point math (`libs/L1_math`), or strict IEEE-754 `double` with `/fp:strict` (`-ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math`).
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
cmake --preset sanitize \
  -DISLWE_HEADLESS_ONLY=OFF \
  -DISLWE_ENABLE_GPU_TESTS=ON \
  -DCMAKE_C_COMPILER=clang-18 \
  -DCMAKE_CXX_COMPILER=clang++-18 \
  -DCMAKE_CXX_FLAGS="-stdlib=libc++" \
  -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++"
cmake --build --preset sanitize
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1 \
LSAN_OPTIONS=suppressions=tests/lsan_lavapipe.supp \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
ctest --preset sanitize --output-on-failure
```

Five build configurations (`Debug`, `Dev`, `Release`, `Determinism`, `Sanitize` with `-Wconversion`) are defined in `CMakeLists.txt` and `CMakePresets.json`. Pure zero-Vulkan/zero-window server builds are available via `cmake --preset headless`.

### Verifying Determinism, Golden Hashes & Documentation Sync

Before opening a pull request, verify determinism, golden hashes, specification sync, and code hygiene:

```powershell
# 1. Verify committed golden hashes across all 5 canonical seeds (42, 108, 777, 2026, 99999)
python scripts/verify_golden_hashes.py --build-dir build/determinism

# 2. Verify 1T vs 4T simulation + async chunk meshing for a specific 128-bit or 64-bit seed
.\build\determinism\apps\islwe_game\islwe_game.exe --determinism-check --seed 2026 --threads 4

# 3. Verify encoding hygiene, <cmath>/StableId lint, SPEC § citations, 5 catalogs & CONFORMANCE rollup
python scripts/check_hygiene_and_determinism.py
python scripts/sync_spec.py --check
python scripts/verify_doc_counts.py
```

If an intentional bug fix or algorithm change alters hashes, regenerate `tests/islwe_tests/golden_hashes.json` via `python scripts/verify_golden_hashes.py --build-dir build/determinism --update` and explain the cause in your PR description. If you modify the verbatim `§14.4` shader (`visbuffer_shade.comp`) or `§14.5` C11/C++23 ABI (`UPG_BACKEND_V1_H`) once their `3.0` source files land, run `python scripts/sync_spec.py --update`.

## Formatting and Static Analysis

- **Before every push:** Run `python scripts/prepush.py`. It runs every check that needs no build, in about 20 seconds: formatting, documents and their counts, the changelog, the CI rules, and the syntax of all scripts. CI's first job runs the same script. After a change to `tests/islwe_tests`, pass the output of `islwe_tests` with `--test-log`, so that the README's counts are compared too.
- **Formatting:** `python scripts/check_format.py --fix` applies `.clang-format`. CI uses `clang-format-18`.
- **Static analysis:** Run `python scripts/run_clang_tidy.py` against a `compile_commands.json` build (`-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`; `.clang-tidy` documents every check suppression).
- **Warnings:** Zero warnings are required under `/W4 /permissive- /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Wconversion -Werror` (GCC and Clang) in `Determinism` builds.

## Save-Format Compatibility & Versioning Policy

- **Semantic Versioning (`MAJOR.MINOR.PATCH`):** Follows [SemVer 2.0.0](https://semver.org/spec/v2.0.0.html). `CMakeLists.txt` (`project(ISLWE VERSION ...)`) is the single source of truth for engine and Vulkan application versions (`--version` across all 8 tools).
  - **Patch (`3.x.y`):** Bug fixes, security hardening, conformance catch-up, and documentation updates preserving `.islwe` V3 save compatibility and CLI contracts.
  - **Minor (`3.x.0`):** Phase feature additions, performance improvements, and schema extensions (`WLD5`/`PLS4`) that still load prior compatible minor-version saves.
  - **Major (`x.0.0`):** Breaking save-container, replay-schema, or CLI incompatibilities.
- **Save Compatibility:** Container Version 3 (`"ISLWEWLD"`, `"IWR3"`) writes `WLD5` checkpoints and `PLS4` player-state segments (`120 kHz` ticks, `mK` temperatures) while migrating legacy V2 saves non-destructively via `islwe_worldtool migrate`. Because terrain generation changed across `v2.2.0` -> `v2.3.x` -> `v3.0.0+`, `SaveContainer::load_world_snapshot()` explicitly refuses legacy `v2.2.0` (`WLD2`) saves and unmigrated containers with mismatched or all-zero `generator_bundle_hash` (`FailureKind::SchemaMismatch`) to prevent silent terrain/edit corruption. Unsupported future container or schema versions also fail closed with `FailureKind::SchemaMismatch` rather than `FailureKind::ChecksumMismatch`.

## Pull Request Checklist

- Branch from `main` with focused, logical commits.
- Confirm all **11** CI workflow checks (`format-and-tidy`, `windows-msvc`, `linux-gcc`, `linux-clang`, `linux-arm64`, `linux-sanitizers` including libFuzzer smoke runs with `-fsanitize=fuzzer-no-link`, `linux-tsan`, `cross-config-determinism` across `debug`/`dev`/`release`/`determinism`/`headless`, `linux-coverage`, `verify-233-regressions`, and `cross-compiler-determinism`) pass cleanly. **Windows x64**, **Linux x64**, and **Linux ARM64** are first-class `ISLWE-MONO-SPEC-3.0 (version 3.0.6)` determinism targets (`§2.1`), using pinned `KhronosGroup/glslang 16.7.0` (`scripts/install_pinned_glslang.sh`) on Linux and weekly `.github/workflows/fuzz.yml` (`600 s` × 7 targets).
- Keep `docs/CONFORMANCE.md`, `docs/STATUS.md`, `docs/ARCHITECTURE.md`, `SPECIFICATION.md`, and `README.md` accurate when changing behavior, CLI flags, or conformance status.
- Run `prepush.py`, `verify_golden_hashes.py`, and the full verification suite before requesting review.
