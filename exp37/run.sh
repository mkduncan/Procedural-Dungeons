T=$(find build -name islwe_tests -type f | head -1); mkdir -p "$RUNNER_TEMP/results"; cp "$T" "$RUNNER_TEMP/now"; T="$RUNNER_TEMP/now"; pids=(); rc=0
cd "$RUNNER_TEMP/results"
for g in 1 2 3 4 5 6; do ( time "$T" --gate $g --without-long ) > gate$g.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
grep -h "PROBE\|FAIL\|  -> Gate\|fatal\|real" gate?.log | cut -c1-700
exit $rc
