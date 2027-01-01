set -euo pipefail
mkdir -p "$RUNNER_TEMP/games"
for p in all:095c28b9d5234512f17f0201a623cfeab9087bc8 rock:a12e395 new:bb853603e5485a99bab0cd1e48f8287c9e84c11f; do
  git checkout -q -f ${p#*:}; git clean -fdq libs; python3 "$RUNNER_TEMP/exp37/wire.py"
  cmake --preset determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=ON -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > /dev/null
  cmake --build --preset determinism --target islwe_game | tail -3
  cp "$(find build/determinism -type f -name islwe_game | head -1)" "$RUNNER_TEMP/games/${p%%:*}"
done
