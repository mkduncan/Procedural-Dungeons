ROOT="$GITHUB_WORKSPACE"; R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0
T=$(find build -name islwe_tests -type f | head -1); cp "$T" "$RUNNER_TEMP/now"; T="$RUNNER_TEMP/now"; pids=()
cd "$R"
for p in 0 1 2 3; do ( time timeout 3000 "$T" --flames $((1 + p * 13)) $((13 + p * 13)) ) > flames_$p.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
grep -h "FAIL\|  -> Gate\|fatal\|real\|4.73" *.log | cut -c1-500 | head -150
# The same test has to fail with the faults that it is for.
cd "$ROOT"
again() {
  git diff --stat | cat
  if cmake --build --preset determinism --target islwe_tests > "$R/$1_build.log" 2>&1; then
    if "$ROOT/$(find build -name islwe_tests -type f | head -1)" --flames 1 6 > "$R/$1.log" 2>&1; then echo "$1: PASSES, and must not"; rc=1; else echo "$1 fails as it must"; fi
    grep -h "FAIL" "$R/$1.log" | cut -c1-400 | head -12
  else tail -20 "$R/$1_build.log"; rc=1; fi
  git checkout -q -- libs
}
python3 - <<'PY'
p='libs/L5_simulation/src/hydro_gas_fire.cpp'; s=open(p).read(); a='it != w.Hcal.gas_grids.end() && it->second.active)\n        return sample_spatial'
assert s.count(a)==1; open(p,'w').write(s.replace(a,'false && it != w.Hcal.gas_grids.end())\n        return sample_spatial'))
PY
again mean_of_the_room
python3 - <<'PY'
p='libs/L8_runtime/src/infinite_world_air.cpp'; s=open(p).read(); a='    if (!air || !air->explosive_envelope) return false;'
assert s.count(a)==1; open(p,'w').write(s.replace(a,'    if (c.x == floor_div(auth_char_body_.pos.x_mm, kChunkExtentMm) && c.z == floor_div(auth_char_body_.pos.z_mm, kChunkExtentMm)) return false;\n'+a))
PY
again not_where_the_player_is
python3 - <<'PY'
p='libs/L5_simulation/src/hydro_gas_fire.cpp'; s=open(p).read(); a='            if (fire.met_firedamp_mm) fire.active = false;'
assert s.count(a)==1; open(p,'w').write(s.replace(a,''))
PY
again burns_on_without_a_place
python3 - <<'PY'
p='libs/L5_simulation/src/hydro_gas_fire.cpp'; s=open(p).read(); a='(fg == nullptr && ch4_permille >= 50'
assert s.count(a)==1; open(p,'w').write(s.replace(a,'(ch4_permille >= 50'))
PY
again the_mean_of_a_layer_burns
python3 - <<'PY'
p='libs/L8_runtime/src/infinite_world_entities.cpp'; s=open(p).read(); a='if (open_flame) (void)set_off_firedamp('
assert s.count(a)==1; open(p,'w').write(s.replace(a,'if (open_flame && lcmd.arg3 == 7) (void)set_off_firedamp('))
PY
again a_bare_lamp_lights_nothing
exit $rc
