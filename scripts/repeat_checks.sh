#!/usr/bin/env bash
# Run the three package checks that compare the player's place several times (probe, never merged).
set -u
EXE=build/determinism/apps/islwe_game/islwe_game
bad=0
one() { # name script run
  python3 "scripts/$2" --exe "$EXE" --workdir . --out-dir "/tmp/$1_$3" --seed 42 --force-fast-start > "/tmp/$1_$3.txt" 2>&1
  rc=$?
  [ "$rc" -eq 0 ] || bad=$((bad + 1))
  echo "RUN $1 $3: exit $rc $(grep -E '^(OK|FAIL)' "/tmp/$1_$3.txt" | tr '\n' ' ') $(grep -oE '"(dist_err_m|dist_m|nearest_sample_m|moved_m|hp)": [-0-9.]+' "/tmp/$1_$3.txt" | tr '\n' ' ')"
}
for n in 1 2 3 4 5 6 7 8 9 10; do one quit verify_packaged_quit_save.py "$n"; done
for n in 1 2 3; do one options verify_packaged_start_options.py "$n"; done
for n in 1 2 3; do one expeditions verify_packaged_expeditions.py "$n"; done
echo "RUN failed: $bad"
[ "$bad" -eq 0 ]
