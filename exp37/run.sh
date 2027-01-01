T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
for p in 0 1 2 3; do ( time "$T" --places $((1 + p * 8)) $((8 + p * 8)) ) > "$R/way-$p.log" 2>&1 & done; wait
grep -h "4.71\|no way\|^real" "$R"/way-*.log | cut -c1-500
# Without the look at the ways some of them have to be lost.
grep -q "no way on foot any more" "$R"/way-*.log
