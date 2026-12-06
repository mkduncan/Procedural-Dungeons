# Contributing to Procedural-Dungeons (ISLWE)

Thank you for your interest in contributing. This codebase is designed around strict determinism, no third-party engine or middleware libraries (linking only the C++23 standard library, OS system libraries, and Vulkan), and clean acyclic library boundaries.

## Core Engineering Rules

1. **No third-party C/C++ libraries:** Do not add external dependencies beyond the C++23 standard library, OS system APIs, and the Vulkan headers/SDK.
2. **Strict acyclic layering:** Every static library at Layer $L$ may depend only on targets at Layers $< L$. Layers `0`–`5` and `islwe_headless` must never link Vulkan, OS windowing, or audio backends, and `islwe_game` must never link `islwe_debug_deck`. `cmake/VerifyLayering.cmake` enforces these rules at configure time.
3. **Bit-identical determinism:**
   - Authoritative generation, simulation, navigation, and persistence code must use checked integer arithmetic, `Q16.16` fixed-point math (`islwe_math`), or strict IEEE-754 `double` with `/fp:strict` (`-ffp-contract=off -fno-fast-math`).
   - Do not call `<cmath>` transcendental functions (`std::sin`, `std::cos`, `std::exp`, `std::pow`, etc.) in authoritative world-state paths.
   - Do not rely on `long long` literals matching `std::int64_t` in template calls (`std::min`/`std::max`/`std::clamp`) because `std::int64_t` is `long` on Linux LP64; qualify types explicitly (`std::min<std::int64_t>(...)`).
4. **File hygiene:** UTF-8 without BOM and LF (`\n`) line endings on all text files (enforced by `.editorconfig` and `.gitattributes`).

## Building and Running Tests Locally

### Windows x64 (MSVC, full build + GPU gate)

```powershell
cmake --preset determinism
cmake --build --preset determinism
ctest --preset determinism --output-on-failure
```

### Linux x64 (GCC 14+ or Clang 18+, headless libraries, CLI tools, Gates 1–7)

```bash
# Full compile including shaders (requires libvulkan-dev and glslang-tools)
cmake --preset determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 -DISLWE_ENABLE_GPU_TESTS=OFF
cmake --build --preset determinism
ctest --preset determinism --output-on-failure

# Pure zero-Vulkan headless build + ASan/UBSan
cmake --preset sanitizer \
  -DCMAKE_C_COMPILER=clang-18 \
  -DCMAKE_CXX_COMPILER=clang++-18 \
  -DCMAKE_CXX_FLAGS="-stdlib=libc++" \
  -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++"
cmake --build --preset sanitizer
ASAN_OPTIONS=abort_on_error=1:detect_leaks=1 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
ctest --preset sanitizer --output-on-failure
```

### Verifying Determinism Before and After Changes

Record world hashes before modifying generation, math, simulation, or persistence code, and verify they remain bit-identical unless a hash change is an intentional bug fix (explain any intentional hash change in your pull request):

```powershell
.\build\determinism\apps\game\islwe_game.exe --determinism-check --threads 4
.\build\determinism\apps\headless\islwe_headless.exe genesis --seed 42 --years 200
.\build\determinism\apps\headless\islwe_headless.exe simulate --seed 42 --ticks 40 --threads 4
```

## Formatting and Static Analysis

- Code formatting follows `.clang-format` and `.editorconfig`.
- Static analysis rules are configured in `.clang-tidy` (run against `compile_commands.json` generated with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`).
- Zero warnings are required under `/W4 /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Werror` (GCC and Clang).

## Pull Request Checklist

- Branch from `main` with focused, logical commits.
- Keep `docs/STATUS.md`, `docs/ARCHITECTURE.md`, and `README.md` accurate if you change public behavior, CLI flags, or specification conformance.
- Ensure all CI checks (`windows-msvc`, `linux-gcc`, `linux-clang`, `linux-sanitizers`, and `cross-compiler-determinism`) pass before requesting review.
