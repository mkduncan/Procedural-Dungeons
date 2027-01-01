T=$(find build -name islwe_tests -type f | head -1); mkdir -p "$RUNNER_TEMP/results"; cp "$T" "$RUNNER_TEMP/now"; T="$RUNNER_TEMP/now"; pids=(); rc=0
cd "$RUNNER_TEMP/results"
for p in 0 1 2 3; do ( time timeout 2400 "$T" --places $((1 + p * 5)) $((5 + p * 5)) ) > places_$p.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
( time "$T" --gate 3 --without-long ) > gate3.log 2>&1
grep -h "OCTREE\|SUM\|real" *.log | cut -c1-900
exit $rc
