T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"; rc=0
"$T" --gate 6 --only-long > "$R/g6.log" 2> "$R/g6.err" || rc=$?
c++filt < "$R/g6.err" > "$R/looks.txt"
grep "FAIL" "$R/looks.txt" | cut -c1-600; grep "  -> Gate" "$R/g6.log"; echo "rc $rc"
grep -n -A14 "AFTER A SAVE" "$R/looks.txt" | head -c 20000
if [ "$1" = 1 ]; then [ $rc = 0 ]; else grep -q "6.AN 0 steps" "$R/looks.txt"; fi
