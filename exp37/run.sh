set -uo pipefail
R="$RUNNER_TEMP/results"; mkdir -p "$R"; export HOME="$RUNNER_TEMP/home"; mkdir -p "$HOME"; cd "$RUNNER_TEMP"
lscpu | grep -E 'Model name|^CPU\(s\)'
for i in 1 2 3 4 5; do for s in 42 777 2026; do for g in rock new warm; do
  ./games/$g --play --seed $s --quality low --walk-out out --walk 2 --walk-paced 2 --walk-fault none > "$R/$g-$s-$i.out" 2> "$R/$g-$s-$i.log" || { echo "$g $s failed"; tail -5 "$R/$g-$s-$i.log"; }
  python3 -c "import json;p=json.load(open('out/walk.json'))['pace'];print('$g $s', p['first_complete_view_ms'])"
done; done; done | sort
for s in 42 777 2026; do for g in rock new warm; do echo "=== $g $s"; python3 exp37/read.py "$R"/$g-$s-*.log; done; done
