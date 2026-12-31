#!/bin/bash
# mutate.sh: builds the tests once for each mutation and says what they find. rc=1 when one goes unnoticed.
set -uo pipefail
M="$RUNNER_TEMP/mutate.py"; bad=0
for m in $(python3 "$M" --list); do
  command=$(python3 "$M" "$m") || { echo "MUTATION $m does not fit"; bad=1; git checkout -q .; continue; }
  if ! cmake --build --preset determinism --target islwe_tests > "$RUNNER_TEMP/b.log" 2>&1; then
    echo "MUTATION $m does not compile"; grep -E "error|Error" "$RUNNER_TEMP/b.log" | head -5; bad=1; git checkout -q .; continue; fi
  T=$(find build -name islwe_tests -type f | head -1)
  # shellcheck disable=SC2086
  "$T" $command > "$RUNNER_TEMP/t.log" 2>&1; rc=$?
  echo "MUTATION $m: rc=$rc, $(grep -c '^\[FAIL\]' "$RUNNER_TEMP/t.log") failures"
  grep "^\[FAIL\]" "$RUNNER_TEMP/t.log" | cut -c1-330 | head -4
  if [ "$m" = none ]; then [ $rc -eq 0 ] || bad=1; else [ $rc -ne 0 ] || bad=1; fi
  git checkout -q .
done
exit $bad
