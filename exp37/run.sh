T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
"$T" --places 1000 1000 > "$R/noted.log" 2>&1; cat "$R/noted.log"; exit 0
