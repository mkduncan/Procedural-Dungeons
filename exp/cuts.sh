#!/bin/bash
# Steps the kept worlds, compares every hash with that of the build without the change, and says where the time goes
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > out/perf_install.log 2>&1 || true
sudo sysctl -q -w kernel.perf_event_max_sample_rate=20000 kernel.perf_cpu_time_max_percent=0 kernel.perf_event_paranoid=-1 kernel.kptr_restrict=0 || true
for s in 777 2026 42; do mkdir -p saves/$s; gh run download 53230413783 -R "$GITHUB_REPOSITORY" -n out-$s -D saves/$s; done
grep -m1 "model name" /proc/cpuinfo
for b in base new; do ./builds/$b/islwe_worldtool pins > out/pins_$b.txt; done
cmp out/pins_base.txt out/pins_new.txt && echo "SAME PINS" || { echo "OTHER PINS"; diff out/pins_base.txt out/pins_new.txt | head -20; }
sed -n "1,10p" out/pins_base.txt
for s in 777 2026 42; do for n in 6000 36000 72000; do
  f=saves/$s/world_$n.islwe; [ -f "$f" ] || f=$(find saves/$s -name world_$n.islwe)
  for t in 1 1 4; do
    echo "== $s $n threads $t"; ./builds/new/islwe_worldtool "$f" 400 $t > r.txt; cat r.txt >> out/new.txt
    grep "^HASH" r.txt > h.txt; awk -v w="saves/$s/world_$n.islwe:" '/^WORLD/{on=($2==w)} on&&/^HASH/' exp/known.txt > k.txt
    [ -s k.txt ] && cmp -s h.txt k.txt && echo "SAME HASHES" || { echo "OTHER HASHES"; paste h.txt k.txt; }
    grep "^STEP\|^NOT" r.txt
  done
done; done
for s in 777 2026 42; do
  f=$(find saves/$s -name world_72000.islwe)
  perf record -q -F 4999 -g -o perf.data ./builds/new/islwe_worldtool "$f" 1500 1 > /dev/null 2>&1
  echo "== own time of $s"; perf report -i perf.data --no-children -g none --percent-limit 0.4 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-190 | tee out/own_$s.txt
  perf report -i perf.data --children -g none --percent-limit 0.5 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-190 | head -80 > out/all_$s.txt
  perf annotate -i perf.data --stdio -l 2>/dev/null | head -4000 | cut -c1-160 > out/ann_$s.txt || true
done
