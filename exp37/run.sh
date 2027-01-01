set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"
python3 "$RUNNER_TEMP/exp37/trace.py"; git diff --stat
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
cmake --build b --target islwe_tests > "$R/build.log" || { grep -n "error" "$R/build.log" | head; tail -30 "$R/build.log"; exit 1; }
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
"$T" --flames 153 153 > "$R/f.log" 2>&1; echo "== flames rc $?"; tail -75 "$R/f.log" | cut -c1-400
"$T" --places 134 134 > "$R/p.log" 2>&1; echo "== places rc $?"; grep "^walk from\|^  [0-9]*: " "$R/p.log" | cut -c1-300 | head -700
