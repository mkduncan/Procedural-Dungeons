#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
for preset in determinism release dev; do
    if [ -x "$ROOT/build/$preset/apps/islwe_editor/islwe_editor" ]; then
        exec "$ROOT/build/$preset/apps/islwe_editor/islwe_editor" --ui "$@"
    fi
done
echo "[Procedural Dungeons] islwe_editor not built yet. Build with: cmake --preset determinism && cmake --build --preset determinism" >&2
exit 1
