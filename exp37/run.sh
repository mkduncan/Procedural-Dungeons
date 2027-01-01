T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
"$T" --gate 6 --only-long > "$R/g6.log" 2> "$R/g6.err" || echo "rc $?"
c++filt < "$R/g6.err" > "$R/looks.txt"
grep -n "FAIL\|INFO\|PASS" "$R/g6.log" | cut -c1-600 | tail -60
wc -l "$R/looks.txt"; head -c 30000 "$R/looks.txt"
! grep -q "FAIL" "$R/g6.log"
