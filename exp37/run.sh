# run.sh <first seed>|gate: what holds the roofs, around the start of 25 worlds and all over a great cavern of the first three
set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0; git log --oneline -1
make() { cmake --build b --target islwe_tests > "$R/$1.log" || { grep -n "error" "$R/$1.log" | head; tail -30 "$R/$1.log"; exit 1; }; }
say() { grep "FAIL\|  -> Gate\|fatal\|INFO. 4.72" "$1" | cut -c1-900 | head -30; grep "has a \|has no " "$1" | sort | uniq -c | head -30; }
cmake -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Determinism -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14 \
  -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DISLWE_PREBUILT_VENDOR_DIR="$HOME/.cache/islwe-vendor/linux-gcc" -DISLWE_ENABLE_GPU_TESTS=OFF \
  -DISLWE_REQUIRE_PINNED_SHADER_COMPILER=ON > "$R/cmake.log"
make build
T=$(find "$PWD/b" -type f -name islwe_tests | head -1)
if [ "$1" != gate ]; then
  time "$T" --roofs "$1" $(($1 + 24)) > "$R/roofs.log" 2>&1 || { rc=1; echo "FAILS"; }
  say "$R/roofs.log"; exit $rc
fi
"$T" --gate 4 > "$R/g4.log" 2>&1 || { rc=1; echo "gate 4 FAILS"; }
say "$R/g4.log"
cat > "$RUNNER_TEMP/p.py" <<'P'
import pathlib, sys
path, a, b = {
    'mines': ('libs/L8_runtime/src/infinite_world_planning.cpp', '                vault = great_cavern_at(*net, {cx, cy, cz});\n', '                (void)great_cavern_at(*net, {cx, cy, cz});\n'),
    'domes': ('libs/L8_runtime/src/infinite_world_roofs.cpp', 'up <= kCrownM; up += 1.0f', 'up <= 0.0f * kCrownM; up += 1.0f'),
}[sys.argv[1]]
p = pathlib.Path(path); t = p.read_text(); assert t.count(a) == 1; p.write_text(t.replace(a, b))
P
for w in mines domes; do
  echo "== without the repair of the $w"; git checkout -q -- libs; python3 "$RUNNER_TEMP/p.py" $w; make $w-build
  if "$T" --gate 4 --only-long > "$R/$w.log" 2>&1; then echo "PASSES, and must not"; rc=1
  elif [ "$(grep -c '^.FAIL' "$R/$w.log")" = 1 ] && grep "FAIL" "$R/$w.log" | grep -q "4.72 in great caverns"; then echo "fails as it must"; else echo "fails at another check"; rc=1; fi
  say "$R/$w.log"
done
exit $rc
