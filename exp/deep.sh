#!/bin/bash
# deep.sh walk <seed> | cold: where the time of a step goes, in an hour's walk or in the kept worlds with the caches emptied between steps
sudo apt-get install -y linux-tools-common "linux-tools-$(uname -r)" > out/perf_install.log 2>&1 || true
sudo sysctl -q -w kernel.perf_event_max_sample_rate=20000 kernel.perf_cpu_time_max_percent=0 kernel.perf_event_paranoid=-1 kernel.kptr_restrict=0 || true
grep -m1 "model name" /proc/cpuinfo; lscpu | grep -i "cache\|^CPU(s)\|Thread"
if [ "$1" = walk ]; then
  S=$2; B=./builds/new/islwe_game
  perf record -q -F 499 -g -o perf.data bash -c "echo \$\$ > pid; exec $B --play --seed $S --quality low --walk 3600 --walk-paced 0 --walk-fault none --walk-out out/walk" > out/log.txt 2>&1 || true
  rm -f out/walk/*.bmp
  python3 -c "import json;w=json.load(open('out/walk/walk.json'));print(w['pace']['step_us']);print(w['pace']['check_us']);print(json.dumps(w['way']['states'],indent=1))"
  T=$(cat pid); ls -la perf.data
  for part in 1%-8% 34%-41% 92%-99%; do for root in step_world_tick advance_real_time_with_callback; do
    python3 exp/fold.py perf.data $B $root "${root}_$part" --tid "$T" --time $part | tee "out/${root}_$part.txt" | head -150; done; done
else
  for s in 777 2026 42; do mkdir -p saves/$s; gh run download 53230413783 -R "$GITHUB_REPOSITORY" -n out-$s -D saves/$s; done
  B=./builds/new/islwe_worldtool
  for s in 777 2026 42; do for n in 6000 72000; do
    f=$(find saves/$s -name world_$n.islwe)
    for c in 0 24; do echo "== $s $n, $c MB between steps"; $B "$f" 400 1 $c | grep "^STEP\|^GRIDS"; $B "$f" 400 4 $c | grep "^STEP"; done
  done; done
  for s in 777 2026 42; do for n in 6000 72000; do
    f=$(find saves/$s -name world_$n.islwe)
    perf record -q -F 4999 -g -o perf.data $B "$f" 1200 1 24 > /dev/null 2>&1
    python3 exp/fold.py perf.data $B step_world_tick "cold_${s}_$n" | tee "out/cold_${s}_$n.txt" | head -260
  done; done
fi
