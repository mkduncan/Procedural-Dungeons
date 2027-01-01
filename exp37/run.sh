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
grep "FAIL\|  -> Gate\|4.54 a pool\|4.75" "$R/g4.log" | cut -c1-500 | head -20
"$T" --walkers 42 42 > "$R/w42.log" 2>&1 || { rc=1; echo "--walkers 42 FAILS"; }
grep "FAIL\|4.51 flood" "$R/w42.log" | cut -c1-700
"$T" --places 134 134 > "$R/p134.log" 2>&1 || { rc=1; echo "--places 134 FAILS"; }
grep "FAIL\|INFO" "$R/p134.log" | cut -c1-700
# Who asks less when somebody gets up has to fail twice.
git checkout -q 9c6203b2d3962a71f8cd626037e92e3bf89f0d74 -- libs/L4_physics/src/physics.cpp
make without_rising
if "$T" --gate 4 --without-long > "$R/without_rising.log" 2>&1; then echo "without the question gate 4 PASSES, and must not"; rc=1
elif grep -q "FAIL.*got up through a plate" "$R/without_rising.log"; then echo "the plate fails as it must"; else echo "fails at another check"; rc=1; fi
grep "FAIL" "$R/without_rising.log" | cut -c1-500 | head
if "$T" --places 134 134 > "$R/without_rising_134.log" 2>&1; then echo "without the question world 134 PASSES, and must not"; rc=1; else echo "134 fails as it must"; fi
git checkout -q HEAD -- libs/L4_physics/src/physics.cpp
# Without the repair of the mesh its check has to fail.
git checkout -q b457127ce975cf839ba3507ebb4d06a8d0050e80 -- libs/L4_navigation/src/recast_tiles.cpp
make without
if "$T" --gate 4 --without-long > "$R/without.log" 2>&1; then echo "without the repair gate 4 PASSES, and must not"; rc=1
elif grep -q "FAIL.*4.54 a pool" "$R/without.log"; then echo "fails as it must"; else echo "fails at another check"; rc=1; fi
grep "FAIL" "$R/without.log" | cut -c1-500 | head
exit $rc
