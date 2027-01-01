# run.sh <first seed>: all parts of the job over 200 seeds for 25 seeds, none of which stops the others
set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; git log --oneline -1
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
cmake --build b --target islwe_tests > "$R/build.log" || { grep -n "error" "$R/build.log" | head; tail -30 "$R/build.log"; exit 1; }
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
a=$1; z=$((a + 24))
go() { "$T" "--$1" "$2" "$3" > "$R/$1.log" 2>&1; echo "== --$1 $2 $3: rc $?" >> "$R/rc"; }
(go walkers $a $z) &
(go gates $a $z; go fights $a $z) &
(go places $a $z) &
(go roofs $a $z; go flames $a $z) &
wait
cat "$R/rc"
for f in walkers gates fights places roofs flames; do
  echo "== $f"; grep "FAIL\|fatal\|\[seed=" "$R/$f.log" | cut -c1-900 | head -12; grep "^\[INFO\]" "$R/$f.log" | cut -c1-600 | tail -4
done
! grep -qv "rc 0$" "$R/rc"
