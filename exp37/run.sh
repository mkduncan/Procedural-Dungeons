T=$(find build -name islwe_tests -type f | head -1); mkdir -p "$RUNNER_TEMP/results"; cd "$RUNNER_TEMP/results"; T="$GITHUB_WORKSPACE/$T"; pids=(); rc=0
for p in 0 1 2 3; do a=$((1 + p * 13)); b=$((a + 12)); [ $b -gt 50 ] && b=50; ( time timeout 5400 "$T" --places $a $b ) > drawn_$p.log 2>&1 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
( time "$T" --gate 4 --only-long ) > long.log 2>&1 || rc=1; tail -12 long.log | cut -c1-900
cat drawn_*.log | cut -c1-700 | head -500
exit $rc
