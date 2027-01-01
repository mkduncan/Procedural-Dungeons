T=$(find build -name islwe_tests -type f | head -1); mkdir -p "$RUNNER_TEMP/results"; cp "$T" "$RUNNER_TEMP/now"; T="$RUNNER_TEMP/now"; pids=(); rc=0
cd "$RUNNER_TEMP/results"
# 33bde13
( time timeout 1200 "$T" --roofs 1 4 ) > first.log 2>&1 || rc=1
grep -h "INFO|FAIL|real|DOME|BLOCK|BELOW"\|FAIL\|real" first.log | cut -c1-900
for p in 0 1 2 3; do a=$((1 + p * 50)); ( time timeout 5000 "$T" --roofs $a $((a + 49)) ) > roofs_$p.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
grep -h "INFO|FAIL|real|DOME|BLOCK|BELOW"\|FAIL\|real" roofs_*.log | cut -c1-900
( time "$T" --gate 4 --without-long ) > gate4.log 2>&1 || rc=1
( time "$T" --gate 3 ) > gate3.log 2>&1 || rc=1
( time "$T" --gate 5 --without-long ) > gate5.log 2>&1 || rc=1
( time "$T" --gate 6 --without-long ) > gate6.log 2>&1 || rc=1
grep -h "grep -h "INFO|FAIL|real|DOME|BLOCK|BELOW"\|Gate\|real" gate?.log | cut -c1-700
exit $rc
# 33bde13
