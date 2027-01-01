# run.sh <seeds>
set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; git log --oneline -1
cp "$RUNNER_TEMP/exp37/roofs_hold.txt" tests/islwe_tests/roofs_hold.cpp
python3 "$RUNNER_TEMP/exp37/patch.py" || exit 1
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
cmake --build b --target islwe_tests > "$R/build.log" || { grep -n "error" "$R/build.log" | head; tail -30 "$R/build.log"; exit 1; }
export T=$(find "$PWD/b" -type f -name islwe_tests | head -1) R
one() { a=$SECONDS; timeout 400 "$T" --roofs $1 $1 > "$R/$1.log" 2>&1; echo "== $1 rc $? in $((SECONDS - a)) s" >> "$R/$1.log"; }
export -f one
( time "$T" --roofs 42 42 ) > "$R/first.log" 2>&1; grep "^real\|4.72 in great" "$R/first.log"
printf '%s\n' $1 | xargs -P 4 -I{} bash -c 'one {}'
for s in $1; do
  tail -1 "$R/$s.log"
  grep "^DOME\|^  lobe\|^  from\|^ .* own \|^     (\|INFO. 4.72 seeds\|INFO. 4.72 in great\|has a \|has no " "$R/$s.log" | cut -c1-400 | head -60
done
