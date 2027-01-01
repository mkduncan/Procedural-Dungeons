set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0; git log --oneline -1
make() { cmake --build b --target islwe_tests > "$R/$1.log" || { grep -n "error" "$R/$1.log" | head; tail -30 "$R/$1.log"; exit 1; }; }
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
make build
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
"$T" --gate 1 > "$R/g1.log" 2>&1 || { rc=1; echo "gate 1 FAILS"; }
grep "FAIL\|  -> Gate" "$R/g1.log" | cut -c1-500 | head
"$T" --gate 4 > "$R/g4.log" 2>&1 || { rc=1; echo "gate 4 FAILS"; }
grep "FAIL\|  -> Gate\|4.54 a pillar\|4.75" "$R/g4.log" | cut -c1-500 | head -20
# Without the repair of the mesh its check has to fail.
git checkout -q b457127ce975cf839ba3507ebb4d06a8d0050e80 -- libs/L4_navigation/src/recast_tiles.cpp
make without
if "$T" --gate 4 --without-long > "$R/without.log" 2>&1; then echo "without the repair gate 4 PASSES, and must not"; rc=1
elif grep -q "FAIL.*4.54 a pillar near a low place" "$R/without.log"; then echo "fails as it must"; else echo "fails at another check"; rc=1; fi
grep "FAIL" "$R/without.log" | cut -c1-500 | head
exit $rc
