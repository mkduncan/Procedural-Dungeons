set -euo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; lscpu | grep "Model name"
build() { # <commit> <name>
  local D="$RUNNER_TEMP/$2"; mkdir -p "$D"; git archive "$1" | tar -x -C "$D"
  cmake -S "$D" -B "$D/b" -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
    -DCMAKE_CXX_FLAGS="-g1 -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer" -DCMAKE_EXE_LINKER_FLAGS="-no-pie" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
    -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/$2_cmake.log"
  cmake --build "$D/b" --target islwe_game > "$R/$2_build.log" || { tail -30 "$R/$2_build.log"; exit 1; }
  cp "$D/b/apps/islwe_game/islwe_game" "$RUNNER_TEMP/$2-game"; file "$RUNNER_TEMP/$2-game" | cut -c1-160
}
build 81b6c8d1ee20ec7a7a2a7a932a122ad20ce1abfc base
build HEAD head
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > "$R/perf_install.log" 2>&1 || true
sudo sysctl -q -w kernel.perf_event_max_sample_rate=20000 kernel.perf_cpu_time_max_percent=0 || true
for s in "$@"; do
  for b in base head; do
    for turn in 1 2 3 4; do
      sudo perf record -F 4999 --call-graph fp -o "$R/p.perf" "$RUNNER_TEMP/$b-game" --play-loop-bench --script fight --frames 600 --seed "$s" \
        --tier low --threads 4 > "$R/${b}_$s.json" 2> "$R/${b}_perf.log" || { tail -3 "$R/${b}_perf.log"; exit 1; }
      sudo perf script -i "$R/p.perf" -F comm,tid,time,ip,sym 2> /dev/null > "$R/$b$turn.txt"
      sudo rm -f "$R/p.perf"
    done
  done
  echo "== seed $s"; python3 "$RUNNER_TEMP/exp37/typical.py" "$R" "$RUNNER_TEMP"
  rm -f "$R"/*[1-4].txt
done
