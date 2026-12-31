#!/bin/bash
# mutate7.sh: looks for a world whose player can break the roof of their room, puts it into test 6.AN, and runs mutate6.sh.
set -uo pipefail
F=tests/islwe_tests/fights_go_on.cpp
python3 "$RUNNER_TEMP/findfall.py" || exit 1
if ! cmake --build --preset determinism --target islwe_tests > "$RUNNER_TEMP/b.log" 2>&1; then grep -E "error" "$RUNNER_TEMP/b.log" | head; exit 1; fi
T=$(find build -name islwe_tests -type f | head -1)
"$T" --gate 6 > "$RUNNER_TEMP/find.log" 2>&1
grep "^\[FALL\]" "$RUNNER_TEMP/find.log"
git checkout -q .
S=$(grep "^\[FALL\] GOOD" "$RUNNER_TEMP/find.log" | head -1 | sed -E 's/.* seed ([0-9]+) .*/\1/')
[ -n "$S" ] || { echo "no world is fit"; exit 1; }
L=$(grep -n "for (const int later : {0, 10})" $F | cut -d: -f1)
sed -i "$((L + 1))s/42ull/${S}ull/" $F
git diff | cat
git -c user.name=x -c user.email=x@example.invalid commit -qam "Try seed $S" || exit 1
bash "$RUNNER_TEMP/mutate6.sh"
