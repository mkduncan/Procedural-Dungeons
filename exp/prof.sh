#!/bin/bash
# An hour's walk under perf: where the time of the main thread goes in the first minutes and in the last ones
S=$1
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > out/perf_install.log 2>&1 || true
sudo sysctl -q -w kernel.perf_event_max_sample_rate=20000 kernel.perf_cpu_time_max_percent=0 kernel.perf_event_paranoid=-1 kernel.kptr_restrict=0 || true
perf record -q -F 199 -g -o perf.data bash -c "echo \$\$ > pid; exec ./builds/new/islwe_game --play --seed $S --quality low --walk 3600 --walk-paced 0 --walk-fault none --walk-out out/walk" > out/log.txt 2>&1 || true
grep -E '^walk: ' out/log.txt | tail -3
rm -f out/walk/*.bmp
python3 -c "import json;w=json.load(open('out/walk/walk.json'));print(w['pace']['step_us']);print(w['pace']['check_us']);print(json.dumps(w['way']['states'],indent=1))"
T=$(cat pid); ls -la perf.data
for part in 2%-9% 92%-99%; do
  echo "== $part of the time, main thread"
  perf report -i perf.data --tid "$T" --time $part --no-children -g none --percent-limit 0.25 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-200 > out/own_$part.txt
  perf report -i perf.data --tid "$T" --time $part --children -g none --percent-limit 0.3 --stdio 2>/dev/null | grep -v "^#" | grep . | cut -c1-200 > out/all_$part.txt
  perf report -i perf.data --tid "$T" --time $part --children -g none --stdio 2>/dev/null | grep "^# Event\|^# Samples" > out/count_$part.txt
  cat out/count_$part.txt; head -70 out/all_$part.txt
done
