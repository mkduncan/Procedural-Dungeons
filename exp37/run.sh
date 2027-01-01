#!/bin/bash
# Each scripted play, before and after the change of the script
R="$RUNNER_TEMP/results"; mkdir -p "$R"
for s in 42 108 777 2026 99999; do
  for k in walk fight; do
    "$1" --play-loop-bench --script $k --frames 900 --seed $s --tier low --threads 4 > "$R/$2-$k-$s.json" 2> "$R/$2-$k-$s.txt"
    echo "$2 $k $s rc $? $(grep -o '"chunk_border_crossings":[0-9]*\|"digs":[0-9]*\|"melee_hits":[0-9]*' "$R/$2-$k-$s.json" | tr '\n' ' ') $(tail -1 "$R/$2-$k-$s.txt")"
  done
done
