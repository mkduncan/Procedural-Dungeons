# run.sh <first seed>|gate: what holds the roofs, around the start of 25 worlds and all over a great cavern of the first three
set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0; git log --oneline -1
make() { cmake --build b --target islwe_tests > "$R/$1.log" || { grep -n "error" "$R/$1.log" | head; tail -30 "$R/$1.log"; exit 1; }; }
say() { grep "FAIL\|  -> Gate\|fatal\|INFO. 4.72" "$1" | cut -c1-1500 | head -30; grep "hangs in the air\|has a \|has no \|^  seed\|^  (" "$1" | sort | uniq -c | sort -rn | head -${2:-25}; }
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
"$T" --roofs 42 42 > "$R/w42.log" 2>&1 || { rc=1; echo "world 42 FAILS"; }
say "$R/w42.log"
echo "== without the repair"
python3 - <<'P'
import pathlib
p = pathlib.Path('libs/L8_runtime/src/infinite_world_planning.cpp'); t = p.read_text()
a = '                vault = great_cavern_at(*net, {cx, cy, cz});\n'; assert t.count(a) == 1
p.write_text(t.replace(a, '                (void)great_cavern_at(*net, {cx, cy, cz});\n'))
P
make without
if "$T" --gate 4 --without-long > "$R/without.log" 2>&1; then echo "without the repair gate 4 PASSES, and must not"; rc=1
elif grep "FAIL" "$R/without.log" | grep -q "4.72 in great caverns"; then echo "fails as it must"; else echo "fails at another check"; rc=1; fi
say "$R/without.log"
for w in "42 42" "1 3"; do echo "-- $w"; "$T" --roofs $w > "$R/without-${w% *}.log" 2>&1 && { rc=1; echo "PASSES, and must not"; }; say "$R/without-${w% *}.log"; done
exit $rc
