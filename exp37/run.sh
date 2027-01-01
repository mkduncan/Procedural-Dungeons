set -euo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; lscpu | grep "Model name"
git -c user.name=x -c user.email=x@example.com merge -q b457127ce975cf839ba3507ebb4d06a8d0050e80 -m together; git log --oneline -1
build() { # <commit> <name>
  local D="$RUNNER_TEMP/$2"; mkdir -p "$D"; git archive "$1" | tar -x -C "$D"
  cmake -S "$D" -B "$D/b" -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
    -DCMAKE_CXX_FLAGS="-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
    -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/$2_cmake.log"
  cmake --build "$D/b" --target islwe_game > "$R/$2_build.log" || { tail -30 "$R/$2_build.log"; exit 1; }
  cp "$D/b/apps/islwe_game/islwe_game" "$RUNNER_TEMP/$2-game"
}
build 81b6c8d1ee20ec7a7a2a7a932a122ad20ce1abfc base
build HEAD head
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > "$R/perf_install.log" 2>&1 || true
for s in "$@"; do
  for b in base head; do
    for turn in 1 2 3; do
      sudo perf record -F 999 --call-graph fp -o "$R/p$turn.perf" "$RUNNER_TEMP/$b-game" --play-loop-bench --script fight --frames 600 --seed "$s" \
        --tier low --threads 4 > "$R/${b}_$s.json" 2> "$R/${b}_perf.log" || { tail -3 "$R/${b}_perf.log"; exit 1; }
      sudo perf script -i "$R/p$turn.perf" -F comm,pid,tid,ip,sym 2> /dev/null
    done > "$R/$b.txt"
    sudo rm -f "$R"/*.perf
  done
  echo "== seed $s"; python3 "$RUNNER_TEMP/exp37/who.py" "$R/base.txt" "$R/head.txt"
  rm -f "$R/base.txt" "$R/head.txt"
done
