set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; git log --oneline -1
make() { cmake --build b --target islwe_tests > "$R/$1.log" || { grep -n "error" "$R/$1.log" | head; tail -30 "$R/$1.log"; exit 1; }; }
python3 "$RUNNER_TEMP/exp37/pools.py"
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
make with
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
"$T" --gate 4 --without-long > "$R/pools_with.log" 2>&1
git checkout -q b457127ce975cf839ba3507ebb4d06a8d0050e80 -- libs/L4_navigation/src/recast_tiles.cpp
make without
"$T" --gate 4 --without-long > "$R/pools_without.log" 2>&1
for w in with without; do echo "== $w: $(grep -c '^POOL' "$R/pools_$w.log") pools"; grep '^POOL.*WRONG' "$R/pools_$w.log" | head -60; done; true
