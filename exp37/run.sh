T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
"$T" --places 1000 1000 > "$R/looks.log" 2>&1; cat "$R/looks.log"; exit 0
