set -x
R="$RUNNER_TEMP/pictures"; mkdir -p "$R"
cp tests/islwe_tests/golden_hashes.json "$R/before.json"
python3 scripts/verify_golden_hashes.py --build-dir build/determinism --update > "$R/golden.log" 2>&1; tail -3 "$R/golden.log"
cp tests/islwe_tests/golden_hashes.json "$R/after.json"; git diff --stat | cat
git diff -U0 -- tests/islwe_tests/golden_hashes.json | head -80
GM=build/determinism/apps/islwe_game/islwe_game
python3 scripts/verify_live_play_determinism.py --game-exe "$GM" --seed 42 --append-hash-file "$R/live.txt" > "$R/live.log" 2>&1; tail -3 "$R/live.log"
python3 scripts/verify_live_play_determinism.py --game-exe "$GM" --script fight --seed 42 108 777 2026 99999 --append-hash-file "$R/live.txt" >> "$R/live.log" 2>&1; tail -3 "$R/live.log"
T=build/determinism/tests/islwe_tests/islwe_tests
for g in 7 8; do ( time $T --gate $g ) > "$R/gate$g.log" 2>&1; grep "FAIL\|  -> Gate" "$R/gate$g.log" | cut -c1-500; done
cp -r tests/islwe_tests/references "$R/references_before"
python3 scripts/regenerate_gate8_references.py --build-dir build/determinism --driver-note "x" > "$R/regen.log" 2>&1; tail -3 "$R/regen.log"
cp -r tests/islwe_tests/references "$R/references_after"
# gates_rest
pids=(); for g in 3 4 5 6; do ( time $T --gate $g --without-long ) > "$R/gate$g.log" 2>&1 & pids+=($!); done; wait
grep -h "FAIL\|  -> Gate" "$R"/gate[3456].log | cut -c1-500
( time $T --gate 4 --only-long ) > "$R/long.log" 2>&1; grep "FAIL\|  -> Gate\|real" "$R/long.log" | cut -c1-500
mkdir -p "$R/images"; python3 scripts/capture_screenshots.py --build-dir build/determinism --out-dir "$R/images" > "$R/images.log" 2>&1; tail -3 "$R/images.log"
git status --short | cat
exit 0
