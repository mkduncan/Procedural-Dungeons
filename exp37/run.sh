set -euo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; lscpu | grep "Model name"
build() { # <commit> <name>
  local D="$RUNNER_TEMP/$2"; mkdir -p "$D"; git archive "$1" | tar -x -C "$D"
  if [ "$2" = head ] && [ "$MODE" = 0 ]; then python3 "$RUNNER_TEMP/exp37/old_world.py" "$D"; fi
  cmake -S "$D" -B "$D/b" -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
    -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/$2_cmake.log"
  cmake --build "$D/b" --target islwe_game > "$R/$2_build.log" || { tail -30 "$R/$2_build.log"; exit 1; }
  cp "$D/b/apps/islwe_game/islwe_game" "$RUNNER_TEMP/$2-game"
}
MODE=$1
build 81b6c8d1ee20ec7a7a2a7a932a122ad20ce1abfc base
build HEAD head
for s in 108 42 777 2026; do
  echo "== fight $s"
  python3 scripts/compare_play_loop_bench.py --base-bin "$RUNNER_TEMP/base-game" --head-bin "$RUNNER_TEMP/head-game" --script fight --turns 5 \
    --frames 600 --seed $s --tier low --threads 4 --max-ratio 9 --json-out "$R/fight_$s.json" || true
  for b in base head; do
    "$RUNNER_TEMP/$b-game" --play-loop-bench --script fight --frames 600 --seed $s --tier low --threads 4 > "$R/${b}_$s.json"
    python3 - "$R/${b}_$s.json" $b <<'PY'
import json,sys
t=open(sys.argv[1]).read(); d=json.loads(t[t.index('{'):])
print(sys.argv[2], {k:v for k,v in d.items() if isinstance(v,(int,bool)) and not k.startswith('sim_') and 'hud' not in k})
PY
  done
done
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > "$R/perf_install.log" 2>&1 || true
for b in base head; do
  if sudo perf record -F 999 -o "$R/$b.perf" "$RUNNER_TEMP/$b-game" --play-loop-bench --script fight --frames 600 --seed 108 --tier low --threads 4 > /dev/null 2> "$R/${b}_perf.log"; then
    echo "== where the time goes, $b"
    sudo perf report -i "$R/$b.perf" --stdio --no-children --sort comm,symbol 2>/dev/null | grep -v "^#" | grep -v "^$" | head -45 | cut -c1-170
  else tail -3 "$R/${b}_perf.log"; fi
done
sudo rm -f "$R"/*.perf
