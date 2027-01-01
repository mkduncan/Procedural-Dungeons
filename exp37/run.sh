T=$(find build -name islwe_tests -type f | head -1); R="$RUNNER_TEMP/results"; mkdir -p "$R"
for k in 1 3 8 10 16 33 43; do "$T" --places $k $k > "$R/map-$k.log" 2>&1 & done; wait
grep -h "MAP. [hwensdum]" "$R"/map-*.log | cut -c1-300; exit 0
