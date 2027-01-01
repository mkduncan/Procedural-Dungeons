ROOT="$GITHUB_WORKSPACE"; R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0; cd "$ROOT"
T=$(find build -name islwe_tests -type f | head -1)
"$T" --gate 6 --only-long > "$R/g6.log" 2> "$R/g6.err" & A=$!
"$T" --flames 1 27 > "$R/flames.log" 2> "$R/flames.err" & B=$!
wait $A || { rc=1; echo "gate 6 FAILS"; }
wait $B || { rc=1; echo "4.73 FAILS"; }
grep -h "FAIL" "$R/g6.err" "$R/flames.err" | cut -c1-600; grep -h "  -> Gate\|4.73" "$R/g6.log" "$R/flames.log" | cut -c1-400
# Without each repair its check has to fail.
again() { # <name> <what the failure says> <arguments of the tests>
  local name=$1 says=$2; shift 2
  git diff --stat -- libs | cat
  if cmake --build --preset determinism --target islwe_tests > "$R/${name}_build.log" 2>&1; then
    if "$ROOT/$(find build -name islwe_tests -type f | head -1)" "$@" > "$R/$name.log" 2>&1; then echo "$name: PASSES, and must not"; rc=1
    elif grep -q "FAIL.*$says" "$R/$name.log"; then echo "$name fails as it must"; else echo "$name fails at another check"; rc=1; fi
    grep -h "FAIL" "$R/$name.log" | cut -c1-500 | head -6
  else tail -20 "$R/${name}_build.log"; rc=1; fi
  git checkout -q -- libs
}
python3 - <<'PY'
p='libs/L8_runtime/src/infinite_world_moment.cpp'; s=open(p).read(); a='            fall->hit_player = f.hit_player;\n'
assert s.count(a)==1; open(p,'w').write(s.replace(a,''))
PY
again hit_forgotten "6.AN a roof hit" --gate 6 --only-long
python3 - <<'PY'
p='libs/L8_runtime/src/infinite_world_entities.cpp'; s=open(p).read(); a='if (!(c == cur_origin) && !attached_world_->Hcal.gas_grids.contains(c)) continue;'
assert s.count(a)==1; open(p,'w').write(s.replace(a,'if (!(c == cur_origin)) continue;'))
PY
again not_next_door "firedamp next door" --flames 1 6
exit $rc
