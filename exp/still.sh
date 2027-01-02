#!/bin/bash
for s in 777 2026 42; do mkdir -p saves/$s; gh run download 53230413783 -R "$GITHUB_REPOSITORY" -n out-$s -D saves/$s; done
for s in 777 2026 42; do for n in 6000 36000 72000; do
  f=$(find saves/$s -name world_$n.islwe); echo "== $s $n"; ./builds/new/islwe_worldtool "$f" 100 1 | grep "^GRIDS\|^WATER\|^AIR\|^STEP" | tee -a out/still.txt
done; done
