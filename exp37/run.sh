T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
for k in "1 13" "14 26" "27 38" "39 50"; do set -- $k; ( time "$T" --places $1 $2 ) > "$R/ways-$1.log" 2>&1 & done; wait
grep -h "4.71\|no way\|^real" "$R"/ways-*.log | cut -c1-500; exit 0
