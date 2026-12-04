#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
for cfg in determinism release dev; do
    BIN="$ROOT/build/$cfg/apps/showcase/islwe_showcase"
    if [ -x "$BIN" ]; then
        exec "$BIN" "$@"
    fi
done
echo "[ISLWE] islwe_showcase not built yet. Build with: cmake --preset determinism && cmake --build --preset determinism" >&2
exit 1
