T=$(find build -name islwe_tests -type f | head -1); mkdir -p "$RUNNER_TEMP/results"; cp "$T" "$RUNNER_TEMP/now"; ROOT="$GITHUB_WORKSPACE"; T="$RUNNER_TEMP/now"; pids=(); rc=0
cd "$RUNNER_TEMP/results"
for p in 0 1 2 3; do a=$((1 + p * 13)); b=$((a + 12)); [ $b -gt 50 ] && b=50; ( time timeout 5400 "$T" --places $a $b ) > drawn_$p.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
# Without the look at what bears one, the test has to fail.
cd "$ROOT"; sed -i "s/as_drawn && cand_gy/false \&\& as_drawn \&\& cand_gy/" libs/L8_runtime/src/infinite_world_meshing.cpp; git diff -- libs | cat
if cmake --build --preset determinism --target islwe_tests > "$RUNNER_TEMP/results/old_build.log" 2>&1; then
  T=$(find build -name islwe_tests -type f | head -1)
  for p in 0 1 2 3; do ( time timeout 3000 "$ROOT/$T" --places $((1 + p * 5)) $((5 + p * 5)) ) > "$RUNNER_TEMP/results/old_$p.log" 2>&1 & done; wait
  grep -h "rooms;\|on top of something, at" "$RUNNER_TEMP"/results/old_*.log | cut -c1-500
  grep -q "one is put on top of something" "$RUNNER_TEMP"/results/old_*.log || rc=1
else tail -20 "$RUNNER_TEMP/results/old_build.log"; rc=1; fi
echo "---- with it"; cat "$RUNNER_TEMP"/results/drawn_*.log | cut -c1-700 | head -300
exit $rc
