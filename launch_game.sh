#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
for cfg in determinism release dev; do
    BIN="$ROOT/build/$cfg/apps/game/islwe_game"
    if [ -x "$BIN" ]; then
        exec "$BIN" --play "$@"
    fi
done
echo "[ISLWE] islwe_game not built yet. Build with: cmake --preset determinism && cmake --build --preset determinism" >&2
exit 1
