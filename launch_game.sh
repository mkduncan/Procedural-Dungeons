#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
for preset in determinism release dev; do
    if [ -x "$ROOT/build/$preset/apps/islwe_game/islwe_game" ]; then
        exec "$ROOT/build/$preset/apps/islwe_game/islwe_game" --play "$@"
    fi
done
echo "[Procedural Dungeons] islwe_game not built yet. Build with: cmake --preset determinism && cmake --build --preset determinism" >&2
exit 1
