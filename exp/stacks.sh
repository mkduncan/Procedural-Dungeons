#!/bin/bash
# stacks.sh <log of the walk>: three profiles of 40 s of the walk's main thread, near its start, in its middle and near its end
L=$1; out=$2; mkdir -p "$out"
for at in 6000 42000 66000; do
  until grep -q "walk: $at steps" "$L"; do sleep 2; kill -0 "$3" 2>/dev/null || exit 0; done
  sleep 15
  pid=$(pgrep -x islwe_game | head -1)
  sudo perf record -F 999 --call-graph fp -t "$pid" -o "$out/$at.perf" -- sleep 40 > /dev/null 2>&1
  sudo chmod a+r "$out/$at.perf"
  echo "== after $at steps, with all that it calls"
  sudo perf report -i "$out/$at.perf" --children -g none --percent-limit 0.4 --stdio 2>/dev/null | grep -v '^#' | grep -v '^$' | cut -c1-170 | head -110
  echo "== after $at steps, by itself"
  sudo perf report -i "$out/$at.perf" --no-children -g none --percent-limit 0.4 --stdio 2>/dev/null | grep -v '^#' | grep -v '^$' | cut -c1-170 | head -60
  sudo rm -f "$out/$at.perf"
done
