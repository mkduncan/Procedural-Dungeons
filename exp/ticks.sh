#!/bin/bash
# Steps the kept worlds with both programs, one after the other, and says where the time of the new one goes
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > out/perf_install.log 2>&1 || true
sudo sysctl -q -w kernel.perf_event_max_sample_rate=20000 kernel.perf_cpu_time_max_percent=0 kernel.perf_event_paranoid=-1 kernel.kptr_restrict=0 || true
for s in 777 2026 42; do mkdir -p saves/$s; gh run download 53230413783 -R "$GITHUB_REPOSITORY" -n out-$s -D saves/$s; done
for b in base new; do echo "== pins $b"; ./builds/$b/islwe_worldtool pins; done | tee out/pins.txt
find saves -name '*.islwe' -exec ls -la {} +
for s in 777 2026 42; do for n in 6000 36000 72000; do
  f=$(find saves/$s -name world_$n.islwe); [ -n "$f" ] || continue
  for b in $([ $n = 36000 ] && echo base new || echo base new new); do echo "== $b $s $n"; ./builds/$b/islwe_worldtool "$f" 400 1 > r.txt; cat r.txt >> out/$b.txt; grep "^HASH" r.txt | md5sum; grep "^STEP\|^NOT\|^GRIDS" r.txt; done
done; done
for s in 777 2026; do
  f=$(find saves/$s -name world_72000.islwe); [ -n "$f" ] || continue
  for t in 2 4; do echo "== threads $t $s"; for b in base new; do ./builds/$b/islwe_worldtool "$f" 400 $t | grep "^STEP"; done; done
  perf record -q -F 4999 -g -o perf.data ./builds/new/islwe_worldtool "$f" 1500 1 > /dev/null 2>&1
  echo "== own time of $s"; perf report -i perf.data --no-children -g none --percent-limit 0.5 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-170 | tee out/own_$s.txt
  echo "== with what it calls"; perf report -i perf.data --children -g none --percent-limit 0.7 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-170 | head -60 | tee out/all_$s.txt
done
