set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"
python3 "$RUNNER_TEMP/exp37/mesh.py"; git diff --stat
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
cmake --build b --target islwe_tests > "$R/build.log" || { grep -n "error" "$R/build.log" | head; tail -30 "$R/build.log"; exit 1; }
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
"$T" --walkers 42 42 > "$R/way.log" 2>&1; echo "rc $?"
grep -c "== the tile" "$R/way.log"
grep -n "FAIL" "$R/way.log" | cut -c1-900
# The first tile of each of the three worlds or so, whole
awk '/== the tile/{n++} n==1' "$R/way.log" | grep "^== the tile\|^z[0-9]\|contour\|polygon" | cut -c1-3500
