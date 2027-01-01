set -euo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; lscpu | grep "Model name"
build() { # <commit> <name> <target> [<change>]
  local D="$RUNNER_TEMP/$2"; mkdir -p "$D"; git archive "$1" | tar -x -C "$D"
  if [ -n "${4:-}" ]; then python3 "$RUNNER_TEMP/exp37/change.py" "$D"; fi
  cmake -S "$D" -B "$D/b" -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
    -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/$2_cmake.log"
  cmake --build "$D/b" --target "$3" > "$R/$2_build.log" || { tail -30 "$R/$2_build.log"; exit 1; }
}
if [ "$1" = tests ]; then
  T=islwe_tests
  build HEAD as-it-is "$T"
  B=$(find "$RUNNER_TEMP/as-it-is/b" -type f -name "$T" | head -1); rc=0
  (cd "$RUNNER_TEMP/as-it-is" && "$B" --places 1 12) > "$R/places.log" 2>&1 || rc=$?
  echo "as it is: rc $rc"; grep "4.71\|assertions" "$R/places.log" | cut -c1-700
  build HEAD short "$T" change
  B=$(find "$RUNNER_TEMP/short/b" -type f -name "$T" | head -1); bad=0
  (cd "$RUNNER_TEMP/short" && "$B" --places 1 4) > "$R/short.log" 2>&1 || bad=$?
  echo "lists of 200 mm: rc $bad"; grep "4.71\|assertions" "$R/short.log" | cut -c1-700
  [ "$rc" = 0 ] && [ "$bad" != 0 ] && grep -q "creatures miss [1-9]" "$R/short.log"; exit
fi
build "$1" base islwe_game
build HEAD head islwe_game
for s in 108 42 777 2026; do
  echo "== fight $s"
  python3 scripts/compare_play_loop_bench.py --base-bin "$RUNNER_TEMP/base/b/apps/islwe_game/islwe_game" \
    --head-bin "$RUNNER_TEMP/head/b/apps/islwe_game/islwe_game" --script fight --turns 5 \
    --frames 600 --seed $s --tier low --threads 4 --max-ratio 9 --json-out "$R/fight_$s.json" || true
done
