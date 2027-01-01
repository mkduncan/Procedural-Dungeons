set -euo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"
python3 "$RUNNER_TEMP/exp37/look.py" "$1"; git diff --stat
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
cmake --build b --target islwe_tests > "$R/build.log" || { grep -n "error" "$R/build.log" | head; tail -30 "$R/build.log"; exit 1; }
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
go() { local n=$1; shift; echo "== $*"; "$T" "$@" > "$R/$n.log" 2>&1 || echo "rc $?"; grep -v "^\[INFO\] 4.50 seed\|longest build" "$R/$n.log" | cut -c1-1500 | tail -n "${MOST:-60}"; }
MOST=120 go way --walkers 42 42
[ "$1" = look ] || exit 0
go places --places 134 134
go flames76 --flames 76 76
for s in $(seq 151 175); do go "flames$s" --flames "$s" "$s"; done 2>&1 | grep -v "INFO" | grep "==\|rc\|no cells\|FAIL\|fatal" | head -60
